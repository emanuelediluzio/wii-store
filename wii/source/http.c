#include <ogc/lwp_watchdog.h>
#include <unistd.h>
#include <errno.h>
#include <fcntl.h>
#include <ctype.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <network.h>
#include "http.h"
#include "dbg.h"
#include <ogc/mutex.h>
#ifndef POLLIN
#define POLLIN 0x0001 /* IOS socket poll: data to read */
#endif

/* A stalled server must never freeze the Wii: wait at most this long for data. */
static s32 recv_wait_go(s32 sock, void *buf, s32 len, int ms, volatile bool *go)
{
    /* Now and then IOS answers "try again" or a poll error although data is on its way: only
       the clock decides that the server is gone. */
    for (u64 start = gettime(); ticks_to_millisecs(diff_ticks(start, gettime())) < (u32)ms;) {
        struct pollsd p = {.socket = sock, .events = POLLIN, .revents = 0};
        s32 ready = net_poll(&p, 1, 200);
        if (go && !*go) return -1;
        if (ready == 0) continue;
        s32 n = ready < 0 ? ready : net_recv(sock, buf, len, 0);
        if (n >= 0) return n;
        dbg("recv: poll %d events %x result %d", ready, p.revents, n);
        if (n != -EAGAIN && n != -EINTR && n != -EINPROGRESS && ready > 0) return n;
        usleep(5000);
    }
    return -1;
}

static s32 recv_wait(s32 sock, void *buf, s32 len, int ms) { return recv_wait_go(sock, buf, len, ms, NULL); }

/* Requests from the home screen's background thread and from the main thread take turns. */
static mutex_t http_lock = LWP_MUTEX_NULL;
static void lock(void)
{
    if (http_lock == LWP_MUTEX_NULL) LWP_MutexInit(&http_lock, true);
    LWP_MutexLock(http_lock);
}
static void unlock(void) { LWP_MutexUnlock(http_lock); }

#define DL_CHUNK (32 * 1024)
#define HDR_BUF  (8 * 1024)

int http_init(void)
{
    for (int i = 0; i < 5; i++)
        if (if_config(NULL, NULL, NULL, true, 10) >= 0) return 0;
    return -1;
}

static int parse_url(const char *url, char *host, size_t host_sz,
                     uint16_t *port, char *path, size_t path_sz)
{
    if (strncmp(url, "http://", 7) != 0) return -1;
    const char *p = url + 7;
    const char *slash = strchr(p, '/');
    const char *host_end = slash ? slash : p + strlen(p);
    const char *colon = memchr(p, ':', (size_t)(host_end - p));

    size_t hlen = colon ? (size_t)(colon - p) : (size_t)(host_end - p);
    if (hlen == 0 || hlen >= host_sz) return -1;
    memcpy(host, p, hlen);
    host[hlen] = '\0';

    *port = colon ? (uint16_t)atoi(colon + 1) : 80;
    if (*port == 0) *port = 80;

    if (slash)
        snprintf(path, path_sz, "%s", slash);
    else
        snprintf(path, path_sz, "/");
    return 0;
}

/* Fallback DNS lookup straight to public resolvers, for networks whose DNS the Wii cannot use. */
static int connect_ip(u32 ip, uint16_t port);
static int dns_question(const char *host, u8 *q)
{
    int n = 12;
    memset(q, 0, 12);
    q[0] = 0x57; q[1] = 0x53; q[2] = 1; q[5] = 1; /* id, recursion desired, one question */
    for (const char *p = host; *p && n < 280;) {
        const char *dot = strchr(p, '.');
        int len = dot ? dot - p : (int)strlen(p);
        if (len <= 0 || len > 63) return 0;
        q[n++] = len;
        memcpy(q + n, p, len);
        n += len;
        p += len + (dot ? 1 : 0);
        if (!dot) break;
    }
    q[n++] = 0; q[n++] = 0; q[n++] = 1; q[n++] = 0; q[n++] = 1; /* A, IN */
    return n;
}

static u32 dns_answer(const u8 *a, int got, int n)
{
    if (got <= 12 || a[0] != 0x57 || a[1] != 0x53 || (a[3] & 15)) return 0;
    int answers = a[6] << 8 | a[7], at = n; /* answers follow our question */
    for (int i = 0; i < answers && at + 12 <= got; i++) {
        if ((a[at] & 0xc0) == 0xc0) at += 2;
        else { while (at < got && a[at]) at += a[at] + 1; at++; }
        if (at + 10 > got) break;
        int type = a[at] << 8 | a[at + 1], len = a[at + 8] << 8 | a[at + 9];
        at += 10;
        if (type == 1 && len == 4 && at + 4 <= got) { u32 ip; memcpy(&ip, a + at, 4); return ip; }
        at += len;
    }
    return 0;
}

/* Fallback DNS lookup straight to a public resolver: UDP first, then TCP. */
static u32 query(const char *host, const char *server)
{
    u8 q[302], a[514];
    int n = dns_question(host, q + 2);
    if (!n) return 0;
    struct sockaddr_in to;
    memset(&to, 0, sizeof to);
    to.sin_len = 8; /* IOS socket addresses are 8 bytes */
    to.sin_family = AF_INET;
    to.sin_port = htons(53);
    to.sin_addr.s_addr = inet_addr(server);
    u32 ip = 0;
    s32 sock = net_socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (sock >= 0) {
        if (net_sendto(sock, q + 2, n, 0, (struct sockaddr *)&to, 8) == n) {
            net_fcntl(sock, F_SETFL, 4);
            u64 start = gettime();
            while (!ip && ticks_to_millisecs(diff_ticks(start, gettime())) < 2000) {
                s32 got = net_recv(sock, a, sizeof a, 0);
                if (got > 0) ip = dns_answer(a, got, n);
                else usleep(10000);
            }
        }
        net_close(sock);
    }
    if (ip) return ip;
    sock = connect_ip(to.sin_addr.s_addr, 53);
    if (sock < 0) return 0;
    q[0] = n >> 8; q[1] = n & 255;
    if (net_send(sock, q, n + 2, 0) == n + 2) {
        int got = 0;
        while (got < (int)sizeof a) {
            s32 r = recv_wait(sock, a + got, sizeof a - got, 3000);
            if (r <= 0) break;
            got += r;
            if (got >= 2 && got >= 2 + (a[0] << 8 | a[1])) break;
        }
        if (got > 2) ip = dns_answer(a + 2, got - 2, n);
    }
    net_close(sock);
    return ip;
}

static u32 resolve(const char *host)
{
    static char last[128];
    static u32 last_ip;
    if (last_ip && !strcmp(last, host)) return last_ip;
    u32 ip = query(host, "1.1.1.1");
    if (!ip) ip = query(host, "8.8.8.8");
    if (ip) { snprintf(last, sizeof last, "%s", host); last_ip = ip; }
    return ip;
}

int http_error; /* 1 DNS, 2 socket, 3 connect, 4 headers, 5 body; 0 ok */

static int connect_ip(u32 ip, uint16_t port)
{
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof(sa));
    sa.sin_family = AF_INET;
    sa.sin_port = htons(port);
    sa.sin_addr.s_addr = ip;
    int sock = net_socket(AF_INET, SOCK_STREAM, IPPROTO_IP);
    if (sock < 0) { http_error = 2; return -1; }
    /* Connect without blocking, giving up after 6 s: an absent host must not freeze the UI.
       Same approach as USB Loader GX's connect. */
    net_fcntl(sock, F_SETFL, 4);
    u64 start = gettime();
    for (;;) {
        s32 r = net_connect(sock, (struct sockaddr *)&sa, sizeof(sa));
        if (r == 0 || r == -EISCONN) break;
        if ((r == -EINPROGRESS || r == -EALREADY) && ticks_to_millisecs(diff_ticks(start, gettime())) < 6000) {
            usleep(10000);
            continue;
        }
        http_error = 3;
        net_close(sock);
        return -1;
    }
    net_fcntl(sock, F_SETFL, 0);
    return sock;
}

static int connect_host(const char *host, uint16_t port)
{
    struct in_addr addr;
    if (!inet_aton(host, &addr)) {
        struct hostent *he = net_gethostbyname(host);
        if (he && he->h_addr_list && he->h_addr_list[0])
            memcpy(&addr, he->h_addr_list[0], sizeof addr);
        else if (!(addr.s_addr = resolve(host))) { http_error = 1; return -1; }
    }
    return connect_ip(addr.s_addr, port);
}

static int send_all(int sock, const char *buf, size_t len)
{
    size_t sent = 0;
    while (sent < len) {
        s32 n = net_send(sock, buf + sent, (s32)(len - sent), 0);
        if (n <= 0) return -1;
        sent += (size_t)n;
    }
    return 0;
}

static int read_headers(int sock, char *hdr, size_t hdr_sz,
                        char **body_start, size_t *body_init_len,
                        int *status, int64_t *content_length, volatile bool *go)
{
    size_t used = 0;
    char *sep = NULL;
    while (used < hdr_sz - 1) {
        s32 n = recv_wait_go(sock, hdr + used, (s32)(hdr_sz - 1 - used), 15000, go);
        if (n < 0) return -1;
        if (n == 0) break;
        used += (size_t)n;
        hdr[used] = '\0';
        sep = strstr(hdr, "\r\n\r\n");
        if (sep) break;
    }
    if (!sep) return -1;

    *sep = '\0';
    *body_start = sep + 4;
    *body_init_len = used - (size_t)(*body_start - hdr);

    /* Status line: HTTP/1.x NNN ... */
    const char *sp = strchr(hdr, ' ');
    *status = sp ? atoi(sp + 1) : 0;

    *content_length = -1;
    const char *line = hdr;
    while (line && *line) {
        const char *next = strstr(line, "\r\n");
        if (strncasecmp(line, "Content-Length:", 15) == 0) {
            const char *v = line + 15;
            while (*v == ' ' || *v == '\t') v++;
            *content_length = strtoll(v, NULL, 10);
            break;
        }
        line = next ? next + 2 : NULL;
    }
    return 0;
}

/* ip: the host's address when already known, or 0 to look it up. */
static int http_request_go(const char *method, const char *url, const char *req_body,
                           http_response_t *out, u32 ip, volatile bool *go)
{
    memset(out, 0, sizeof(*out));
    char host[128], path[768];
    uint16_t port = 80;
    if (parse_url(url, host, sizeof(host), &port, path, sizeof(path)) != 0)
        return -1;

    int sock = ip ? connect_ip(ip, port) : connect_host(host, port);
    if (sock < 0) return -1;

    size_t rlen = req_body ? strlen(req_body) : 0;
    char req[1024];
    int hlen;
    if (req_body && strcmp(method, "POST") == 0) {
        hlen = snprintf(req, sizeof(req),
                        "%s %s HTTP/1.1\r\nHost: %s:%u\r\n"
                        "Content-Type: application/json\r\n"
                        "Content-Length: %zu\r\nConnection: close\r\n\r\n",
                        method, path, host, port, rlen);
    } else {
        hlen = snprintf(req, sizeof(req),
                        "%s %s HTTP/1.1\r\nHost: %s:%u\r\n"
                        "Connection: close\r\n\r\n",
                        method, path, host, port);
    }
    if (hlen <= 0 || hlen >= (int)sizeof(req) ||
        send_all(sock, req, (size_t)hlen) != 0 ||
        (rlen > 0 && send_all(sock, req_body, rlen) != 0)) {
        net_close(sock);
        return -1;
    }

    char *hdr = malloc(HDR_BUF);
    if (!hdr) { net_close(sock); return -1; }

    char *init_body = NULL;
    size_t init_len = 0;
    int64_t content_len = -1;
    if (read_headers(sock, hdr, HDR_BUF, &init_body, &init_len,
                     &out->status, &content_len, go) != 0) {
        http_error = 4;
        dbg("headers failed: %s", url);
        free(hdr);
        net_close(sock);
        return -1;
    }

    if (content_len > 8388608 || (content_len >= 0 && init_len > (size_t)content_len)) {
        free(hdr); net_close(sock); return -1;
    }
    size_t cap = (content_len > 0) ? (size_t)content_len + 1 : (init_len + 4096);
    char *body = malloc(cap);
    if (!body) {
        free(hdr);
        net_close(sock);
        return -1;
    }
    if (init_len > 0) memcpy(body, init_body, init_len);
    size_t total = init_len;
    free(hdr);

    while (content_len < 0 || (int64_t)total < content_len) {
        if (total > 8388608) { free(body); net_close(sock); return -1; }
        if (go && !*go) { free(body); net_close(sock); return -1; }
        /* A known length already fits the buffer. */
        size_t want = content_len >= 0 ? (size_t)content_len - total : 4096;
        if (want > 8192) want = 8192;
        if (total + want + 1 > cap) {
            cap = cap * 2 + 4096;
            char *nb = realloc(body, cap);
            if (!nb) { free(body); net_close(sock); return -1; }
            body = nb;
        }
        s32 n = recv_wait_go(sock, body + total, (s32)want, 15000, go);
        if (n < 0) { free(body); net_close(sock); return -1; }
        if (n == 0) break;
        total += (size_t)n;
    }

    net_close(sock);
    if (content_len >= 0 && total != (size_t)content_len) { http_error = 5; free(body); return -1; }
    http_error = 0;
    body[total] = '\0';
    out->body = body;
    out->body_len = total;
    return 0;
}

static int http_request(const char *method, const char *url, const char *req_body, http_response_t *out)
{
    return http_request_go(method, url, req_body, out, 0, NULL);
}

int http_get_aside(const char *url, http_response_t *out, volatile bool *go)
{
    static char known[128];
    static u32 known_ip;
    char host[128], path[768];
    uint16_t port;
    memset(out, 0, sizeof *out);
    if (parse_url(url, host, sizeof host, &port, path, sizeof path) != 0) return -1;
    /* Name lookups share buffers inside libogc: one at a time, and only once per host. */
    lock();
    if (!known_ip || strcmp(known, host)) {
        struct in_addr addr = {0};
        if (!inet_aton(host, &addr)) {
            struct hostent *he = net_gethostbyname(host);
            if (he && he->h_addr_list && he->h_addr_list[0]) memcpy(&addr, he->h_addr_list[0], sizeof addr);
            else addr.s_addr = resolve(host);
        }
        known_ip = addr.s_addr;
        snprintf(known, sizeof known, "%s", host);
    }
    u32 ip = known_ip;
    unlock();
    return ip ? http_request_go("GET", url, NULL, out, ip, go) : -1;
}

static int locked_request(const char *method, const char *url, const char *body, http_response_t *out)
{
    lock();
    int rc = http_request(method, url, body, out);
    unlock();
    return rc;
}

int http_get(const char *url, http_response_t *out)
{
    return locked_request("GET", url, NULL, out);
}

int http_post(const char *url, const char *body, http_response_t *out)
{
    return locked_request("POST", url, body ? body : "", out);
}

int http_delete(const char *url, http_response_t *out)
{
    return locked_request("DELETE", url, NULL, out);
}

void http_response_free(http_response_t *r)
{
    free(r->body);
    r->body = NULL;
    r->body_len = 0;
}

static int download_unlocked(const char *url, const char *dest_path, uint64_t offset,
                             uint64_t total, http_progress_cb cb, void *user);
int http_download(const char *url, const char *dest_path, uint64_t offset,
                  uint64_t total, http_progress_cb cb, void *user)
{
    lock();
    int rc = download_unlocked(url, dest_path, offset, total, cb, user);
    unlock();
    return rc;
}

static int download_unlocked(const char *url, const char *dest_path, uint64_t offset,
                             uint64_t total, http_progress_cb cb, void *user)
{
    char host[128], path[768];
    uint16_t port = 80;
    if (parse_url(url, host, sizeof(host), &port, path, sizeof(path)) != 0)
        return -1;

    int sock = connect_host(host, port);
    if (sock < 0) return -1;

    char req[1024];
    int hlen;
    if (offset > 0) {
        hlen = snprintf(req, sizeof(req),
                        "GET %s HTTP/1.1\r\nHost: %s:%u\r\n"
                        "Range: bytes=%llu-\r\nConnection: close\r\n\r\n",
                        path, host, port, (unsigned long long)offset);
    } else {
        hlen = snprintf(req, sizeof(req),
                        "GET %s HTTP/1.1\r\nHost: %s:%u\r\n"
                        "Connection: close\r\n\r\n",
                        path, host, port);
    }
    if (hlen <= 0 || hlen >= (int)sizeof(req) || send_all(sock, req, (size_t)hlen) != 0) {
        net_close(sock);
        return -1;
    }

    char *hdr = malloc(HDR_BUF);
    char *buf = malloc(DL_CHUNK);
    if (!hdr || !buf) {
        free(hdr); free(buf);
        net_close(sock);
        return -1;
    }

    char *init_body = NULL;
    size_t init_len = 0;
    int status = 0;
    int64_t content_len = -1;
    if (read_headers(sock, hdr, HDR_BUF, &init_body, &init_len, &status, &content_len, NULL) != 0 ||
        (status != 200 && status != 206) || (status == 206 && !offset) ||
        content_len < 0 || (uint64_t)content_len < init_len ||
        (total && (uint64_t)content_len != total - (status == 206 ? offset : 0))) {
        free(hdr); free(buf);
        net_close(sock);
        return -1;
    }

    /* If server ignored Range and returned 200, restart from 0 */
    uint64_t done = (status == 206) ? offset : 0;
    if (!total) total = done + (uint64_t)content_len;
    FILE *fp = fopen(dest_path, done > 0 ? "ab" : "wb");
    if (!fp) {
        free(hdr); free(buf);
        net_close(sock);
        return -1;
    }

    int rc = 0;
    if (init_len > 0) {
        if (fwrite(init_body, 1, init_len, fp) != init_len) rc = -1;
        done += init_len;
        if (rc == 0 && cb && cb(done, total, user) != 0) rc = -2;
    }
    free(hdr);

    while (rc == 0 && (content_len < 0 || done < (uint64_t)((status == 206 ? offset : 0) + (uint64_t)content_len))) {
        s32 n = recv_wait(sock, buf, DL_CHUNK, 30000);
        if (n < 0) { rc = -1; break; }
        if (n == 0) break;
        if (fwrite(buf, 1, (size_t)n, fp) != (size_t)n) { rc = -1; break; }
        done += (uint64_t)n;
        if (cb && cb(done, total, user) != 0) { rc = -2; break; }
    }

    if (fclose(fp) != 0) rc = -1;
    if (!rc && (content_len < 0 || done != (status == 206 ? offset : 0) + (uint64_t)content_len))
        rc = -1;
    free(buf);
    net_close(sock);
    return rc;
}

int http_upload(const char *url, const char *file, size_t size)
{
    char host[128], path[768], req[1024];
    uint16_t port;
    if (parse_url(url, host, sizeof(host), &port, path, sizeof(path))) return -1;
    FILE *fp = fopen(file, "rb");
    if (!fp) return -1;
    int sock = connect_host(host, port);
    char *buf = malloc(HDR_BUF);
    int rc = -1;
    if (sock < 0 || !buf) goto end;
    int len = snprintf(req, sizeof(req),
        "POST %s HTTP/1.1\r\nHost: %s:%u\r\nContent-Type: application/octet-stream\r\n"
        "Content-Length: %zu\r\nConnection: close\r\n\r\n", path, host, port, size);
    if (len <= 0 || len >= (int)sizeof(req) || send_all(sock, req, len)) goto end;
    while (size) {
        size_t n = size < HDR_BUF ? size : HDR_BUF;
        if (fread(buf, 1, n, fp) != n || send_all(sock, buf, n)) goto end;
        size -= n;
    }
    char *body;
    size_t initial;
    int status;
    int64_t length;
    if (!read_headers(sock, buf, HDR_BUF, &body, &initial, &status, &length, NULL)
        && status == 201) rc = 0;
end:
    if (sock >= 0) net_close(sock);
    free(buf);
    fclose(fp);
    return rc;
}

// Stream split WBFS parts without buffering a disc in MEM1. The desktop checks
// the trailer and disc header before publishing the directory and returning 201.
int http_send_disc(const char *url,char paths[][288],const uint64_t *sizes,int count,
                   uint64_t total,http_progress_cb cb)
{
    char host[128],path[768],req[1024];
    uint16_t port;
    if(parse_url(url,host,sizeof host,&port,path,sizeof path))return -1;
    int sock=connect_host(host,port);
    if(sock<0)return -1;
    char *buf=malloc(DL_CHUNK);
    FILE *f=NULL;
    int result=-1;
    int n=snprintf(req,sizeof req,"POST %s HTTP/1.1\r\nHost: %s:%u\r\nContent-Type: application/octet-stream\r\nContent-Length: %llu\r\nConnection: close\r\n\r\n",path,host,port,(unsigned long long)total+4);
    if(!buf||n<=0||n>=(int)sizeof req||send_all(sock,req,n))goto end;
    uint32_t table[256],crc=0xffffffff;
    for(unsigned i=0;i<256;i++){
        uint32_t x=i;
        for(int j=0;j<8;j++)x=(x>>1)^((x&1)?0xedb88320:0);
        table[i]=x;
    }
    uint64_t sent=0;
    for(int i=0;i<count;i++){
        f=fopen(paths[i],"rb");
        if(!f)goto end;
        uint64_t left=sizes[i];
        while(left){
            size_t len=left<DL_CHUNK?(size_t)left:DL_CHUNK;
            if(fread(buf,1,len,f)!=len||send_all(sock,buf,len))goto end;
            for(size_t j=0;j<len;j++)crc=table[(crc^(unsigned char)buf[j])&255]^(crc>>8);
            sent+=len;left-=len;
            if(cb(sent,total,"Copying to computer")){result=-2;goto end;}
        }
        fclose(f);f=NULL;
    }
    crc=htonl(~crc);
    if(send_all(sock,(char *)&crc,4))goto end;
    char *body;
    size_t initial;
    int status;
    int64_t length;
    if(!read_headers(sock,buf,HDR_BUF,&body,&initial,&status,&length,NULL)&&status==201)result=0;
end:
    if(f)fclose(f);
    free(buf);
    net_close(sock);
    return result;
}
