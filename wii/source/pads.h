#ifndef WS_PADS_H
#define WS_PADS_H
#include "storage.h"
/* PlayStation 4 pads in Wii games, through fakemote (github.com/itskobold/fakemote): a module
   inside a cIOS that shows the pad to the game as a Wii Remote. */
enum { PAD_NORMAL, PAD_WIIMOTE, PAD_NUNCHUK, PAD_CLASSIC, PAD_MODES };
int pads_slot(void);                                   /* the cIOS that has the module, 0 none */
int pads_choice(const ws_storage_t *dev, const char *id);
bool pads_choose(const ws_storage_t *dev, const char *id, int mode);
void pads_before_launch(const ws_storage_t *dev, const char *id);
const char *pads_pair(const ws_storage_t *dev);        /* starts the pairing tool, or says why not */
#endif
