#ifndef WS_DISC_H
#define WS_DISC_H
#include <stdbool.h>
#include "storage.h"

/* Reads the disc in the console drive. On success fills out->id, out->name and
 * out->platform ("discwii" or "discgc") and returns true. No disc -> false. */
bool disc_probe(ws_installed_t *out);

static inline bool disc_item(const ws_installed_t *item)
{
    return item->platform[0] == 'd' && item->platform[1] == 'i' && item->platform[2] == 's';
}
#endif
