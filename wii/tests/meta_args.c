/* cc -Wall -Wextra -fsanitize=address,undefined wii/tests/meta_args.c -o /tmp/meta_args && /tmp/meta_args */
#include <assert.h>
#include <stdio.h>
#include "../source/meta_args.h"

int main(void)
{
    char out[64];
    char gx[] = "<app><arguments>\n<arg>--ios=249</arg>\n<!-- <arg>--no</arg> -->\n<arg>--usbport=2</arg></arguments></app>";
    int n = meta_args(gx, out, sizeof out);
    assert(n == 22 && !memcmp(out, "--ios=249\0--usbport=2", 22));
    char none[] = "<app><name>x</name></app>", open[] = "<arg>a", empty[] = "<arg></arg><!-- <arg>b</arg>";
    assert(!meta_args(none, out, sizeof out) && !meta_args(open, out, sizeof out) && !meta_args(empty, out, sizeof out));
    char tight[] = "<arg>12345</arg><arg>12</arg>";
    assert(meta_args(tight, out, 5) == 3 && !strcmp(out, "12"));
    char exact[] = "<arg>1234</arg>";
    assert(meta_args(exact, out, 5) == 5);
    puts("ok");
    return 0;
}
