#include <network.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "dbg.h"
#include "http.h"

static int sock = -1;
static struct sockaddr_in to;

void dbg_init(int argc, char **argv)
{
    for (int i = 1; i < argc; i++) {
        if (strncmp(argv[i], "log=", 4) || http_init() != 0) continue;
        memset(&to, 0, sizeof to);
        to.sin_len = 8; /* IOS socket addresses are 8 bytes */
        to.sin_family = AF_INET;
        to.sin_port = htons(5555);
        to.sin_addr.s_addr = inet_addr(argv[i] + 4);
        sock = net_socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
        dbg("log on");
        return;
    }
}

void dbg(const char *fmt, ...)
{
    if (sock < 0) return;
    char msg[256];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(msg, sizeof msg, fmt, ap);
    va_end(ap);
    if (n > (int)sizeof msg - 1) n = sizeof msg - 1;
    net_sendto(sock, msg, n, 0, (struct sockaddr *)&to, 8);
}
