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
#include <ctype.h>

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

typedef struct ForxGcRoot {
    const uintptr_t *slot;
    struct ForxGcRoot *next;
} ForxGcRoot;

static ForxGcRoot *gc_roots;

typedef struct ForxGcBlock {
    void *base;
    size_t size;
    unsigned marked : 1;
    unsigned pinned : 1;
    unsigned worker_pinned : 1;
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
static _Thread_local unsigned gc_worker_depth;
static int gc_initialized;

int forx_gc_add_root(const uintptr_t *slot) {
    if (!slot) return -1;
    ForxGcRoot *root = (ForxGcRoot *)malloc(sizeof(*root));
    if (!root) return -1;
    root->slot = slot;
    pthread_mutex_lock(&gc_mutex);
    root->next = gc_roots;
    gc_roots = root;
    pthread_mutex_unlock(&gc_mutex);
    return 0;
}

void forx_gc_remove_root(const uintptr_t *slot) {
    if (!slot) return;
    pthread_mutex_lock(&gc_mutex);
    ForxGcRoot **link = &gc_roots;
    while (*link && (*link)->slot != slot) link = &(*link)->next;
    if (*link) {
        ForxGcRoot *root = *link;
        *link = root->next;
        free(root);
    }
    pthread_mutex_unlock(&gc_mutex);
}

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
        node->worker_pinned = 0;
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

    /* Task result slots live outside the managed heap and remain roots until
       their Future/ContRun handle is released. */
    for (ForxGcRoot *root = gc_roots; root; root = root->next) {
        uintptr_t candidate = __atomic_load_n(root->slot, __ATOMIC_ACQUIRE);
        gc_mark_candidate_locked(candidate, queue, &tail);
    }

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
    node->worker_pinned = gc_worker_depth != 0;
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

/* Called only while user code for a Forx task is executing on a worker. */
void forx_gc_worker_begin(void) {
    ++gc_worker_depth;
}

void forx_gc_worker_end(void) {
    if (gc_worker_depth != 0) --gc_worker_depth;
}

void forx_gc_worker_leave(void) {
    pthread_mutex_lock(&gc_mutex);
    if (gc_active_tasks > 0) --gc_active_tasks;
    /*
     * Collection is suspended while any worker task is queued or running.
     * Once the final task exits, worker stack roots are no longer live, so
     * worker-created allocations can be traced normally instead of pinned
     * until process shutdown. Future results remain protected by registered roots.
     */
    if (gc_active_tasks == 0) {
        for (ForxGcBlock *node = gc_blocks; node; node = node->next) {
            if (node->worker_pinned) {
                node->pinned = 0;
                node->worker_pinned = 0;
            }
        }
    }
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
    while (gc_roots) {
        ForxGcRoot *root = gc_roots;
        gc_roots = root->next;
        free(root);
    }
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


/* Builtin string and string.regex runtime. String offsets are UTF-8 byte offsets;
 * the current language string model is NUL-terminated and does not expose a
 * Unicode code-point iterator yet. */
static const char *forx_string_safe(const char *value) { return value ? value : ""; }

static char *forx_string_copy(const char *value, size_t length) {
    char *result = (char *)forx_gc_alloc(length + 1);
    if (!result) return NULL;
    if (length) memcpy(result, value, length);
    result[length] = '\0';
    return result;
}

int64_t forx_string_length(const char *value) {
    return (int64_t)strlen(forx_string_safe(value));
}

int64_t forx_string_contains(const char *value, const char *needle) {
    return strstr(forx_string_safe(value), forx_string_safe(needle)) != NULL;
}

int64_t forx_string_starts_with(const char *value, const char *prefix) {
    value = forx_string_safe(value);
    prefix = forx_string_safe(prefix);
    size_t n = strlen(prefix);
    return strncmp(value, prefix, n) == 0;
}

int64_t forx_string_ends_with(const char *value, const char *suffix) {
    value = forx_string_safe(value);
    suffix = forx_string_safe(suffix);
    size_t value_length = strlen(value), suffix_length = strlen(suffix);
    return suffix_length <= value_length &&
           memcmp(value + value_length - suffix_length, suffix, suffix_length) == 0;
}

char *forx_string_to_lower(const char *value) {
    value = forx_string_safe(value);
    size_t length = strlen(value);
    char *result = forx_string_copy(value, length);
    if (!result) return NULL;
    for (size_t i = 0; i < length; ++i)
        result[i] = (char)tolower((unsigned char)result[i]);
    return result;
}

char *forx_string_to_upper(const char *value) {
    value = forx_string_safe(value);
    size_t length = strlen(value);
    char *result = forx_string_copy(value, length);
    if (!result) return NULL;
    for (size_t i = 0; i < length; ++i)
        result[i] = (char)toupper((unsigned char)result[i]);
    return result;
}

char *forx_string_trim(const char *value) {
    value = forx_string_safe(value);
    const unsigned char *begin = (const unsigned char *)value;
    while (*begin && isspace(*begin)) ++begin;
    const unsigned char *end = (const unsigned char *)value + strlen(value);
    while (end > begin && isspace(end[-1])) --end;
    return forx_string_copy((const char *)begin, (size_t)(end - begin));
}

char *forx_string_substring(const char *value, int64_t start, int64_t count) {
    value = forx_string_safe(value);
    if (start < 0 || count < 0) return forx_string_copy("", 0);
    size_t length = strlen(value);
    size_t offset = (uint64_t)start > length ? length : (size_t)start;
    size_t available = length - offset;
    size_t take = (uint64_t)count > available ? available : (size_t)count;
    return forx_string_copy(value + offset, take);
}

char *forx_string_replace(const char *value, const char *old_text, const char *new_text) {
    value = forx_string_safe(value);
    old_text = forx_string_safe(old_text);
    new_text = forx_string_safe(new_text);
    size_t source_length = strlen(value), old_length = strlen(old_text), new_length = strlen(new_text);
    if (old_length == 0) return forx_string_copy(value, source_length);

    size_t count = 0;
    const char *cursor = value;
    while ((cursor = strstr(cursor, old_text)) != NULL) {
        ++count;
        cursor += old_length;
    }
    if (count == 0) return forx_string_copy(value, source_length);
    if (new_length > old_length && count > (SIZE_MAX - source_length - 1) / (new_length - old_length))
        return NULL;
    size_t output_length = new_length >= old_length
        ? source_length + count * (new_length - old_length)
        : source_length - count * (old_length - new_length);
    char *result = (char *)forx_gc_alloc(output_length + 1);
    if (!result) return NULL;
    char *out = result;
    cursor = value;
    const char *match = NULL;
    while ((match = strstr(cursor, old_text)) != NULL) {
        size_t prefix_length = (size_t)(match - cursor);
        memcpy(out, cursor, prefix_length); out += prefix_length;
        memcpy(out, new_text, new_length); out += new_length;
        cursor = match + old_length;
    }
    size_t tail_length = strlen(cursor);
    memcpy(out, cursor, tail_length); out += tail_length;
    *out = '\0';
    return result;
}

/* String-to-array helpers used by the builtin str module. Dynamic arrays
 * store their element count in the 8-byte header immediately before data. */
static void **forx_string_array_allocate(size_t count) {
    if (count > (SIZE_MAX / sizeof(uintptr_t)) - 1) return NULL;
    uintptr_t *storage = (uintptr_t *)forx_gc_calloc(count + 1, sizeof(uintptr_t));
    if (!storage) return NULL;
    storage[0] = (uintptr_t)count;
    return (void **)(storage + 1);
}

FORX_SYSV char **forx_string_split_all_chars(const char *value) {
    value = forx_string_safe(value);
    const size_t length = strlen(value);
    char **items = (char **)forx_string_array_allocate(length);
    if (!items && length != 0) return NULL;
    for (size_t i = 0; i < length; ++i) {
        char *character = (char *)forx_gc_alloc(2);
        if (!character) return NULL;
        character[0] = value[i];
        character[1] = '\0';
        items[i] = character;
    }
    return items;
}

/* str.split uses LF as the line separator, preserves empty lines, and accepts
 * CRLF input by excluding the CR immediately before each LF. */
FORX_SYSV char **forx_string_split(const char *value) {
    value = forx_string_safe(value);
    const size_t length = strlen(value);
    size_t count = 1;
    for (size_t i = 0; i < length; ++i)
        if (value[i] == '\n') ++count;
    char **items = (char **)forx_string_array_allocate(count);
    if (!items) return NULL;
    size_t item = 0, begin = 0;
    for (size_t i = 0; i <= length; ++i) {
        if (i != length && value[i] != '\n') continue;
        size_t end = i;
        if (end > begin && value[end - 1] == '\r') --end;
        const size_t partLength = end - begin;
        char *line = (char *)forx_gc_alloc(partLength + 1);
        if (!line) return NULL;
        if (partLength) memcpy(line, value + begin, partLength);
        line[partLength] = '\0';
        items[item++] = line;
        begin = i + 1;
    }
    return items;
}

/* The regex subset is deliberately deterministic and bounded: literals,
 * escaped character classes (\\d, \\w, \\s and uppercase negations), dot,
 * bracket classes/ranges, ^/$ anchors, and greedy *, +, ? quantifiers.
 * Every operation has a step budget to prevent pathological backtracking. */
static int forx_rx_class_token(const char **cursor, unsigned char value) {
    const unsigned char *p = (const unsigned char *)*cursor;
    if (*p == '\\' && p[1]) {
        unsigned char escape = p[1];
        *cursor += 2;
        if (escape == 'd' || escape == 'D') {
            int digit = value >= '0' && value <= '9';
            return escape == 'd' ? digit : !digit;
        }
        if (escape == 'w' || escape == 'W') {
            int word = isalnum(value) || value == '_';
            return escape == 'w' ? word : !word;
        }
        if (escape == 's' || escape == 'S') {
            int space = isspace(value) != 0;
            return escape == 's' ? space : !space;
        }
        if (escape == 'n') return value == '\n';
        if (escape == 'r') return value == '\r';
        if (escape == 't') return value == '\t';
        return value == escape;
    }
    if (*p) {
        ++*cursor;
        return value == *p;
    }
    return 0;
}

static int forx_rx_atom(const char *pattern, unsigned char value, const char **next, int *valid) {
    *valid = 1;
    if (!pattern || !*pattern) { *next = pattern; return 0; }
    if (*pattern == '.') { *next = pattern + 1; return value != '\n'; }
    if (*pattern == '\\') {
        if (!pattern[1]) { *valid = 0; *next = pattern + 1; return 0; }
        *next = pattern + 2;
        switch (pattern[1]) {
            case 'd': return value >= '0' && value <= '9';
            case 'D': return !(value >= '0' && value <= '9');
            case 'w': return isalnum(value) || value == '_';
            case 'W': return !(isalnum(value) || value == '_');
            case 's': return isspace(value) != 0;
            case 'S': return isspace(value) == 0;
            case 'n': return value == '\n';
            case 'r': return value == '\r';
            case 't': return value == '\t';
            default: return value == (unsigned char)pattern[1];
        }
    }
    if (*pattern == '[') {
        const char *cursor = pattern + 1;
        int negate = 0, matched = 0, closed = 0;
        if (*cursor == '^') { negate = 1; ++cursor; }
        while (*cursor) {
            if (*cursor == ']' && cursor != pattern + 1) { ++cursor; closed = 1; break; }
            const char *token_start = cursor;
            int first_matches = forx_rx_class_token(&cursor, value);
            if (first_matches) matched = 1;
            if (cursor == token_start) break;
            if (cursor[0] == '-' && cursor[1] && cursor[1] != ']') {
                unsigned char low = (unsigned char)token_start[0];
                if (token_start[0] == '\\' && token_start[1]) low = (unsigned char)token_start[1];
                cursor++;
                unsigned char high = (unsigned char)*cursor++;
                if (low <= value && value <= high) matched = 1;
            }
        }
        if (!closed) { *valid = 0; *next = cursor; return 0; }
        *next = cursor;
        return negate ? !matched : matched;
    }
    *next = pattern + 1;
    return value == (unsigned char)*pattern;
}

static int forx_rx_here(const char *pattern, const char *text, const char **end,
                        size_t *budget) {
    if (*budget == 0) return 0;
    --*budget;
    if (!*pattern) { *end = text; return 1; }
    if (*pattern == '$' && pattern[1] == '\0') {
        if (*text == '\0') { *end = text; return 1; }
        return 0;
    }

    const char *after_atom = NULL;
    int valid = 1;
    int atom_matches = forx_rx_atom(pattern, (unsigned char)*text, &after_atom, &valid);
    if (!valid || !after_atom) return 0;
    int current_matches = *text && atom_matches;
    char quantifier = *after_atom;
    if (quantifier == '*' || quantifier == '+' || quantifier == '?') {
        const char *after_quantifier = after_atom + 1;
        const char *scan = text;
        if (quantifier == '+' && !current_matches) return 0;
        if (quantifier == '+' || quantifier == '*') {
            while (*scan && *budget) {
                const char *unused = NULL; int atom_valid = 1;
                if (!forx_rx_atom(pattern, (unsigned char)*scan, &unused, &atom_valid) || !atom_valid) break;
                ++scan; --*budget;
            }
            if (quantifier == '+') {
                const char *candidate = scan;
                while (candidate > text) {
                    if (forx_rx_here(after_quantifier, candidate, end, budget)) return 1;
                    --candidate;
                    if (*budget == 0) break;
                }
            } else {
                const char *candidate = scan;
                for (;;) {
                    if (forx_rx_here(after_quantifier, candidate, end, budget)) return 1;
                    if (candidate == text || *budget == 0) break;
                    --candidate;
                }
            }
            return 0;
        }
        if (current_matches && forx_rx_here(after_quantifier, text + 1, end, budget)) return 1;
        return forx_rx_here(after_quantifier, text, end, budget);
    }
    if (!current_matches) return 0;
    return forx_rx_here(after_atom, text + 1, end, budget);
}

static int forx_rx_find(const char *value, const char *pattern, size_t from,
                        const char **match_start, const char **match_end) {
    value = forx_string_safe(value);
    pattern = forx_string_safe(pattern);
    if (strlen(pattern) > 4096) return 0;
    size_t length = strlen(value);
    if (from > length) return 0;
    int anchored = pattern[0] == '^';
    if (anchored && from != 0) return 0;
    const char *body = anchored ? pattern + 1 : pattern;
    const char *candidate = value + from;
    size_t budget = 1000000;
    for (;;) {
        const char *end = NULL;
        if (forx_rx_here(body, candidate, &end, &budget)) {
            *match_start = candidate;
            *match_end = end;
            return 1;
        }
        if (anchored || candidate == value + length || budget == 0) break;
        ++candidate;
    }
    return 0;
}

int64_t forx_string_regex_match(const char *value, const char *pattern) {
    value = forx_string_safe(value);
    const char *begin = NULL, *end = NULL;
    return forx_rx_find(value, pattern, 0, &begin, &end) &&
           begin == value && end == value + strlen(value);
}

int64_t forx_string_regex_search(const char *value, const char *pattern) {
    const char *begin = NULL, *end = NULL;
    return forx_rx_find(value, pattern, 0, &begin, &end);
}

char *forx_string_regex_replace(const char *value, const char *pattern, const char *replacement) {
    value = forx_string_safe(value);
    replacement = forx_string_safe(replacement);
    size_t source_length = strlen(value), replacement_length = strlen(replacement);
    if (replacement_length > SIZE_MAX - 16 ||
        source_length > SIZE_MAX - replacement_length - 16) return NULL;
    size_t capacity = source_length + replacement_length + 16;
    char *buffer = (char *)malloc(capacity);
    if (!buffer) return NULL;
    size_t output_length = 0, cursor_offset = 0;
    for (;;) {
        const char *begin = NULL, *end = NULL;
        if (!forx_rx_find(value, pattern, cursor_offset, &begin, &end)) break;
        size_t prefix_length = (size_t)(begin - (value + cursor_offset));
        size_t needed = output_length + prefix_length + replacement_length + source_length + 2;
        if (needed > capacity) {
            size_t new_capacity = capacity;
            while (new_capacity < needed && new_capacity <= SIZE_MAX / 2) new_capacity *= 2;
            if (new_capacity < needed) { free(buffer); return NULL; }
            char *grown = (char *)realloc(buffer, new_capacity);
            if (!grown) { free(buffer); return NULL; }
            buffer = grown; capacity = new_capacity;
        }
        memcpy(buffer + output_length, value + cursor_offset, prefix_length);
        output_length += prefix_length;
        memcpy(buffer + output_length, replacement, replacement_length);
        output_length += replacement_length;
        size_t start_offset = (size_t)(begin - value);
        size_t end_offset = (size_t)(end - value);
        if (end_offset == start_offset) {
            if (end_offset >= source_length) { cursor_offset = source_length; break; }
            buffer[output_length++] = value[end_offset];
            cursor_offset = end_offset + 1;
        } else {
            cursor_offset = end_offset;
        }
        if (cursor_offset > source_length) break;
    }
    if (output_length + source_length - cursor_offset + 1 > capacity) {
        size_t required = output_length + source_length - cursor_offset + 1;
        char *grown = (char *)realloc(buffer, required);
        if (!grown) { free(buffer); return NULL; }
        buffer = grown;
    }
    memcpy(buffer + output_length, value + cursor_offset, source_length - cursor_offset);
    output_length += source_length - cursor_offset;
    buffer[output_length] = '\0';
    char *result = forx_string_copy(buffer, output_length);
    free(buffer);
    return result;
}
