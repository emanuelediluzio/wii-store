#ifndef WRP_PERMS_H
#define WRP_PERMS_H
/*
 * Saves belong to their games. With AHBPROT (given by the Homebrew Channel or
 * a forwarder) the running IOS can be patched in memory so that this program
 * may read and write them; nothing is installed and a reboot undoes it.
 * Returns 1 patched, 0 not needed or not possible.
 */
int perms_unlock_nand(void);
#endif
