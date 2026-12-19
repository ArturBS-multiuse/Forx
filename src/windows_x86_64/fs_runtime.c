#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include "windows_abi.h"
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* File handles are monotonically increasing opaque IDs and are never reused.
 * A stale handle therefore cannot alias a newly opened stream. */
typedef struct ForxFileEntry {
    uint64_t id;
    FILE *stream;
    unsigned active;
    int closing;
    pthread_mutex_t io_mutex;
    struct ForxFileEntry *next;
} ForxFileEntry;

static pthread_mutex_t files_mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t files_cond = PTHREAD_COND_INITIALIZER;
static ForxFileEntry *files_head;
static uint64_t files_next_id = UINT64_C(1);

/* fs.read returns a string value owned by the calling thread. It stays valid
 * until the next fs.read on that same thread or that thread exits. */
static pthread_key_t read_buffer_key;
static pthread_once_t read_buffer_once = PTHREAD_ONCE_INIT;
static int read_buffer_key_valid;

typedef struct ForxThreadReadBuffer {
    char *data;
    size_t capacity;
} ForxThreadReadBuffer;

static void destroy_read_buffer(void *ptr) {
    ForxThreadReadBuffer *buffer = (ForxThreadReadBuffer *)ptr;
    if (!buffer) return;
    free(buffer->data);
    free(buffer);
}
static void create_read_buffer_key(void) {
    read_buffer_key_valid = pthread_key_create(&read_buffer_key, destroy_read_buffer) == 0;
}
static ForxThreadReadBuffer *get_read_buffer(void) {
    if (pthread_once(&read_buffer_once, create_read_buffer_key) != 0 || !read_buffer_key_valid) return NULL;
    ForxThreadReadBuffer *buffer = (ForxThreadReadBuffer *)pthread_getspecific(read_buffer_key);
    if (!buffer) {
        buffer = (ForxThreadReadBuffer *)calloc(1, sizeof(*buffer));
        if (!buffer) return NULL;
        buffer->capacity = 4096;
        buffer->data = (char *)malloc(buffer->capacity);
        if (!buffer->data || pthread_setspecific(read_buffer_key, buffer) != 0) {
            free(buffer->data);
            free(buffer);
            return NULL;
        }
    }
    return buffer;
}

static ForxFileEntry *find_file_locked(uint64_t id) {
    for (ForxFileEntry *entry = files_head; entry; entry = entry->next)
        if (entry->id == id) return entry;
    return NULL;
}

static ForxFileEntry *acquire_file(uint64_t id) {
    if (!id) return NULL;
    pthread_mutex_lock(&files_mutex);
    ForxFileEntry *entry = find_file_locked(id);
    if (entry && !entry->closing) ++entry->active;
    else entry = NULL;
    pthread_mutex_unlock(&files_mutex);
    return entry;
}

static void release_file(ForxFileEntry *entry) {
    pthread_mutex_lock(&files_mutex);
    if (entry->active) --entry->active;
    if (entry->closing && entry->active == 0) pthread_cond_broadcast(&files_cond);
    pthread_mutex_unlock(&files_mutex);
}

uint64_t forx_fs_open(const char *path, const char *mode) {
    if (!path || !mode || !*path || !*mode) return 0;
    /* Reject embedded control characters in paths and modes. */
    for (const unsigned char *p = (const unsigned char *)path; *p; ++p)
        if (*p < 32 || *p == 127) return 0;
    for (const unsigned char *p = (const unsigned char *)mode; *p; ++p)
        if (*p < 32 || *p == 127) return 0;

    FILE *stream = fopen(path, mode);
    if (!stream) return 0;
    ForxFileEntry *entry = (ForxFileEntry *)calloc(1, sizeof(*entry));
    if (!entry) { fclose(stream); return 0; }
    if (pthread_mutex_init(&entry->io_mutex, NULL) != 0) {
        fclose(stream);
        free(entry);
        return 0;
    }

    pthread_mutex_lock(&files_mutex);
    if (files_next_id == 0 || files_next_id == UINT64_MAX) {
        pthread_mutex_unlock(&files_mutex);
        pthread_mutex_destroy(&entry->io_mutex);
        fclose(stream);
        free(entry);
        return 0;
    }
    entry->id = files_next_id++;
    entry->stream = stream;
    entry->next = files_head;
    files_head = entry;
    uint64_t id = entry->id;
    pthread_mutex_unlock(&files_mutex);
    return id;
}

int forx_fs_is_open(uint64_t id) {
    if (!id) return 0;
    pthread_mutex_lock(&files_mutex);
    ForxFileEntry *entry = find_file_locked(id);
    int result = entry && !entry->closing && entry->stream != NULL;
    pthread_mutex_unlock(&files_mutex);
    return result;
}

const char *forx_fs_read(uint64_t id, int64_t start_line, int64_t end_line) {
    if (!id || start_line < 0 || end_line < 0) return NULL;
    ForxFileEntry *entry = acquire_file(id);
    if (!entry) return NULL;
    ForxThreadReadBuffer *thread_buffer = get_read_buffer();
    if (!thread_buffer) { release_file(entry); return NULL; }

    pthread_mutex_lock(&entry->io_mutex);
    size_t used = 0;
    char *buffer = thread_buffer->data;
    size_t capacity = thread_buffer->capacity;

    const int64_t first = start_line > 0 ? start_line : 1;
    const int64_t last = end_line > 0 ? end_line : INT64_MAX;
    int64_t line = 1;
    int ch;
    while ((ch = fgetc(entry->stream)) != EOF) {
        if (line >= first && line <= last) {
            if (used >= 64U * 1024U * 1024U) {
                pthread_mutex_unlock(&entry->io_mutex);
                release_file(entry);
                return NULL;
            }
            if (used + 2 > capacity) {
                size_t next_capacity = capacity > (64U * 1024U * 1024U + 1U) / 2
                    ? 64U * 1024U * 1024U + 1U : capacity * 2;
                if (next_capacity <= capacity || next_capacity > 64U * 1024U * 1024U + 1U)
                    next_capacity = 64U * 1024U * 1024U + 1U;
                char *next = (char *)realloc(buffer, next_capacity);
                if (!next) {
                    pthread_mutex_unlock(&entry->io_mutex);
                    release_file(entry);
                    return NULL;
                }
                buffer = next;
                capacity = next_capacity;
                thread_buffer->data = buffer;
                thread_buffer->capacity = capacity;
            }
            buffer[used++] = (char)ch;
        }
        if (ch == '\n') {
            if (line < INT64_MAX) ++line;
            if (line > last) break;
        }
    }
    int read_failed = ferror(entry->stream);
    if (read_failed) clearerr(entry->stream);
    if (!read_failed) buffer[used] = '\0';
    thread_buffer->data = buffer;
    thread_buffer->capacity = capacity;
    pthread_mutex_unlock(&entry->io_mutex);
    release_file(entry);
    return read_failed ? NULL : buffer;
}

int64_t forx_fs_write(uint64_t id, const char *text) {
    if (!id || !text) return -1;
    ForxFileEntry *entry = acquire_file(id);
    if (!entry) return -1;
    pthread_mutex_lock(&entry->io_mutex);
    size_t length = strlen(text);
    size_t written = fwrite(text, 1, length, entry->stream);
    int failed = ferror(entry->stream);
    pthread_mutex_unlock(&entry->io_mutex);
    release_file(entry);
    if (failed || written > INT64_MAX) return -1;
    return (int64_t)written;
}

int64_t forx_fs_close(uint64_t id) {
    if (!id) return -1;
    pthread_mutex_lock(&files_mutex);
    ForxFileEntry **link = &files_head;
    while (*link && (*link)->id != id) link = &(*link)->next;
    if (!*link) { pthread_mutex_unlock(&files_mutex); return -1; }
    ForxFileEntry *entry = *link;
    entry->closing = 1;
    *link = entry->next;
    while (entry->active != 0) pthread_cond_wait(&files_cond, &files_mutex);
    pthread_mutex_unlock(&files_mutex);

    pthread_mutex_lock(&entry->io_mutex);
    FILE *stream = entry->stream;
    entry->stream = NULL;
    int result = stream ? fclose(stream) : EOF;
    pthread_mutex_unlock(&entry->io_mutex);
    pthread_mutex_destroy(&entry->io_mutex);
    free(entry);
    return result == 0 ? 0 : -1;
}
