#ifndef WRP_TASK_H
#define WRP_TASK_H
/*
 * /shared2/wc24/nwc24dl.bin: 0x80 header, 120 records of 16 bytes, 120
 * entries of 512 bytes. Layout from WiiBrew, libwc24 (yellows8) and
 * WiiLink's Mail-Patcher; times are minutes since 1970.
 */
#define DL_SIZE 0xF800
#define TASK_ID 0x57525053u /* "WRPS", our channel */

int dl_valid(const unsigned char *d);
int task_find(const unsigned char *d, const char *url);    /* slot or -1 */
/* Adds (or resets) our entry; returns the slot, -1 if none is free. */
int task_add(unsigned char *d, const char *url, int minutes);
int task_remove(unsigned char *d, const char *url);        /* slot or -1 */
unsigned dl_be32(const unsigned char *p);
#define DL_RECORD(d, i) ((d) + 0x80 + 16 * (i))
#define DL_ENTRY(d, i)  ((d) + 0x800 + 512 * (i))
#endif
