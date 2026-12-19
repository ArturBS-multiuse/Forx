#define _GNU_SOURCE
#define _POSIX_C_SOURCE 200809L
#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <sys/types.h>
#include <errno.h>
#include <ctype.h>
#ifndef SOCK_CLOEXEC
#define SOCK_CLOEXEC 0
#endif
#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif
#ifndef SHUT_RDWR
#define SHUT_RDWR SD_BOTH
#endif
#define close closesocket
#define inet_pton InetPtonA
#define strcasecmp _stricmp
#define strncasecmp _strnicmp
static char *forx_windows_strcasestr(const char *haystack, const char *needle) {
    if (!*needle) return (char *)haystack;
    for (const char *p = haystack; *p; ++p) {
        size_t i = 0;
        while (needle[i] && p[i] &&
               tolower((unsigned char)p[i]) == tolower((unsigned char)needle[i])) ++i;
        if (!needle[i]) return (char *)p;
    }
    return NULL;
}
#define strcasestr forx_windows_strcasestr
#else
#include <arpa/inet.h>
#include <errno.h>
#include <netdb.h>
#include <netinet/in.h>
#include <strings.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

#include <errno.h>
#include <ctype.h>
#include <openssl/err.h>
#include <openssl/evp.h>
#include <openssl/sha.h>
#include <openssl/ssl.h>
#include <openssl/rand.h>
#include <stdint.h>
#include <pthread.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include "windows_abi.h"

static int family_of(int f) { return f == 6 ? AF_INET6 : AF_INET; }
static int connect_host(const char *host, int port, int family, int type) {
    if (!host || port < 0 || port > 65535 || (family != 4 && family != 6)) return -1;
    char service[16]; snprintf(service, sizeof service, "%d", port);
    struct addrinfo hints = {0}, *res = NULL; hints.ai_family = family_of(family); hints.ai_socktype = type;
    if (getaddrinfo(host, service, &hints, &res) != 0) return -1;
    int fd = -1;
    for (struct addrinfo *p=res; p; p=p->ai_next) {
        fd = socket(p->ai_family, p->ai_socktype | SOCK_CLOEXEC, p->ai_protocol);
        if (fd >= 0 && connect(fd, p->ai_addr, p->ai_addrlen) == 0) break;
        if (fd >= 0) close(fd);
        fd = -1;
    }
    freeaddrinfo(res); return fd;
}
int64_t forx_net_connect_host(const char *h,int p,int f){return connect_host(h,p,f,SOCK_STREAM);}
int64_t forx_net_udp_connect_host(const char *h,int p,int f){return connect_host(h,p,f,SOCK_DGRAM);}
int64_t forx_net_socket6(int type){return socket(AF_INET6,(type?SOCK_DGRAM:SOCK_STREAM)|SOCK_CLOEXEC,0);}
int64_t forx_net_bind_host(int fd,const char *host,int port,int family){
    if(!host||port<0||port>65535||(family!=4&&family!=6))return -1;
    char service[16];snprintf(service,sizeof service,"%d",port);
    struct addrinfo hints={0},*res=NULL;hints.ai_family=family_of(family);hints.ai_socktype=SOCK_STREAM;hints.ai_flags=AI_PASSIVE;
    if(getaddrinfo(host,service,&hints,&res))return -1;
    int rc=-1;
    for(struct addrinfo*p=res;p;p=p->ai_next){rc=bind(fd,p->ai_addr,p->ai_addrlen);if(!rc)break;}freeaddrinfo(res);return rc;
}
int64_t forx_net_send_to(int fd,const char *host,int port,void *buf,int len,int family){
    if(!host||!buf||len<0||port<0||port>65535||(family!=4&&family!=6))return -1;
    char service[16];snprintf(service,sizeof service,"%d",port);
    struct addrinfo hints={0},*res=NULL;hints.ai_family=family_of(family);hints.ai_socktype=SOCK_DGRAM;
    if(getaddrinfo(host,service,&hints,&res))return -1;
    ssize_t n=-1;
    for(struct addrinfo*p=res;p;p=p->ai_next){n=sendto(fd,buf,(size_t)len,MSG_NOSIGNAL,p->ai_addr,p->ai_addrlen);if(n>=0)break;}freeaddrinfo(res);return n;
}
int64_t forx_net_recv_from(int fd,void *buf,int len){if(!buf||len<0)return -1;return recvfrom(fd,buf,(size_t)len,0,NULL,NULL);}
int64_t forx_net_shutdown(int fd){return shutdown(fd,SHUT_RDWR);}
int64_t forx_net_send_all(int fd,const void *buf,int len){if(!buf||len<0)return -1;const unsigned char*p=buf;int done=0;while(done<len){ssize_t n=send(fd,p+done,(size_t)(len-done),MSG_NOSIGNAL);if(n<0&&errno==EINTR)continue;if(n<=0)return done?done:-1;done+=(int)n;}return done;}

/* TLS sessions are exposed as tagged, monotonic opaque IDs, never raw pointers.
 * Registry references prevent close() from freeing an SSL object during I/O. */
typedef struct ForxTlsEntry {
    int64_t id;
    SSL *ssl;
    SSL_CTX *ctx;
    unsigned active;
    int closing;
    pthread_mutex_t io_mutex;
    struct ForxTlsEntry *next;
} ForxTlsEntry;
static pthread_mutex_t tls_registry_mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t tls_registry_cond = PTHREAD_COND_INITIALIZER;
static ForxTlsEntry *tls_registry;
static uint64_t tls_next_id = UINT64_C(0x4658000000000001);

static int64_t tls_register(SSL_CTX *ctx, SSL *ssl) {
    ForxTlsEntry *entry = (ForxTlsEntry *)calloc(1, sizeof(*entry));
    if (!entry) return 0;
    if (pthread_mutex_init(&entry->io_mutex, NULL) != 0) { free(entry); return 0; }
    pthread_mutex_lock(&tls_registry_mutex);
    if (tls_next_id == 0 || tls_next_id >= UINT64_C(0x4658FFFFFFFFFFFF)) {
        pthread_mutex_unlock(&tls_registry_mutex);
        pthread_mutex_destroy(&entry->io_mutex);
        free(entry);
        return 0;
    }
    entry->id = (int64_t)tls_next_id++;
    entry->ssl = ssl;
    entry->ctx = ctx;
    entry->next = tls_registry;
    tls_registry = entry;
    int64_t id = entry->id;
    pthread_mutex_unlock(&tls_registry_mutex);
    return id;
}

static ForxTlsEntry *tls_acquire(int64_t id) {
    if (((uint64_t)id & UINT64_C(0xFFFF000000000000)) != UINT64_C(0x4658000000000000)) return NULL;
    pthread_mutex_lock(&tls_registry_mutex);
    ForxTlsEntry *entry = tls_registry;
    while (entry && entry->id != id) entry = entry->next;
    if (entry && !entry->closing) ++entry->active;
    else entry = NULL;
    pthread_mutex_unlock(&tls_registry_mutex);
    return entry;
}

static void tls_release(ForxTlsEntry *entry) {
    pthread_mutex_lock(&tls_registry_mutex);
    if (entry->active) --entry->active;
    if (entry->closing && entry->active == 0) pthread_cond_broadcast(&tls_registry_cond);
    pthread_mutex_unlock(&tls_registry_mutex);
}

int64_t forx_tls_client(int fd, const char *hostname) {
    if (fd < 0 || !hostname || !*hostname) return 0;
    SSL_CTX *ctx = SSL_CTX_new(TLS_client_method());
    if (!ctx) return 0;
    SSL_CTX_set_min_proto_version(ctx, TLS1_2_VERSION);
    SSL_CTX_set_options(ctx, SSL_OP_NO_COMPRESSION | SSL_OP_NO_RENEGOTIATION);
    SSL_CTX_set_verify(ctx, SSL_VERIFY_PEER, NULL);
    if (SSL_CTX_set_default_verify_paths(ctx) != 1) { SSL_CTX_free(ctx); return 0; }
    SSL *ssl = SSL_new(ctx);
    if (!ssl) { SSL_CTX_free(ctx); return 0; }
    if (hostname && *hostname) {
        if (SSL_set_tlsext_host_name(ssl, hostname) != 1 || SSL_set1_host(ssl, hostname) != 1) {
            SSL_free(ssl); SSL_CTX_free(ctx); return 0;
        }
    }
    if (SSL_set_fd(ssl, fd) != 1 || SSL_connect(ssl) != 1) {
        SSL_free(ssl); SSL_CTX_free(ctx); return 0;
    }
    int64_t handle = tls_register(ctx, ssl);
    if (!handle) { SSL_shutdown(ssl); SSL_free(ssl); SSL_CTX_free(ctx); }
    return handle;
}

int64_t forx_tls_server(int fd, const char *cert, const char *key) {
    if (fd < 0 || !cert || !key) return 0;
    SSL_CTX *ctx = SSL_CTX_new(TLS_server_method());
    if (!ctx) return 0;
    SSL_CTX_set_min_proto_version(ctx, TLS1_2_VERSION);
    SSL_CTX_set_options(ctx, SSL_OP_NO_COMPRESSION | SSL_OP_NO_RENEGOTIATION);
    if (SSL_CTX_use_certificate_chain_file(ctx, cert) != 1 ||
        SSL_CTX_use_PrivateKey_file(ctx, key, SSL_FILETYPE_PEM) != 1 ||
        SSL_CTX_check_private_key(ctx) != 1) { SSL_CTX_free(ctx); return 0; }
    SSL *ssl = SSL_new(ctx);
    if (!ssl) { SSL_CTX_free(ctx); return 0; }
    if (SSL_set_fd(ssl, fd) != 1 || SSL_accept(ssl) != 1) {
        SSL_free(ssl); SSL_CTX_free(ctx); return 0;
    }
    int64_t handle = tls_register(ctx, ssl);
    if (!handle) { SSL_shutdown(ssl); SSL_free(ssl); SSL_CTX_free(ctx); }
    return handle;
}

int64_t forx_tls_read(int64_t handle, void *buffer, int length) {
    if (!buffer || length < 0) return -1;
    ForxTlsEntry *entry = tls_acquire(handle);
    if (!entry) return -1;
    pthread_mutex_lock(&entry->io_mutex);
    int result = SSL_read(entry->ssl, buffer, length);
    pthread_mutex_unlock(&entry->io_mutex);
    tls_release(entry);
    return result;
}

int64_t forx_tls_write(int64_t handle, const void *buffer, int length) {
    if (!buffer || length < 0) return -1;
    ForxTlsEntry *entry = tls_acquire(handle);
    if (!entry) return -1;
    pthread_mutex_lock(&entry->io_mutex);
    int result = SSL_write(entry->ssl, buffer, length);
    pthread_mutex_unlock(&entry->io_mutex);
    tls_release(entry);
    return result;
}

int64_t forx_tls_close(int64_t handle) {
    if (((uint64_t)handle & UINT64_C(0xFFFF000000000000)) != UINT64_C(0x4658000000000000)) return -1;
    pthread_mutex_lock(&tls_registry_mutex);
    ForxTlsEntry **link = &tls_registry;
    while (*link && (*link)->id != handle) link = &(*link)->next;
    if (!*link) { pthread_mutex_unlock(&tls_registry_mutex); return -1; }
    ForxTlsEntry *entry = *link;
    entry->closing = 1;
    *link = entry->next;
    while (entry->active != 0) pthread_cond_wait(&tls_registry_cond, &tls_registry_mutex);
    pthread_mutex_unlock(&tls_registry_mutex);

    /* Cleanup is unconditional, even when SSL_shutdown reports an I/O error. */
    pthread_mutex_lock(&entry->io_mutex);
    int result = SSL_shutdown(entry->ssl);
    SSL_free(entry->ssl);
    SSL_CTX_free(entry->ctx);
    entry->ssl = NULL;
    entry->ctx = NULL;
    pthread_mutex_unlock(&entry->io_mutex);
    pthread_mutex_destroy(&entry->io_mutex);
    free(entry);
    return result < 0 ? -1 : result;
}

int64_t forx_ws_accept(int fd,const char*key){if(fd<0||!key||strlen(key)!=24||key[22]!='='||key[23]!='=')return -1;for(int i=0;i<22;i++){unsigned char c=(unsigned char)key[i];if(!((c>='A'&&c<='Z')||(c>='a'&&c<='z')||(c>='0'&&c<='9')||c=='+'||c=='/'))return -1;}char input[512],digest[SHA_DIGEST_LENGTH],encoded[64],response[512];int n=snprintf(input,sizeof input,"%s258EAFA5-E914-47DA-95CA-C5AB0DC85B11",key);if(n<0||(size_t)n>=sizeof input)return -1;SHA1((unsigned char*)input,(size_t)n,(unsigned char*)digest);EVP_EncodeBlock((unsigned char*)encoded,(unsigned char*)digest,SHA_DIGEST_LENGTH);n=snprintf(response,sizeof response,"HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Accept: %s\r\n\r\n",encoded);return (int64_t)forx_net_send_all(fd,response,n);}
int64_t forx_ws_connect(int fd,const char*host,const char*path){if(fd<0||!host||!path||! *host||strpbrk(host,"\r\n \t")||strpbrk(path,"\r\n \t")||path[0]!='/')return -1;for(const unsigned char*q=(const unsigned char*)host;*q;q++)if(*q<33||*q==127)return -1;for(const unsigned char*q=(const unsigned char*)path;*q;q++)if(*q<33||*q==127)return -1;unsigned char rnd[16];if(RAND_bytes(rnd,sizeof rnd)!=1)return -1;char key[32],accept[64],expected[64],request[2048],response[4096];EVP_EncodeBlock((unsigned char*)key,rnd,sizeof rnd);char material[128];snprintf(material,sizeof material,"%s258EAFA5-E914-47DA-95CA-C5AB0DC85B11",key);unsigned char digest[SHA_DIGEST_LENGTH];SHA1((unsigned char*)material,strlen(material),digest);EVP_EncodeBlock((unsigned char*)expected,digest,SHA_DIGEST_LENGTH);int n=snprintf(request,sizeof request,"GET %s HTTP/1.1\r\nHost: %s\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Key: %s\r\nSec-WebSocket-Version: 13\r\n\r\n",path,host,key);if(n<0||(size_t)n>=sizeof request||forx_net_send_all(fd,request,n)<0)return -1;size_t used=0;while(used<sizeof response-1){ssize_t got=recv(fd,response+used,sizeof response-1-used,0);if(got<0&&errno==EINTR)continue;if(got<=0)return -1;used+=(size_t)got;response[used]=0;if(strstr(response,"\r\n\r\n"))break;}if(strncmp(response,"HTTP/1.1 101 ",13))return -1;char*line=strcasestr(response,"Sec-WebSocket-Accept:");if(!line)return -1;line+=21;while(*line==' ')line++;char*end=strstr(line,"\r\n");if(!end)return -1;size_t alen=(size_t)(end-line);if(alen>=sizeof accept)return -1;memcpy(accept,line,alen);accept[alen]=0;return strcmp(accept,expected)==0?0:-1;}
int64_t forx_ws_write_client(int fd,const void*data,int len){if(fd<0||!data||len<0||len>65535)return -1;unsigned char frame[65543],mask[4];if(RAND_bytes(mask,4)!=1)return -1;int h=0;frame[h++]=0x81;if(len<126)frame[h++]=(unsigned char)(0x80|len);else{frame[h++]=0xfe;frame[h++]=(unsigned char)(len>>8);frame[h++]=(unsigned char)len;}memcpy(frame+h,mask,4);h+=4;const unsigned char*p=data;for(int i=0;i<len;i++)frame[h+i]=p[i]^mask[i&3];return forx_net_send_all(fd,frame,h+len);}
int64_t forx_ws_write(int fd,const void*data,int len){if(fd<0||!data||len<0||len>65535)return -1;unsigned char frame[65539];int h=0;frame[h++]=0x81;if(len<126)frame[h++]=(unsigned char)len;else{frame[h++]=126;frame[h++]=(unsigned char)(len>>8);frame[h++]=(unsigned char)len;}memcpy(frame+h,data,(size_t)len);return forx_net_send_all(fd,frame,h+len);}
int64_t forx_ws_read(int fd,void*data,int cap){if(fd<0||!data||cap<0)return -1;unsigned char h[2];if(recv(fd,h,2,MSG_WAITALL)!=2)return -1;if((h[0]&0x70)||!(h[0]&0x80)||(h[0]&0x0f)!=1)return -1;uint64_t n=h[1]&127;if(n==126){unsigned char x[2];if(recv(fd,x,2,MSG_WAITALL)!=2)return -1;n=((uint64_t)x[0]<<8)|x[1];}else if(n==127)return -1;unsigned char mask[4]={0};int masked=h[1]&128;if(masked&&recv(fd,mask,4,MSG_WAITALL)!=4)return -1;if(n>(uint64_t)cap){unsigned char discard[1024];uint64_t left=n;while(left){size_t k=left>sizeof discard?sizeof discard:(size_t)left;if(recv(fd,discard,k,MSG_WAITALL)!=(ssize_t)k)return -1;left-=k;}return -2;}unsigned char*p=data;if(recv(fd,p,(size_t)n,MSG_WAITALL)!=(ssize_t)n)return -1;if(masked)for(uint64_t i=0;i<n;i++)p[i]^=mask[i&3];return (int64_t)n;}

struct req {
    int64_t id;
    char *raw, *method, *path, *headers, *body;
    size_t body_len;
    char *header_names[32];
    char *header_values[32];
    int header_count;
    unsigned active;
    int closing;
    pthread_mutex_t header_mutex;
    struct req *next;
};

/* HTTP request objects use tagged opaque IDs rather than exposing heap pointers
 * as integers. Active references keep request storage alive during accessors. */
static pthread_mutex_t http_request_mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t http_request_cond = PTHREAD_COND_INITIALIZER;
static struct req *http_requests;
static uint64_t http_request_next_id = UINT64_C(0x4852000000000001);

static int64_t http_request_register(struct req *request) {
    pthread_mutex_lock(&http_request_mutex);
    if (http_request_next_id == 0 || http_request_next_id >= UINT64_C(0x4852FFFFFFFFFFFF)) {
        pthread_mutex_unlock(&http_request_mutex);
        return 0;
    }
    request->id = (int64_t)http_request_next_id++;
    request->next = http_requests;
    http_requests = request;
    int64_t id = request->id;
    pthread_mutex_unlock(&http_request_mutex);
    return id;
}

static struct req *http_request_acquire(int64_t id) {
    if (((uint64_t)id & UINT64_C(0xFFFF000000000000)) != UINT64_C(0x4852000000000000)) return NULL;
    pthread_mutex_lock(&http_request_mutex);
    struct req *request = http_requests;
    while (request && request->id != id) request = request->next;
    if (request && !request->closing) ++request->active;
    else request = NULL;
    pthread_mutex_unlock(&http_request_mutex);
    return request;
}

static void http_request_release(struct req *request) {
    pthread_mutex_lock(&http_request_mutex);
    if (request->active) --request->active;
    if (request->closing && request->active == 0) pthread_cond_broadcast(&http_request_cond);
    pthread_mutex_unlock(&http_request_mutex);
}

static void http_request_destroy(struct req *request) {
    if (!request) return;
    for (int i = 0; i < request->header_count; ++i) {
        free(request->header_names[i]);
        free(request->header_values[i]);
    }
    free(request->body);
    free(request->raw);
    pthread_mutex_destroy(&request->header_mutex);
    free(request);
}
static int http_token_char(unsigned char c){return (c>='0'&&c<='9')||(c>='A'&&c<='Z')||(c>='a'&&c<='z')||strchr("!#$%&'*+-.^_`|~",c)!=NULL;}
static int parse_chunked_body(const char *src,size_t available,char **out,size_t *outlen){
    const char*p=src,*limit=src+available;size_t used=0,cap=256;char*dst=malloc(cap);if(!dst)return -1;
    for(;;){const char*e=NULL;for(const char*q=p;q+1<limit;q++)if(q[0]=='\r'&&q[1]=='\n'){e=q;break;}if(!e){free(dst);return -1;}
        size_t n=0;const char*q=p;int digits=0;while(q<e&&*q!=';'){unsigned char c=(unsigned char)*q++;unsigned v;if(c>='0'&&c<='9')v=c-'0';else if(c>='a'&&c<='f')v=c-'a'+10;else if(c>='A'&&c<='F')v=c-'A'+10;else{free(dst);return -1;}if(n>(SIZE_MAX-v)/16){free(dst);return -1;}n=n*16+v;digits++;}if(!digits){free(dst);return -1;}p=e+2;
        if(n==0){if(limit-p<2||p[0]!='\r'||p[1]!='\n'){free(dst);return -1;}p+=2;dst[used]=0;*out=dst;*outlen=used;return 0;}
        if(n>16*1024*1024-used||n>(size_t)(limit-p)||limit-p-(ptrdiff_t)n<2||p[n]!='\r'||p[n+1]!='\n'){free(dst);return -1;}
        if(used+n+1>cap){size_t nc=cap;while(nc<used+n+1){if(nc>16*1024*1024/2){nc=16*1024*1024+1;break;}nc*=2;}char*t=realloc(dst,nc);if(!t){free(dst);return -1;}dst=t;cap=nc;}
        memcpy(dst+used,p,n);used+=n;p+=n+2;
    }
}
int64_t forx_http_parse(const char*buf,int len){
    if(!buf||len<=0||len>16*1024*1024)return 0;
    if (memchr(buf, '\0', (size_t)len) != NULL) return 0;
    struct req*r=calloc(1,sizeof*r);if(!r)return 0;if(pthread_mutex_init(&r->header_mutex,NULL)!=0){free(r);return 0;}r->raw=malloc((size_t)len+1);if(!r->raw){pthread_mutex_destroy(&r->header_mutex);free(r);return 0;}memcpy(r->raw,buf,(size_t)len);r->raw[len]=0;
    char*line=strstr(r->raw,"\r\n");if(!line)goto bad;*line=0;
    char*sp=strchr(r->raw,' ');if(!sp)goto bad;*sp++=0;char*end=strchr(sp,' ');if(!end)goto bad;*end=0;
    r->method=r->raw;r->path=sp;if(strcmp(end+1,"HTTP/1.1")&&strcmp(end+1,"HTTP/1.0"))goto bad;
    if(!*r->method||!*r->path||strlen(r->method)>32||strlen(r->path)>8192)goto bad;
    for(const unsigned char*q=(const unsigned char*)r->method;*q;q++)if(!http_token_char(*q))goto bad;
    for(const unsigned char*q=(const unsigned char*)r->path;*q;q++)if(*q<=32||*q==127)goto bad;
    r->headers=line+2;int delimiter=4;char*body=NULL;if(r->headers[0]=='\r'&&r->headers[1]=='\n'){body=r->headers;delimiter=2;}else body=strstr(r->headers,"\r\n\r\n");if(!body)goto bad;
    int has_length=0,has_chunked=0;size_t content_length=0;int header_lines=0;char*p=r->headers;
    while(p<body){char*e=strstr(p,"\r\n");if(!e||e>body||++header_lines>256||(size_t)(e-p)>8192)goto bad;char*colon=memchr(p,':',(size_t)(e-p));if(!colon||colon==p||(size_t)(colon-p)>256)goto bad;
        for(char*q=p;q<colon;q++)if(!http_token_char((unsigned char)*q))goto bad;
        for(char*q=colon+1;q<e;q++){unsigned char c=(unsigned char)*q;if((c<32&&c!='\t')||c==127)goto bad;}
        size_t hn=(size_t)(colon-p);char*value=colon+1;while(value<e&&(*value==' '||*value=='\t'))value++;char*vend=e;while(vend>value&&(vend[-1]==' '||vend[-1]=='\t'))vend--;size_t vn=(size_t)(vend-value);
        if(hn==14&&!strncasecmp(p,"Content-Length",14)){if(!vn)goto bad;size_t v=0;for(char*q=value;q<vend;q++){if(*q<'0'||*q>'9'||v>(SIZE_MAX-(unsigned)(*q-'0'))/10)goto bad;v=v*10+(unsigned)(*q-'0');}if(has_length&&v!=content_length)goto bad;has_length=1;content_length=v;}
        if(hn==17&&!strncasecmp(p,"Transfer-Encoding",17)){if(has_chunked||vn!=7||strncasecmp(value,"chunked",7))goto bad;has_chunked=1;}
        p=e+2;
    }
    if(has_length&&has_chunked)goto bad;
    const char*raw_body=body+delimiter;size_t available=(size_t)(r->raw+len-raw_body);
    if(has_chunked){if(parse_chunked_body(raw_body,available,&r->body,&r->body_len))goto bad;}
    else{r->body_len=has_length?content_length:0;if(r->body_len>available)goto bad;r->body=malloc(r->body_len+1);if(!r->body)goto bad;memcpy(r->body,raw_body,r->body_len);r->body[r->body_len]=0;}
    {
        int64_t request_id = http_request_register(r);
        if (!request_id) goto bad;
        return request_id;
    }
bad: free(r->body);free(r->raw);pthread_mutex_destroy(&r->header_mutex);free(r);return 0;
}
const char *forx_http_method(int64_t handle) {
    struct req *request = http_request_acquire(handle);
    if (!request) return "";
    const char *value = request->method;
    http_request_release(request);
    return value;
}
const char *forx_http_path(int64_t handle) {
    struct req *request = http_request_acquire(handle);
    if (!request) return "";
    const char *value = request->path;
    http_request_release(request);
    return value;
}
const char *forx_http_body(int64_t handle) {
    struct req *request = http_request_acquire(handle);
    if (!request) return "";
    const char *value = request->body;
    http_request_release(request);
    return value;
}
const char *forx_http_header(int64_t handle, const char *name) {
    struct req *request = http_request_acquire(handle);
    if (!request || !name || !*name) { if (request) http_request_release(request); return ""; }
    pthread_mutex_lock(&request->header_mutex);
    for (int i = 0; i < request->header_count; ++i) {
        if (!strcasecmp(request->header_names[i], name)) {
            const char *cached = request->header_values[i];
            pthread_mutex_unlock(&request->header_mutex);
            http_request_release(request);
            return cached;
        }
    }
    if (request->header_count >= 32) {
        pthread_mutex_unlock(&request->header_mutex);
        http_request_release(request);
        return "";
    }
    size_t name_length = strlen(name);
    char *line = request->headers;
    while (line && *line) {
        char *line_end = strstr(line, "\r\n");
        if (!line_end || line_end == line) break;
        if ((size_t)(line_end - line) > name_length && line[name_length] == ':' &&
            !strncasecmp(line, name, name_length)) {
            char *value = line + name_length + 1;
            while (value < line_end && (*value == ' ' || *value == '\t')) ++value;
            size_t value_length = (size_t)(line_end - value);
            char *name_copy = strdup(name);
            char *value_copy = (char *)malloc(value_length + 1);
            if (!name_copy || !value_copy) {
                free(name_copy); free(value_copy);
                pthread_mutex_unlock(&request->header_mutex);
                http_request_release(request);
                return "";
            }
            memcpy(value_copy, value, value_length);
            value_copy[value_length] = '\0';
            int index = request->header_count++;
            request->header_names[index] = name_copy;
            request->header_values[index] = value_copy;
            pthread_mutex_unlock(&request->header_mutex);
            http_request_release(request);
            return value_copy;
        }
        line = line_end + 2;
    }
    pthread_mutex_unlock(&request->header_mutex);
    http_request_release(request);
    return "";
}

int64_t forx_http_request_free(int64_t handle) {
    if (((uint64_t)handle & UINT64_C(0xFFFF000000000000)) != UINT64_C(0x4852000000000000)) return -1;
    pthread_mutex_lock(&http_request_mutex);
    struct req **link = &http_requests;
    while (*link && (*link)->id != handle) link = &(*link)->next;
    if (!*link) { pthread_mutex_unlock(&http_request_mutex); return -1; }
    struct req *request = *link;
    request->closing = 1;
    *link = request->next;
    while (request->active != 0) pthread_cond_wait(&http_request_cond, &http_request_mutex);
    pthread_mutex_unlock(&http_request_mutex);
    http_request_destroy(request);
    return 0;
}

int64_t forx_http_send_request(int fd,const char*m,const char*path,const char*host,void*buf,int cap){if(fd<0||!m||!path||!host||!buf||cap<=0||!*m||!*host||path[0]!='/')return -1;for(const unsigned char*q=(const unsigned char*)m;*q;q++)if(!http_token_char(*q))return -1;for(const unsigned char*q=(const unsigned char*)path;*q;q++)if(*q<=32||*q==127)return -1;for(const unsigned char*q=(const unsigned char*)host;*q;q++)if(*q<=32||*q==127)return -1;char req[4096];int n=snprintf(req,sizeof req,"%s %s HTTP/1.1\r\nHost: %s\r\nConnection: close\r\n\r\n",m,path,host);if(n<0||(size_t)n>=sizeof req||forx_net_send_all(fd,req,n)<0)return -1;int used=0;while(used<cap){ssize_t x=recv(fd,(char*)buf+used,(size_t)(cap-used),0);if(x<0&&errno==EINTR)continue;if(x<=0)break;used+=(int)x;}return used;}

struct route_entry { char *method, *path, *body; int status; };
static struct route_entry routes[128];
static int route_count;
static char *middleware_headers[32];
static int middleware_count;
static pthread_mutex_t http_config_mutex = PTHREAD_MUTEX_INITIALIZER;

int64_t forx_http_route_add(const char *method, const char *path, int status, const char *body) {
    if (!method || !path || !body || status < 100 || status > 599 ||
        strpbrk(method, "\r\n ") || strpbrk(path, "\r\n ") || path[0] != '/') return -1;
    char *m = strdup(method), *p = strdup(path), *b = strdup(body);
    if (!m || !p || !b) { free(m); free(p); free(b); return -1; }
    pthread_mutex_lock(&http_config_mutex);
    if (route_count >= 128) {
        pthread_mutex_unlock(&http_config_mutex);
        free(m); free(p); free(b);
        return -1;
    }
    routes[route_count++] = (struct route_entry){m, p, b, status};
    pthread_mutex_unlock(&http_config_mutex);
    return 0;
}

int64_t forx_http_respond_full(int fd, int status, const char *body);
int64_t forx_http_dispatch(int fd, const char *method, const char *path) {
    if (fd < 0 || !method || !path) return -1;
    int status = 404;
    int matched = 0;
    char *body = NULL;
    pthread_mutex_lock(&http_config_mutex);
    for (int i = 0; i < route_count; ++i) {
        if (!strcmp(routes[i].method, method) && !strcmp(routes[i].path, path)) {
            status = routes[i].status;
            body = strdup(routes[i].body);
            matched = 1;
            break;
        }
    }
    pthread_mutex_unlock(&http_config_mutex);
    if (matched && !body) return -1;
    int64_t result = forx_http_respond_full(fd, status, body ? body : "Not Found");
    free(body);
    return result;
}

int64_t forx_http_use_header(const char *name, const char *value) {
    if (!name || !value || strpbrk(name, ":\r\n") || strpbrk(value, "\r\n")) return -1;
    size_t name_len = strlen(name), value_len = strlen(value);
    if (name_len == 0 || name_len > 256 || value_len > 8192 ||
        name_len > SIZE_MAX - value_len - 5) return -1;
    for (const unsigned char *p = (const unsigned char *)name; *p; ++p) if (!http_token_char(*p)) return -1;
    for (const unsigned char *p = (const unsigned char *)value; *p; ++p) if ((*p < 32 && *p != '\t') || *p == 127) return -1;
    size_t size = name_len + value_len + 5;
    char *header = (char *)malloc(size);
    if (!header) return -1;
    snprintf(header, size, "%s: %s\r\n", name, value);
    pthread_mutex_lock(&http_config_mutex);
    if (middleware_count >= 32) {
        pthread_mutex_unlock(&http_config_mutex);
        free(header);
        return -1;
    }
    middleware_headers[middleware_count++] = header;
    pthread_mutex_unlock(&http_config_mutex);
    return 0;
}

int64_t forx_http_respond_full(int fd, int status, const char *body) {
    if (fd < 0 || !body || status < 100 || status > 599) return -1;
    const char *reason = status == 200 ? "OK" : status == 201 ? "Created" : status == 204 ? "No Content" :
        status == 400 ? "Bad Request" : status == 401 ? "Unauthorized" : status == 403 ? "Forbidden" :
        status == 404 ? "Not Found" : status == 500 ? "Internal Server Error" : "Response";
    size_t body_length = strlen(body);
    if (body_length > (size_t)INT32_MAX - 4096) return -1;
    char *headers[32] = {0};
    size_t header_bytes = 0;
    int header_count = 0;
    pthread_mutex_lock(&http_config_mutex);
    header_count = middleware_count;
    for (int i = 0; i < header_count; ++i) {
        headers[i] = strdup(middleware_headers[i]);
        if (!headers[i]) {
            pthread_mutex_unlock(&http_config_mutex);
            for (int j = 0; j < i; ++j) free(headers[j]);
            return -1;
        }
        size_t len = strlen(headers[i]);
        if (header_bytes > SIZE_MAX - len) {
            pthread_mutex_unlock(&http_config_mutex);
            for (int j = 0; j <= i; ++j) free(headers[j]);
            return -1;
        }
        header_bytes += len;
    }
    pthread_mutex_unlock(&http_config_mutex);
    if (header_bytes > SIZE_MAX - 4096 || body_length > SIZE_MAX - header_bytes - 4096) {
        for (int i = 0; i < header_count; ++i) free(headers[i]);
        return -1;
    }
    size_t capacity = body_length + header_bytes + 4096;
    char *output = (char *)malloc(capacity);
    if (!output) { for (int i = 0; i < header_count; ++i) free(headers[i]); return -1; }
    int written = snprintf(output, capacity,
        "HTTP/1.1 %d %s\r\nContent-Type: text/plain; charset=utf-8\r\nContent-Length: %zu\r\nConnection: close\r\n",
        status, reason, body_length);
    if (written < 0 || (size_t)written >= capacity) {
        free(output); for (int i = 0; i < header_count; ++i) free(headers[i]); return -1;
    }
    size_t offset = (size_t)written;
    for (int i = 0; i < header_count; ++i) {
        size_t len = strlen(headers[i]);
        memcpy(output + offset, headers[i], len);
        offset += len;
        free(headers[i]);
    }
    memcpy(output + offset, "\r\n", 2); offset += 2;
    memcpy(output + offset, body, body_length); offset += body_length;
    int64_t sent = forx_net_send_all(fd, output, (int)offset);
    free(output);
    return sent;
}

