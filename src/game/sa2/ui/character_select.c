#if PORTABLE
extern void Port_PlaySfx(int id, int pitchPct, int volPct);
#define PORT_ANNOUNCE(c)                                                                                               \
    do {                                                                                                               \
        if ((c) == CS_CLONE)                                                                                           \
            Port_PlaySfx(2, 100, 100);                                                                                 \
        else                                                                                                           \
            m4aSongNumStart(gCharacterAnnouncements[CS_VC(c)]);                                                        \
    } while (0)
#else
#define PORT_ANNOUNCE(c) m4aSongNumStart(gCharacterAnnouncements[CS_VC(c)])
#endif
#include "global.h"
#include <math.h>
#include "platform/port_options.h"
#include "core.h"
#include "sprite.h"
#include "background.h"
#include "task.h"
#include "malloc_vram.h"
#include "flags.h"
#include "trig.h"

#include "lib/m4a/m4a.h"

#include "game/sa2/multiplayer/multipak_connection.h"
#include "game/sa2/multiplayer/results.h"
#include "game/sa2/options_screen.h"
#include "game/sa2/ui/course_select.h"
#include "game/sa2/title_screen.h"
#include "game/sa2/ui/time_attack_lobby.h"
#include "game/sa2/ui/time_attack_mode_select.h"
#include "game/sa2/stage/screen_fade.h"
#include "game/shared/stage/stage.h"
#include "game/sa2/ui/character_select.h"
#include "game/sa2/save.h"

#include "constants/sa2/animations.h"
#include "constants/sa2/songs.h"
#include "constants/sa2/text.h"
#include "constants/sa2/tilemaps.h"

// Redux: a sixth entry on the wheel, a copy of Sonic with a black circle. It is chosen as Sonic and sets gPortCloneSonic.
#define CS_CLONE 5
#define CS_NUM_BLOBS 6
#define CS_VC(c) ((c) == CS_CLONE ? CHARACTER_SONIC : (c)) // the character whose sprites / names / sounds are used
u8 gPortCloneSonic = 0;
extern Sprite *gPortBlackSprite[2]; // sprite.c: [0] inactive circle, [1] the big selected circle, drawn black
extern Sprite *gPortHideSprite[4];  // sprite.c: sprites drawn by the SDL overlay instead (SHADOW's art)
extern u8 gPortShadowAlpha;         // port_options.c
extern u8 gPortShadowPop;           // port_options.c: frames since SHADOW was chosen (0 = not chosen)

struct CharacterSelectionScreen {
    /* 0x00 */ ScreenFade fade;
    /* 0x0C */ Background unkC;
    /* 0x4C */ Background unk4C;
    /* 0x8C */ Background unk8C;
    /* 0xCC */ Sprite screenTitleText;
    /* 0xFC */ Sprite characterSprite;
    /* 0x12C */ Sprite characterNameSubText;

    /* 0x15C */ Sprite characterTitleTextLeft;
    /* 0x18C */ SpriteTransform characterTitleLeftTransform;

    /* 0x198 */ Sprite characterTitleTextRight;
    /* 0x1C8 */ SpriteTransform characterTitleRightTransform;

    /* 0x1D4 */ Sprite carouselBlobs[CS_NUM_BLOBS];
    /* 0x2C4 */ Sprite selectedCarouselBlob;
    /* 0x2F4 */ SpriteTransform selectedBlobTransform;

    /* 0x300 */ Sprite scrollUpArrow;
    /* 0x330 */ Sprite scrollDownArrow;

    /* 0x360 */ Sprite characterSecondarySprite;
    /* 0x390 */ Sprite characterUnavailableIndicator;
    /* 0x3C0 */ u8 initialSelection;
    /* 0x3C1 */ u8 selectedCharacter;
    /* 0x3C2 */ u8 previousSelection;

    /* 0x3C3 */ bool8 amyUnlocked;

    /* 0x3C4 */ u8 unk3C4;

    /* 0x3C5 */ u8 cursorAnimFrame;

    /* 0x3C6 */ u8 upArrowActviteFrames;
    /* 0x3C7 */ u8 downArrowActiveFrames;

    /* 0x3C8 */ bool8 selectionComplete;
    /* 0x3C9 */ bool8 exiting;
    /* 0x3CA */ u8 availableCharacters;

    /* 0x3CB */ bool8 scrollingDown;

    /* 0x3CC */ u8 confirmationHandshakeAttempts;

    /* 0x3CE */ u16 characterBaseXPos;
    /* 0x3D0 */ u16 characterSubTextBaseXPos;

    /* 0x3D4 */ u32 animFrame;
    /* 0x3D8 */ u32 carouselPosition;
    /* 0x3DC */ u32 multiplayerSelections;

    // Redux: the order of the characters on the wheel (the Sonic clone sits right after Sonic in single player)
    u8 ring[CS_NUM_BLOBS];
    u8 ringN;
}; /* size 0x3E0 */


#if PORT_HAS_OPTIONS
// The screen was drawn for 240x160. In the wide view it is centred, the wheel's black
// column and the white label bar continue off to the left, and the SA2 pattern fills the right.
#define PORT_CS_SX 0 // wheel and character stay at the left, the info box takes the space on the right
#define PORT_CS_SY ((DISPLAY_HEIGHT - 160) / 2)
#define PORT_CS_RIGHT (DISPLAY_WIDTH - PORT_CS_SX) // the wide view's right edge, in original coordinates
#define PORT_CS_RIBBON_Y (16 - PORT_CS_SY) // top of the wide view
#define PORT_CS_CHAR_X 290 // no info box any more: character, big name and sub name are stacked in the middle of the right side
#define PORT_CS_NAME_X PORT_CS_CHAR_X
#define PORT_CS_NAME_Y (36 - PORT_CS_SY)
#define PORT_CS_INFO() ((void)0) // the vanilla-less info box was removed
#define PORT_CS_WIDE()                                                                                                                       \
    do {                                                                                                                                     \
        gPortWideScreen = 1;                                                                                                                 \
        gPortMirrorBgs = 0;                                                                                                                  \
        gPortSprShiftX = PORT_CS_SX;                                                                                                         \
        gPortSprShiftY = PORT_CS_SY;                                                                                                         \
        if (sPortCsFrames < 12 && ++sPortCsFrames == 10)                                                                                       \
            PortCharSelectWideMaps();                                                                                                        \
    } while (0)

static u8 sPortCsFrames;
static void PortCharSelectWideMaps(void);

// The wheel is a big circle whose top and bottom were cut by the 160 pixel high GBA screen. With the taller view that left
// flat edges, so the missing top and bottom caps are drawn here as new tiles with the same black fill and orange outline.
static void PortWheelCaps(u16 *map)
{
    const double cx = 7.0, cy = 120.0, rad = 92.7;
    const int rows[4] = { 30, 31, 20, 21 };
    u8 *tiles = (u8 *)BG_VRAM + 0xC000;
    int next = 0x40; // free tiles of this character block
    for (int ri = 0; ri < 4; ri++) {
        int sy0 = ((rows[ri] * 8) - ((256 - PORT_CS_SY) & 0xFF)) & 255;
        for (int col = 0; col < 8; col++) {
            u8 px[64];
            int allBlack = 1, allClear = 1;
            for (int py = 0; py < 8; py++) {
                for (int pxi = 0; pxi < 8; pxi++) {
                    double x = col * 8 + pxi + 0.5, y = sy0 + py + 0.5;
                    double d = sqrt((x - cx) * (x - cx) + (y - cy) * (y - cy)) - rad;
                    u8 idx;
                    if (d < 0.0) idx = 1;          // black fill
                    else if (d < 0.6) idx = 3;     // outline, dark edge to bright centre
                    else if (d < 1.2) idx = 5;
                    else if (d < 2.6) idx = 6;
                    else if (d < 3.5) idx = 10;
                    else idx = 0;                  // transparent
                    px[py * 8 + pxi] = idx;
                    if (idx != 1) allBlack = 0;
                    if (idx != 0) allClear = 0;
                }
            }
            u16 entry;
            if (allBlack) {
                entry = 0x0000; // solid black tile used by the wheel
            } else if (allClear) {
                entry = 0x0004; // transparent tile used by the wheel
            } else {
                u8 *t = tiles + next * 32;
                for (int i = 0; i < 32; i++)
                    t[i] = (u8)(px[i * 2] | (px[i * 2 + 1] << 4));
                entry = (u16)next++;
            }
            map[rows[ri] * 64 + col] = entry;
        }
    }
}

// New 64x32 maps (512 wide) for BG0 (white block + zigzag) and BG1 (wheel)
static void PortCharSelectWideMaps(void)
{
    u16 old[32 * 32];
    u16 *dst;
    int x, y;
    u16 fillTransparent;
    const int leftStart = 512 / 8 - (PORT_CS_SX + 7) / 8;

    // BG0: old 32x32 map at screen block 20 -> new 64x32 map at blocks 18-19
    dst = (u16 *)BG_SCREEN_ADDR(20);
    for (y = 0; y < 32 * 32; y++)
        old[y] = dst[y];
    fillTransparent = old[20];
    dst = (u16 *)BG_SCREEN_ADDR(18);
    for (y = 0; y < 32; y++) {
        for (x = 0; x < 64; x++) {
            u16 v;
            if (x < 32)
                v = old[(y & 1) * 32 + x]; // rows repeat every two
            else if (x >= leftStart)
                v = old[(y & 1) * 32];
            else
                v = fillTransparent;
            dst[y * 64 + x] = v;
        }
    }

    // BG1: wheel, old map at block 22 -> 64x32 map at blocks 22-23
    dst = (u16 *)BG_SCREEN_ADDR(22);
    for (y = 0; y < 32 * 32; y++)
        old[y] = dst[y];
    {
        u16 clear = old[10]; // transparent tile on the right of the wheel
        for (y = 0; y < 32; y++) {
            for (x = 0; x < 64; x++) {
                u16 v;
                if (x < 32) {
                    v = old[y * 32 + x];
                    if (y >= 20)
                        v = clear; // white above and below the wheel
                    else if (x >= 30)
                        v = clear;
                } else if (x >= leftStart) {
                    v = (y >= 20) ? clear : old[y * 32];
                } else {
                    v = clear;
                }
                dst[y * 64 + x] = v;
            }
        }
    }
    PortWheelCaps(dst);
    gBgCntRegs[0] = 0x5203; // 512x256, screen block 18
    gBgCntRegs[1] = 0x560E; // 512x256, screen block 22
    gBgScrollRegs[0][0] = (512 - PORT_CS_SX) & 0x1FF;
    gBgScrollRegs[1][0] = (512 - PORT_CS_SX) & 0x1FF;
    gBgScrollRegs[1][1] = (256 - PORT_CS_SY) & 0xFF;
}
#else
#define PORT_CS_WIDE() ((void)0)
#define PORT_CS_RIGHT 240
#define PORT_CS_RIBBON_Y 16
#define PORT_CS_INFO() ((void)0)
#define PORT_CS_NAME_X 40
#define PORT_CS_NAME_Y 79
#endif

// ribbon sits flush against the top-right corner so it clears the name label
#if PORT_HAS_OPTIONS
#define PORT_RIBBON_DX 0
#define PORT_RIBBON_DY (-8)
#else
#define PORT_RIBBON_DX 0
#define PORT_RIBBON_DY 0
#endif
#define PORT_DRAW_RIBBON(spr, px, py) \
    do { \
        (spr)->x = (px) + PORT_RIBBON_DX; \
        (spr)->y = (py) + PORT_RIBBON_DY; \
        DisplaySprite(spr); \
    } while (0)

static void CharacterSelectScreenOnDestroy(Task *);
static void Task_CharacterSelectMain(void);

static void Task_FadeInAndStartRollInAnim(void);
static void Task_RollInAnim(void);
static void RenderCarouselRollInAnim(struct CharacterSelectionScreen *characterScreen);

static void Task_TransitionInUIAnim(void);
static void RenderTransitionInUIAnim(struct CharacterSelectionScreen *characterScreen);

static void Task_HandleCarouselScrollUp(void);
static void Task_HandleCarouselScrollDown(void);
static void Task_CarouselScrollCompleteAnim(void);
static void RenderCarouselScrollAnim(struct CharacterSelectionScreen *characterScreen);

static void Task_SelectionCompleteFadeOutAndExit(void);
static void Task_MultiplayerWaitForSelections(void);
static void Task_MultiplayerVerifySelections(void);

static void Task_FadeOutAndExitToPrevious(void);

static void RenderUI(struct CharacterSelectionScreen *);

#define CHARACTER_HIDDEN_LABEL 5

static ALIGNED(16) const u16 sCharacterTitleLeftSideAssets[][2] = {
    [CHARACTER_SONIC] = { 739, 0 },    [CHARACTER_CREAM] = { 739, 8 }, [CHARACTER_TAILS] = { 739, 2 },
    [CHARACTER_KNUCKLES] = { 739, 4 }, [CHARACTER_AMY] = { 739, 6 },   [CHARACTER_HIDDEN_LABEL] = { 739, 10 },
};

static const u16 sCharacteTitleRightSideAssets[][2] = {
    [CHARACTER_SONIC] = { 739, 1 },    [CHARACTER_CREAM] = { 739, 9 }, [CHARACTER_TAILS] = { 739, 3 },
    [CHARACTER_KNUCKLES] = { 739, 5 }, [CHARACTER_AMY] = { 739, 7 },   [CHARACTER_HIDDEN_LABEL] = { 739, 11 },
};

static const u16 sCharacterSpriteAssets[][2] = {
    [CHARACTER_SONIC] = { 736, 0 },    [CHARACTER_CREAM] = { 736, 2 }, [CHARACTER_TAILS] = { 736, 4 },
    [CHARACTER_KNUCKLES] = { 736, 6 }, [CHARACTER_AMY] = { 736, 8 },
};

static const u16 sCharacterSelectedSpriteAssets[][2] = {
    [CHARACTER_SONIC] = { 736, 1 },    [CHARACTER_CREAM] = { 736, 3 }, [CHARACTER_TAILS] = { 736, 5 },
    [CHARACTER_KNUCKLES] = { 736, 7 }, [CHARACTER_AMY] = { 736, 9 },
};

static const u16 sCharacterNameSubTextAssets[][2] = {
    { 741, 0 }, { 741, 1 }, { 741, 2 }, { 741, 3 }, { 741, 4 }, { 741, 5 },
    { 747, 0 }, { 747, 1 }, { 747, 2 }, { 747, 3 }, { 747, 4 }, { 741, 5 },
};

static const u16 sScreenTitleTextAssets[][2] = {
    [LanguageIndex(LANG_JAPANESE)] = { 740, 0 }, [LanguageIndex(LANG_ENGLISH)] = { 743, 0 }, [LanguageIndex(LANG_GERMAN)] = { 744, 0 },
    [LanguageIndex(LANG_FRENCH)] = { 748, 0 },   [LanguageIndex(LANG_SPANISH)] = { 745, 0 }, [LanguageIndex(LANG_ITALIAN)] = { 746, 0 },
};

static const u8 gUnknown_080D7274[] = { 8, 10, 10, 14 };
static const u16 gCharacterAnnouncements[] = {
    [CHARACTER_SONIC] = VOICE__ANNOUNCER__SONIC, [CHARACTER_CREAM] = VOICE__ANNOUNCER__CREAM,
    [CHARACTER_TAILS] = VOICE__ANNOUNCER__TAILS, [CHARACTER_KNUCKLES] = VOICE__ANNOUNCER__KNUCKLES,
    [CHARACTER_AMY] = VOICE__ANNOUNCER__AMY,
};

static const u8 gUnknown_080D7282[][5] = {
    // part 1
    { 1, 2, 3, 0, 0 },
    { 1, 2, 3, 4, 0 },

    // part 2
    { 3, 0, 1, 2, 0 },
    { 4, 0, 1, 2, 3 },
};
static const u16 sCourselScrollAnimVelocities[] = {
    0, 1536, 2048, 2560, 3328, 3712, 3584, 3328, 2560, 2048, 1536,
};

static const u8 sCharacterChosenAnimLengths[] = {
    [CHARACTER_SONIC] = 30, [CHARACTER_CREAM] = 30, [CHARACTER_TAILS] = 30, [CHARACTER_KNUCKLES] = 30, [CHARACTER_AMY] = 30,
};

#define CHEESE_SILHOUETTE 5

static const u8 sCharacterSilhouettes[] = {
    [CHARACTER_SONIC] = 8,    [CHARACTER_CREAM] = 4, [CHARACTER_TAILS] = 7,
    [CHARACTER_KNUCKLES] = 6, [CHARACTER_AMY] = 5,   [CHEESE_SILHOUETTE] = 3,
};

#define BackgroundAnim()                                                                                                                   \
    ({                                                                                                                                     \
        gBgScrollRegs[0][1] = (gBgScrollRegs[0][1] - 1) & 0xFF;                                                                            \
        gBgScrollRegs[2][0] = (gBgScrollRegs[2][0] - 1) & 0xFF;                                                                            \
        gBgScrollRegs[2][1] = (gBgScrollRegs[2][1] + 1) & 0xFF;                                                                            \
    })

// These values have to be passed in, as it seems some of the
// functions don't use u8 i values, who knows what's going on here
#define ReadMultiplayerSelections(characterScreen, i, packet)                                                                              \
    ({                                                                                                                                     \
        (characterScreen)->multiplayerSelections = 0;                                                                                      \
        for ((i) = 0; (i) < MULTI_SIO_PLAYERS_MAX; (i)++) {                                                                                \
            if ((i) != SIO_MULTI_CNT->id && CONNECTION_REGISTERED(i)) {                                                                    \
                (packet) = &gMultiSioRecv[(i)];                                                                                            \
                if ((packet)->pat0.unk0 > 0x4020) {                                                                                        \
                    (characterScreen)->multiplayerSelections |= CHARACTER_BIT(packet->pat0.unk2);                                          \
                }                                                                                                                          \
            }                                                                                                                              \
        }                                                                                                                                  \
    })

static u8 CsRingIdx(struct CharacterSelectionScreen *cs, u8 id)
{
    u8 k;
    for (k = 0; k < cs->ringN; k++) {
        if (cs->ring[k] == id)
            return k;
    }
    return 0;
}

// dir > 0: next on the wheel (down / right), dir < 0: previous (up / left)
static u8 CsStep(struct CharacterSelectionScreen *cs, u8 id, int dir)
{
    int k = CsRingIdx(cs, id);
    k = dir > 0 ? (k + 1) % cs->ringN : (k + cs->ringN - 1) % cs->ringN;
    return cs->ring[k];
}

static void CsBuildRing(struct CharacterSelectionScreen *cs)
{
    u8 n = 0;
    cs->ring[n++] = CHARACTER_SONIC;
    if (IS_SINGLE_PLAYER)
        cs->ring[n++] = CS_CLONE;
    cs->ring[n++] = CHARACTER_CREAM;
    cs->ring[n++] = CHARACTER_TAILS;
    cs->ring[n++] = CHARACTER_KNUCKLES;
    if (cs->amyUnlocked)
        cs->ring[n++] = CHARACTER_AMY;
    cs->ringN = n;
}

// SHADOW: the character, the sub name and the big name come from the overlay. The game's own sprites are skipped.
static void CsUpdateHide(struct CharacterSelectionScreen *cs)
{
    if (cs->selectedCharacter == CS_CLONE) {
        gPortHideSprite[0] = &cs->characterSprite;
        gPortHideSprite[1] = &cs->characterNameSubText;
        gPortHideSprite[2] = &cs->characterTitleTextLeft;
        gPortHideSprite[3] = &cs->characterTitleTextRight;
    } else {
        gPortHideSprite[0] = gPortHideSprite[1] = gPortHideSprite[2] = gPortHideSprite[3] = NULL;
    }
}

static void CsSetActiveBlob(struct CharacterSelectionScreen *cs)
{
    Sprite *s = &cs->selectedCarouselBlob;
    s->variant = CS_VC(cs->selectedCharacter) + SA2_ANIM_VARIANT_CHAR_SELECT_CIRCLE_ACTIVE;
    gPortBlackSprite[1] = (cs->selectedCharacter == CS_CLONE) ? s : NULL;
    CsUpdateHide(cs);
}

static void CsDrawBlobPos(struct CharacterSelectionScreen *cs, u8 id, int ang)
{
    Sprite *s = &cs->carouselBlobs[id];
    ang &= 0x3FF;
    s->x = ((gSineTable[ang + 0x100] * 0x5C) >> 0xE) + 10;
    s->y = ((gSineTable[ang] * 0x5C) >> 0xE) + 0x50;
    DisplaySprite(s);
}

static int CsPosUnits(struct CharacterSelectionScreen *cs)
{
    s32 p = ((s32)(cs->carouselPosition << 12)) >> 12; // the position is a signed 20 bit value (1/256 of a wheel unit)
    return p >> 8;
}

// Draws the wheel's circles. The visible part of the wheel is the arc between -300 and +300 (of 1024 units around it).
static void CsDrawBlobs(struct CharacterSelectionScreen *cs)
{
    int ps = CsPosUnits(cs), j;
    for (j = -14; j <= 14; j++) {
        int ang = ps + j * 0x66 + 2;
        u8 id;
        if (ang < -300 || ang > 300)
            continue;
        id = cs->ring[((j % cs->ringN) + cs->ringN) % cs->ringN];
        if (id == cs->selectedCharacter && cs->unk3C4 >= 0xD)
            continue;
        CsDrawBlobPos(cs, id, ang);
    }
}

// Roll-in: the circles slide up from below one after the other
static void CsDrawBlobsRollIn(struct CharacterSelectionScreen *cs)
{
    int ps = CsPosUnits(cs), j;
    int rinit = CsRingIdx(cs, cs->initialSelection);
    for (j = -4; j < cs->ringN * 2; j++) {
        int ang = ps + j * 0x66 + 2;
        int gate = (j >= 0) ? (j - rinit) * 5 : (j + cs->ringN * 2 - rinit) * 5;
        if (ang < -300 || ang > 300)
            continue;
        if ((int)cs->animFrame > gate)
            CsDrawBlobPos(cs, cs->ring[((j % cs->ringN) + cs->ringN) % cs->ringN], ang);
    }
}

void CreateCharacterSelectionScreen(u8 initialSelection, bool8 allUnlocked)
{
#if PORT_HAS_OPTIONS
    gPortBlank = 16; // hide the first frames, while the screen's graphics are still being loaded
#endif
    Task *t;

    Sprite *s = NULL;
    ScreenFade *fade = NULL;
    Background *background = NULL;
    struct CharacterSelectionScreen *characterScreen;

    s8 something;
    u8 i;
    s8 lang;
    lang = LOADED_SAVE->language - 1;
    if (lang < 0) {
        lang = 0;
    }

    if (lang < 1) {
        something = 0;
    } else {
        something = 1;
    }

    DmaFill32(3, 0, &gMultiSioSend, sizeof(gMultiSioSend));
    DmaFill32(3, 0, &gMultiSioRecv, sizeof(gMultiSioRecv));
    gMultiplayerMissingHeartbeats[3] = 0;
    gMultiplayerMissingHeartbeats[2] = 0;
    gMultiplayerMissingHeartbeats[1] = 0;
    gMultiplayerMissingHeartbeats[0] = 0;

    m4aSongNumStart(MUS_CHARACTER_SELECTION);
    gDispCnt = 0x1740;
    gBgCntRegs[2] = 0x1507;
    gBgCntRegs[1] = 0x160E;
    gBgCntRegs[0] = 0x1403;
    gBgScrollRegs[0][0] = 0;
    gBgScrollRegs[0][1] = 0;
    gBgScrollRegs[1][0] = 0;
    gBgScrollRegs[1][1] = 0;

    t = TaskCreate(Task_FadeInAndStartRollInAnim, sizeof(struct CharacterSelectionScreen), 0x4100, 0, CharacterSelectScreenOnDestroy);
    characterScreen = TASK_DATA(t);

    characterScreen->availableCharacters = LOADED_SAVE->unlockedCharacters;
    if (characterScreen->availableCharacters & CHARACTER_BIT(CHARACTER_SONIC))
        characterScreen->availableCharacters |= CHARACTER_BIT(CS_CLONE); // the Sonic clone is there whenever Sonic is
    characterScreen->selectedCharacter = initialSelection;
    characterScreen->unk3C4 = 0x10;
    characterScreen->cursorAnimFrame = 0;
    characterScreen->upArrowActviteFrames = 0;
    characterScreen->downArrowActiveFrames = 0;
    characterScreen->animFrame = 0;
#if PORT_HAS_OPTIONS
    characterScreen->characterBaseXPos = PORT_CS_CHAR_X;
    characterScreen->characterSubTextBaseXPos = PORT_CS_CHAR_X;
#else
    characterScreen->characterBaseXPos = 0xA6;
    characterScreen->characterSubTextBaseXPos = 0xA6;
#endif
    characterScreen->selectionComplete = FALSE;
    characterScreen->multiplayerSelections = 0;
    characterScreen->exiting = FALSE;
    characterScreen->scrollingDown = FALSE;

    if (allUnlocked) {
        characterScreen->carouselPosition = ((0x108 - (0x66 * initialSelection)) & 0x3FF) * 0x100 + 2;
        characterScreen->amyUnlocked = TRUE;
        characterScreen->initialSelection = initialSelection;

        if (initialSelection > CHARACTER_AMY) {
            characterScreen->initialSelection = CHARACTER_AMY;
        }
    } else {

        characterScreen->carouselPosition = ((0x16E - (initialSelection * 0x66)) & 0x3FF) * 0x100 + 4;
        characterScreen->amyUnlocked = FALSE;
        characterScreen->initialSelection = initialSelection;
        if (initialSelection > CHARACTER_KNUCKLES) {
            characterScreen->initialSelection = CHARACTER_KNUCKLES;
        }
    }

    CsBuildRing(characterScreen);
    characterScreen->carouselPosition
        = (u32)((0x108 - 0x66 * (int)CsRingIdx(characterScreen, characterScreen->initialSelection)) * 0x100 + 2) & 0xFFFFF;

    fade = &characterScreen->fade;
    fade->window = SCREEN_FADE_USE_WINDOW_0;
    fade->brightness = 0;
    fade->flags = (SCREEN_FADE_FLAG_DARKEN | SCREEN_FADE_FLAG_2);
    fade->speed = 0x180;
    fade->bldCnt = (BLDCNT_EFFECT_DARKEN | BLDCNT_TGT1_ALL);
    fade->bldAlpha = 0;
    UpdateScreenFade(fade);

    background = &characterScreen->unk8C;
    background->graphics.dest = (void *)BG_SCREEN_ADDR(24);
    background->graphics.anim = 0;
    background->layoutVram = (void *)BG_SCREEN_ADDR(22);
    background->unk18 = 0;
    background->unk1A = 0;
    background->tilemapId = TM_CHARACTER_SELECT_WHEEL;
    background->unk1E = 0;
    background->unk20 = 0;
    background->unk22 = 0;
    background->unk24 = 0;
    background->targetTilesX = 0x1E;
    background->targetTilesY = 0x14;
    background->paletteOffset = 0;
    background->flags = BACKGROUND_FLAGS_BG_ID(1);
    DrawBackground(background);

    background = &characterScreen->unkC;
    background->graphics.dest = (void *)BG_SCREEN_ADDR(0);
    background->graphics.anim = 0;
    background->layoutVram = (void *)BG_SCREEN_ADDR(20);
    background->unk18 = 0;
    background->unk1A = 0;
    background->tilemapId = TM_CHARACTER_SELECT_BACKGROUND_0;
    background->unk1E = 0;
    background->unk20 = 0;
    background->unk22 = 0;
    background->unk24 = 0;
    background->targetTilesX = 0x20;
    background->targetTilesY = 0x20;
    background->paletteOffset = 0;
    background->flags = BACKGROUND_FLAGS_BG_ID(0);
    DrawBackground(background);

    background = &characterScreen->unk4C;
    background->graphics.dest = (void *)BG_SCREEN_ADDR(8);
    background->graphics.anim = 0;
    background->layoutVram = (void *)BG_SCREEN_ADDR(21);
    background->unk18 = 0;
    background->unk1A = 0;
    background->tilemapId = TM_CHARACTER_SELECT_BACKGROUND_1;
    background->unk1E = 0;
    background->unk20 = 0;
    background->unk22 = 0;
    background->unk24 = 0;
    background->targetTilesX = 0x20;
    background->targetTilesY = 0x20;
    background->paletteOffset = 0;
    background->flags = BACKGROUND_FLAGS_BG_ID(2);
    DrawBackground(background);
#if PORT_HAS_OPTIONS
    sPortCsFrames = 0;
    PORT_CS_WIDE();
#endif

    for (i = 0; i < CS_NUM_BLOBS; i++) {
        s = &characterScreen->carouselBlobs[i];
        s->x = 0;
        s->y = 0;
        s->graphics.dest = VramMalloc(0x10);
        s->graphics.anim = SA2_ANIM_CHAR_SELECT_CIRCLE;
        s->variant = SA2_ANIM_VARIANT_CHAR_SELECT_CIRCLE_INACTIVE + CS_VC(i);
        if (i == CS_CLONE)
            gPortBlackSprite[0] = s;
        s->oamFlags = SPRITE_OAM_ORDER(4);
        s->graphics.size = 0;
        s->animCursor = 0;
        s->qAnimDelay = 0;
        s->prevVariant = -1;
        s->animSpeed = 0x10;
        s->palId = 0;
        s->hitboxes[0].index = -1;
        s->frameFlags = 0;
        UpdateSpriteAnimation(s);
    }

    s = &characterScreen->selectedCarouselBlob;
    s->x = 0;
    s->y = 0;
    s->graphics.dest = VramMalloc(0x40);
    s->graphics.anim = SA2_ANIM_CHAR_SELECT_CIRCLE;
    s->variant = SA2_ANIM_VARIANT_CHAR_SELECT_CIRCLE_ACTIVE;
    s->oamFlags = SPRITE_OAM_ORDER(3);
    s->graphics.size = 0;
    s->animCursor = 0;
    s->qAnimDelay = 0;
    s->prevVariant = -1;
    s->animSpeed = 0x10;
    s->palId = 0;
    s->hitboxes[0].index = -1;
    s->frameFlags = 0;
    UpdateSpriteAnimation(s);

    s = &characterScreen->characterNameSubText;
    s->x = 0;
    s->y = 0;
    s->graphics.dest = VramMalloc(0x24);
    s->graphics.anim = sCharacterNameSubTextAssets[characterScreen->initialSelection + (something * 6)][0];
    s->variant = sCharacterNameSubTextAssets[characterScreen->initialSelection + (something * 6)][1];
    s->oamFlags = SPRITE_OAM_ORDER(4);
    s->graphics.size = 0;
    s->animCursor = 0;
    s->qAnimDelay = 0;
    s->prevVariant = -1;
    s->animSpeed = 0x10;
    s->palId = 0;
    s->hitboxes[0].index = -1;
    s->frameFlags = 0;
    UpdateSpriteAnimation(s);

    s = &characterScreen->characterTitleTextLeft;
    s->x = 0;
    s->y = 0;
    s->graphics.dest = VramMalloc(0x40);
    s->graphics.anim = sCharacterTitleLeftSideAssets[characterScreen->initialSelection][0];
    s->variant = sCharacterTitleLeftSideAssets[characterScreen->initialSelection][1];
    s->oamFlags = SPRITE_OAM_ORDER(4);
    s->graphics.size = 0;
    s->animCursor = 0;
    s->qAnimDelay = 0;
    s->prevVariant = -1;
    s->animSpeed = 0x10;
    s->palId = 0;
    s->hitboxes[0].index = -1;
    s->frameFlags = 0;
    UpdateSpriteAnimation(s);

    s = &characterScreen->characterTitleTextRight;
    s->x = 0;
    s->y = 0;
    s->graphics.dest = VramMalloc(0x40);
    s->graphics.anim = sCharacteTitleRightSideAssets[characterScreen->initialSelection][0];
    s->variant = sCharacteTitleRightSideAssets[characterScreen->initialSelection][1];
    s->oamFlags = SPRITE_OAM_ORDER(4);
    s->graphics.size = 0;
    s->animCursor = 0;
    s->qAnimDelay = 0;
    s->prevVariant = -1;
    s->animSpeed = 0x10;
    s->palId = 0;
    s->hitboxes[0].index = -1;
    s->frameFlags = 0;
    UpdateSpriteAnimation(s);

    s = &characterScreen->screenTitleText;
    s->x = 0;
    s->y = 0;
    s->graphics.dest = VramMalloc(0x36);
    s->graphics.anim = sScreenTitleTextAssets[lang][0];
    s->variant = sScreenTitleTextAssets[lang][1];
    s->oamFlags = SPRITE_OAM_ORDER(4);
    s->graphics.size = 0;
    s->animCursor = 0;
    s->qAnimDelay = 0;
    s->prevVariant = -1;
    s->animSpeed = 0x10;
    s->palId = 0;
    s->hitboxes[0].index = -1;
    s->frameFlags = 0;
    UpdateSpriteAnimation(s);

    s = &characterScreen->scrollUpArrow;
    s->x = 17;
    s->y = 18;
    s->graphics.dest = VramMalloc(0x18);
    s->graphics.anim = SA2_ANIM_CHAR_SELECT_ARROW;
    s->variant = 0;
    s->oamFlags = SPRITE_OAM_ORDER(4);
    s->graphics.size = 0;
    s->animCursor = 0;
    s->qAnimDelay = 0;
    s->prevVariant = -1;
    s->animSpeed = 0x10;
    s->palId = 0;
    s->hitboxes[0].index = -1;
    s->frameFlags = 0;
    UpdateSpriteAnimation(s);

    s = &characterScreen->scrollDownArrow;
    s->x = 17;
    s->y = 142;
    s->graphics.dest = VramMalloc(0x18);
    s->graphics.anim = SA2_ANIM_CHAR_SELECT_ARROW;
    s->variant = 0;
    s->oamFlags = SPRITE_OAM_ORDER(4);
    s->graphics.size = 0;
    s->animCursor = 0;
    s->qAnimDelay = 0;
    s->prevVariant = -1;
    s->animSpeed = 0x10;
    s->palId = 0;
    s->hitboxes[0].index = -1;
    s->frameFlags = 0x800;
    UpdateSpriteAnimation(s);

    s = &characterScreen->characterSecondarySprite;
    s->x = 0;
    s->y = 0;
    s->graphics.dest = (void *)(OBJ_VRAM0 + 0x400);
    s->graphics.anim = SA2_ANIM_CHAR_SELECT_CHARACTER;
    s->variant = SA2_ANIM_VARIANT_SELECT_CHARACTER(SA2_ANIM_CHAR_ID_CHEESE, SA2_ANIM_VARIANT_CHAR_SELECT_CHARACTER_STATIC);
    s->oamFlags = SPRITE_OAM_ORDER(4);
    s->graphics.size = 0;
    s->animCursor = 0;
    s->qAnimDelay = 0;
    s->prevVariant = -1;
    s->animSpeed = 0x10;
    s->palId = 0;
    s->hitboxes[0].index = -1;
    s->frameFlags = 0;
    UpdateSpriteAnimation(s);

    s = &characterScreen->characterUnavailableIndicator;
    s->x = 0;
    s->y = 0;
    s->graphics.dest = (void *)(OBJ_VRAM0 + 0x2580);
    s->graphics.anim = SA2_ANIM_CHAR_SELECT_RED_CROSS_BOX;
    s->variant = 0;
    s->oamFlags = SPRITE_OAM_ORDER(1);
    s->graphics.size = 0;
    s->animCursor = 0;
    s->qAnimDelay = 0;
    s->prevVariant = -1;
    s->animSpeed = 0x10;
#ifndef NON_MATCHING
    LOADED_SAVE->language += 0;
#endif
    s->palId = 0;
    s->hitboxes[0].index = -1;
    s->frameFlags = 0;
    UpdateSpriteAnimation(s);

    s = &characterScreen->characterSprite;
    s->x = 0;
    s->y = 0;
    s->graphics.dest = (void *)(OBJ_VRAM0 + 0x1000);
    s->graphics.anim = sCharacterSpriteAssets[characterScreen->initialSelection][0];
    s->variant = sCharacterSpriteAssets[characterScreen->initialSelection][1];
    s->oamFlags = SPRITE_OAM_ORDER(4);
    s->graphics.size = 0;
    s->animCursor = 0;
    s->qAnimDelay = 0;
#ifndef NON_MATCHING
    (&characterScreen->characterSprite)->prevVariant = -1;
#else
    s->prevVariant = -1;
#endif
    s->animSpeed = 0x10;
    s->palId = 0;
    s->hitboxes[0].index = -1;
    s->frameFlags = 0;
    UpdateSpriteAnimation(s);

    for (i = 0; i < PALETTE_LEN_4BPP; i++) {
        SET_PALETTE_COLOR_OBJ(15, i, 0);
    }

    gFlags |= FLAGS_UPDATE_SPRITE_PALETTES;
}

static void Task_FadeInAndStartRollInAnim(void)
{
    PORT_CS_WIDE();
    struct CharacterSelectionScreen *characterScreen = TASK_DATA(gCurTask);
    if (++characterScreen->animFrame > 23) {
        characterScreen->animFrame = 0;
        gCurTask->main = Task_RollInAnim;
    }

    UpdateScreenFade(&characterScreen->fade);
    DisplaySprite(&characterScreen->scrollUpArrow);
    DisplaySprite(&characterScreen->scrollDownArrow);

    BackgroundAnim();
}

static void Task_RollInAnim(void)
{
    PORT_CS_WIDE();
    struct CharacterSelectionScreen *characterScreen = TASK_DATA(gCurTask);
#ifndef NON_MATCHING
    register u32 animFrame asm("r3") = ++characterScreen->animFrame;
    register u32 r0 asm("r0");
#else
    u32 animFrame = ++characterScreen->animFrame;
#endif

    if (animFrame > 60 || ((gPressedKeys & A_BUTTON) && IS_SINGLE_PLAYER)) {
        characterScreen->cursorAnimFrame++;
        characterScreen->carouselPosition = (u32)(CsRingIdx(characterScreen, characterScreen->initialSelection) * -0x6600 + 2) & 0xFFFFF;
        characterScreen->animFrame = 0;
        gCurTask->main = Task_TransitionInUIAnim;
        RenderTransitionInUIAnim(characterScreen);
    } else {
#if PORT_HAS_OPTIONS
        {
            // Same scroll as the original (same start, same ease), but the wheel has one more circle, so its stopping point is off by a
            // fraction of a turn. The travel is stretched a little so it ends exactly on the starting character instead of jumping there.
            s32 start = (0x108 - 0x66 * (s32)CsRingIdx(characterScreen, characterScreen->initialSelection)) * 0x100 + 2;
            s32 target = (s32)CsRingIdx(characterScreen, characterScreen->initialSelection) * -0x6600 + 2;
            s32 period = (s32)characterScreen->ringN * 0x6600;
            s32 cumA = 0, cumT = 0, k, base, d;
            for (k = 1; k <= 60; k++) {
                s32 st = -Div(gSineTable[(((k + 4) << 2) & 0x3FF) + 0x100], 3) + 6;
                cumT += st;
                if (k <= (s32)animFrame)
                    cumA += st;
            }
            base = target - start;
            d = base + period * ((cumT - base + period / 2 + period * 8) / period - 8); // the stop closest to the original's travel
            characterScreen->carouselPosition = (u32)(start + (s32)((s64)d * cumA / cumT)) & 0xFFFFF;
        }
#else
#ifndef NON_MATCHING
        characterScreen->carouselPosition -= Div(gSineTable[(((r0 = animFrame + 4) << 2) & 0x3FF) + 0x100], 3);
#else
        characterScreen->carouselPosition -= Div(gSineTable[(((animFrame + 4) << 2) & 0x3FF) + 0x100], 3);
#endif
        characterScreen->carouselPosition += 6;
        characterScreen->carouselPosition &= 0xFFFFF;
#endif
        RenderCarouselRollInAnim(characterScreen);
    }

    BackgroundAnim();
}

static void Task_TransitionInUIAnim(void)
{
    PORT_CS_WIDE();
    struct CharacterSelectionScreen *characterScreen = TASK_DATA(gCurTask);
    u32 animFrame = ++characterScreen->animFrame;
    characterScreen->cursorAnimFrame++;
    if (animFrame >= 16) {
        characterScreen->cursorAnimFrame++;
        characterScreen->animFrame = 0;
        gCurTask->main = Task_CharacterSelectMain;
        RenderCarouselScrollAnim(characterScreen);
        BackgroundAnim();
        return;
    }

    RenderTransitionInUIAnim(characterScreen);
    BackgroundAnim();
}

static void Task_CharacterSelectMain(void)
{
    PORT_CS_WIDE();
    PORT_CS_INFO();
    u8 i;
    Sprite *s;
    ScreenFade *fade;
    union MultiSioData *packet;
    struct CharacterSelectionScreen *characterScreen = TASK_DATA(gCurTask);
    characterScreen->cursorAnimFrame = (characterScreen->cursorAnimFrame & 0x3F) + 1;

    LINK_HEARTBEAT();

    if (IS_MULTI_PLAYER) {
        ReadMultiplayerSelections(characterScreen, i, packet);
    } else if (gPressedKeys & B_BUTTON || characterScreen->exiting) {
        fade = &characterScreen->fade;
        fade->window = SCREEN_FADE_USE_WINDOW_0;
        fade->brightness = 0;
        fade->flags = SCREEN_FADE_FLAG_LIGHTEN;
        fade->speed = 0x180;
        fade->bldCnt = (BLDCNT_EFFECT_DARKEN | BLDCNT_TGT1_ALL);
        fade->bldAlpha = 0;
        gCurTask->main = Task_FadeOutAndExitToPrevious;

        if (!characterScreen->exiting) {
            m4aSongNumStart(SE_RETURN);
        }

        RenderCarouselScrollAnim(characterScreen);
        return;
    }

    if (characterScreen->selectionComplete) {
        s = &characterScreen->characterSprite;
        s->graphics.anim = sCharacterSelectedSpriteAssets[CS_VC(characterScreen->selectedCharacter)][0];
        s->variant = sCharacterSelectedSpriteAssets[CS_VC(characterScreen->selectedCharacter)][1];
        s->prevVariant = -1;

        s = &characterScreen->characterSecondarySprite;
        s->graphics.anim = SA2_ANIM_CHAR_SELECT_CHARACTER;
        s->variant = SA2_ANIM_VARIANT_SELECT_CHARACTER(SA2_ANIM_CHAR_ID_CHEESE, SA2_ANIM_VARIANT_CHAR_SELECT_CHARACTER_SELECTED);
        s->prevVariant = -1;
        gSelectedCharacter = CS_VC(characterScreen->selectedCharacter);
        gPortCloneSonic = (characterScreen->selectedCharacter == CS_CLONE);

        characterScreen->animFrame = 0;

        fade = &characterScreen->fade;
        fade->window = SCREEN_FADE_USE_WINDOW_0;
        fade->brightness = 0;
        fade->flags = SCREEN_FADE_FLAG_LIGHTEN;
        fade->speed = 0x180;
        fade->bldCnt = (BLDCNT_EFFECT_DARKEN | BLDCNT_TGT1_ALL);
        fade->bldAlpha = 0;

        PORT_ANNOUNCE(characterScreen->selectedCharacter);

        if (IS_MULTI_PLAYER) {
            gCurTask->main = Task_MultiplayerWaitForSelections;
        } else {
            gCurTask->main = Task_SelectionCompleteFadeOutAndExit;
        }
        RenderUI(characterScreen);
    } else {
        if (gInput & (DPAD_LEFT | DPAD_UP)) {

            characterScreen->cursorAnimFrame = 0;
            characterScreen->upArrowActviteFrames = 12;
            characterScreen->previousSelection = characterScreen->selectedCharacter;
            characterScreen->selectedCharacter = CsStep(characterScreen, characterScreen->selectedCharacter, -1);
            characterScreen->animFrame = 0;
            characterScreen->unk3C4 = 0;
            characterScreen->scrollingDown = FALSE;
            s = &characterScreen->scrollUpArrow;
            s->graphics.anim = SA2_ANIM_CHAR_SELECT_ARROW;
            s->variant = SA2_ANIM_VARIANT_CHAR_SELECT_ARROW_SCROLLING;
            s->prevVariant = -1;
            m4aSongNumStart(SE_SHIFT);
            gCurTask->main = Task_HandleCarouselScrollUp;
            RenderCarouselScrollAnim(characterScreen);
        } else if (gInput & (DPAD_RIGHT | DPAD_DOWN)) {
            characterScreen->cursorAnimFrame = 0;
            characterScreen->downArrowActiveFrames = 12;
            characterScreen->previousSelection = characterScreen->selectedCharacter;
            characterScreen->selectedCharacter = CsStep(characterScreen, characterScreen->selectedCharacter, 1);
            characterScreen->animFrame = 0;
            characterScreen->unk3C4 = 0;
            characterScreen->scrollingDown = TRUE;

            s = &characterScreen->scrollDownArrow;
            s->graphics.anim = SA2_ANIM_CHAR_SELECT_ARROW;
            s->variant = SA2_ANIM_VARIANT_CHAR_SELECT_ARROW_SCROLLING;
            s->prevVariant = -1;
            m4aSongNumStart(SE_SHIFT);
            gCurTask->main = Task_HandleCarouselScrollDown;
            RenderCarouselScrollAnim(characterScreen);
        } else {
#ifndef NON_MATCHING
            if (!(IS_SINGLE_PLAYER
                  && !((gPressedKeys & A_BUTTON)
                       && (characterScreen->availableCharacters & CHARACTER_BIT(characterScreen->selectedCharacter))))) {
                goto code;
            }
            while (0)
                ;
            goto label;
        code:
#else
            if (IS_SINGLE_PLAYER
                && !((gPressedKeys & A_BUTTON)
                     && (characterScreen->availableCharacters & CHARACTER_BIT(characterScreen->selectedCharacter)))) {
                RenderCarouselScrollAnim(characterScreen);
            } else
#endif
            if (IS_SINGLE_PLAYER // completely optimized out
                || (gPressedKeys & A_BUTTON
                    && !(characterScreen->multiplayerSelections & CHARACTER_BIT(characterScreen->selectedCharacter)))) {
                s = &characterScreen->characterSprite;
                s->graphics.anim = sCharacterSelectedSpriteAssets[CS_VC(characterScreen->selectedCharacter)][0];
                s->variant = sCharacterSelectedSpriteAssets[CS_VC(characterScreen->selectedCharacter)][1];
                s->prevVariant = -1;

                s = &characterScreen->characterSecondarySprite;
                s->graphics.anim = SA2_ANIM_CHAR_SELECT_CHARACTER;
                s->variant = SA2_ANIM_VARIANT_SELECT_CHARACTER(SA2_ANIM_CHAR_ID_CHEESE, SA2_ANIM_VARIANT_CHAR_SELECT_CHARACTER_SELECTED);
                s->prevVariant = -1;

                gSelectedCharacter = CS_VC(characterScreen->selectedCharacter);
        gPortCloneSonic = (characterScreen->selectedCharacter == CS_CLONE);
                characterScreen->animFrame = 0;

                fade = &characterScreen->fade;
                fade->window = SCREEN_FADE_USE_WINDOW_0;
                fade->brightness = 0;
                fade->flags = SCREEN_FADE_FLAG_LIGHTEN;
                fade->speed = 0x180;
                fade->bldCnt = (BLDCNT_EFFECT_DARKEN | BLDCNT_TGT1_ALL);
                fade->bldAlpha = 0;
                PORT_ANNOUNCE(characterScreen->selectedCharacter);

                if (IS_MULTI_PLAYER) {
                    gCurTask->main = Task_MultiplayerWaitForSelections;
                } else {
                    gCurTask->main = Task_SelectionCompleteFadeOutAndExit;
                }
                RenderUI(characterScreen);
            } else if (IS_MULTI_PLAYER && characterScreen->multiplayerSelections & CHARACTER_BIT(characterScreen->selectedCharacter)) {
                if (characterScreen->scrollingDown) {
                    characterScreen->cursorAnimFrame = 0;
                    characterScreen->downArrowActiveFrames = 12;
                    characterScreen->previousSelection = characterScreen->selectedCharacter;
                    characterScreen->selectedCharacter
                        = CsStep(characterScreen, characterScreen->selectedCharacter, 1);

                    characterScreen->animFrame = 0;
                    characterScreen->unk3C4 = 0;
                    s = &characterScreen->scrollDownArrow;
                    s->graphics.anim = SA2_ANIM_CHAR_SELECT_ARROW;
                    s->variant = SA2_ANIM_VARIANT_CHAR_SELECT_ARROW_SCROLLING;
                    s->prevVariant = -1;
                    m4aSongNumStart(SE_SHIFT);
                    gCurTask->main = Task_HandleCarouselScrollDown;
                } else {
                    characterScreen->cursorAnimFrame = 0;
                    characterScreen->upArrowActviteFrames = 12;
                    characterScreen->previousSelection = characterScreen->selectedCharacter;

                    characterScreen->selectedCharacter
                        = CsStep(characterScreen, characterScreen->selectedCharacter, -1);
                    characterScreen->animFrame = 0;
                    characterScreen->unk3C4 = 0;
                    characterScreen->scrollingDown = FALSE;
                    s = &characterScreen->scrollUpArrow;
                    s->graphics.anim = SA2_ANIM_CHAR_SELECT_ARROW;
                    s->variant = SA2_ANIM_VARIANT_CHAR_SELECT_ARROW_SCROLLING;
                    s->prevVariant = -1;
                    m4aSongNumStart(SE_SHIFT);
                    gCurTask->main = Task_HandleCarouselScrollUp;
                }
                RenderCarouselScrollAnim(characterScreen);
            } else {
#ifndef NON_MATCHING
            label:
#endif
                RenderCarouselScrollAnim(characterScreen);
            }
        }
    }
    if (IS_MULTI_PLAYER) {
        packet = &gMultiSioSend;
        packet->pat0.unk0 = 0x4020;
        packet->pat0.unk2 = characterScreen->selectedCharacter;
    }

    BackgroundAnim();
}

static void Task_HandleCarouselScrollUp(void)
{
    PORT_CS_WIDE();
    PORT_CS_INFO();
    u32 animFrame;
    struct CharacterSelectionScreen *characterScreen;
    Sprite *s;
    LINK_HEARTBEAT();

    characterScreen = TASK_DATA(gCurTask);

    animFrame = ++characterScreen->animFrame;
    characterScreen->unk3C4++;

    if (characterScreen->upArrowActviteFrames > 0) {
        characterScreen->upArrowActviteFrames--;
        if (characterScreen->upArrowActviteFrames == 0) {
            s = &characterScreen->scrollUpArrow;
            s->graphics.anim = SA2_ANIM_CHAR_SELECT_ARROW;
            s->variant = SA2_ANIM_VARIANT_CHAR_SELECT_ARROW_STATIC;
            s->prevVariant = -1;
        }
    }

    characterScreen->carouselPosition += sCourselScrollAnimVelocities[animFrame];
    characterScreen->carouselPosition &= 0xFFFFF;

    if ((IS_SINGLE_PLAYER && (gPressedKeys & A_BUTTON)
         && (characterScreen->availableCharacters & CHARACTER_BIT(characterScreen->selectedCharacter)))
        || (IS_MULTI_PLAYER && (gPressedKeys & A_BUTTON)
            && !(characterScreen->multiplayerSelections & CHARACTER_BIT(characterScreen->selectedCharacter)))) {
        characterScreen->selectionComplete = TRUE;
    } else if (IS_SINGLE_PLAYER && (gPressedKeys & B_BUTTON)) {
        if (!characterScreen->exiting) {
            m4aSongNumStart(SE_RETURN);
        }
        characterScreen->exiting = TRUE;
    }

    if (animFrame > 9) {
        characterScreen->animFrame = 0;

        if (characterScreen->selectedCharacter == CHARACTER_SONIC) {
            characterScreen->carouselPosition = 0;
        }

        gCurTask->main = Task_CarouselScrollCompleteAnim;
    }

    RenderCarouselScrollAnim(characterScreen);

    BackgroundAnim();
    if (IS_MULTI_PLAYER) {
        gMultiSioSend.pat0.unk0 = 0x4020;
        gMultiSioSend.pat0.unk2 = characterScreen->selectedCharacter;
    }
}

static void Task_HandleCarouselScrollDown(void)
{
    PORT_CS_WIDE();
    PORT_CS_INFO();
    u32 animFrame;
    struct CharacterSelectionScreen *characterScreen;
    Sprite *s;
    LINK_HEARTBEAT();

    characterScreen = TASK_DATA(gCurTask);

    animFrame = ++characterScreen->animFrame;
    characterScreen->unk3C4++;

    if (characterScreen->downArrowActiveFrames != 0) {
        characterScreen->downArrowActiveFrames--;
        if (characterScreen->downArrowActiveFrames == 0) {
            s = &characterScreen->scrollDownArrow;
            s->graphics.anim = SA2_ANIM_CHAR_SELECT_ARROW;
            s->variant = SA2_ANIM_VARIANT_CHAR_SELECT_ARROW_STATIC;
            s->prevVariant = -1;
        }
    }

    characterScreen->carouselPosition -= sCourselScrollAnimVelocities[animFrame];
    characterScreen->carouselPosition &= 0xFFFFF;

    if ((IS_SINGLE_PLAYER && (gPressedKeys & A_BUTTON)
         && (characterScreen->availableCharacters & CHARACTER_BIT(characterScreen->selectedCharacter)))
        || (IS_MULTI_PLAYER && (gPressedKeys & A_BUTTON)
            && !(characterScreen->multiplayerSelections & CHARACTER_BIT(characterScreen->selectedCharacter)))) {
        characterScreen->selectionComplete = TRUE;
    } else if (IS_SINGLE_PLAYER && (gPressedKeys & B_BUTTON)) {
        if (!characterScreen->exiting) {
            m4aSongNumStart(SE_RETURN);
        }
        characterScreen->exiting = TRUE;
    }

    if (animFrame > 9) {
        characterScreen->animFrame = 0;

        if (characterScreen->selectedCharacter == CHARACTER_SONIC) {
            characterScreen->carouselPosition = 0;
        }

        gCurTask->main = Task_CarouselScrollCompleteAnim;
    }

    RenderCarouselScrollAnim(characterScreen);

    BackgroundAnim();
    if (IS_MULTI_PLAYER) {
        gMultiSioSend.pat0.unk0 = 0x4020;
        gMultiSioSend.pat0.unk2 = characterScreen->selectedCharacter;
    }
}

static void Task_CarouselScrollCompleteAnim(void)
{
    PORT_CS_WIDE();
    PORT_CS_INFO();
    Sprite *s;
    struct CharacterSelectionScreen *characterScreen = TASK_DATA(gCurTask);
    u32 animFrame = ++characterScreen->animFrame;
    characterScreen->unk3C4++;

    if (characterScreen->upArrowActviteFrames != 0) {
        characterScreen->upArrowActviteFrames--;
        if (characterScreen->upArrowActviteFrames == 0) {
            s = &characterScreen->scrollUpArrow;
            s->graphics.anim = SA2_ANIM_CHAR_SELECT_ARROW;
            s->variant = SA2_ANIM_VARIANT_CHAR_SELECT_ARROW_STATIC;
            s->prevVariant = -1;
        }
    }

    if (characterScreen->downArrowActiveFrames != 0) {
        characterScreen->downArrowActiveFrames--;
        if (characterScreen->downArrowActiveFrames == 0) {
            s = &characterScreen->scrollDownArrow;
            s->graphics.anim = SA2_ANIM_CHAR_SELECT_ARROW;
            s->variant = SA2_ANIM_VARIANT_CHAR_SELECT_ARROW_STATIC;
            s->prevVariant = -1;
        }
    }

    if ((IS_SINGLE_PLAYER && (gPressedKeys & A_BUTTON)
         && (characterScreen->availableCharacters & CHARACTER_BIT(characterScreen->selectedCharacter)))
        || (IS_MULTI_PLAYER && (gPressedKeys & A_BUTTON)
            && !(characterScreen->multiplayerSelections & CHARACTER_BIT(characterScreen->selectedCharacter)))) {
        characterScreen->selectionComplete = TRUE;
    }

    if (animFrame > 5) {
        characterScreen->cursorAnimFrame++;
        gCurTask->main = Task_CharacterSelectMain;
    }

    RenderCarouselScrollAnim(characterScreen);
    BackgroundAnim();
}

static void Task_SelectionCompleteFadeOutAndExit(void)
{
    PORT_CS_WIDE();
    u8 i;
    union MultiSioData *packet;
    Sprite *s;
    struct CharacterSelectionScreen *characterScreen = TASK_DATA(gCurTask);
    ScreenFade *unk0 = &characterScreen->fade;
    LINK_HEARTBEAT();

    if (IS_MULTI_PLAYER) {
        ReadMultiplayerSelections(characterScreen, i, packet);
    }

    characterScreen->animFrame++;
    gPortShadowAlpha = 255; // like the other characters: the screen fade takes it away, not a fade of its own
    gPortShadowPop = characterScreen->animFrame;
    characterScreen->cursorAnimFrame = (characterScreen->cursorAnimFrame & 0x3F) + 1;

    if (characterScreen->upArrowActviteFrames != 0) {
        characterScreen->upArrowActviteFrames--;
        if (characterScreen->upArrowActviteFrames == 0) {
            s = &characterScreen->scrollUpArrow;
            s->graphics.anim = SA2_ANIM_CHAR_SELECT_ARROW;
            s->variant = SA2_ANIM_VARIANT_CHAR_SELECT_ARROW_STATIC;
            s->prevVariant = -1;
        }
    }

    if (characterScreen->downArrowActiveFrames != 0) {
        characterScreen->downArrowActiveFrames--;
        if (characterScreen->downArrowActiveFrames == 0) {
            s = &characterScreen->scrollDownArrow;
            s->graphics.anim = SA2_ANIM_CHAR_SELECT_ARROW;
            s->variant = SA2_ANIM_VARIANT_CHAR_SELECT_ARROW_STATIC;
            s->prevVariant = -1;
        }
    }

    if ((characterScreen->animFrame >= sCharacterChosenAnimLengths[CS_VC(characterScreen->selectedCharacter)])
        && UpdateScreenFade(unk0) == SCREEN_FADE_COMPLETE) {
        TaskDestroy(gCurTask);

        if (IS_MULTI_PLAYER) {
            CreateMultiplayerResultsScreen(MULTIPLAYER_RESULTS_MODE_CHARACTER_SELECTION);
            return;
        }

        if (gGameMode != GAME_MODE_SINGLE_PLAYER) {
            CreateTimeAttackLevelSelectScreen((gGameMode & GAME_MODE_BOSS_TIME_ATTACK) ? 1 : 0, gSelectedCharacter, gCurrentLevel);
            return;
        }

        // Only 1 zone available
        if (STORY_UNLOCKED_LEVELS(gSelectedCharacter) <= LEVEL_INDEX(ZONE_1, ACT_BOSS)) {
            gCurrentLevel = LEVEL_INDEX(ZONE_1, ACT_1);
            GameStageStart();
            return;
        }

#if PORT_HAS_OPTIONS
        if (LOADED_SAVE->extraZoneStatus == 1 && gSelectedCharacter == CHARACTER_SONIC && !Port_PlayingShadow()) {
#else
        if (LOADED_SAVE->extraZoneStatus == 1 && gSelectedCharacter == CHARACTER_SONIC) {
#endif
            CreateCourseSelectionScreen(LEVEL_INDEX(ZONE_1, ACT_1), STORY_UNLOCKED_LEVELS(gSelectedCharacter),
                                        CUT_SCENE_UNLOCK_TRUE_AREA_53);
            return;
        }

        CreateCourseSelectionScreen(LEVEL_INDEX(ZONE_1, ACT_1), STORY_UNLOCKED_LEVELS(gSelectedCharacter),
                                    COURSE_SELECT_CUT_SCENE_NONE);
        return;
    }

    RenderUI(characterScreen);
    BackgroundAnim();
}

static void Task_FadeOutAndExitToPrevious(void)
{
    PORT_CS_WIDE();
    struct CharacterSelectionScreen *characterScreen = TASK_DATA(gCurTask);
    ScreenFade *unk0 = &characterScreen->fade;

    if (UpdateScreenFade(unk0) == SCREEN_FADE_COMPLETE) {
        TasksDestroyAll();
        PAUSE_BACKGROUNDS_QUEUE();
        gBgSpritesCount = 0;
        PAUSE_GRAPHICS_QUEUE();
        if (gGameMode != GAME_MODE_SINGLE_PLAYER) {
            CreateTimeAttackModeSelectionScreen();
        } else {
            CreateTitleScreenAtSinglePlayerMenu();
        }
    } else {
        RenderCarouselScrollAnim(characterScreen);
        BackgroundAnim();
    }
}

static void RenderCarouselRollInAnim(struct CharacterSelectionScreen *characterScreen)
{
    u8 i;
    Sprite *s;

    CsDrawBlobsRollIn(characterScreen);

    s = &characterScreen->scrollUpArrow;
    DisplaySprite(s);
    s = &characterScreen->scrollDownArrow;
    DisplaySprite(s);
}

static void RenderTransitionInUIAnim(struct CharacterSelectionScreen *characterScreen)
{
    CsUpdateHide(characterScreen);
    u8 i;
    u16 x;
    Sprite *s;
    SpriteTransform *transform;

    CsDrawBlobs(characterScreen);

    s = &characterScreen->selectedCarouselBlob;
    transform = &characterScreen->selectedBlobTransform;

    s->x = 101;
    s->y = 79;
    CsSetActiveBlob(characterScreen);
    s->prevVariant = -1;

    transform->rotation = 0;
    transform->qScaleX = (gSineTable[(characterScreen->cursorAnimFrame * 0x10 + 0x100) & 0x3FF] >> 8) + 0xC0;
    transform->qScaleY = (gSineTable[(characterScreen->cursorAnimFrame * 0x10 + 0x100) & 0x3FF] >> 8) + 0xC0;
    transform->x = s->x;
    transform->y = s->y;

    s->frameFlags = gOamMatrixIndex++ | 0x60;
    UpdateSpriteAnimation(s);
    TransformSprite(s, transform);
    DisplaySprite(s);

    if (characterScreen->animFrame < 8) {
        i = 160; // DISPLAY_HEIGHT
    } else {
        i = ((0x10 - characterScreen->animFrame) * 0x14);
    }
    s = &characterScreen->screenTitleText;
    PORT_DRAW_RIBBON(s, i + PORT_CS_RIGHT, PORT_CS_RIBBON_Y);

    if (characterScreen->animFrame < 8) {
        i = 8 - characterScreen->animFrame;
    } else {
        i = 0;
    }

    s = &characterScreen->characterSprite;
    if (i > 0) {
        s->x = characterScreen->characterBaseXPos + (0x80 - (gSineTable[i * 0x10 + 0x100] >> 7)) * 2;
    } else {
        s->x = characterScreen->characterBaseXPos;
    }

    s->y = 0x82;
    x = s->x;

    if (!(characterScreen->availableCharacters & CHARACTER_BIT(characterScreen->selectedCharacter)) && IS_SINGLE_PLAYER) {
        s->frameFlags |= 0x40000;
        s->palId = sCharacterSilhouettes[CS_VC(characterScreen->selectedCharacter)];
    } else {
        s->frameFlags &= ~0x40000;
        s->palId = 0;
    }
    DisplaySprite(s);

    if (characterScreen->selectedCharacter == CHARACTER_CREAM) {
        s = &characterScreen->characterSecondarySprite;
        s->x = x;
        s->y = 0x82;

        if (!(characterScreen->availableCharacters & CHARACTER_BIT(characterScreen->selectedCharacter)) && IS_SINGLE_PLAYER) {
            // make shadow mode
            s->frameFlags |= 0x40000;
            s->palId = sCharacterSilhouettes[CHEESE_SILHOUETTE];
        } else {
            s->frameFlags &= ~0x40000;
            s->palId = 0;
        }
        DisplaySprite(s);
    }

    if (characterScreen->animFrame < 4) {
        i = 8;
    } else if (characterScreen->animFrame < 0xC) {
        i = (0xC - characterScreen->animFrame);
    } else {
        i = 0;
    }
    s = &characterScreen->characterNameSubText;
    s->x = characterScreen->characterSubTextBaseXPos + i * 0x14;
    s->y = 0x90;
    DisplaySprite(s);

    s = &characterScreen->characterTitleTextLeft;
    transform = &characterScreen->characterTitleLeftTransform;

    s->x = PORT_CS_NAME_X;
    s->y = PORT_CS_NAME_Y;

    transform->rotation = 0;
    transform->qScaleX = Q(1);
    transform->qScaleY = Q(1) - ((0x10 - characterScreen->animFrame) * 0xF);
    transform->x = s->x;
    transform->y = s->y;

    s->frameFlags = gOamMatrixIndex++ | 0x20;
    UpdateSpriteAnimation(s);
    TransformSprite(s, transform);
    DisplaySprite(s);

    s = &characterScreen->characterTitleTextRight;
    transform = &characterScreen->characterTitleRightTransform;

    s->x = PORT_CS_NAME_X;
    s->y = PORT_CS_NAME_Y;

    transform->rotation = 0;
    transform->qScaleX = Q(1);
    transform->qScaleY = Q(1) - ((0x10 - characterScreen->animFrame) * 0xF);
    transform->x = s->x;
    transform->y = s->y;

    s->frameFlags = gOamMatrixIndex++ | 0x20;
    UpdateSpriteAnimation(s);
    TransformSprite(s, transform);
    DisplaySprite(s);

    s = &characterScreen->scrollUpArrow;
    DisplaySprite(s);
    s = &characterScreen->scrollDownArrow;
    DisplaySprite(s);
}

static void RenderCarouselScrollAnim(struct CharacterSelectionScreen *characterScreen)
{
    CsUpdateHide(characterScreen);
    u8 selectedCharacter, b, d;
    u16 c, e, f;
    u8 i;
    s8 somethinga;
    Sprite *s;
    SpriteTransform *transform;

    s8 lang = LOADED_SAVE->language - 1;

    if (lang < 0) {
        lang = 0;
    }

    if (lang < 1) {
        somethinga = 0;
    } else {
        somethinga = 1;
    }

    if (characterScreen->unk3C4 >= 8) {
        selectedCharacter = characterScreen->selectedCharacter;
        b = 0;
        c = 8;
    } else {
        selectedCharacter = characterScreen->selectedCharacter;
        b = 8 - characterScreen->unk3C4;
        c = characterScreen->unk3C4;
    }

    if (characterScreen->unk3C4 < 4) {
        d = 8;
    } else if (characterScreen->unk3C4 < 12) {
        d = 12 - characterScreen->unk3C4;
    } else {
        d = 0;
    }

    if (characterScreen->unk3C4 == 0) {
        s = &characterScreen->characterSprite;
        s->graphics.anim = sCharacterSpriteAssets[CS_VC(selectedCharacter)][0];
        s->variant = sCharacterSpriteAssets[CS_VC(selectedCharacter)][1];
        s->prevVariant = -1;

        if (!(characterScreen->availableCharacters & CHARACTER_BIT(characterScreen->selectedCharacter)) && IS_SINGLE_PLAYER) {
            s->frameFlags |= 0x40000;
            s->palId = sCharacterSilhouettes[CS_VC(characterScreen->selectedCharacter)];
        } else {
            s->frameFlags &= ~0x40000;
            s->palId = 0;
        }

        UpdateSpriteAnimation(s);

        if (!(characterScreen->availableCharacters & CHARACTER_BIT(characterScreen->selectedCharacter)) && IS_SINGLE_PLAYER) {
            s = &characterScreen->characterNameSubText;
            s->graphics.anim = sCharacterNameSubTextAssets[CHARACTER_HIDDEN_LABEL][0];
            s->variant = sCharacterNameSubTextAssets[CHARACTER_HIDDEN_LABEL][1];
            s->prevVariant = -1;
            UpdateSpriteAnimation(s);

            s = &characterScreen->characterTitleTextLeft;
            s->graphics.anim = sCharacterTitleLeftSideAssets[CHARACTER_HIDDEN_LABEL][0];
            s->variant = sCharacterTitleLeftSideAssets[CHARACTER_HIDDEN_LABEL][1];
            s->prevVariant = -1;

            s = &characterScreen->characterTitleTextRight;
            s->graphics.anim = sCharacteTitleRightSideAssets[CHARACTER_HIDDEN_LABEL][0];
            s->variant = sCharacteTitleRightSideAssets[CHARACTER_HIDDEN_LABEL][1];
            s->prevVariant = -1;
        } else {
            s = &characterScreen->characterNameSubText;
            s->graphics.anim = sCharacterNameSubTextAssets[CS_VC(selectedCharacter) + somethinga * 6][0];
            s->variant = sCharacterNameSubTextAssets[CS_VC(selectedCharacter) + somethinga * 6][1];
            s->prevVariant = -1;
            UpdateSpriteAnimation(s);

            s = &characterScreen->characterTitleTextLeft;
            s->graphics.anim = sCharacterTitleLeftSideAssets[CS_VC(selectedCharacter)][0];
            s->variant = sCharacterTitleLeftSideAssets[CS_VC(selectedCharacter)][1];
            s->prevVariant = -1;

            s = &characterScreen->characterTitleTextRight;
            s->graphics.anim = sCharacteTitleRightSideAssets[CS_VC(selectedCharacter)][0];
            s->variant = sCharacteTitleRightSideAssets[CS_VC(selectedCharacter)][1];
            s->prevVariant = -1;
        }
    }

    CsDrawBlobs(characterScreen);

    if (characterScreen->unk3C4 > 9) {
        s = &characterScreen->selectedCarouselBlob;
        transform = &characterScreen->selectedBlobTransform;

        s->x = 0x65;
        s->y = 0x4F;
        CsSetActiveBlob(characterScreen);
        s->prevVariant = -1;

        transform->rotation = 0;
        transform->qScaleX = (gSineTable[(characterScreen->cursorAnimFrame * 0x10 + 0x100) & 0x3FF] >> 8) + 0xC0;
        transform->qScaleY = (gSineTable[(characterScreen->cursorAnimFrame * 0x10 + 0x100) & 0x3FF] >> 8) + 0xC0;
        transform->x = s->x;
        transform->y = s->y;

        s->frameFlags = gOamMatrixIndex++ | 0x60;
        UpdateSpriteAnimation(s);
        TransformSprite(s, transform);
        DisplaySprite(s);
    }

    s = &characterScreen->characterSprite;

    if (b > 0) {
        s->x = characterScreen->characterBaseXPos + (0x80 - (gSineTable[b * 0x10 + 0x100] >> 7)) * 2;
        f = s->x;
        e = characterScreen->characterBaseXPos + (b * 0x12);

    } else {
        s->x = characterScreen->characterBaseXPos;
        f = s->x;
        e = s->x;
    }
    s->y = 0x82;

    if (!(characterScreen->availableCharacters & CHARACTER_BIT(characterScreen->selectedCharacter)) && IS_SINGLE_PLAYER) {
        s->frameFlags |= 0x40000;
        s->palId = sCharacterSilhouettes[CS_VC(characterScreen->selectedCharacter)];
    } else {
        s->frameFlags &= ~0x40000;
        s->palId = 0;
    }
    DisplaySprite(s);

    if (characterScreen->selectedCharacter == CHARACTER_CREAM) {
        s = &characterScreen->characterSecondarySprite;
        s->x = e;
        s->y = 0x82;

        if (!(characterScreen->availableCharacters & CHARACTER_BIT(characterScreen->selectedCharacter)) && IS_SINGLE_PLAYER) {
            s->frameFlags |= 0x40000;
            s->palId = sCharacterSilhouettes[CHEESE_SILHOUETTE];
        } else {
            s->frameFlags &= ~0x40000;
            s->palId = 0;
        }

        DisplaySprite(s);
    }

    if (IS_MULTI_PLAYER && characterScreen->multiplayerSelections & CHARACTER_BIT(characterScreen->selectedCharacter)) {
        s = &characterScreen->characterUnavailableIndicator;
        s->x = f;
        s->y = 130;
        DisplaySprite(s);
    }

    s = &characterScreen->characterNameSubText;
    s->x = characterScreen->characterSubTextBaseXPos + (d * 5) * 4;
    s->y = 144;
    DisplaySprite(s);

#ifndef NON_MATCHING
    if (&characterScreen->screenTitleText) {
        s = &characterScreen->screenTitleText;
    } else {
        s = &characterScreen->screenTitleText;
    }
#endif

    s = &characterScreen->screenTitleText;
    PORT_DRAW_RIBBON(s, PORT_CS_RIGHT, PORT_CS_RIBBON_Y);

    s = &characterScreen->characterTitleTextLeft;
    transform = &characterScreen->characterTitleLeftTransform;
    s->x = PORT_CS_NAME_X;
    s->y = PORT_CS_NAME_Y;

    if (c < 8) {
        transform->rotation = 0;
        transform->qScaleX = Q(1);
        transform->qScaleY = Q(1) - ((8 - c) * 0x1E);
        transform->x = s->x;
        transform->y = s->y;

        s->frameFlags = gOamMatrixIndex++ | 0x20;
        UpdateSpriteAnimation(s);
        TransformSprite(s, transform);
    } else {
        s->frameFlags = 0;
    }

    DisplaySprite(s);

    s = &characterScreen->characterTitleTextRight;
    transform = &characterScreen->characterTitleRightTransform;
    s->x = PORT_CS_NAME_X;
    s->y = PORT_CS_NAME_Y;

    if (c < 8) {
        transform->rotation = 0;
        transform->qScaleX = Q(1);
        transform->qScaleY = Q(1) - ((8 - c) * 0x1E);
        transform->x = s->x;
        transform->y = s->y;

        s->frameFlags = gOamMatrixIndex++ | 0x20;
        UpdateSpriteAnimation(s);
        TransformSprite(s, transform);
    } else {
        s->frameFlags = 0;
    }

    DisplaySprite(s);

    s = &characterScreen->scrollUpArrow;
    UpdateSpriteAnimation(s);
    DisplaySprite(s);

    s = &characterScreen->scrollDownArrow;
    UpdateSpriteAnimation(s);
    DisplaySprite(s);
}

static void RenderUI(struct CharacterSelectionScreen *characterScreen)
{
    CsUpdateHide(characterScreen);
    SpriteTransform *transform;
    Sprite *s, *element2, *element3;
    u8 i;
    CsDrawBlobs(characterScreen);

    if (characterScreen->cursorAnimFrame > 0) {
        s = &characterScreen->selectedCarouselBlob;
        transform = &characterScreen->selectedBlobTransform;

        s->x = 101;
        s->y = 79;
        CsSetActiveBlob(characterScreen);
        s->prevVariant = -1;

        transform->rotation = 0;
        transform->qScaleX = (gSineTable[(characterScreen->cursorAnimFrame * 0x10 + 0x100) & 0x3FF] >> 8) + 0xC0;
        transform->qScaleY = (gSineTable[(characterScreen->cursorAnimFrame * 0x10 + 0x100) & 0x3FF] >> 8) + 0xC0;
        transform->x = s->x;
        transform->y = s->y;

        s->frameFlags = gOamMatrixIndex++ | 0x60;
        UpdateSpriteAnimation(s);
        TransformSprite(s, transform);
        DisplaySprite(s);
    }
    UpdateSpriteAnimation(&characterScreen->characterSprite);
    DisplaySprite(&characterScreen->characterSprite);

    if (characterScreen->selectedCharacter == CHARACTER_CREAM) {
        element2 = &characterScreen->characterSecondarySprite;
        UpdateSpriteAnimation(element2);
        DisplaySprite(element2);
    }
    if (IS_MULTI_PLAYER && (characterScreen->multiplayerSelections & CHARACTER_BIT(characterScreen->selectedCharacter))) {
        DisplaySprite(&characterScreen->characterUnavailableIndicator);
    }
    DisplaySprite(&characterScreen->characterNameSubText);
#ifndef NON_MATCHING
    if (&characterScreen->screenTitleText) {
        element3 = &characterScreen->screenTitleText;
        ++element3;
        --element3;
    } else {
        element3 = &characterScreen->screenTitleText;
        ++element3;
        --element3;
    }
    DisplaySprite(element3);
#else
    DisplaySprite(&characterScreen->screenTitleText);
#endif
    DisplaySprite(&characterScreen->characterTitleTextLeft);
    DisplaySprite(&characterScreen->characterTitleTextRight);

    s = &characterScreen->scrollUpArrow;
    UpdateSpriteAnimation(s);
    DisplaySprite(s);

    s = &characterScreen->scrollDownArrow;
    UpdateSpriteAnimation(s);
    DisplaySprite(s);
}

static void Task_MultiplayerWaitForSelections(void)
{
    PORT_CS_WIDE();
    union MultiSioData *send, *recv;
    u32 i, j;
    Sprite *s;
    u8 charactersSelected[NUM_CHARACTERS] = { 0 };

    struct CharacterSelectionScreen *characterScreen = TASK_DATA(gCurTask);
    BackgroundAnim();

    LINK_HEARTBEAT();

    if (IS_MULTI_PLAYER) {
        ReadMultiplayerSelections(characterScreen, i, recv);
    }

    if (gPressedKeys & B_BUTTON) {
        characterScreen->selectionComplete = FALSE;
        gCurTask->main = Task_CharacterSelectMain;

        s = &characterScreen->characterSprite;
        s->graphics.anim = sCharacterSpriteAssets[CS_VC(characterScreen->selectedCharacter)][0];
        s->variant = sCharacterSpriteAssets[CS_VC(characterScreen->selectedCharacter)][1];
        s->prevVariant = -1;

        s = &characterScreen->characterSecondarySprite;
        s->graphics.anim = SA2_ANIM_CHAR_SELECT_CHARACTER;
        s->variant = SA2_ANIM_VARIANT_SELECT_CHARACTER(SA2_ANIM_CHAR_ID_CHEESE, SA2_ANIM_VARIANT_CHAR_SELECT_CHARACTER_STATIC);
        s->prevVariant = -1;

        RenderUI(characterScreen);

        send = &gMultiSioSend;
        send->pat0.unk0 = 0x4020;
        send->pat0.unk2 = characterScreen->selectedCharacter;

        m4aSongNumStart(SE_RETURN);
        return;
    }

    recv = &gMultiSioRecv[0];
    if (recv->pat0.unk0 == 0x4022) {
        for (i = 0; i < MULTI_SIO_PLAYERS_MAX; i++) {
            if (CONNECTION_REGISTERED(i)) {
                recv = &gMultiSioRecv[i];
                gMultiplayerCharacters[i] = recv->pat0.unk2;
            }
        }

        if (!(gMultiSioStatusFlags & MULTI_SIO_PARENT)) {
            send = &gMultiSioSend;
            send->pat0.unk0 = 0x4022;
            send->pat0.unk2 = characterScreen->selectedCharacter;
        }
        characterScreen->confirmationHandshakeAttempts = 0;
        gCurTask->main = Task_MultiplayerVerifySelections;
        RenderUI(characterScreen);
        return;
    }

    for (i = 0; i < MULTI_SIO_PLAYERS_MAX; i++) {
        if (CONNECTION_REGISTERED(i) && i != SIO_MULTI_CNT->id) {
            recv = &gMultiSioRecv[i];
            // Conflict
            if (recv->pat0.unk0 == 0x4021 && recv->pat0.unk2 == characterScreen->selectedCharacter && i < SIO_MULTI_CNT->id) {
                gCurTask->main = Task_CharacterSelectMain;
                m4aSongNumStart(SE_RETURN);
                characterScreen->selectionComplete = FALSE;

                s = &characterScreen->characterSprite;
                s->graphics.anim = sCharacterSpriteAssets[CS_VC(characterScreen->selectedCharacter)][0];
                s->variant = sCharacterSpriteAssets[CS_VC(characterScreen->selectedCharacter)][1];
                s->prevVariant = -1;
                UpdateSpriteAnimation(s);

                s = &characterScreen->characterSecondarySprite;
                s->graphics.anim = SA2_ANIM_CHAR_SELECT_CHARACTER;
                s->variant = SA2_ANIM_VARIANT_SELECT_CHARACTER(SA2_ANIM_CHAR_ID_CHEESE, SA2_ANIM_VARIANT_CHAR_SELECT_CHARACTER_STATIC);
                s->prevVariant = -1;
                UpdateSpriteAnimation(s);

                send = &gMultiSioSend;
                send->pat0.unk0 = 0x4020;
                send->pat0.unk2 = characterScreen->selectedCharacter;
                RenderUI(characterScreen);
                return;
            }
        }
    }

    if ((gMultiSioStatusFlags & MULTI_SIO_PARENT)) {
        send = &gMultiSioSend;
        send->pat0.unk0 = 0x4022;
        send->pat0.unk2 = characterScreen->selectedCharacter;

        for (i = 0; i < MULTI_SIO_PLAYERS_MAX; i++) {
            if (CONNECTION_REGISTERED(i)) {
                recv = &gMultiSioRecv[i];
                if (recv->pat0.unk0 != 0x4021) {
                    send->pat0.unk0 = 0x4021;
                    break;
                }

                if (++charactersSelected[recv->pat0.unk2] > 1) {
                    send->pat0.unk0 = 0x4021;
                    break;
                }
            }
        }
    } else {
        send = &gMultiSioSend;
        send->pat0.unk0 = 0x4021;
        send->pat0.unk2 = characterScreen->selectedCharacter;
    }
    RenderUI(characterScreen);
}

static void Task_MultiplayerVerifySelections(void)
{
    PORT_CS_WIDE();
    u32 i;
    bool8 someoneNotConfirmed;
    u8 mostLevelsAvailable;
    union MultiSioData *send;
    union MultiSioData *recv;
    register struct CharacterSelectionScreen *characterScreen = TASK_DATA(gCurTask);
    LINK_HEARTBEAT();

    for (i = 0, someoneNotConfirmed = FALSE; i < MULTI_SIO_PLAYERS_MAX; i++) {
        recv = &gMultiSioRecv[i];
        if (CONNECTION_REGISTERED(i) && recv->pat0.unk0 < 0x4022) {
            someoneNotConfirmed = TRUE;
            // Why not break here...
        }
    }

    if (someoneNotConfirmed) {
        if (characterScreen->confirmationHandshakeAttempts != 0) {
            characterScreen->confirmationHandshakeAttempts <<= 1;
            // 7 attempts
            if (characterScreen->confirmationHandshakeAttempts & (1 << 7)) {
                send = &gMultiSioSend;
                send->pat0.unk0 = 0x4021;
                gCurTask->main = Task_MultiplayerWaitForSelections;
            }
        } else {
            characterScreen->confirmationHandshakeAttempts = 1;
        }
        RenderUI(characterScreen);
        return;
    }

    characterScreen->confirmationHandshakeAttempts = 0;
    recv = &gMultiSioRecv[0];
    if (recv->pat0.unk0 == 0x4023) {
        for (i = 0; i < MULTI_SIO_PLAYERS_MAX; i++) {
            if (CONNECTION_REGISTERED(i)) {
                recv = &gMultiSioRecv[i];
                if (!(gMultiSioStatusFlags & MULTI_SIO_PARENT)) {
                    gMultiplayerCharacters[i] = recv->pat0.unk2;
                }
            }
        }
        RenderUI(characterScreen);
        gCurTask->main = Task_SelectionCompleteFadeOutAndExit;
        return;
    } else if (recv->pat0.unk0 == 0x4021) {
        send = &gMultiSioSend;
        send->pat0.unk0 = 0x4020;
        gCurTask->main = Task_MultiplayerWaitForSelections;
        return;
    }

    if (gMultiSioStatusFlags & MULTI_SIO_PARENT) {
        send = &gMultiSioSend;
        send->pat0.unk0 = 0x4023;
        send->pat0.unk2 = characterScreen->selectedCharacter;
        mostLevelsAvailable = 0;

        // WTF: why is this here
        for (i = 0; i < NUM_CHARACTERS; i++) {
            if (mostLevelsAvailable < LOADED_SAVE->unlockedLevels[i]) {
                mostLevelsAvailable = LOADED_SAVE->unlockedLevels[i];
            }
        }

        for (i = 0; i < MULTI_SIO_PLAYERS_MAX; i++) {
            if (CONNECTION_REGISTERED(i) && i != 0) {
                recv = &gMultiSioRecv[i];
                gMultiplayerCharacters[i] = recv->pat0.unk2;
                if (recv->pat0.unk0 != 0x4022) {
                    send->pat0.unk0 = 0x4022;
                    if (gPressedKeys & B_BUTTON) {
                        send->pat0.unk0 = 0x4021;
                    }
                    break;
                }
            }
        }
    } else {
        send = &gMultiSioSend;
        send->pat0.unk0 = 0x4022;
        // Bug: should probably be set on the packet, not the recv data
        recv->pat0.unk2 = characterScreen->selectedCharacter;
        mostLevelsAvailable = 0;

        for (i = 0; i < NUM_CHARACTERS; i++) {
            if (mostLevelsAvailable < LOADED_SAVE->unlockedLevels[i]) {
                mostLevelsAvailable = LOADED_SAVE->unlockedLevels[i];
            }
        }
        send->pat0.unk3 = mostLevelsAvailable;
    }

    RenderUI(characterScreen);
    BackgroundAnim();
}

static void CharacterSelectScreenOnDestroy(Task *t)
{
    u8 i;
    struct CharacterSelectionScreen *characterScreen = TASK_DATA(t);
    VramFree(characterScreen->characterNameSubText.graphics.dest);
    VramFree(characterScreen->characterTitleTextLeft.graphics.dest);
    VramFree(characterScreen->characterTitleTextRight.graphics.dest);
    VramFree(characterScreen->screenTitleText.graphics.dest);

    gPortBlackSprite[0] = gPortBlackSprite[1] = NULL;
    gPortHideSprite[0] = gPortHideSprite[1] = gPortHideSprite[2] = gPortHideSprite[3] = NULL;
    gPortShadowAlpha = 255;
    gPortShadowPop = 0;
    for (i = 0; i < CS_NUM_BLOBS; i++) {
        VramFree(characterScreen->carouselBlobs[i].graphics.dest);
    }

    VramFree(characterScreen->selectedCarouselBlob.graphics.dest);
    VramFree(characterScreen->scrollUpArrow.graphics.dest);
    VramFree(characterScreen->scrollDownArrow.graphics.dest);
}
