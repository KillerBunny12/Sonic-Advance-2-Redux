#ifndef GUARD_PLATFORM_PORT_OPTIONS_H
#define GUARD_PLATFORM_PORT_OPTIONS_H

#include "global.h"

// Options menu / extra settings for the PC (SDL) ports.
// Everything in here is compiled out for GBA, PSP and PS2 builds.
#if (PLATFORM_SDL) && !defined(__PSP__)
#define PORT_HAS_OPTIONS 1
#else
#define PORT_HAS_OPTIONS 0
#endif

// The SONIC.EXE fight (the Boss Rush easter egg). 0: locked out completely, with no Boss Rush
// button, no debug option and no way to start it
#define PORT_SONIC_EXE 0

#if PORT_HAS_OPTIONS

#define PORT_ASPECT_WIDE    0 // 16:9, the native widescreen image
#define PORT_ASPECT_4_3     1 // crops the sides
#define PORT_ASPECT_3_2     2 // crops the sides (original GBA ratio)
#define PORT_ASPECT_STRETCH 3 // fills the whole window

#define PORT_SCALING_PIXEL  0 // nearest neighbour
#define PORT_SCALING_SMOOTH 1 // bilinear
#define PORT_SCALING_SHARP  2 // nearest up to a big intermediate size, then bilinear

#define PORT_COLOR_ORIGINAL 0
#define PORT_COLOR_GBA_LCD  1
#define PORT_COLOR_VIVID    2
#define PORT_COLOR_GRAY     3

#define PORT_BRIGHTNESS_DEFAULT 4 // 0..8 => 60%..140%

struct PortOptions {
    // display
    u8 fullscreen;
    u8 windowScale; // 1..6
    u8 aspect;
    u8 scaling;
    u8 integerScale;
    u8 vsync;
    u8 showFps;
    u8 menuFit; // 0 = show every screen widescreen as is, 1 = 3:2 + soft fill, 2 = 3:2 + black bars

    // picture
    u8 scanlines; // 0..3
    u8 lcdGrid;
    u8 colorMode;
    u8 brightness;

    // sound
    u8 volume; // 0..15 (index into the volume table, 10 = 100%)
    u8 musicVol; // 0..10 = 0%..100%
    u8 sfxVol;   // 0..10 = 0%..100%
    u8 muteUnfocused; // silent while the window has no focus

    // gameplay (Sonic Advance 2 only)
    u8 dropDash;
    u8 dropDashPower; // 0..2
    u8 boost;
    u8 boostPower; // 0..2
    u8 airBoost;
    u8 stomp;
    u8 peelOut;
    u8 spRings; // special rings needed for the special stage, 1..7
    u8 keepOnDeath; // keep rings + boost gauge after losing a life
    u8 rumble;      // controller rumble: 0 off, 1 light, 2 normal, 3 strong
    u8 menuButton;  // gamepad button that opens this menu: 0 guide, 1 select, 2 select + start

    // HUD
    u8 hudGauge;     // boost gauge visible
    u8 speedo;       // 0 off, 1 number, 2 number + bar
    u8 speedoUnits;  // 0 km/h, 1 mph, 2 px/s
    u8 speedoSide;   // 0 = bottom right, 1 = bottom left

    // debug
    u8 dbgSpeed;  // index into the game speed table (3 = 100%)
    u8 dbgGod;    // no damage
    u8 dbgBossKill; // F5 kills the current boss
    u8 dbgRings;  // rings never run out
    u8 dbgLives;  // lives never run out
    u8 dbgInfo;   // 0 off, 1 position + speed overlay
    u8 dbgSonicExe; // 1 = the SONIC.EXE easter egg entry is shown (off by default) in the Boss Rush menu
};

extern struct PortOptions gPortOptions;

// Set by screens that are already drawn for the widescreen view (title screen).
extern u8 gPortWideScreen;
extern s16 gPortSprShiftX, gPortSprShiftY; // set per frame by a screen that is re-centred in the wide view
extern s16 gPortSprNowX, gPortSprNowY;
extern u8 gPortOverFade;
extern u8 gPortStageIntroActive;
bool8 Port_PlayingShadow(void); // Shadow is played as a Sonic clone, with his own progress
extern s16 gPortTA53ShiftX, gPortTA53ShiftY; // True Area 53: the fight was laid out for 240x160, so it is drawn in the middle of the wide view
extern u8 gPortFullWideMap; // bit per BG: its 512-wide map really holds 64 columns
extern s16 gPortCharInfo;
extern u8 gPortCharLocked;
extern u8 gPortCourseFix;
extern int gPortBlank; // frames to show black while a screen finishes loading
extern u8 gPortZoneInfo;

// Set every frame by menu screens that already look right in widescreen (but keep the
// normal GBA map layout, unlike the title screen).
extern u8 gPortWideReady;

// Set every frame by screens made for the 240x160 GBA screen that can run while another
// (widescreen) screen is still alive: forces the native 3:2 crop.
extern u8 gPortForceNative;
int Port_VolumeQ8(void);
int Port_ChannelVolQ8(int isMusic); // per channel music / sfx volume, Q8

// Opens the in-game settings menu (pauses the game while it is open).
// Boost gauge state (written by the player code, drawn by Port_DrawUI)
extern s16 gPortBoostGauge; // 0..100
extern u8 gPortBoostShow;
extern u8 gPortBoostActive;
extern s16 gPortBoostX, gPortBoostY; // player position on screen (pixels)
extern u8 gPortBoostFaceLeft;
extern s16 gPortSpeed; // speed in 1/256 px per frame
extern s16 gPortPeelCharge;
extern s32 gPortPosX, gPortPosY; // player world position in pixels (debug overlay)
extern s16 gPortSpdX, gPortSpdY; // player speed in 1/256 px per frame (debug overlay)
extern int gPortRumbleCount, gPortRumbleLow, gPortRumbleHigh, gPortRumbleMs, gPortRumbleOk; // last rumble request (debug overlay)
int Port_RumbleAvailable(void);
void Port_Rumble(int low, int high, int ms); // strengths 0..100, duration in ms
double Port_GameSpeed(void);     // game speed multiplier chosen in the debug page
struct Task_;
void Port_CutSceneBegin(struct Task_ *t); // call right after creating a cutscene task: the picture is shown as native 3:2 until it ends
extern u8 gPortStageUi; // set every frame by the stage UI task (so the PC HUD appears together with the game HUD)
extern u8 gPortHudLive; // set every frame by the player while a single-player stage runs
extern u8 gPortBoostRot; // ground angle, 256 = full turn

extern int gPortMirrorBgs;
extern int gPortImgBgs;
void Port_OpenOptionsMenu(void);
void Port_OptionsEnterTab(int dir);
void Port_OptionsTabs(void);
// the OPTIONS screen's own page: cursor, what is shown, the player name as the game stores it
void Port_OptionsVanilla(int cursorItem, int soundTest, int level, int timeLimitOff, const u16 *name);
void Port_OptionsCompose(u16 *frame); // draws the OPTIONS screen into the game picture
int Port_TabIsOpen(void);
int Port_OptionsVanillaOffset(void); // x offset of the vanilla rows while the tab slides in or out
int Port_OptionsVanillaOut(void);

// Called every frame by the game's Options screen to draw the extra "PC SETTINGS" row
// (game coordinates, 426x240 view).
void Port_OptionsRow(int x, int y, int selected);

// The OPTIONS screen's own rows are widened to the width of the PC rows: the value boxes move by this much
// and the SDL layer draws the rest of every bar.
#define PORT_OPTIONS_ROW_DX 146
void Port_OptionsBar(int idx, int x, int y, int selected, int boxX);

// Draws a line of text in the style of the game's labels on the SDL layer. slot 0..3, (x, y) is the centre of the text in
// game coordinates (426x240, or the 240x160 picture on native screens); scale100 = 100 for 9 px tall letters.
// Call every frame the text should stay visible.
void Port_MenuText(int slot, int x, int y, const char *text, int selected, int scale100);
#define PORT_ALIGN_CENTER 0
#define PORT_ALIGN_LEFT   1
#define PORT_ALIGN_RIGHT  2
#define PORT_SEL_DARK     2 // for Port_MenuTextEx: dark lettering without shadow (used on the yellow plate)
#define PORT_FONT_MENU    0 // the title-menu lettering (letters only)
#define PORT_FONT_LABEL   1 // the game's option-label lettering (letters, digits, : . -)
void Port_MenuTextEx(int slot, int x, int y, const char *text, int selected, int scale100, int align, int font);

// Boss Rush best total time in 1/100 s (0 = no record yet), kept inside sa2.sav (scrambled, no separate file)
int Port_BossRushBest(void);
int Port_BossRushLeaderboard(int *cs, int *chr, int *mode); // up to 10 entries, best first; returns how many
int Port_BossRushAddTime(int centiseconds, int character, int mode); // returns the place (0 = record) or -1
void Port_BossRushClear(void); // wipes the Boss Rush records (used by "Delete game data")
void Port_StartAnimViewer(void); // debug: Sonic and SHADOW animation viewer

// Draws a picture on the SDL layer (same coordinates as Port_MenuText; (x, y) is the centre). Call every frame.
#define PORT_IMAGE_EGGMAN 0
#define PORT_IMAGE_BOSSRUSH_LOGO 1
// Background decorations of the Boss Rush menu (hazard bands, shading, sparks, panel behind the record). frame = frame counter.
void Port_BossRushDeco(int frame);
void Port_BossRushTapes(int frame, int door); // danger tapes flying in over the whole screen (frame = animation frame)
void Port_BossRushPlate(int slot, int x, int y, int w, int h, int selected, int pillW); // option plate (pillW > 0: value pill with arrows)
void Port_BossRushButton(int x, int y, int w, int h, int selected, int frame); // red danger button with scrolling hazard frame
void Port_BossRushResult(int mode, int cs, int best, int done, int total, int record); // 1 = run over, 2 = run complete; call every frame
void Port_BossRushTimeHud(int centiseconds); // total run time, top right
void Port_FxRect(int slot, int x, int y, int w, int h, int r, int g, int b, int a); // slot 0..159, game-screen coords, call every frame
void Port_FxTint(int r, int g, int b, int a);
void Port_FxPlate(int slot, int x, int y, int w, int h, int rad, const int *top, const int *bottom, const int *border, int a);
void Port_FxArrow(int slot, int x, int y, int h, int r, int g, int b, int a);
void Port_MenuTextClipX(int x);
void Port_FxPixPlate(int slot, int x, int y, int w, int h, const int *fill, const int *border, int a, int clip);
void Port_MenuTextAlpha(int a); // opacity (0..255) of the next Port_MenuTextEx call // full-screen colour wash, call every frame
void Port_BossRushChancesHud(int n); // in-stage chances counter (-1 = infinite), call every frame
void Port_BossRushThreat(int x, int y, int w, int h, int level, int frame); // threat meter panel: emblem white -> yellow -> red (level 0..1000 = tenths of a percent)
void Port_MenuEggEvil(int level, int frame); // Eggman in the menu: aura, redder skin and glowing eyes (level 0..100)
void Port_PlaySfx(int id, int pitchPct, int volPct); // 0 = door, 1 = tape; PC-only sounds mixed over the game audio
int Port_BossRushTapeStarts(int frame); // how many tapes begin flying in on this animation frame
void Port_PlayDoorSfx(void); // door-closing sound effect (PC only, mixed over the game audio)
void Port_MenuFade(int alpha); // black veil over the SDL-layer pictures and text while the screen fades (0 = none, 255 = black)
void Port_BossRushPanel(int x, int y, int w, int h, int plateW); // record box (game coordinates); plateW = width of its yellow label plate
int Port_MenuViewW(void); // size of the picture in game coordinates right now: 426x240 (wide) or 240x160 (native 3:2)
int Port_MenuViewH(void);
void Port_MenuImage(int image, int x, int y, int scale100);
void Port_ExeLoadName(int x, int y); // slanted grey "???" for the SONIC.EXE loading screen (centre), call every frame
void Port_ExeGhost(int slot, int frame, int x, int y, int flip, int alpha, int red); // extra SONIC.EXE copies (slot 0..11)
void Port_ExeBeam(int slot, int x0, int y0, int x1, int y1, int w, int mode, int t); // slot 0..23; mode 0 warning dashes, 1 beam, 2 electric
void Port_ExeRing(int slot, int x, int y, int rad, int t); // dashed warning circle (slot 0..3)
void Port_ExeDrop(int slot, int x, int y, int sc, int kind); // blood drop (slot 0..39): kind 0 falling teardrop (sc = pixel size), 1 splash (sc = progress 0..100)
void Port_ExeBoom(int slot, int x, int y, int prog, int size); // explosion (slot 0..7), prog 0..100
void Port_ExeFrame(int frame, int x, int y, int flip, int alpha); // SONIC.EXE sprite (frame: PORT_EXE_* in port_exesheet.h); (x, y) = feet centre
void Port_MenuImageAt(int image, int x, int y, int scale100); // (x, y) is the top-left corner

// SHADOW keeps his own Time Attack records (inside sa2.sav) instead of sharing Sonic's
u16 *Port_TimeRecordSlot(u8 character, u8 zone, u8 act);
void Port_SaveShadowTimes(void);
void Port_ResetShadowTimes(void);
void Port_SaveShadowProgress(void);
void Port_ResetShadowProgress(bool8 completed);
u8 *Port_UnlockedLevels(u8 character); // SHADOW (the Sonic clone) has his own
u8 *Port_ChaosEmeralds(u8 character);
#endif // PORT_HAS_OPTIONS

#if PORT_HAS_OPTIONS
// screens made only for the 240x160 GBA picture call this every frame: shown centred, edges stretched over the side bars
#define PORT_NATIVE_SCREEN() (gPortForceNative = 3)
extern u8 gPortDebugEnabled; // port_settings.cfg DebugEnabled
extern u8 gPortShowConsole;  // port_settings.cfg ShowConsole
int Port_ConfigFlag(const char *key, int def);
#define PORT_DBG_KEYS() (gPortDebugEnabled)
#define PORT_DBG_GOD() (gPortOptions.dbgGod)
int Port_BossKillPending(void);
void Port_BossKillRequest(void);
#else
#define PORT_NATIVE_SCREEN() ((void)0)
#define Port_BossKillPending() 0
#define PORT_DBG_GOD() 0
#define PORT_DBG_KEYS() 1
#endif

#endif // GUARD_PLATFORM_PORT_OPTIONS_H
