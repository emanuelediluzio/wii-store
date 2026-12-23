#ifndef WS_ROOM_H
#define WS_ROOM_H
#include <stdbool.h>

/* A Friends room hosted by this Wii: same protocol as the desktop app
 * (POST http://<ip>:8090/<key>/api/v1/friends), so Wiis and computers can join. */
bool room_host_start(void);
int room_error(void); /* why room_host_start failed, for support */
bool room_hosting(void);
const char *room_code(void);  /* 8 digits, typed by friends after the address */
const char *room_address(void);
/* Applies a request from this Wii itself. Returns the HTTP status; *out is malloc'd. */
int room_local(const char *body, char **out);
#endif
