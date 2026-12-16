#include "game/globals.h"
#include "game/shared/stage/camera.h"
#include "game/shared/stage/player.h"

#if PORTABLE && (DISPLAY_WIDTH > 240)
static u8 Zone7BgIdAt(u32 act, s32 x)
{
    u8 bgId = 0;
    u8 regionId = 0;

    if (x >= sZone7BgTransitionRegions[act][regionId]) {
        while (TRUE) {
            if (++regionId >= NUM_ZONE7_BG_TRANSITION_POSITIONS) {
                break;
            }
            if (x < sZone7BgTransitionRegions[act][regionId]) {
                bgId = regionId % 2;
                break;
            }
        };
    };

    return bgId;
}
#endif

void StageBgUpdate_Zone7Acts12(s32 x, s32 y)
{
    u32 act = !!(gCurrentLevel ^ (LEVEL_INDEX(ZONE_7, ACT_1)));
    u32 bgId = 0;

#if PORTABLE && (DISPLAY_WIDTH > 240)
    // The GBA changed between the station and space backgrounds while its 240 px view was inside a
    // tunnel. The wider view sees past both ends of the tunnel, so the middle of the tunnel splits the
    // screen: each side shows its own background, and the change can't be seen anymore
    {
        s32 i, split = -1;

        for (i = 0; i < NUM_ZONE7_BG_TRANSITION_POSITIONS; i++) {
            s32 s = sZone7BgTransitionRegions[act][i] + 120;
            if (s > x && s < x + DISPLAY_WIDTH) {
                split = s;
                break;
            }
        }

        bgId = Zone7BgIdAt(act, x + DISPLAY_WIDTH / 2 - 120);

        if (split >= 0) {
            bool32 spaceLeft = Zone7BgIdAt(act, split - 121) != 0;

            Zone7BgUpdate_Inside(x, y);
            memcpy(gPortBg3Lines.ofs, gBgOffsetsHBlankPrimary, sizeof(gPortBg3Lines.ofs));
            Zone7BgUpdate_Outside(x, y);
            gDispCnt |= DISPCNT_BG0_ON | DISPCNT_BG3_ON;

            gPortBg3Lines.on = TRUE;
            gPortBg3Lines.bg0X0 = spaceLeft ? 0 : (split - x);
            gPortBg3Lines.bg0X1 = spaceLeft ? (split - x) : DISPLAY_WIDTH;

            gPlayer.unk99[15] = bgId;
            return;
        }
    }
#else
    {
        u8 regionId = 0;

        if (x >= sZone7BgTransitionRegions[act][regionId]) {
            while (TRUE) {
                if (++regionId >= NUM_ZONE7_BG_TRANSITION_POSITIONS) {
                    break;
                }
                if (x < sZone7BgTransitionRegions[act][regionId]) {
                    bgId = regionId % 2;
                    break;
                }
            };
        };
    }
#endif

    if (bgId == 0) {
        Zone7BgUpdate_Inside(x, y);
    } else {
        Zone7BgUpdate_Outside(x, y);
    }

    gPlayer.unk99[15] = bgId;
}

void StageBgUpdate_Zone7ActBoss(UNUSED s32 x, UNUSED s32 y)
{
    if (!PLAYER_IS_ALIVE) {
        gStageTime--;
    }

    Zone7BgUpdate_Inside(gStageTime, 945);
}
