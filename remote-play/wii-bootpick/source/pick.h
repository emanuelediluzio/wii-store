#ifndef WRP_PICK_H
#define WRP_PICK_H
#define NBI_SIZE 0x1020
#define CHANNEL_ID "0001000857525053" /* see tools/make_channel.py */
/* 1 if this NANDBOOTINFO is a WiiConnect24 boot order for our channel. */
int pick_is_remote(const unsigned char *nbi);
#endif
