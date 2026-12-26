#ifndef DOS_KEYBOARD_H
#define DOS_KEYBOARD_H
#include "deceptus/types.h"

/* the keyboard through its own interrupt handler (int 9): the game reads which keys are held, not
 * the BIOS's typed characters. */
DeceptusU8 keyboardOpen(void);
void keyboardClose(void);
/* forgets held keys, after a pause the game must not see a key from. */
void keyboardReset(void);
/* the game's buttons (DECEPTUS_LEFT and the others in include/deceptus/engine.h) held now. */
DeceptusU16 keyboardButtons(void);
/* whether F10 was pressed since the last call: the program's own quit key. */
DeceptusU8 keyboardQuit(void);
#endif
