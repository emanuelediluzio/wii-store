/* Host stand-ins for nand_isfs.c and http.c, to run the Wii sync logic on a PC.
 * Usage: wii_sync_host <server> <nand dir> <usb dir>/ <sd dir>/ <backups dir> */
#include <arpa/inet.h>
#include <dirent.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>
#include "http.h"
#include "saves.h"
#include "sha1.h"
#include "sync.h"

static const char *nand;

int http_request(const char *method, const char *url, const char *type,
                 const void *body, size_t len, http_response_t *out)
{
    char host[64], head[512];
    int port, at = 0;
    memset(out, 0, sizeof(*out));
    if (sscanf(url, "http://%63[^:]:%d%n", host, &port, &at) != 2) return -1;
    struct sockaddr_in sa = {0};
    sa.sin_family = AF_INET;
    sa.sin_port = htons(port);
    sa.sin_addr.s_addr = inet_addr(host);
    int s = socket(AF_INET, SOCK_STREAM, 0);
    if (s < 0 || connect(s, (struct sockaddr *)&sa, sizeof(sa))) return -1;
    int n = snprintf(head, sizeof(head), "%s %s HTTP/1.0\r\nContent-Type: %s\r\nContent-Length: %zu\r\n\r\n",
                     method, url + at, type ? type : "application/json", len);
    if (write(s, head, n) != n || (len && write(s, body, len) != (ssize_t)len)) return -1;
    size_t cap = 1 << 16, total = 0;
    char *buf = malloc(cap);
    ssize_t r;
    while ((r = read(s, buf + total, cap - total - 1)) > 0) {
        total += r;
        if (cap - total < 4096) buf = realloc(buf, cap *= 2);
    }
    close(s);
    buf[total] = 0;
    char *sep = strstr(buf, "\r\n\r\n"), *sp = strchr(buf, ' ');
    if (!sep || !sp) return -1;
    out->status = atoi(sp + 1);
    out->len = total - (sep + 4 - buf);
    memmove(buf, sep + 4, out->len + 1);
    out->body = buf;
    return 0;
}

void http_free(http_response_t *r) { free(r->body); memset(r, 0, sizeof(*r)); }

static void full(char *out, size_t n, const char *tid, const char *path)
{
    snprintf(out, n, "%s/title/%s/data%s%s", nand, tid, *path ? "/" : "", path);
}

int nand_read(const char *tid, const char *path, uint8_t **buf, uint32_t *size)
{
    char p[512];
    full(p, sizeof(p), tid, path);
    FILE *f = fopen(p, "rb");
    if (!f) return -1;
    *buf = malloc(1 << 25);
    *size = fread(*buf, 1, 1 << 25, f);
    fclose(f);
    return 0;
}

bool nand_has_title(const char *tid)
{
    char p[512];
    struct stat st;
    full(p, sizeof(p), tid, "");
    return !stat(p, &st);
}

int nand_scan(wrp_list_t *out)
{
    static const char *types[] = {"00010000", "00010001", "00010004"};
    for (int h = 0; h < 3; h++) {
        char base[512];
        snprintf(base, sizeof(base), "%s/title/%s", nand, types[h]);
        DIR *d = opendir(base);
        if (!d) continue;
        struct dirent *e, *f;
        while ((e = readdir(d))) {
            char tid[20], data[512];
            snprintf(tid, sizeof(tid), "%s/%.8s", types[h], e->d_name);
            if (strlen(e->d_name) != 8 || !valid_tid(tid)) continue;
            full(data, sizeof(data), tid, "");
            DIR *dd = opendir(data);
            if (!dd) continue;
            wrp_title_t *t = list_add(out, tid);
            while ((f = readdir(dd))) {          /* flat folders only */
                uint8_t *buf;
                uint32_t size;
                char sha[41], p[1024];
                struct stat st;
                snprintf(p, sizeof(p), "%s/%s", data, f->d_name);
                if (stat(p, &st) || !S_ISREG(st.st_mode) || !valid_path(f->d_name)) continue;
                if (nand_read(tid, f->d_name, &buf, &size)) continue;
                sha1_hex(buf, size, sha);
                free(buf);
                title_add(t, f->d_name, size, sha);
            }
            closedir(dd);
            if (!t->nfiles) out->count--;
        }
        closedir(d);
    }
    return 0;
}

int nand_write_title(const wrp_title_t *t, uint8_t *const *bufs)
{
    for (int i = 0; i < t->nfiles; i++) {
        char p[512];
        full(p, sizeof(p), t->tid, t->files[i].path);
        FILE *f = fopen(p, "wb");
        if (!f) return -1;
        fwrite(bufs[i], 1, t->files[i].size, f);
        fclose(f);
    }
    return 0;
}

static void say(const char *m) { printf("%s\n", m); }

int main(int argc, char **argv)
{
    if (argc != 6) return 2;
    nand = argv[2];
    const char *drives[] = {argv[3], argv[4]};
    cards_set_roots(drives, 2, argv[5]);
    wrp_sync_result_t r;
    int rc = sync_run(argv[1], &r, say);
    printf("RESULT up=%d down=%d conflicts=%d skipped=%d errors=%d standby=%d\n",
           r.uploaded, r.downloaded, r.conflicts, r.skipped, r.errors, r.standby);
    return rc ? 1 : 0;
}
