#define _GNU_SOURCE
#include "windows_abi.h"
#include <pthread.h>
#include <setjmp.h>
#include <stdint.h>

// Exception handler chain is per-thread so traps in container workers cannot
// jump into another thread's stack frame.
_Thread_local void *__forx_handler_top = 0;

FORX_SYSV void *forx_handler_get(void) { return __forx_handler_top; }
FORX_SYSV void forx_handler_set(void *value) { __forx_handler_top = value; }
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define FORX_GC_METADATA_RESERVE (1024u * 1024u)
#define FORX_GC_INITIAL_THRESHOLD (1024u * 1024u)
#define FORX_GC_MAX_STACK_SCAN (64u * 1024u * 1024u)

typedef struct ForxDeferNode {
    void *function;
    size_t argc;
    uintptr_t args[6];
    struct ForxDeferNode *next;
} ForxDeferNode;

static _Thread_local ForxDeferNode *forx_defer_top;
_Static_assert(sizeof(void *) == sizeof(void (*)(void)), "Forx defer trampoline requires equal object/function pointer sizes");

void forx_gc_free(void *ptr);
void forx_gc_shutdown(void);

typedef struct ForxGcBlock {
    void *base;
    size_t size;
    unsigned marked : 1;
    unsigned pinned : 1;
    unsigned metadata_dynamic : 1;
    struct ForxGcBlock *next;
    struct ForxGcBlock *free_next;
} ForxGcBlock;

static pthread_mutex_t gc_mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_t gc_main_thread;
static uintptr_t gc_stack_high;
static unsigned char *gc_metadata_pool;
static size_t gc_metadata_used;
static ForxGcBlock *gc_blocks;
static ForxGcBlock *gc_free_blocks;
static size_t gc_live_bytes;
static size_t gc_live_objects;
static size_t gc_threshold = FORX_GC_INITIAL_THRESHOLD;
static size_t gc_active_tasks;
static int gc_initialized;

__attribute__((constructor)) static void forx_gc_capture_initial_stack(void) {
    volatile unsigned char marker = 0;
    gc_stack_high = (uintptr_t)&marker;
    gc_main_thread = pthread_self();
}

static ForxGcBlock *gc_new_record_locked(void) {
    if (gc_free_blocks) {
        ForxGcBlock *node = gc_free_blocks;
        gc_free_blocks = node->free_next;
        memset(node, 0, sizeof(*node));
        return node;
    }
    if (gc_metadata_pool && gc_metadata_used + sizeof(ForxGcBlock) <= FORX_GC_METADATA_RESERVE) {
        uintptr_t start = (uintptr_t)gc_metadata_pool + gc_metadata_used;
        uintptr_t aligned = (start + _Alignof(ForxGcBlock) - 1) & ~((uintptr_t)_Alignof(ForxGcBlock) - 1);
        size_t next = (size_t)(aligned - (uintptr_t)gc_metadata_pool) + sizeof(ForxGcBlock);
        if (next <= FORX_GC_METADATA_RESERVE) {
            gc_metadata_used = next;
            ForxGcBlock *node = (ForxGcBlock *)aligned;
            memset(node, 0, sizeof(*node));
            return node;
        }
    }
    ForxGcBlock *node = (ForxGcBlock *)calloc(1, sizeof(*node));
    if (node) node->metadata_dynamic = 1;
    return node;
}

static void gc_recycle_record_locked(ForxGcBlock *node) {
    if (!node) return;
    if (node->metadata_dynamic) {
        free(node);
    } else {
        node->base = NULL;
        node->size = 0;
        node->marked = 0;
        node->pinned = 0;
        node->free_next = gc_free_blocks;
        gc_free_blocks = node;
    }
}

static ForxGcBlock *gc_find_exact_locked(void *ptr) {
    for (ForxGcBlock *node = gc_blocks; node; node = node->next)
        if (node->base == ptr) return node;
    return NULL;
}

static ForxGcBlock *gc_find_containing_locked(uintptr_t value) {
    for (ForxGcBlock *node = gc_blocks; node; node = node->next) {
        if (!node->base || node->size == 0) continue;
        uintptr_t base = (uintptr_t)node->base;
        if (value >= base && value - base < node->size) return node;
    }
    return NULL;
}

static void gc_mark_candidate_locked(uintptr_t value, ForxGcBlock **queue, size_t *tail) {
    ForxGcBlock *node = gc_find_containing_locked(value);
    if (node && !node->marked) {
        node->marked = 1;
        queue[(*tail)++] = node;
    }
}

static int gc_is_main_thread(void) {
    return pthread_equal(pthread_self(), gc_main_thread) != 0;
}

static size_t gc_collect_locked(uintptr_t stack_low) {
    if (!gc_initialized || !gc_is_main_thread() || gc_active_tasks != 0 || gc_stack_high <= stack_low ||
        gc_stack_high - stack_low > FORX_GC_MAX_STACK_SCAN)
        return 0;

    size_t count = gc_live_objects;
    ForxGcBlock **queue = (ForxGcBlock **)malloc((count ? count : 1) * sizeof(*queue));
    if (!queue) return 0;
    for (ForxGcBlock *node = gc_blocks; node; node = node->next) {
        node->marked = node->pinned ? 1u : 0u;
    }

    size_t tail = 0;
    for (ForxGcBlock *node = gc_blocks; node; node = node->next)
        if (node->marked) queue[tail++] = node;

    /* Save register roots as well as scanning the active stack. A managed
       pointer may be live only in a callee-saved register at this call site;
       a stack-only scan could otherwise reclaim it prematurely. */
    jmp_buf register_roots;
    (void)setjmp(register_roots);
    const unsigned char *register_bytes = (const unsigned char *)&register_roots;
    for (size_t offset = 0; offset + sizeof(uintptr_t) <= sizeof(register_roots);
         offset += sizeof(uintptr_t)) {
        uintptr_t candidate = 0;
        memcpy(&candidate, register_bytes + offset, sizeof(candidate));
        gc_mark_candidate_locked(candidate, queue, &tail);
    }

    uintptr_t low = stack_low & ~(uintptr_t)(sizeof(uintptr_t) - 1);
    uintptr_t high = gc_stack_high & ~(uintptr_t)(sizeof(uintptr_t) - 1);
    for (uintptr_t cursor = low; cursor <= high && high - cursor >= sizeof(uintptr_t);
         cursor += sizeof(uintptr_t)) {
        uintptr_t candidate = 0;
        memcpy(&candidate, (const void *)cursor, sizeof(candidate));
        gc_mark_candidate_locked(candidate, queue, &tail);
    }
    for (ForxDeferNode *deferred = forx_defer_top; deferred; deferred = deferred->next)
        for (size_t i = 0; i < deferred->argc && i < 6; ++i)
            gc_mark_candidate_locked(deferred->args[i], queue, &tail);

    for (size_t index = 0; index < tail; ++index) {
        ForxGcBlock *owner = queue[index];
        uintptr_t begin = (uintptr_t)owner->base;
        uintptr_t end = begin + owner->size;
        for (uintptr_t cursor = begin; cursor + sizeof(uintptr_t) <= end; cursor += sizeof(uintptr_t)) {
            uintptr_t candidate = 0;
            memcpy(&candidate, (const void *)cursor, sizeof(candidate));
            gc_mark_candidate_locked(candidate, queue, &tail);
        }
    }
    free(queue);

    size_t freed_bytes = 0;
    ForxGcBlock **link = &gc_blocks;
    while (*link) {
        ForxGcBlock *node = *link;
        if (!node->marked && !node->pinned) {
            *link = node->next;
            if (node->base) {
                free(node->base);
                freed_bytes += node->size;
                gc_live_bytes -= node->size;
                if (gc_live_objects) --gc_live_objects;
            }
            gc_recycle_record_locked(node);
        } else {
            node->marked = 0;
            link = &node->next;
        }
    }
    size_t next_threshold = gc_live_bytes > (SIZE_MAX / 2) ? SIZE_MAX : gc_live_bytes * 2;
    if (next_threshold < FORX_GC_INITIAL_THRESHOLD) next_threshold = FORX_GC_INITIAL_THRESHOLD;
    gc_threshold = next_threshold;
    return freed_bytes;
}

static void gc_maybe_collect(void) {
    if (!gc_is_main_thread()) return;
    volatile unsigned char stack_marker = 0;
    pthread_mutex_lock(&gc_mutex);
    if (gc_initialized && gc_live_bytes > gc_threshold)
        (void)gc_collect_locked((uintptr_t)&stack_marker);
    pthread_mutex_unlock(&gc_mutex);
}

void forx_gc_init(void) {
    pthread_mutex_lock(&gc_mutex);
    if (!gc_initialized) {
        gc_metadata_pool = (unsigned char *)malloc(FORX_GC_METADATA_RESERVE);
        if (gc_metadata_pool) memset(gc_metadata_pool, 0, FORX_GC_METADATA_RESERVE);
        gc_main_thread = pthread_self();
        gc_initialized = 1;
        (void)atexit(forx_gc_shutdown);
    }
    pthread_mutex_unlock(&gc_mutex);
}

void *forx_gc_alloc(size_t size) {
    if (!gc_initialized) forx_gc_init();
    if (size == 0) size = 1;
    gc_maybe_collect();
    void *ptr = malloc(size);
    if (!ptr) return NULL;
    pthread_mutex_lock(&gc_mutex);
    ForxGcBlock *node = gc_new_record_locked();
    if (!node) {
        pthread_mutex_unlock(&gc_mutex);
        free(ptr);
        return NULL;
    }
    if (size > SIZE_MAX - gc_live_bytes || gc_live_objects == SIZE_MAX) {
        gc_recycle_record_locked(node);
        pthread_mutex_unlock(&gc_mutex);
        free(ptr);
        return NULL;
    }
    node->base = ptr;
    node->size = size;
    node->pinned = gc_is_main_thread() ? 0u : 1u;
    node->next = gc_blocks;
    gc_blocks = node;
    gc_live_bytes += size;
    ++gc_live_objects;
    pthread_mutex_unlock(&gc_mutex);
    return ptr;
}

void *forx_gc_calloc(size_t count, size_t size) {
    if (size && count > SIZE_MAX / size) return NULL;
    size_t total = count * size;
    void *ptr = forx_gc_alloc(total);
    if (ptr) memset(ptr, 0, total ? total : 1);
    return ptr;
}

void *forx_gc_realloc(void *ptr, size_t size) {
    if (!ptr) return forx_gc_alloc(size);
    if (size == 0) {
        forx_gc_free(ptr);
        return NULL;
    }
    if (!gc_initialized) forx_gc_init();
    pthread_mutex_lock(&gc_mutex);
    ForxGcBlock *node = gc_find_exact_locked(ptr);
    if (!node) {
        pthread_mutex_unlock(&gc_mutex);
        return NULL;
    }
    const size_t old_size = node->size;
    void *replacement = realloc(ptr, size);
    if (!replacement) {
        pthread_mutex_unlock(&gc_mutex);
        return NULL;
    }
    node->base = replacement;
    node->size = size;
    if (size >= old_size) gc_live_bytes += size - old_size;
    else gc_live_bytes -= old_size - size;
    pthread_mutex_unlock(&gc_mutex);
    gc_maybe_collect();
    return replacement;
}

void forx_gc_free(void *ptr) {
    if (!ptr) return;
    pthread_mutex_lock(&gc_mutex);
    ForxGcBlock **link = &gc_blocks;
    while (*link && (*link)->base != ptr) link = &(*link)->next;
    if (*link) {
        ForxGcBlock *node = *link;
        *link = node->next;
        if (node->base) free(node->base);
        if (gc_live_bytes >= node->size) gc_live_bytes -= node->size;
        if (gc_live_objects) --gc_live_objects;
        gc_recycle_record_locked(node);
    }
    pthread_mutex_unlock(&gc_mutex);
}

void forx_gc_worker_enter(void) {
    pthread_mutex_lock(&gc_mutex);
    ++gc_active_tasks;
    pthread_mutex_unlock(&gc_mutex);
}

void forx_gc_worker_leave(void) {
    pthread_mutex_lock(&gc_mutex);
    if (gc_active_tasks > 0) --gc_active_tasks;
    pthread_mutex_unlock(&gc_mutex);
}

int64_t forx_gc_collect(void) {
    volatile unsigned char stack_marker = 0;
    pthread_mutex_lock(&gc_mutex);
    size_t before = gc_live_objects;
    (void)gc_collect_locked((uintptr_t)&stack_marker);
    size_t after = gc_live_objects;
    pthread_mutex_unlock(&gc_mutex);
    return (int64_t)(before - after);
}

int64_t forx_gc_bytes(void) {
    pthread_mutex_lock(&gc_mutex);
    size_t value = gc_live_bytes;
    pthread_mutex_unlock(&gc_mutex);
    return (int64_t)value;
}

int64_t forx_gc_objects(void) {
    pthread_mutex_lock(&gc_mutex);
    size_t value = gc_live_objects;
    pthread_mutex_unlock(&gc_mutex);
    return (int64_t)value;
}

void *forx_defer_mark(void) {
    return (void *)forx_defer_top;
}

void forx_defer_push(void *function, size_t argc, const uintptr_t *args) {
    if (!function || argc > 6) return;
    ForxDeferNode *node = (ForxDeferNode *)calloc(1, sizeof(*node));
    if (!node) abort();
    node->function = function;
    node->argc = argc;
    for (size_t i = 0; i < argc; ++i) node->args[i] = args[i];
    node->next = forx_defer_top;
    forx_defer_top = node;
}

static void forx_defer_invoke(ForxDeferNode *node) {
    uintptr_t a[6] = {0, 0, 0, 0, 0, 0};
    for (size_t i = 0; i < node->argc; ++i) a[i] = node->args[i];
    switch (node->argc) {
        case 0: { void (FORX_SYSV *fn)(void); memcpy(&fn, &node->function, sizeof(fn)); fn(); break; }
        case 1: { void (FORX_SYSV *fn)(uintptr_t); memcpy(&fn, &node->function, sizeof(fn)); fn(a[0]); break; }
        case 2: { void (FORX_SYSV *fn)(uintptr_t, uintptr_t); memcpy(&fn, &node->function, sizeof(fn)); fn(a[0], a[1]); break; }
        case 3: { void (FORX_SYSV *fn)(uintptr_t, uintptr_t, uintptr_t); memcpy(&fn, &node->function, sizeof(fn)); fn(a[0], a[1], a[2]); break; }
        case 4: { void (FORX_SYSV *fn)(uintptr_t, uintptr_t, uintptr_t, uintptr_t); memcpy(&fn, &node->function, sizeof(fn)); fn(a[0], a[1], a[2], a[3]); break; }
        case 5: { void (FORX_SYSV *fn)(uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t); memcpy(&fn, &node->function, sizeof(fn)); fn(a[0], a[1], a[2], a[3], a[4]); break; }
        case 6: { void (FORX_SYSV *fn)(uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t); memcpy(&fn, &node->function, sizeof(fn)); fn(a[0], a[1], a[2], a[3], a[4], a[5]); break; }
        default: break;
    }
}

void forx_defer_run(void *mark) {
    ForxDeferNode *stop = (ForxDeferNode *)mark;
    while (forx_defer_top != stop) {
        ForxDeferNode *node = forx_defer_top;
        if (!node) break;
        forx_defer_top = node->next;
        forx_defer_invoke(node);
        free(node);
    }
}

void forx_gc_shutdown(void) {
    while (forx_defer_top) {
        ForxDeferNode *node = forx_defer_top;
        forx_defer_top = node->next;
        free(node);
    }
    pthread_mutex_lock(&gc_mutex);
    if (gc_active_tasks != 0) {
        // The process is exiting while worker tasks are still active. Leave the
        // registry and managed blocks to the OS rather than racing live workers.
        pthread_mutex_unlock(&gc_mutex);
        return;
    }
    ForxGcBlock *node = gc_blocks;
    while (node) {
        ForxGcBlock *next = node->next;
        free(node->base);
        if (node->metadata_dynamic) free(node);
        node = next;
    }
    gc_blocks = NULL;
    gc_free_blocks = NULL;
    gc_live_bytes = 0;
    gc_live_objects = 0;
    gc_active_tasks = 0;
    free(gc_metadata_pool);
    gc_metadata_pool = NULL;
    gc_metadata_used = 0;
    gc_threshold = FORX_GC_INITIAL_THRESHOLD;
    gc_initialized = 0;
    pthread_mutex_unlock(&gc_mutex);
}
