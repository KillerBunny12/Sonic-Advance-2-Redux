#include "global.h"
#include "core.h"
#include "flags.h"
#include "malloc_vram.h"
#include "multi_sio.h"
#include "sprite.h"
#include "background.h"
#include "task.h"
#include "trig.h"

#include "lib/m4a/m4a.h"

#include "game/sa2/multiplayer/mode_select.h"
#if PORTABLE
#include "game/sa2/multiplayer/online_menu.h"
#include "platform/port_options.h"
#endif
#include "game/sa2/multiplayer/multipak_connection.h"
#include "game/sa2/collect_rings/singlepak_connection.h"
#include "game/sa2/save.h"
#include "game/sa2/stage/screen_fade.h"
#include "game/sa2/stage/boss_results_transition.h"
#include "game/sa2/title_screen.h"
#include "game/sa2/stage/screen_mask.h"

#include "constants/sa2/animations.h"
#include "constants/sa2/songs.h"
#include "constants/sa2/text.h"
#include "constants/sa2/tilemaps.h"

#define PAK_MODE_MULTI  0
#define PAK_MODE_SINGLE 1

struct MultiplayerModeSelectScreen {
    Background unk0;
    Background unk40;

    Sprite unk80;
    Sprite unkB0;
    Sprite unkE0;
    Sprite subText;

    ScreenFade fade;

    // animFrame
    u8 animFrame;

    u8 pakMode;
    bool8 enterAnimDone;
#if PORTABLE
    u8 descT;
#endif
};

static void Task_FadeInAndStartEnterAnim(void);
static void MultiplayerModeSelectScreenOnDestroy(Task *);
static void Task_EnterAnimPart2(void);
static void Task_ScreenMain(void);
static void RenderUI(struct MultiplayerModeSelectScreen *);
static void Task_FadeOutToSelectedMode(void);
static void Task_FadeOutAndExitToTitleScreen(void);
static void Task_ExitAndInitSelectedPakMode(void);

static const TileInfo sMultiplayerModeSelectScreenText[] = {
    TextElementAlt(4, LANG_DEFAULT, 1, 38, 1073),   TextElementAlt(4, LANG_DEFAULT, 2, 32, 1073),
    TextElementAlt(4, LANG_DEFAULT, 3, 168, 1073),  TextElementAlt(4, LANG_DEFAULT, 4, 168, 1073),
    TextElementAlt(4, LANG_JAPANESE, 1, 38, 1073),  TextElementAlt(4, LANG_JAPANESE, 2, 32, 1073),
    TextElementAlt(4, LANG_JAPANESE, 3, 168, 1073), TextElementAlt(4, LANG_JAPANESE, 4, 168, 1073),
    TextElement(4, LANG_ENGLISH, 0, 36, 1094),      TextElement(4, LANG_ENGLISH, 1, 38, 1094),
    TextElement(4, LANG_ENGLISH, 2, 168, 1094),     TextElement(4, LANG_ENGLISH, 3, 168, 1094),
    TextElement(4, LANG_GERMAN, 0, 34, 1095),       TextElement(4, LANG_GERMAN, 1, 28, 1095),
    TextElement(4, LANG_GERMAN, 2, 168, 1095),      TextElement(4, LANG_GERMAN, 3, 168, 1095),
    TextElement(4, LANG_FRENCH, 0, 36, 1096),       TextElement(4, LANG_FRENCH, 1, 32, 1096),
    TextElement(4, LANG_FRENCH, 2, 168, 1096),      TextElement(4, LANG_FRENCH, 3, 168, 1096),
    TextElement(4, LANG_SPANISH, 0, 36, 1097),      TextElement(4, LANG_SPANISH, 1, 36, 1097),
    TextElement(4, LANG_SPANISH, 2, 168, 1097),     TextElement(4, LANG_SPANISH, 3, 168, 1097),
    TextElement(4, LANG_ITALIAN, 0, 36, 1098),      TextElement(4, LANG_ITALIAN, 1, 36, 1098),
    TextElement(4, LANG_ITALIAN, 2, 168, 1098),     TextElement(4, LANG_ITALIAN, 3, 168, 1098),
};

void CreateMultiplayerModeSelectScreen(void)
{
    Task *t;
    struct MultiplayerModeSelectScreen *modeScreen;
    ScreenFade *fade;
    Sprite *s;
    Background *background;

    u8 lang = LOADED_SAVE->language * 4;
    gDispCnt = 0;
    gDispCnt |= 0x1341;
    DmaFill32(3, 0, &gMultiSioSend, sizeof(gMultiSioSend));
    DmaFill32(3, 0, gMultiSioRecv, sizeof(gMultiSioRecv));
    gBgCntRegs[1] = 0x160C;
    gBgCntRegs[0] = 0x1401;

    gBgScrollRegs[0][0] = 0;
    gBgScrollRegs[0][1] = 0;
    gBgScrollRegs[1][0] = 0;
    gBgScrollRegs[1][1] = 0;

    t = TaskCreate(Task_FadeInAndStartEnterAnim, sizeof(struct MultiplayerModeSelectScreen), 0x2000, 0,
                   MultiplayerModeSelectScreenOnDestroy);
    modeScreen = TASK_DATA(t);
    modeScreen->animFrame = 0;
    modeScreen->pakMode = PAK_MODE_MULTI;
    modeScreen->enterAnimDone = FALSE;
#if PORTABLE
    modeScreen->descT = 0;
#endif

    fade = &modeScreen->fade;
    fade->window = 1;
    fade->brightness = Q(0.0);
    fade->flags = (SCREEN_FADE_FLAG_2 | SCREEN_FADE_FLAG_DARKEN);
    fade->speed = Q(1.0);
    fade->bldCnt = (BLDCNT_EFFECT_DARKEN | BLDCNT_TGT1_ALL | BLDCNT_TGT2_ALL);
    fade->bldAlpha = 0;
    UpdateScreenFade(fade);

    s = &modeScreen->unk80;
    s->graphics.dest = VramMalloc(0x32);
    s->graphics.anim = SA2_ANIM_VS;
    s->variant = 0;
    s->prevVariant = -1;
    s->x = 0;
    s->y = 0;
    s->oamFlags = SPRITE_OAM_ORDER(4);
    s->graphics.size = 0;
    s->animCursor = 0;
    s->qAnimDelay = 0;
    s->animSpeed = SPRITE_ANIM_SPEED(1.0);
    s->palId = 0;
    s->hitboxes[0].index = -1;
    s->frameFlags = 0x1000;
    UpdateSpriteAnimation(s);

    s = &modeScreen->unkB0;
    s->graphics.dest = VramMalloc(sMultiplayerModeSelectScreenText[lang].numTiles);
    s->graphics.anim = sMultiplayerModeSelectScreenText[lang].anim;
    s->variant = sMultiplayerModeSelectScreenText[lang].variant;
    s->prevVariant = -1;

    s->x = 0;
    s->y = 0;
    s->oamFlags = SPRITE_OAM_ORDER(4);
    s->graphics.size = 0;
    s->animCursor = 0;
    s->qAnimDelay = 0;
    s->animSpeed = SPRITE_ANIM_SPEED(1.0);
    s->palId = 0;
    s->hitboxes[0].index = -1;
    s->frameFlags = 0x1000;
    UpdateSpriteAnimation(s);

    s = &modeScreen->unkE0;
    s->graphics.dest = VramMalloc(sMultiplayerModeSelectScreenText[lang + 1].numTiles);
    s->graphics.anim = sMultiplayerModeSelectScreenText[lang + 1].anim;
    s->variant = sMultiplayerModeSelectScreenText[lang + 1].variant;
    s->prevVariant = -1;

    s->x = 0;
    s->y = 0;
    s->oamFlags = SPRITE_OAM_ORDER(4);
    s->graphics.size = 0;
    s->animCursor = 0;
    s->qAnimDelay = 0;
    s->animSpeed = SPRITE_ANIM_SPEED(1.0);
    s->palId = 0;
    s->hitboxes[0].index = -1;
    s->frameFlags = 0x1000;
    UpdateSpriteAnimation(s);

    s = &modeScreen->subText;
    s->graphics.dest = VramMalloc(sMultiplayerModeSelectScreenText[lang + 2].numTiles);
    s->graphics.anim = sMultiplayerModeSelectScreenText[lang + 2].anim;
    s->variant = sMultiplayerModeSelectScreenText[lang + 2].variant;
    s->prevVariant = -1;

    s->x = DISPLAY_CENTER_X - 112;
    s->y = DISPLAY_HEIGHT - 57;
    s->oamFlags = SPRITE_OAM_ORDER(4);
    s->graphics.size = 0;
    s->animCursor = 0;
    s->qAnimDelay = 0;
    s->animSpeed = SPRITE_ANIM_SPEED(1.0);
    s->palId = 0;
    s->hitboxes[0].index = -1;
    s->frameFlags = 0;

    background = &modeScreen->unk0;
    background->graphics.dest = (void *)BG_SCREEN_ADDR(0);
    background->graphics.anim = 0;
    background->layoutVram = (void *)BG_SCREEN_ADDR(20);
    background->unk18 = 0;
    background->unk1A = 0;
    background->tilemapId = TM_TA_AND_MP_WHITE_BG;
    background->unk1E = 0;
    background->unk20 = 0;
    background->unk22 = 0;
    background->unk24 = 0;
    background->targetTilesX = 0x20;
    background->targetTilesY = 0x20;
    background->paletteOffset = 0;
    background->flags = BACKGROUND_FLAGS_BG_ID(0);
    DrawBackground(background);

    background = &modeScreen->unk40;
    background->graphics.dest = (void *)BG_SCREEN_ADDR(24);
    background->graphics.anim = 0;
    background->layoutVram = (void *)BG_SCREEN_ADDR(22);
    background->unk18 = 0;
    background->unk18 = 0;
    background->unk18 = 0;
    background->unk1A = 0;
    background->tilemapId = TM_CHARACTER_SELECT_BACKGROUND_1; // scrolling character select background
    background->unk1E = 0;
    background->unk20 = 0;
    background->unk22 = 0;
    background->unk24 = 0;
    background->targetTilesX = 0x20;
    background->targetTilesY = 0x20;
    background->paletteOffset = 0;
    background->flags = BACKGROUND_FLAGS_BG_ID(1) | BACKGROUND_DISABLE_PALETTE_UPDATE;
    DrawBackground(background);
    // only the one palette row of the scrolling background (the white background keeps the rest)
    {
        extern const ColorRaw Palette_character_select_background_1[];
        DmaCopy16(3, &Palette_character_select_background_1[4 * 16], &GET_PALETTE_COLOR_BG(4, 0), 16 * sizeof(ColorRaw));
        {
            int i;
            for (i = 0; i < 16; i++) {
                u16 c = ((u16 *)&GET_PALETTE_COLOR_BG(4, 0))[i];
                u16 r = c & 31, g = (c >> 5) & 31, b = (c >> 10) & 31;
                ((u16 *)&GET_PALETTE_COLOR_BG(4, 0))[i] = b | (g << 5) | (r << 10);
            }
        }
        gFlags |= FLAGS_UPDATE_BACKGROUND_PALETTES;
    }
    m4aSongNumStart(MUS_VS_SELECT_PAK_MODE);
}

static void Task_EnterAnimPart1(void)
{
    struct MultiplayerModeSelectScreen *modeScreen = TASK_DATA(gCurTask);
    gBgScrollRegs[1][0] = (gBgScrollRegs[1][0] - 1) & 0xFF;
    gBgScrollRegs[1][1] = (gBgScrollRegs[1][1] + 1) & 0xFF;
    gHBlankCopySize = sizeof(winreg_t);
    gHBlankCopyTarget = (void *)REG_ADDR_WIN1H;
    gWinRegs[4] = 0x1300;
    gWinRegs[5] = 0x11;
    gFlags |= FLAGS_EXECUTE_HBLANK_COPY;
    InitHBlankBgOffsets(DISPLAY_WIDTH);
#if PORTABLE
    // Port: the wipe turns around the top-left corner and ends on the same edge as the final screen
    // (top at the left edge, leaning right), so nothing snaps when the second part starts.
    ScreenMask_Right_OriginTop(Q(3), (u16)(((DEG_TO_SIN(5.625) - (s32)modeScreen->animFrame) * 189) / 15));
#else
    ScreenMask_Right_OriginTop(Q(100), (DEG_TO_SIN(5.625) - modeScreen->animFrame) * DEG_TO_SIN(7.03125));
#endif
    if (gPressedKeys & A_BUTTON) {
        modeScreen->animFrame = 0;
        gCurTask->main = Task_EnterAnimPart2;
    }

    if (--modeScreen->animFrame == 0) {
        modeScreen->animFrame = 0;
        gCurTask->main = Task_EnterAnimPart2;
    }
}

static void Task_EnterAnimPart2(void)
{
    Sprite *unk80;
    struct MultiplayerModeSelectScreen *modeScreen = TASK_DATA(gCurTask);
    if (++modeScreen->animFrame == 32) {
        modeScreen->enterAnimDone = TRUE;
        gCurTask->main = Task_ScreenMain;
    }

    if (gPressedKeys & A_BUTTON) {
        modeScreen->animFrame = 31;
    }

    // TODO: make a macro
    gHBlankCopySize = sizeof(winreg_t);
    gHBlankCopyTarget = (void *)REG_ADDR_WIN1H;
    gWinRegs[4] = 0x1300;
    gWinRegs[5] = 0x11;
    gFlags |= FLAGS_EXECUTE_HBLANK_COPY;
    InitHBlankBgOffsets(DISPLAY_WIDTH);
    ScreenMask_Right_OriginBottom(Q(100), DEG_TO_SIN(246.09375));

    unk80 = &modeScreen->unk80;
    if (modeScreen->animFrame < 10) {
        unk80->x = modeScreen->animFrame * 10 - 50;
    } else {
        unk80->x = 50;
    }
    unk80->y = 10;
    unk80 = &modeScreen->unkB0;
    if (modeScreen->animFrame < 10) {
        unk80->x = -80;
    } else if (modeScreen->animFrame < 20) {
        unk80->x = (modeScreen->animFrame * 16) - 250;
    } else {
        unk80->x = 70;
    }
    unk80->y = 60;

    unk80 = &modeScreen->unkE0;

    if (modeScreen->animFrame < 20) {
        unk80->x = -90;
    } else if (modeScreen->animFrame < 30) {
        unk80->x = (modeScreen->animFrame * 16) - 400;
    } else {
        unk80->x = 80;
    }
    unk80->y = 76;
    RenderUI(modeScreen);
}

static void Task_ScreenMain(void)
{
    struct MultiplayerModeSelectScreen *modeScreen = TASK_DATA(gCurTask);
    ScreenFade *fade;
    if (gPressedKeys & A_BUTTON) {
        fade = &modeScreen->fade;
        fade->window = 1;
        fade->brightness = 0;
        fade->flags = 1;
        fade->speed = 0x100;
        fade->bldCnt = 0x3FFF;
        fade->bldAlpha = 0;
        m4aSongNumStart(SE_SELECT);
#ifndef JAPAN
        MultiSioStop();
        MultiSioInit(0);
#endif
        gCurTask->main = Task_FadeOutToSelectedMode;
    } else if (gPressedKeys & B_BUTTON) {
        fade = &modeScreen->fade;
        fade->window = 1;
        fade->brightness = 0;
        fade->flags = 1;
        fade->speed = 0x100;
        fade->bldCnt = 0x3FFF;
        fade->bldAlpha = 0;
        m4aSongNumStart(SE_RETURN);
        gCurTask->main = Task_FadeOutAndExitToTitleScreen;
    }

    gHBlankCopySize = sizeof(winreg_t);
    gHBlankCopyTarget = (void *)REG_ADDR_WIN1H;
    gWinRegs[4] = 0x1300;
    gWinRegs[5] = 0x11;
    gFlags |= FLAGS_EXECUTE_HBLANK_COPY;
    InitHBlankBgOffsets(DISPLAY_WIDTH);
    ScreenMask_Right_OriginBottom(Q(100), DEG_TO_SIN(246.09375));

    if (gPressedKeys & (DPAD_DOWN | DPAD_UP)) {
        m4aSongNumStart(SE_MENU_CURSOR_MOVE);
        modeScreen->pakMode ^= 1;
    }

    if (modeScreen->pakMode != PAK_MODE_MULTI) {
        Sprite *subText;
        u8 lang = LOADED_SAVE->language * 4;
        modeScreen->unkB0.palId = 1;
        modeScreen->unkE0.palId = 0xFF;

        subText = &modeScreen->subText;
        subText->graphics.anim = sMultiplayerModeSelectScreenText[lang + 3].anim;
        subText->variant = sMultiplayerModeSelectScreenText[lang + 3].variant;
        subText->prevVariant = -1;
    } else {
        Sprite *subText;
        u8 lang = LOADED_SAVE->language * 4;
        modeScreen->unkB0.palId = 0;
        modeScreen->unkE0.palId = 0;
        subText = &modeScreen->subText;
        subText->graphics.anim = sMultiplayerModeSelectScreenText[lang + 2].anim;
        subText->variant = sMultiplayerModeSelectScreenText[lang + 2].variant;
        subText->prevVariant = -1;
    }

    RenderUI(modeScreen);
}

static void Task_FadeOutToSelectedMode(void)
{
    struct MultiplayerModeSelectScreen *modeScreen = TASK_DATA(gCurTask);
    if (UpdateScreenFade(&modeScreen->fade) == SCREEN_FADE_COMPLETE) {
        gFlags &= ~FLAGS_EXECUTE_HBLANK_COPY;
        gMultiSioEnabled = TRUE;
        gCurTask->main = Task_ExitAndInitSelectedPakMode;
        return;
    }

    gHBlankCopySize = sizeof(winreg_t);
    gHBlankCopyTarget = (void *)REG_ADDR_WIN1H;
    gWinRegs[4] = 0x3300;
    gWinRegs[5] = 0x31;
    gFlags |= FLAGS_EXECUTE_HBLANK_COPY;
    InitHBlankBgOffsets(DISPLAY_WIDTH);
    ScreenMask_Right_OriginBottom(Q(100), DEG_TO_SIN(246.09375));

    RenderUI(modeScreen);
}

static void Task_FadeOutAndExitToTitleScreen(void)
{
    struct MultiplayerModeSelectScreen *modeScreen = TASK_DATA(gCurTask);
    if (UpdateScreenFade(&modeScreen->fade) == SCREEN_FADE_COMPLETE) {
        gFlags &= ~FLAGS_EXECUTE_HBLANK_COPY;
        CreateTitleScreenAtPlayModeMenu();
        TaskDestroy(gCurTask);
        return;
    }

    gHBlankCopySize = sizeof(winreg_t);
    gHBlankCopyTarget = (void *)REG_ADDR_WIN1H;
    gWinRegs[4] = 0x3300;
    gWinRegs[5] = 0x31;
    gFlags |= FLAGS_EXECUTE_HBLANK_COPY;
    InitHBlankBgOffsets(DISPLAY_WIDTH);
    ScreenMask_Right_OriginBottom(Q(100), DEG_TO_SIN(246.09375));

    RenderUI(modeScreen);
}

static void Task_FadeInAndStartEnterAnim(void)
{
    struct MultiplayerModeSelectScreen *modeScreen = TASK_DATA(gCurTask);
    gBgScrollRegs[1][0] = (gBgScrollRegs[1][0] - 1) & 0xFF;
    gBgScrollRegs[1][1] = (gBgScrollRegs[1][1] + 1) & 0xFF;
    if (UpdateScreenFade(&modeScreen->fade) == SCREEN_FADE_COMPLETE) {
        modeScreen->animFrame = 15;
        gCurTask->main = Task_EnterAnimPart1;
    }
}

static void Task_ExitAndInitSelectedPakMode(void)
{
    struct MultiplayerModeSelectScreen *modeScreen = TASK_DATA(gCurTask);
    u8 pakMode = modeScreen->pakMode;
    TasksDestroyAll();

    PAUSE_BACKGROUNDS_QUEUE();
    gBgSpritesCount = 0;
    PAUSE_GRAPHICS_QUEUE();

#if PORTABLE
    // Port: online play. The two entries are HOST (create a room) and JOIN (type a room code).
    if (pakMode == PAK_MODE_MULTI) {
        CreateOnlineHostScreen();
    } else {
        CreateOnlineJoinScreen();
    }
#else
    if (pakMode == PAK_MODE_MULTI) {
        StartMultiPakConnect();
    } else {
        StartSinglePakConnect();
    }
#endif
}

static void RenderUI(struct MultiplayerModeSelectScreen *modeScreen)
{
    gBgScrollRegs[1][0] = (gBgScrollRegs[1][0] - 1) & 0xFF;
    gBgScrollRegs[1][1] = (gBgScrollRegs[1][1] + 1) & 0xFF;
    Sprite *unk80 = &modeScreen->unk80;
#if PORTABLE
    // Port: only the VS logo stays a sprite; the two entries are drawn by the port (HOST / JOIN).
    // They slide in like the old text sprites did and fade out together with the screen.
    DisplaySprite(unk80);
    {
        static const char *const sInfo[2][2] = { { "CREATE A ROOM AND", "SHARE THE CODE" }, { "ENTER A ROOM CODE", "TO JOIN A FRIEND" } };
        static const char *const sName[2] = { "HOST", "JOIN" };
        static const int sSelFill[3] = { 255, 205, 0 }, sSelBd[3] = { 40, 24, 8 };
        static const int sOffFill[3] = { 49, 131, 164 }, sOffBd[3] = { 16, 48, 80 };
        static const int sBoxFill[3] = { 8, 8, 8 }, sBoxBd[3] = { 200, 200, 208 };
        int af = modeScreen->animFrame;
        int alpha = 255, i, dx[2], boxAlpha = 255;
        if (modeScreen->fade.flags == 1)
            alpha = 255 - (Q_8_8_TO_INT(modeScreen->fade.brightness) * 255 / SCREEN_FADE_BLEND_MAX);
        if (alpha < 0)
            alpha = 0;
        // same timing as the old sprites: HOST arrives on frames 10-20, JOIN on 20-30
        dx[0] = (af < 10 ? -80 : (af < 20 ? af * 16 - 250 : 70)) - 70;
        dx[1] = (af < 20 ? -90 : (af < 30 ? af * 16 - 400 : 80)) - 80;
        dx[0] = dx[0] * 12 / 5;
        dx[1] = dx[1] * 12 / 5;
        if (modeScreen->enterAnimDone) {
            if (modeScreen->descT < 12)
                modeScreen->descT++;
        } else {
            modeScreen->descT = 0;
        }
        boxAlpha = alpha * modeScreen->descT / 12;
        for (i = 0; i < 2; i++) {
            bool8 sel = (modeScreen->pakMode == i);
            int x = 148 + dx[i], y = 78 + i * 44;
            Port_FxPixPlate(30 + i * 2, x, y, 210, 34, sel ? sSelFill : sOffFill, sel ? sSelBd : sOffBd, alpha, 1);
            Port_MenuTextAlpha(alpha);
            Port_MenuTextClipX((y + 26) * 41 / 100 + 4);
            Port_MenuTextEx(30 + i, x + 105, y + 17, sName[i], sel ? PORT_SEL_DARK : 0, 200, PORT_ALIGN_CENTER, PORT_FONT_LABEL);
        }
        if (boxAlpha > 0) {
            Port_FxPixPlate(36, 148, 176, 210, 48, sBoxFill, sBoxBd, boxAlpha, 0);
            Port_MenuTextAlpha(boxAlpha);
            Port_MenuTextEx(34, 253, 190, sInfo[modeScreen->pakMode][0], 0, 100, PORT_ALIGN_CENTER, PORT_FONT_LABEL);
            Port_MenuTextAlpha(boxAlpha);
            Port_MenuTextEx(35, 253, 208, sInfo[modeScreen->pakMode][1], 0, 100, PORT_ALIGN_CENTER, PORT_FONT_LABEL);
        }
    }
    return;
#endif
    DisplaySprite(unk80);
    unk80++;
    DisplaySprite(unk80);
    unk80++;
    DisplaySprite(unk80);
    if (modeScreen->enterAnimDone) {
        unk80++;
        UpdateSpriteAnimation(unk80);
        DisplaySprite(unk80);
    };
}

static void MultiplayerModeSelectScreenOnDestroy(Task *t)
{
    struct MultiplayerModeSelectScreen *modeScreen = TASK_DATA(t);
    VramFree(modeScreen->unk80.graphics.dest);
    VramFree(modeScreen->unkB0.graphics.dest);
    VramFree(modeScreen->unkE0.graphics.dest);
    VramFree(modeScreen->subText.graphics.dest);
}
