#ifndef WRP_SHA1_H
#define WRP_SHA1_H
#include <stddef.h>
/* SHA-1 of a buffer as 40 lowercase hex characters plus NUL. */
void sha1_hex(const void *data, size_t len, char out[41]);
#endif
