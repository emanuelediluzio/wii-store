#pragma once
/* The <arg> entries of a Homebrew Channel meta.xml, as consecutive C strings. The Homebrew Channel
   passes them to the program, so a program started from Wii Store gets the same ones. Edits xml in
   place; returns the bytes written to out. An entry that does not fit is left out. */
#include <string.h>

static inline int meta_args(char *xml, char *out, int room)
{
    for (char *c; (c = strstr(xml, "<!--"));) {   /* examples are often commented out */
        char *e = strstr(c, "-->");
        if (!e) { *c = 0; break; }
        memmove(c, e + 3, strlen(e + 3) + 1);
    }
    int n = 0;
    for (char *p = xml, *e; (p = strstr(p, "<arg>")) && (e = strstr(p, "</arg>")); p = e) {
        p += 5;
        int len = (int)(e - p);
        if (len < 1 || len >= room - n) continue;
        memcpy(out + n, p, len);
        out[n + len] = 0;
        n += len + 1;
    }
    return n;
}
