#ifndef WRP_SYNC_H
#define WRP_SYNC_H

/*
 * One sync round as device "wii", against sync/sync_server.py. Same protocol
 * as sync/client.py. Portable C: tests/test_wii_sync.py builds it on the host.
 */
typedef struct {
    int uploaded, downloaded, conflicts, skipped, errors;
    int standby;        /* server: this boot was a remote wake */
} wrp_sync_result_t;

int sync_run(const char *server, wrp_sync_result_t *res, void (*log)(const char *msg));

#endif
