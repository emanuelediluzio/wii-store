#ifndef WRP_CFG_H
#define WRP_CFG_H
/* Layout of /shared2/wc24/nwc24msg.cfg: see tools/nwc24msg.py. */
#define CFG_SIZE 0x400
int cfg_valid(const unsigned char *cfg);                  /* magic and checksum */
/* Point check/receive/delete at `base` and set the wakeup flag. 0 = ok. */
int cfg_apply(unsigned char *cfg, const char *base);
#endif
