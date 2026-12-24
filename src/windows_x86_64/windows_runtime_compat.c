#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>
#include <math.h>
#include <time.h>
#include "windows_abi.h"

/* The public runtime implementations use the native Microsoft x64 ABI. */
extern void forx_gc_init(void);
extern void forx_gc_shutdown(void);
extern void *forx_gc_alloc(size_t);
extern void *forx_gc_calloc(size_t, size_t);
extern void *forx_gc_realloc(void *, size_t);
extern void forx_gc_free(void *);
extern int64_t forx_gc_collect(void);
extern int64_t forx_gc_bytes(void);
extern int64_t forx_gc_objects(void);
extern void *forx_defer_mark(void);
extern void forx_defer_push(void *, size_t, const uintptr_t *);
extern void forx_defer_run(void *);
extern void forx_gc_worker_enter(void);
extern void forx_gc_worker_leave(void);

extern uint64_t forx_fs_open(const char *, const char *);
extern int forx_fs_is_open(uint64_t);
extern const char *forx_fs_read(uint64_t, int64_t, int64_t);
extern int64_t forx_fs_write(uint64_t, const char *);
extern int64_t forx_fs_close(uint64_t);

extern void *forx_container_run(void *, int, const uint64_t *);
extern int forx_container_wait(void *);
extern int forx_container_is_running(void *);
extern int forx_container_is_finished(void *);
extern uint64_t forx_container_result(void *);
extern int forx_container_finish(void *, void *);
extern int forx_container_when(void *, void *, void *);
extern int forx_container_when_wait_all(void);
extern int forx_container_cancel(void *);
extern int forx_container_release(void *);

extern int64_t forx_net_connect_host(const char *, int, int);
extern int64_t forx_net_udp_connect_host(const char *, int, int);
extern int64_t forx_net_socket6(int);
extern int64_t forx_net_bind_host(int, const char *, int, int);
extern int64_t forx_net_send_to(int, const char *, int, void *, int, int);
extern int64_t forx_net_recv_from(int, void *, int);
extern int64_t forx_net_shutdown(int);
extern int64_t forx_net_send_all(int, const void *, int);
extern int64_t forx_tls_client(int, const char *);
extern int64_t forx_tls_server(int, const char *, const char *);
extern int64_t forx_tls_read(int64_t, void *, int);
extern int64_t forx_tls_write(int64_t, const void *, int);
extern int64_t forx_tls_close(int64_t);
extern int64_t forx_ws_accept(int, const char *);
extern int64_t forx_ws_connect(int, const char *, const char *);
extern int64_t forx_ws_write_client(int, const void *, int);
extern int64_t forx_ws_write(int, const void *, int);
extern int64_t forx_ws_read(int, void *, int);
extern int64_t forx_http_parse(const char *, int);
extern const char *forx_http_method(int64_t);
extern const char *forx_http_path(int64_t);
extern const char *forx_http_body(int64_t);
extern const char *forx_http_header(int64_t, const char *);
extern int64_t forx_http_request_free(int64_t);
extern int64_t forx_http_send_request(int, const char *, const char *, const char *, void *, int);
extern int64_t forx_http_route_add(const char *, const char *, int, const char *);
extern int64_t forx_http_respond_full(int, int, const char *);
extern int64_t forx_http_dispatch(int, const char *, const char *);
extern int64_t forx_http_use_header(const char *, const char *);

extern int64_t forx_string_length(const char *);
extern int64_t forx_string_contains(const char *, const char *);
extern int64_t forx_string_starts_with(const char *, const char *);
extern int64_t forx_string_ends_with(const char *, const char *);
extern char *forx_string_to_lower(const char *);
extern char *forx_string_to_upper(const char *);
extern char *forx_string_trim(const char *);
extern char *forx_string_replace(const char *, const char *, const char *);
extern char *forx_string_substring(const char *, int64_t, int64_t);
extern int64_t forx_string_regex_match(const char *, const char *);
extern int64_t forx_string_regex_search(const char *, const char *);
extern char *forx_string_regex_replace(const char *, const char *, const char *);

/*
 * Fixed-signature System V entry points for console I/O. The SysV ABI and the
 * Microsoft x64 ABI use different varargs register-save layouts, so a va_list
 * must never cross this boundary. Variadic UCRT calls happen only inside these
 * ordinary Microsoft-ABI C function bodies.
 */
FORX_SYSV int forx_sysv_print_string(const char *value, int newline) {
    if (!value) value = "null";
    const int result = fputs(value, stdout);
    if (newline && putchar('\n') == EOF) return EOF;
    return result;
}
FORX_SYSV int forx_sysv_print_i64(long long value, int newline) {
    return newline ? printf("%lld\n", value) : printf("%lld", value);
}
FORX_SYSV int forx_sysv_print_f64(double value, int newline) {
    return newline ? printf("%g\n", value) : printf("%g", value);
}
FORX_SYSV int forx_sysv_print_bool(uint64_t value, int newline) {
    return forx_sysv_print_string(value ? "true" : "false", newline);
}
FORX_SYSV int forx_sysv_print_error(long long value, int newline) {
    return newline ? printf("E%03lld\n", value) : printf("E%03lld", value);
}
FORX_SYSV int forx_sysv_print_pointer(uint64_t value, int newline) {
    return newline ? printf("0x%llx\n", (unsigned long long)value)
                   : printf("0x%llx", (unsigned long long)value);
}
FORX_SYSV int forx_sysv_print_newline(void) { return putchar('\n'); }
FORX_SYSV int forx_sysv_scan_i64(int64_t *output) {
    if (!output) return EOF;
    long long value = 0;
    const int result = scanf("%lld", &value);
    if (result == 1) *output = (int64_t)value;
    return result;
}
FORX_SYSV int forx_sysv_scan_f64(double *output) {
    return output ? scanf("%lf", output) : EOF;
}

/* The previous assembly implementation used variadic printf calls. This
 * fixed-signature replacement supports the same boxed value tags. */
typedef struct ForxWindowsAny {
    uint64_t type;
    uint64_t value;
} ForxWindowsAny;

FORX_SYSV int __forx_any_print(const ForxWindowsAny *boxed, int newline) {
    if (!boxed) return forx_sysv_print_string("null", newline);
    switch (boxed->type) {
        case 1:
            return forx_sysv_print_i64((long long)(int64_t)boxed->value, newline);
        case 2: {
            double value = 0.0;
            memcpy(&value, &boxed->value, sizeof(value));
            return forx_sysv_print_f64(value, newline);
        }
        case 3:
            return forx_sysv_print_bool(boxed->value, newline);
        case 4:
            return forx_sysv_print_string((const char *)(uintptr_t)boxed->value, newline);
        case 8:
            return forx_sysv_print_error((long long)(int64_t)boxed->value, newline);
        default:
            return forx_sysv_print_pointer(boxed->value, newline);
    }
}
FORX_SYSV char *forx_sysv_fgets(char *buffer, int size, FILE *stream) { return fgets(buffer, size, stream); }
FORX_SYSV FILE *forx_sysv_stdin(void) { return stdin; }
FORX_SYSV size_t forx_sysv_strlen(const char *value) { return strlen(value); }
FORX_SYSV void *forx_sysv_malloc(size_t size) { return malloc(size); }
FORX_SYSV void *forx_sysv_calloc(size_t count, size_t size) { return calloc(count, size); }
FORX_SYSV void *forx_sysv_realloc(void *ptr, size_t size) { return realloc(ptr, size); }
FORX_SYSV void forx_sysv_free(void *ptr) { free(ptr); }
FORX_SYSV void *forx_sysv_memset(void *ptr, int value, size_t size) { return memset(ptr, value, size); }
FORX_SYSV void *forx_sysv_memcpy(void *dst, const void *src, size_t size) { return memcpy(dst, src, size); }
FORX_SYSV void *forx_sysv_memmove(void *dst, const void *src, size_t size) { return memmove(dst, src, size); }
FORX_SYSV char *forx_sysv_strcpy(char *dst, const char *src) { return strcpy(dst, src); }
FORX_SYSV char *forx_sysv_strcat(char *dst, const char *src) { return strcat(dst, src); }
FORX_SYSV int forx_sysv_strcmp(const char *a, const char *b) { return strcmp(a, b); }
FORX_SYSV int forx_sysv_rand(void) { return rand(); }
FORX_SYSV void forx_sysv_srand(unsigned int seed) { srand(seed); }
FORX_SYSV long long forx_sysv_llabs(long long value) { return llabs(value); }
FORX_SYSV double forx_sysv_fabs(double value) { return fabs(value); }
FORX_SYSV double forx_sysv_fmin(double a, double b) { return fmin(a, b); }
FORX_SYSV double forx_sysv_fmax(double a, double b) { return fmax(a, b); }
FORX_SYSV double forx_sysv_sqrt(double value) { return sqrt(value); }
FORX_SYSV double forx_sysv_pow(double a, double b) { return pow(a, b); }
FORX_SYSV double forx_sysv_floor(double value) { return floor(value); }
FORX_SYSV double forx_sysv_ceil(double value) { return ceil(value); }
FORX_SYSV double forx_sysv_round(double value) { return round(value); }
FORX_SYSV double forx_sysv_sin(double value) { return sin(value); }
FORX_SYSV double forx_sysv_cos(double value) { return cos(value); }
FORX_SYSV double forx_sysv_tan(double value) { return tan(value); }
FORX_SYSV double forx_sysv_log(double value) { return log(value); }
FORX_SYSV double forx_sysv_exp(double value) { return exp(value); }
FORX_SYSV unsigned int forx_sysv_sleep(unsigned int seconds) { Sleep(seconds * 1000u); return 0; }
FORX_SYSV int forx_sysv_usleep(unsigned int microseconds) {
    Sleep((microseconds + 999u) / 1000u); return 0;
}
FORX_SYSV void forx_panic_exit(int code, const char *message, size_t length, int exit_code) {
    (void)code;
    if (message && length) fwrite(message, 1, length, stderr);
    fflush(stderr);
    ExitProcess((UINT)exit_code);
}

/* Normal generated-program termination, after language defers and GC shutdown. */
FORX_SYSV void forx_sysv_process_exit(int exit_code) {
    fflush(NULL);
    ExitProcess((UINT)exit_code);
}

/* WinSock wrappers are required because generated assembly uses the System V ABI. */
static INIT_ONCE winsock_once = INIT_ONCE_STATIC_INIT;
static BOOL CALLBACK initialize_winsock(PINIT_ONCE once, PVOID parameter, PVOID *context) {
    (void)once; (void)parameter; (void)context;
    WSADATA data;
    return WSAStartup(MAKEWORD(2, 2), &data) == 0;
}
static void ensure_winsock(void) { InitOnceExecuteOnce(&winsock_once, initialize_winsock, NULL, NULL); }
FORX_SYSV int64_t forx_sysv_socket(int family, int type, int protocol) {
    ensure_winsock(); SOCKET s = socket(family, type, protocol);
    return s == INVALID_SOCKET ? -1 : (int64_t)(uintptr_t)s;
}
FORX_SYSV int forx_sysv_bind(int64_t fd, const void *address, int length) {
    ensure_winsock(); return bind((SOCKET)(uintptr_t)fd, (const struct sockaddr *)address, length);
}
FORX_SYSV int forx_sysv_listen(int64_t fd, int backlog) { return listen((SOCKET)(uintptr_t)fd, backlog); }
FORX_SYSV int64_t forx_sysv_accept(int64_t fd, void *address, void *length) {
    SOCKET s = accept((SOCKET)(uintptr_t)fd, (struct sockaddr *)address, (int *)length);
    return s == INVALID_SOCKET ? -1 : (int64_t)(uintptr_t)s;
}
FORX_SYSV int forx_sysv_recv(int64_t fd, void *buffer, size_t length, int flags) {
    if (length > INT_MAX) length = INT_MAX;
    return recv((SOCKET)(uintptr_t)fd, (char *)buffer, (int)length, flags);
}
FORX_SYSV int forx_sysv_send(int64_t fd, const void *buffer, size_t length, int flags) {
    if (length > INT_MAX) length = INT_MAX;
    return send((SOCKET)(uintptr_t)fd, (const char *)buffer, (int)length, flags);
}
FORX_SYSV int forx_sysv_close(int64_t fd) { return closesocket((SOCKET)(uintptr_t)fd); }
FORX_SYSV unsigned short forx_sysv_htons(unsigned short port) { return htons(port); }
FORX_SYSV int forx_sysv_inet_pton(int family, const char *source, void *destination) {
    return InetPtonA(family, source, destination);
}
FORX_SYSV int forx_sysv_connect(int64_t fd, const void *address, int length) {
    return connect((SOCKET)(uintptr_t)fd, (const struct sockaddr *)address, length);
}
FORX_SYSV int forx_sysv_setsockopt(int64_t fd, int level, int option, const char *value, int length) {
    return setsockopt((SOCKET)(uintptr_t)fd, level, option, value, length);
}

/* System V to native runtime bridges. */
#define BRIDGE(ret, name, params, args) FORX_SYSV ret forx_sysv_##name params { return forx_##name args; }
#define BRIDGE_VOID(name, params, args) FORX_SYSV void forx_sysv_##name params { forx_##name args; }

BRIDGE_VOID(gc_init, (void), ())
BRIDGE_VOID(gc_shutdown, (void), ())
BRIDGE(void *, gc_alloc, (size_t size), (size))
BRIDGE(void *, gc_calloc, (size_t count, size_t size), (count, size))
BRIDGE(void *, gc_realloc, (void *ptr, size_t size), (ptr, size))
BRIDGE_VOID(gc_free, (void *ptr), (ptr))
BRIDGE(int64_t, gc_collect, (void), ())
BRIDGE(int64_t, gc_bytes, (void), ())
BRIDGE(int64_t, gc_objects, (void), ())
BRIDGE(void *, defer_mark, (void), ())
BRIDGE_VOID(defer_push, (void *function, size_t argc, const uintptr_t *args), (function, argc, args))
BRIDGE_VOID(defer_run, (void *mark), (mark))
BRIDGE_VOID(gc_worker_enter, (void), ())
BRIDGE_VOID(gc_worker_leave, (void), ())

BRIDGE(int64_t, string_length, (const char *value), (value))
BRIDGE(int64_t, string_contains, (const char *value, const char *needle), (value, needle))
BRIDGE(int64_t, string_starts_with, (const char *value, const char *prefix), (value, prefix))
BRIDGE(int64_t, string_ends_with, (const char *value, const char *suffix), (value, suffix))
BRIDGE(char *, string_to_lower, (const char *value), (value))
BRIDGE(char *, string_to_upper, (const char *value), (value))
BRIDGE(char *, string_trim, (const char *value), (value))
BRIDGE(char *, string_replace, (const char *value, const char *old_text, const char *new_text), (value, old_text, new_text))
BRIDGE(char *, string_substring, (const char *value, int64_t start, int64_t length), (value, start, length))
BRIDGE(int64_t, string_regex_match, (const char *value, const char *pattern), (value, pattern))
BRIDGE(int64_t, string_regex_search, (const char *value, const char *pattern), (value, pattern))
BRIDGE(char *, string_regex_replace, (const char *value, const char *pattern, const char *replacement), (value, pattern, replacement))

BRIDGE(uint64_t, fs_open, (const char *path, const char *mode), (path, mode))
BRIDGE(int, fs_is_open, (uint64_t id), (id))
BRIDGE(const char *, fs_read, (uint64_t id, int64_t start, int64_t end), (id, start, end))
BRIDGE(int64_t, fs_write, (uint64_t id, const char *text), (id, text))
BRIDGE(int64_t, fs_close, (uint64_t id), (id))

BRIDGE(void *, container_run, (void *fn, int argc, const uint64_t *args), (fn, argc, args))
BRIDGE(int, container_wait, (void *handle), (handle))
BRIDGE(int, container_is_running, (void *handle), (handle))
BRIDGE(int, container_is_finished, (void *handle), (handle))
BRIDGE(uint64_t, container_result, (void *handle), (handle))
BRIDGE(int, container_finish, (void *handle, void *callback), (handle, callback))
BRIDGE(int, container_when, (void *handle, void *callback, void *context), (handle, callback, context))
BRIDGE(int, container_when_wait_all, (void), ())
BRIDGE(int, container_cancel, (void *handle), (handle))
BRIDGE(int, container_release, (void *handle), (handle))

FORX_SYSV void forx_sysv_net_init(void) { ensure_winsock(); }
BRIDGE(int64_t, net_connect_host, (const char *host, int port, int family), (host, port, family))
BRIDGE(int64_t, net_udp_connect_host, (const char *host, int port, int family), (host, port, family))
BRIDGE(int64_t, net_socket6, (int type), (type))
BRIDGE(int64_t, net_bind_host, (int fd, const char *host, int port, int family), (fd, host, port, family))
BRIDGE(int64_t, net_send_to, (int fd, const char *host, int port, void *buffer, int length, int family), (fd, host, port, buffer, length, family))
BRIDGE(int64_t, net_recv_from, (int fd, void *buffer, int length), (fd, buffer, length))
BRIDGE(int64_t, net_shutdown, (int fd), (fd))
BRIDGE(int64_t, net_send_all, (int fd, const void *buffer, int length), (fd, buffer, length))
BRIDGE(int64_t, tls_client, (int fd, const char *hostname), (fd, hostname))
BRIDGE(int64_t, tls_server, (int fd, const char *cert, const char *key), (fd, cert, key))
BRIDGE(int64_t, tls_read, (int64_t handle, void *buffer, int length), (handle, buffer, length))
BRIDGE(int64_t, tls_write, (int64_t handle, const void *buffer, int length), (handle, buffer, length))
BRIDGE(int64_t, tls_close, (int64_t handle), (handle))
BRIDGE(int64_t, ws_accept, (int fd, const char *key), (fd, key))
BRIDGE(int64_t, ws_connect, (int fd, const char *host, const char *path), (fd, host, path))
BRIDGE(int64_t, ws_write_client, (int fd, const void *data, int length), (fd, data, length))
BRIDGE(int64_t, ws_write, (int fd, const void *data, int length), (fd, data, length))
BRIDGE(int64_t, ws_read, (int fd, void *data, int capacity), (fd, data, capacity))
BRIDGE(int64_t, http_parse, (const char *buffer, int length), (buffer, length))
BRIDGE(const char *, http_method, (int64_t handle), (handle))
BRIDGE(const char *, http_path, (int64_t handle), (handle))
BRIDGE(const char *, http_body, (int64_t handle), (handle))
BRIDGE(const char *, http_header, (int64_t handle, const char *name), (handle, name))
BRIDGE(int64_t, http_request_free, (int64_t handle), (handle))
BRIDGE(int64_t, http_send_request, (int fd, const char *method, const char *path, const char *host, void *buffer, int capacity), (fd, method, path, host, buffer, capacity))
BRIDGE(int64_t, http_route_add, (const char *method, const char *path, int status, const char *body), (method, path, status, body))
BRIDGE(int64_t, http_respond_full, (int fd, int status, const char *body), (fd, status, body))
BRIDGE(int64_t, http_dispatch, (int fd, const char *method, const char *path), (fd, method, path))
BRIDGE(int64_t, http_use_header, (const char *name, const char *value), (name, value))
