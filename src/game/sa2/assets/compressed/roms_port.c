#include "global.h"
#include "game/sa2/assets/compressed/roms.h"

#if PORTABLE
// Redux (PC): the Tiny Chao Garden is a separate GBA program. Its menu entry is hidden on PC and it is never loaded,
// so only the symbol is needed here (roms.c, with the real program, is left out of PC builds by the Makefile).
const u8 gMultiBootProgram_TinyChaoGarden[] = { 0 };
#endif
