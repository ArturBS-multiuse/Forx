#define _POSIX_C_SOURCE 200809L
#include "windows_abi.h"
#include <pthread.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#if defined(__GNUC__) || defined(__clang__)
extern void forx_gc_worker_enter(void) __attribute__((weak));
extern void forx_gc_worker_begin(void) __attribute__((weak));
extern void forx_gc_worker_end(void) __attribute__((weak));
extern void forx_gc_worker_leave(void) __attribute__((weak));
extern int forx_gc_add_root(const uintptr_t *slot) __attribute__((weak));
extern void forx_gc_remove_root(const uintptr_t *slot) __attribute__((weak));
#else
extern void forx_gc_worker_enter(void);
extern void forx_gc_worker_begin(void);
extern void forx_gc_worker_end(void);
extern void forx_gc_worker_leave(void);
#endif

enum { TASK_QUEUED = 0, TASK_RUNNING = 1, TASK_FINISHED = 2, TASK_CANCELLED = 3, TASK_COMPLETING = 4 };

typedef union ForxFunctionPointer {
    void *opaque;
    uint64_t (FORX_SYSV *f0)(void);
    uint64_t (FORX_SYSV *f1)(uint64_t);
    uint64_t (FORX_SYSV *f2)(uint64_t, uint64_t);
    uint64_t (FORX_SYSV *f3)(uint64_t, uint64_t, uint64_t);
    uint64_t (FORX_SYSV *f4)(uint64_t, uint64_t, uint64_t, uint64_t);
    uint64_t (FORX_SYSV *f5)(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
    uint64_t (FORX_SYSV *f6)(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
} ForxFunctionPointer;

typedef union ForxCallbackPointer {
    void *opaque;
    void (FORX_SYSV *callback)(void);
} ForxCallbackPointer;

typedef struct ForxTask {
    void *function;
    uint64_t args[6];
    int argc;
    int state;
    int cancel_requested;
    int joined;
    uint64_t result;
    void (FORX_SYSV *callback)(void);
    int callback_registered;
    pthread_mutex_t mutex;
    pthread_cond_t condition;
    struct ForxTask *next;
} ForxTask;

static pthread_mutex_t queue_mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t queue_condition = PTHREAD_COND_INITIALIZER;
static ForxTask *queue_head;
static ForxTask *queue_tail;
static pthread_once_t workers_once = PTHREAD_ONCE_INIT;
static pthread_t workers[4];
static size_t worker_count;
static _Thread_local int forx_worker_thread;

static uint64_t invoke_function(ForxTask *task) {
    const uint64_t *a = task->args;
    ForxFunctionPointer function;
    function.opaque = task->function;
    switch (task->argc) {
        case 0: return function.f0();
        case 1: return function.f1(a[0]);
        case 2: return function.f2(a[0], a[1]);
        case 3: return function.f3(a[0], a[1], a[2]);
        case 4: return function.f4(a[0], a[1], a[2], a[3]);
        case 5: return function.f5(a[0], a[1], a[2], a[3], a[4]);
        case 6: return function.f6(a[0], a[1], a[2], a[3], a[4], a[5]);
        default: return 0;
    }
}

static ForxTask *take_queued_task(int wait_for_task) {
    pthread_mutex_lock(&queue_mutex);
    while (wait_for_task && !queue_head)
        pthread_cond_wait(&queue_condition, &queue_mutex);
    ForxTask *task = queue_head;
    if (task) {
        queue_head = task->next;
        if (!queue_head) queue_tail = NULL;
        task->next = NULL;
    }
    pthread_mutex_unlock(&queue_mutex);
    return task;
}

static void execute_task(ForxTask *task) {
    pthread_mutex_lock(&task->mutex);
    if (task->cancel_requested) {
        void (FORX_SYSV *callback)(void) = task->callback;
        task->callback = NULL;
        task->state = TASK_COMPLETING;
        pthread_mutex_unlock(&task->mutex);
        if (callback) {
            if (forx_gc_worker_begin) forx_gc_worker_begin();
            callback();
            if (forx_gc_worker_end) forx_gc_worker_end();
        }
        if (forx_gc_worker_leave) forx_gc_worker_leave();
        pthread_mutex_lock(&task->mutex);
        task->state = TASK_CANCELLED;
        pthread_cond_broadcast(&task->condition);
        pthread_mutex_unlock(&task->mutex);
        return;
    }
    task->state = TASK_RUNNING;
    pthread_mutex_unlock(&task->mutex);

    if (forx_gc_worker_begin) forx_gc_worker_begin();
    uint64_t result = invoke_function(task);

    pthread_mutex_lock(&task->mutex);
    __atomic_store_n(&task->result, result, __ATOMIC_RELEASE);
    void (FORX_SYSV *callback)(void) = task->callback;
    task->callback = NULL;
    task->state = TASK_COMPLETING;
    pthread_mutex_unlock(&task->mutex);
    if (callback) callback();

    /*
     * FINISHED is published only after worker-side GC bookkeeping. Await/release
     * must not race worker_leave or begin collector shutdown prematurely.
     */
    if (forx_gc_worker_end) forx_gc_worker_end();
    if (forx_gc_worker_leave) forx_gc_worker_leave();

    pthread_mutex_lock(&task->mutex);
    task->state = TASK_FINISHED;
    pthread_cond_broadcast(&task->condition);
    pthread_mutex_unlock(&task->mutex);
}
static void wait_for_task_change(ForxTask *task) {
    struct timespec deadline;
    if (clock_gettime(CLOCK_REALTIME, &deadline) != 0) {
        pthread_cond_wait(&task->condition, &task->mutex);
        return;
    }
    deadline.tv_nsec += 10000000L;
    if (deadline.tv_nsec >= 1000000000L) {
        ++deadline.tv_sec;
        deadline.tv_nsec -= 1000000000L;
    }
    (void)pthread_cond_timedwait(&task->condition, &task->mutex, &deadline);
}

static void *worker_main(void *unused) {
    (void)unused;
    forx_worker_thread = 1;
    for (;;) {
        ForxTask *task = take_queued_task(1);
        if (task) execute_task(task);
    }
    return NULL;
}

static void start_workers(void) {
    for (size_t i = 0; i < sizeof(workers) / sizeof(workers[0]); ++i) {
        if (pthread_create(&workers[i], NULL, worker_main, NULL) == 0) {
            if (pthread_detach(workers[i]) == 0) ++worker_count;
            else {
                // A joinable worker is still usable; retaining its handle avoids
                // falsely reporting that no worker could be started.
                ++worker_count;
            }
        }
    }
}

void *forx_container_run(void *function, int argc, const uint64_t *args) {
    if (!function || argc < 0 || argc > 6) return NULL;
    if (pthread_once(&workers_once, start_workers) != 0 || worker_count == 0) return NULL;
    ForxTask *task = (ForxTask *)calloc(1, sizeof(ForxTask));
    if (!task) return NULL;
    if (pthread_mutex_init(&task->mutex, NULL) != 0) {
        free(task);
        return NULL;
    }
    if (pthread_cond_init(&task->condition, NULL) != 0) {
        pthread_mutex_destroy(&task->mutex);
        free(task);
        return NULL;
    }
    task->function = function;
    task->argc = argc;
    task->state = TASK_QUEUED;
    if (args && argc) memcpy(task->args, args, (size_t)argc * sizeof(uint64_t));
    if (forx_gc_add_root && forx_gc_add_root((const uintptr_t *)&task->result) != 0) {
        pthread_cond_destroy(&task->condition);
        pthread_mutex_destroy(&task->mutex);
        free(task);
        return NULL;
    }
    if (forx_gc_worker_enter) forx_gc_worker_enter();
    pthread_mutex_lock(&queue_mutex);
    if (queue_tail) queue_tail->next = task;
    else queue_head = task;
    queue_tail = task;
    pthread_cond_signal(&queue_condition);
    pthread_mutex_unlock(&queue_mutex);
    return task;
}

int forx_container_wait(void *handle) {
    ForxTask *task = (ForxTask *)handle;
    if (!task) return -1;
    pthread_mutex_lock(&task->mutex);
    while (task->state == TASK_QUEUED || task->state == TASK_RUNNING || task->state == TASK_COMPLETING) {
        if (!forx_worker_thread) {
            pthread_cond_wait(&task->condition, &task->mutex);
            continue;
        }
        pthread_mutex_unlock(&task->mutex);
        ForxTask *nested = take_queued_task(0);
        if (nested) execute_task(nested);
        pthread_mutex_lock(&task->mutex);
        if (!nested && (task->state == TASK_QUEUED || task->state == TASK_RUNNING || task->state == TASK_COMPLETING))
            wait_for_task_change(task);
    }
    int state = task->state;
    pthread_mutex_unlock(&task->mutex);
    return state == TASK_FINISHED ? 0 : 1;
}

int forx_container_is_running(void *handle) {
    ForxTask *task = (ForxTask *)handle;
    if (!task) return 0;
    pthread_mutex_lock(&task->mutex);
    int running = task->state == TASK_QUEUED || task->state == TASK_RUNNING || task->state == TASK_COMPLETING;
    pthread_mutex_unlock(&task->mutex);
    return running;
}

int forx_container_is_finished(void *handle) {
    ForxTask *task = (ForxTask *)handle;
    if (!task) return 0;
    pthread_mutex_lock(&task->mutex);
    int finished = task->state == TASK_FINISHED || task->state == TASK_CANCELLED;
    pthread_mutex_unlock(&task->mutex);
    return finished;
}

uint64_t forx_container_result(void *handle) {
    ForxTask *task = (ForxTask *)handle;
    if (!task) return 0;
    pthread_mutex_lock(&task->mutex);
    uint64_t result = task->result;
    pthread_mutex_unlock(&task->mutex);
    return result;
}

int forx_container_finish(void *handle, void *callback_ptr) {
    ForxTask *task = (ForxTask *)handle;
    ForxCallbackPointer callback_union;
    callback_union.opaque = callback_ptr;
    void (FORX_SYSV *callback)(void) = callback_union.callback;
    if (!task || !callback) return -1;
    int call_now = 0;
    pthread_mutex_lock(&task->mutex);
    if (task->callback_registered) { pthread_mutex_unlock(&task->mutex); return -2; }
    task->callback_registered = 1;
    if (task->state == TASK_FINISHED || task->state == TASK_CANCELLED) call_now = 1;
    else task->callback = callback;
    pthread_mutex_unlock(&task->mutex);
    if (call_now) callback();
    return 0;
}

int forx_container_cancel(void *handle) {
    ForxTask *task = (ForxTask *)handle;
    if (!task) return 0;
    pthread_mutex_lock(&task->mutex);
    int cancelled = 0;
    if (task->state == TASK_QUEUED) { task->cancel_requested = 1; cancelled = 1; }
    pthread_mutex_unlock(&task->mutex);
    return cancelled;
}

int forx_container_release(void *handle) {
    ForxTask *task = (ForxTask *)handle;
    if (!task) return 0;
    (void)forx_container_wait(task);
    if (forx_gc_remove_root) forx_gc_remove_root((const uintptr_t *)&task->result);
    pthread_mutex_destroy(&task->mutex);
    pthread_cond_destroy(&task->condition);
    free(task);
    return 0;
}
