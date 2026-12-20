#include "global.h"
#include "game/sa2/stage/boss_results_transition.h"
#include "game/sa2/stage/screen_mask.h"
#include "trig.h"
#include "core.h"
#include "sprite.h"
#include "background.h"
#include "task.h"
#include "flags.h"

#include "lib/m4a/m4a.h"

#include "game/sa2/stage/screen_fade.h"
#include "game/sa2/title_screen.h"
#include "game/sa2/ui/boss_rush_menu.h"
#include "game/sa2/ui/boss_rush_run.h"
#include "game/sa2/save.h"

#include "constants/sa2/songs.h"
#include "constants/sa2/tilemaps.h"

#include "platform/port_options.h"
#include "platform/port_bossrush_ui.h"
#if PORT_HAS_OPTIONS
#include <stdio.h>
#endif

// PC port only: the Boss Rush menu (START RUN / RECORD, the run settings and the records). The screens
// themselves are drawn by port_bossrush_ui.c.

struct BossRushMenu {
    Background bgBase;
    Background bgScroll;
    ScreenFade fade;
    u8 cursor; // main page: 0 = START RUN, 1 = RECORD
    u8 view;   // 0 = main page, 1 = run settings, 2 = records
    u8 nextView;
    u8 swapT;  // fade between two views: out for 10 frames, the view changes, in for 10
    u8 sweep;  // frames left of the band sweeping in (as in Time Attack)
    s16 pageT; // frames since the view came in (its intro animation); -1 before the band has swept in
    u8 setCursor; // row of the settings page
    u8 phase;  // 0 = fading in, 1 = shown, 2 = fading out
    u8 launch; // 1 = START was chosen: fade to black, then the run (2: the SONIC.EXE fight)
    u8 fadeT;  // fade-to-black frames before the run starts
};

#define BR_NUM_ITEMS 3
#if PORT_HAS_OPTIONS
#define BR_ITEMS_NOW() (PORT_SONIC_EXE && gPortOptions.dbgSonicExe ? 3 : 2)
#else
#define BR_ITEMS_NOW() 2
#endif
#define BR_SET_ROWS 6 // MODE, PLAYER, CHANCES, RINGS, BACK, START

static void Task_FadeIn(void);
static void Task_Main(void);
static void Task_FadeOutToTitle(void);


// Difficulty settings of the run (read by the Boss Rush when it starts)
u8 gBossRushCharacter = 0; // 0 Sonic, 1 Tails, 2 Knuckles, 3 Amy, 4 Shadow
u8 gBossRushMode = 1;    // 0 EASY, 1 NORMAL, 2 HARD, 3 DEADLY, 4 CUSTOM
u8 gBossRushChances = 1; // 0: 1 life, 1: 3, 2: 5, 3: infinite
u8 gBossRushRings = 0;   // 0: vanilla (rings found in the stages as usual), 1: none at all, 2: start every fight with 20, 3: with 50

#if PORT_HAS_OPTIONS
static const u8 sPresets[4][2] = {
    { 2, 2 }, // EASY: 5 lives, 50 rings
    { 1, 0 }, // NORMAL: 3 lives, rings as in the stages
    { 0, 0 }, // HARD: a single life
    { 0, 1 }, // DEADLY: a single life and no rings at all
};

static void ApplyPreset(int m)
{
    gBossRushMode = m;
    gBossRushChances = sPresets[m][0];
    gBossRushRings = sPresets[m][1];
}

// after touching one of the individual settings: the mode is the preset that matches, or CUSTOM
static void UpdateModeFromSettings(void)
{
    gBossRushMode = 4;
    for (int m = 0; m < 4; m++) {
        if (sPresets[m][0] == gBossRushChances && sPresets[m][1] == gBossRushRings) {
            gBossRushMode = m;
        }
    }
}

static void ChangeSetting(int row, int dir)
{
    switch (row) {
        case 0:
            gBossRushCharacter = (gBossRushCharacter + dir + 5) % 5; // does not change the difficulty
            break;
        case 1: {
            int m = gBossRushMode;
            m = (m + dir + 4) % 4; // CUSTOM is only reached by changing the other rows
            ApplyPreset(m);
        } break;
        case 2:
            gBossRushChances = (gBossRushChances + dir + 4) % 4;
            UpdateModeFromSettings();
            break;
        case 3:
            gBossRushRings = (gBossRushRings + dir + 4) % 4;
            UpdateModeFromSettings();
            break;
    }
}
#endif

// the band of SA2 logos drifts diagonally, one pixel a frame, as in Time Attack
static void ScrollBackground(void)
{
    gBgScrollRegs[1][0] = (gBgScrollRegs[1][0] - 1) & 0xFF;
    gBgScrollRegs[1][1] = (gBgScrollRegs[1][1] + 1) & 0xFF;
}

// the white page left of the band's edge, the edge sweeping down from the top while menu->sweep counts down
static void BandMask(struct BossRushMenu *menu)
{
    gHBlankCopySize = sizeof(winreg_t);
    gHBlankCopyTarget = (void *)REG_ADDR_WIN1H;
    gWinRegs[WINREG_WININ] = 0x3300; // the band and the page both take the screen fade
    gWinRegs[WINREG_WINOUT] = 0x31;
    gFlags |= FLAGS_EXECUTE_HBLANK_COPY;
    InitHBlankBgOffsets(DISPLAY_WIDTH);
    ScreenMask_Right_OriginBottom(Q(100), menu->sweep * DEG_TO_SIN(7.03125) + DEG_TO_SIN(246.09375));
}

static void ShowView(struct BossRushMenu *menu, u8 view)
{
    menu->nextView = view;
    menu->swapT = 1;
}

static void DrawLabel(struct BossRushMenu *menu)
{
#if PORT_HAS_OPTIONS
    // the screens are drawn into the game picture (port_bossrush_ui.c). The game's own fade (opening, leaving)
    // darkens them with the backgrounds; starting a run and changing pages fade to black over everything.
    {
        int p = 0;
        if (menu->launch) {
            p = menu->fadeT * 255 / 30;
        } else if (menu->swapT) {
            p = (menu->swapT <= 10 ? menu->swapT : 20 - menu->swapT) * 255 / 10;
        }
        Port_MenuFade(p);
    }
    gPortWideScreen = 1;
    if (menu->view == 2) {
        int cs[10], chr[10], md[10], n = Port_BossRushLeaderboard(cs, chr, md);
        Port_BrRecords(n, cs, chr, menu->pageT);
    } else if (menu->view == 1) {
        Port_BrSetup(menu->setCursor, gBossRushCharacter, gBossRushMode, gBossRushChances, gBossRushRings, menu->pageT);
    } else {
        Port_BrMain(menu->cursor, BR_ITEMS_NOW(), Port_BossRushBest(), menu->pageT);
    }
#endif
}

// The band's palette row in Boss Rush red: Time Attack's green band with red and green swapped, blue 85 % of the red
static void TintBandRed(void)
{
    int i;
    for (i = 0; i < 16; i++) {
        u16 *p = (u16 *)&GET_PALETTE_COLOR_BG(4, i);
        u16 c = *p;
        int r = c & 31, b = (c >> 10) & 31;
        int v = (r * 255 / 31) * 85 / 100, k, best = 0;
        // blue: the 5-bit level nearest to 85 % of the red (as an 8-bit value, ties to the darker one)
        for (k = 1; k < 32; k++)
            if (ABS(k * 255 / 31 - v) < ABS(best * 255 / 31 - v))
                best = k;
        *p = b | (r << 5) | (best << 10);
    }
    gFlags |= FLAGS_UPDATE_BACKGROUND_PALETTES;
}

void CreateBossRushMenu(void)
{
    Task *t;
    struct BossRushMenu *menu;
    ScreenFade *fade;
    Background *background;

    gDispCnt = 0;
    gDispCnt |= 0x1341;

    gBgCntRegs[1] = 0x160C;
    gBgCntRegs[0] = 0x1401;

    gBgScrollRegs[0][0] = 0;
    gBgScrollRegs[0][1] = 0;
    gBgScrollRegs[1][0] = 0;
    gBgScrollRegs[1][1] = 0;

    t = TaskCreate(Task_FadeIn, sizeof(struct BossRushMenu), 0x2000, 0, NULL);
    menu = TASK_DATA(t);

    menu->cursor = 0;
    menu->phase = 0;
    menu->view = 0;
    menu->nextView = 0;
    menu->swapT = 0;
    menu->sweep = 0;
    menu->pageT = -1;
    menu->setCursor = 0;
    menu->launch = 0;
    menu->fadeT = 0;
    fade = &menu->fade;
    fade->window = 1;
    fade->brightness = Q_8_8(0);
    fade->flags = 2;
    fade->speed = Q_8_8(1);
    fade->bldCnt = 0x3FFF;
    fade->bldAlpha = 0;
    UpdateScreenFade(fade);

    background = &menu->bgBase;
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

    background = &menu->bgScroll;
    background->graphics.dest = (void *)BG_SCREEN_ADDR(24);
    background->graphics.anim = 0;
    background->layoutVram = (void *)BG_SCREEN_ADDR(22);
    background->unk18 = 0;
    background->unk1A = 0;
    background->tilemapId = TM_CHARACTER_SELECT_BACKGROUND_1; // scrolling menu background
    background->unk1E = 0;
    background->unk20 = 0;
    background->unk22 = 0;
    background->unk24 = 0;
    background->targetTilesX = 0x20;
    background->targetTilesY = 0x20;
    background->paletteOffset = 0;
    background->flags = BACKGROUND_FLAGS_BG_ID(1) | BACKGROUND_DISABLE_PALETTE_UPDATE;
    DrawBackground(background);
    {
        extern const ColorRaw Palette_character_select_background_1[];
        DmaCopy16(3, &Palette_character_select_background_1[4 * 16], &GET_PALETTE_COLOR_BG(4, 0), 16 * sizeof(ColorRaw));
    }
    TintBandRed();

    m4aSongNumStart(MUS_7_BOSS); // zone 7 boss theme (alternatives: MUS_BOSS, MUS_BOSS_PINCH, MUS_FINAL_BOSS)
}

static void Task_FadeIn(void)
{
    struct BossRushMenu *menu = TASK_DATA(gCurTask);
    ScrollBackground();
    DrawLabel(menu);
    if (UpdateScreenFade(&menu->fade) == SCREEN_FADE_COMPLETE) {
        menu->phase = 1;
        menu->sweep = 15;
        gCurTask->main = Task_Main;
    }
}

static void Task_Main(void)
{
    struct BossRushMenu *menu = TASK_DATA(gCurTask);
    ScreenFade *fade;

    ScrollBackground();
    BandMask(menu);
    DrawLabel(menu);

    if (menu->launch) {
        if (++menu->fadeT >= 30) {
            gFlags &= ~FLAGS_EXECUTE_HBLANK_COPY;
            if (menu->launch == 2)
                BossRushStartExe();
            else
                BossRushStart();
        }
        return;
    }

    // the band sweeps in first (A skips it), then the page comes in
    if (menu->sweep > 0) {
        if (gPressedKeys & A_BUTTON)
            menu->sweep = 0;
        else
            menu->sweep--;
        if (menu->sweep == 0)
            menu->pageT = 0;
        return;
    }
    if (menu->pageT < 1000)
        menu->pageT++;
    if (menu->swapT) {
        if (++menu->swapT == 11) {
            menu->view = menu->nextView;
            menu->pageT = 0;
        }
        if (menu->swapT > 20)
            menu->swapT = 0;
        return;
    }

    if (menu->view == 2) {
        if (gPressedKeys & (A_BUTTON | B_BUTTON)) {
            m4aSongNumStart(SE_RETURN);
            ShowView(menu, 0);
        }
        return;
    }

#if PORT_HAS_OPTIONS
    if (menu->view == 1) {
        // difficulty settings: UP/DOWN pick a row, LEFT/RIGHT (or A) change it, B or BACK returns, START begins
        if (gPressedKeys & DPAD_UP) {
            menu->setCursor = (menu->setCursor + BR_SET_ROWS - 1) % BR_SET_ROWS;
            m4aSongNumStart(SE_MENU_CURSOR_MOVE);
        } else if (gPressedKeys & DPAD_DOWN) {
            menu->setCursor = (menu->setCursor + 1) % BR_SET_ROWS;
            m4aSongNumStart(SE_MENU_CURSOR_MOVE);
        } else if ((gPressedKeys & (DPAD_LEFT | DPAD_RIGHT | A_BUTTON)) && menu->setCursor < 4) {
            ChangeSetting(menu->setCursor, (gPressedKeys & DPAD_LEFT) ? -1 : 1);
            m4aSongNumStart(SE_MENU_CURSOR_MOVE);
        } else if (((gPressedKeys & A_BUTTON) && menu->setCursor == 4) || (gPressedKeys & B_BUTTON)) {
            m4aSongNumStart(SE_RETURN);
            ShowView(menu, 0);
        } else if ((gPressedKeys & A_BUTTON) && menu->setCursor == 5) {
            // START: fade to black, then the run
            m4aSongNumStart(SE_SELECT);
            menu->launch = 1;
            menu->fadeT = 0;
        }
        return;
    }
#endif

    if (gPressedKeys & (DPAD_UP | DPAD_DOWN)) {
        if (gPressedKeys & DPAD_UP) {
            menu->cursor = (menu->cursor + BR_ITEMS_NOW() - 1) % BR_ITEMS_NOW();
        } else {
            menu->cursor = (menu->cursor + 1) % BR_ITEMS_NOW();
        }
        m4aSongNumStart(SE_MENU_CURSOR_MOVE);
    } else if (gPressedKeys & A_BUTTON) {
        m4aSongNumStart(SE_SELECT);
#if PORT_HAS_OPTIONS
        if (menu->cursor == 0) {
            menu->setCursor = 0;
            ShowView(menu, 1);
        }
#endif
        if (menu->cursor == 1) {
            ShowView(menu, 2);
        }
#if PORT_HAS_OPTIONS
        if (menu->cursor == 2) {
            // easter egg: straight into the SONIC.EXE fight
            menu->launch = 2;
            menu->fadeT = 0;
            m4aMPlayAllStop();
        }
#endif
    }

    if (gPressedKeys & B_BUTTON) {
        fade = &menu->fade;
        fade->window = 1;
        fade->brightness = Q_8_8(0);
        fade->flags = 1;
        fade->speed = 0x100;
        fade->bldCnt = 0x3FFF;
        fade->bldAlpha = 0;
        m4aSongNumStart(SE_RETURN);
        menu->phase = 2;
        gCurTask->main = Task_FadeOutToTitle;
    }
}

static void Task_FadeOutToTitle(void)
{
    struct BossRushMenu *menu = TASK_DATA(gCurTask);

    DrawLabel(menu);
    if (UpdateScreenFade(&menu->fade) == SCREEN_FADE_COMPLETE) {
        gFlags &= ~FLAGS_EXECUTE_HBLANK_COPY;
        CreateTitleScreenAtSinglePlayerMenu();
        TaskDestroy(gCurTask);
        return;
    }
    BandMask(menu); // after the fade, which sets the window to the whole screen
    ScrollBackground();
}
