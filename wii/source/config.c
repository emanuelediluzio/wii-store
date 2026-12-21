#include <stdio.h>
#include <string.h>
#include <ctype.h>
#include "config.h"

static char *trim(char *s)
{
    while (isspace((unsigned char)*s)) s++;
    char *e = s + strlen(s);
    while (e > s && isspace((unsigned char)e[-1])) *--e = '\0';
    return s;
}

int config_load(ws_config_t *cfg, const char *path)
{
    memset(cfg, 0, sizeof(*cfg));
    strcpy(cfg->device, "usb");

    FILE *f = fopen(path, "r");
    if (!f) return -1;

    char line[256];
    while (fgets(line, sizeof(line), f)) {
        char *s = trim(line);
        if (*s == ';' || *s == '#' || *s == '\0') continue;
        char *eq = strchr(s, '=');
        if (!eq) continue;
        *eq = '\0';
        char *key = trim(s), *val = trim(eq + 1);
        if (!strcmp(key, "server"))
            snprintf(cfg->server, sizeof(cfg->server), "%s", val);
        else if (!strcmp(key, "device"))
            snprintf(cfg->device, sizeof(cfg->device), "%s", val);
    }
    fclose(f);
    return 0;
}
