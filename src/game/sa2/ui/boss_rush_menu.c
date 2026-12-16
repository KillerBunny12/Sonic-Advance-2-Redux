#include "global.h"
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
#if PORT_HAS_OPTIONS
#include <stdio.h>
#endif

// PC port only: the Boss Rush menu (START RUN / RECORD), over the scrolling menu background in red.

struct BossRushMenu {
    Background bgBase;
    Background bgScroll;
    ScreenFade fade;
    u8 cursor; // main page: 0 = START RUN, 1 = RECORD; settings page: row
    u8 rec;    // 1 = the records (top 10) screen is open
    u8 recT;   // frames since it opened
    u16 anim;  // frame counter for the decorations
    u8 page;   // 0 = main, 1 = difficulty settings (target page of the slide)
    u8 trans;  // slide progress 0..BR_TRANS (0 = main page, BR_TRANS = settings page)
    u8 setCursor; // row of the settings page
    s16 threat; // threat meter as currently shown (tenths of a percent), eases towards the real value
    u8 phase;  // 0 = fading in, 1 = shown, 2 = fading out
    s8 tapeDir; // test animation: 1 = tapes coming in, 0 = idle/held, -1 = leaving
    s16 tape;  // test animation frame
    s16 door;  // closing-door frame
    u8 launch; // 1 = the tapes lead into the run
    u8 fadeT;  // fade-to-black frames before the run starts
};

#define BR_NUM_ITEMS 3
#if PORT_HAS_OPTIONS
#define BR_ITEMS_NOW() (PORT_SONIC_EXE && gPortOptions.dbgSonicExe ? 3 : 2)
#else
#define BR_ITEMS_NOW() 2
#endif
#define BR_SET_ROWS 6 // MODE, PLAYER, CHANCES, RINGS, BACK, START
#define BR_TRANS 14   // frames of the page slide
#define BR_TAPE_FRAMES 84
#define BR_DOOR_FRAMES 75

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
static const char *const sModeNames[5] = { "EASY", "NORMAL", "HARD", "DEADLY", "CUSTOM" };
static const char *const sChanceNames[4] = { "1", "3", "5", "INFINITE" };
static const char *const sRingNames[4] = { "VANILLA", "NONE", "20", "50" };
static const char *const sSetLabels[5] = { "CHARACTER", "MODE", "CHANCES", "RINGS", "BACK" };
static const char *const sPlayerNames[5] = { "SONIC", "TAILS", "KNUCKLES", "AMY", "SHADOW" };

// How dangerous the chosen settings are, 0..100 (used by the threat meter)
static int ThreatLevel(void)
{
    static const u8 sChancePts[4] = { 50, 28, 10, 0 }; // 1, 3, 5, infinite
    static const u8 sRingPts[4] = { 25, 50, 12, 0 };   // vanilla, none, 20, 50
    return sChancePts[gBossRushChances] + sRingPts[gBossRushRings];
}

static const char *ThreatName(int lv)
{
    return lv < 20 ? "LOW" : (lv < 50 ? "MODERATE" : (lv < 80 ? "HIGH" : "EXTREME"));
}

// true for names of 8 or more letters
static int StrLen8(const char *s)
{
    int n = 0;
    while (s[n] != 0 && n < 8) {
        n++;
    }
    return n >= 8;
}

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

static void ScrollBackground(void)
{
    // slow drift: one pixel every four frames
    static u8 sTick = 0;
    if ((++sTick & 3) == 0) {
        gBgScrollRegs[1][0] = (gBgScrollRegs[1][0] - 1) & 0xFF;
        gBgScrollRegs[1][1] = (gBgScrollRegs[1][1] + 1) & 0xFF;
    }
}

static void DrawLabel(struct BossRushMenu *menu)
{
#if PORT_HAS_OPTIONS
    static const char *const sItems[BR_NUM_ITEMS] = { "START RUN", "RECORD", "SONIC.EXE" };
    // Eggman slides in from the right and then floats gently up and down
    static const s8 sBob[16] = { 0, 0, 1, 1, 1, 1, 0, 0, 0, 0, -1, -1, -1, -1, 0, 0 };
    static const s8 sFloat[16] = { 0, -1, -1, -2, -2, -2, -1, -1, 0, 1, 1, 2, 2, 2, 1, 1 };
    char best[32];
    int i, t = Port_BossRushBest();
    int W = Port_MenuViewW(), H = Port_MenuViewH();
    int S = H * 100 / 160; // 150 on the wide picture, 100 on the native one
    int te, tp = menu->trans * 100 / BR_TRANS;
    int evil, xMain, xSet, egScale, egX, egY, btnW = 108 * S / 100, btnH = 26 * S / 100;
    int btnX = W - btnW - 10 * S / 100, btnY = H - 6 * S / 100 - btnH - 8 * S / 100;
    int slide = (90 - menu->anim * 4) * S / 100;
    if (slide < 0) {
        slide = 0;
    }
    te = 100 - (100 - tp) * (100 - tp) / 100; // ease-out
    xMain = -te * (W * 70 / 100) / 100;
    xSet = -(100 - te) * (W * 90 / 100) / 100;

    menu->anim++;
    Port_BossRushDeco(menu->anim);
    // the SDL-layer pictures and text follow the screen fade
    {
        int p = menu->fade.brightness * 255 / (SCREEN_FADE_BLEND_MAX * 256);
        if (p < 0) {
            p = 0;
        }
        if (p > 255) {
            p = 255;
        }
        Port_MenuFade(menu->phase == 0 ? 255 - p : (menu->phase == 2 ? p : 0));
    }
    if (menu->tape > 0) {
        Port_BossRushTapes(menu->tape, menu->door);
    }
    Port_MenuImageAt(PORT_IMAGE_BOSSRUSH_LOGO, 10 * S / 100, 8 * S / 100, S * 78 / 100);

    // the threat meter fills and empties smoothly; the same value drives Eggman's mood
    if (menu->trans > 0) {
        int target = ThreatLevel() * 10, diff = target - menu->threat, step = diff / 7;
        if (step == 0 && diff != 0) {
            step = diff > 0 ? 1 : -1;
        }
        menu->threat += step;
    }
    evil = menu->trans > 0 ? (menu->threat / 10) * te / 100 : 0;

    // Eggman sits on top of the record box (main page) or of the START button (settings page)
    {
        int sc0 = 62, sc1 = 44;
        int boxW = 108 * S / 100, boxH = 21 * S / 100, boxX = W - boxW - 10 * S / 100, boxY = H - 6 * S / 100 - boxH - 8 * S / 100;
        int bob = sBob[(menu->anim / 10) & 15];
        int dx = 0;
        if (evil >= 20) {
            // the higher the threat, the harder and faster he laughs: bigger, quicker bounces and, past 50, a shake
            static const s8 sLaugh[8] = { 0, -1, -2, -1, 0, -1, -1, 0 };
            int speed = evil >= 80 ? 3 : (evil >= 50 ? 4 : 6), amp = evil >= 80 ? 2 : 1;
            bob = sLaugh[(menu->anim / speed) & 7] * amp * S / 100;
            if (evil >= 80) {
                dx = (((menu->anim / 2) & 1) ? 1 : -1) * S / 100; // just a slight tremble
            }
        }
        int x0 = boxX + boxW / 2 + slide + dx, y0 = boxY + 3 * S / 100 - 47 * sc0 / 100 * S / 100 + bob;
        int x1 = btnX + btnW / 2 + dx, y1 = btnY + 3 * S / 100 - 47 * sc1 / 100 * S / 100 + bob;
        egScale = sc0 + (sc1 - sc0) * te / 100;
        egX = x0 + (x1 - x0) * te / 100;
        egY = y0 + (y1 - y0) * te / 100;
        Port_MenuImage(PORT_IMAGE_EGGMAN, egX, egY, egScale * S / 100);
        Port_MenuEggEvil(evil, menu->anim);
        // "HA HA" bubbles rising from his head: more of them, and quicker, as the threat grows
        {
            int count = evil >= 80 ? 3 : (evil >= 50 ? 2 : (evil >= 20 ? 1 : 0));
            int len = evil >= 80 ? 26 : (evil >= 50 ? 34 : 46);
            int headY = egY - 47 * egScale / 100 * S / 100;
            for (i = 0; i < 3; i++) {
                int ph = (menu->anim + i * len / 3) % len, prog = ph * 100 / len;
                int side = (i == 1) ? 1 : -1;
                if (i < count && prog < 85 && menu->trans == BR_TRANS) {
                    int bx = egX + (side * (18 + i * 6) + (i == 2 ? 30 : 0)) * S / 100;
                    int by = headY + (4 - prog * 32 / 100) * S / 100;
                    Port_MenuTextEx(24 + i, bx, by, (evil >= 80 && i == 0) ? "HAHA!" : ((i & 1) ? "HA" : "HA!"), evil >= 50, S * (55 + evil / 3) / 100, PORT_ALIGN_CENTER, PORT_FONT_LABEL);
                }
            }
        }
    }

    if (menu->trans < BR_TRANS && !menu->rec) {
        for (i = 0; i < BR_ITEMS_NOW(); i++) {
            // the selected item floats a little
            int bob = (menu->cursor == i) ? sFloat[(menu->anim / 4) & 15] : 0;
            Port_MenuTextEx(i, 10 * S / 100 + xMain, (84 + i * 22 + bob) * S / 100, sItems[i], menu->cursor == i, S, PORT_ALIGN_LEFT, PORT_FONT_MENU);
        }
    }
    if (menu->trans > 0) {
        const char *vals[4];
        int pillW = 56 * S / 100, rowW = 150 * S / 100, rowH = 15 * S / 100;
        vals[0] = sPlayerNames[gBossRushCharacter];
        vals[1] = sModeNames[gBossRushMode];
        vals[2] = sChanceNames[gBossRushChances];
        vals[3] = sRingNames[gBossRushRings];
        for (i = 0; i < 5; i++) {
            int sel = menu->setCursor == i && menu->trans == BR_TRANS;
            int y0 = (i < 4 ? 58 + i * 19 : 137) * S / 100;
            int h = (i < 4) ? rowH : 14 * S / 100;
            int w = (i < 4) ? rowW : 70 * S / 100;
            int x0 = 8 * S / 100 + xSet;
            Port_BossRushPlate(i, x0, y0, w, h, sel, i < 4 ? pillW : 0);
            Port_MenuTextEx(12 + i, x0 + 10 * S / 100, y0 + h / 2, sSetLabels[i], sel, S * (i == 0 ? 60 : 70) / 100, PORT_ALIGN_LEFT, PORT_FONT_MENU); // the long CHARACTER is set smaller
            if (i < 4) {
                Port_MenuTextEx(17 + i, x0 + w - w * 8 / 100 - pillW / 2, y0 + h / 2, vals[i], sel, S * (StrLen8(vals[i]) ? 58 : 70) / 100, PORT_ALIGN_CENTER, PORT_FONT_LABEL); // long names are set a bit smaller
            }
        }
        {
            // threat meter in the top right corner, sliding in from the right
            int tw = 124 * S / 100, th = 48 * S / 100;
            int tx = W - tw - 10 * S / 100 + (100 - te) * (tw + 20 * S / 100) / 100, ty = 6 * S / 100;
            int lv = menu->threat / 10;
            Port_BossRushThreat(tx, ty, tw, th, menu->threat, menu->anim);
            Port_MenuTextEx(22, tx + 46 * tw / 124, ty + th * 12 / 48, "THREAT LEVEL", 0, S * 52 / 100, PORT_ALIGN_LEFT, PORT_FONT_LABEL);
            Port_MenuTextEx(23, tx + 46 * tw / 124, ty + th * 23 / 48, ThreatName(lv), lv >= 50, S * 70 / 100, PORT_ALIGN_LEFT, PORT_FONT_LABEL);
        }
        {
            int sel = menu->setCursor == 5 && menu->trans == BR_TRANS;
            int yo = (100 - te) * 70 * S / 100 / 100;
            Port_BossRushButton(btnX, btnY + yo, btnW, btnH, sel, menu->anim);
            Port_MenuTextEx(21, btnX + btnW / 2, btnY + yo + btnH / 2, "START", sel, S, PORT_ALIGN_CENTER, PORT_FONT_MENU);
        }
    }

    // best total time: record box at the bottom right (main page), "BEST" on the yellow plate, the time on the dark part
    if (menu->trans < BR_TRANS && !menu->rec) {
        int pw = 108 * S / 100, ph = 21 * S / 100;
        int bandH = 6 * S / 100;
        int px = W - pw - 10 * S / 100, py = H - bandH - ph - 8 * S / 100 + te * (60 * S / 100) / 100;
        int plate = 36 * S / 100;
        Port_BossRushPanel(px, py, pw, ph, plate);
        if (t > 0) {
            int total = t / 100, cs = t % 100;
            snprintf(best, sizeof(best), "%02d:%02d.%02d", total / 60, total % 60, cs);
        } else {
            snprintf(best, sizeof(best), "--:--.--");
        }
        Port_MenuTextEx(9, px + 6 * S / 100, py + ph / 2, "BEST", PORT_SEL_DARK, S * 8 / 10, PORT_ALIGN_LEFT, PORT_FONT_LABEL);
        Port_MenuTextEx(10, px + pw - 7 * S / 100, py + ph / 2, best, 0, S * 64 / 100, PORT_ALIGN_RIGHT, PORT_FONT_LABEL);
    }
    if (menu->rec) {
        // top 10 times
        int cs[10], chr[10], md[10], n = Port_BossRushLeaderboard(cs, chr, md);
        int px = W * 34 / 100, py = 8 * S / 100, pw = W - px - 10 * S / 100, ph = H - py - 8 * S / 100;
        int rowTop = py + 36 * S / 100, rowH = (ph - 44 * S / 100) / 10;
        char left[32], right[40], rank[8];
        Port_BossRushButton(px, py, pw, ph, 0, menu->anim);
        Port_MenuTextEx(0, px + pw / 2, py + 17 * S / 100, "BEST TIMES", 0, S * 9 / 10, PORT_ALIGN_CENTER, PORT_FONT_LABEL);
        for (i = 0; i < 10; i++) {
            int y = rowTop + i * rowH + rowH / 2;
            if (i < n) {
                int total = cs[i] / 100;
                snprintf(left, sizeof(left), "%02d:%02d.%02d", total / 60, total % 60, cs[i] % 100);
                snprintf(right, sizeof(right), "%s  %s", sPlayerNames[chr[i] > 4 ? 0 : chr[i]], sModeNames[md[i] > 4 ? 1 : md[i]]);
            } else {
                snprintf(left, sizeof(left), "--:--.--");
                right[0] = 0;
            }
            snprintf(rank, sizeof(rank), "%d.", i + 1);
            Port_MenuTextEx(28 + i, px + 34 * S / 100, y, rank, i == 0 && n > 0, S * 62 / 100, PORT_ALIGN_RIGHT, PORT_FONT_LABEL);
            Port_MenuTextEx(1 + i, px + 42 * S / 100, y, left, i == 0 && n > 0, S * 62 / 100, PORT_ALIGN_LEFT, PORT_FONT_LABEL);
            Port_MenuTextEx(11 + i, px + pw - 12 * S / 100, y, right, 0, S * 52 / 100, PORT_ALIGN_RIGHT, PORT_FONT_LABEL);
        }
        if (menu->recT > 6 && (menu->anim / 20) % 2 == 0) {
            Port_MenuTextEx(21, 10 * S / 100, H - 16 * S / 100, "B  BACK", 0, S * 6 / 10, PORT_ALIGN_LEFT, PORT_FONT_LABEL);
        }
    }
#endif
}

// Turns every colour of the background palettes into a shade of red.
static void TintBackgroundsRed(void)
{
    int row, i;
    for (row = 0; row < 16; row++) {
        for (i = 0; i < 16; i++) {
            u16 *p = (u16 *)&GET_PALETTE_COLOR_BG(row, i);
            u16 c = *p;
            u16 r = c & 31, g = (c >> 5) & 31, b = (c >> 10) & 31;
            u16 lum = (r * 3 + g * 6 + b) / 10;
            if (c == 0) {
                continue;
            }
            lum = 6 + lum / 2; // dark red with soft contrast
            *p = lum | ((lum >> 3) << 5) | ((lum >> 3) << 10);
        }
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
    menu->anim = 0;
    menu->phase = 0;
    menu->page = 0;
    menu->trans = 0;
    menu->setCursor = 0;
    menu->threat = 0;
    menu->tapeDir = 0;
    menu->launch = 0;
    menu->fadeT = 0;
    menu->tape = 0;
    menu->door = 0;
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
    TintBackgroundsRed();

    m4aSongNumStart(MUS_7_BOSS); // zone 7 boss theme (alternatives: MUS_BOSS, MUS_BOSS_PINCH, MUS_FINAL_BOSS)
}

static void Task_FadeIn(void)
{
    struct BossRushMenu *menu = TASK_DATA(gCurTask);
    ScrollBackground();
    DrawLabel(menu);
    if (UpdateScreenFade(&menu->fade) == SCREEN_FADE_COMPLETE) {
        menu->phase = 1;
        gCurTask->main = Task_Main;
    }
}

static void Task_Main(void)
{
    struct BossRushMenu *menu = TASK_DATA(gCurTask);
    ScreenFade *fade;

    ScrollBackground();
    DrawLabel(menu);

    // TEST: danger tapes fly in and cover the screen; any button sends them back out
    if (menu->tapeDir == 1) {
#if PORT_HAS_OPTIONS
        // a stretch/slap sound for every tape that starts to fly in, each with a slightly different pitch
        // (only every third one, otherwise it turns into a wall of paper noise)
        if (((menu->tape / 3) % 3) == 0) {
            for (int n = Port_BossRushTapeStarts(menu->tape + 1); n > 0; n--) {
                Port_PlaySfx(1, 85 + ((menu->tape * 37 + n * 11) % 36), 38);
            }
        }
#endif
        if (++menu->tape >= BR_TAPE_FRAMES) {
            menu->tape = BR_TAPE_FRAMES;
            menu->tapeDir = 2;
#if PORT_HAS_OPTIONS
            Port_PlayDoorSfx();
#endif
        }
        return;
    }
    if (menu->tapeDir == 2) {
        if (++menu->door >= BR_DOOR_FRAMES) {
            menu->door = BR_DOOR_FRAMES;
            menu->tapeDir = menu->launch ? 3 : 0;
            menu->fadeT = 0;
        }
        return;
    }
    if (menu->tapeDir == 3) {
#if PORT_HAS_OPTIONS
        Port_MenuFade(menu->fadeT * 255 / 30);
#endif
        if (++menu->fadeT >= 30) {
            if (menu->launch == 2)
                BossRushStartExe();
            else
                BossRushStart();
        }
        return;
    }
    if (menu->tapeDir == -2) {
        if (--menu->door <= 0) {
            menu->door = 0;
            menu->tapeDir = -1;
        }
        return;
    }
    if (menu->tapeDir < 0) {
        if (--menu->tape <= 0) {
            menu->tape = 0;
            menu->tapeDir = 0;
        }
        return;
    }
    if (menu->tape > 0) {
        if (gPressedKeys & (A_BUTTON | B_BUTTON)) {
            menu->tapeDir = menu->door > 0 ? -2 : -1;
            m4aSongNumStart(SE_RETURN);
        }
        return;
    }

    if (menu->rec) {
        if (menu->recT < 255) {
            menu->recT++;
        }
        if (menu->recT > 6 && (gPressedKeys & (A_BUTTON | B_BUTTON))) {
            menu->rec = 0;
            m4aSongNumStart(SE_RETURN);
        }
        return;
    }

#if PORT_HAS_OPTIONS
    // slide between the main page and the difficulty settings
    if (menu->page == 1 && menu->trans < BR_TRANS) {
        menu->trans++;
        return;
    }
    if (menu->page == 0 && menu->trans > 0) {
        menu->trans--;
        return;
    }
    if (menu->page == 1) {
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
            menu->page = 0;
            m4aSongNumStart(SE_RETURN);
        } else if ((gPressedKeys & A_BUTTON) && menu->setCursor == 5) {
            // START: danger tapes, door, fade to black, then the run
            m4aSongNumStart(SE_SELECT);
            menu->launch = 1;
            menu->tapeDir = 1;
            menu->tape = 1;
            Port_PlaySfx(1, 100, 38);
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
            menu->page = 1;
            menu->setCursor = 0;
            menu->threat = 0;
        }
#endif
        if (menu->cursor == 1) {
            menu->rec = 1;
            menu->recT = 0;
        }
#if PORT_HAS_OPTIONS
        if (menu->cursor == 2) {
            // easter egg: straight into the SONIC.EXE fight
            menu->launch = 2;
            menu->tapeDir = 3;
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
    ScrollBackground();
}
