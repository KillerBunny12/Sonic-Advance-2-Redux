#include "global.h"
#include "core.h"
#include "flags.h"
#include "multi_sio.h"
#include "sprite.h"
#include "background.h"
#include "task.h"

#include "game/shared/stage/stage.h"
#include "game/sa2/ui/course_select.h"
#include "game/sa2/multiplayer/results.h"
#include "game/sa2/multiplayer/multipak_connection.h"
#include "game/sa2/ui/multiplayer_lobby.h"
#include "game/sa2/save.h"

#ifdef TEAMPLAY_AVAILABLE
#include "game/sa2/multiplayer/team_play.h"
#endif
#include "lib/m4a/m4a.h"

#include "constants/sa2/animations.h"
#include "constants/sa2/songs.h"
#include "constants/sa2/text.h"
#include "constants/sa2/tilemaps.h"

#if PORTABLE
// Port: the 240x160 layout is centred in the wide view (426x240) and clipped with a window
#define PORT_RX 93
#define PORT_RY 40
#define PORT_BACKDROP()                                                                                                                    \
    (gBgPalette[0] = 0x7FFF, gBgScrollRegs[1][0] = (gBgScrollRegs[1][0] - 1) & 0xFF, gBgScrollRegs[1][1] = (gBgScrollRegs[1][1] + 1) & 0xFF,    \
     gFlags |= FLAGS_UPDATE_BACKGROUND_PALETTES)
#else
#define PORT_RX 0
#define PORT_RY 0
#define PORT_BACKDROP() ((void)0)
#endif

struct MultiplayerResultsScreen {
    Background unk0;
    Background unk40;
    // TODO: these may be the wrong way around
    Sprite resultRows[MULTI_SIO_PLAYERS_MAX];
    Sprite characterRows[MULTI_SIO_PLAYERS_MAX];
    u16 animStep;
    u8 numPlayers;
    u8 mode;
    u8 unk204;
}; /* size 0x208 */

static void sub_805C0F0(void);
static void sub_805C30C(void);
static void sub_805C3D0(void);
static void sub_805C69C(void);
static void sub_805C504(void);

static const TileInfo gUnknown_080D9100[][7] = {
    [LANG_DEFAULT] = {
        TextElementAlt3(0, 0, 1077),
        TextElementAlt3(1, 0, 1077),
        TextElementAlt3(2, 0, 1077),
        TextElementAlt3(3, 0, 1077),
        TextElementAlt3(4, 0, 1077),
        TextElementAlt3(5, 0, 1077),
        TextElementAlt3(6, 0, 1077),
    },
    [LANG_JAPANESE] = {
        TextElementAlt3(0, 0, 1077),
        TextElementAlt3(1, 0, 1077),
        TextElementAlt3(2, 0, 1077),
        TextElementAlt3(3, 0, 1077),
        TextElementAlt3(4, 0, 1077),
        TextElementAlt3(5, 0, 1077),
        TextElementAlt3(6, 0, 1077),
    },
    [LANG_ENGLISH] = {
        TextElementAlt3(0, 0, 1089),
        TextElementAlt3(1, 0, 1089),
        TextElementAlt3(2, 0, 1089),
        TextElementAlt3(3, 0, 1089),
        TextElementAlt3(4, 0, 1089),
        TextElementAlt3(5, 0, 1089),
        TextElementAlt3(6, 0, 1089),
    },
    [LANG_GERMAN] = {
        TextElementAlt3(0, 0, 1090),
        TextElementAlt3(1, 0, 1090),
        TextElementAlt3(2, 0, 1090),
        TextElementAlt3(3, 0, 1089),
        TextElementAlt3(4, 0, 1089),
        TextElementAlt3(5, 0, 1089),
        TextElementAlt3(6, 0, 1089),
    },
    [LANG_FRENCH] = {
        TextElementAlt3(0, 0, 1091),
        TextElementAlt3(1, 0, 1091),
        TextElementAlt3(2, 0, 1091),
        TextElementAlt3(3, 0, 1089),
        TextElementAlt3(4, 0, 1089),
        TextElementAlt3(5, 0, 1089),
        TextElementAlt3(6, 0, 1089),
    },
    [LANG_SPANISH] = {
        TextElementAlt3(0, 0, 1092),
        TextElementAlt3(1, 0, 1092),
        TextElementAlt3(2, 0, 1092),
        TextElementAlt3(3, 0, 1089),
        TextElementAlt3(4, 0, 1089),
        TextElementAlt3(5, 0, 1089),
        TextElementAlt3(6, 0, 1089),
    },
    [LANG_ITALIAN] = {
        TextElementAlt3(0, 0, 1093),
        TextElementAlt3(1, 0, 1093),
        TextElementAlt3(2, 0, 1093),
        TextElementAlt3(3, 0, 1089),
        TextElementAlt3(4, 0, 1089),
        TextElementAlt3(5, 0, 1089),
        TextElementAlt3(6, 0, 1089),
    },
};

static const TileInfo sResultsScreenPlayerCursor[MULTI_SIO_PLAYERS_MAX] = {
    TextElementAlt4(SA2_ANIM_VARIANT_MP_MSG_1P, 0, SA2_ANIM_MP_MSG),
    TextElementAlt4(SA2_ANIM_VARIANT_MP_MSG_2P, 0, SA2_ANIM_MP_MSG),
    TextElementAlt4(SA2_ANIM_VARIANT_MP_MSG_3P, 0, SA2_ANIM_MP_MSG),
    TextElementAlt4(SA2_ANIM_VARIANT_MP_MSG_4P, 0, SA2_ANIM_MP_MSG),
};

static const u16 sResultsScreenBgSelectedCharacters[] = {
    [LANG_DEFAULT] = TM_MP_CHARACTERS_SELECTED_JP, [LANG_JAPANESE] = TM_MP_CHARACTERS_SELECTED_JP,
    [LANG_ENGLISH] = TM_MP_CHARACTERS_SELECTED_EN, [LANG_GERMAN] = TM_MP_CHARACTERS_SELECTED_DE,
    [LANG_FRENCH] = TM_MP_CHARACTERS_SELECTED_FR,  [LANG_SPANISH] = TM_MP_CHARACTERS_SELECTED_ES,
    [LANG_ITALIAN] = TM_MP_CHARACTERS_SELECTED_IT,
};

void CreateMultiplayerResultsScreen(u8 mode)
{
    Task *t;
    struct MultiplayerResultsScreen *resultsScreen;
    Background *background;
    u32 i;
    Sprite *s;

    u32 count = 0;
    u32 lang = LOADED_SAVE->language;
    gWinRegs[4] = 0;
    gWinRegs[5] = 0;
    gWinRegs[0] = 0;
    gWinRegs[2] = 0;
    gWinRegs[1] = 0;
    gWinRegs[3] = 0;
    gDispCnt = 0x40;
    gBgCntRegs[3] = 0x5E0B;
    gBldRegs.bldCnt = 0;
    gBldRegs.bldY = 0;

    gMultiplayerMissingHeartbeats[3] = 0;
    gMultiplayerMissingHeartbeats[2] = 0;
    gMultiplayerMissingHeartbeats[1] = 0;
    gMultiplayerMissingHeartbeats[0] = 0;

    INIT_BG_SPRITES_LAYER_64(3);

    DmaFill32(3, 0, (void *)VRAM + 0x9fe0, 0x40);
    t = TaskCreate(sub_805C0F0, sizeof(struct MultiplayerResultsScreen), 0x2000, 0, NULL);
    resultsScreen = TASK_DATA(t);

    resultsScreen->animStep = 0;

    for (i = 0; i < MULTI_SIO_PLAYERS_MAX; i++) {
        if (!CONNECTION_REGISTERED(i)) {
            break;
        }
    }

    resultsScreen->numPlayers = i;
    resultsScreen->mode = mode;

    if (mode != MULTIPLAYER_RESULTS_MODE_CHARACTER_SELECTION) {
        resultsScreen->unk204 = 222;
    } else {
        resultsScreen->unk204 = 0;
    }

    background = &resultsScreen->unk0;
    background->graphics.dest = (void *)BG_SCREEN_ADDR(16);
    background->graphics.anim = 0;
    background->layoutVram = (void *)BG_SCREEN_ADDR(30);
    background->unk18 = 0;
    background->unk1A = 0;
    background->tilemapId = sResultsScreenBgSelectedCharacters[lang];
    background->unk1E = 0;
    background->unk20 = 0;
    background->unk22 = 0;
    background->unk24 = 0;
    background->targetTilesX = 0x1E;
    background->targetTilesY = 0x20;
    background->paletteOffset = 0;
    background->flags = BACKGROUND_FLAGS_BG_ID(3);
    DrawBackground(background);
#if PORTABLE
    {
        // Port: the scrolling "SA2" background of the VS screens, behind the strips
        Background *bg1 = &resultsScreen->unk40;
        bg1->graphics.dest = (void *)BG_SCREEN_ADDR(24);
        bg1->graphics.anim = 0;
        bg1->layoutVram = (void *)BG_SCREEN_ADDR(28);
        bg1->unk18 = 0;
        bg1->unk1A = 0;
        bg1->tilemapId = TM_CHARACTER_SELECT_BACKGROUND_1;
        bg1->unk1E = 0;
        bg1->unk20 = 0;
        bg1->unk22 = 0;
        bg1->unk24 = 0;
        bg1->targetTilesX = 0x20;
        bg1->targetTilesY = 0x20;
        bg1->paletteOffset = 0;
        bg1->flags = BACKGROUND_FLAGS_BG_ID(1) | BACKGROUND_DISABLE_PALETTE_UPDATE;
        DrawBackground(bg1);
    }
    {
        // The queued map copy can be done with the widescreen map layout; write it here in the normal GBA layout
        extern const Tilemap *const gTilemaps[];
        const u16 *srcMap = gTilemaps[sResultsScreenBgSelectedCharacters[lang]]->map;
        u16 *dstMap = (u16 *)BG_SCREEN_ADDR(30);
        u32 r, c;
        PAUSE_BACKGROUNDS_QUEUE();
        for (c = 0; c < 2 * 0x400; c++)
            dstMap[c] = 0; // both screen blocks (the right one is only seen while the rows slide)
        u32 *clearTile = (u32 *)(BG_SCREEN_ADDR(16) + 511 * 32);
        for (c = 0; c < 8; c++)
            clearTile[c] = 0; // a see-through tile for the empty (white) cells, so the scrolling background shows
        for (r = 0; r < 32; r++)
            for (c = 0; c < 30; c++)
                dstMap[r * 32 + c] = srcMap[r * 30 + c] ? srcMap[r * 30 + c] : 511;
        {
            // the header text lives on white tiles: make that white see-through too (tiles used only by the header rows)
            u32 t;
            for (r = 0; r < 4; r++)
                for (c = 0; c < 30; c++) {
                    t = srcMap[r * 30 + c] & 0x3FF;
                    if (t != 0) {
                        bool8 shared = FALSE;
                        u32 rr, cc;
                        for (rr = 4; rr < 32 && !shared; rr++)
                            for (cc = 0; cc < 30; cc++)
                                if ((srcMap[rr * 30 + cc] & 0x3FF) == t) {
                                    shared = TRUE;
                                    break;
                                }
                        if (!shared) {
                            u8 *px = (u8 *)(BG_SCREEN_ADDR(16) + t * 32);
                            u32 k;
                            for (k = 0; k < 32; k++) {
                                if ((px[k] & 0x0F) == 0x0F)
                                    px[k] &= 0xF0;
                                if ((px[k] & 0xF0) == 0xF0)
                                    px[k] &= 0x0F;
                            }
                        }
                    }
                }
        }
        {
            // scrolling background: its own map block and palette row 12 (the strips use rows 0..10)
            extern const ColorRaw Palette_character_select_background_1[];
            const u16 *bgMap = gTilemaps[TM_CHARACTER_SELECT_BACKGROUND_1]->map;
            u16 *bgDst = (u16 *)BG_SCREEN_ADDR(28);
            for (r = 0; r < 32 * 32; r++)
                bgDst[r] = (bgMap[r] & 0x0FFF) | (12 << 12);
            for (r = 0; r < 16; r++) {
                u16 col = ((const u16 *)&Palette_character_select_background_1[4 * 16])[r];
                u16 cr = col & 31, cg = (col >> 5) & 31, cb = (col >> 10) & 31;
                ((u16 *)&GET_PALETTE_COLOR_BG(12, 0))[r] = cb | (cg << 5) | (cr << 10);
            }
            gBgCntRegs[1] = 0x1C0F;
            gBgCntRegs[3] = 0x5E0A;
            gBgScrollRegs[1][0] = 0;
            gBgScrollRegs[1][1] = 0;
        }
    }
    gBgScrollRegs[3][0] = (u16)(0 - PORT_RX);
    gWinRegs[WINREG_WIN0H] = WIN_RANGE(PORT_RX, PORT_RX + 240);
    gWinRegs[WINREG_WIN0V] = WIN_RANGE(0, DISPLAY_HEIGHT);
    gWinRegs[WINREG_WININ] = 0x1A;
    gWinRegs[WINREG_WINOUT] = 0x12;
#endif

    for (; count < 4; count++) {
        if (gMultiplayerRanks[count] == -1) {
            break;
        }
    }

    for (i = 0; i < MULTI_SIO_PLAYERS_MAX; i++) {
        s32 temp2 = (i + 4) * 0x800;
        if (CONNECTION_REGISTERED(i)) {
            s32 temp;
            s = &resultsScreen->resultRows[i];
            s->x = 200 + PORT_RX;
            s->y = 0x33 + (0x20 * i) + PORT_RY;
            s->graphics.dest = (void *)(OBJ_VRAM0 + (i * 0x800));
            s->oamFlags = SPRITE_OAM_ORDER(16);
            s->graphics.size = 0;
            temp = gMultiplayerRanks[i];
            if (temp == 5) {
                s->graphics.anim = gUnknown_080D9100[lang][1].anim;
                s->variant = gUnknown_080D9100[lang][1].variant;
            } else if (temp == 4) {
                s->graphics.anim = gUnknown_080D9100[lang][2].anim;
                s->variant = gUnknown_080D9100[lang][2].variant;
            } else if (count == 2 || gGameMode == GAME_MODE_TEAM_PLAY) {
                s->graphics.anim = gUnknown_080D9100[lang][0].anim;
                s->variant = gUnknown_080D9100[lang][0].variant + temp;
            } else {
                s->graphics.anim = gUnknown_080D9100[lang][3].anim;
                s->variant = gUnknown_080D9100[lang][3].variant + temp;
            }
            s->animCursor = 0;
            s->qAnimDelay = 0;
            s->prevVariant = -1;
            s->animSpeed = SPRITE_ANIM_SPEED(1.0);
            s->palId = 0;
            s->frameFlags = 0x1000;
            UpdateSpriteAnimation(s);

            s = &resultsScreen->characterRows[i];
            s->x = 0 + PORT_RX;
            s->y = 0x1F + (0x20 * i) + PORT_RY;
            s->graphics.dest = (void *)(OBJ_VRAM0 + temp2);
            s->oamFlags = SPRITE_OAM_ORDER(16);
            s->graphics.size = 0;
            s->graphics.anim = sResultsScreenPlayerCursor[i].anim;
            s->variant = sResultsScreenPlayerCursor[i].variant;
            s->animCursor = 0;
            s->qAnimDelay = 0;
            s->prevVariant = -1;
            s->animSpeed = SPRITE_ANIM_SPEED(1.0);
            s->palId = 0;
            s->frameFlags = 0x1000;
            UpdateSpriteAnimation(s);
        }
    }

    if (mode != MULTIPLAYER_RESULTS_MODE_CHARACTER_SELECTION) {
        m4aSongNumStart(MUS_VS_3);
    }
}

static void sub_805C0F0(void)
{
    struct MultiplayerResultsScreen *selectionResultsScreen;
    u16 *unk1884 = gBgOffsetsHBlankPrimary;
#if PORTABLE
    gDispCnt |= 0x3A00;
#else
    gDispCnt |= 0x1800;
#endif

    LINK_HEARTBEAT();
    PORT_BACKDROP();

    selectionResultsScreen = TASK_DATA(gCurTask);

    if ((selectionResultsScreen->animStep += 0x400) > 0xF000) {
        selectionResultsScreen->animStep = 0;

        gCurTask->main = sub_805C30C;
        sub_805C30C();
    } else {
        u32 i;
        u16 j, x;
        u16 unk200 = selectionResultsScreen->animStep >> 8;
        gFlags |= FLAGS_EXECUTE_HBLANK_COPY;
        gHBlankCopyTarget = (void *)REG_ADDR_BG3HOFS;
        gHBlankCopySize = 4;

#if PORTABLE
        for (i = 0; i < PORT_RY; i++) {
            *unk1884++ = 0;
            *unk1884++ = (u16)(0 - i);
        }
#endif
        for (x = 0, i = 0; i < 0x20; i++, x++) {
            *unk1884++ = (u16)(0 - PORT_RX);
            *unk1884++ = (u16)(selectionResultsScreen->unk204 - PORT_RY);
        }

        for (i = 0; i < MULTI_SIO_PLAYERS_MAX; i++) {
            if (!CONNECTION_REGISTERED(i)) {
                for (j = 0; j < 0x20; j++) {
                    *unk1884++ = (u16)(0 - PORT_RX);
#if PORTABLE
                    *unk1884++ = (u16)(0 - (x + j + PORT_RY)); // online play is 2 players only: no grey strips for 3P/4P
#else
                    *unk1884++ = (u16)(0xC0 - x - PORT_RY);
#endif
                }
                x += 0x20;
                continue;
            }

            if (i & 1) {
                for (j = 0; j < 0x20; j++) {
                    *unk1884++ = (u16)(0xF0 - unk200 - PORT_RX);
                    *unk1884++ = (u16)((gMultiplayerCharacters[i] * 0x20 + 0x20) - x - PORT_RY);
                }
                x += 0x20;
                continue;
            }

            for (j = 0; j < 0x20; j++) {
                *unk1884++ = (u16)(unk200 - 0xF0 - PORT_RX);
                *unk1884++ = (u16)((gMultiplayerCharacters[i] * 0x20 + 0x20) - x - PORT_RY);
            }
            x += 0x20;
        }
#if PORTABLE
        for (i = PORT_RY + 160; i < DISPLAY_HEIGHT; i++) {
            *unk1884++ = 0;
            *unk1884++ = (u16)(0 - i);
        }
#endif
    }
}

static void sub_805C30C(void)
{
    struct MultiplayerResultsScreen *selectionResultsScreen = TASK_DATA(gCurTask);
    bool32 somebool = FALSE;

    if (selectionResultsScreen->mode == MULTIPLAYER_RESULTS_MODE_COURSE_COMPLETE) {
        if (selectionResultsScreen->animStep++ > 300) {
            somebool = TRUE;
        }
    } else {
        if (selectionResultsScreen->animStep++ > 60) {
            somebool = TRUE;
        }
    }

    if (somebool) {
        selectionResultsScreen->animStep = 0;
        gBldRegs.bldCnt = 0xFF;
        m4aMPlayFadeOut(&gMPlayInfo_BGM, 0);
        m4aMPlayFadeOut(&gMPlayInfo_SE1, 0);
        m4aMPlayFadeOut(&gMPlayInfo_SE2, 0);
        m4aMPlayFadeOut(&gMPlayInfo_SE3, 0);
        gCurTask->main = sub_805C3D0;
        sub_805C3D0();
    } else {
        sub_805C69C();
        sub_805C504();
    }
}

static void sub_805C3D0(void)
{
    struct MultiplayerResultsScreen *resultsScreen = TASK_DATA(gCurTask);
    resultsScreen->animStep += 0x200;

    if (resultsScreen->animStep > 0x1000) {
        resultsScreen->animStep = 0x1000;
        gBldRegs.bldY = 0x10;
        gFlags &= ~FLAGS_EXECUTE_HBLANK_COPY;
        TasksDestroyAll();
        PAUSE_BACKGROUNDS_QUEUE();
        gBgSpritesCount = 0;
        PAUSE_GRAPHICS_QUEUE();
        if (resultsScreen->mode == MULTIPLAYER_RESULTS_MODE_COURSE_COMPLETE) {
            CreateMultiplayerLobbyScreen();
        } else {
            if (gGameMode == GAME_MODE_MULTI_PLAYER) {
                u8 i;
                for (i = 0; i < MULTI_SIO_PLAYERS_MAX; i++) {
                    if (!CONNECTION_REGISTERED(i)) {
                        break;
                    }
                }
                gGameMode = GAME_MODE_MULTI_PLAYER;

#ifdef TEAMPLAY_AVAILABLE
                CreateMultiplayerResultsScreen();
#else
                CreateCourseSelectionScreen(0, gMultiplayerUnlockedLevels, COURSE_SELECT_CUT_SCENE_NONE);
#endif
            } else if (gGameMode == GAME_MODE_SINGLE_PLAYER && LOADED_SAVE->unlockedLevels[gSelectedCharacter] == 0) {
                gCurrentLevel = 0;
                GameStageStart();
                return;
            } else {
#ifdef TEAMPLAY_AVAILABLE
                CreateMultiplayerResultsScreen();
#else
                CreateCourseSelectionScreen(0, LOADED_SAVE->unlockedLevels[gSelectedCharacter], COURSE_SELECT_CUT_SCENE_NONE);
#endif
            }
        }
    } else {
        sub_805C504();
        gBldRegs.bldY = resultsScreen->animStep >> 8;
    }
}

static void sub_805C504(void)
{
    u32 i;
    u16 j, x;

    struct MultiplayerResultsScreen *selectionResultsScreen;
    u16 *unk1884 = gBgOffsetsHBlankPrimary;
    LINK_HEARTBEAT();
    PORT_BACKDROP();

    selectionResultsScreen = TASK_DATA(gCurTask);
    gFlags |= FLAGS_EXECUTE_HBLANK_COPY;
    gHBlankCopyTarget = (void *)REG_ADDR_BG3VOFS;
    gHBlankCopySize = 2;

#if PORTABLE
    for (i = 0; i < PORT_RY; i++) {
        *unk1884++ = (u16)(0 - i);
    }
#endif
    for (x = 0, i = 0; i < 0x20; i++, x++) {
        *unk1884++ = (u16)(selectionResultsScreen->unk204 - PORT_RY);
    }

    for (i = 0; i < MULTI_SIO_PLAYERS_MAX; i++) {
        if (!CONNECTION_REGISTERED(i)) {
            for (j = 0; j < 0x20; j++) {
#if PORTABLE
                *unk1884++ = (u16)(0 - (x + j + PORT_RY));
#else
                *unk1884++ = (u16)(0xC0 - x - PORT_RY);
#endif
            }
            x += 0x20;
            continue;
        }

        if (i & 1) {
            for (j = 0; j < 0x20; j++) {
                *unk1884++ = (u16)((gMultiplayerCharacters[i] * 0x20 + 0x20) - x - PORT_RY);
            }
            x += 0x20;
            continue;
        }

        for (j = 0; j < 0x20; j++) {
            *unk1884++ = (u16)((gMultiplayerCharacters[i] * 0x20 + 0x20) - x - PORT_RY);
        }
        x += 0x20;
    }
#if PORTABLE
    for (i = PORT_RY + 160; i < DISPLAY_HEIGHT; i++) {
        *unk1884++ = (u16)(0 - i);
    }
#endif
}

static void sub_805C69C(void)
{
    u32 i;
    struct MultiplayerResultsScreen *resultsScreen;
    Sprite *item;

    LINK_HEARTBEAT();
    PORT_BACKDROP();

    resultsScreen = TASK_DATA(gCurTask);

    for (i = 0; i < MULTI_SIO_PLAYERS_MAX; i++) {
        if (CONNECTION_REGISTERED(i)) {
            item = &resultsScreen->characterRows[i];
            DisplaySprite(item);
            if (resultsScreen->mode == MULTIPLAYER_RESULTS_MODE_COURSE_COMPLETE) {
                item = &resultsScreen->resultRows[i];
                DisplaySprite(item);
            }
        }
    }
}
