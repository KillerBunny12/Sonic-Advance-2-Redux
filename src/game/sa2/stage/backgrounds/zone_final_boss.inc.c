#include "game/globals.h"
#include "game/shared/stage/camera.h"
#include "game/shared/stage/player.h"

#if PORTABLE && (DISPLAY_HEIGHT > 160)
// The floors of the boss rush are filled underneath with plain dark blue tiles, and the rows past them
// with the same tile in another palette. The taller screen shows them: clear them so the Earth shows
// under the floors. The last arena has a ceiling made of them, so they are put back there.
#define XX_FILL_PIXELS   0x99
#define XX_CEILING_START 42780

static void UpdateFloorFill(void)
{
    static u16 sCleared[32];
    static u8 sNumCleared;
    u8 *chr = (u8 *)BG_VRAM;
    bool8 ceiling = (gBossIndex >= 7) && (gCamera.x + DISPLAY_WIDTH >= XX_CEILING_START);
    s32 t, b;

    if (ceiling) {
        while (sNumCleared != 0) {
            sNumCleared--;
            memset(chr + sCleared[sNumCleared] * 32, XX_FILL_PIXELS, 32);
        }
        return;
    }

    for (t = 1; t < 0x200; t++) {
        u8 *p = chr + t * 32;
        if (p[0] != XX_FILL_PIXELS)
            continue;
        for (b = 1; b < 32 && p[b] == XX_FILL_PIXELS; b++)
            ;
        if (b == 32) {
            memset(p, 0, 32);
            if (sNumCleared < ARRAY_COUNT(sCleared))
                sCleared[sNumCleared++] = t;
        }
    }
}
#endif

void StageBgUpdate_ZoneFinalActXX(UNUSED s32 x, UNUSED s32 y)
{
    if (!PLAYER_IS_ALIVE) {
        gStageTime--;
    }

#if PORTABLE && (DISPLAY_HEIGHT > 160)
    UpdateFloorFill();
#endif
    gHBlankCallbacks[gNumHBlankCallbacks++] = HBlankCB_BgUpdateZoneFinalActXX;
    gFlags |= FLAGS_EXECUTE_HBLANK_CALLBACKS;
}
