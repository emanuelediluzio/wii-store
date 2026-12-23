/* Friends room hosted by this Wii. A port of the desktop room (desktop-rs/src/friends.rs):
 * same request and response lines, limits and status codes. LAN only: friends on other
 * networks need a computer with Tailscale, or a forwarded port on the router. */
#include "room.h"
#include "avatars.h"
#include <gccore.h>
#include <network.h>
#include <ogc/lwp_watchdog.h>
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

#define MAX_MEMBERS 24
#define MAX_MESSAGES 150
#define MAX_PLAYS 64
#define MAX_BODY 560
#define MAX_VALUE 96
#define MAX_OUT 32768

typedef struct {
    char id[33], nick[17], icon[257], bio[41];
    u64 seen, last;
    u32 fav; /* bit i = member i is a favorite */
} member_t;
typedef struct {
    char from[17], to[17], kind[8], text[MAX_VALUE + 1];
} msg_t;
typedef struct {
    char title[MAX_VALUE + 1];
    unsigned n;
} play_t;

static member_t mem[MAX_MEMBERS];
static int nmem;
static msg_t msgs[MAX_MESSAGES];
static int mfirst, mcount;
static play_t plays[MAX_PLAYS];
static int nplays;
static mutex_t lock = LWP_MUTEX_NULL;
static lwp_t thread = LWP_THREAD_NULL;
static bool running;
static char code[9], key[33], address[20];
static u8 stack[32768] ATTRIBUTE_ALIGN(32);

bool room_hosting(void) { return running; }
const char *room_code(void) { return code; }
const char *room_address(void) { return address; }

static bool valid_icon(const char *s)
{
    for (int i = 0; i < AVATAR_COUNT; i++)
        if (!strcmp(s, avatar_names[i])) return true;
    size_t n = strlen(s);
    if (n != 144 && n != 256) return false;
    for (size_t i = 0; i < n; i++)
        if (!isxdigit((unsigned char)s[i])) return false;
    return true;
}
static int find_nick(const char *who, int not)
{
    for (int i = 0; i < nmem; i++)
        if (i != not && !strcasecmp(mem[i].nick, who)) return i;
    return -1;
}
static char *trim(char *s)
{
    while (*s == ' ') s++;
    size_t n = strlen(s);
    while (n && s[n - 1] == ' ') s[--n] = 0;
    return s;
}
static bool online(const member_t *m) { return ticks_to_secs(gettime() - m->seen) < 20; }

static int me_index;
static int order(const void *pa, const void *pb)
{
    int a = *(const int *)pa, b = *(const int *)pb;
    u32 fav = mem[me_index].fav;
    int ka[3] = {a != me_index, !(fav >> a & 1), !online(&mem[a])};
    int kb[3] = {b != me_index, !(fav >> b & 1), !online(&mem[b])};
    for (int i = 0; i < 3; i++)
        if (ka[i] != kb[i]) return ka[i] - kb[i];
    return strcasecmp(mem[a].nick, mem[b].nick);
}

static int update(const char *body, char **out)
{
    char buf[MAX_BODY + 1];
    size_t len = strlen(body);
    if (len > MAX_BODY) return 400;
    for (size_t i = 0; i < len; i++)
        if (body[i] < 32 || body[i] > 126) return 400;
    memcpy(buf, body, len + 1);
    char *f[6];
    char *p = buf;
    for (int i = 0; i < 6; i++) {
        f[i] = p;
        if (i == 5) break;
        char *sep = strchr(p, '|');
        if (!sep) return 400;
        *sep = 0;
        p = sep + 1;
    }
    char *id = f[0], *nick = f[1], *icon = f[2], *bio = f[3], *op = f[4], *value = f[5];
    size_t nl = strlen(nick);
    if (strlen(id) != 32 || nl < 2 || nl > 16 || !valid_icon(icon) || strlen(bio) > 40 ||
        strlen(value) > MAX_VALUE || strchr(value, '|'))
        return 400;
    for (int i = 0; i < 32; i++)
        if (!isxdigit((unsigned char)id[i])) return 400;
    for (size_t i = 0; i < nl; i++)
        if (!isalnum((unsigned char)nick[i]) && nick[i] != '_' && nick[i] != '-') return 400;
    bool say = !strcmp(op, "say"), invite = !strcmp(op, "invite"), star = !strcmp(op, "star"),
         play = !strcmp(op, "play");
    if (!say && !invite && !star && !play && strcmp(op, "poll")) return 400;

    int me = -1;
    for (int i = 0; i < nmem; i++)
        if (!strcasecmp(mem[i].id, id)) me = i;
    if (find_nick(nick, me) >= 0) return 409;
    if (me < 0 && nmem >= MAX_MEMBERS) return 503;
    int target = -1;
    if (star && (target = find_nick(value, me)) < 0) return 404;
    const char *to = "";
    char *text = value;
    if ((say || invite) && *value == '@') {
        char *who = value + 1, *sp = strchr(who, ' ');
        text = sp ? sp + 1 : who + strlen(who);
        if (sp) *sp = 0;
        int t = find_nick(who, me);
        if (t < 0) return 404;
        to = mem[t].nick;
    }
    u64 now = gettime();
    if (me < 0) {
        me = nmem++;
        memset(&mem[me], 0, sizeof mem[me]);
        snprintf(mem[me].id, sizeof mem[me].id, "%s", id);
    }
    member_t *u = &mem[me];
    u->seen = now;
    snprintf(u->nick, sizeof u->nick, "%s", nick);
    snprintf(u->icon, sizeof u->icon, "%s", icon);
    snprintf(u->bio, sizeof u->bio, "%s", bio);
    if (target >= 0) u->fav ^= 1u << target;
    text = trim(text);
    if (play) {
        if (!*text || *text == '@') return 400;
        int k = -1;
        for (int i = 0; i < nplays; i++)
            if (!strcmp(plays[i].title, text)) k = i;
        if (k < 0) {
            if (nplays < MAX_PLAYS)
                k = nplays++;
            else
                for (int i = k = 0; i < nplays; i++)
                    if (plays[i].n < plays[k].n) k = i;
            snprintf(plays[k].title, sizeof plays[k].title, "%s", text);
            plays[k].n = 0;
        }
        plays[k].n++;
    }
    if (say || invite || play) {
        if (!*text) return 400;
        if (u->last && ticks_to_millisecs(now - u->last) < 450) return 429;
        u->last = now;
        if (mcount == MAX_MESSAGES) {
            mfirst = (mfirst + 1) % MAX_MESSAGES;
            mcount--;
        }
        msg_t *m = &msgs[(mfirst + mcount++) % MAX_MESSAGES];
        snprintf(m->from, sizeof m->from, "%s", nick);
        snprintf(m->to, sizeof m->to, "%s", to);
        snprintf(m->kind, sizeof m->kind, "%s", op);
        snprintf(m->text, sizeof m->text, "%s", text);
    }

    char *o = malloc(MAX_OUT);
    if (!o) return 503;
    int w = 0, idx[MAX_MEMBERS];
    for (int i = 0; i < nmem; i++) idx[i] = i;
    me_index = me;
    qsort(idx, nmem, sizeof idx[0], order);
    for (int i = 0; i < nmem && w < MAX_OUT - 400; i++) {
        member_t *m = &mem[idx[i]];
        w += snprintf(o + w, MAX_OUT - w, "%sP|%s|%d|%d|%s|%s", w ? "\n" : "", m->nick, online(m),
                      (int)(u->fav >> idx[i] & 1), m->icon, m->bio);
    }
    for (int i = 0; i < mcount && w < MAX_OUT - 160; i++) {
        msg_t *m = &msgs[(mfirst + i) % MAX_MESSAGES];
        if (*m->to && strcasecmp(m->to, nick) && strcasecmp(m->from, nick)) continue;
        w += snprintf(o + w, MAX_OUT - w, "\nM|%s|%s|%s|%s", m->from, m->to, m->kind, m->text);
    }
    *out = o;
    return 200;
}

int room_local(const char *body, char **out)
{
    *out = NULL;
    LWP_MutexLock(lock);
    int st = update(body, out);
    LWP_MutexUnlock(lock);
    return st;
}

static void reply(s32 c, int st, const char *body)
{
    const char *text = st == 200 ? "OK" : st == 400 ? "Bad Request" : st == 404 ? "Not Found"
                     : st == 409 ? "Conflict" : st == 429 ? "Too Many Requests"
                                 : "Service Unavailable";
    char head[160];
    int n = body ? strlen(body) : 0;
    int h = snprintf(head, sizeof head,
                     "HTTP/1.1 %d %s\r\nContent-Type: text/plain\r\nContent-Length: %d\r\n"
                     "Connection: close\r\n\r\n",
                     st, text, n);
    net_send(c, head, h, 0);
    for (int sent = 0; sent < n;) {
        int k = net_send(c, body + sent, n - sent > 4096 ? 4096 : n - sent, 0);
        if (k <= 0) break;
        sent += k;
    }
}

static void handle(s32 c)
{
    static char req[2048];
    int got = 0, need = -1;
    char *body = NULL;
    while (got < (int)sizeof req - 1) {
        int k = net_recv(c, req + got, sizeof req - 1 - got, 0);
        if (k <= 0) break;
        got += k;
        req[got] = 0;
        if (!body && (body = strstr(req, "\r\n\r\n"))) {
            body += 4;
            need = 0;
            for (char *l = strstr(req, "\r\n"); l && l < body; l = strstr(l + 2, "\r\n"))
                if (!strncasecmp(l + 2, "Content-Length:", 15)) need = atoi(l + 17);
        }
        if (body && got - (body - req) >= need) break;
    }
    char path[64];
    snprintf(path, sizeof path, "POST /%s/api/v1/friends ", key);
    if (!body || strncmp(req, path, strlen(path))) {
        reply(c, 404, NULL);
        return;
    }
    if (need < 0 || need > MAX_BODY || got - (body - req) < need) {
        reply(c, 400, NULL);
        return;
    }
    body[need] = 0;
    char *out = NULL;
    int st = room_local(body, &out);
    reply(c, st, st == 200 ? out : NULL);
    free(out);
}

static void *serve(void *arg)
{
    s32 s = (s32)(intptr_t)arg;
    while (running) {
        struct sockaddr_in peer;
        u32 len = sizeof peer;
        s32 c = net_accept(s, (struct sockaddr *)&peer, &len);
        if (c < 0) {
            usleep(100000);
            continue;
        }
        handle(c);
        net_close(c);
    }
    net_close(s);
    return NULL;
}

static int failed;
int room_error(void) { return failed; }

bool room_host_start(void)
{
    if (running) return true;
    char ip_text[16] = "";
    u32 ip = net_gethostip();
    if (ip) {
        struct in_addr a = {ip};
        snprintf(address, sizeof address, "%s", inet_ntoa(a));
    } else if (if_config(ip_text, NULL, NULL, true, 3) >= 0 && *ip_text) {
        snprintf(address, sizeof address, "%s", ip_text);
        ip = inet_addr(ip_text);
    } else {
        failed = 1;
        return false;
    }
    s32 s = net_socket(AF_INET, SOCK_STREAM, IPPROTO_IP);
    if (s < 0) { failed = 2; return false; }
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(8090);
    sa.sin_addr.s_addr = INADDR_ANY;
    s32 rc = net_bind(s, (struct sockaddr *)&sa, sizeof sa);
    if (rc < 0 || (rc = net_listen(s, 4)) < 0) {
        failed = rc < -99 ? 3 : 300 - rc;
        net_close(s);
        return false;
    }
    u64 t = gettime();
    snprintf(code, sizeof code, "%08u", (unsigned)((t ^ (t >> 29) ^ ip) % 100000000u));
    snprintf(key, sizeof key, "000000000000000000000000%s", code);
    if (lock == LWP_MUTEX_NULL) LWP_MutexInit(&lock, false);
    running = true;
    if (LWP_CreateThread(&thread, serve, (void *)(intptr_t)s, stack, sizeof stack, 60) < 0) {
        failed = 4;
        running = false;
        net_close(s);
        return false;
    }
    return true;
}
