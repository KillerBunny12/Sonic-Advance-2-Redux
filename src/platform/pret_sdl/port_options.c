// Settings + in-game options menu for the PC (SDL2) ports.
//
// Menu font: bitmap glyphs from the game's own menu font sheet (see port_font.h).

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "platform/port_options_sdl.h"
#include "platform/port_options_ui.h"

#if PORT_HAS_OPTIONS

#include "core.h"
#if (GAME == GAME_SA2)
#include "game/sa2/save.h"
#include "game/sa2/title_screen.h"
#include "game/globals.h"
#include "task.h"
#include "game/sa2/cutscenes/credits.h"
#include "game/sa2/cutscenes/extra_ending_fall.h"
#include "game/sa2/cutscenes/final_ending_fall.h"
#include "game/sa2/cutscenes/missing_emeralds.h"
#include "game/sa2/cutscenes/level_endings.h"
#include "game/shared/stage/stage.h"
#include "game/sa2/special_stage/main.h"
#include "constants/zones.h"
#include "constants/sa2/characters.h"
#endif
#include "platform/port_boost_fx.h"
#include "game/sa2/ui/boss_rush_run.h"
#include "platform/port_font.h"
#include "platform/port_labelfont.h"
#include "platform/port_gamefont.h"
#include "platform/port_menufont.h"
#include "platform/port_eggman.h"
#include "platform/port_brlogo.h"
#include "platform/port_egglogo.h"
#include "platform/port_pixfont.h"
#include "lib/m4a/m4a.h"
#if (GAME == GAME_SA2)
#include "constants/sa2/songs.h"
#else
#include "constants/sa1/songs.h"
#endif

extern SDL_Window *sdlWindow;
extern SDL_Renderer *sdlRenderer;
extern SDL_Texture *sdlTexture;
extern bool paused;
extern double lastGameTime;

#define CONFIG_FILE "port_settings.cfg"

// Saves and settings stay next to the exe when that folder can be written (portable install).
// Otherwise they go to %APPDATA%\Sonic Advance 2 Redux\UserData\ (copied from the game
// folder the first time). Returns NULL when neither place can be written.
const char *Port_DataFilePath(const char *name, char *out, size_t outSize)
{
    char prefFile[1024];
    FILE *f = fopen(name, "r+b");

    if (f != NULL) {
        fclose(f);
        snprintf(out, outSize, "%s", name);
        return out;
    }

    FILE *old = fopen(name, "rb");
    if (old == NULL) {
        f = fopen(name, "ab");
        if (f != NULL) {
            fclose(f);
            snprintf(out, outSize, "%s", name);
            return out;
        }
    }

    char *pref = SDL_GetPrefPath("Sonic Advance 2 Redux", "UserData");
    if (pref == NULL) {
        if (old != NULL)
            fclose(old);
        return NULL;
    }
    snprintf(prefFile, sizeof(prefFile), "%s%s", pref, name);
    SDL_free(pref);

    f = fopen(prefFile, "r+b");
    if (f == NULL) {
        f = fopen(prefFile, "wb");
        if (f != NULL && old != NULL) {
            char buf[4096];
            size_t n;
            while ((n = fread(buf, 1, sizeof(buf), old)) > 0)
                fwrite(buf, 1, n, f);
        }
    }
    if (old != NULL)
        fclose(old);
    if (f == NULL)
        return NULL;
    fclose(f);
    snprintf(out, outSize, "%s", prefFile);
    return out;
}

static const char *ConfigPath(void)
{
    static char path[1024];
    static bool resolved = FALSE;

    if (!resolved) {
        if (Port_DataFilePath(CONFIG_FILE, path, sizeof(path)) == NULL)
            snprintf(path, sizeof(path), "%s", CONFIG_FILE);
        resolved = TRUE;
    }
    return path;
}

// Only in port_settings.cfg (not in the menus): DebugEnabled=1 gives access to the debug menus
// and hotkeys, ShowConsole=1 opens a console window before the game. The built-in defaults are
// 1 and 0 on the dev branch; the main branch ships DebugEnabled=0.
#ifndef PORT_DEBUG_DEFAULT
#define PORT_DEBUG_DEFAULT 0
#endif
u8 gPortDebugEnabled = PORT_DEBUG_DEFAULT;
u8 gPortShowConsole = 0;

#define SHARP_FACTOR 4
#define GRID_FACTOR  3

struct PortOptions gPortOptions = {
    .fullscreen = 0,
    .windowScale = 3,
    .aspect = PORT_ASPECT_WIDE,
    .scaling = PORT_SCALING_PIXEL,
    .integerScale = 0,
    .vsync = 1,
    .showFps = 0,
    .menuFit = 2,

    .scanlines = 0,
    .lcdGrid = 0,
    .colorMode = PORT_COLOR_ORIGINAL,
    .brightness = PORT_BRIGHTNESS_DEFAULT,
    .volume = 13,
    .musicVol = 10,
    .sfxVol = 10,
    .muteUnfocused = 0,

    .dropDash = 0,
    .dropDashPower = 1,
    .boost = 0,
    .boostPower = 1,
    .airBoost = 0,
    .stomp = 0,
    .peelOut = 0,
    .spRings = 7,
    .keepOnDeath = 0,
    .rumble = 0, // rumble was removed from the menus

    .hudGauge = 1,
    .speedo = 0,
    .speedoUnits = 0,
    .speedoSide = 0,

    .dbgSpeed = 3,
    .dbgGod = 0,
    .dbgBossKill = 0,
    .dbgRings = 0,
    .dbgLives = 0,
    .dbgInfo = 0,
    .dbgSonicExe = 0,
};

static SDL_Texture *sScanTex = NULL;
static SDL_Texture *sGridTex = NULL;
static SDL_Texture *sSharpTex = NULL;
static SDL_Texture *sFontTex = NULL;
static SDL_Texture *sFontFlatTex = NULL; // same glyphs without the black outline
static bool sFlatFont = false;
static SDL_Texture *sBlurTex = NULL;

static u16 sColorLut[32768];
static u16 sOutImage[DISPLAY_WIDTH * DISPLAY_HEIGHT];
static bool sLutIdentity = true;

static bool sMenuOpen = false;
static bool sMenuPrevPaused = false;
static int sPage = 0;
static int sCursor = 0; // -1 = tab bar
static int sCapture = -1; // binding row waiting for a key / button
static int sCtlDev = 0; // CONTROLS tab: 0 = keyboard, 1 = gamepad

// menu animation state
static float sOpenT = 0.0f;   // 0 = closed, 1 = fully open (also animates the close)
static float sCurBarY = 0.0f; // smoothed y of the highlight bar
static float sBarA = 0.0f;    // highlight bar visibility
static float sSlide = 0.0f;   // page change slide (+1 = comes from the right)
static float sKickL = 0.0f, sKickR = 0.0f; // tab arrow bounce
static float sRowKick = 0.0f; // row arrow bounce
static int sRowKickDir = 0;

static void Sfx(int id)
{
    m4aSongNumStart(id);
}

static u8 sAppliedScale = 0;
static u8 sAppliedAspect = 0xFF;

/* ------------------------------------------------------------------------- */
/* Font                                                                      */
/* ------------------------------------------------------------------------- */

#define FONT_CELL_W PORT_FONT_W
#define FONT_CELL_H PORT_FONT_H
#define FONT_FIRST  32
#define FONT_COUNT  95

static int GlyphIndex(char c)
{
    if (c < FONT_FIRST || c > FONT_FIRST + FONT_COUNT - 1)
        c = '?';
    return c - FONT_FIRST;
}

static int TextWidth(const char *s)
{
    int w = 0;
    for (; *s != '\0'; s++)
        w += sFontAdv[GlyphIndex(*s)] + (sFlatFont ? -1 : 1);
    return w > 0 ? w - 1 : 0;
}

static float sTextScale = 1.0f;
static Uint8 sUiAlpha = 255;

static void DrawTextRaw(SDL_Renderer *r, int x, int y, const char *s)
{
    float fx = (float)x;
    for (; *s != '\0'; s++) {
        int g = GlyphIndex(*s);
        SDL_Rect src = { (g % 16) * FONT_CELL_W, (g / 16) * FONT_CELL_H, FONT_CELL_W, FONT_CELL_H };
        SDL_Rect dst = { (int)fx, y, (int)(FONT_CELL_W * sTextScale + 0.5f), (int)(FONT_CELL_H * sTextScale + 0.5f) };
        SDL_RenderCopy(r, sFlatFont ? sFontFlatTex : sFontTex, &src, &dst);
        fx += (sFontAdv[g] + (sFlatFont ? -1 : 1)) * sTextScale; // flat lettering packs tighter, like the game
    }
}

// the glyphs carry their own black outline, the colour only tints the white fill
static void DrawText(SDL_Renderer *r, int x, int y, const char *s, Uint8 cr, Uint8 cg, Uint8 cb)
{
    SDL_Texture *t = sFlatFont ? sFontFlatTex : sFontTex;
    SDL_SetTextureColorMod(t, cr, cg, cb);
    SDL_SetTextureAlphaMod(t, sUiAlpha);
    DrawTextRaw(r, x, y, s);
}

static void CreateFontTexture(SDL_Renderer *r)
{
    static Uint32 pixels[16 * FONT_CELL_W * 6 * FONT_CELL_H];
    int atlasW = 16 * FONT_CELL_W;
    int atlasH = 6 * FONT_CELL_H;

    memset(pixels, 0, sizeof(pixels));
    for (int g = 0; g < FONT_COUNT; g++) {
        for (int y = 0; y < FONT_CELL_H; y++) {
            for (int x = 0; x < FONT_CELL_W; x++) {
                unsigned char v = sFontPix[g][y * FONT_CELL_W + x];
                if (v != 0)
                    pixels[((g / 16) * FONT_CELL_H + y) * atlasW + (g % 16) * FONT_CELL_W + x] = (v == 2) ? 0xFFFFFFFFu : 0xFF000000u;
            }
        }
    }

    sFontTex = SDL_CreateTexture(r, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, atlasW, atlasH);
    if (sFontTex != NULL) {
        SDL_UpdateTexture(sFontTex, NULL, pixels, atlasW * sizeof(Uint32));
        SDL_SetTextureBlendMode(sFontTex, SDL_BLENDMODE_BLEND);
    }
    for (int i = 0; i < atlasW * atlasH; i++)
        if (pixels[i] == 0xFF000000u)
            pixels[i] = 0;
    sFontFlatTex = SDL_CreateTexture(r, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, atlasW, atlasH);
    if (sFontFlatTex != NULL) {
        SDL_UpdateTexture(sFontFlatTex, NULL, pixels, atlasW * sizeof(Uint32));
        SDL_SetTextureBlendMode(sFontFlatTex, SDL_BLENDMODE_BLEND);
    }
}

/* ------------------------------------------------------------------------- */
/* Config file                                                               */
/* ------------------------------------------------------------------------- */

struct ConfigEntry {
    const char *key;
    u8 *value;
    u8 min, max;
};

static const struct ConfigEntry sConfigEntries[] = {
    { "fullscreen", &gPortOptions.fullscreen, 0, 1 },
    { "window_scale", &gPortOptions.windowScale, 1, 6 },
    { "aspect", &gPortOptions.aspect, 0, 3 },
    { "scaling", &gPortOptions.scaling, 0, 2 },
    { "integer_scale", &gPortOptions.integerScale, 0, 1 },
    { "vsync", &gPortOptions.vsync, 0, 1 },
    { "show_fps", &gPortOptions.showFps, 0, 1 },
    { "menu_fit", &gPortOptions.menuFit, 0, 2 },
    { "scanlines", &gPortOptions.scanlines, 0, 3 },
    { "lcd_grid", &gPortOptions.lcdGrid, 0, 1 },
    { "color_mode", &gPortOptions.colorMode, 0, 3 },
    { "brightness", &gPortOptions.brightness, 0, 8 },
    { "volume", &gPortOptions.volume, 0, 15 },
    { "music_volume", &gPortOptions.musicVol, 0, 10 },
    { "sfx_volume", &gPortOptions.sfxVol, 0, 10 },
    { "mute_unfocused", &gPortOptions.muteUnfocused, 0, 1 },
    { "drop_dash", &gPortOptions.dropDash, 0, 1 },
    { "drop_dash_power", &gPortOptions.dropDashPower, 0, 2 },
    { "boost", &gPortOptions.boost, 0, 1 },
    { "boost_power", &gPortOptions.boostPower, 0, 2 },
    { "air_boost", &gPortOptions.airBoost, 0, 1 },
    { "stomp", &gPortOptions.stomp, 0, 1 },
    { "peel_out", &gPortOptions.peelOut, 0, 1 },
    { "sp_rings", &gPortOptions.spRings, 1, 7 },
    { "keep_on_death", &gPortOptions.keepOnDeath, 0, 1 },
    { "rumble", &gPortOptions.rumble, 0, 3 },
    { "menu_button", &gPortOptions.menuButton, 0, 2 },
    { "hud_gauge", &gPortOptions.hudGauge, 0, 1 },
    { "speedometer", &gPortOptions.speedo, 0, 3 },
    { "speedo_units", &gPortOptions.speedoUnits, 0, 2 },
    { "speedo_side", &gPortOptions.speedoSide, 0, 1 },
    { "dbg_info", &gPortOptions.dbgInfo, 0, 1 },
    { "dbg_sonic_exe", &gPortOptions.dbgSonicExe, 0, 1 },
};

/* ------------------------------------------------------------------------- */
/* Input bindings                                                            */
/* ------------------------------------------------------------------------- */

enum { B_A, B_B, B_START, B_SELECT, B_L, B_R, B_UP, B_DOWN, B_LEFT, B_RIGHT, B_COUNT };
#define PAD_TRIGGER_L 100
#define PAD_TRIGGER_R 101

static const u16 sBindMask[B_COUNT] = { A_BUTTON, B_BUTTON, START_BUTTON, SELECT_BUTTON, L_BUTTON, R_BUTTON, DPAD_UP, DPAD_DOWN, DPAD_LEFT, DPAD_RIGHT };
static const char *const sBindName[B_COUNT] = { "A (JUMP)", "B (ATTACK)", "START", "SELECT", "L (BOOST)", "R (PEEL OUT/TRICK)", "UP", "DOWN", "LEFT", "RIGHT" };

static SDL_Keycode sKeyBind[B_COUNT] = { SDLK_c, SDLK_x, SDLK_RETURN, SDLK_BACKSLASH, SDLK_s, SDLK_d, SDLK_UP, SDLK_DOWN, SDLK_LEFT, SDLK_RIGHT };
static int sPadBind[B_COUNT] = {
    SDL_CONTROLLER_BUTTON_A, SDL_CONTROLLER_BUTTON_B, SDL_CONTROLLER_BUTTON_START, SDL_CONTROLLER_BUTTON_BACK, SDL_CONTROLLER_BUTTON_LEFTSHOULDER,
    SDL_CONTROLLER_BUTTON_RIGHTSHOULDER, SDL_CONTROLLER_BUTTON_DPAD_UP, SDL_CONTROLLER_BUTTON_DPAD_DOWN, SDL_CONTROLLER_BUTTON_DPAD_LEFT,
    SDL_CONTROLLER_BUTTON_DPAD_RIGHT,
};

u16 Port_KeyMask(SDL_Keycode key)
{
    u16 m = 0;
    for (int i = 0; i < B_COUNT; i++)
        if (sKeyBind[i] == key)
            m |= sBindMask[i];
    return m;
}

u16 Port_PadMask(int button)
{
    u16 m = 0;
    for (int i = 0; i < B_COUNT; i++)
        if (sPadBind[i] == button)
            m |= sBindMask[i];
    return m;
}

static void ResetKeys(void)
{
    SDL_Keycode d[B_COUNT] = { SDLK_c, SDLK_x, SDLK_RETURN, SDLK_BACKSLASH, SDLK_s, SDLK_d, SDLK_UP, SDLK_DOWN, SDLK_LEFT, SDLK_RIGHT };
    memcpy(sKeyBind, d, sizeof(d));
}

static void ResetPad(void)
{
    int d[B_COUNT] = { SDL_CONTROLLER_BUTTON_A, SDL_CONTROLLER_BUTTON_B, SDL_CONTROLLER_BUTTON_START, SDL_CONTROLLER_BUTTON_BACK,
                       SDL_CONTROLLER_BUTTON_LEFTSHOULDER, SDL_CONTROLLER_BUTTON_RIGHTSHOULDER, SDL_CONTROLLER_BUTTON_DPAD_UP,
                       SDL_CONTROLLER_BUTTON_DPAD_DOWN, SDL_CONTROLLER_BUTTON_DPAD_LEFT, SDL_CONTROLLER_BUTTON_DPAD_RIGHT };
    memcpy(sPadBind, d, sizeof(d));
}

static void SaveConfig(void)
{
    FILE *f = fopen(ConfigPath(), "w");
    if (f == NULL)
        return;
    for (size_t i = 0; i < sizeof(sConfigEntries) / sizeof(sConfigEntries[0]); i++)
        fprintf(f, "%s=%d\n", sConfigEntries[i].key, *sConfigEntries[i].value);
    for (int i = 0; i < B_COUNT; i++) {
        fprintf(f, "bind_key_%d=%d\n", i, (int)sKeyBind[i]);
        fprintf(f, "bind_pad_%d=%d\n", i, sPadBind[i]);
    }
    fprintf(f, "DebugEnabled=%d\n", (int)gPortDebugEnabled);
    fprintf(f, "ShowConsole=%d\n", (int)gPortShowConsole);
    fclose(f);
}

void Port_Load(void)
{
    FILE *f = fopen(ConfigPath(), "r");
    char line[96];

    if (f == NULL)
        return;

    while (fgets(line, sizeof(line), f) != NULL) {
        char *eq = strchr(line, '=');
        if (eq == NULL)
            continue;
        *eq = '\0';
        int v = atoi(eq + 1);
        if (strcmp(line, "DebugEnabled") == 0) {
            gPortDebugEnabled = (v != 0);
            continue;
        }
        if (strcmp(line, "ShowConsole") == 0) {
            gPortShowConsole = (v != 0);
            continue;
        }
        if (strncmp(line, "bind_key_", 9) == 0) {
            int n = atoi(line + 9);
            if (n >= 0 && n < B_COUNT)
                sKeyBind[n] = (SDL_Keycode)v;
            continue;
        }
        if (strncmp(line, "bind_pad_", 9) == 0) {
            int n = atoi(line + 9);
            if (n >= 0 && n < B_COUNT)
                sPadBind[n] = v;
            continue;
        }
        for (size_t i = 0; i < sizeof(sConfigEntries) / sizeof(sConfigEntries[0]); i++) {
            if (strcmp(line, sConfigEntries[i].key) == 0 && v >= sConfigEntries[i].min && v <= sConfigEntries[i].max)
                *sConfigEntries[i].value = (u8)v;
        }
    }
    fclose(f);
    // options that no longer have a menu entry: always the defaults, whatever an old cfg says
    gPortOptions.aspect = PORT_ASPECT_WIDE;
    gPortOptions.showFps = 0;
    gPortOptions.rumble = 0;
    if (!gPortDebugEnabled) {
        // debug off: nothing saved from an earlier run may stay active
        gPortOptions.dbgGod = 0;
        gPortOptions.dbgBossKill = 0;
        gPortOptions.dbgRings = 0;
        gPortOptions.dbgLives = 0;
        gPortOptions.dbgInfo = 0;
        gPortOptions.dbgSonicExe = 0;
    }
}

// Reads one 0/1 flag of port_settings.cfg before the port is initialised (used for the console).
int Port_ConfigFlag(const char *key, int def)
{
    FILE *f = fopen(ConfigPath(), "r");
    char line[96];
    int r = def;

    if (f == NULL)
        return def;
    while (fgets(line, sizeof(line), f) != NULL) {
        char *eq = strchr(line, '=');
        if (eq == NULL)
            continue;
        *eq = '\0';
        if (strcmp(line, key) == 0)
            r = atoi(eq + 1) != 0;
    }
    fclose(f);
    return r;
}

/* ------------------------------------------------------------------------- */
/* View geometry                                                             */
/* ------------------------------------------------------------------------- */

static int ViewWidth(void)
{
    int w = DISPLAY_WIDTH;
    if (gPortOptions.aspect == PORT_ASPECT_4_3)
        w = DISPLAY_HEIGHT * 4 / 3;
    else if (gPortOptions.aspect == PORT_ASPECT_3_2)
        w = DISPLAY_HEIGHT * 3 / 2;
    return w > DISPLAY_WIDTH ? DISPLAY_WIDTH : w;
}

#if (GAME != GAME_SA2)
extern struct Task *gGameStageTask;
#endif
int gPortBlank = 0;
u8 gPortWideScreen = 0; // set by title screen tasks every frame they run
u8 gPortWideReady = 0;
u8 gPortForceNative = 0;
s16 gPortBg0ClipX0 = 0, gPortBg0ClipX1 = 0; // set each frame by a screen: BG0 shows only between these x (see Port_PreDraw)
u8 gPortTrShadow = 0; // time records screen: draw SHADOW's picture at gPortTrShadowXY (240x160 screen coordinates)
s16 gPortTrShadowXY[2];
static u8 sTrShadowNow = 0;
static s16 sTrShadowXY[2];
static u8 sForceNow = 0;
s16 gPortSprShiftX = 0, gPortSprShiftY = 0;
s16 gPortSprNowX = 0, gPortSprNowY = 0;
s16 gPortTA53ShiftX = 0, gPortTA53ShiftY = 0;
u8 gPortOverFade = 0; // the stage is still on screen while it fades out to GAME OVER / TIME OVER
u8 gPortFullWideMap = 0;
s16 gPortCharInfo = 0; // 1 + character id while the character select is waiting for a choice
u8 gPortCharLocked = 0;
u8 gPortCourseFix = 0;
int gPortSceneZone = 0;
int gPortSceneGnd = 0;
int gPortSceneFar = 0;
u8 gPortZoneInfo = 0; // zone select: which zone's scenery goes under the map
static u8 sZoneInfoNow = 0;
static s16 sCharInfoNow = 0;
// Redux: SHADOW on the character select, drawn here (see sprite.c gPortHideSprite)
#include "port_shadow_img.h"
extern Sprite *gPortHideSprite[4];
extern s16 gPortZsXY[2][4];
extern u8 gPortZsSeen;
static s16 sZsXY[2][4];
static u8 sZsSeen;
extern s16 gPortHideXY[4][2];
extern u8 gPortHideSeen;
u8 gPortShadowAlpha = 255;
u8 gPortShadowPop = 0;
static u8 sShadowPopNow = 0;
static u8 sShadowSeen = 0;
static s16 sShadowXY[4][2];
static u8 sShadowAlphaNow = 255;
extern s16 gPortHideScale;
static s16 sShadowScaleNow = 256;
static u8 sCharLockedNow = 0;
s16 gPortBoostGauge = 0;
u8 gPortBoostShow = 0;
u8 gPortBoostActive = 0;
s16 gPortBoostX = 0, gPortBoostY = 0;
u8 gPortBoostFaceLeft = 0;
u8 gPortBoostRot = 0;
s16 gPortSpeed = 0;
s32 gPortPosX = 0, gPortPosY = 0;
s16 gPortSpdX = 0, gPortSpdY = 0;
s16 gPortPeelCharge = 0;
u8 gPortHudLive = 0;
u8 gPortStageUi = 0;
u8 gPortShadowLife = 0; // set by the stage HUD when it left SHADOW's life icon to the overlay
static u8 sShLifeNow;

// Cutscenes only exist as 240x160 pictures: while one is alive it is shown cropped.
#define MAX_CUT 8
static struct { Task *t; TaskDestructor d; } sCut[MAX_CUT];

static void PortCutDtor(Task *t)
{
    int i;
    for (i = 0; i < MAX_CUT; i++) {
        if (sCut[i].t == t) {
            TaskDestructor d = sCut[i].d;
            sCut[i].t = NULL;
            if (d != NULL)
                d(t);
            return;
        }
    }
}

void Port_CutSceneBegin(Task *t)
{
    int i;
    for (i = 0; i < MAX_CUT; i++) {
        if (sCut[i].t == NULL) {
            sCut[i].t = t;
            sCut[i].d = t->dtor;
            t->dtor = PortCutDtor;
            return;
        }
    }
}

static bool CutLive(void)
{
    int i;
    for (i = 0; i < MAX_CUT; i++) {
        if (sCut[i].t != NULL) {
            if (sCut[i].t->prev == NULL)
                sCut[i].t = NULL; // destroyed without calling its destructor (reset)
            else
                return true;
        }
    }
    return false;
}
static u8 sStageUiNow = 0;
static u8 sHudLiveNow = 0;
static u8 sWideNow = 0;
static u8 sReadyNow = 0;
int gPortHwTextLayout = 0;
int gPortLensClip = 0; // title intro: hide the repeat of the sun glare layer
int gPortDlgBand = 0; // set by the unlock cutscenes every frame they run
int gPortDbgHide = 0; // debug: layers hidden while keys 7/8/9/0 are held (BG0, BG1, BG2, OBJ) in True Area 53
int gPortTA53Clip = 0; // 1 inside the True Area 53 stage: hide the map layers and the unused part of the sky
int gPortMirrorBgs = 0; // set by a screen each frame it wants mirrored BG repeats
int gPortMirrorNow = 0;
int gPortImgBgs = 0; // set by a screen each frame it wants its BG replaced by a full-colour picture
int gPortImgBgNow = 0;

// Menus, intro and title screens were only made for the 240x160 GBA screen; outside of
// a stage the extra widescreen area only shows leftover/garbage graphics.
static bool NativeScreen(void)
{
    if (CutLive())
        return true;
    if (sForceNow)
        return gGameStageTask == NULL;
    return gPortOptions.menuFit && !sWideNow && !sReadyNow && gGameStageTask == NULL;
}

static SDL_Rect ViewSrcRect(void)
{
    int w = ViewWidth();
    if (NativeScreen()) {
        SDL_Rect n = { 0, 0, 240, 160 };
        return n;
    }
    SDL_Rect r = { (DISPLAY_WIDTH - w) / 2, 0, w, DISPLAY_HEIGHT };
    return r;
}

int Port_InitialWindowWidth(void) { return ViewWidth() * gPortOptions.windowScale; }
int Port_InitialWindowHeight(void) { return DISPLAY_HEIGHT * gPortOptions.windowScale; }

/* ------------------------------------------------------------------------- */
/* Colour correction                                                         */
/* ------------------------------------------------------------------------- */

static float Clamp01(float v) { return v < 0.f ? 0.f : (v > 1.f ? 1.f : v); }

static void BuildColorLut(void)
{
    float gain = 0.6f + 0.1f * (float)gPortOptions.brightness;

    sLutIdentity = (gPortOptions.colorMode == PORT_COLOR_ORIGINAL && gPortOptions.brightness == PORT_BRIGHTNESS_DEFAULT);

    for (int i = 0; i < 32768; i++) {
        float r = (float)(i & 31) / 31.f;
        float g = (float)((i >> 5) & 31) / 31.f;
        float b = (float)((i >> 10) & 31) / 31.f;
        float lum = 0.299f * r + 0.587f * g + 0.114f * b;

        switch (gPortOptions.colorMode) {
            case PORT_COLOR_GBA_LCD: {
                // Approximation of the GBA's LCD (gamma + channel bleed)
                float lr = powf(r, 3.2f), lg = powf(g, 3.2f), lb = powf(b, 3.2f);
                float nr = (0.f * lb + 50.f * lg + 255.f * lr) / 255.f;
                float ng = (30.f * lb + 230.f * lg + 10.f * lr) / 255.f;
                float nb = (220.f * lb + 10.f * lg + 50.f * lr) / 255.f;
                r = powf(Clamp01(nr), 1.f / 1.8f);
                g = powf(Clamp01(ng), 1.f / 1.8f);
                b = powf(Clamp01(nb), 1.f / 1.8f);
            } break;
            case PORT_COLOR_VIVID: {
                r = lum + (r - lum) * 1.35f;
                g = lum + (g - lum) * 1.35f;
                b = lum + (b - lum) * 1.35f;
            } break;
            case PORT_COLOR_GRAY: {
                r = g = b = lum;
            } break;
            default: break;
        }

        r = Clamp01(r * gain);
        g = Clamp01(g * gain);
        b = Clamp01(b * gain);

        sColorLut[i] = (u16)((int)lroundf(r * 31.f) | ((int)lroundf(g * 31.f) << 5) | ((int)lroundf(b * 31.f) << 10));
    }
}

const u16 *Port_ProcessFrame(const u16 *src)
{
    if (sLutIdentity)
        return src;

    for (int i = 0; i < DISPLAY_WIDTH * DISPLAY_HEIGHT; i++) {
        u16 c = src[i];
        sOutImage[i] = (u16)((c & 0x8000) | sColorLut[c & 0x7FFF]);
    }
    return sOutImage;
}

/* ------------------------------------------------------------------------- */
/* Overlays                                                                  */
/* ------------------------------------------------------------------------- */

static void UpdateScanlineTexture(void)
{
    static const Uint8 alphas[4] = { 0, 45, 90, 140 };
    Uint32 pixels[2 * DISPLAY_HEIGHT];

    if (sScanTex == NULL)
        return;

    for (int y = 0; y < 2 * DISPLAY_HEIGHT; y++)
        pixels[y] = (y & 1) ? ((Uint32)alphas[gPortOptions.scanlines] << 24) : 0;
    SDL_UpdateTexture(sScanTex, NULL, pixels, sizeof(Uint32));
}

static void CreateGridTexture(SDL_Renderer *r)
{
    int w = DISPLAY_WIDTH * GRID_FACTOR;
    int h = DISPLAY_HEIGHT * GRID_FACTOR;
    Uint32 *pixels = malloc((size_t)w * h * sizeof(Uint32));

    if (pixels == NULL)
        return;

    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            int dark = ((x % GRID_FACTOR) == GRID_FACTOR - 1) || ((y % GRID_FACTOR) == GRID_FACTOR - 1);
            pixels[y * w + x] = dark ? (60u << 24) : 0u;
        }
    }

    sGridTex = SDL_CreateTexture(r, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, w, h);
    if (sGridTex != NULL) {
        SDL_UpdateTexture(sGridTex, NULL, pixels, w * sizeof(Uint32));
        SDL_SetTextureBlendMode(sGridTex, SDL_BLENDMODE_BLEND);
        SDL_SetTextureScaleMode(sGridTex, SDL_ScaleModeNearest);
    }
    free(pixels);
}

static bool EnsureSharpTarget(SDL_Renderer *r)
{
    if (sSharpTex != NULL)
        return true;

    sSharpTex = SDL_CreateTexture(r, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_TARGET, DISPLAY_WIDTH * SHARP_FACTOR, DISPLAY_HEIGHT * SHARP_FACTOR);
    if (sSharpTex != NULL)
        SDL_SetTextureScaleMode(sSharpTex, SDL_ScaleModeLinear);
    return sSharpTex != NULL;
}

/* ------------------------------------------------------------------------- */
/* Applying settings                                                         */
/* ------------------------------------------------------------------------- */

static bool IsFullscreen(void)
{
    return (SDL_GetWindowFlags(sdlWindow) & SDL_WINDOW_FULLSCREEN_DESKTOP) != 0;
}

static void ApplyWindowSize(void)
{
    if (IsFullscreen())
        return;
    SDL_SetWindowSize(sdlWindow, Port_InitialWindowWidth(), Port_InitialWindowHeight());
    SDL_SetWindowPosition(sdlWindow, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);
}

// Options that were removed from the menus stay at their fixed values
static void ForceFixedOptions(void)
{
    gPortOptions.menuFit = 0; // every screen is shown widescreen as is
    gPortOptions.brightness = PORT_BRIGHTNESS_DEFAULT;
    gPortOptions.keepOnDeath = 0;
    gPortOptions.airBoost = 0;
    gPortOptions.stomp = 0;
    gPortOptions.dropDashPower = 1;
    gPortOptions.hudGauge = 1;
    gPortOptions.dbgSpeed = 3;
    gPortOptions.dbgRings = 0;
    gPortOptions.dbgLives = 0;
}

static void ApplyAll(void)
{
    ForceFixedOptions();
    if (sdlWindow == NULL || sdlRenderer == NULL)
        return;

    if ((bool)gPortOptions.fullscreen != IsFullscreen())
        SDL_SetWindowFullscreen(sdlWindow, gPortOptions.fullscreen ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0);

    if (sAppliedScale != gPortOptions.windowScale || sAppliedAspect != gPortOptions.aspect) {
        sAppliedScale = gPortOptions.windowScale;
        sAppliedAspect = gPortOptions.aspect;
        ApplyWindowSize();
    }

    if (sdlTexture != NULL)
        SDL_SetTextureScaleMode(sdlTexture, gPortOptions.scaling == PORT_SCALING_SMOOTH ? SDL_ScaleModeLinear : SDL_ScaleModeNearest);

#if SDL_VERSION_ATLEAST(2, 0, 18)
    SDL_RenderSetVSync(sdlRenderer, gPortOptions.vsync ? 1 : 0);
#endif

    BuildColorLut();
    UpdateScanlineTexture();
}

void Port_Init(void)
{
    char title[256];
    const char *base = SDL_GetWindowTitle(sdlWindow);

    sScanTex = SDL_CreateTexture(sdlRenderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, 1, 2 * DISPLAY_HEIGHT);
    if (sScanTex != NULL) {
        SDL_SetTextureBlendMode(sScanTex, SDL_BLENDMODE_BLEND);
        SDL_SetTextureScaleMode(sScanTex, SDL_ScaleModeNearest);
    }
    CreateGridTexture(sdlRenderer);
    CreateFontTexture(sdlRenderer);

    sAppliedScale = gPortOptions.windowScale;
    sAppliedAspect = gPortOptions.aspect;
    ApplyAll();

    snprintf(title, sizeof(title), "%s  -  ESC: OPTIONS", base);
    SDL_SetWindowTitle(sdlWindow, title);
}

void Port_Shutdown(void)
{
    SaveConfig();
}

void Port_ToggleFullscreen(void)
{
    gPortOptions.fullscreen ^= 1;
    ApplyAll();
    SaveConfig();
}

/* ------------------------------------------------------------------------- */
/* Drawing                                                                   */
/* ------------------------------------------------------------------------- */

// The SA2 character select pattern (64x64, taken from the game's own background), darkened and
// scrolling, behind the 3:2 cutscenes.
static const Uint32 sCutPal[12] = { 0xFF18BDF6, 0xFF29BDF6, 0xFF00B4EE, 0xFF08B4EE, 0xFF31C5F6, 0xFF62CDFF, 0xFF6AD5FF, 0xFF20BDF6, 0xFF39C5F6, 0xFF4ACDFF, 0xFF10B4EE, 0xFF52CDFF };
static const unsigned char sCutPix[64 * 64] = {
    0,1,0,2,2,3,4,5,6,6,5,6,5,7,2,2,2,2,2,2,2,0,1,0,2,2,2,4,5,6,6,5,6,5,7,2,2,2,2,2,2,2,2,0,1,0,2,2,3,4,5,6,6,5,6,5,7,2,2,2,2,2,2,2,
    2,2,2,2,3,4,6,5,8,7,7,4,6,5,0,2,2,2,2,2,2,2,2,2,2,3,4,6,5,8,7,7,4,6,5,0,2,2,2,2,2,2,2,2,2,2,2,3,4,6,5,8,7,7,4,6,5,0,2,2,2,2,2,2,
    2,2,2,2,4,6,6,7,2,3,3,3,5,6,9,7,2,2,2,2,2,2,2,2,2,4,6,6,7,2,3,3,3,5,6,9,7,2,2,2,2,2,2,2,2,2,2,4,6,6,7,2,3,3,3,5,6,9,7,2,2,2,2,2,
    2,2,3,4,6,5,1,2,10,0,2,10,5,6,11,5,1,2,2,2,2,2,2,3,4,6,5,1,2,10,0,2,10,5,6,11,5,1,2,2,2,2,2,2,2,3,4,6,5,1,2,10,0,2,10,5,6,11,5,1,2,2,2,2,
    2,2,4,6,6,1,2,1,6,4,2,0,6,9,1,6,5,3,2,2,2,2,2,4,6,6,1,2,1,6,4,2,0,6,9,1,6,5,3,2,2,2,2,2,2,4,6,6,1,2,1,6,4,2,0,6,9,1,6,5,3,2,2,2,
    2,4,6,6,1,2,10,11,8,2,10,11,9,3,0,6,6,10,2,2,2,2,4,6,6,1,2,10,11,8,2,10,11,9,3,0,6,6,10,2,2,2,2,2,4,6,6,1,2,10,11,8,2,10,11,9,3,0,6,6,10,2,2,2,
    0,5,5,7,2,0,5,8,3,0,5,11,10,2,8,6,5,3,2,2,2,0,5,5,7,2,0,5,8,3,0,5,11,10,2,8,6,5,3,2,2,2,2,0,5,5,7,2,0,5,8,3,0,5,11,10,2,8,6,5,3,2,2,2,
    8,5,5,7,0,6,11,0,2,9,9,3,2,8,6,6,1,3,2,2,7,8,5,5,7,0,6,11,0,2,9,9,3,2,8,6,6,1,3,2,2,2,7,8,5,5,7,0,6,11,0,2,9,9,3,2,8,6,6,1,3,2,2,7,
    5,6,6,9,11,6,0,2,2,11,10,2,9,6,11,0,2,2,3,4,5,5,6,6,9,11,6,0,2,2,11,10,2,9,6,11,0,2,2,3,3,4,5,5,6,6,9,11,6,0,2,2,11,10,2,9,6,11,0,2,3,3,4,5,
    6,8,5,6,6,5,2,2,2,3,2,4,6,6,0,2,2,2,4,6,6,6,8,5,6,6,5,2,2,2,3,2,4,6,6,0,2,2,3,2,4,6,6,6,8,5,6,6,5,2,2,2,3,2,4,6,6,0,2,3,2,4,6,6,
    10,2,1,5,6,11,0,2,2,3,9,6,5,7,2,2,3,4,6,5,1,10,2,1,5,6,11,0,2,2,3,9,6,5,7,2,2,2,3,4,6,5,1,10,2,1,5,6,11,0,2,2,3,9,6,5,7,2,2,3,4,6,5,1,
    2,2,2,1,5,6,11,0,2,8,6,5,0,2,2,2,4,6,6,7,2,2,2,2,1,5,6,11,0,2,8,6,5,0,2,2,2,2,4,6,6,7,2,2,2,2,1,5,6,11,0,2,8,6,5,0,2,2,2,4,6,6,7,2,
    7,3,2,3,1,5,6,9,9,6,5,1,3,2,3,4,6,6,1,2,0,7,3,2,3,1,5,6,9,9,6,5,1,3,2,2,3,4,6,6,1,2,0,7,3,2,3,1,5,6,9,9,6,5,1,3,2,3,4,6,6,1,2,0,
    5,3,2,2,3,7,5,6,6,5,0,2,2,3,4,6,5,1,2,0,11,5,3,2,2,3,7,5,6,6,5,0,2,2,2,3,4,6,5,1,2,0,11,5,3,2,2,3,7,5,6,6,5,0,2,2,3,4,6,5,1,2,0,11,
    1,2,10,2,2,2,5,6,1,7,2,2,2,0,5,6,1,2,7,6,6,1,2,10,2,2,2,5,6,1,7,2,2,2,2,0,5,6,1,2,7,6,6,1,2,10,2,2,2,5,6,1,7,2,2,2,0,5,6,1,2,7,6,6,
    2,7,11,1,0,9,6,11,3,2,2,3,4,4,6,11,10,2,0,6,1,2,7,11,1,0,9,6,11,3,2,2,2,3,4,4,6,11,10,2,0,6,1,2,7,11,1,0,9,6,11,3,2,2,3,4,4,6,11,10,2,0,6,1,
    7,11,6,5,9,6,5,0,2,2,2,4,6,6,6,11,2,2,3,1,3,7,11,6,5,9,6,5,0,2,2,2,2,4,6,6,6,11,2,2,3,1,3,7,11,6,5,9,6,5,0,2,2,2,4,6,6,6,11,2,2,3,1,3,
    5,6,5,6,6,5,7,3,2,3,4,6,6,8,9,6,0,2,2,2,2,5,6,5,6,6,5,7,3,2,2,3,4,6,6,8,9,6,0,2,2,2,2,5,6,5,6,6,5,7,3,2,3,4,6,6,8,9,6,0,2,2,2,2,
    1,6,6,4,7,10,2,2,3,4,6,5,7,2,11,6,6,0,2,2,2,1,6,6,4,7,10,2,2,3,2,4,6,5,7,2,11,6,6,0,2,2,2,1,6,6,4,7,10,2,3,2,4,6,5,7,2,11,6,6,0,2,2,2,
    2,6,6,2,2,2,2,2,4,6,6,7,2,0,5,6,6,6,0,2,2,2,6,6,2,2,2,2,2,2,4,6,6,7,2,0,5,6,6,6,0,2,2,2,6,6,2,2,2,2,2,4,6,6,7,2,0,5,6,6,6,0,2,2,
    9,6,11,2,2,2,2,4,6,5,1,2,0,11,11,9,8,5,6,0,3,9,6,11,2,2,2,2,3,4,6,5,1,2,0,11,11,9,8,5,6,0,3,9,6,11,2,2,2,3,4,6,5,1,2,0,11,11,9,8,5,6,0,3,
    6,6,0,2,2,2,4,6,6,1,2,1,6,9,0,3,2,1,5,6,4,6,6,0,2,2,2,2,4,6,6,1,2,1,6,9,0,3,2,1,5,6,4,6,6,0,2,2,2,4,6,6,1,2,1,6,9,0,3,2,1,5,6,4,
    5,7,2,2,2,0,6,6,1,3,10,11,8,2,3,2,2,2,4,6,6,5,7,2,2,2,2,0,6,6,1,3,10,11,8,2,3,2,2,2,4,6,6,5,7,2,2,2,0,6,6,1,3,10,11,8,2,3,2,2,2,4,6,6,
    0,2,2,2,2,9,6,9,2,2,5,9,2,10,9,2,2,2,8,6,5,0,2,2,2,2,2,9,6,9,2,2,5,9,2,10,9,2,2,2,8,6,5,0,2,2,2,2,9,6,9,2,2,5,9,2,10,9,2,2,2,8,6,5,
    3,2,2,2,3,6,6,0,2,2,4,2,2,9,8,2,3,8,6,5,1,3,2,2,2,2,3,6,6,0,2,2,4,2,2,9,8,2,3,8,6,5,1,3,2,2,2,3,6,6,0,2,2,4,2,2,9,8,2,3,8,6,5,1,
    2,2,2,2,0,6,5,10,2,2,2,0,5,11,10,2,9,6,11,0,2,2,2,2,2,2,0,6,5,10,2,2,2,0,5,11,10,2,9,6,11,0,2,2,2,2,2,0,6,5,10,2,2,2,0,5,11,10,2,9,6,11,0,2,
    2,2,2,2,0,11,6,8,10,0,7,11,11,10,2,4,6,6,0,3,2,2,2,2,2,2,0,11,6,8,10,0,7,11,11,10,2,4,6,6,0,3,2,2,2,2,2,0,11,6,8,10,0,7,11,11,10,2,4,6,6,0,3,2,
    2,2,2,2,3,7,11,6,9,11,9,9,3,2,9,6,11,0,2,2,2,2,2,2,2,2,3,7,11,6,9,11,9,9,3,2,9,6,11,0,2,2,2,2,2,2,2,3,7,11,6,9,11,9,9,3,2,9,6,11,0,2,2,2,
    2,2,2,2,2,3,0,5,6,6,5,10,2,4,6,5,0,2,2,2,2,2,2,2,2,2,2,3,0,5,6,6,5,10,2,4,6,5,0,2,2,2,2,2,2,2,2,2,3,0,5,6,6,5,10,2,4,6,5,0,2,2,2,2,
    2,3,2,2,2,2,3,7,11,6,8,10,8,6,5,7,3,2,2,2,2,2,3,2,2,2,2,2,3,7,11,6,8,10,8,6,5,7,3,2,2,2,2,3,2,2,2,2,2,3,7,11,6,8,10,8,6,5,7,3,2,2,2,2,
    0,0,2,2,2,2,2,3,7,11,6,5,6,5,10,2,2,2,10,2,3,0,0,2,2,2,2,2,2,3,7,11,6,5,6,5,10,2,2,2,10,3,0,0,2,2,2,2,2,2,3,7,11,6,5,6,5,10,2,2,2,10,2,3,
    5,11,7,2,2,2,2,2,3,7,11,5,6,7,2,2,2,2,1,4,11,5,11,7,2,2,2,2,2,2,3,7,11,5,6,7,2,2,2,1,4,11,5,11,7,2,2,2,2,2,2,3,7,11,5,6,7,2,2,2,2,1,4,11,
    5,6,5,7,2,2,2,2,2,2,0,1,0,2,2,2,3,4,5,6,6,5,6,5,7,2,2,2,2,2,2,2,0,1,0,2,2,2,4,5,6,6,5,6,5,7,2,2,2,2,2,2,2,0,1,0,2,2,2,3,4,5,6,6,
    7,4,6,5,0,2,2,2,2,2,2,2,2,2,2,3,4,6,5,8,7,7,4,6,5,0,2,2,2,2,2,2,2,2,2,2,3,4,6,5,8,7,7,4,6,5,0,2,2,2,2,2,2,2,2,2,2,2,3,4,6,5,8,7,
    3,3,5,6,9,7,2,2,2,2,2,2,2,2,2,4,6,6,7,2,3,3,3,5,6,9,7,2,2,2,2,2,2,2,2,2,4,6,6,7,2,3,3,3,5,6,9,7,2,2,2,2,2,2,2,2,2,2,4,6,6,7,2,3,
    2,10,5,6,11,5,1,2,2,2,2,2,2,3,4,6,5,1,2,10,0,2,10,5,6,11,5,1,2,2,2,2,2,2,3,4,6,5,1,2,10,0,2,10,5,6,11,5,1,2,2,2,2,2,2,2,3,4,6,5,1,2,10,0,
    2,0,6,9,1,6,5,3,2,2,2,2,2,4,6,6,1,2,1,6,4,2,0,6,9,1,6,5,3,2,2,2,2,2,4,6,6,1,2,1,6,4,2,0,6,9,1,6,5,3,2,2,2,2,2,2,4,6,6,1,2,1,6,4,
    10,11,9,3,0,6,6,10,2,2,2,2,4,6,6,1,2,10,11,8,2,10,11,9,3,0,6,6,10,2,2,2,2,4,6,6,1,2,10,11,8,2,10,11,9,3,0,6,6,10,2,2,2,2,2,4,6,6,1,2,10,11,8,2,
    5,11,10,2,8,6,5,3,2,2,2,0,5,5,7,2,0,5,8,3,0,5,11,10,2,8,6,5,3,2,2,2,0,5,5,7,2,0,5,8,3,0,5,11,10,2,8,6,5,3,2,2,2,2,0,5,5,7,2,0,5,8,3,0,
    9,3,2,8,6,6,1,3,2,2,7,8,5,5,7,0,6,11,0,2,9,9,3,2,8,6,6,1,3,2,2,7,8,5,5,7,0,6,11,0,2,9,9,3,2,8,6,6,1,3,2,2,2,7,8,5,5,7,0,6,11,0,2,9,
    10,2,9,6,11,0,2,3,3,4,5,5,6,6,9,11,6,0,2,2,11,10,2,9,6,11,0,2,2,3,4,5,5,6,6,9,11,6,0,2,2,11,10,2,9,6,11,0,2,2,3,3,4,5,5,6,6,9,11,6,0,2,2,11,
    2,4,6,6,0,2,3,2,4,6,6,6,8,5,6,6,5,2,2,2,3,2,4,6,6,0,2,2,2,4,6,6,6,8,5,6,6,5,2,2,2,3,2,4,6,6,0,2,2,3,2,4,6,6,6,8,5,6,6,5,2,2,2,3,
    9,6,5,7,2,2,3,4,6,5,1,10,2,1,5,6,11,0,2,2,3,9,6,5,7,2,2,3,4,6,5,1,10,2,1,5,6,11,0,2,2,3,9,6,5,7,2,2,2,3,4,6,5,1,10,2,1,5,6,11,0,2,2,3,
    6,5,0,2,2,2,4,6,6,7,2,2,2,2,1,5,6,11,0,2,8,6,5,0,2,2,2,4,6,6,7,2,2,2,2,1,5,6,11,0,2,8,6,5,0,2,2,2,2,4,6,6,7,2,2,2,2,1,5,6,11,0,2,8,
    5,1,3,2,3,4,6,6,1,2,0,7,3,2,3,1,5,6,9,9,6,5,1,3,2,3,4,6,6,1,2,0,7,3,2,3,1,5,6,9,9,6,5,1,3,2,2,3,4,6,6,1,2,0,7,3,2,3,1,5,6,9,9,6,
    0,2,2,3,4,6,5,1,2,0,11,5,3,2,2,3,7,5,6,6,5,0,2,2,3,4,6,5,1,2,0,11,5,3,2,2,3,7,5,6,6,5,0,2,2,2,3,4,6,5,1,2,0,11,5,3,2,2,3,7,5,6,6,5,
    2,2,2,0,5,6,1,2,7,6,6,1,2,10,2,2,2,5,6,1,7,2,2,2,0,5,6,1,2,7,6,6,1,2,10,2,2,2,5,6,1,7,2,2,2,2,0,5,6,1,2,7,6,6,1,2,10,2,2,2,5,6,1,7,
    2,3,4,4,6,11,10,2,0,6,1,2,7,11,1,0,9,6,11,3,2,2,3,4,4,6,11,10,2,0,6,1,2,7,11,1,0,9,6,11,3,2,2,2,3,4,4,6,11,10,2,0,6,1,2,7,11,1,0,9,6,11,3,2,
    2,4,6,6,6,11,2,2,3,1,3,7,11,6,5,9,6,5,0,2,2,2,4,6,6,6,11,2,2,3,1,3,7,11,6,5,9,6,5,0,2,2,2,2,4,6,6,6,11,2,2,3,1,3,7,11,6,5,9,6,5,0,2,2,
    4,6,6,8,9,6,0,2,2,2,2,5,6,5,6,6,5,7,3,2,3,4,6,6,8,9,6,0,2,2,2,2,5,6,5,6,6,5,7,3,2,2,3,4,6,6,8,9,6,0,2,2,2,2,5,6,5,6,6,5,7,3,2,3,
    6,5,7,2,11,6,6,0,2,2,2,1,6,6,4,7,10,2,2,3,4,6,5,7,2,11,6,6,0,2,2,2,1,6,6,4,7,10,2,2,3,2,4,6,5,7,2,11,6,6,0,2,2,2,1,6,6,4,7,10,2,3,2,4,
    6,7,2,0,5,6,6,6,0,2,2,2,6,6,2,2,2,2,2,4,6,6,7,2,0,5,6,6,6,0,2,2,2,6,6,2,2,2,2,2,2,4,6,6,7,2,0,5,6,6,6,0,2,2,2,6,6,2,2,2,2,2,4,6,
    1,2,0,11,11,9,8,5,6,0,3,9,6,11,2,2,2,2,4,6,5,1,2,0,11,11,9,8,5,6,0,3,9,6,11,2,2,2,2,3,4,6,5,1,2,0,11,11,9,8,5,6,0,3,9,6,11,2,2,2,3,4,6,5,
    2,1,6,9,0,3,2,1,5,6,4,6,6,0,2,2,2,4,6,6,1,2,1,6,9,0,3,2,1,5,6,4,6,6,0,2,2,2,2,4,6,6,1,2,1,6,9,0,3,2,1,5,6,4,6,6,0,2,2,2,4,6,6,1,
    10,11,8,2,3,2,2,2,4,6,6,5,7,2,2,2,0,6,6,1,3,10,11,8,2,3,2,2,2,4,6,6,5,7,2,2,2,2,0,6,6,1,3,10,11,8,2,3,2,2,2,4,6,6,5,7,2,2,2,0,6,6,1,3,
    5,9,2,10,9,2,2,2,8,6,5,0,2,2,2,2,9,6,9,2,2,5,9,2,10,9,2,2,2,8,6,5,0,2,2,2,2,2,9,6,9,2,2,5,9,2,10,9,2,2,2,8,6,5,0,2,2,2,2,9,6,9,2,2,
    4,2,2,9,8,2,3,8,6,5,1,3,2,2,2,3,6,6,0,2,2,4,2,2,9,8,2,3,8,6,5,1,3,2,2,2,2,3,6,6,0,2,2,4,2,2,9,8,2,3,8,6,5,1,3,2,2,2,3,6,6,0,2,2,
    2,0,5,11,10,2,9,6,11,0,2,2,2,2,2,0,6,5,10,2,2,2,0,5,11,10,2,9,6,11,0,2,2,2,2,2,2,0,6,5,10,2,2,2,0,5,11,10,2,9,6,11,0,2,2,2,2,2,0,6,5,10,2,2,
    7,11,11,10,2,4,6,6,0,3,2,2,2,2,2,0,11,6,8,10,0,7,11,11,10,2,4,6,6,0,3,2,2,2,2,2,2,0,11,6,8,10,0,7,11,11,10,2,4,6,6,0,3,2,2,2,2,2,0,11,6,8,10,0,
    9,9,3,2,9,6,11,0,2,2,2,2,2,2,2,3,7,11,6,9,11,9,9,3,2,9,6,11,0,2,2,2,2,2,2,2,2,3,7,11,6,9,11,9,9,3,2,9,6,11,0,2,2,2,2,2,2,2,3,7,11,6,9,11,
    5,10,2,4,6,5,0,2,2,2,2,2,2,2,2,2,3,0,5,6,6,5,10,2,4,6,5,0,2,2,2,2,2,2,2,2,2,2,3,0,5,6,6,5,10,2,4,6,5,0,2,2,2,2,2,2,2,2,2,3,0,5,6,6,
    8,10,8,6,5,7,3,2,2,2,2,3,3,2,2,2,2,3,7,11,6,8,10,8,6,5,7,3,2,2,2,2,3,2,2,2,2,2,2,3,7,11,6,8,10,8,6,5,7,3,2,2,2,2,3,2,2,2,2,2,3,7,11,6,
    6,5,6,5,10,2,2,10,2,3,0,0,2,2,2,2,2,2,3,7,11,6,5,6,5,10,2,2,2,10,3,0,0,2,2,2,2,2,2,2,3,7,11,6,5,6,5,10,2,2,10,2,3,0,0,2,2,2,2,2,2,3,7,11,
    11,5,6,7,2,2,2,1,4,11,5,11,7,2,2,2,2,2,2,3,7,11,5,6,7,2,2,2,1,4,11,5,11,7,2,2,2,2,2,2,2,3,7,11,5,6,7,2,2,2,1,4,11,5,11,7,2,2,2,2,2,2,3,7,
};

static SDL_Texture *sCutPat = NULL;

static void DrawCutBackdrop(SDL_Renderer *r)
{
    int ow = 0, oh = 0, x, y;
    float k;
    int tile, ox, oy;
    Uint32 tick = SDL_GetTicks();

    if (sCutPat == NULL) {
        static Uint32 px[64 * 64];
        int i;
        for (i = 0; i < 64 * 64; i++)
            px[i] = sCutPal[sCutPix[i]];
        sCutPat = SDL_CreateTexture(r, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, 64, 64);
        if (sCutPat == NULL)
            return;
        SDL_UpdateTexture(sCutPat, NULL, px, 64 * 4);
        SDL_SetTextureScaleMode(sCutPat, SDL_ScaleModeNearest);
        SDL_SetTextureColorMod(sCutPat, 70, 70, 70);
    }
    SDL_GetRendererOutputSize(r, &ow, &oh);
    if (ow <= 0 || oh <= 0)
        return;
    SDL_SetRenderDrawColor(r, 0, 14, 20, 255);
    SDL_RenderClear(r);
    k = (float)oh / 240.0f; // window pixels per game pixel
    tile = (int)(64.0f * k + 0.5f);
    if (tile < 8)
        tile = 8;
    ox = (int)((float)((tick / 33) % 64) * k);
    oy = ox;
    for (y = -tile; y < oh + tile; y += tile) {
        for (x = -tile; x < ow + tile; x += tile) {
            SDL_Rect d = { x + ox, y + oy, tile, tile };
            SDL_RenderCopy(r, sCutPat, NULL, &d);
        }
    }
}

// Whole-number zoom is for the wide picture. The few screens still shown at 240x160 fill the window's
// height as before: their backdrops are laid out against the window's edges.
static bool IntegerScaleNow(void) { return gPortOptions.integerScale && gPortOptions.aspect != PORT_ASPECT_STRETCH && !NativeScreen(); }

void Port_DrawGame(SDL_Renderer *r, SDL_Texture *tex)
{
    SDL_Rect src = ViewSrcRect();
    bool stretch = gPortOptions.aspect == PORT_ASPECT_STRETCH && !NativeScreen();
    SDL_Rect *dstSrc = &src;
    SDL_Texture *drawTex = tex;
    SDL_Rect sharpSrc;

    SDL_RenderSetIntegerScale(r, SDL_FALSE);
    SDL_RenderSetLogicalSize(r, 0, 0);

    if (NativeScreen() && CutLive() && gPortOptions.aspect == PORT_ASPECT_WIDE) {
        DrawCutBackdrop(r);
    } else if (NativeScreen() && sForceNow && gPortOptions.aspect == PORT_ASPECT_WIDE) {
        // 240x160-only screens (name entry): stretch the picture's outermost columns over the
        // side bars, so the background and the title ribbon reach the window edges
        int ow = 0, oh = 0, gw, gx;
        SDL_GetRendererOutputSize(r, &ow, &oh);
        gw = oh * 3 / 2;
        gx = (ow - gw) / 2;
        if (gx > 0 && sForceNow == 2) {
            // split layout (time records): the left 160 px stay centred, the 80 px portrait
            // panel is pushed to the window's right edge, the gap is filled by stretching
            int cw = oh;       // 160 source px
            int pw = oh * 96 / 160; // 96 source px (160..256)
            SDL_Rect s0 = { 0, 0, 1, 160 }, d0 = { 0, 0, gx + 1, oh };
            SDL_Rect s1 = { 0, 0, 160, 160 }, d1 = { gx, 0, cw, oh };
            SDL_Rect s2 = { 159, 0, 1, 160 }, d2 = { gx + cw - 1, 0, ow - pw - (gx + cw) + 2, oh };
            SDL_Rect s3 = { 160, 0, 96, 160 }, d3 = { ow - pw, 0, pw, oh };
            SDL_RenderSetLogicalSize(r, 0, 0);
            SDL_RenderCopy(r, tex, &s0, &d0);
            SDL_RenderCopy(r, tex, &s2, &d2);
            SDL_RenderCopy(r, tex, &s1, &d1);
            SDL_RenderCopy(r, tex, &s3, &d3);
            return;
        }
        if (gx > 0 && sForceNow == 3) {
            // multiplayer menus: the side bars show a soft blurred copy of the picture, so there is no smear
            if (sBlurTex == NULL) {
                sBlurTex = SDL_CreateTexture(r, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_TARGET, 48, 32);
                if (sBlurTex != NULL)
                    SDL_SetTextureScaleMode(sBlurTex, SDL_ScaleModeLinear);
            }
            if (sBlurTex != NULL) {
                SDL_ScaleMode old = SDL_ScaleModeNearest;
                SDL_Rect nat = { 0, 0, 240, 160 };
                SDL_GetTextureScaleMode(tex, &old);
                SDL_SetTextureScaleMode(tex, SDL_ScaleModeLinear);
                SDL_SetRenderTarget(r, sBlurTex);
                SDL_RenderCopy(r, tex, &nat, NULL);
                SDL_SetRenderTarget(r, NULL);
                SDL_SetTextureScaleMode(tex, old);
                SDL_SetTextureColorMod(sBlurTex, 215, 215, 215);
                SDL_RenderCopy(r, sBlurTex, NULL, NULL);
            }
        } else if (gx > 0) {
            SDL_Rect sl = { 0, 0, 1, 160 }, sr = { 239, 0, 1, 160 };
            SDL_Rect dl = { 0, 0, gx + 1, oh }, dr = { gx + gw - 1, 0, ow - (gx + gw) + 1, oh };
            SDL_RenderCopy(r, tex, &sl, &dl);
            SDL_RenderCopy(r, tex, &sr, &dr);
        }
    } else if (NativeScreen() && gPortOptions.menuFit == 1 && gPortOptions.aspect == PORT_ASPECT_WIDE) {
        // Fill the sides with a soft, darkened copy of the picture so the 3:2 screen
        // sits on a full 16:9 background instead of black bars.
        if (sBlurTex == NULL) {
            sBlurTex = SDL_CreateTexture(r, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_TARGET, 48, 32);
            if (sBlurTex != NULL)
                SDL_SetTextureScaleMode(sBlurTex, SDL_ScaleModeLinear);
        }
        if (sBlurTex != NULL) {
            SDL_ScaleMode old = SDL_ScaleModeNearest;
            SDL_Rect nat = { 0, 0, 240, 160 };
            SDL_GetTextureScaleMode(tex, &old);
            SDL_SetTextureScaleMode(tex, SDL_ScaleModeLinear);
            SDL_SetRenderTarget(r, sBlurTex);
            SDL_RenderCopy(r, tex, &nat, NULL);
            SDL_SetRenderTarget(r, NULL);
            SDL_SetTextureScaleMode(tex, old);
            SDL_SetTextureColorMod(sBlurTex, 120, 120, 120);
            SDL_RenderCopy(r, sBlurTex, NULL, NULL);
        }
    }

    if (gPortOptions.scaling == PORT_SCALING_SHARP && EnsureSharpTarget(r)) {
        // first pass: nearest-neighbour into a big texture
        SDL_SetRenderTarget(r, sSharpTex);
        SDL_SetRenderDrawColor(r, 0, 0, 0, 255);
        SDL_RenderClear(r);
        SDL_RenderCopy(r, tex, NULL, NULL);
        SDL_SetRenderTarget(r, NULL);

        sharpSrc.x = src.x * SHARP_FACTOR;
        sharpSrc.y = 0;
        sharpSrc.w = src.w * SHARP_FACTOR;
        sharpSrc.h = src.h * SHARP_FACTOR;
        dstSrc = &sharpSrc;
        drawTex = sSharpTex;
    }

    if (stretch) {
        SDL_RenderSetLogicalSize(r, 0, 0);
    } else {
        SDL_RenderSetLogicalSize(r, src.w, src.h);
        SDL_RenderSetIntegerScale(r, IntegerScaleNow() ? SDL_TRUE : SDL_FALSE);
    }

    SDL_RenderCopy(r, drawTex, dstSrc, NULL);

    if (gPortOptions.scanlines != 0 && sScanTex != NULL)
        SDL_RenderCopy(r, sScanTex, NULL, NULL);

    if (gPortOptions.lcdGrid && sGridTex != NULL) {
        SDL_Rect gs = { src.x * GRID_FACTOR, 0, src.w * GRID_FACTOR, src.h * GRID_FACTOR };
        SDL_RenderCopy(r, sGridTex, &gs, NULL);
    }
}

static Uint32 sFpsLast = 0;
static int sFpsFrames = 0;
static int sFps = 0;

/* Zone map: runs after the game's own VRAM updates and right before drawing. */
static void PortCourseMapFix(void)
{
    // the sky layer is switched to 512x256 by the zone select, so the game itself
    // writes its 30x20 map with 64 tiles per row
    u16 *m1 = (u16 *)BG_SCREEN_ADDR(28);
    u16 *m0 = (u16 *)BG_SCREEN_ADDR(16);
    int r, c;
    // widen the sky: past tile 29 keep repeating the last two columns, so the grid never
    // goes back to the plain sky colour
    // widen the layer first, then turn every "empty" entry (tile 0 outside the solid-sky
    // palette bank) into a blank tile of our own, so leftovers in VRAM / palettes from the
    // previous screen can never show through
    memset((u8 *)BG_VRAM + 3 * 0x4000 + 511 * 32, 0, 32);
    for (r = 0; r < 20; r++)
        for (c = 30; c < 64; c++)
            m1[r * 64 + c] = m1[r * 64 + 28 + (c & 1)];
    {
        // the solid-sky entry (first entry, tile 0 with the character's palette bank) stays;
        // every other tile-0 entry is "empty"
        u16 sSky = 0xFFFF;
        if ((m1[0] & 0x3FF) == 0 && m1[0] != 0)
            sSky = m1[0];
        if (sSky != 0xFFFF)
            for (r = 0; r < 20; r++)
                for (c = 0; c < 64; c++)
                    if ((m1[r * 64 + c] & 0x3FF) == 0 && m1[r * 64 + c] != sSky)
                        m1[r * 64 + c] = 511;
    }
    // bottom: the plain-colour spike row of the top, upside down, then solid sky colour
    for (c = 0; c < 64; c++) {
        m1[20 * 64 + c] = (u16)(m1[6 * 64 + (c & 1)] ^ 0x0800);
        for (r = 21; r < 32; r++)
            m1[r * 64 + c] = m1[0];
    }
    // sea under the bottom spikes (same role as the map under the top ones)
    for (c = 0; c < 64; c++) {
        m0[20 * 64 + c] = m0[19 * 64 + c];
        m0[21 * 64 + c] = m0[19 * 64 + c];
    }
}

extern u8 gPortShadowSeen, gPortShadowFaceLeft;
extern s16 gPortShadowX, gPortShadowY;
extern u16 gPortShadowSpeed;
extern u8 gPortShadowPrio;
extern u8 gPortShadowBoost;
extern u8 gPortShadowFaceLeft;
extern u8 gPortFxSeen[3];
extern s16 gPortFxX[3], gPortFxY[3];
extern u16 gPortFxRot[3], gPortFxAnim[3];
extern s8 gPortFxVar[3];
static u8 sFxSeen[3];
static s16 sFxX[3], sFxY[3];
static u16 sFxRot[3], sFxAnim[3];
static s8 sFxVar[3];
static u32 sShBodySpeed, sShBodyPhase;
static u16 sShBldCnt, sShBldY, sShDispCnt;
extern u16 gPortShadowRot, gPortShadowAnim;
extern s8 gPortShadowVariant;
static u8 sShBodySeen, sShBodyLeft;
static s16 sShBodyX, sShBodyY;
static u8 sNameSeen;
static s16 sNameBox[4];
static u16 sShBodyRot, sShBodyAnim;
static s8 sShBodyVar;
// Just before the frame is drawn (after the game copied its registers): a screen whose BG0 map repeats across the
// widescreen view can limit BG0 to one column range with window 0
void Port_PreDraw(void)
{
    if (gPortBg0ClipX1 > gPortBg0ClipX0) {
        REG_WIN0H = WIN_RANGE(gPortBg0ClipX0, gPortBg0ClipX1);
        REG_WIN0V = WIN_RANGE(0, DISPLAY_HEIGHT);
        REG_WININ = (REG_WININ & ~0x3Fu) | 0x3F; // inside: every layer, and the screen fade's effects
        REG_WININ &= ~0x100u; // window 1 (the screen fade's, if on): no BG0
        REG_WINOUT = (REG_WINOUT & ~0x3Fu) | 0x3E; // outside both: everything but BG0
        REG_DISPCNT |= DISPCNT_WIN0_ON;
    }
    gPortBg0ClipX0 = gPortBg0ClipX1 = 0;
}

void Port_FrameTick(void)
{
    if (gPortCourseFix) {
        PortCourseMapFix();
        gPortCourseFix = 0;
    }
    if (gPortBlank > 0) gPortBlank--;
    sWideNow = gPortWideScreen;
    gPortWideScreen = 0;
    gPortSprNowX = gPortSprShiftX;
    gPortSprNowY = gPortSprShiftY;
    gPortSprShiftX = gPortSprShiftY = 0;
    sCharInfoNow = gPortCharInfo;
    sShBodySeen = gPortShadowSeen;
    sShBodyX = gPortShadowX;
    sShBodyY = gPortShadowY;
    sShBodyRot = gPortShadowRot;
    sShBodyAnim = gPortShadowAnim;
    sShBodyVar = gPortShadowVariant;
    sShBodyLeft = gPortShadowFaceLeft;
    {
        int fi;
        for (fi = 0; fi < 3; fi++) {
            sFxSeen[fi] = gPortFxSeen[fi];
            sFxX[fi] = gPortFxX[fi];
            sFxY[fi] = gPortFxY[fi];
            sFxRot[fi] = gPortFxRot[fi];
            sFxAnim[fi] = gPortFxAnim[fi];
            sFxVar[fi] = gPortFxVar[fi];
            gPortFxSeen[fi] = 0;
        }
    }
    gPortShadowSeen = 0;
    gPortShadowRot = 0;
    sShBodySpeed = gPortShadowSpeed;
    // the values the renderer really uses this frame (the hardware registers, not the game's copies)
    sShBldCnt = REG_BLDCNT;
    sShBldY = REG_BLDY;
    sShDispCnt = REG_DISPCNT;
    if (sShBodySeen)
        sShBodyPhase += (sShBodySpeed > 32 ? 32 : sShBodySpeed < 12 ? 12 : sShBodySpeed); // never still: some stage animations (the corkscrew) report speed 0
    sZsSeen = gPortZsSeen;
    memcpy(sZsXY, gPortZsXY, sizeof(sZsXY));
    gPortZsSeen = 0;
    sShadowSeen = gPortHideSeen;
    memcpy(sShadowXY, gPortHideXY, sizeof(sShadowXY));
    sShadowAlphaNow = gPortShadowAlpha;
    sShadowPopNow = gPortShadowPop;
    sShadowScaleNow = gPortHideScale;
    gPortHideScale = 256;
    gPortHideSeen = 0;
    {
        extern s16 gPortNameBox[4];
        extern u8 gPortNameSeen;
        sNameSeen = gPortNameSeen;
        memcpy(sNameBox, gPortNameBox, sizeof(sNameBox));
        gPortNameSeen = 0;
    }
    sZoneInfoNow = gPortZoneInfo;
    gPortZoneInfo = 0;
    gPortSceneZone = sZoneInfoNow;
    if (sZoneInfoNow) {
        gPortSceneGnd = (gPortSceneGnd + 8) & 0xFFFFF;
        gPortSceneFar = (gPortSceneFar + 5) & 0xFFFFF;
    }
    sCharLockedNow = gPortCharLocked;
    gPortCharInfo = 0;
    sReadyNow = gPortWideReady;
    gPortWideReady = 0;
    sForceNow = gPortForceNative;
    gPortForceNative = 0;
    sTrShadowNow = gPortTrShadow;
    gPortTrShadow = 0;
    sTrShadowXY[0] = gPortTrShadowXY[0];
    sTrShadowXY[1] = gPortTrShadowXY[1];
    gPortMirrorNow = gPortMirrorBgs;
    gPortMirrorBgs = 0;
    gPortImgBgNow = gPortImgBgs;
    gPortImgBgs = 0;
    sHudLiveNow = gPortHudLive;
    sShLifeNow = gPortShadowLife;
    gPortShadowLife = 0;
    sStageUiNow = gPortStageUi;
    gPortStageUi = 0;
    gPortHudLive = 0;
    gPortHwTextLayout = (gGameStageTask == NULL && !sWideNow && !CutLive()) ? 1 : 0;
#if (GAME == GAME_SA2)
    if (!CutLive())
        gPortDlgBand = 0;
    if (!sWideNow)
        gPortLensClip = 0;
    gPortTA53Clip = ((gGameStageTask != NULL || gPortOverFade) && gCurrentLevel == LEVEL_INDEX(ZONE_FINAL, ACT_TRUE_AREA_53)) ? 1 : 0;
    gPortTA53ShiftX = (gPortTA53Clip && !CutLive()) ? (DISPLAY_WIDTH - 240) / 2 : 0;
    gPortTA53ShiftY = (gPortTA53Clip && !CutLive()) ? (DISPLAY_HEIGHT - 160) / 2 : 0;
    {
        const Uint8 *ks = SDL_GetKeyboardState(NULL);
        gPortDbgHide = 0;
        if (gPortTA53Clip) {
            if (ks[SDL_SCANCODE_7]) gPortDbgHide |= 0x01;
            if (ks[SDL_SCANCODE_8]) gPortDbgHide |= 0x02;
            if (ks[SDL_SCANCODE_9]) gPortDbgHide |= 0x04;
            if (ks[SDL_SCANCODE_0]) gPortDbgHide |= 0x10;
        }
    }
#endif
    Uint32 now = SDL_GetTicks();
    sFpsFrames++;
    if (now - sFpsLast >= 1000) {
        sFps = (int)((Uint32)sFpsFrames * 1000u / (now - sFpsLast));
        sFpsFrames = 0;
        sFpsLast = now;
    }
}

/* ------------------------------------------------------------------------- */
/* Menu model                                                                */
/* ------------------------------------------------------------------------- */

struct MenuItem {
    const char *label;
    u8 *value; // NULL => action
    u8 min, max;
    const char *const *names;
    const char *desc;
    void (*action)(void);
};

struct MenuPage {
    const char *title;
    const struct MenuItem *items;
    int count;
    const char *const *notes; // optional, NULL terminated
    int kind;                 // 0 = normal items, 1 = keyboard bindings, 2 = gamepad bindings, 3 = both (row 0 picks the device)
};

static const char *const sOffOn[] = { "OFF", "ON" };
static const char *const sMenuFit[] = { "WIDE (AS IS)", "3:2 + FILL", "3:2 + BLACK" };
static const char *const sWindowSizes[] = { "1X", "2X", "3X", "4X", "5X", "6X" };
static const char *const sScalings[] = { "PIXEL PERFECT", "SMOOTH", "SHARP" };
static const char *const sScanlineNames[] = { "OFF", "LIGHT", "MEDIUM", "STRONG" };
static const char *const sColorNames[] = { "ORIGINAL", "GBA LCD", "VIVID", "GRAYSCALE" };
static const char *const sBrightNames[] = { "60%", "70%", "80%", "90%", "100%", "110%", "120%", "130%", "140%" };
static const char *const sVolumeNames[] = { "0% (MUTE)", "10%", "20%", "30%", "40%", "50%", "60%", "70%", "80%", "90%", "100%", "125%", "150%", "200%", "250%", "300%" };
static const char *const sPowerNames[] = { "NORMAL", "FAST", "MAX" };

static void ResetDisplay(void)
{
    gPortOptions.fullscreen = 0;
    gPortOptions.windowScale = 3;
    gPortOptions.aspect = PORT_ASPECT_WIDE;
    gPortOptions.scaling = PORT_SCALING_PIXEL;
    gPortOptions.integerScale = 0;
    gPortOptions.vsync = 1;
    gPortOptions.showFps = 0;
    gPortOptions.menuFit = 2;
    gPortOptions.scanlines = 0;
    gPortOptions.lcdGrid = 0;
    gPortOptions.colorMode = PORT_COLOR_ORIGINAL;
    gPortOptions.brightness = PORT_BRIGHTNESS_DEFAULT;
}

static const struct MenuItem sDisplayItems[] = {
    { "FULLSCREEN", &gPortOptions.fullscreen, 0, 1, sOffOn, "ALT+ENTER ALSO TOGGLES THIS.", NULL },
    { "WINDOW SIZE", &gPortOptions.windowScale, 1, 6, sWindowSizes, "SIZE OF THE WINDOW WHEN NOT IN FULLSCREEN.", NULL },
    { "SCALING", &gPortOptions.scaling, 0, 2, sScalings, "SHARP KEEPS PIXELS CRISP BUT SMOOTHS THE EDGES.", NULL },
    { "INTEGER SCALE", &gPortOptions.integerScale, 0, 1, sOffOn, "WHOLE-NUMBER ZOOM: EVERY PIXEL THE SAME SIZE, WITH BLACK BORDERS.", NULL },
    { "VSYNC", &gPortOptions.vsync, 0, 1, sOffOn, "TURN OFF IF THE GAME FEELS LAGGY.", NULL },
    { "SCANLINES", &gPortOptions.scanlines, 0, 3, sScanlineNames, "DARK LINES BETWEEN ROWS OF PIXELS (LOOKS BEST AT 3X+).", NULL },
    { "LCD GRID", &gPortOptions.lcdGrid, 0, 1, sOffOn, "FAINT GRID BETWEEN PIXELS, LIKE A HANDHELD SCREEN.", NULL },
    { "COLOR", &gPortOptions.colorMode, 0, 3, sColorNames, "GBA LCD IMITATES THE ORIGINAL SCREEN'S COLORS.", NULL },
    { "RESET DISPLAY", NULL, 0, 0, NULL, "BACK TO THE DEFAULT DISPLAY AND PICTURE SETTINGS.", ResetDisplay },
};

static const char *const sMixNames[] = { "0%", "10%", "20%", "30%", "40%", "50%", "60%", "70%", "80%", "90%", "100%" };

static void ResetSound(void)
{
    gPortOptions.volume = 13;
    gPortOptions.musicVol = 10;
    gPortOptions.sfxVol = 10;
    gPortOptions.muteUnfocused = 0;
}

static const struct MenuItem sSoundItems[] = {
    { "MASTER VOLUME", &gPortOptions.volume, 0, 15, sVolumeNames, "OVERALL GAME VOLUME. ABOVE 100% BOOSTS A QUIET MIX.", NULL },
    { "MUSIC VOLUME", &gPortOptions.musicVol, 0, 10, sMixNames, "VOLUME OF THE MUSIC ONLY.", NULL },
    { "SFX VOLUME", &gPortOptions.sfxVol, 0, 10, sMixNames, "VOLUME OF THE SOUND EFFECTS ONLY.", NULL },
    { "MUTE IN BACKGROUND", &gPortOptions.muteUnfocused, 0, 1, sOffOn, "SILENCE THE GAME WHILE ITS WINDOW IS NOT IN FOCUS.", NULL },
    { "RESET SOUND", NULL, 0, 0, NULL, "BACK TO THE DEFAULT VOLUMES.", ResetSound },
};


static const char *const sSpeedoSides[] = { "BOTTOM RIGHT", "BOTTOM LEFT" };
static const char *const sSpeedoModes[] = { "OFF", "NUMBER", "NUMBER + BAR", "ROUND DIAL" };
static const char *const sSpeedoUnits[] = { "KM/H", "MPH", "PX/SEC" };

#if (GAME == GAME_SA2)
static void ResetGameplay(void)
{
    gPortOptions.dropDash = 0;
    gPortOptions.dropDashPower = 1;
    gPortOptions.boost = 0;
    gPortOptions.boostPower = 1;
    gPortOptions.airBoost = 0;
    gPortOptions.stomp = 0;
    gPortOptions.peelOut = 0;
    gPortOptions.spRings = 7;
    gPortOptions.keepOnDeath = 0;
    gPortOptions.rumble = 0;
}

static const char *const sSpRingNames[] = { "1", "2", "3", "4", "5", "6", "7" };

int Port_SpRingsRequired(void) { return (gPortOptions.spRings >= 1 && gPortOptions.spRings <= 7) ? gPortOptions.spRings : 7; }

static const struct MenuItem sGameplayItems[] = {
    { "DROP DASH", &gPortOptions.dropDash, 0, 1, sOffOn, "SONIC ONLY. JUMP, PRESS JUMP AGAIN AND HOLD IT, THEN LAND.", NULL },
    { "PEEL OUT", &gPortOptions.peelOut, 0, 1, sOffOn, "STAND STILL, HOLD R (D KEY), THEN LET GO TO SHOOT FORWARD.", NULL },
    { "BOOST", &gPortOptions.boost, 0, 1, sOffOn, "HOLD THE L BUTTON (S KEY) TO BOOST. THE GAUGE FILLS WITH RINGS AND ENEMIES.", NULL },
    { "BOOST SPEED", &gPortOptions.boostPower, 0, 2, sPowerNames, "TOP SPEED WHILE THE BOOST IS HELD.", NULL },
    { "SPECIAL RINGS", &gPortOptions.spRings, 1, 7, sSpRingNames, "SPECIAL RINGS NEEDED IN AN ACT TO ENTER THE SPECIAL STAGE. THE ORIGINAL IS 7.", NULL },
    { "RESET GAMEPLAY", NULL, 0, 0, NULL, "BACK TO THE ORIGINAL GAME: EXTRA MOVES OFF, 7 SPECIAL RINGS.", ResetGameplay },
};

static const char *const sGameplayNotes[] = {
    "NOT USED IN MULTIPLAYER MODES.",
    "THE BOOST GAUGE FILLS WITH RINGS AND DEFEATED ENEMIES.",
    NULL,
};



static const struct MenuItem sHudItems[] = {
    { "SPEEDOMETER", &gPortOptions.speedo, 0, 3, sSpeedoModes, "SHOWS YOUR CURRENT SPEED DURING A STAGE.", NULL },
    { "SPEED UNITS", &gPortOptions.speedoUnits, 0, 2, sSpeedoUnits, "KM/H AND MPH ARE JUST A SCALE, PX/SEC IS THE REAL SPEED.", NULL },
    { "SPEEDO POSITION", &gPortOptions.speedoSide, 0, 1, sSpeedoSides, "WHERE THE SPEEDOMETER IS DRAWN.", NULL },
};
#endif


static const char *const sGameSpeeds[] = { "25%", "50%", "75%", "100%", "150%", "200%", "300%" };
static const double sGameSpeedTable[] = { 0.25, 0.5, 0.75, 1.0, 1.5, 2.0, 3.0 };

double Port_GameSpeed(void)
{
    return sGameSpeedTable[gPortOptions.dbgSpeed < 7 ? gPortOptions.dbgSpeed : 3];
}

#if (GAME == GAME_SA2)
extern void LoadCompletedSaveGame(void);
static void UnlockEverything(void)
{
    LoadCompletedSaveGame(); // the game's own "everything done" save: every zone, boss, emerald, extra
    LOADED_SAVE->unlockedCharacters |= 0x1f;
    WriteSaveGame();
}
#endif

static void TestRumble(void)
{
    Port_Rumble(100, 100, 600);
}

static void ResetDebug(void)
{
    gPortOptions.dbgSpeed = 3;
    gPortOptions.dbgGod = 0;
    gPortOptions.dbgBossKill = 0;
    gPortOptions.dbgRings = 0;
    gPortOptions.dbgLives = 0;
    gPortOptions.dbgInfo = 0;
    gPortOptions.dbgSonicExe = 0;
}

#if (GAME == GAME_SA2)
static void PlayScene(int k)
{
    sMenuOpen = false;
    paused = sMenuPrevPaused;
    lastGameTime = (double)SDL_GetPerformanceCounter();
    SaveConfig();
    TasksDestroyAll();
    // The title screen (where this menu runs) has H-Blank/V-Blank effects registered that point into its own, now freed,
    // task data. Switch them off before the scene runs, or the next scanline reads freed memory (crash on PC).
    gNumHBlankCallbacks = 0;
    gNumVBlankCallbacks = 0;
    gNumHBlankIntrs = 0;
    gFlags &= ~(FLAGS_EXECUTE_HBLANK_CALLBACKS | FLAGS_EXECUTE_VBLANK_CALLBACKS | FLAGS_EXECUTE_HBLANK_COPY);
    gHBlankCopyTarget = NULL;
    gHBlankCopySize = 0;
    gBgOffsetsHBlankPrimary = gBgOffsetsBuffer[0];
    gBgOffsetsHBlankSecondary = gBgOffsetsBuffer[1];
    PAUSE_BACKGROUNDS_QUEUE();
    gBgSpritesCount = 0;
    PAUSE_GRAPHICS_QUEUE();
    gGameStageTask = NULL;
    switch (k) {
        case 0:
            gCurrentLevel = LEVEL_INDEX(ZONE_FINAL, ACT_TRUE_AREA_53) + 1;
            CreateExtraEndingFallCutScene();
            break;
        case 1:
            gCurrentLevel = LEVEL_INDEX(ZONE_FINAL, ACT_1) + 1;
            CreateFinalEndingFallCutScene();
            break;
        case 2: CreateCreditsCutScene(CREDITS_VARIANT_EXTRA_ENDING, 0, 0); break;
        case 3: CreateCreditsCutScene(CREDITS_VARIANT_FINAL_ENDING, 0, 0); break;
        case 4:
            // these scenes end by opening the course select: give it a valid stage and character
            if (gSelectedCharacter < 0 || gSelectedCharacter > 4)
                gSelectedCharacter = 0;
            gCurrentLevel = LEVEL_INDEX(ZONE_1, ACT_1);
            CreateMissingChaosEmaraldsCutScene();
            break;
        default:
            if (gSelectedCharacter < 0 || gSelectedCharacter > 4)
                gSelectedCharacter = 0;
            gCurrentLevel = LEVEL_INDEX(ZONE_1, ACT_1);
            if (k == 5)
                CreateCreamUnlockCutScene();
            else if (k == 6)
                CreateTailsUnlockCutScene();
            else
                CreateKnucklesUnlockCutScene();
            break;
    }
}

/* ------------------------------------------------------------------------- */
/* Animation viewer (debug): Sonic's real game animations next to SHADOW's frames from the sheet */
/* ------------------------------------------------------------------------- */
#include "constants/sa2/animations.h"
#include "port_shadow_anim.h"
#include "port_shadow_life.h"
#include "platform/port_shadow_raster.h"

#define AV_SONIC_X 150
#define AV_SHADOW_X 274
#define AV_SONIC_FEET 14 // his sprite is centred on the body: the feet are this far below the sprite position
#define SH_DROP 1 // SHADOW is drawn this much lower than the placement above
#define AV_GROUND_Y 112 // game coordinates of the feet line (added to the view shift when drawn)

struct AvEntry {
    const char *name;
    u16 anim;
    s8 variant;
    u8 set; // SHADOW clip that fits it best (SHC_*)
};
#define AVA(a) SA2_ANIM_CHAR(a, CHARACTER_SONIC)
static const struct AvEntry sAvList[] = {
    { "IDLE", AVA(SA2_CHAR_ANIM_IDLE), 0, SHC_IDLE },
    { "TAUNT", AVA(SA2_CHAR_ANIM_TAUNT), 0, SHC_TAUNT },
    { "CROUCH", AVA(SA2_CHAR_ANIM_CROUCH), 0, SHC_CROUCH },
    { "WALK 0", AVA(SA2_CHAR_ANIM_WALK), 0, SHC_POSE_WALK_0 },
    { "WALK 1", AVA(SA2_CHAR_ANIM_WALK), 1, SHC_POSE_WALK_1 },
    { "WALK 2 (BOUNCE)", AVA(SA2_CHAR_ANIM_WALK), 2, SHC_WALK2 },
    { "WALK 3", AVA(SA2_CHAR_ANIM_WALK), 3, SHC_POSE_WALK_3 },
    { "WALK 4", AVA(SA2_CHAR_ANIM_WALK), 4, SHC_POSE_WALK_4 },
    { "WALK 5", AVA(SA2_CHAR_ANIM_WALK), 5, SHC_POSE_WALK_4 },
    { "TURN SLOW", AVA(SA2_CHAR_ANIM_5), 0, SHC_POSE_TURN_SLOW },
    { "TURN AFTER BRAKE", AVA(SA2_CHAR_ANIM_6), 0, SHC_POSE_TURN_AFTER_BRAKE },
    { "BRAKE", AVA(SA2_CHAR_ANIM_BRAKE), 0, SHC_POSE_BRAKE },
    { "BRAKE GOAL", AVA(SA2_CHAR_ANIM_BRAKE_GOAL), 0, SHC_POSE_BRAKE },
    { "SPIN DASH", AVA(SA2_CHAR_ANIM_SPIN_DASH), 0, SHC_SPINCHARGE },
    { "SPIN ATTACK", AVA(SA2_CHAR_ANIM_SPIN_ATTACK), 0, SHC_POSE_SPIN_ATTACK },
    { "JUMP 1", AVA(SA2_CHAR_ANIM_JUMP_1), 0, SHC_JUMPBALL },
    { "JUMP 2", AVA(SA2_CHAR_ANIM_JUMP_2), 0, SHC_JUMPBALL },
    { "HIT GROUND", AVA(SA2_CHAR_ANIM_HIT_GROUND), 0, SHC_POSE_HIT_GROUND },
    { "FALLING", AVA(SA2_CHAR_ANIM_FALLING_VULNERABLE), 0, SHC_POSE_FALLING },
    { "BOOSTLESS ATTACK", AVA(SA2_CHAR_ANIM_BOOSTLESS_ATTACK), 0, SHC_POSE_BOOSTLESS_ATTACK },
    { "AIR ATTACK", AVA(SA2_CHAR_ANIM_AIR_ATTACK), 0, SHC_POSE_AIR_ATTACK },
    { "BOOST ATTACK", AVA(SA2_CHAR_ANIM_BOOST_ATTACK), 0, SHC_ROLL },
    { "INSTA SHIELD 1", AVA(SA2_CHAR_ANIM_INSTA_SHIELD_1), 0, SHC_POSE_INSTA_SHIELD_1 },
    { "INSTA SHIELD 2", AVA(SA2_CHAR_ANIM_INSTA_SHIELD_2), 0, SHC_POSE_INSTA_SHIELD_1 },
    { "FORWARD THRUST", AVA(SA2_CHAR_ANIM_19), 0, SHC_POSE_FORWARD_THRUST },
    { "HIT", AVA(SA2_CHAR_ANIM_HIT), 0, SHC_POSE_HIT },
    { "HIT STUNNED", AVA(SA2_CHAR_ANIM_HIT), 1, SHC_POSE_HIT_STUNNED },
    { "DEAD", AVA(SA2_CHAR_ANIM_DEAD), 0, SHC_DEAD },
    { "TRICK UP", AVA(SA2_CHAR_ANIM_TRICK_UP), 0, SHC_POSE_TRICK_UP },
    { "TRICK FORWARD", AVA(SA2_CHAR_ANIM_TRICK_SIDE), 0, SHC_POSE_TRICK_FORWARD },
    { "GOAL BRAKE", AVA(SA2_CHAR_ANIM_GOAL_BRAKE), 0, SHC_POSE_GOAL_BRAKE },
    { "ACT CLEAR", AVA(SA2_CHAR_ANIM_ACT_CLEAR), 0, SHC_POSE_ACT_CLEAR },
    { "BEFORE COUNTDOWN", AVA(SA2_CHAR_ANIM_BEFORE_COUNTDOWN), 0, SHC_POSE_BEFORE_COUNTDOWN },
    { "COUNTDOWN READY", AVA(SA2_CHAR_ANIM_BEFORE_COUNTDOWN), 1, SHC_CROUCH },
    { "GOAL BRAKE B", AVA(SA2_CHAR_ANIM_GOAL_BRAKE), 1, SHC_POSE_GOAL_BRAKE_B },
    { "ACT CLEAR B", AVA(SA2_CHAR_ANIM_33), 0, SHC_POSE_ACT_CLEAR_B },
    { "ACT CLEAR C", AVA(SA2_CHAR_ANIM_34), 0, SHC_POSE_ACT_CLEAR_C },
    { "CLEAR (BOSS)", AVA(SA2_CHAR_ANIM_35), 0, SHC_POSE_CLEAR_BOSS },
    { "LOOK UP", AVA(SA2_CHAR_ANIM_CUTSCENE_LOOK_UP), 0, SHC_POSE_LOOK_UP },
    { "CATCHING CREAM", AVA(SA2_CHAR_ANIM_37), 0, SHC_THRUST },
    { "TRICK BACK", AVA(SA2_CHAR_ANIM_50), 0, SHC_POSE_TRICK_BACK },
    { "TRICK DOWN", AVA(SA2_CHAR_ANIM_51), 0, SHC_POSE_TRICK_DOWN },
    { "SPRING", AVA(SA2_CHAR_ANIM_52), 0, SHC_POSE_SPRING },
    { "SPRING 2", AVA(SA2_CHAR_ANIM_53), 0, SHC_POSE_SPRING_2 },
    { "RAMP / DASH RING", AVA(SA2_CHAR_ANIM_54), 0, SHC_POSE_RAMP_DASH_RING }, // the same pose as the springs
    { "MUSIC PLANT SPRING", AVA(SA2_CHAR_ANIM_SPRING_MUSIC_PLANT), 0, SHC_POSE_SPRING },
    { "GRINDING", AVA(SA2_CHAR_ANIM_GRINDING), 0, SHC_POSE_GRINDING },
    { "GRIND JUMP OFF", AVA(SA2_CHAR_ANIM_56), 0, SHC_POSE_GRIND_JUMP_OFF },
    { "UNUSED 57", AVA(SA2_CHAR_ANIM_57), 0, SHC_POSE_UNUSED_57 },
    { "IN WHIRLWIND", AVA(SA2_CHAR_ANIM_IN_WHIRLWIND), 0, SHC_POSE_IN_WHIRLWIND },
    { "GRABBING HANDLE A", AVA(SA2_CHAR_ANIM_GRABBING_HANDLE_A), 0, SHC_POSE_GRABBING_HANDLE_A },
    { "GRABBING HANDLE B", AVA(SA2_CHAR_ANIM_GRABBING_HANDLE_B), 0, SHC_POSE_GRABBING_HANDLE_A },
    { "HANGING", AVA(SA2_CHAR_ANIM_HANGING), 0, SHC_POSE_HANGING },
    { "WINDUP STICK", AVA(SA2_CHAR_ANIM_WINDUP_STICK_UPDOWN), 0, SHC_POSE_WINDUP_STICK },
    { "WINDUP STICK TURN", AVA(SA2_CHAR_ANIM_WINDUP_STICK_SINGLE_TURN_UPDOWN), 0, SHC_POSE_WINDUP_STICK_TURN },
    { "TURNAROUND BAR", AVA(SA2_CHAR_ANIM_TURNAROUND_BAR), 0, SHC_POSE_TURNAROUND_BAR },
    { "NOTE BLOCK", AVA(SA2_CHAR_ANIM_NOTE_BLOCK), 0, SHC_POSE_SPRING },
    { "FLUTE EXHAUST", AVA(SA2_CHAR_ANIM_FLUTE_EXHAUST), 0, SHC_POSE_FLUTE_EXHAUST },
    { "CORKSCREW", AVA(SA2_CHAR_ANIM_68), 0, SHC_TUBE },
    { "CORKSCREW 3D", AVA(SA2_CHAR_ANIM_69), 0, SHC_TUBE },
    { "CURLED IN AIR", AVA(SA2_CHAR_ANIM_70), 0, SHC_CURL },
    { "LAUNCHER", AVA(SA2_CHAR_ANIM_71), 0, SHC_ROLL },
    { "POLE", AVA(SA2_CHAR_ANIM_72), 0, SHC_POSE_POLE },
    { "WALL RUN", AVA(SA2_CHAR_ANIM_73), 0, SHC_TUBE }, // the half pipe wall: the same tumbling frames as the forest tube
    { "ICE SLIDE", AVA(SA2_CHAR_ANIM_75), 0, SHC_POSE_ICE_SLIDE },
};
#define AV_COUNT ((int)(sizeof(sAvList) / sizeof(sAvList[0])))

typedef struct {
    Sprite s;
} AnimViewTask;

// the clips that are drawn around the body centre (balls and tumbles) instead of standing on the feet line
static bool AvCentred(int clip)
{
    if (SHA_CLIP_TIMING[clip][0])
        return SHA_CLIP_TIMING[clip][1] != 0;
    return clip == SHC_TUBE || clip == SHC_SPINCHARGE || clip == SHC_ROLL || clip == SHC_JUMPBALL || clip == SHC_CURL || clip == SHC_HIT
        || clip == SHC_DEAD || clip == SHC_TRICK || clip == SHC_FALL || clip == SHC_THRUST;
}
// where a clip frame goes: (x, y) is the game position of Sonic's sprite; returns the destination box and, through pivot, that position inside it
static void AvPlaceFrame(int clip, int frame, int x, int y, int sc16, bool flip, SDL_Rect *src, SDL_Rect *dst)
{
    const short *f = &SHA_FRAMES[SHA_CLIP_IDX[SHA_CLIPS[clip].first + frame] * SHA_FRAME_FIELDS];
    int w = f[2] * sc16 / 16, h = f[3] * sc16 / 16;
    int ax = f[4] * sc16 / 16;
    src->x = f[0]; src->y = f[1]; src->w = f[2]; src->h = f[3];
    dst->w = w;
    dst->h = h;
    if (SHA_CLIP_MIRROR[SHA_CLIPS[clip].first + frame])
        flip = !flip;
    dst->x = flip ? x - (w - ax) : x - ax;
    dst->y = (AvCentred(clip) ? y - f[6] * sc16 / 16 : y + AV_SONIC_FEET - f[5] * sc16 / 16) + SH_DROP;
}
// whether a frame is drawn flipped: the character's facing, turned over again for frames drawn mirrored
static bool AvFrameFlip(int clip, int frame, bool flip)
{
    return SHA_CLIP_MIRROR[SHA_CLIPS[clip].first + frame] ? !flip : flip;
}
// the frame of a timed clip this many milliseconds in: it plays through once, then loops from its loop frame on
// (a loop frame past the last one: it stays on its last frame)
static int AvFrameAtMs(int clip, u32 ms)
{
    const short *d = &SHA_CLIP_MS[SHA_CLIPS[clip].first];
    int n = SHA_CLIPS[clip].count, loopFrom = SHA_CLIP_TIMING[clip][2], i;
    u32 total = 0, head = 0;
    for (i = 0; i < n; i++) {
        total += (u32)d[i];
        if (i < loopFrom)
            head += (u32)d[i];
    }
    if (total == 0)
        return 0;
    if (ms >= total) {
        if (loopFrom >= n)
            return n - 1;
        ms = loopFrom > 0 ? head + (ms - total) % (total - head) : ms % total;
    }
    for (i = 0; i < n; i++) {
        if (ms < (u32)d[i])
            return i;
        ms -= (u32)d[i];
    }
    return n - 1;
}

static bool sAvLive = false;
static int sAvIdx, sAvSet, sAvFrame, sAvTick, sAvScaleIdx, sAvSpeedIdx;
static bool sAvPaused;
static bool sAvSync = true;           // SHADOW's frames follow Sonic's animation loop
static int sAvSonicTicks, sAvLoopTicks, sAvPrevCursor; // game frames into Sonic's loop, length of one loop (0 = not measured yet)
static u32 sAvMs3; // time into a timed clip, in thirds of a millisecond (a game frame is 50)
static const int sAvScale16[] = { 16, 18, 20, 22, 14, 12 }; // shadow size in 16ths
static const int sAvSpeedTicks[] = { 4, 2, 3, 6, 8 };       // game frames per sheet frame

static void AvApplySonic(Sprite *s)
{
    s->graphics.anim = sAvList[sAvIdx].anim;
    s->variant = sAvList[sAvIdx].variant;
    s->prevVariant = -1;
    s->animCursor = 0;
    s->qAnimDelay = 0;
    sAvSet = sAvList[sAvIdx].set;
    sAvFrame = 0;
    sAvTick = 0;
    sAvMs3 = 0;
    sAvSonicTicks = 0;
    sAvLoopTicks = 0;
    sAvPrevCursor = 0;
}

static void TaskDestructor_AnimViewer(Task *t)
{
    AnimViewTask *av = TASK_DATA(t);
    VramFree(av->s.graphics.dest);
    sAvLive = false;
}

static void Task_AnimViewer(void)
{
    AnimViewTask *av = TASK_DATA(gCurTask);
    Sprite *s = &av->s;
    int step = 0;

    gPortWideScreen = 1;
    gPortMirrorBgs = 0;
    gPortSprShiftX = 0;
    gPortSprShiftY = (DISPLAY_HEIGHT - 160) / 2;
    gBgPalette[0] = RGB16(5, 9, 18);
    gFlags |= FLAGS_UPDATE_BACKGROUND_PALETTES;

    if (gPressedKeys & B_BUTTON) {
        TaskDestroy(gCurTask);
        gNumHBlankCallbacks = 0;
        gNumVBlankCallbacks = 0;
        PAUSE_BACKGROUNDS_QUEUE();
        gBgSpritesCount = 0;
        PAUSE_GRAPHICS_QUEUE();
        CreateTitleScreenAndSkipIntro();
        return;
    }
    if (gPressedKeys & A_BUTTON)
        sAvPaused = !sAvPaused;
    if (gPressedKeys & START_BUTTON)
        sAvScaleIdx = (sAvScaleIdx + 1) % (int)(sizeof(sAvScale16) / sizeof(sAvScale16[0]));
    if (gPressedKeys & SELECT_BUTTON)
        sAvSync = !sAvSync;
    if (gPressedKeys & DPAD_RIGHT) {
        sAvIdx = (sAvIdx + 1) % AV_COUNT;
        AvApplySonic(s);
    }
    if (gPressedKeys & DPAD_LEFT) {
        sAvIdx = (sAvIdx + AV_COUNT - 1) % AV_COUNT;
        AvApplySonic(s);
    }
    if (gPressedKeys & DPAD_DOWN) {
        sAvSet = (sAvSet + 1) % SHA_NUM_CLIPS;
        sAvFrame = 0;
        sAvTick = 0;
        sAvMs3 = 0;
    }
    if (gPressedKeys & DPAD_UP) {
        sAvSet = (sAvSet + SHA_NUM_CLIPS - 1) % SHA_NUM_CLIPS;
        sAvFrame = 0;
        sAvTick = 0;
        sAvMs3 = 0;
    }
    if (gPressedKeys & R_BUTTON)
        step = 1;
    if (gPressedKeys & L_BUTTON)
        step = -1;

    s->x = AV_SONIC_X;
    s->y = AV_GROUND_Y - AV_SONIC_FEET;
    if (!sAvPaused || step > 0)
        UpdateSpriteAnimation(s);
    DisplaySprite(s);

    if (!sAvPaused) {
        int n = SHA_CLIPS[sAvSet].count;
        sAvSonicTicks++;
        if ((int)s->animCursor < sAvPrevCursor && sAvSonicTicks > 2) {
            // Sonic's animation started over: so does SHADOW's, and the length of the loop is known now
            sAvLoopTicks = sAvSonicTicks;
            sAvSonicTicks = 0;
            sAvFrame = 0;
            sAvTick = 0;
        }
        sAvPrevCursor = (int)s->animCursor;
        if (SHA_CLIP_TIMING[sAvSet][0]) {
            sAvMs3 += 50;
            sAvFrame = AvFrameAtMs(sAvSet, sAvMs3 / 3);
        } else if (sAvSync && sAvLoopTicks > 0) {
            sAvFrame = sAvSonicTicks * n / sAvLoopTicks;
        } else if (++sAvTick >= sAvSpeedTicks[sAvSpeedIdx]) {
            sAvTick = 0;
            sAvFrame++;
        }
    } else if (step != 0) {
        sAvFrame += step;
    }
    {
        int n = SHA_CLIPS[sAvSet].count;
        sAvFrame = ((sAvFrame % n) + n) % n;
        if (step != 0 && SHA_CLIP_TIMING[sAvSet][0]) {
            // stepped by hand: the clock goes to the start of that frame, so playing on continues from it
            int i;
            sAvMs3 = 0;
            for (i = 0; i < sAvFrame; i++)
                sAvMs3 += (u32)SHA_CLIP_MS[SHA_CLIPS[sAvSet].first + i] * 3;
        }
    }
}

void Port_StartAnimViewer(void)
{
    Task *t;
    AnimViewTask *av;
    Sprite *s;

    TasksDestroyAll();
    gNumHBlankCallbacks = 0;
    gNumVBlankCallbacks = 0;
    gNumHBlankIntrs = 0;
    gFlags &= ~(FLAGS_EXECUTE_HBLANK_CALLBACKS | FLAGS_EXECUTE_VBLANK_CALLBACKS | FLAGS_EXECUTE_HBLANK_COPY);
    gHBlankCopyTarget = NULL;
    gHBlankCopySize = 0;
    gBgOffsetsHBlankPrimary = gBgOffsetsBuffer[0];
    gBgOffsetsHBlankSecondary = gBgOffsetsBuffer[1];
    PAUSE_BACKGROUNDS_QUEUE();
    gBgSpritesCount = 0;
    PAUSE_GRAPHICS_QUEUE();
    gGameStageTask = NULL;

    // start from a clean display: the title screen leaves windows, blending and a video mode behind that would hide the sprites
    gDispCnt = DISPCNT_MODE_0 | DISPCNT_OBJ_ON | DISPCNT_OBJ_1D_MAP;
    gWinRegs[WINREG_WININ] = WIN_RANGE(0, 0);
    gWinRegs[WINREG_WINOUT] = WIN_RANGE(0, 0);
    gWinRegs[WINREG_WIN0H] = WIN_RANGE(0, 0);
    gWinRegs[WINREG_WIN0V] = WIN_RANGE(0, 0);
    gWinRegs[WINREG_WIN1H] = WIN_RANGE(0, 0);
    gWinRegs[WINREG_WIN1V] = WIN_RANGE(0, 0);
    gBldRegs.bldCnt = 0;
    gBldRegs.bldY = 0;
    gBldRegs.bldAlpha = 0;
    gMosaicReg = 0;

    t = TaskCreate(Task_AnimViewer, sizeof(AnimViewTask), 0x2000, 0, TaskDestructor_AnimViewer);
    av = TASK_DATA(t);
    s = &av->s;
    s->graphics.dest = VramMalloc(256);
    s->graphics.anim = sAvList[0].anim;
    s->variant = sAvList[0].variant;
    s->prevVariant = -1;
    s->oamFlags = SPRITE_OAM_ORDER(18);
    s->graphics.size = 0;
    s->animCursor = 0;
    s->qAnimDelay = 0;
    s->animSpeed = SPRITE_ANIM_SPEED(1.0);
    s->palId = 0;
    s->hitboxes[0].index = -1;
    s->frameFlags = SPRITE_FLAG(PRIORITY, 2);
    s->x = AV_SONIC_X;
    s->y = AV_GROUND_Y;
    sAvIdx = 0;
    sAvPaused = false;
    sAvScaleIdx = 0;
    sAvSpeedIdx = 0;
    sAvSet = sAvList[0].set;
    sAvFrame = 0;
    sAvTick = 0;
    sAvSonicTicks = 0;
    sAvLoopTicks = 0;
    sAvPrevCursor = 0;
    sAvSync = true;
    sAvLive = true;
}

static void OpenAnimViewer(void)
{
    sMenuOpen = false;
    paused = sMenuPrevPaused;
    lastGameTime = (double)SDL_GetPerformanceCounter();
    SaveConfig();
    Port_StartAnimViewer();
}

static void Scene0(void) { PlayScene(0); }
static void Scene1(void) { PlayScene(1); }
static void Scene2(void) { PlayScene(2); }
static void Scene3(void) { PlayScene(3); }
static void Scene4(void) { PlayScene(4); }
static void Scene5(void) { PlayScene(5); }
static void Scene6(void) { PlayScene(6); }
static void Scene7(void) { PlayScene(7); }

static const struct MenuItem sSceneItems[] = {
    { "TRUE ENDING", NULL, 0, 0, NULL, "THE FALL, SLIDES AND CREDITS OF THE TRUE AREA 53 ENDING.", Scene0 },
    { "NORMAL ENDING", NULL, 0, 0, NULL, "THE FALL, LANDING AND CREDITS OF THE FINAL ZONE ENDING.", Scene1 },
    { "CREDITS (TRUE)", NULL, 0, 0, NULL, "JUST THE CREDITS, TRUE ENDING VERSION.", Scene2 },
    { "CREDITS (NORMAL)", NULL, 0, 0, NULL, "JUST THE CREDITS, NORMAL ENDING VERSION.", Scene3 },
    { "MISSING EMERALDS", NULL, 0, 0, NULL, "THE SCENE ABOUT COLLECTING ALL CHAOS EMERALDS.", Scene4 },
    { "UNLOCK CREAM", NULL, 0, 0, NULL, "THE CREAM UNLOCKED SCENE.", Scene5 },
    { "UNLOCK TAILS", NULL, 0, 0, NULL, "THE TAILS UNLOCKED SCENE.", Scene6 },
    { "UNLOCK KNUCKLES", NULL, 0, 0, NULL, "THE KNUCKLES UNLOCKED SCENE.", Scene7 },
};

static int sDebugPage = 0;
static void OpenSceneViewer(void);
static void OpenAnimViewer(void);

/* ---- Stage select ---- */
static u8 sStageChar = 0;
static const char *const sStageChars[] = { "SONIC", "CREAM", "TAILS", "KNUCKLES", "AMY", "SHADOW" };
struct StageDef { u8 zone, act, special; };
static const struct StageDef sStageDefs[] = {
    { 0, 0, 0 }, { 0, 1, 0 }, { 0, 2, 0 },
    { 1, 0, 0 }, { 1, 1, 0 }, { 1, 2, 0 },
    { 2, 0, 0 }, { 2, 1, 0 }, { 2, 2, 0 },
    { 3, 0, 0 }, { 3, 1, 0 }, { 3, 2, 0 },
    { 4, 0, 0 }, { 4, 1, 0 }, { 4, 2, 0 },
    { 5, 0, 0 }, { 5, 1, 0 }, { 5, 2, 0 },
    { 6, 0, 0 }, { 6, 1, 0 }, { 6, 2, 0 },
    { 7, 0, 0 }, { 7, 1, 0 },
    { 0, 0, 1 }, { 1, 0, 1 }, { 2, 0, 1 }, { 3, 0, 1 }, { 4, 0, 1 }, { 5, 0, 1 }, { 6, 0, 1 },
};
static void StageStart(const struct StageDef *d);
static void StagePlay(void)
{
    int k = sCursor - 1;
    if (k < 0 || k >= (int)(sizeof(sStageDefs) / sizeof(sStageDefs[0])))
        return;
    StageStart(&sStageDefs[k]);
}
static void PlayTA53(void)
{
    static const struct StageDef ta53 = { 7, 1, 0 };
    {
        extern u8 gPortCloneSonic;
        if (gSelectedCharacter >= 0 && gSelectedCharacter <= 4)
            sStageChar = (u8)((gSelectedCharacter == 0 && gPortCloneSonic) ? 5 : gSelectedCharacter);
    }
    StageStart(&ta53);
}
static void StageStart(const struct StageDef *d)
{
    sMenuOpen = false;
    paused = sMenuPrevPaused;
    lastGameTime = (double)SDL_GetPerformanceCounter();
    SaveConfig();
    TasksDestroyAll();
    PAUSE_BACKGROUNDS_QUEUE();
    gBgSpritesCount = 0;
    PAUSE_GRAPHICS_QUEUE();
    gGameStageTask = NULL;
    {
        // SHADOW (entry 5) is Sonic with the clone flag, like the sixth entry of the character wheel
        extern u8 gPortCloneSonic;
        gPortCloneSonic = (sStageChar == 5);
        gSelectedCharacter = (s8)(sStageChar == 5 ? 0 : sStageChar);
    }
    gCurrentLevel = LEVEL_INDEX(d->zone, d->act);
    if (d->special) {
        // the special stage reads the jump button from gPlayerControls, which only a normal stage start fills in
        extern void SetPlayerControls(u16 jump, u16 attack, u16 trick);
        if (LOADED_SAVE->buttonConfig.jump != 0)
            SetPlayerControls(LOADED_SAVE->buttonConfig.jump, LOADED_SAVE->buttonConfig.attack, LOADED_SAVE->buttonConfig.trick);
        else
            SetPlayerControls(A_BUTTON, B_BUTTON, R_BUTTON);
        CreateSpecialStage((s16)gSelectedCharacter, (s16)LEVEL_INDEX(d->zone, 0));
    } else {
        ApplyGameStageSettings();
        GameStageStart();
    }
}
static void OpenStageSelect(void);
#define STG(name, d) { name, NULL, 0, 0, NULL, d, StagePlay }
static const struct MenuItem sStageItems[] = {
    { "CHARACTER", &sStageChar, 0, 5, sStageChars, "THE CHARACTER YOU PLAY THE STAGES AS.", NULL },
    STG("LEAF FOREST 1", "START THIS STAGE."), STG("LEAF FOREST 2", "START THIS STAGE."), STG("LEAF FOREST BOSS", "START THIS BOSS."),
    STG("HOT CRATER 1", "START THIS STAGE."), STG("HOT CRATER 2", "START THIS STAGE."), STG("HOT CRATER BOSS", "START THIS BOSS."),
    STG("MUSIC PLANT 1", "START THIS STAGE."), STG("MUSIC PLANT 2", "START THIS STAGE."), STG("MUSIC PLANT BOSS", "START THIS BOSS."),
    STG("ICE PARADISE 1", "START THIS STAGE."), STG("ICE PARADISE 2", "START THIS STAGE."), STG("ICE PARADISE BOSS", "START THIS BOSS."),
    STG("SKY CANYON 1", "START THIS STAGE."), STG("SKY CANYON 2", "START THIS STAGE."), STG("SKY CANYON BOSS", "START THIS BOSS."),
    STG("TECHNO BASE 1", "START THIS STAGE."), STG("TECHNO BASE 2", "START THIS STAGE."), STG("TECHNO BASE BOSS", "START THIS BOSS."),
    STG("EGG UTOPIA 1", "START THIS STAGE."), STG("EGG UTOPIA 2", "START THIS STAGE."), STG("EGG UTOPIA BOSS", "START THIS BOSS."),
    STG("XX (FINAL ZONE)", "THE FINAL ZONE AND ITS BOSS."), STG("TRUE AREA 53", "THE LAST BOSS."),
    STG("SPECIAL STAGE 1", "EMERALD HUNT, ZONE 1."), STG("SPECIAL STAGE 2", "EMERALD HUNT, ZONE 2."),
    STG("SPECIAL STAGE 3", "EMERALD HUNT, ZONE 3."), STG("SPECIAL STAGE 4", "EMERALD HUNT, ZONE 4."),
    STG("SPECIAL STAGE 5", "EMERALD HUNT, ZONE 5."), STG("SPECIAL STAGE 6", "EMERALD HUNT, ZONE 6."),
    STG("SPECIAL STAGE 7", "EMERALD HUNT, ZONE 7."),
};

/* ---- Load MP: the online multiplayer screens, with two players ---- */
static u8 sMpP1 = 0, sMpP2 = 4;
extern void CreateMultipackOutcomeScreen(u8 outcome);
extern void CreateMultiplayerResultsScreen(u8 mode);
static void MpStart(int what)
{
    int i;
    sMenuOpen = false;
    paused = sMenuPrevPaused;
    lastGameTime = (double)SDL_GetPerformanceCounter();
    SaveConfig();
    TasksDestroyAll();
    PAUSE_BACKGROUNDS_QUEUE();
    gBgSpritesCount = 0;
    PAUSE_GRAPHICS_QUEUE();
    gGameStageTask = NULL;
    gNumHBlankIntrs = 0;
    gNumHBlankCallbacks = 0;
    gMultiplayerConnections = 0x03; // players 1 and 2 only
    for (i = 0; i < 4; i++) {
        gMultiplayerCharacters[i] = 0;
        gMultiplayerRanks[i] = -1;
        gMultiplayerMissingHeartbeats[i] = 0;
    }
    gMultiplayerCharacters[0] = (s8)sMpP1;
    gMultiplayerCharacters[1] = (s8)sMpP2;
    gMultiplayerRanks[0] = 0;
    gMultiplayerRanks[1] = 1;
    if (what == 0)
        CreateMultipackOutcomeScreen(0);
    else
        CreateMultiplayerResultsScreen(what == 1 ? 0 : 1);
}
static void MpLetsPlay(void) { MpStart(0); }
static void MpCharsSelected(void) { MpStart(1); }
static void MpResults(void) { MpStart(2); }
static const struct MenuItem sMpItems[] = {
    { "PLAYER 1", &sMpP1, 0, 4, sStageChars, "CHARACTER OF PLAYER 1 ON THE SCREENS BELOW.", NULL },
    { "PLAYER 2", &sMpP2, 0, 4, sStageChars, "CHARACTER OF PLAYER 2 ON THE SCREENS BELOW.", NULL },
    { "LET'S PLAY", NULL, 0, 0, NULL, "THE LET'S PLAY WITH 2 PLAYERS SCREEN.", MpLetsPlay },
    { "CHARACTERS SELECTED", NULL, 0, 0, NULL, "THE SCREEN THAT SHOWS BOTH CHOSEN CHARACTERS.", MpCharsSelected },
    { "GAME RESULTS", NULL, 0, 0, NULL, "THE RESULTS SCREEN AFTER A RACE.", MpResults },
};
static void OpenLoadMp(void);
#endif

static const struct MenuItem sDebugItems[] = {
#if (GAME == GAME_SA2)
    { "POSITION INFO", &gPortOptions.dbgInfo, 0, 1, sOffOn, "SHOWS POSITION, SPEED AND RINGS DURING A STAGE.", NULL },
    { "INVINCIBILITY", &gPortOptions.dbgGod, 0, 1, sOffOn, "NO DAMAGE FROM ENEMIES AND HAZARDS.", NULL },
    { "INSTA KILL BOSS", &gPortOptions.dbgBossKill, 0, 1, sOffOn, "PRESS F5 DURING A BOSS FIGHT TO DEFEAT IT AT ONCE.", NULL },
#if PORT_SONIC_EXE
    { "SONIC.EXE EGG", &gPortOptions.dbgSonicExe, 0, 1, sOffOn, "SHOWS THE SONIC.EXE BUTTON IN THE BOSS RUSH MENU (OFF BY DEFAULT). ON SHOWS IT.", NULL },
#endif
    { "UNLOCK EVERYTHING", NULL, 0, 0, NULL, "ALL CHARACTERS, ZONES AND CHAOS EMERALDS. SAVES RIGHT AWAY.", UnlockEverything },
    { "SELECT STAGE", NULL, 0, 0, NULL, "PICK A CHARACTER AND START ANY STAGE, BOSS OR SPECIAL STAGE.", OpenStageSelect },
    { "SCENE VIEWER", NULL, 0, 0, NULL, "PLAY ANY CUTSCENE TO TEST IT. THE CURRENT SCREEN IS LEFT.", OpenSceneViewer },
    { "LOAD MP", NULL, 0, 0, NULL, "OPEN THE ONLINE MULTIPLAYER SCREENS WITH TWO PLAYERS.", OpenLoadMp },
    { "ANIMATION VIEWER", NULL, 0, 0, NULL, "SONIC AND SHADOW SIDE BY SIDE ON AN EMPTY SCREEN TO COMPARE ANIMATIONS.", OpenAnimViewer },
#endif
    { "RESET DEBUG", NULL, 0, 0, NULL, "TURN EVERY DEBUG OPTION OFF.", ResetDebug },
};

static const char *const sDebugNotes[] = {
    "HOTKEYS: SPACE = HOLD TO FAST FORWARD",
    "CTRL+P = PAUSE   F10 = STEP ONE FRAME",
    "CTRL+R = SOFT RESET",
    NULL,
};

// 1 = keyboard bindings, 2 = gamepad bindings, 0 = ordinary items
static int BindKind(const struct MenuPage *p)
{
    return p->kind == 3 ? (sCtlDev ? 2 : 1) : p->kind;
}

// CONTROLS rows: DEVICE, the bindings, MENU BUTTON, RESET TO DEFAULTS
#define CTL_MENU_ROW (B_COUNT + 1)
static const char *const sMenuButtonNames[] = { "GUIDE", "SELECT", "SELECT + START" };

static const struct MenuPage sPages[] = {
    { "DISPLAY", sDisplayItems, (int)(sizeof(sDisplayItems) / sizeof(sDisplayItems[0])), NULL, 0 },
    { "SOUND", sSoundItems, (int)(sizeof(sSoundItems) / sizeof(sSoundItems[0])), NULL, 0 },
#if (GAME == GAME_SA2)
    { "GAMEPLAY", sGameplayItems, (int)(sizeof(sGameplayItems) / sizeof(sGameplayItems[0])), sGameplayNotes, 0 },
    { "HUD", sHudItems, (int)(sizeof(sHudItems) / sizeof(sHudItems[0])), NULL, 0 },
#endif
    { "CONTROLS", NULL, B_COUNT + 3, NULL, 3 },
    { "DEBUG", sDebugItems, (int)(sizeof(sDebugItems) / sizeof(sDebugItems[0])), sDebugNotes, 0 },
#if (GAME == GAME_SA2)
    { "SCENE VIEWER", sSceneItems, (int)(sizeof(sSceneItems) / sizeof(sSceneItems[0])), NULL, 0 },
    { "SELECT STAGE", sStageItems, (int)(sizeof(sStageItems) / sizeof(sStageItems[0])), NULL, 0 },
    { "LOAD MP", sMpItems, (int)(sizeof(sMpItems) / sizeof(sMpItems[0])), NULL, 0 },
#endif
};

#if (GAME == GAME_SA2)
#define ALL_PAGES ((int)(sizeof(sPages) / sizeof(sPages[0])) - 3) // the last three pages are submenus
// DEBUG is the last tab: with DebugEnabled=0 it (and the submenus opened from it) cannot be reached
#define NUM_PAGES (ALL_PAGES - (gPortDebugEnabled ? 0 : 1))
#define SCENE_PAGE ALL_PAGES
#define STAGE_PAGE (ALL_PAGES + 1)
#define MP_PAGE (ALL_PAGES + 2)
static void OpenLoadMp(void)
{
    sDebugPage = sPage;
    sPage = MP_PAGE;
    sCursor = 0;
    sSlide = 1.0f;
    sKickR = 1.0f;
}
static void OpenSceneViewer(void)
{
    sDebugPage = sPage;
    sPage = SCENE_PAGE;
    sCursor = 0;
    sSlide = 1.0f;
    sKickR = 1.0f;
}
static void OpenStageSelect(void)
{
    sDebugPage = sPage;
    sPage = STAGE_PAGE;
    sCursor = 0;
    sSlide = 1.0f;
    sKickR = 1.0f;
    {
        extern u8 gPortCloneSonic;
        if (gSelectedCharacter >= 0 && gSelectedCharacter <= 4)
            sStageChar = (u8)((gSelectedCharacter == 0 && gPortCloneSonic) ? 5 : gSelectedCharacter);
    }
}
#else
#define NUM_PAGES ((int)(sizeof(sPages) / sizeof(sPages[0])) - (gPortDebugEnabled ? 0 : 1))
#endif

/* ------------------------------------------------------------------------- */
/* Menu logic                                                                */
/* ------------------------------------------------------------------------- */

bool Port_MenuIsOpen(void) { return sMenuOpen; }

static bool sEmbedded = false;  // shown as tabs inside the game's own OPTIONS screen
static bool sTabsActive = false; // the OPTIONS screen asked for the tab strip this frame
static bool sStripOnly = false;  // draw only the strip (the vanilla tab is showing)

int Port_TabIsOpen(void) { return sMenuOpen && sEmbedded; }

// Slide of the vanilla tab when switching to / from the PC tabs (same curve as the PC rows)
static const s8 sVanCurve[14] = { 56, 44, 34, 25, 18, 12, 7, 3, 0, -3, -4, -3, -1, 0 };
static int sVanMode = 0; // 0 none, 1 sliding in, 2 sliding out
static int sVanDir = 1;
static Uint32 sVanStart = 0;

static void VanStart(int mode, int dir)
{
    sVanMode = mode;
    sVanDir = dir;
    sVanStart = SDL_GetTicks();
}

// x offset (game pixels) for the vanilla rows right now
int Port_OptionsVanillaOffset(void)
{
    int f;
    if (sVanMode == 0)
        return 0;
    f = (int)((SDL_GetTicks() - sVanStart) * 60 / 1000);
    if (f >= 14) {
        if (sVanMode == 1)
            sVanMode = 0;
        return sVanMode == 2 ? sVanDir * 448 : 0;
    }
    if (sVanMode == 1)
        return sVanDir * (448 * sVanCurve[f] / 56);
    return sVanDir * (448 * (56 - sVanCurve[f]) / 56);
}

// still drawing the vanilla rows while they slide away
int Port_OptionsVanillaOut(void)
{
    return sVanMode == 2 && (SDL_GetTicks() - sVanStart) * 60 / 1000 < 14;
}
static Uint32 sTabsStamp = 0;
static u8 sTabsFrame;
void Port_OptionsTabs(void) { sTabsActive = true; sTabsStamp = SDL_GetTicks(); sTabsFrame = 1; }

void Port_OpenOptionsMenu(void)
{
    if (sMenuOpen)
        return;
    sEmbedded = false;
    sMenuOpen = true;
    sMenuPrevPaused = paused;
    // inside a stage the game is frozen; everywhere else it keeps running (music
    // included) and the menu simply takes the input
    if (gGameStageTask != NULL)
        paused = true;
    sPage = 0;
    sCursor = 0;
    sCapture = -1;
    sBarA = 0.0f;
    sSlide = 0.0f;
}

// dir > 0: first PC tab, dir < 0: last one (L / R pressed on the vanilla tab)
void Port_OptionsEnterTab(int dir)
{
    if (sMenuOpen)
        return;
    Port_OpenOptionsMenu();
    sEmbedded = true;
    VanStart(2, dir > 0 ? -1 : 1);
    sOpenT = 1.0f;
    sPage = dir > 0 ? 0 : NUM_PAGES - 1;
    sCursor = 0;
    sSlide = dir > 0 ? 1.0f : -1.0f;
}

// While the stage is frozen the sound engine would stop too: keep stepping it in real time
void Port_MenuAudioTick(void)
{
    static double acc = 0.0;
    static Uint64 last = 0;
    const double dt = 1.0 / 59.7275;
    Uint64 now = SDL_GetPerformanceCounter();

    if (last == 0)
        last = now;
    acc += (double)(now - last) / (double)SDL_GetPerformanceFrequency();
    last = now;
    if (acc > dt * 5)
        acc = dt * 5;
    while (acc >= dt) {
        m4aSoundVSync();
        m4aSoundMain();
        acc -= dt;
    }
}

static void CloseMenu(void)
{
    sMenuOpen = false;
    if (sEmbedded) {
        sEmbedded = false; // back to the vanilla tab
        sOpenT = 0.0f;
        VanStart(1, -1);
    }
    paused = sMenuPrevPaused;
    Sfx(SE_RETURN);
    lastGameTime = (double)SDL_GetPerformanceCounter();
    SaveConfig();
}

static void ChangeItem(const struct MenuItem *item, int dir)
{
    if (item->value == NULL) {
        if (item->action != NULL)
            item->action();
    } else {
        int range = item->max - item->min + 1;
        int v = *item->value - item->min;
        v = (v + (dir == 0 ? 1 : dir) + range) % range;
        *item->value = (u8)(item->min + v);
        sRowKick = 1.0f;
        sRowKickDir = dir;
    }
    ApplyAll();
}

static void SetPage(int page)
{
    int dir = (page > sPage) ? 1 : -1;
    if (sEmbedded && (page < 0 || page >= NUM_PAGES)) {
        // past either end of the PC tabs: back to the vanilla tab
        sMenuOpen = false;
        sEmbedded = false;
        sOpenT = 0.0f;
        VanStart(1, page < 0 ? -1 : 1);
        Sfx(SE_MENU_CURSOR_MOVE);
        SaveConfig();
        return;
    }
    sSlide = (float)dir;
    if (dir > 0)
        sKickR = 1.0f;
    else
        sKickL = 1.0f;
    Sfx(SE_MENU_CURSOR_MOVE);
    sPage = (page + NUM_PAGES) % NUM_PAGES;
    if (sCursor >= sPages[sPage].count)
        sCursor = sPages[sPage].count - 1;
}

enum { NAV_UP, NAV_DOWN, NAV_LEFT, NAV_RIGHT, NAV_OK, NAV_BACK, NAV_PAGE_PREV, NAV_PAGE_NEXT };

static void MenuNavigate(int nav)
{
    const struct MenuPage *page = &sPages[sPage];

#if (GAME == GAME_SA2)
    if (sPage >= SCENE_PAGE) {
        if (nav == NAV_BACK || (nav == NAV_OK && sCursor < 0)) {
            Sfx(SE_RETURN);
            sPage = sDebugPage;
            sCursor = page->count > 0 ? sCursor : 0;
            sCursor = 0;
            sSlide = -1.0f;
            sKickL = 1.0f;
            return;
        }
        if (nav == NAV_PAGE_PREV || nav == NAV_PAGE_NEXT)
            return;
        if ((nav == NAV_LEFT || nav == NAV_RIGHT) && !((sPage == STAGE_PAGE && sCursor == 0) || (sPage == MP_PAGE && sCursor < 2)))
            return;
    }
#endif
    switch (nav) {
        case NAV_UP:
            Sfx(SE_MENU_CURSOR_MOVE);
            sCursor = (sCursor <= -1) ? page->count - 1 : sCursor - 1;
            break;
        case NAV_DOWN:
            Sfx(SE_MENU_CURSOR_MOVE);
            sCursor = (sCursor >= page->count - 1) ? -1 : sCursor + 1;
            break;
        case NAV_LEFT:
            if (sCursor < 0)
                SetPage(sPage - 1);
            else if (page->kind == 0) {
                Sfx(SE_MENU_CURSOR_MOVE);
                ChangeItem(&page->items[sCursor], -1);
            } else if (page->kind == 3 && sCursor == 0) {
                Sfx(SE_MENU_CURSOR_MOVE);
                sCtlDev ^= 1;
            } else if (page->kind == 3 && sCursor == CTL_MENU_ROW) {
                Sfx(SE_MENU_CURSOR_MOVE);
                gPortOptions.menuButton = (gPortOptions.menuButton + 2) % 3;
            }
            break;
        case NAV_RIGHT:
            if (sCursor < 0)
                SetPage(sPage + 1);
            else if (page->kind == 0) {
                Sfx(SE_MENU_CURSOR_MOVE);
                ChangeItem(&page->items[sCursor], +1);
            } else if (page->kind == 3 && sCursor == 0) {
                Sfx(SE_MENU_CURSOR_MOVE);
                sCtlDev ^= 1;
            } else if (page->kind == 3 && sCursor == CTL_MENU_ROW) {
                Sfx(SE_MENU_CURSOR_MOVE);
                gPortOptions.menuButton = (gPortOptions.menuButton + 1) % 3;
            }
            break;
        case NAV_OK:
            if (sCursor < 0)
                SetPage(sPage + 1);
            else if (page->kind == 0) {
                Sfx(SE_SELECT);
                ChangeItem(&page->items[sCursor], 0);
            } else if (page->kind == 3 && sCursor == 0) {
                Sfx(SE_SELECT);
                sCtlDev ^= 1;
            } else if (page->kind == 3 && sCursor == CTL_MENU_ROW) {
                Sfx(SE_SELECT);
                gPortOptions.menuButton = (gPortOptions.menuButton + 1) % 3;
            } else if (sCursor - (page->kind == 3) < B_COUNT) {
                Sfx(SE_SELECT);
                sCapture = sCursor - (page->kind == 3);
            } else if (BindKind(page) == 1) {
                Sfx(SE_SELECT);
                ResetKeys();
            } else {
                Sfx(SE_SELECT);
                ResetPad();
            }
            break;
        case NAV_PAGE_PREV:
            SetPage(sPage - 1);
            break;
        case NAV_PAGE_NEXT:
            SetPage(sPage + 1);
            break;
        case NAV_BACK:
            CloseMenu();
            break;
    }
}

void Port_MenuKeyDown(SDL_Keycode key, Uint16 mod)
{
    if (sCapture >= 0) {
        if (key != SDLK_ESCAPE && key != SDLK_F1 && BindKind(&sPages[sPage]) == 1) {
            for (int i = 0; i < B_COUNT; i++)
                if (sKeyBind[i] == key)
                    sKeyBind[i] = SDLK_UNKNOWN; // a key can only do one thing
            sKeyBind[sCapture] = key;
            Sfx(SE_SELECT);
        }
        sCapture = -1;
        return;
    }
    switch (key) {
        case SDLK_ESCAPE:
        case SDLK_F1:
        case SDLK_BACKSPACE:
        case SDLK_x:
            MenuNavigate(NAV_BACK);
            break;
        case SDLK_UP: MenuNavigate(NAV_UP); break;
        case SDLK_DOWN: MenuNavigate(NAV_DOWN); break;
        case SDLK_LEFT: MenuNavigate(NAV_LEFT); break;
        case SDLK_RIGHT: MenuNavigate(NAV_RIGHT); break;
        case SDLK_RETURN:
        case SDLK_KP_ENTER:
        case SDLK_c:
            if (key == SDLK_RETURN && (mod & KMOD_ALT))
                Port_ToggleFullscreen();
            else
                MenuNavigate(NAV_OK);
            break;
        case SDLK_TAB:
            MenuNavigate((mod & KMOD_SHIFT) ? NAV_PAGE_PREV : NAV_PAGE_NEXT);
            break;
        case SDLK_PAGEUP:
        case SDLK_s:
            MenuNavigate(NAV_PAGE_PREV);
            break;
        case SDLK_PAGEDOWN:
        case SDLK_d:
            MenuNavigate(NAV_PAGE_NEXT);
            break;
    }
}

void Port_MenuPadButton(int button)
{
    if (sCapture >= 0) {
        if (BindKind(&sPages[sPage]) == 2 && button != SDL_CONTROLLER_BUTTON_GUIDE) {
            for (int i = 0; i < B_COUNT; i++)
                if (sPadBind[i] == button)
                    sPadBind[i] = -1;
            sPadBind[sCapture] = button;
            Sfx(SE_SELECT);
        }
        sCapture = -1;
        return;
    }
    switch (button) {
        case SDL_CONTROLLER_BUTTON_DPAD_UP: MenuNavigate(NAV_UP); break;
        case SDL_CONTROLLER_BUTTON_DPAD_DOWN: MenuNavigate(NAV_DOWN); break;
        case SDL_CONTROLLER_BUTTON_DPAD_LEFT: MenuNavigate(NAV_LEFT); break;
        case SDL_CONTROLLER_BUTTON_DPAD_RIGHT: MenuNavigate(NAV_RIGHT); break;
        case SDL_CONTROLLER_BUTTON_A: MenuNavigate(NAV_OK); break;
        case SDL_CONTROLLER_BUTTON_B:
        case SDL_CONTROLLER_BUTTON_START:
        case SDL_CONTROLLER_BUTTON_BACK: MenuNavigate(NAV_BACK); break;
        case SDL_CONTROLLER_BUTTON_LEFTSHOULDER: MenuNavigate(NAV_PAGE_PREV); break;
        case SDL_CONTROLLER_BUTTON_RIGHTSHOULDER: MenuNavigate(NAV_PAGE_NEXT); break;
        default: break;
    }
}

/* ------------------------------------------------------------------------- */
/* Menu drawing                                                              */
/* ------------------------------------------------------------------------- */

static void FillRect(SDL_Renderer *r, int x, int y, int w, int h, Uint8 cr, Uint8 cg, Uint8 cb, Uint8 ca)
{
    SDL_Rect rect = { x, y, w, h };
    SDL_SetRenderDrawColor(r, cr, cg, cb, ca);
    SDL_RenderFillRect(r, &rect);
}

static const char *PadButtonName(int b)
{
    switch (b) {
        case SDL_CONTROLLER_BUTTON_A: return "A";
        case SDL_CONTROLLER_BUTTON_B: return "B";
        case SDL_CONTROLLER_BUTTON_X: return "X";
        case SDL_CONTROLLER_BUTTON_Y: return "Y";
        case SDL_CONTROLLER_BUTTON_BACK: return "BACK";
        case SDL_CONTROLLER_BUTTON_GUIDE: return "GUIDE";
        case SDL_CONTROLLER_BUTTON_START: return "START";
        case SDL_CONTROLLER_BUTTON_LEFTSTICK: return "L STICK";
        case SDL_CONTROLLER_BUTTON_RIGHTSTICK: return "R STICK";
        case SDL_CONTROLLER_BUTTON_LEFTSHOULDER: return "LB";
        case SDL_CONTROLLER_BUTTON_RIGHTSHOULDER: return "RB";
        case SDL_CONTROLLER_BUTTON_DPAD_UP: return "D-PAD UP";
        case SDL_CONTROLLER_BUTTON_DPAD_DOWN: return "D-PAD DOWN";
        case SDL_CONTROLLER_BUTTON_DPAD_LEFT: return "D-PAD LEFT";
        case SDL_CONTROLLER_BUTTON_DPAD_RIGHT: return "D-PAD RIGHT";
        case PAD_TRIGGER_L: return "LT";
        case PAD_TRIGGER_R: return "RT";
        default: return "-";
    }
}

static void FillRectA(SDL_Renderer *r, int x, int y, int w, int h, Uint8 cr, Uint8 cg, Uint8 cb, Uint8 ca)
{
    FillRect(r, x, y, w, h, cr, cg, cb, (Uint8)(ca * sUiAlpha / 255));
}

// filled rectangle with pixel-art rounded corners, optionally striped
static void RoundRect(SDL_Renderer *r, int x, int y, int w, int h, int rad, const Uint8 *c, const Uint8 *c2, int stripe, Uint8 alpha)
{
    if (w <= 0 || h <= 0)
        return;
    if (rad * 2 > h)
        rad = h / 2;
    if (rad * 2 > w)
        rad = w / 2;
    for (int dy = 0; dy < h; dy++) {
        int edge = dy < rad ? dy : (dy >= h - rad ? h - 1 - dy : rad);
        int inset = 0;
        if (edge < rad) {
            float d = (float)rad - (float)edge - 0.5f;
            inset = rad - (int)(sqrtf((float)(rad * rad) - d * d) + 0.5f);
        }
        const Uint8 *col = (stripe > 0 && c2 != NULL && (((y + dy) / stripe) & 1)) ? c2 : c;
        FillRect(r, x + inset, y + dy, w - 2 * inset, 1, col[0], col[1], col[2], alpha);
    }
}

static void DrawArrow(SDL_Renderer *r, int x, int y, int dir, int h, const Uint8 *col)
{
    int w = (h + 1) / 2;
    for (int pass = 0; pass < 2; pass++) {
        for (int oy = -1; oy <= 1; oy++) {
            for (int ox = -1; ox <= 1; ox++) {
                if (pass == 1 && (ox != 0 || oy != 0))
                    continue;
                if (pass == 0 && ox == 0 && oy == 0)
                    continue;
                for (int k = 0; k < w; k++) {
                    int ch = 1 + 2 * k;
                    if (ch > h)
                        ch = h;
                    int cx = dir < 0 ? x + k : x + (w - 1 - k);
                    FillRectA(r, cx + ox, y + (h - ch) / 2 + oy, 1, ch, pass ? col[0] : 0, pass ? col[1] : 0, pass ? col[2] : 0, 255);
                }
            }
        }
    }
}

static int WrapText(const char *s, int maxw, char lines[3][96])
{
    int n = 0, len = 0;
    char word[48];
    lines[0][0] = '\0';
    while (*s != '\0' && n < 3) {
        int wl = 0;
        while (*s == ' ')
            s++;
        while (*s != '\0' && *s != ' ' && wl < 47)
            word[wl++] = *s++;
        word[wl] = '\0';
        if (wl == 0)
            break;
        char trial[96];
        snprintf(trial, sizeof(trial), len ? "%s %s" : "%s%s", lines[n], word);
        if (len > 0 && TextWidth(trial) > maxw) {
            n++;
            if (n >= 3)
                break;
            snprintf(lines[n], 96, "%s", word);
        } else {
            snprintf(lines[n], 96, "%s", trial);
        }
        len = (int)strlen(lines[n]);
    }
    return lines[0][0] ? (n < 3 ? n + 1 : 3) : 0;
}

// the menu is laid out in its own 640x360 space so the text stays small on big screens
#define MENU_W  640
#define MENU_H  360
#define PANEL_X 36
#define PANEL_Y 14
#define PANEL_W 568
#define PANEL_H 282
#define ROW_X   56
#define ROW_W   528

static float Approach(float v, float target, float step)
{
    if (v < target)
        return (v + step > target) ? target : v + step;
    return (v - step < target) ? target : v - step;
}

static float EaseOutBack(float t)
{
    const float c1 = 1.2f, c3 = c1 + 1.0f;
    float u = t - 1.0f;
    return 1.0f + c3 * u * u * u + c1 * u * u;
}

// The tab strip along the top of the OPTIONS screen: VANILLA, then one tab per PC page.
static void DrawTabStrip(SDL_Renderer *r, bool focused)
{
    static const Uint8 black[3] = { 0, 0, 0 };
    static const Uint8 yellow[3] = { 255, 214, 40 };
    static const Uint8 tabCol[3] = { 30, 52, 128 };
    static float sStripX = 0.0f;
    const int x0 = 236, x1 = 614, y = 9, h = 22;
    int cur = (sMenuOpen && sEmbedded) ? sPage + 1 : 0;
    int n = NUM_PAGES + 1;
    int xs[32], ws[32];
    int i, total = 0;

    for (i = 0; i < n; i++) {
        const char *t = (i == 0) ? "VANILLA" : sPages[i - 1].title;
        ws[i] = TextWidth(t) + 18;
        xs[i] = total;
        total += ws[i] + 4;
    }
    {
        // keep the current tab inside the visible window
        float want = (float)(xs[cur] + ws[cur] / 2) - (float)(x1 - x0) / 2.0f;
        float maxs = (float)(total - 4 - (x1 - x0));
        if (maxs < 0) maxs = 0;
        if (want < 0) want = 0;
        if (want > maxs) want = maxs;
        sStripX += (want - sStripX) * 0.35f;
        if (sStripX < want + 0.5f && sStripX > want - 0.5f) sStripX = want;
    }
    {
        SDL_Rect clip = { x0 - 2, y - 3, x1 - x0 + 4, h + 6 };
        SDL_RenderSetClipRect(r, &clip);
        for (i = 0; i < n; i++) {
            const char *t = (i == 0) ? "VANILLA" : sPages[i - 1].title;
            int tx = x0 + xs[i] - (int)sStripX;
            bool sel = (i == cur);
            if (tx + ws[i] < x0 - 4 || tx > x1 + 4)
                continue;
            RoundRect(r, tx - 2, y - 2, ws[i] + 4, h + 4, 6, black, NULL, 0, 255);
            if (sel) {
                RoundRect(r, tx - 1, y - 1, ws[i] + 2, h + 2, 5, yellow, NULL, 0, 255);
                RoundRect(r, tx + 2, y + 2, ws[i] - 4, h - 4, 3, (const Uint8[3]){ 255, 240, 150 }, NULL, 0, 255);
                sFlatFont = true;
                DrawText(r, tx + 9, y + 7, t, 14, 62, 90);
                sFlatFont = false;
            } else {
                RoundRect(r, tx, y, ws[i], h, 4, tabCol, NULL, 0, 255);
                DrawText(r, tx + 9, y + 7, t, 200, 215, 255);
            }
        }
        SDL_RenderSetClipRect(r, NULL);
    }
    {
        int idle = (int)((SDL_GetTicks() / 250) & 1);
        DrawArrow(r, x0 - 16 - idle, y + 2, -1, 18, yellow);
        DrawArrow(r, x1 + 8 + idle, y + 2, +1, 18, yellow);
        (void)focused;
    }
}

static void DrawMenuInner(SDL_Renderer *r, float dt)
{
    const struct MenuPage *page = &sPages[sPage];
    static const Uint8 black[3] = { 0, 0, 0 };
    static const Uint8 yellow[3] = { 255, 214, 40 };
    static const Uint8 panelA[3] = { 250, 212, 44 };
    static const Uint8 panelB[3] = { 240, 196, 30 };
    static const Uint8 rowCol[3] = { 49, 131, 164 };
    static const Uint8 barCol[3] = { 70, 200, 255 };
    static const Uint8 descCol[3] = { 8, 8, 16 };
    static const Uint8 tabCol[3] = { 30, 52, 128 };
    float e = EaseOutBack(sOpenT);
    bool emb = sEmbedded && sMenuOpen;
    bool binding = page->kind != 0;
    int pitch = binding ? 17 : 21;
    int rowH = pitch - 2;
    int rowY0 = emb ? (binding ? 48 : 50) : (binding ? 68 : 70);
    if (emb)
        e = 1.0f;
    if (sStripOnly) {
        SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
        sUiAlpha = 255;
        DrawTabStrip(r, false);
        return;
    }
    int ty = binding ? 2 : 4; // text offset inside a row
    int i;
    static int sScroll = 0;
    if (binding || page->count <= 11)
        sScroll = 0;
    else {
        if (sCursor >= 0 && sCursor < sScroll)
            sScroll = sCursor;
        if (sCursor >= sScroll + 11)
            sScroll = sCursor - 10;
    }
    rowY0 -= sScroll * pitch;

    // animations
    sSlide = Approach(sSlide, 0.0f, dt * 7.0f);
    sKickL = Approach(sKickL, 0.0f, dt * 5.0f);
    sKickR = Approach(sKickR, 0.0f, dt * 5.0f);
    sRowKick = Approach(sRowKick, 0.0f, dt * 6.0f);
    {
        float target = (float)(rowY0 + (sCursor < 0 ? 0 : sCursor) * pitch);
        if (sBarA < 0.05f || sCursor < 0)
            sCurBarY = target;
        else
            sCurBarY += (target - sCurBarY) * (1.0f - expf(-dt * 28.0f));
        sBarA = Approach(sBarA, (sCursor < 0 ? 0.0f : 1.0f), dt * 8.0f);
    }

    SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
    sUiAlpha = 255;
    if (!emb) {
        float dim = sOpenT * 2.0f;
        FillRect(r, 0, 0, MENU_W, MENU_H, 0, 0, 20, (Uint8)(150 * (dim > 1.0f ? 1.0f : dim)));
    }

    // panel: grows from its centre
    {
        int panelY = emb ? 40 : PANEL_Y, panelH = emb ? 258 : PANEL_H;
        int cxp = PANEL_X + PANEL_W / 2, cyp = panelY + panelH / 2;
        int pw = (int)(PANEL_W * e), ph = (int)(panelH * e);
        int px = cxp - pw / 2, py = cyp - ph / 2;
        RoundRect(r, px - 2, py - 2, pw + 4, ph + 4, 9, black, NULL, 0, 255);
        RoundRect(r, px, py, pw, ph, 7, panelA, panelB, 6, 255);
    }

    {
        float ca = (sOpenT - 0.55f) / 0.35f;
        ca = ca < 0 ? 0 : (ca > 1 ? 1 : ca);
        sUiAlpha = (Uint8)(255 * ca);
    }
    if (sUiAlpha == 0) {
        sUiAlpha = 255;
        return;
    }

    float slideOff = sSlide * 54.0f;
    Uint8 pageA = (Uint8)(sUiAlpha * (1.0f - (sSlide < 0 ? -sSlide : sSlide) * 0.9f));
    Uint8 baseA = sUiAlpha;

    // ---- tab box (or the strip when shown inside the OPTIONS screen)
    if (emb)
        DrawTabStrip(r, sCursor < 0);
    else {
        int bx = PANEL_X + PANEL_W / 2 - 130, by = 26, bw = 260, bh = 30;
        bool sel = (sCursor < 0);
        const Uint8 *edge = black;
        RoundRect(r, bx - 2, by - 2, bw + 4, bh + 4, 7, edge, NULL, 0, baseA);
        if (sel)
            RoundRect(r, bx - 1, by - 1, bw + 2, bh + 2, 6, yellow, NULL, 0, baseA);
        RoundRect(r, bx, by, bw, bh, 5, tabCol, NULL, 0, baseA);
        if (sel)
            RoundRect(r, bx + 2, by + 2, bw - 4, bh - 4, 3, (const Uint8[3]){ 44, 76, 170 }, NULL, 0, baseA);

        // clip the sliding title to the box
        {
            SDL_Rect clip = { bx + 4, by, bw - 8, bh };
            SDL_RenderSetClipRect(r, &clip);
            sUiAlpha = pageA;
            int tw = TextWidth(page->title);
            DrawText(r, bx + (bw - tw) / 2 + (int)slideOff, by + 10, page->title, 255, 255, 255);
            sUiAlpha = baseA;
            SDL_RenderSetClipRect(r, NULL);
        }
        int bounceL = (int)(sKickL * 4.0f), bounceR = (int)(sKickR * 4.0f);
        int idle = sel ? (int)((SDL_GetTicks() / 250) & 1) : 0;
        DrawArrow(r, bx - 34 - bounceL - idle, by + 5, -1, 20, yellow);
        DrawArrow(r, bx + bw + 22 + bounceR + idle, by + 5, +1, 20, yellow);
    }

    // ---- highlight bar (slides between rows)
    if (sCursor >= 0 && sBarA > 0.0f) {
        int by = (int)(sCurBarY + 0.5f);
        Uint8 a = (Uint8)(baseA * sBarA);
        float pulse = 0.5f + 0.5f * sinf((float)SDL_GetTicks() * 0.008f);
        Uint8 hi[3] = { (Uint8)(120 + 60 * pulse), (Uint8)(215 + 30 * pulse), 255 };
        RoundRect(r, ROW_X - 2, by - 1, ROW_W + 4, rowH + 2, 5, black, NULL, 0, a);
        RoundRect(r, ROW_X, by, ROW_W, rowH, 4, hi, NULL, 0, a);
        RoundRect(r, ROW_X + 1, by + 1, ROW_W - 2, rowH - 2, 3, barCol, NULL, 0, a);
    }

    // ---- rows
    sUiAlpha = pageA;
    SDL_Rect clip = { ROW_X - 4, emb ? 44 : 62, ROW_W + 8, emb ? 250 : 232 };
    SDL_RenderSetClipRect(r, &clip);
    for (i = 0; i < page->count; i++) {
        bool selected = (i == sCursor);
        int y = rowY0 + i * pitch;
        int rx = ROW_X + (int)slideOff;
        int cx = rx + ROW_W - 130;
        char buf[40];
        const char *label;
        const char *value = NULL;
        bool isReset = false;

        if (!selected || sBarA < 0.5f)
            RoundRect(r, rx, y, ROW_W, rowH, 4, rowCol, NULL, 0, (Uint8)(sUiAlpha * (selected ? 0.5f : 1.0f)));

        if (!binding) {
            const struct MenuItem *item = &page->items[i];
            label = item->label;
            if (item->value != NULL)
                value = item->names[*item->value - item->min];
            else
                isReset = true;
        } else if (page->kind == 3 && i == 0) {
            label = "DEVICE";
            value = sCtlDev ? "GAMEPAD" : "KEYBOARD";
        } else if (i - (page->kind == 3) < B_COUNT) {
            int bi = i - (page->kind == 3);
            label = sBindName[bi];
            if (sCapture == bi) {
                snprintf(buf, sizeof(buf), "%s", BindKind(page) == 1 ? "PRESS A KEY..." : "PRESS A BUTTON...");
            } else if (BindKind(page) == 1) {
                const char *kn = (sKeyBind[bi] == SDLK_UNKNOWN) ? "-" : SDL_GetKeyName(sKeyBind[bi]);
                snprintf(buf, sizeof(buf), "%s", kn);
            } else {
                snprintf(buf, sizeof(buf), "%s", PadButtonName(sPadBind[bi]));
            }
            value = buf;
        } else if (page->kind == 3 && i == CTL_MENU_ROW) {
            label = "MENU BUTTON";
            value = sMenuButtonNames[gPortOptions.menuButton % 3];
        } else {
            label = "RESET TO DEFAULTS";
            isReset = true;
        }

        sFlatFont = true; // the game's own flat dark lettering
        DrawText(r, rx + 14, y + ty - 1, label, 14, 62, 90);
        if (value != NULL) {
            int w = TextWidth(value);
            Uint8 vr = 14, vg = 62, vb = 90;
            if (sCapture >= 0 && sCapture == i - (page->kind == 3)) {
                vr = (Uint8)(150 + 90 * ((SDL_GetTicks() / 200) & 1));
                vg = 40;
                vb = 40;
            }
            int vx = cx - w / 2;
            if (vx + w > rx + ROW_W - 8)
                vx = rx + ROW_W - 8 - w;
            DrawText(r, vx, y + ty - 1, value, vr, vg, vb);
            sFlatFont = false;
            if (selected && (!binding || (page->kind == 3 && (i == 0 || i == CTL_MENU_ROW)))) {
                int k = (int)(sRowKick * 3.0f);
                int kl = sRowKickDir < 0 ? k : 0, kr = sRowKickDir > 0 ? k : 0;
                DrawArrow(r, vx - 14 - kl, y + 5, -1, 9, yellow);
                DrawArrow(r, vx + w + 9 + kr, y + 5, +1, 9, yellow);
            }
        } else if (isReset && selected) {
            // nothing extra: the bar is enough
        }
    }
    sFlatFont = false;
    SDL_RenderSetClipRect(r, NULL);
    sUiAlpha = baseA;

    // ---- description bar (slides up from below)
    {
        int slide = (int)((1.0f - (e > 1.0f ? 1.0f : e)) * 60.0f);
        int dy = 306 + slide;
        char lines[3][96];
        char text[256];
        int n;

        if (sCapture >= 0)
            snprintf(text, sizeof(text), "%s", BindKind(page) == 1 ? "PRESS THE NEW KEY NOW. ESC CANCELS." : "PRESS THE NEW BUTTON OR TRIGGER NOW.");
        else if (sCursor < 0) {
            snprintf(text, sizeof(text), "%s", emb ? "LEFT AND RIGHT (OR L AND R) SWITCH TABS. B GOES BACK TO THE GAME OPTIONS." : "LEFT AND RIGHT SWITCH TABS. ESC CLOSES THE MENU.");
            for (i = 0; page->notes != NULL && page->notes[i] != NULL; i++) {
                strncat(text, " ", sizeof(text) - strlen(text) - 1);
                strncat(text, page->notes[i], sizeof(text) - strlen(text) - 1);
            }
        } else if (page->kind == 3 && sCursor == 0)
            snprintf(text, sizeof(text), "%s", "LEFT AND RIGHT SWITCH BETWEEN SETTING THE KEYBOARD AND THE GAMEPAD.");
        else if (page->kind == 3 && sCursor == CTL_MENU_ROW)
            snprintf(text, sizeof(text), "%s", "THE GAMEPAD BUTTON THAT OPENS THIS MENU. THE KEYBOARD ALWAYS USES ESC.");
        else if (binding)
            snprintf(text, sizeof(text), "%s", sCursor - (page->kind == 3) >= B_COUNT ? "SET EVERY BINDING BACK TO THE DEFAULT." : (BindKind(page) == 1 ? "PRESS ENTER, THEN THE KEY YOU WANT." : "PRESS ENTER, THEN A GAMEPAD BUTTON OR TRIGGER."));
        else
            snprintf(text, sizeof(text), "%s", page->items[sCursor].desc != NULL ? page->items[sCursor].desc : "");

        RoundRect(r, PANEL_X - 2, dy - 2, PANEL_W + 4, 44, 9, black, NULL, 0, baseA);
        RoundRect(r, PANEL_X, dy, PANEL_W, 40, 7, descCol, NULL, 0, (Uint8)(baseA * 0.95f));
        n = WrapText(text, PANEL_W - 32, lines);
        for (i = 0; i < n; i++) {
            int ly = dy + (n == 1 ? 15 : (n == 2 ? 6 : 1)) + i * (n == 3 ? 13 : 15);
            DrawText(r, PANEL_X + 16, ly, lines[i], 255, 255, 255);
        }
    }
    sUiAlpha = 255;
}

/* ------------------------------------------------------------------------- */
/* Tabs inside the OPTIONS screen, drawn in the look of the game's own rows  */
/* ------------------------------------------------------------------------- */

#define GF_ATLAS_W 720
#define GF_SLOTS 8
#define GF_COUNT ((int)(sizeof(sPortGameGlyphs) / sizeof(sPortGameGlyphs[0])))
static SDL_Texture *sGfTex[GF_SLOTS];
static Uint32 sGfCore[GF_SLOTS];
static int sGfX[GF_COUNT], sGfW[GF_COUNT];
static int sGfReady = 0;

static int GfFind(char c)
{
    if (c >= 'a' && c <= 'z')
        c = (char)(c - 32);
    for (int i = 0; i < GF_COUNT; i++)
        if (sPortGameGlyphs[i].ch == c)
            return i;
    return -1;
}

static void GfLayout(void)
{
    int x = 0;
    for (int i = 0; i < GF_COUNT; i++) {
        sGfX[i] = x;
        sGfW[i] = (int)strlen(sPortGameGlyphs[i].rows[0]);
        x += sGfW[i] + 1;
    }
    sGfReady = 1;
}

static int GfWidth(const char *t)
{
    int w = 0;
    if (!sGfReady)
        GfLayout();
    for (; *t; t++) {
        int g = (*t == ' ') ? -1 : GfFind(*t);
        w += (g < 0) ? 5 : sGfW[g] + 1;
    }
    return w > 0 ? w - 1 : 0;
}

static SDL_Texture *GfAtlas(SDL_Renderer *r, Uint32 core)
{
    int slot = -1;
    Uint32 soft;
    Uint32 *px;
    if (!sGfReady)
        GfLayout();
    for (int i = 0; i < GF_SLOTS; i++) {
        if (sGfTex[i] != NULL && sGfCore[i] == core)
            return sGfTex[i];
        if (sGfTex[i] == NULL && slot < 0)
            slot = i;
    }
    if (slot < 0)
        slot = 0;
    px = (Uint32 *)SDL_malloc(GF_ATLAS_W * 9 * sizeof(Uint32));
    if (px == NULL)
        return NULL;
    {
        // soft edge: the core colour, halfway to see-through
        Uint32 a = ((core >> 24) & 0xFF) * 6 / 10;
        soft = (core & 0x00FFFFFFu) | (a << 24);
    }
    memset(px, 0, GF_ATLAS_W * 9 * sizeof(Uint32));
    for (int i = 0; i < GF_COUNT; i++)
        for (int yy = 0; yy < 9; yy++)
            for (int xx = 0; xx < sGfW[i]; xx++) {
                char c = sPortGameGlyphs[i].rows[yy][xx];
                if (sGfX[i] + xx >= GF_ATLAS_W)
                    continue;
                if (c == '#')
                    px[yy * GF_ATLAS_W + sGfX[i] + xx] = core;
                else if (c == '+')
                    px[yy * GF_ATLAS_W + sGfX[i] + xx] = soft;
            }
    if (sGfTex[slot] != NULL)
        SDL_DestroyTexture(sGfTex[slot]);
    sGfTex[slot] = SDL_CreateTexture(r, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, GF_ATLAS_W, 9);
    sGfCore[slot] = core;
    if (sGfTex[slot] != NULL) {
        SDL_UpdateTexture(sGfTex[slot], NULL, px, GF_ATLAS_W * 4);
        SDL_SetTextureBlendMode(sGfTex[slot], SDL_BLENDMODE_BLEND);
    }
    SDL_free(px);
    return sGfTex[slot];
}

static int DrawGf(SDL_Renderer *r, int x, int y, const char *t, Uint32 core)
{
    SDL_Texture *tex = GfAtlas(r, core);
    int x0 = x;
    for (; *t; t++) {
        int g = (*t == ' ') ? -1 : GfFind(*t);
        if (g < 0) {
            x += 5;
            continue;
        }
        if (tex != NULL) {
            SDL_Rect src = { sGfX[g], 0, sGfW[g], 9 }, dst = { x, y, sGfW[g], 9 };
            SDL_RenderCopy(r, tex, &src, &dst);
        }
        x += sGfW[g] + 1;
    }
    return x - x0;
}

#define COL_LABEL_OFF 0xFF1F5F7Au
#define COL_LABEL_ON  0xFF173C78u
#define COL_VALUE_OFF 0xFF146E96u
#define COL_VALUE_ON  0xFF173C78u

// a 12 px tall slanted box like the value boxes of the game's rows
static void SlantBox(SDL_Renderer *r, int x, int y, int w, int h, Uint8 cr, Uint8 cg, Uint8 cb)
{
    for (int yy = 0; yy < h; yy++) {
        int sh = (h - 1 - yy) * 4 / h;
        FillRect(r, x + sh, y + yy, w - 4, 1, cr, cg, cb, 255);
    }
}

static void DrawTabsStrip(SDL_Renderer *r, int W, bool focused)
{
    static float sStripX = 0.0f;
    const int x0 = 152, x1 = W - 14, y = 6, h = 12;
    int cur = (sMenuOpen && sEmbedded) ? sPage + 1 : 0;
    int n = NUM_PAGES + 1;
    int xs[32], ws[32];
    int total = 0;

    for (int i = 0; i < n; i++) {
        ws[i] = GfWidth(i == 0 ? "VANILLA" : sPages[i - 1].title) + 14;
        xs[i] = total;
        total += ws[i] + 3;
    }
    {
        float want = (float)(xs[cur] + ws[cur] / 2) - (float)(x1 - x0) / 2.0f;
        float maxs = (float)(total - 3 - (x1 - x0));
        if (maxs < 0) maxs = 0;
        if (want < 0) want = 0;
        if (want > maxs) want = maxs;
        sStripX += (want - sStripX) * 0.35f;
        if (sStripX < want + 0.5f && sStripX > want - 0.5f) sStripX = want;
    }
    SDL_Rect clip = { x0 - 1, y - 2, x1 - x0 + 2, h + 4 };
    SDL_RenderSetClipRect(r, &clip);
    for (int i = 0; i < n; i++) {
        const char *t = (i == 0) ? "VANILLA" : sPages[i - 1].title;
        int tx = x0 + xs[i] - (int)sStripX;
        if (tx + ws[i] < x0 || tx > x1)
            continue;
        if (i == cur) {
            FillRect(r, tx, y, ws[i], h, 255, 205, 0, 255);
            if (focused && ((SDL_GetTicks() / 250) & 1))
                FillRect(r, tx, y + h - 1, ws[i], 1, 255, 255, 255, 255);
            DrawGf(r, tx + 7, y + 2, t, COL_LABEL_ON);
        } else {
            FillRect(r, tx + 1, y, ws[i] - 1, h, 49, 131, 164, 255);
            FillRect(r, tx, y + 1, 1, h - 2, 49, 131, 164, 255);
            DrawGf(r, tx + 7, y + 2, t, COL_LABEL_OFF);
        }
    }
    SDL_RenderSetClipRect(r, NULL);
    {
        static const Uint8 yellow[3] = { 255, 214, 40 };
        int idle = (int)((SDL_GetTicks() / 250) & 1);
        DrawArrow(r, x0 - 9 - idle, y + 1, -1, 10, yellow);
        DrawArrow(r, x1 + 4 + idle, y + 1, +1, 10, yellow);
    }
}

static void DrawTabsContent(SDL_Renderer *r, int W, int H, float dt, bool stripOnly)
{
    const struct MenuPage *page = &sPages[sPage];
    static int sScroll = 0;
    bool binding = page->kind != 0;
    int bx = (W > 300) ? 40 : 16, bw = W - 2 * bx;
    int rowsTop = 32, pitch = 15, rowH = 12;
    int vis = (H - rowsTop - 34) / pitch;
    int vw = (W > 300) ? 150 : 100;

    SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
    sUiAlpha = 255;
    sRowKick = Approach(sRowKick, 0.0f, dt * 6.0f);
    DrawTabsStrip(r, W, !stripOnly && sCursor < 0);
    if (stripOnly)
        return;

    if (page->count <= vis)
        sScroll = 0;
    else {
        if (sCursor >= 0 && sCursor < sScroll)
            sScroll = sCursor;
        if (sCursor >= sScroll + vis)
            sScroll = sCursor - vis + 1;
    }

    // the same cursor bounce as the game's own rows (8 frames at 60 Hz), plus a slide when the tab changes
    static const s8 sNextAnim[8] = { 8, 4, 1, -1, -2, -1, 1, 0 };
    static const s8 sPrevAnim[8] = { 1, 2, 5, 7, 8, 8, 8, 8 };
    static const s8 sTabAnim[14] = { 56, 44, 34, 25, 18, 12, 7, 3, 0, -3, -4, -3, -1, 0 };
    static int sLastCursor = -2, sPrevCur = -1, sLastPage = -1, sTabDir = 1, sTabScale = 1;
    static Uint32 sCurStart = 0, sPageStart = 0;
    static Uint32 sLastDrawT = 0;
    Uint32 nowT = SDL_GetTicks();
    if ((Uint32)(nowT - sLastDrawT) > 150)
        sLastPage = -1; // freshly entered from the vanilla tab
    sLastDrawT = nowT;
    if (sLastPage != sPage) {
        int d = sPage - sLastPage;
        if (sLastPage >= 0) {
            if (d > 1) d = -1;
            else if (d < -1) d = 1;
            sTabDir = d > 0 ? 1 : -1;
            sTabScale = 1;
            sPageStart = nowT;
        } else {
            sTabDir = sPage == 0 ? 1 : -1;
            sTabScale = 8; // comes in from beyond the edge, together with the vanilla tab leaving
            sPageStart = nowT;
        }
        sLastPage = sPage;
        sPrevCur = -1;
        sLastCursor = sCursor;
        sCurStart = nowT - 2000;
    }
    if (sCursor != sLastCursor) {
        sPrevCur = sLastCursor;
        sLastCursor = sCursor;
        sCurStart = nowT;
    }
    int curFr = (int)((nowT - sCurStart) * 60 / 1000);
    int pageFr = (int)((nowT - sPageStart) * 60 / 1000);

    for (int i = sScroll; i < page->count && i < sScroll + vis; i++) {
        bool sel = (i == sCursor);
        int y = rowsTop + (i - sScroll) * pitch;
        int x = sel ? bx - 8 : bx;
        if (curFr < 8) {
            if (i == sCursor)
                x = bx - 8 + sNextAnim[curFr];
            else if (i == sPrevCur)
                x = bx - 8 + sPrevAnim[curFr];
        }
        if (pageFr < 22) {
            int d = pageFr - (i - sScroll) / 2; // rows follow one after another
            if (d < 0) d = 0;
            if (d > 13) d = 13;
            x += sTabDir * sTabAnim[d] * sTabScale;
        }
        const char *label, *value = NULL;
        char buf[40];

        if (!binding) {
            const struct MenuItem *item = &page->items[i];
            label = item->label;
            if (item->value != NULL)
                value = item->names[*item->value - item->min];
        } else if (page->kind == 3 && i == 0) {
            label = "DEVICE";
            value = sCtlDev ? "GAMEPAD" : "KEYBOARD";
        } else if (i - (page->kind == 3) < B_COUNT) {
            int bi = i - (page->kind == 3);
            label = sBindName[bi];
            if (sCapture == bi)
                snprintf(buf, sizeof(buf), "%s", BindKind(page) == 1 ? "PRESS A KEY" : "PRESS A BUTTON");
            else if (BindKind(page) == 1)
                snprintf(buf, sizeof(buf), "%s", sKeyBind[bi] == SDLK_UNKNOWN ? "-" : SDL_GetKeyName(sKeyBind[bi]));
            else
                snprintf(buf, sizeof(buf), "%s", PadButtonName(sPadBind[bi]));
            value = buf;
        } else if (page->kind == 3 && i == CTL_MENU_ROW) {
            label = "MENU BUTTON";
            value = sMenuButtonNames[gPortOptions.menuButton % 3];
        } else
            label = "RESET TO DEFAULTS";

        if (sel) {
            FillRect(r, x, y, bw, rowH, 255, 205, 0, 255);
        } else {
            FillRect(r, x + 1, y, bw - 1, rowH, 49, 131, 164, 255);
            FillRect(r, x, y + 1, 1, rowH - 2, 49, 131, 164, 255);
        }
        DrawGf(r, x + 9, y + 2, label, sel ? COL_LABEL_ON : COL_LABEL_OFF);
        if (value != NULL) {
            int bxv = x + bw - vw - 8;
            int tw = GfWidth(value);
            int tx;
            if (sel)
                SlantBox(r, bxv, y, vw, rowH, 255, 255, 255);
            else
                SlantBox(r, bxv, y, vw, rowH, 36, 190, 222);
            tx = bxv + (vw - tw) / 2;
            if (tx < bxv + 3)
                tx = bxv + 3;
            if (sCapture >= 0 && sCapture == i - (page->kind == 3) && ((SDL_GetTicks() / 200) & 1))
                DrawGf(r, tx, y + 2, value, 0xFFC02828u);
            else
                DrawGf(r, tx, y + 2, value, sel ? COL_VALUE_ON : COL_VALUE_OFF);
            if (sel && (!binding || (page->kind == 3 && (i == 0 || i == CTL_MENU_ROW)))) {
                static const Uint8 arrow[3] = { 255, 205, 0 };
                static const Uint8 arrowDark[3] = { 23, 60, 120 };
                int k = (int)(sRowKick * 2.0f);
                int kl = sRowKickDir < 0 ? k : 0, kr = sRowKickDir > 0 ? k : 0;
                (void)arrow;
                DrawArrow(r, tx - 10 - kl, y + 2, -1, 8, arrowDark);
                DrawArrow(r, tx + tw + 5 + kr, y + 2, +1, 8, arrowDark);
            }
        }
    }

    // description under the list
    {
        char lines[3][96];
        char text[256];
        int n, dy = H - 32;

        if (sCapture >= 0)
            snprintf(text, sizeof(text), "%s", BindKind(page) == 1 ? "PRESS THE NEW KEY NOW. ESC CANCELS." : "PRESS THE NEW BUTTON OR TRIGGER NOW.");
        else if (sCursor < 0)
            snprintf(text, sizeof(text), "L AND R (OR LEFT AND RIGHT) SWITCH TABS. B GOES BACK.");
        else if (page->kind == 3 && sCursor == 0)
            snprintf(text, sizeof(text), "%s", "LEFT AND RIGHT SWITCH BETWEEN SETTING THE KEYBOARD AND THE GAMEPAD.");
        else if (page->kind == 3 && sCursor == CTL_MENU_ROW)
            snprintf(text, sizeof(text), "%s", "THE GAMEPAD BUTTON THAT OPENS THIS MENU. THE KEYBOARD ALWAYS USES ESC.");
        else if (binding)
            snprintf(text, sizeof(text), "%s", sCursor - (page->kind == 3) >= B_COUNT ? "SET EVERY BINDING BACK TO THE DEFAULT." : (BindKind(page) == 1 ? "PRESS ENTER, THEN THE KEY YOU WANT." : "PRESS A, THEN A GAMEPAD BUTTON OR TRIGGER."));
        else
            snprintf(text, sizeof(text), "%s", page->items[sCursor].desc != NULL ? page->items[sCursor].desc : "");
        FillRect(r, 0, dy - 2, W, 34, 6, 14, 40, 200);
        // 3/4 size so two or three lines fit the bar cleanly
        sTextScale = 0.75f;
        n = WrapText(text, (int)((W - 16) / 0.75f), lines);
        for (int i = 0; i < n; i++)
            DrawText(r, 8, dy + (n == 1 ? 10 : (n == 2 ? 6 : 2)) + i * (n == 3 ? 8 : 9), lines[i], 255, 255, 255);
        sTextScale = 1.0f;
    }
}

// ---------------------------------------------------------------- the OPTIONS screen in the game picture
// The game's own page (Port_OptionsVanilla, from the OPTIONS screen) and the PC tabs are both drawn by
// port_options_ui.c, straight into the frame.

static u8 sVanAsked, sVanCursor, sVanSound, sVanLevel, sVanTimeOff;
static char sVanName[8];

// a name as the game stores it: indexes into the CHANGE NAME grid (rows of 11 from index 77)
static char NameChar(u16 c)
{
    static const char *const sRows[9] = { " !\"#$%&'()*", "+,-./:;<=>?", "0123456789 ", "@ABCDEFGHIJ", "KLMNOPQRSTU",
                                          "VWXYZ[\\]^_ ", "`abcdefghij", "klmnopqrstu", "vwxyz{|}~  " };
    int i = (int)c - 77;
    if (i < 0 || i >= 99)
        return '?';
    return sRows[i / 11][i % 11];
}

void Port_OptionsVanilla(int cursorItem, int soundTest, int level, int timeLimitOff, const u16 *name)
{
    int i;
    sVanAsked = 1;
    sVanCursor = cursorItem;
    sVanSound = soundTest;
    sVanLevel = level;
    sVanTimeOff = timeLimitOff;
    for (i = 0; i < 6 && name[i] != 0xFFFF; i++)
        sVanName[i] = NameChar(name[i]);
    sVanName[i] = 0;
}

static void OpTabs(int cur)
{
    int i, n = NUM_PAGES + 1;
    Port_OpUiBegin(n, cur);
    Port_OpUiTab(0, "VANILLA");
    for (i = 1; i < n; i++)
        Port_OpUiTab(i, sPages[i - 1].title);
}

static void OpVanillaPage(int keepPopups)
{
    // the rows the game shows: PLAYER DATA, LEVEL, TIME UP, SOUND TEST (once unlocked), DELETE GAME DATA, END
    static const char *const sLabels[8] = { "PLAYER DATA", "LEVEL", "TIME UP", NULL, NULL, "SOUND TEST", "DELETE GAME DATA", "END" };
    static const char *const sHelp[8] = { "CHANGE YOUR NAME AND SEE YOUR RECORDS.", "HOW HARD THE BOSSES ARE.",
                                          "ON: A LIFE IS LOST AT 10 MINUTES IN A STAGE.", NULL, NULL,
                                          "LISTEN TO THE MUSIC AND SOUND EFFECTS.", "ERASE ALL SAVED PROGRESS.", "LEAVE THE OPTIONS." };
    int i, row = 0, cursorRow = -1;
    OpTabs(0);
    for (i = 0; i < 8; i++) {
        const char *v = NULL;
        if (sLabels[i] == NULL || (i == 5 && !sVanSound))
            continue;
        if (i == 0)
            v = sVanName;
        else if (i == 1)
            v = sVanLevel == DIFFICULTY_EASY ? "EASY" : "NORMAL";
        else if (i == 2)
            v = sVanTimeOff ? "OFF" : "ON";
        if (i == sVanCursor)
            cursorRow = row;
        Port_OpUiRow(sLabels[i], v, 0, 0, 0);
        row++;
    }
    Port_OpUiEnd(cursorRow, (sVanCursor < 8 && sHelp[sVanCursor]) ? sHelp[sVanCursor] : "", keepPopups);
}

// key names the options font can show: symbols it has no letter for are spelled out
static const char *KeyLabel(const char *name)
{
    static const char *const sSym[][2] = { { "\\", "BACKSLASH" }, { "[", "LEFT BRACKET" }, { "]", "RIGHT BRACKET" },
                                           { ";", "SEMICOLON" }, { "`", "BACKQUOTE" }, { "#", "HASH" }, { "*", "ASTERISK" },
                                           { "&", "AMPERSAND" }, { "\"", "QUOTE" }, { "<", "LESS" }, { ">", "GREATER" },
                                           { "@", "AT" }, { "^", "CARET" }, { "$", "DOLLAR" }, { "~", "TILDE" } };
    int i;
    for (i = 0; i < (int)(sizeof(sSym) / sizeof(sSym[0])); i++)
        if (!strcmp(name, sSym[i][0]))
            return sSym[i][1];
    return name;
}

static void OpTabsPage(void)
{
    const struct MenuPage *page = &sPages[sPage];
    bool binding = page->kind != 0;
    int i, first = 0, cur = sPage + 1;
    char text[256];
#if (GAME == GAME_SA2)
    if (sPage >= ALL_PAGES)
        cur = sDebugPage + 1; // a page opened from DEBUG
#endif
    OpTabs(cur);
    if (page->count > 12 && sCursor >= 12)
        first = sCursor - 11;
    for (i = first; i < page->count && i < first + 12; i++) {
        const char *label, *value = NULL;
        char buf[40];
        int arrows = 0, capture = 0;
        if (!binding) {
            const struct MenuItem *item = &page->items[i];
            label = item->label;
            if (item->value != NULL) {
                value = item->names[*item->value - item->min];
                arrows = 1;
            }
        } else if (page->kind == 3 && i == 0) {
            label = "DEVICE";
            value = sCtlDev ? "GAMEPAD" : "KEYBOARD";
            arrows = 1;
        } else if (i - (page->kind == 3) < B_COUNT) {
            int bi = i - (page->kind == 3);
            label = sBindName[bi];
            if (sCapture == bi)
                capture = BindKind(page) == 1 ? 1 : 2;
            if (BindKind(page) == 1)
                snprintf(buf, sizeof(buf), "%s", sKeyBind[bi] == SDLK_UNKNOWN ? "" : KeyLabel(SDL_GetKeyName(sKeyBind[bi])));
            else
                snprintf(buf, sizeof(buf), "%s", PadButtonName(sPadBind[bi]));
            value = buf;
        } else if (page->kind == 3 && i == CTL_MENU_ROW) {
            label = "MENU BUTTON";
            value = sMenuButtonNames[gPortOptions.menuButton % 3];
            arrows = 1;
        } else
            label = "RESET TO DEFAULTS";
        Port_OpUiRow(label, value, arrows, capture, (SDL_GetTicks() / 200) & 1);
    }
    if (sCapture >= 0)
        snprintf(text, sizeof(text), "%s", BindKind(page) == 1 ? "PRESS THE NEW KEY NOW. ESC CANCELS." : "PRESS THE NEW BUTTON OR TRIGGER NOW.");
    else if (sCursor < 0)
        snprintf(text, sizeof(text), "L AND R (OR LEFT AND RIGHT) SWITCH TABS. B GOES BACK.");
    else if (page->kind == 3 && sCursor == 0)
        snprintf(text, sizeof(text), "%s", "LEFT AND RIGHT SWITCH BETWEEN SETTING THE KEYBOARD AND THE GAMEPAD.");
    else if (page->kind == 3 && sCursor == CTL_MENU_ROW)
        snprintf(text, sizeof(text), "%s", "THE GAMEPAD BUTTON THAT OPENS THIS MENU. THE KEYBOARD ALWAYS USES ESC.");
    else if (binding)
        snprintf(text, sizeof(text), "%s", sCursor - (page->kind == 3) >= B_COUNT ? "SET EVERY BINDING BACK TO THE DEFAULT." : (BindKind(page) == 1 ? "PRESS ENTER, THEN THE KEY YOU WANT." : "PRESS A, THEN A GAMEPAD BUTTON OR TRIGGER."));
    else
        snprintf(text, sizeof(text), "%s", page->items[sCursor].desc != NULL ? page->items[sCursor].desc : "");
    Port_OpUiEnd(sCursor < 0 ? -1 : sCursor - first, text, 0);
}

// Called once per frame after the GBA picture is drawn
// The boost gauge: a plate under the ring counter with the speed-up item's shoe and segments that fill with the
// gauge; when it is full they blink at the rate of the ring counter at zero rings. Drawn into the game picture.
#include "port_boost_gfx.h"

static void GaugePiece(u16 *f, const u16 *px, int w, int h, int x, int y)
{
    int i, j, bld = REG_BLDCNT, evy = REG_BLDY & 31, mode = (bld >> 6) & 3;
    bool dark = (mode == 3 || mode == 2) && (bld & 0x10) && evy > 0; // the stage's own fades take the HUD too
    if (evy > 16)
        evy = 16;
    for (j = 0; j < h; j++)
        for (i = 0; i < w; i++) {
            u16 c = px[j * w + i];
            int r, g, b;
            if (!(c & 0x8000) || x + i < 0 || x + i >= DISPLAY_WIDTH || y + j < 0 || y + j >= DISPLAY_HEIGHT)
                continue;
            r = c & 31, g = (c >> 5) & 31, b = (c >> 10) & 31;
            if (dark && mode == 3)
                r -= r * evy / 16, g -= g * evy / 16, b -= b * evy / 16;
            else if (dark)
                r += (31 - r) * evy / 16, g += (31 - g) * evy / 16, b += (31 - b) * evy / 16;
            f[(y + j) * DISPLAY_WIDTH + x + i] = r | (g << 5) | (b << 10);
        }
}

static void ComposeBoostGauge(u16 *f)
{
    int k, gauge = gPortBoostGauge, lit;
    bool blink;
    if (gGameStageTask == NULL || sMenuOpen || !gPortBoostShow || !gPortOptions.hudGauge || !sStageUiNow)
        return;
    if (gauge < 0)
        gauge = 0;
    lit = gauge >= 100 ? GAUGE_SEG_COUNT : gauge * GAUGE_SEG_COUNT / 100;
    blink = gauge >= 100 && (gStageTime & 0x10);
    GaugePiece(f, sGauge_plate, GAUGE_PLATE_W, GAUGE_PLATE_H, GAUGE_PLATE_X, GAUGE_PLATE_Y);
    GaugePiece(f, sGauge_icon_shoe, GAUGE_ICON_SHOE_W, GAUGE_ICON_SHOE_H, GAUGE_ICON_X, GAUGE_ICON_Y);
    for (k = 0; k < GAUGE_SEG_COUNT; k++)
        GaugePiece(f, k >= lit ? sGauge_seg_empty : (blink ? sGauge_seg_lit_flash : sGauge_seg_lit), GAUGE_SEG_LIT_W, GAUGE_SEG_LIT_H,
                   GAUGE_SEG_X0 + k * GAUGE_SEG_STEP, GAUGE_SEG_Y);
}

// The speedometer (NUMBER, NUMBER + BAR or ROUND DIAL) in the HUD's own plates and digits, bottom right or
// bottom left. Drawn into the game picture.
typedef struct {
    u16 w, h;
    const u16 *px;
} SpPiece;
#include "port_speedo_gfx.h"

#define SP_MAX_SPEED (14 * 256) // subpixels a frame at the top of the scale

static void SpDraw(u16 *f, const SpPiece *p, int x, int y) { GaugePiece(f, p->px, p->w, p->h, x, y); }

static void SpString(u16 *f, const SpPiece *const *g, int n, int x, int y)
{
    int i;
    for (i = 0; i < n; i++)
        SpDraw(f, g[i], x + 8 * i, y);
}

static int SpZone(int i, int n) { return 2 * i + 1 < n ? 0 : (4 * (2 * i + 1) < 6 * n ? 1 : 2); }

static void ComposeSpeedo(u16 *f)
{
    static const SpPiece *const sKmh[] = { &sSpPiece_gK, &sSpPiece_gM, &sSpPiece_gslash, &sSpPiece_gH };
    static const SpPiece *const sMph[] = { &sSpPiece_gM, &sSpPiece_gP, &sSpPiece_gH };
    static const SpPiece *const sPxs[] = { &sSpPiece_gP, &sSpPiece_gX, &sSpPiece_gslash, &sSpPiece_gS };
    const SpPiece *const *unit;
    const SpPiece *digs[3];
    int u = ABS(gPortSpeed), v, nu, k, left = gPortOptions.speedoSide;
    if (gGameStageTask == NULL || sMenuOpen || !gPortOptions.speedo || !sHudLiveNow || !sStageUiNow)
        return;
    switch (gPortOptions.speedoUnits) {
        case 1: v = u * 932 / 25600, unit = sMph, nu = 3; break;
        case 2: v = u * 60 / 256, unit = sPxs, nu = 4; break;
        default: v = u * 15 / 256, unit = sKmh, nu = 4; break;
    }
    if (v > 999)
        v = 999;
    digs[0] = sSpDigits[v / 100], digs[1] = sSpDigits[(v / 10) % 10], digs[2] = sSpDigits[v % 10];
    if (gPortOptions.speedo == 3) { // round dial with the unit on a plate beside it
        int x = left ? 44 : 377, y = 189, tw = 4 + 8 * nu, tx = left ? 94 : 374 - tw, lit, s, i, j;
        SpDraw(f, &sSpPiece_dial_face, x, y);
        lit = u * SP_BAND_SEGS / SP_MAX_SPEED;
        if (lit > SP_BAND_SEGS)
            lit = SP_BAND_SEGS;
        for (k = 0; k < lit; k++)
            for (i = sSpBandStart[k]; i < sSpBandStart[k + 1]; i++) {
                u16 c = sSpRamp[SpZone(k, SP_BAND_SEGS)][sSpBand[i][2]] | 0x8000;
                GaugePiece(f, &c, 1, 1, x + sSpBand[i][0], y + sSpBand[i][1]);
            }
        s = u * (SP_NEEDLE_FRAMES - 1) / SP_MAX_SPEED;
        if (s > SP_NEEDLE_FRAMES - 1)
            s = SP_NEEDLE_FRAMES - 1;
        SpDraw(f, sSpNeedles[s], x, y);
        for (j = 0; j < SP_HUB_H; j++)
            for (i = 0; i < SP_HUB_W; i++) {
                u16 c = SP_HUB_COLOUR | 0x8000;
                GaugePiece(f, &c, 1, 1, x + SP_HUB_X + i, y + SP_HUB_Y + j);
            }
        SpString(f, digs, 3, x + 12, y + 30);
        SpDraw(f, nu == 3 ? &sSpPiece_plate_tab_28 : &sSpPiece_plate_tab_36, tx, 219);
        SpString(f, unit, nu, tx + 2, 221);
        return;
    }
    {
        int bar = gPortOptions.speedo == 2, w = 32 + 8 * nu, h = bar ? 22 : 17, x = left ? 44 : 424 - w, y = 236 - h;
        const SpPiece *plate = bar ? (nu == 3 ? &sSpPiece_plate_bar_56 : &sSpPiece_plate_bar_64) : (nu == 3 ? &sSpPiece_plate_num_56 : &sSpPiece_plate_num_64);
        static const SpPiece *const sCell[4] = { &sSpPiece_cell_blue, &sSpPiece_cell_cyan, &sSpPiece_cell_red, &sSpPiece_cell_empty };
        SpDraw(f, plate, x, y);
        SpString(f, digs, 3, x + 2, y + 2);
        SpString(f, unit, nu, x + 30, y + 2);
        if (bar) {
            int n = (w - 4) / 4, lit = u * n / SP_MAX_SPEED;
            if (lit > n)
                lit = n;
            for (k = 0; k < n; k++)
                SpDraw(f, sCell[k < lit ? SpZone(k, n) : 3], x + 2 + 4 * k, y + 16);
        }
    }
}

void Port_OptionsCompose(u16 *frame)
{
    ComposeBoostGauge(frame);
    ComposeSpeedo(frame);
    if (sMenuOpen && sEmbedded) {
        gPortWideScreen = 1;
        OpTabsPage();
    } else if (sVanAsked) {
        // the game's page; when the OPTIONS screen did not ask for its tabs this frame, one of its menus is open
        OpVanillaPage(!sTabsFrame);
    }
    sVanAsked = 0;
    sTabsFrame = 0;
    Port_OpUiCompose(frame);
}

static SDL_Texture *sTabTex = NULL;
static int sTabTexW = 0, sTabTexH = 0;

// Drawn at the game's own pixel size and placed exactly where the game view is, so it scales like the vanilla rows
static void DrawTabsScreen(SDL_Renderer *r, float dt, bool stripOnly)
{
    bool native = NativeScreen();
    int W = native ? 240 : DISPLAY_WIDTH, H = native ? 160 : DISPLAY_HEIGHT;
    SDL_Rect d;

    if (sTabTex == NULL || sTabTexW != W || sTabTexH != H) {
        if (sTabTex != NULL)
            SDL_DestroyTexture(sTabTex);
        sTabTex = SDL_CreateTexture(r, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_TARGET, W, H);
        sTabTexW = W;
        sTabTexH = H;
        if (sTabTex != NULL) {
            SDL_SetTextureBlendMode(sTabTex, SDL_BLENDMODE_BLEND);
#if SDL_VERSION_ATLEAST(2, 0, 12)
            SDL_SetTextureScaleMode(sTabTex, SDL_ScaleModeNearest);
#endif
        }
    }
    if (sTabTex == NULL)
        return;
    SDL_RenderSetLogicalSize(r, 0, 0);
    SDL_SetRenderTarget(r, sTabTex);
    SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_NONE);
    SDL_SetRenderDrawColor(r, 0, 0, 0, 0);
    SDL_RenderClear(r);
    DrawTabsContent(r, W, H, dt, stripOnly);
    SDL_SetRenderTarget(r, NULL);
    SDL_RenderSetLogicalSize(r, DISPLAY_WIDTH, DISPLAY_HEIGHT);
    d.x = native ? (DISPLAY_WIDTH - 360) / 2 : 0;
    d.y = 0;
    d.w = native ? 360 : DISPLAY_WIDTH;
    d.h = DISPLAY_HEIGHT;
    SDL_RenderCopy(r, sTabTex, NULL, &d);
}

static SDL_Texture *sMenuTex = NULL;

// The menu is drawn into its own 640x360 texture and scaled once, so it stays
// pixel-exact (no gaps between rows) at any window size.
static void DrawMenu(SDL_Renderer *r, float dt)
{
    if (sMenuTex == NULL) {
        sMenuTex = SDL_CreateTexture(r, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_TARGET, MENU_W, MENU_H);
        if (sMenuTex != NULL) {
            SDL_SetTextureBlendMode(sMenuTex, SDL_BLENDMODE_BLEND);
#if SDL_VERSION_ATLEAST(2, 0, 12)
            SDL_SetTextureScaleMode(sMenuTex, SDL_ScaleModeNearest);
#endif
        }
    }
    if (sMenuTex == NULL) {
        SDL_RenderSetLogicalSize(r, MENU_W, MENU_H);
        DrawMenuInner(r, dt);
        SDL_RenderSetLogicalSize(r, DISPLAY_WIDTH, DISPLAY_HEIGHT);
        return;
    }
    SDL_RenderSetLogicalSize(r, 0, 0);
    SDL_SetRenderTarget(r, sMenuTex);
    SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_NONE);
    SDL_SetRenderDrawColor(r, 0, 0, 0, 0);
    SDL_RenderClear(r);
    DrawMenuInner(r, dt);
    SDL_SetRenderTarget(r, NULL);
    SDL_RenderSetLogicalSize(r, DISPLAY_WIDTH, DISPLAY_HEIGHT);
    {
        SDL_Rect d = { 0, 0, DISPLAY_WIDTH, DISPLAY_HEIGHT };
        SDL_RenderCopy(r, sMenuTex, NULL, &d);
    }
}

#define PORT_BAR_MAX 10
static int sBarX[PORT_BAR_MAX], sBarY[PORT_BAR_MAX], sBarSel[PORT_BAR_MAX], sBarBox[PORT_BAR_MAX];
static Uint32 sBarStamp[PORT_BAR_MAX];
static Uint32 sBarSeq[PORT_BAR_MAX], sDrawSeq = 0;

// Called by the OPTIONS screen for every row sprite it draws (game coordinates of the 200 px wide bar)
void Port_OptionsBar(int idx, int x, int y, int selected, int boxX)
{
    if (idx < 0 || idx >= PORT_BAR_MAX)
        return;
    sBarX[idx] = x;
    sBarY[idx] = y;
    sBarSel[idx] = selected;
    sBarBox[idx] = boxX;
    sBarStamp[idx] = SDL_GetTicks() | 1;
    sBarSeq[idx] = sDrawSeq;
}

static void DrawOptionsBars(SDL_Renderer *r)
{
    Uint32 now = SDL_GetTicks();
    sDrawSeq++;
    for (int i = 0; i < PORT_BAR_MAX; i++) {
        int x, y;
        // fresh = drawn by the game within the last few milliseconds, or within the last couple of frames
        if (sBarStamp[i] == 0 || ((Uint32)(now - sBarStamp[i]) > 60 && (Uint32)(sDrawSeq - sBarSeq[i]) > 2))
            continue;
        x = sBarX[i] + 199;
        y = sBarY[i] + 2;
        {
            int end = x + PORT_OPTIONS_ROW_DX + 1;
            int bw = sBarSel[i] ? 72 : 64;
            int bx0 = sBarBox[i], bx1 = sBarBox[i] + bw; // the value box (a sprite) stays visible
            Uint8 cr = sBarSel[i] ? 255 : 49, cg = sBarSel[i] ? 205 : 131, cb = sBarSel[i] ? 0 : 164;
            if (sBarBox[i] <= -900 || bx1 <= x || bx0 >= end) {
                FillRect(r, x, y, end - x, 12, cr, cg, cb, 255);
            } else {
                if (bx0 > x)
                    FillRect(r, x, y, bx0 - x, 12, cr, cg, cb, 255);
                if (bx1 < end)
                    FillRect(r, bx1, y, end - bx1, 12, cr, cg, cb, 255);
                // the corners of the slanted box are see-through: paint them in the bar's colour
                for (int yy = 0; yy < 12; yy++) {
                    int sh = (11 - yy) * 4 / 12;
                    if (sh > 0)
                        FillRect(r, bx0, y + yy, sh, 1, cr, cg, cb, 255);
                    if (4 - sh > 0)
                        FillRect(r, bx1 - (4 - sh), y + yy, 4 - sh, 1, cr, cg, cb, 255);
                }
            }
        }
    }
}

static bool sRowActive = false;
static int sRowX, sRowY;
static bool sRowSel;

static Uint32 sRowStamp = 0;
void Port_OptionsRow(int x, int y, int selected)
{
    sRowStamp = SDL_GetTicks();
    sRowActive = true;
    sRowX = x;
    sRowY = y;
    sRowSel = selected != 0;
}


/* ------------------------------------------------------------------------- */
/* Boost gauge + effect                                                      */
/* ------------------------------------------------------------------------- */

static SDL_Texture *sBoostFxTex = NULL;


#if (GAME == GAME_SA2)
static void DrawDebugInfo(SDL_Renderer *r)
{
    char buf[40];
    int y = 44, w = 215;

    if (!gPortOptions.dbgInfo || !sHudLiveNow) {
        return;
    }
    FillRect(r, 2, y - 3, w + 8, 5 * 11 + 6, 0, 0, 0, 140);
    snprintf(buf, sizeof(buf), "X %d", (int)gPortPosX);
    DrawText(r, 6, y, buf, 255, 255, 255);
    snprintf(buf, sizeof(buf), "Y %d", (int)gPortPosY);
    DrawText(r, 6, y + 11, buf, 255, 255, 255);
    snprintf(buf, sizeof(buf), "SPD %d.%02d  %d.%02d", (int)(gPortSpdX / 256), (int)(ABS((int)gPortSpdX) * 100 / 256 % 100),
             (int)(gPortSpdY / 256), (int)(ABS((int)gPortSpdY) * 100 / 256 % 100));
    DrawText(r, 6, y + 22, buf, 180, 230, 255);
    snprintf(buf, sizeof(buf), "RINGS %d  LIVES %d", (int)gRingCount, (int)gNumLives);
    DrawText(r, 6, y + 33, buf, 255, 220, 120);
    snprintf(buf, sizeof(buf), "RUMBLE %s #%d %d/%d %dMS %s", Port_RumbleAvailable() ? "PAD" : "NO PAD", gPortRumbleCount, gPortRumbleLow,
             gPortRumbleHigh, gPortRumbleMs, gPortRumbleOk ? "OK" : "FAIL");
    DrawText(r, 6, y + 44, buf, 255, 150, 255);
}
#endif

static SDL_Texture *sEggLogoTex;
static void EnsureEggLogoTex(SDL_Renderer *r);

// Boss Rush: the lives counter, but with the Eggman emblem; counts the chances left
static void DrawRushChances(SDL_Renderer *r)
{
    char buf[16];
    int n = BossRushChancesLeft();
    int x = 6, y = DISPLAY_HEIGHT - 30;

    if (!gBossRushActive)
        return;
    EnsureEggLogoTex(r);
    FillRect(r, x, y, 62, 24, 0, 0, 0, 150);
    FillRect(r, x, y, 62, 1, 255, 255, 255, 200);
    FillRect(r, x, y + 23, 62, 1, 255, 255, 255, 200);
    if (sEggLogoTex != NULL) {
        SDL_Rect sh = { x + 4, y + 4, 28, 20 };
        SDL_Rect dst = { x + 3, y + 3, 28, 20 };
        SDL_SetTextureColorMod(sEggLogoTex, 0, 0, 0);
        SDL_RenderCopy(r, sEggLogoTex, NULL, &sh);
        SDL_SetTextureColorMod(sEggLogoTex, 235, 40, 30);
        SDL_RenderCopy(r, sEggLogoTex, NULL, &dst);
    }
    if (n < 0)
        snprintf(buf, sizeof(buf), "X INF");
    else
        snprintf(buf, sizeof(buf), "X %d", n);
    DrawText(r, x + 35, y + 8, buf, 255, 255, 255);
}

static void DrawBoostHud(SDL_Renderer *r)
{
    if (gGameStageTask == NULL || sMenuOpen) {
        return;
    }
#if (GAME == GAME_SA2)
    DrawDebugInfo(r);
#endif
    if (!gPortBoostShow) {
        return;
    }
    Uint32 ms = SDL_GetTicks();

    // effect around the player while boosting (frames from the boost effect sheet)
    if (gPortBoostActive) {
        if (!sBoostFxTex) {
            sBoostFxTex = SDL_CreateTexture(r, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, PORT_BOOSTFX_W, PORT_BOOSTFX_H);
            if (sBoostFxTex) {
                SDL_UpdateTexture(sBoostFxTex, NULL, sPortBoostFx, PORT_BOOSTFX_W * 4);
                SDL_SetTextureBlendMode(sBoostFxTex, SDL_BLENDMODE_BLEND);
            }
        }
        if (sBoostFxTex) {
            int f = (int)((ms / 45) % 4);
            SDL_Rect src = { f * PORT_BOOSTFX_FRAME_W, 0, PORT_BOOSTFX_FRAME_W, PORT_BOOSTFX_H };
            double ang = (double)gPortBoostRot * 360.0 / 256.0; // clockwise degrees
            double rad = ang * 3.14159265358979 / 180.0;
            double back = gPortBoostFaceLeft ? -4.0 : 4.0; // a little ahead of the player
            double up = -4.0;
            // offset from the player's centre, rotated along with the ground
            double ox = back * cos(rad) - up * sin(rad);
            double oy = back * sin(rad) + up * cos(rad);
            SDL_Rect dst = { (int)(gPortBoostX + ox - PORT_BOOSTFX_FRAME_W / 2), (int)(gPortBoostY + oy - PORT_BOOSTFX_H / 2), PORT_BOOSTFX_FRAME_W, PORT_BOOSTFX_H };
            SDL_SetTextureAlphaMod(sBoostFxTex, 150);
            // the sprite points left: flip it when running right
            SDL_RenderCopyEx(r, sBoostFxTex, &src, &dst, ang, NULL, gPortBoostFaceLeft ? SDL_FLIP_NONE : SDL_FLIP_HORIZONTAL);
        }
    }
}

// "PC SETTINGS" drawn with the game's own letter shapes so it matches the other rows
static SDL_Texture *sLabelTex[2] = { NULL, NULL };
#define LABEL_H 9
#define LABEL_MAXW 128

static SDL_Texture *GetLabelTexture(SDL_Renderer *r, int selected)
{
    static const char *const *letters[] = { sGameLetter_P, sGameLetter_C, NULL, sGameLetter_S, sGameLetter_E, sGameLetter_T, sGameLetter_T, sGameLetter_I, sGameLetter_N, sGameLetter_G, sGameLetter_S };
    static int sLabelW = 0;
    Uint32 px[LABEL_MAXW * LABEL_H];
    Uint32 core = selected ? 0xFF4A7362u : 0xFF20627Bu;
    Uint32 soft = selected ? 0xFF20627Bu : 0xFF296A8Bu;
    int x = 0;

    if (sLabelTex[selected] != NULL)
        return sLabelTex[selected];
    memset(px, 0, sizeof(px));
    for (int i = 0; i < (int)(sizeof(letters) / sizeof(letters[0])); i++) {
        if (letters[i] == NULL) {
            x += 4;
            continue;
        }
        int w = (int)strlen(letters[i][0]);
        for (int yy = 0; yy < LABEL_H; yy++)
            for (int xx = 0; xx < w && x + xx < LABEL_MAXW; xx++) {
                char c = letters[i][yy][xx];
                if (c == '#')
                    px[yy * LABEL_MAXW + x + xx] = core;
                else if (c == '+')
                    px[yy * LABEL_MAXW + x + xx] = soft;
            }
        x += w + 1;
    }
    sLabelW = x;
    (void)sLabelW;
    sLabelTex[selected] = SDL_CreateTexture(r, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, LABEL_MAXW, LABEL_H);
    if (sLabelTex[selected] != NULL) {
        SDL_UpdateTexture(sLabelTex[selected], NULL, px, LABEL_MAXW * 4);
        SDL_SetTextureBlendMode(sLabelTex[selected], SDL_BLENDMODE_BLEND);
        SDL_SetTextureScaleMode(sLabelTex[selected], SDL_ScaleModeNearest);
    }
    return sLabelTex[selected];
}


// Info box shown next to the character wheel on the character select screen.
// Everything in the texts below is official profile / manual information.
typedef struct {
    const char *profile, *about, *abilities, *extraHead, *extra;
} CharBlurb;

static const CharBlurb sCharBlurbs[5] = {
    { "Hedgehog - Age 15|100 cm - 35 kg",
      "The series' hero, famous for his speed. He sets off to rescue his friends from Dr. Eggman.",
      "In the air: Double Spin Attack, Homing Attack. B: Skid Attack, or Bounce in the air.", "LIKES",
      "Chili dogs, music and fast-moving things." },
    { "Rabbit - Age 6|70 cm - 12 kg",
      "A polite young rabbit who debuts here, with her Chao Cheese. Eggman kidnapped her mother.",
      "Flies with her ears for about 4 seconds. B: Cheese attacks a nearby enemy.", "UNLOCK", "Beat the first boss as Sonic." },
    { "Fox - Age 8|80 cm - 20 kg", "A gentle two-tailed fox who loves robots. Dr. Eggman has kidnapped him.",
      "Spins his tails to fly for about 8 seconds. B: Tail swipe.", "UNLOCK", "Beat the third boss as Sonic." },
    { "Echidna - Age 16|110 cm - 40 kg", "Sonic's rival and friend, guardian of the Master Emerald. Eggman has kidnapped him.",
      "Glides through the air and climbs walls. B: Double punch.", "UNLOCK", "Beat the fifth boss as Sonic." },
    { "Hedgehog - Age 12|90 cm - 25 kg", "A pink hedgehog who spends her time following Sonic, whom she adores.",
      "Fights with her hammer: B swings it, and in the air she spins it around her. No Spin Dash.", "UNLOCK",
      "Secret character." },
};
static const char *const sLockedUnlock[5] = { "", "Beat the first boss as Sonic.", "Beat the third boss as Sonic.", "Beat the fifth boss as Sonic.",
                                              "Secret character." };

static SDL_Texture *sInfoFontTex = NULL;

static void CreateInfoFont(SDL_Renderer *r)
{
    Uint32 *px;
    int w = 16 * PORT_PFONT_W, h = 6 * PORT_PFONT_H, i;
    SDL_Surface *surf = SDL_CreateRGBSurfaceWithFormat(0, w, h, 32, SDL_PIXELFORMAT_ARGB8888);
    if (surf == NULL)
        return;
    px = (Uint32 *)surf->pixels;
    for (i = 0; i < w * h; i++) {
        unsigned v = (sPFontPix[i / 4] >> ((i & 3) * 2)) & 3;
        px[i] = v == 2 ? 0xFFFFFFFFu : (v == 1 ? 0xFF0A0A28u : 0x00000000u);
    }
    sInfoFontTex = SDL_CreateTextureFromSurface(r, surf);
    SDL_FreeSurface(surf);
    if (sInfoFontTex != NULL) {
        SDL_SetTextureBlendMode(sInfoFontTex, SDL_BLENDMODE_BLEND);
#if SDL_VERSION_ATLEAST(2, 0, 12)
        SDL_SetTextureScaleMode(sInfoFontTex, SDL_ScaleModeNearest);
#endif
    }
}

static int InfoTextW(const char *t)
{
    int w = 0;
    for (; *t != '\0'; t++)
        w += sPFontAdv[(*t < 32 || *t > 126) ? '?' - 32 : *t - 32];
    return w;
}

static void InfoText(SDL_Renderer *r, int x, int y, const char *t, Uint8 cr, Uint8 cg, Uint8 cb, Uint8 ca)
{
    SDL_SetTextureColorMod(sInfoFontTex, cr, cg, cb);
    SDL_SetTextureAlphaMod(sInfoFontTex, ca);
    for (; *t != '\0'; t++) {
        int g = (*t < 32 || *t > 126) ? '?' - 32 : *t - 32;
        if (*t != ' ') {
            SDL_Rect src = { (g % 16) * PORT_PFONT_W, (g / 16) * PORT_PFONT_H, PORT_PFONT_W, PORT_PFONT_H };
            SDL_Rect dst = { x - PORT_PFONT_OX, y - PORT_PFONT_OY, PORT_PFONT_W, PORT_PFONT_H };
            SDL_RenderCopy(r, sInfoFontTex, &src, &dst);
        }
        x += sPFontAdv[g];
    }
}

// greedy word wrap; returns the number of lines written (at most maxLines)
static int InfoWrap(const char *s, int maxw, char lines[6][96], int maxLines)
{
    int n = 0;
    lines[0][0] = '\0';
    while (*s != '\0') {
        char word[64];
        int wl = 0;
        char trial[96];
        while (*s == ' ')
            s++;
        while (*s != '\0' && *s != ' ' && wl < 63)
            word[wl++] = *s++;
        word[wl] = '\0';
        if (wl == 0)
            break;
        snprintf(trial, sizeof(trial), lines[n][0] ? "%s %s" : "%s%s", lines[n], word);
        if (lines[n][0] && InfoTextW(trial) > maxw) {
            if (n + 1 >= maxLines)
                break;
            n++;
            snprintf(lines[n], 96, "%s", word);
        } else {
            snprintf(lines[n], 96, "%s", trial);
        }
    }
    return lines[0][0] ? n + 1 : 0;
}

static void DrawCharInfo(SDL_Renderer *r, float dt)
{
    static float sT = 0.0f; // box slide-in
    static float sTxt = 1.0f; // text fade while switching character
    static int sShown = 0;
    static int sShownLocked = 0;
    const int want = sCharInfoNow;
    const int bx = 241, bw = 183, by = 50, bh = 187;
    // same palette as the screen's own parts: black, white and the wheel's orange
    static const Uint8 cBlack[3] = { 0, 0, 0 };
    static const Uint8 cWhite[3] = { 255, 255, 255 };
    static const Uint8 cOrange[3] = { 255, 150, 0 };
    static const Uint8 cPanel[3] = { 12, 24, 72 };

    if (sInfoFontTex == NULL)
        CreateInfoFont(r);
    sT = Approach(sT, want ? 1.0f : 0.0f, dt / (want ? 0.30f : 0.14f));
    if (want && (want != sShown || sCharLockedNow != sShownLocked)) {
        sTxt = Approach(sTxt, 0.0f, dt / 0.10f);
        if (sTxt <= 0.0f || sShown == 0) {
            sShown = want;
            sShownLocked = sCharLockedNow;
        }
    } else {
        sTxt = Approach(sTxt, 1.0f, dt / 0.14f);
    }
    if (sT <= 0.0f || sShown <= 0 || sShown > 5 || sInfoFontTex == NULL)
        return;

    {
        const CharBlurb *c = &sCharBlurbs[sShown - 1];
        const char *heads[3] = { "ABOUT", "ABILITIES", c->extraHead };
        const char *body[3] = { c->about, c->abilities, c->extra };
        const char *profile = c->profile;
        float e = EaseOutBack(sT);
        int ox = bx + (int)((1.0f - e) * 80.0f);
        int y = by + 9;
        Uint8 a = (Uint8)(255.0f * (sT > 1.0f ? 1.0f : sT));
        Uint8 ta = (Uint8)(255.0f * sTxt * (sT > 1.0f ? 1.0f : sT));
        int i;

        if (sShownLocked) {
            heads[2] = "UNLOCK";
            profile = "???";
            body[0] = body[1] = "???";
            body[2] = sLockedUnlock[sShown - 1][0] ? sLockedUnlock[sShown - 1] : "Keep playing.";
        }
        // frame: black outline, white border, orange line, dark blue inside
        RoundRect(r, ox - 1, by - 1, bw + 2, bh + 2, 6, cBlack, NULL, 0, a);
        RoundRect(r, ox, by, bw, bh, 5, cWhite, NULL, 0, a);
        RoundRect(r, ox + 2, by + 2, bw - 4, bh - 4, 4, cBlack, NULL, 0, a);
        RoundRect(r, ox + 3, by + 3, bw - 6, bh - 6, 3, cOrange, NULL, 0, a);
        RoundRect(r, ox + 4, by + 4, bw - 8, bh - 8, 2, cPanel, NULL, 0, a);

        {
            char pl[2][48];
            const char *bar = strchr(profile, '|');
            int pn = bar ? (int)(bar - profile) : (int)strlen(profile);
            snprintf(pl[0], sizeof(pl[0]), "%.*s", pn, profile);
            snprintf(pl[1], sizeof(pl[1]), "%s", bar ? bar + 1 : "");
            InfoText(r, ox + 11, y, pl[0], 255, 220, 80, ta);
            y += PORT_PFONT_LINE - 1;
            if (pl[1][0]) {
                InfoText(r, ox + 11, y, pl[1], 255, 220, 80, ta);
                y += PORT_PFONT_LINE - 1;
            }
            y += 5;
        }
        for (i = 0; i < 3; i++) {
            char lines[6][96];
            int n, j;
            int hw = InfoTextW(heads[i]) + 10;
            RoundRect(r, ox + 10, y - 1, hw + 2, 14, 4, cBlack, NULL, 0, ta);
            RoundRect(r, ox + 11, y, hw, 12, 3, cOrange, NULL, 0, ta);
            InfoText(r, ox + 16, y + 1, heads[i], 255, 255, 255, ta);
            y += 15;
            n = InfoWrap(body[i], bw - 22, lines, 4);
            for (j = 0; j < n; j++) {
                InfoText(r, ox + 11, y, lines[j], 255, 255, 255, ta);
                y += PORT_PFONT_LINE - 1;
            }
            y += 4;
        }
    }
}

static SDL_Texture *ShadowTex(SDL_Renderer *r, const unsigned char *px, int w, int h)
{
    SDL_Texture *t = SDL_CreateTexture(r, SDL_PIXELFORMAT_ABGR8888, SDL_TEXTUREACCESS_STATIC, w, h);
    if (t != NULL) {
        SDL_UpdateTexture(t, NULL, px, w * 4);
        SDL_SetTextureBlendMode(t, SDL_BLENDMODE_BLEND);
    }
    return t;
}

static void ShadowBlit(SDL_Renderer *r, SDL_Texture *t, int cx, int top, int w, int h, Uint8 a)
{
    SDL_Rect dst = { cx - w / 2, top, w, h };
    int y = sShBldY & 0x1F, eff = sShBldCnt & (3 << 6);
    Uint8 m = 255;
    if (t == NULL)
        return;
    // follow the screen fade the game applies to its own sprites (the fade after choosing a character)
    if (y > 16)
        y = 16;
    if (!(sShBldCnt & (BLDCNT_TGT1_OBJ | BLDCNT_TGT1_BG0 | BLDCNT_TGT1_BG1 | BLDCNT_TGT1_BG2 | BLDCNT_TGT1_BG3)))
        eff = 0;
    if (eff == BLDCNT_EFFECT_DARKEN)
        m = (Uint8)(255 * (16 - y) / 16);
    SDL_SetTextureAlphaMod(t, a);
    SDL_SetTextureColorMod(t, m, m, m);
    SDL_RenderCopy(r, t, NULL, &dst);
    SDL_SetTextureColorMod(t, 255, 255, 255);
    if (eff == BLDCNT_EFFECT_LIGHTEN && y > 0) {
        SDL_SetTextureBlendMode(t, SDL_BLENDMODE_ADD);
        SDL_SetTextureAlphaMod(t, (Uint8)(a * y / 16));
        SDL_RenderCopy(r, t, NULL, &dst);
        SDL_RenderCopy(r, t, NULL, &dst);
        SDL_SetTextureBlendMode(t, SDL_BLENDMODE_BLEND);
        SDL_SetTextureAlphaMod(t, 255);
    }
}

// results screens: SHADOW's name (the character select title) where "SONIC" would be, as tall as it and ending where it ends
static void DrawShadowName(SDL_Renderer *r)
{
    static SDL_Texture *sT;
    int h, w;
    if (!sNameSeen || (sShDispCnt & DISPCNT_FORCED_BLANK) || !(sShDispCnt & DISPCNT_OBJ_ON))
        return;
    if (sT == NULL)
        sT = ShadowTex(r, SHADOW_TITLE_PX, SHADOW_TITLE_W, SHADOW_TITLE_H);
    h = sNameBox[3];
    w = SHADOW_TITLE_W * h / SHADOW_TITLE_H;
    ShadowBlit(r, sT, sNameBox[0] + sNameBox[2] - w / 2, sNameBox[1], w, h, 255);
}

// character select: SHADOW's still picture, big name and sub name (the game's own sprites for these are skipped)
static void DrawShadowSelect(SDL_Renderer *r)
{
    static SDL_Texture *sSpr, *sTitle, *sSub;
    if (!sShadowSeen || sShadowAlphaNow == 0)
        return;
    if (sSpr == NULL) {
        sSpr = ShadowTex(r, SHADOW_SPR_PX, SHADOW_SPR_W, SHADOW_SPR_H);
        sTitle = ShadowTex(r, SHADOW_TITLE_PX, SHADOW_TITLE_W, SHADOW_TITLE_H);
        sSub = ShadowTex(r, SHADOW_SUB_PX, SHADOW_SUB_W, SHADOW_SUB_H);
    }
    if (sShadowSeen & 4)
    {
        // squashed like the game's own names when the character changes
        int th = SHADOW_TITLE_H * (sShadowScaleNow < 1 ? 1 : sShadowScaleNow) / 256;
        ShadowBlit(r, sTitle, sShadowXY[2][0], sShadowXY[2][1] - th / 2, SHADOW_TITLE_W, th, sShadowAlphaNow);
    }
    if (sShadowSeen & 1) {
        // chosen: a short pop (the other characters switch to a lively pose here), growing from the feet
        int f = sShadowPopNow, w = SHADOW_SPR_W, h = SHADOW_SPR_H;
        if (f > 0 && f < 14) {
            int k = (f < 7) ? f : 14 - f; // 0..7..0
            w = SHADOW_SPR_W * (64 + k) / 64;
            h = SHADOW_SPR_H * (64 + k) / 64;
        }
        ShadowBlit(r, sSpr, sShadowXY[0][0] + 10, sShadowXY[0][1] - h, w, h, sShadowAlphaNow);
    }
    if (sShadowSeen & 2)
        ShadowBlit(r, sSub, sShadowXY[1][0], sShadowXY[1][1] - SHADOW_SUB_H / 2, SHADOW_SUB_W, SHADOW_SUB_H, sShadowAlphaNow);
}


#if (GAME == GAME_SA2)
// SHADOW's sheet frames as one texture (made on first use)
static SDL_Texture *AvAtlas(SDL_Renderer *r)
{
    static SDL_Texture *sAtlas;
    static unsigned char rgba[SHA_ATLAS_W * SHA_ATLAS_H * 4];
    int i;
    if (sAtlas != NULL)
        return sAtlas;
    for (i = 0; i < SHA_ATLAS_W * SHA_ATLAS_H; i++) {
        const unsigned char *c = (i >= SHA_ATLAS_W * SHA_ATLAS_SPLIT_Y ? SHA_PAL2 : SHA_PAL) + SHA_ATLAS[i] * 4;
        rgba[i * 4 + 0] = c[0];
        rgba[i * 4 + 1] = c[1];
        rgba[i * 4 + 2] = c[2];
        rgba[i * 4 + 3] = c[3];
    }
    sAtlas = ShadowTex(r, rgba, SHA_ATLAS_W, SHA_ATLAS_H);
    return sAtlas;
}

// gameplay: SHADOW's frame where Sonic's body sprite would be (same animation mapping as the viewer)
#define SP_FEET 1 // (calibrated) feet line below the special stage sprite y
extern u8 gPortShadowSpecial;
extern s16 gPortShadowCX, gPortShadowCY;
static int ShadowClipFor(int anim, int var)
{
    int i;
    if (gPortShadowSpecial) {
        // special stage: the character is seen from behind (anim 85 = stopped, 86 = jogging, 87 = sprinting)
        extern u8 gPortShadowSpAir;
        (void)var;
        if (gPortShadowSpAir)
            return SHC_SP_JUMP;
        return anim == 85 ? SHC_SP_IDLE : anim == 87 ? SHC_SP_SPRINT : SHC_SP_RUN;
    }
    for (i = 0; i < AV_COUNT; i++) {
        if (sAvList[i].anim == anim && sAvList[i].variant == var)
            return sAvList[i].set;
    }
    for (i = 0; i < AV_COUNT; i++) {
        if (sAvList[i].anim == anim)
            return sAvList[i].set;
    }
    return SHC_IDLE;
}

static int ShadowTicks(int clip)
{
    return (clip == SHC_WALK0) ? 6 : (clip == SHC_WALK2) ? 5 : (clip == SHC_WALK3) ? 4 : (clip == SHC_WALK4) ? 5 : (clip == SHC_SKATE || clip == SHC_TUBE || clip == SHC_SP_RUN) ? 4 : (clip == SHC_SP_JUMP) ? 2 : (clip == SHC_SP_SPRINT) ? 3 : (clip == SHC_SPINCHARGE) ? 2
         : (clip == SHC_ROLL || clip == SHC_JUMPBALL || clip == SHC_CURL || clip == SHC_SPINCHARGE) ? 3 : 6;
}

// the poses held by a handle, a hook, a bar or a pole
static bool ShadowHangClip(int clip)
{
    return clip == SHC_GRAB || clip == SHC_POSE_GRABBING_HANDLE_A || clip == SHC_POSE_HANGING || clip == SHC_POSE_WINDUP_STICK
        || clip == SHC_POSE_WINDUP_STICK_TURN || clip == SHC_POSE_TURNAROUND_BAR || clip == SHC_POSE_POLE;
}

// the frame of a clip for a body phase (16 a game frame at the normal speed; faster as the game speeds the animation up)
static int ShadowFrameAt(int clip, u32 phase)
{
    if (SHA_CLIP_TIMING[clip][0])
        return AvFrameAtMs(clip, (u32)((unsigned long long)phase * 1000u / (60u * 16u)));
    return (int)((phase / (u32)(ShadowTicks(clip) * 16)) % (u32)SHA_CLIPS[clip].count);
}

// The grabbing pose turned into 16 angles, made once: every output pixel looks at a 4x4 grid inside itself and takes the most common colour,
// so thin limbs keep together (plain nearest-neighbour turning tears them apart)
#define GR_N 128
#define GR_ANG 32
static unsigned char sGrabRot[GR_ANG * GR_N * GR_N];
static int sGrabRotDone;
static void BuildGrabRot(const short *gf, int hx, int hy, int mirrored)
{
    // RotSprite: enlarge the frame 8x with Scale2x (so edges stay clean), turn it with nearest-neighbour, sample back at 1x
    enum { UP = 8, MAXW = 48, MAXH = 56 };
    static unsigned char U[2][MAXW * UP * MAXH * UP];
    int w = gf[2] > MAXW ? MAXW : gf[2], h = gf[3] > MAXH ? MAXH : gf[3], cw = w, ch = h, a, x, y, p, cur = 0, step;
    for (y = 0; y < h; y++)
        for (x = 0; x < w; x++) {
            int pv = SHA_ATLAS[(gf[1] + y) * SHA_ATLAS_W + gf[0] + (mirrored ? w - 1 - x : x)];
            U[0][y * MAXW * UP + x] = (unsigned char)(pv < 64 ? pv : 0);
        }
    for (step = 0; step < 3; step++) {
        unsigned char *in = U[cur], *out = U[cur ^ 1];
        int stride = MAXW * UP;
        for (y = 0; y < ch; y++)
            for (x = 0; x < cw; x++) {
                unsigned char P = in[y * stride + x];
                unsigned char A = y > 0 ? in[(y - 1) * stride + x] : 0, D = y < ch - 1 ? in[(y + 1) * stride + x] : 0;
                unsigned char C = x > 0 ? in[y * stride + x - 1] : 0, B = x < cw - 1 ? in[y * stride + x + 1] : 0;
                unsigned char o1 = (C == A && C != D && A != B) ? A : P, o2 = (A == B && A != C && B != D) ? B : P;
                unsigned char o3 = (D == C && D != B && C != A) ? C : P, o4 = (B == D && B != A && D != C) ? D : P;
                out[(2 * y) * stride + 2 * x] = o1;
                out[(2 * y) * stride + 2 * x + 1] = o2;
                out[(2 * y + 1) * stride + 2 * x] = o3;
                out[(2 * y + 1) * stride + 2 * x + 1] = o4;
            }
        cw *= 2;
        ch *= 2;
        cur ^= 1;
    }
    for (a = 0; a < GR_ANG; a++) {
        double th = (double)a * 6.283185307179586 / GR_ANG, c = cos(th), sn = sin(th);
        for (y = 0; y < GR_N; y++) {
            for (x = 0; x < GR_N; x++) {
                double dx = (double)(x - GR_N / 2), dy = (double)(y - GR_N / 2);
                double ux = hx + c * dx + sn * dy + 0.5, uy = hy - sn * dx + c * dy + 0.5;
                int ix = (int)floor(ux * UP), iy = (int)floor(uy * UP), pv = 0;
                if (ix >= 0 && iy >= 0 && ix < cw && iy < ch)
                    pv = U[cur][iy * MAXW * UP + ix];
                sGrabRot[(a * GR_N + y) * GR_N + x] = (unsigned char)pv;
            }
        }
    }
    (void)p;
    sGrabRotDone = 1;
}

// Before the frame is rendered: where SHADOW's body goes, for the renderer (it is drawn as an object of the OBJ layer)
void Port_ShadowPrepare(void)
{
    static int sLastClip = -1;
    PortShadowRaster *sh = &gPortShRaster;
    int clip, n, frame, ncol, k;
    SDL_Rect src, dst;
    s16 px, py;
    sh->want = 0;
    if (!gPortShadowSeen || sAvLive)
        return;
    clip = ShadowClipFor(gPortShadowAnim, gPortShadowVariant);
    if (gPortShadowBoost && (clip == SHC_WALK0 || clip == SHC_WALK2 || clip == SHC_WALK3 || clip == SHC_WALK4))
        clip = SHC_SKATE; // boosting on the ground: the skate, with all its frames
    {
#define SHWALKFAM(c) ((c) == SHC_WALK0 || (c) == SHC_WALK2 || (c) == SHC_WALK3 || (c) == SHC_WALK4 || (c) == SHC_SKATE)
        // flipping between walk-like clips (wall run <-> run in a half pipe) must not freeze the animation at frame 0
        if (clip != sLastClip && SHWALKFAM(clip) && SHWALKFAM(sLastClip))
            sLastClip = clip;
    }
    if (clip != sLastClip) {
        sLastClip = clip;
        sShBodyPhase = 0; // restart only when the pose changes, not when the game flips between two variants of the same one
    }
    n = SHA_CLIPS[clip].count;
    frame = ShadowFrameAt(clip, sShBodyPhase);
    px = gPortShadowX;
    py = gPortShadowY;
    AvPlaceFrame(clip, frame, px, py, 16, gPortShadowFaceLeft != 0, &src, &dst);
    if (gPortShadowSpecial) {
        // the special stage's sprite origin is the character's top middle: stand SHADOW on the same feet line
        const short *ff = &SHA_FRAMES[SHA_CLIP_IDX[SHA_CLIPS[clip].first + frame] * SHA_FRAME_FIELDS];
        dst.y = py + SP_FEET - ff[5] + SH_DROP;
    }
    {
        int rot = gPortShadowSpecial ? 0 : gPortShadowRot;
        int noFlip = 0, useGrabRot = 0;
        double ang;
        if (gPortShadowAnim == SA2_CHAR_ANIM_WINDUP_STICK_UPDOWN || gPortShadowAnim == SA2_CHAR_ANIM_WINDUP_STICK_SINGLE_TURN_UPDOWN) {
            // swinging on a bar: the game plays pre-turned frames of Sonic, SHADOW hangs by the hand at the bar and turns around it
            int turn = (int)((sShBodyPhase * 1024u) / (16u * 24u)) & 1023;
            src.x = src.x; // (frame 0 of the pose)
            dst.y = py;
            dst.x = gPortShadowFaceLeft ? px - (dst.w - dst.w / 2) : px - dst.w / 2;
            rot = gPortShadowFaceLeft ? (1024 - turn) & 1023 : turn;
        }
        if (gPortShadowAnim == SA2_CHAR_ANIM_HANGING) {
            // hanging from a hook rail / crane: one arm up, centred where Sonic's hanging frame is
            dst.x = px + gPortShadowCX - dst.w / 2;
            dst.y = py + gPortShadowCY - dst.h / 2;
        }
        if (gPortShadowAnim == SA2_CHAR_ANIM_GRABBING_HANDLE_A || gPortShadowAnim == SA2_CHAR_ANIM_GRABBING_HANDLE_B) {
            // the rotating handle: SHADOW is a clock hand. One hand holds the hub (px,py), the body points where Sonic's frame is
            const short *gf = &SHA_FRAMES[SHA_CLIP_IDX[SHA_CLIPS[SHC_POSE_GRABBING_HANDLE_A].first] * SHA_FRAME_FIELDS];
            int hx = SHA_GRIP_X, hy = SHA_GRIP_Y; // the gripping hand inside the frame
            int bxv = gf[2] / 2 - hx, byv = gf[3] / 2 - hy; // hand -> middle of the body in the frame
            int cx = gPortShadowCX, cy = gPortShadowCY;
            double want = (cx * cx + cy * cy >= 9) ? atan2((double)cy, (double)cx) : (1.5707963267948966 + (double)gPortShadowVariant * 6.283185307179586 / 12.0);
            double th = want - atan2((double)byv, (double)bxv);
            rot = ((int)(th * 1024.0 / 6.283185307179586)) & 1023;
            {
                int ai = (int)floor(th * GR_ANG / 6.283185307179586 + 0.5) & (GR_ANG - 1);
                if (!sGrabRotDone)
                    BuildGrabRot(gf, hx, hy, 0);
                rot = 0;
                src.x = 0;
                src.y = ai * GR_N;
                src.w = GR_N;
                src.h = GR_N;
                dst.w = GR_N;
                dst.h = GR_N;
                dst.x = px - GR_N / 2;
                dst.y = py - GR_N / 2;
                useGrabRot = 1;
            }
            noFlip = 1;
        }
        ang = (double)rot * 6.283185307179586 / 1024.0;
        sh->prio = gPortShadowSpecial ? 0 : (gPortShadowPrio & 3); // special stage: in front of the guide arrow too
        sh->dstW = dst.w;
        sh->dstH = dst.h;
        sh->pivX = px - dst.x;
        sh->pivY = py - dst.y;
        sh->posX = px;
        sh->posY = py;
        sh->cosA = (float)cos(ang);
        sh->sinA = (float)sin(ang);
        sh->flip = !noFlip && AvFrameFlip(clip, frame, gPortShadowFaceLeft != 0);
        sh->srcX = src.x;
        sh->srcY = src.y;
        sh->atlasW = useGrabRot ? GR_N : SHA_ATLAS_W;
        sh->atlas = useGrabRot ? sGrabRot : SHA_ATLAS;
    }
    {
        // the clip's frames and its palette: the rows under SHA_ATLAS_SPLIT_Y have their own
        const short *ff = &SHA_FRAMES[SHA_CLIP_IDX[SHA_CLIPS[clip].first + frame] * SHA_FRAME_FIELDS];
        const unsigned char *pal = ff[1] >= SHA_ATLAS_SPLIT_Y ? SHA_PAL2 : SHA_PAL;
        ncol = ff[1] >= SHA_ATLAS_SPLIT_Y ? (int)(sizeof(SHA_PAL2) / 4) : (int)(sizeof(SHA_PAL) / 4);
        sh->numColors = ncol > 64 ? 64 : ncol;
        for (k = 1; k < sh->numColors; k++) {
            const unsigned char *c = &pal[k * 4];
            sh->rgb555[k] = (u16)((c[0] >> 3) | ((c[1] >> 3) << 5) | ((c[2] >> 3) << 10));
        }
    }
    sh->want = 1;
}

static void DrawShadowAt(SDL_Renderer *r, int clip, u32 phase, int px, int py, int rot, int left, int ghost)
{
    SDL_Texture *at = AvAtlas(r);
    int frame;
    SDL_Rect src, dst;
    SDL_Point pivot;
    if (at == NULL)
        return;
    frame = ShadowFrameAt(clip, phase);
    AvPlaceFrame(clip, frame, px, py, 16, left, &src, &dst);
    pivot.x = px - dst.x;
    pivot.y = py - dst.y;
    {
        // follow the game's screen fades: sprites hidden, or faded to black / white like the game's own sprites
        double ang = (double)rot * 360.0 / 1024.0;
        SDL_RendererFlip fl = AvFrameFlip(clip, frame, left != 0) ? SDL_FLIP_HORIZONTAL : SDL_FLIP_NONE;
        int y = sShBldY & 0x1F, eff = sShBldCnt & (3 << 6);
        Uint8 m = 255;
        if ((sShDispCnt & DISPCNT_FORCED_BLANK) || !(sShDispCnt & DISPCNT_OBJ_ON))
            return;
        if (y > 16)
            y = 16;
        if (!(sShBldCnt & (BLDCNT_TGT1_OBJ | BLDCNT_TGT1_BG0 | BLDCNT_TGT1_BG1 | BLDCNT_TGT1_BG2 | BLDCNT_TGT1_BG3)))
            eff = 0; // the game's own sprites follow a whole-screen fade here even when OBJ is not a target
        if (eff == BLDCNT_EFFECT_DARKEN)
            m = (Uint8)(255 * (16 - y) / 16);
        if (ghost) {
            // boost afterimage: a translucent, blue-tinted copy
            SDL_SetTextureAlphaMod(at, 110);
            SDL_SetTextureColorMod(at, (Uint8)(m * 90 / 255), (Uint8)(m * 170 / 255), m);
            SDL_RenderCopyEx(r, at, &src, &dst, ang, &pivot, fl);
            SDL_SetTextureColorMod(at, 255, 255, 255);
            SDL_SetTextureAlphaMod(at, 255);
            return;
        }
        SDL_SetTextureAlphaMod(at, 255);
        SDL_SetTextureColorMod(at, m, m, m);
        SDL_RenderCopyEx(r, at, &src, &dst, ang, &pivot, fl);
        SDL_SetTextureColorMod(at, 255, 255, 255);
        if (eff == BLDCNT_EFFECT_LIGHTEN && y > 0) {
            // whiten: the same frame added on top, as a white silhouette
            SDL_SetTextureBlendMode(at, SDL_BLENDMODE_ADD);
            SDL_SetTextureAlphaMod(at, (Uint8)(255 * y / 16));
            SDL_RenderCopyEx(r, at, &src, &dst, ang, &pivot, fl);
            SDL_RenderCopyEx(r, at, &src, &dst, ang, &pivot, fl);
            SDL_SetTextureBlendMode(at, SDL_BLENDMODE_BLEND);
            SDL_SetTextureAlphaMod(at, 255);
        }
    }
}

// SHADOW's head in the lives counter (the game's own Sonic icon is skipped by the HUD)
static SDL_Texture *sLifeTex;
static SDL_Texture *LifeTex(SDL_Renderer *r)
{
    if (sLifeTex == NULL) {
        SDL_Surface *sf = SDL_CreateRGBSurfaceFrom((void *)SHL_PIXELS, SHL_W, SHL_H, 32, SHL_W * 4, 0x00FF0000, 0x0000FF00, 0x000000FF, 0xFF000000);
        if (sf != NULL) {
            sLifeTex = SDL_CreateTextureFromSurface(r, sf);
            SDL_FreeSurface(sf);
        }
        if (sLifeTex != NULL)
            SDL_SetTextureBlendMode(sLifeTex, SDL_BLENDMODE_BLEND);
    }
    return sLifeTex;
}

// the game's screen fade as a colour multiplier for the overlay (255 = no fade)
static Uint8 ShadowFadeMul(void)
{
    int y = sShBldY & 0x1F;
    if (y > 16)
        y = 16;
    if ((sShBldCnt & (3 << 6)) == BLDCNT_EFFECT_DARKEN)
        return (Uint8)(255 * (16 - y) / 16);
    return 255;
}

static void DrawShadowLife(SDL_Renderer *r)
{
    SDL_Rect dst;
    SDL_Texture *t;
    Uint8 m;
    if (!sShLifeNow || (sShDispCnt & DISPCNT_FORCED_BLANK) || !(sShDispCnt & DISPCNT_OBJ_ON))
        return;
    t = LifeTex(r);
    if (t == NULL)
        return;
    // bottom-left corner, where the other characters' icon sits
    dst.x = 5;                     // Sonic's icon head spans x 6..22 and ends 4 px above the bottom edge
    dst.y = DISPLAY_HEIGHT - 4 - SHL_H;
    dst.w = SHL_W;
    dst.h = SHL_H;
    m = ShadowFadeMul();
    SDL_SetTextureColorMod(t, m, m, m);
    SDL_RenderCopy(r, t, NULL, &dst);
}

// stage select with SHADOW: the runner on the ground band and the avatar icon
static void DrawShadowCourse(SDL_Renderer *r)
{
    static u32 sRunPhase;
    if (sShDispCnt & DISPCNT_FORCED_BLANK)
        return;
    if (sZsSeen & 1) {
        sRunPhase = (u32)SDL_GetTicks() / 70 * 64; // real time: one skate frame every 70 ms, however often this is drawn
        DrawShadowAt(r, SHC_SKATE, sRunPhase, sZsXY[0][0], sZsXY[0][1] + 4, 0, 0, 0);
    }
    if (sZsSeen & 2) {
        SDL_Texture *t = LifeTex(r);
        if (t != NULL) {
            SDL_Rect dst;
            Uint8 m = ShadowFadeMul();
            dst.w = SHL_W;
            dst.h = SHL_H;
            dst.x = sZsXY[1][2] - SHL_W / 2;
            dst.y = sZsXY[1][3] - SHL_H / 2;
            SDL_SetTextureColorMod(t, m, m, m);
            SDL_RenderCopy(r, t, NULL, &dst);
        }
    }
}

// time records / Time Attack level select: SHADOW's character-select picture on the portrait panel
static void DrawShadowRecords(SDL_Renderer *r)
{
    static SDL_Texture *sSpr;
    int ow = 0, oh = 0, lw = 0, lh = 0, x0, y0, w, h, scaleNum = 1, scaleDen = 1;
    Uint8 m;

    if (!sTrShadowNow || (sShDispCnt & DISPCNT_FORCED_BLANK))
        return;
    if (sSpr == NULL)
        sSpr = ShadowTex(r, SHADOW_SPR_PX, SHADOW_SPR_W, SHADOW_SPR_H);
    if (sSpr == NULL)
        return;
    SDL_GetRendererOutputSize(r, &ow, &oh);
    SDL_RenderGetLogicalSize(r, &lw, &lh);
    SDL_RenderSetLogicalSize(r, 0, 0);
    if (ow * 160 >= oh * 240) {
        int gw = oh * 3 / 2, gx = (ow - gw) / 2;
        scaleNum = oh;
        scaleDen = 160;
        if (sForceNow == 2 && gPortOptions.aspect == PORT_ASPECT_WIDE && gx > 0 && sTrShadowXY[0] >= 160)
            x0 = (ow - oh * 96 / 160) + (sTrShadowXY[0] + 10 - 160) * oh / 160; // the panel sits at the window's right edge
        else
            x0 = gx + (sTrShadowXY[0] + 10) * oh / 160;
        y0 = sTrShadowXY[1] * oh / 160;
    } else {
        int gh = ow * 2 / 3;
        scaleNum = ow;
        scaleDen = 240;
        x0 = (sTrShadowXY[0] + 10) * ow / 240;
        y0 = (oh - gh) / 2 + sTrShadowXY[1] * ow / 240;
    }
    w = SHADOW_SPR_W * scaleNum / scaleDen;
    h = SHADOW_SPR_H * scaleNum / scaleDen;
    m = ShadowFadeMul();
    {
        SDL_Rect dst = { x0 - w / 2, y0 - h, w, h };
        SDL_SetTextureAlphaMod(sSpr, 255);
        SDL_SetTextureColorMod(sSpr, m, m, m);
        SDL_RenderCopy(r, sSpr, NULL, &dst);
        SDL_SetTextureColorMod(sSpr, 255, 255, 255);
    }
    SDL_RenderSetLogicalSize(r, lw, lh);
}

static void DrawShadowBody(SDL_Renderer *r)
{
    static u16 sLastAnim = 0xFFFF;
    static s8 sLastVar = -1;
    int fi;
    DrawShadowLife(r);
    if (!sShBodySeen)
        return;
    // afterimages first, so the body is drawn over them
    for (fi = 0; fi < 3; fi++) {
        if (sFxSeen[fi] && !ShadowHangClip(ShadowClipFor(sFxAnim[fi], sFxVar[fi]))) // no afterimages of the hanging / swinging poses: they are placed by special rules
            DrawShadowAt(r, ShadowClipFor(sFxAnim[fi], sFxVar[fi]), sShBodyPhase, sFxX[fi], sFxY[fi], sFxRot[fi], sShBodyLeft, 1);
    }
    (void)sLastAnim;
    (void)sLastVar;
    if (gPortShRaster.ready)
        return; // the renderer draws the body (behind the game's foreground layers, like any sprite)
    DrawShadowAt(r, ShadowClipFor(sShBodyAnim, sShBodyVar), sShBodyPhase, sShBodyX, sShBodyY, sShBodyRot, sShBodyLeft, 0);
}
#else
void Port_ShadowPrepare(void) { gPortShRaster.want = 0; }
#endif

#if (GAME == GAME_SA2)
// animation viewer: SHADOW's sheet frame next to Sonic, the feet line and the readout
static void DrawAnimView(SDL_Renderer *r)
{
    SDL_Texture *sAtlas;
    char buf[64];
    int gy, n;
    if (!sAvLive)
        return;
    sAtlas = AvAtlas(r);
    gy = AV_GROUND_Y + gPortSprNowY;
    FillRect(r, 0, gy, DISPLAY_WIDTH, 1, 255, 255, 255, 170);
    n = SHA_CLIPS[sAvSet].count;
    if (sAtlas != NULL) {
        int sc = sAvScale16[sAvScaleIdx];
        SDL_Rect src, dst;
        AvPlaceFrame(sAvSet, sAvFrame, AV_SHADOW_X + gPortSprNowX, AV_GROUND_Y - AV_SONIC_FEET + gPortSprNowY, sc, false, &src, &dst);
        SDL_SetTextureAlphaMod(sAtlas, 255);
        SDL_RenderCopyEx(r, sAtlas, &src, &dst, 0, NULL, AvFrameFlip(sAvSet, sAvFrame, false) ? SDL_FLIP_HORIZONTAL : SDL_FLIP_NONE);
    }
    if (sInfoFontTex == NULL)
        CreateInfoFont(r);
    if (sInfoFontTex == NULL)
        return;
    FillRect(r, 0, 0, DISPLAY_WIDTH, 38, 0, 0, 0, 150);
    snprintf(buf, sizeof(buf), "Sonic: %s   (%d/%d)", sAvList[sAvIdx].name, sAvIdx + 1, AV_COUNT);
    InfoText(r, 6, 4, buf, 140, 200, 255, 255);
    snprintf(buf, sizeof(buf), "Shadow: %s   frame %d/%d", SHA_CLIPS[sAvSet].name, sAvFrame + 1, n);
    InfoText(r, 6, 15, buf, 255, 140, 140, 255);
    snprintf(buf, sizeof(buf), "Shadow size %d%%   sync %s%s", sAvScale16[sAvScaleIdx] * 100 / 16, sAvSync ? (sAvLoopTicks > 0 ? "ON" : "ON (measuring)") : "OFF", sAvPaused ? "   PAUSED" : "");
    InfoText(r, 6, 26, buf, 255, 255, 255, 255);
    FillRect(r, 0, DISPLAY_HEIGHT - 38, DISPLAY_WIDTH, 38, 0, 0, 0, 150);
    InfoText(r, 6, DISPLAY_HEIGHT - 34, "Left/Right: Sonic animation    Up/Down: Shadow animation", 255, 255, 255, 255);
    InfoText(r, 6, DISPLAY_HEIGHT - 23, "A: pause    L / R (when paused): step one frame back / forward", 255, 255, 255, 255);
    InfoText(r, 6, DISPLAY_HEIGHT - 12, "Start: Shadow size    Select: sync on/off    B: exit", 255, 255, 255, 255);
}
#endif

// zone select: best times of the highlighted act, in a panel like the character select one
#define MT_SLOTS 40
static struct {
    Uint32 stamp;
    int x, y, sel, sc, align, font, alpha, clipX;
    char t[32];
    bool used;
} sMt[MT_SLOTS];
static int sMtAlpha = 255;
static int sMtClip = 0;
static int sGfAlpha = 255;
void Port_MenuTextClipX(int x)
{
    sMtClip = x; // the next Port_MenuTextEx call is hidden left of this x (0 = no clip)
}
void Port_MenuTextAlpha(int a)
{
    sMtAlpha = a < 0 ? 0 : (a > 255 ? 255 : a); // applies to the next Port_MenuTextEx call only
}

void Port_MenuTextEx(int slot, int x, int y, const char *text, int selected, int scale100, int align, int font)
{
    if (slot < 0 || slot >= MT_SLOTS)
        return;
    sMt[slot].used = true;
    sMt[slot].stamp = SDL_GetTicks();
    sMt[slot].x = x;
    sMt[slot].y = y;
    sMt[slot].sel = selected;
    sMt[slot].sc = scale100;
    sMt[slot].align = align;
    sMt[slot].font = font;
    sMt[slot].alpha = sMtAlpha;
    sMt[slot].clipX = sMtClip;
    sMtAlpha = 255;
    sMtClip = 0;
    snprintf(sMt[slot].t, sizeof(sMt[slot].t), "%s", text);
}

void Port_MenuText(int slot, int x, int y, const char *text, int selected, int scale100)
{
    Port_MenuTextEx(slot, x, y, text, selected, scale100, PORT_ALIGN_CENTER, PORT_FONT_MENU);
}

static void DrawGfScaled(SDL_Renderer *r, float x, float y, const char *t, Uint32 core, float s)
{
    SDL_Texture *tex = GfAtlas(r, core);
    for (; *t; t++) {
        int g = (*t == ' ') ? -1 : GfFind(*t);
        if (g < 0) {
            x += 5 * s;
            continue;
        }
        if (tex != NULL) {
            SDL_Rect src = { sGfX[g], 0, sGfW[g], 9 };
            SDL_FRect dst = { x, y, sGfW[g] * s, 9 * s };
            SDL_SetTextureAlphaMod(tex, (Uint8)sGfAlpha);
            SDL_RenderCopyF(r, tex, &src, &dst);
        }
        x += (sGfW[g] + 1) * s;
    }
}

static int sBossKill;
void Port_BossKillRequest(void)
{
    if (gPortOptions.dbgBossKill) {
        if (gBossRushActive)
            BossRushForceWin();
        else
            sBossKill = 1;
    }
}
int Port_BossKillPending(void)
{
    int v = sBossKill;
    sBossKill = 0;
    return v;
}

// Boss Rush records: the best 10 runs. They live inside the emulated flash (sa2.sav) in a spare area far above the sectors the game
// uses, scrambled and checksummed, so there is no separate file and a hand-edited block is rejected (the records start empty).
#define BR_LB_MAX 10
#define BR_BLOCK_OFF 0x100000u
#define BR_MAGIC 0x52425244u
extern void Platform_StoreSaveFile(void);
extern unsigned char FLASH_BASE[];

static unsigned int BrKey(unsigned int i)
{
    unsigned int x = (i + 1u) * 2654435761u ^ 0xA5C3E1B7u;
    x ^= x >> 13;
    x *= 0x85EBCA6Bu;
    x ^= x >> 16;
    return x;
}

static unsigned int BrSum(const unsigned int *w, int n)
{
    unsigned int h = 0x811C9DC5u ^ 0x5352u;
    int i;
    for (i = 0; i < n; i++) {
        h ^= w[i] + 0x9E3779B9u + (h << 6) + (h >> 2);
        h *= 16777619u;
    }
    return h;
}

// block: [0] magic, [1] count, [2..31] 10 x (cs, chr, mode), [32] checksum; every word is XORed with a key stream
static int ReadLb(int *cs, int *chr, int *mode)
{
    unsigned int w[33];
    unsigned char *base = FLASH_BASE + BR_BLOCK_OFF;
    int i, n;
    for (i = 0; i < 33; i++) {
        unsigned int v = (unsigned int)base[i * 4] | ((unsigned int)base[i * 4 + 1] << 8) | ((unsigned int)base[i * 4 + 2] << 16)
            | ((unsigned int)base[i * 4 + 3] << 24);
        w[i] = v ^ BrKey((unsigned int)i);
    }
    if (w[0] != BR_MAGIC || w[1] > BR_LB_MAX || w[32] != BrSum(w, 32))
        return 0;
    n = (int)w[1];
    for (i = 0; i < n; i++) {
        int a = (int)w[2 + i * 3], b = (int)w[3 + i * 3], c = (int)w[4 + i * 3];
        if (a <= 0 || b < 0 || b > 4 || c < 0 || c > 4)
            return 0;
        cs[i] = a;
        chr[i] = b;
        mode[i] = c;
    }
    return n;
}

static void WriteLb(const int *cs, const int *chr, const int *mode, int n)
{
    unsigned int w[33] = { 0 };
    unsigned char *base = FLASH_BASE + BR_BLOCK_OFF;
    int i;
    w[0] = BR_MAGIC;
    w[1] = (unsigned int)n;
    for (i = 0; i < n; i++) {
        w[2 + i * 3] = (unsigned int)cs[i];
        w[3 + i * 3] = (unsigned int)chr[i];
        w[4 + i * 3] = (unsigned int)mode[i];
    }
    w[32] = BrSum(w, 32);
    for (i = 0; i < 33; i++) {
        unsigned int v = w[i] ^ BrKey((unsigned int)i);
        base[i * 4] = (unsigned char)v;
        base[i * 4 + 1] = (unsigned char)(v >> 8);
        base[i * 4 + 2] = (unsigned char)(v >> 16);
        base[i * 4 + 3] = (unsigned char)(v >> 24);
    }
    Platform_StoreSaveFile();
}

// SHADOW's Time Attack records (top 3 per zone, act and boss). Stored in sa2.sav right after the Boss Rush records, with the same
// scrambling and checksum; Sonic's records in the game's own save data are left alone.
#define SH_BLOCK_OFF (BR_BLOCK_OFF + 0x100u)
#define SH_MAGIC 0x53485441u
#define SH_RECORDS (NUM_TIME_ATTACK_ZONES * ACTS_PER_ZONE * TIME_RECORDS_PER_COURSE)
#define SH_WORDS ((SH_RECORDS + 1) / 2)

static u16 sShadowTimes[NUM_TIME_ATTACK_ZONES][ACTS_PER_ZONE][TIME_RECORDS_PER_COURSE];
static bool8 sShadowTimesLoaded = FALSE;

static void LoadShadowTimes(void)
{
    unsigned int w[SH_WORDS + 2];
    unsigned char *base = FLASH_BASE + SH_BLOCK_OFF;
    u16 *flat = &sShadowTimes[0][0][0];
    int i;

    for (i = 0; i < SH_WORDS + 2; i++) {
        unsigned int v = (unsigned int)base[i * 4] | ((unsigned int)base[i * 4 + 1] << 8) | ((unsigned int)base[i * 4 + 2] << 16)
            | ((unsigned int)base[i * 4 + 3] << 24);
        w[i] = v ^ BrKey((unsigned int)(i + 64));
    }
    for (i = 0; i < SH_RECORDS; i++)
        flat[i] = (w[0] == SH_MAGIC && w[SH_WORDS + 1] == BrSum(w, SH_WORDS + 1)) ? (u16)(w[1 + i / 2] >> ((i & 1) * 16)) : MAX_COURSE_TIME;
    sShadowTimesLoaded = TRUE;
}

void Port_SaveShadowTimes(void)
{
    unsigned int w[SH_WORDS + 2];
    unsigned char *base = FLASH_BASE + SH_BLOCK_OFF;
    const u16 *flat = &sShadowTimes[0][0][0];
    int i;

    if (!sShadowTimesLoaded)
        return;
    w[0] = SH_MAGIC;
    for (i = 0; i < SH_WORDS; i++) {
        unsigned int lo = flat[i * 2];
        unsigned int hi = (i * 2 + 1 < SH_RECORDS) ? flat[i * 2 + 1] : 0xFFFFu;
        w[1 + i] = lo | (hi << 16);
    }
    w[SH_WORDS + 1] = BrSum(w, SH_WORDS + 1);
    for (i = 0; i < SH_WORDS + 2; i++) {
        unsigned int v = w[i] ^ BrKey((unsigned int)(i + 64));
        base[i * 4] = (unsigned char)v;
        base[i * 4 + 1] = (unsigned char)(v >> 8);
        base[i * 4 + 2] = (unsigned char)(v >> 16);
        base[i * 4 + 3] = (unsigned char)(v >> 24);
    }
    Platform_StoreSaveFile();
}

// deleting the game data in the options clears SHADOW's records too
void Port_ResetShadowTimes(void)
{
    u16 *flat = &sShadowTimes[0][0][0];
    int i;

    for (i = 0; i < SH_RECORDS; i++)
        flat[i] = MAX_COURSE_TIME;
    sShadowTimesLoaded = TRUE;
    Port_SaveShadowTimes();
}

// SHADOW's story progress (the last stage unlocked and his Chaos Emeralds), kept apart from Sonic's in the same way as his records.
// A save from before this starts him where Sonic was, so nobody loses what they played as him.
#define SP_BLOCK_OFF (SH_BLOCK_OFF + 0x100u)
#define SP_MAGIC 0x53485047u

static u8 sShadowProgress[2]; // unlocked level, chaos emeralds
static bool8 sShadowProgressLoaded = FALSE;

static void LoadShadowProgress(void)
{
    unsigned int w[3];
    unsigned char *base = FLASH_BASE + SP_BLOCK_OFF;
    int i;

    for (i = 0; i < 3; i++) {
        unsigned int v = (unsigned int)base[i * 4] | ((unsigned int)base[i * 4 + 1] << 8) | ((unsigned int)base[i * 4 + 2] << 16)
            | ((unsigned int)base[i * 4 + 3] << 24);
        w[i] = v ^ BrKey((unsigned int)(i + 128));
    }
    if (w[0] == SP_MAGIC && w[2] == BrSum(w, 2)) {
        sShadowProgress[0] = (u8)w[1];
        sShadowProgress[1] = (u8)(w[1] >> 8);
    } else {
        sShadowProgress[0] = LOADED_SAVE->unlockedLevels[CHARACTER_SONIC];
        sShadowProgress[1] = LOADED_SAVE->chaosEmeralds[CHARACTER_SONIC];
    }
    sShadowProgressLoaded = TRUE;
}

void Port_SaveShadowProgress(void)
{
    unsigned int w[3];
    unsigned char *base = FLASH_BASE + SP_BLOCK_OFF;
    int i;

    if (!sShadowProgressLoaded)
        return;
    w[0] = SP_MAGIC;
    w[1] = (unsigned int)sShadowProgress[0] | ((unsigned int)sShadowProgress[1] << 8);
    w[2] = BrSum(w, 2);
    for (i = 0; i < 3; i++) {
        unsigned int v = w[i] ^ BrKey((unsigned int)(i + 128));
        base[i * 4] = (unsigned char)v;
        base[i * 4 + 1] = (unsigned char)(v >> 8);
        base[i * 4 + 2] = (unsigned char)(v >> 16);
        base[i * 4 + 3] = (unsigned char)(v >> 24);
    }
    Platform_StoreSaveFile();
}

// deleting the game data starts SHADOW over too; the game's "everything done" save gives him everything
void Port_ResetShadowProgress(bool8 completed)
{
    sShadowProgress[0] = completed ? LEVEL_INDEX(ZONE_FINAL, ACT_TRUE_AREA_53) + 1 : 0;
    sShadowProgress[1] = completed ? (ALL_ZONE_CHAOS_EMERALDS | CHAOS_EMERALDS_COMPLETED) : 0;
    sShadowProgressLoaded = TRUE;
    Port_SaveShadowProgress();
}

bool8 Port_PlayingShadow(void);
static bool8 PlayingShadow(u8 character)
{
    extern u8 gPortCloneSonic;
    return character == CHARACTER_SONIC && gPortCloneSonic && gGameMode == GAME_MODE_SINGLE_PLAYER;
}

bool8 Port_PlayingShadow(void) { return PlayingShadow(gSelectedCharacter); }

u8 *Port_UnlockedLevels(u8 character)
{
    if (PlayingShadow(character)) {
        if (!sShadowProgressLoaded)
            LoadShadowProgress();
        return &sShadowProgress[0];
    }
    return &LOADED_SAVE->unlockedLevels[character];
}

u8 *Port_ChaosEmeralds(u8 character)
{
    if (PlayingShadow(character)) {
        if (!sShadowProgressLoaded)
            LoadShadowProgress();
        return &sShadowProgress[1];
    }
    return &LOADED_SAVE->chaosEmeralds[character];
}

u16 *Port_TimeRecordSlot(u8 character, u8 zone, u8 act)
{
    extern u8 gPortCloneSonic;

    if (character == CHARACTER_SONIC && gPortCloneSonic) {
        if (!sShadowTimesLoaded)
            LoadShadowTimes();
        return sShadowTimes[zone][act];
    }
    return LOADED_SAVE->timeRecords.table[character][zone][act];
}

void Port_BossRushClear(void)
{
    memset(FLASH_BASE + BR_BLOCK_OFF, 0xFF, 33 * 4);
    Platform_StoreSaveFile();
}

int Port_BossRushLeaderboard(int *cs, int *chr, int *mode)
{
    return ReadLb(cs, chr, mode);
}

int Port_BossRushBest(void)
{
    int cs[BR_LB_MAX], chr[BR_LB_MAX], mode[BR_LB_MAX];
    int n = ReadLb(cs, chr, mode), i, best = 0;
    for (i = 0; i < n; i++)
        if (best == 0 || cs[i] < best)
            best = cs[i];
    return best;
}

// The boost-mode burst is blue in the game; here it takes the colour of whoever is playing (hue replaced, light and saturation kept)
void Port_BoostTint(u16 *pal, int count)
{
    extern u8 gPortCloneSonic;
    float hue, satMul = 1.0f, valAdd = 0.0f;
    int i;
    if ((gPortCloneSonic && gSelectedCharacter == CHARACTER_SONIC && IS_SINGLE_PLAYER) || gSelectedCharacter == CHARACTER_KNUCKLES) {
        hue = 0.0f;
    } else if (gSelectedCharacter == CHARACTER_AMY) {
        hue = 330.0f;
    } else if (gSelectedCharacter == CHARACTER_TAILS) {
        hue = 50.0f;
    } else if (gSelectedCharacter == CHARACTER_CREAM) {
        hue = 36.0f; satMul = 0.55f; valAdd = 0.10f;
    } else {
        return; // Sonic keeps his blue
    }
    for (i = 1; i < count; i++) {
        float r = (pal[i] & 31) / 31.0f, g = ((pal[i] >> 5) & 31) / 31.0f, b = ((pal[i] >> 10) & 31) / 31.0f;
        float mx = r > g ? (r > b ? r : b) : (g > b ? g : b), mn = r < g ? (r < b ? r : b) : (g < b ? g : b);
        float v = mx, sat = mx > 0.0f ? (mx - mn) / mx : 0.0f, h6, f, p, q, t, rr, gg, bb;
        int hi;
        sat *= satMul;
        if (sat > 1.0f) sat = 1.0f;
        v += valAdd * sat;
        if (v > 1.0f) v = 1.0f;
        h6 = hue / 60.0f;
        hi = (int)h6;
        f = h6 - (float)hi;
        p = v * (1.0f - sat);
        q = v * (1.0f - sat * f);
        t = v * (1.0f - sat * (1.0f - f));
        switch (hi % 6) {
            case 0: rr = v; gg = t; bb = p; break;
            case 1: rr = q; gg = v; bb = p; break;
            case 2: rr = p; gg = v; bb = t; break;
            case 3: rr = p; gg = q; bb = v; break;
            case 4: rr = t; gg = p; bb = v; break;
            default: rr = v; gg = p; bb = q; break;
        }
        pal[i] = (u16)((int)(rr * 31.0f + 0.5f) | ((int)(gg * 31.0f + 0.5f) << 5) | ((int)(bb * 31.0f + 0.5f) << 10));
    }
}

// Adds a finished run; returns its place (0 = new record) or -1 when it is not in the top 10.
int Port_BossRushAddTime(int centiseconds, int character, int mode)
{
    int cs[BR_LB_MAX + 1], chr[BR_LB_MAX + 1], md[BR_LB_MAX + 1];
    int n = ReadLb(cs, chr, md), pos = 0, i;
    while (pos < n && cs[pos] <= centiseconds)
        pos++;
    if (pos >= BR_LB_MAX)
        return -1;
    for (i = (n < BR_LB_MAX ? n : BR_LB_MAX - 1); i > pos; i--) {
        cs[i] = cs[i - 1];
        chr[i] = chr[i - 1];
        md[i] = md[i - 1];
    }
    cs[pos] = centiseconds;
    chr[pos] = character;
    md[pos] = mode;
    if (n < BR_LB_MAX)
        n++;
    WriteLb(cs, chr, md, n);
    return pos;
}

#define MF_COUNT ((int)(sizeof(sPortMenuGlyphs) / sizeof(sPortMenuGlyphs[0])))
#define MF_MAXW 200
#define MF_H 10

static int MfFind(char c)
{
    if (c >= 'a' && c <= 'z')
        c = (char)(c - 32);
    for (int i = 0; i < MF_COUNT; i++)
        if (sPortMenuGlyphs[i].ch == c)
            return i;
    return -1;
}

// Text in the game's own title-menu lettering. Returns a cached texture (white or the yellow of the selected row).
static SDL_Texture *MfTexture(SDL_Renderer *r, const char *t, int sel, int *outW)
{
    static struct {
        char t[32];
        int sel, w;
        SDL_Texture *tex;
    } cache[12];
    static int next = 0;
    Uint32 px[MF_MAXW * MF_H];
    const char *orig = t;
    int x = 0, w = 0;

    for (int i = 0; i < 12; i++) {
        if (cache[i].tex != NULL && cache[i].sel == sel && strcmp(cache[i].t, t) == 0) {
            *outW = cache[i].w;
            return cache[i].tex;
        }
    }
    memset(px, 0, sizeof(px));
    for (; *t; t++) {
        int g;
        if (*t == ' ') {
            x += 8;
            continue;
        }
        g = MfFind(*t);
        if (g < 0)
            continue;
        for (int yy = 0; yy < MF_H; yy++)
            for (int xx = 0; xx < sPortMenuGlyphs[g].w && x + xx < MF_MAXW; xx++) {
                char c = sPortMenuGlyphs[g].rows[yy][xx];
                Uint32 col;
                if (c == '#')
                    col = sel ? 0xFFFFCD00u : 0xFFFFFFFFu;
                else if (c == '+')
                    col = sel ? 0xFFC8A000u : 0xFFACACACu;
                else if (c == '.')
                    col = 0xFF000000u;
                else
                    continue;
                px[yy * MF_MAXW + x + xx] = col;
                if (x + xx + 1 > w)
                    w = x + xx + 1;
            }
        x += sPortMenuGlyphs[g].w - 1; // neighbouring letters share their outline column
    }
    {
        int i = next;
        next = (next + 1) % 12;
        if (cache[i].tex != NULL)
            SDL_DestroyTexture(cache[i].tex);
        cache[i].tex = SDL_CreateTexture(r, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, MF_MAXW, MF_H);
        snprintf(cache[i].t, sizeof(cache[i].t), "%s", orig);
        cache[i].sel = sel;
        cache[i].w = w;
        if (cache[i].tex != NULL) {
            SDL_UpdateTexture(cache[i].tex, NULL, px, MF_MAXW * 4);
            SDL_SetTextureBlendMode(cache[i].tex, SDL_BLENDMODE_BLEND);
        }
        *outW = w;
        return cache[i].tex;
    }
}

static struct {
    Uint32 stamp;
    int frame;
    bool used;
    int px, py, pw, ph, plate;
} sDeco;

void Port_BossRushPanel(int x, int y, int w, int h, int plateW)
{
    sDeco.px = x;
    sDeco.py = y;
    sDeco.pw = w;
    sDeco.ph = h;
    sDeco.plate = plateW;
}

void Port_BossRushDeco(int frame)
{
    sDeco.used = true;
    sDeco.stamp = SDL_GetTicks();
    sDeco.frame = frame;
}


static struct {
    Uint32 stamp;
    int alpha;
} sMenuFade;

void Port_MenuFade(int alpha)
{
    sMenuFade.stamp = SDL_GetTicks();
    sMenuFade.alpha = alpha < 0 ? 0 : (alpha > 255 ? 255 : alpha);
}

static void DrawMenuFade(SDL_Renderer *r)
{
    if (sMenuFade.alpha <= 0 || (Uint32)(SDL_GetTicks() - sMenuFade.stamp) > 60)
        return;
    SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(r, 0, 0, 0, (Uint8)sMenuFade.alpha);
    {
        SDL_Rect all = { 0, 0, DISPLAY_WIDTH, DISPLAY_HEIGHT };
        SDL_RenderFillRect(r, &all);
    }
}

// ---- Boss Rush test: danger tapes flying in from the screen edges until they cover it ----
// Pixel-art look: everything is drawn without smoothing into a game-resolution texture and scaled up with nearest filtering.
static struct {
    Uint32 stamp;
    int frame;
    bool used;
} sTapes;
static SDL_Texture *sEggLogoTex;
static SDL_Texture *sEggBigTex;
static SDL_Texture *sTapeTgt;
static int sTapeTgtW, sTapeTgtH;
#define TAPE_M 2 // the tapes are drawn at twice the game resolution: pixel art, but not too coarse
static int sDoorFrame;

void Port_BossRushTapes(int frame, int door)
{
    sDoorFrame = door;
    sTapes.used = true;
    sTapes.stamp = SDL_GetTicks();
    sTapes.frame = frame;
}

static struct {
    float cx, cy, dx, dy, nx, ny, off;
} sTp;
static SDL_Vertex sTv[6144];
static int sTn;

static SDL_FPoint TapePt(float u, float v)
{
    SDL_FPoint p = { (sTp.cx + sTp.dx * (u + sTp.off) + sTp.nx * v) * TAPE_M, (sTp.cy + sTp.dy * (u + sTp.off) + sTp.nx * 0 + sTp.ny * v) * TAPE_M };
    return p;
}

static void TapeVert(SDL_FPoint p, const Uint8 *c)
{
    if (sTn >= 6144)
        return;
    sTv[sTn].position = p;
    sTv[sTn].color.r = c[0];
    sTv[sTn].color.g = c[1];
    sTv[sTn].color.b = c[2];
    sTv[sTn].color.a = 255;
    sTv[sTn].tex_coord.x = 0;
    sTv[sTn].tex_coord.y = 0;
    sTn++;
}

static void TapeQuad(float u1, float v1, float u2, float v2, float u3, float v3, float u4, float v4, const Uint8 *c)
{
    SDL_FPoint a = TapePt(u1, v1), b = TapePt(u2, v2), cc = TapePt(u3, v3), d = TapePt(u4, v4);
    if (sTn + 6 > 6144)
        return;
    TapeVert(a, c);
    TapeVert(b, c);
    TapeVert(cc, c);
    TapeVert(a, c);
    TapeVert(cc, c);
    TapeVert(d, c);
}

static void TapeRect(float u1, float v1, float u2, float v2, const Uint8 *c) { TapeQuad(u1, v1, u2, v1, u2, v2, u1, v2, c); }

static void TapeFlush(SDL_Renderer *r)
{
    if (sTn > 0)
        SDL_RenderGeometry(r, NULL, sTv, sTn, NULL, 0);
    sTn = 0;
}

// 5x7 lettering for the tapes
static const struct {
    char ch;
    const char *row[7];
} sTapeFont[] = {
    { 'A', { "01110", "10001", "10001", "11111", "10001", "10001", "10001" } },
    { 'D', { "11110", "10001", "10001", "10001", "10001", "10001", "11110" } },
    { 'E', { "11111", "10000", "10000", "11110", "10000", "10000", "11111" } },
    { 'G', { "01110", "10001", "10000", "10111", "10001", "10001", "01110" } },
    { 'I', { "11111", "00100", "00100", "00100", "00100", "00100", "11111" } },
    { 'N', { "10001", "11001", "10101", "10101", "10011", "10001", "10001" } },
    { 'R', { "11110", "10001", "10001", "11110", "10100", "10010", "10001" } },
    { 'W', { "10001", "10001", "10001", "10101", "10101", "11011", "10001" } },
};

static void TapeWord(const char *word, float u0, float px, const Uint8 *col)
{
    for (int i = 0; word[i]; i++) {
        for (unsigned f = 0; f < sizeof(sTapeFont) / sizeof(sTapeFont[0]); f++) {
            if (sTapeFont[f].ch != word[i])
                continue;
            for (int y = 0; y < 7; y++)
                for (int x = 0; x < 5; x++)
                    if (sTapeFont[f].row[y][x] == '1')
                        TapeRect(u0 + (i * 6 + x) * px, (y - 3.5f) * px, u0 + (i * 6 + x + 1) * px, (y - 2.5f) * px, col);
        }
    }
}

// type: 0 hazard stripes, 1 Eggman emblems, 2 WARNING, 3 chequered, 4 DANGER
static void DrawTape(SDL_Renderer *r, int type, float L, float th, float angleDeg, float cx, float cy, float off)
{
    static const Uint8 cOut[3] = { 16, 8, 0 }, cYel[3] = { 248, 200, 16 }, cShade[3] = { 208, 148, 0 }, cBlk[3] = { 24, 16, 8 };
    float a = angleDeg * 3.14159265f / 180.0f;
    float h2 = th / 2, e = (float)(int)(th * 0.17f);
    sTp.cx = cx;
    sTp.cy = cy;
    sTp.dx = cosf(a);
    sTp.dy = sinf(a);
    sTp.nx = -sinf(a);
    sTp.ny = cosf(a);
    sTp.off = off;
    sTn = 0;

    TapeRect(-L / 2, -h2 - 1, L / 2, h2 + 1, cOut);
    TapeRect(-L / 2, -h2, L / 2, h2, cYel);
    TapeRect(-L / 2, h2 - e - 2, L / 2, h2 - e, cShade);
    TapeRect(-L / 2, -h2, L / 2, -h2 + e, cBlk);
    TapeRect(-L / 2, h2 - e, L / 2, h2, cBlk);

    if (type == 0) {
        float v1 = -h2 + e, v2 = h2 - e, q = (float)(int)(th * 0.9f);
        for (float u0 = -L / 2 + th; u0 < L / 2 - th - q; u0 += q)
            TapeQuad(u0 + v1, v1, u0 + q / 2 + v1, v1, u0 + q / 2 + v2, v2, u0 + v2, v2, cBlk);
    } else if (type == 3) {
        float row = (th - 2 * e) / 2;
        int k = 0;
        for (float u0 = -L / 2 + th; u0 < L / 2 - th - row; u0 += row, k++) {
            if (k & 1)
                TapeRect(u0, -h2 + e, u0 + row, -h2 + e + row, cBlk);
            else
                TapeRect(u0, h2 - e - row, u0 + row, h2 - e, cBlk);
        }
    } else if (type == 2 || type == 4) {
        const char *word = (type == 2) ? "WARNING" : "DANGER";
        float px = 1.0f, wlen = (float)strlen(word) * 6 * px, gap = th * 1.1f;
        for (float u0 = -L / 2 + gap; u0 + wlen < L / 2 - gap; u0 += wlen + gap) {
            TapeWord(word, u0, px, cBlk);
            TapeRect(u0 + wlen + gap / 2 - px, -px, u0 + wlen + gap / 2 + px, px, cBlk);
        }
    }
    TapeFlush(r);

    if (type == 1) {
        float lh = (float)PORT_EGGLOGO_H, lw = (float)PORT_EGGLOGO_W, spacing = th * 2.0f;
        if (sEggLogoTex == NULL) {
            Uint32 *px = (Uint32 *)SDL_malloc((size_t)PORT_EGGLOGO_W * PORT_EGGLOGO_H * sizeof(Uint32));
            if (px != NULL) {
                for (int j = 0; j < PORT_EGGLOGO_W * PORT_EGGLOGO_H; j++)
                    px[j] = sPortEggLogo[j] ? 0xFFFFFFFFu : 0u;
                sEggLogoTex = SDL_CreateTexture(r, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, PORT_EGGLOGO_W, PORT_EGGLOGO_H);
                if (sEggLogoTex != NULL) {
                    SDL_UpdateTexture(sEggLogoTex, NULL, px, PORT_EGGLOGO_W * 4);
                    SDL_SetTextureBlendMode(sEggLogoTex, SDL_BLENDMODE_BLEND);
                    SDL_SetTextureScaleMode(sEggLogoTex, SDL_ScaleModeNearest);
                }
                SDL_free(px);
            }
        }
        if (sEggLogoTex != NULL) {
            float sc = (th - 2 * e - 1) * TAPE_M / lh;
            SDL_SetTextureColorMod(sEggLogoTex, 24, 16, 8);
            for (float u0 = -L / 2 + spacing; u0 < L / 2 - spacing; u0 += spacing) {
                SDL_FPoint c = TapePt(u0, 0);
                SDL_FRect dst = { c.x - lw * sc / 2, c.y - lh * sc / 2, lw * sc, lh * sc };
                SDL_FPoint ctr = { lw * sc / 2, lh * sc / 2 };
                SDL_RenderCopyExF(r, sEggLogoTex, NULL, &dst, angleDeg, &ctr, SDL_FLIP_NONE);
            }
        }
    }
}


// roll-up shutter door: the curtain unrolls from a drum at the top and shuts the screen, with the red Eggman emblem
#define DOOR_FRAMES 75
static void DoorRect(SDL_Renderer *r, int x, int y, int w, int h, int cr, int cg, int cb)
{
    SDL_Rect rc = { x, y, w, h };
    SDL_SetRenderDrawColor(r, cr, cg, cb, 255);
    SDL_RenderFillRect(r, &rc);
}

static void DrawDoor(SDL_Renderer *r, int Wt, int Ht, int frame)
{
    float p = (float)frame / DOOR_FRAMES, e;
    int M = TAPE_M, drum = 14 * M, bottom, y, slat = 6 * M;
    if (frame <= 0)
        return;
    if (p > 1)
        p = 1;
    e = p * p; // accelerates, so it slams shut on the last frame
    bottom = (int)(e * Ht);
    if (bottom > 0) {
        // curtain: horizontal slats, lighter at the top of each one
        for (y = 0; y < bottom; y += slat) {
            int hh = (y + slat > bottom) ? bottom - y : slat;
            DoorRect(r, 0, y, Wt, hh, 150, 156, 168);
            DoorRect(r, 0, y, Wt, M < hh ? M : hh, 196, 202, 214);
            if (hh > 3 * M)
                DoorRect(r, 0, y + slat - 2 * M, Wt, 2 * M, 104, 110, 124);
            if (hh == slat)
                DoorRect(r, 0, y + slat - M, Wt, M, 56, 60, 72);
        }
        // side guide rails
        DoorRect(r, 0, 0, 5 * M, bottom, 52, 56, 68);
        DoorRect(r, 5 * M, 0, M, bottom, 28, 30, 38);
        DoorRect(r, Wt - 5 * M, 0, 5 * M, bottom, 52, 56, 68);
        DoorRect(r, Wt - 6 * M, 0, M, bottom, 28, 30, 38);
        // bottom bar with hazard stripes
        {
            int bh = 8 * M, by = bottom - bh;
            if (by < 0)
                by = 0;
            DoorRect(r, 0, by, Wt, bottom - by, 24, 16, 8);
            for (y = 0; y < bottom - by; y++)
                for (int k = -1; k * 16 * M < Wt + 16 * M; k++) {
                    int xs = k * 16 * M + (y % (16 * M)), xe = xs + 8 * M;
                    if (xs < 0)
                        xs = 0;
                    if (xe > Wt)
                        xe = Wt;
                    if (xe > xs)
                        DoorRect(r, xs, by + y, xe - xs, 1, 248, 200, 16);
                }
            DoorRect(r, 0, bottom - M, Wt, M, 12, 8, 0);
        }
        // red emblem, centred on the screen, revealed as the curtain passes it
        if (sEggBigTex == NULL) {
            Uint32 *px = (Uint32 *)SDL_malloc((size_t)PORT_EGGBIG_W * PORT_EGGBIG_H * sizeof(Uint32));
            if (px != NULL) {
                for (int j = 0; j < PORT_EGGBIG_W * PORT_EGGBIG_H; j++)
                    px[j] = sPortEggBig[j] ? 0xFFFFFFFFu : 0u;
                sEggBigTex = SDL_CreateTexture(r, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, PORT_EGGBIG_W, PORT_EGGBIG_H);
                if (sEggBigTex != NULL) {
                    SDL_UpdateTexture(sEggBigTex, NULL, px, PORT_EGGBIG_W * 4);
                    SDL_SetTextureBlendMode(sEggBigTex, SDL_BLENDMODE_BLEND);
                    SDL_SetTextureScaleMode(sEggBigTex, SDL_ScaleModeNearest);
                }
                SDL_free(px);
            }
        }
        if (sEggBigTex != NULL) {
            int sc = Ht * 60 / 100 / PORT_EGGBIG_H, lw, lh, cx = Wt / 2, cy = Ht / 2, top, vis;
            SDL_Rect src, dst;
            if (sc < 1)
                sc = 1;
            lw = PORT_EGGBIG_W * sc;
            lh = PORT_EGGBIG_H * sc;
            top = cy - lh / 2;
            vis = bottom - 8 * M - top;
            if (vis > 0) {
                if (vis > lh)
                    vis = lh;
                src.x = 0;
                src.y = 0;
                src.w = PORT_EGGBIG_W;
                src.h = (vis + sc - 1) / sc;
                dst.x = cx - lw / 2;
                dst.y = top;
                dst.w = lw;
                dst.h = src.h * sc;
                SDL_SetTextureColorMod(sEggBigTex, 228, 24, 24);
                SDL_RenderCopy(r, sEggBigTex, &src, &dst);
            }
        }
    }
    // roll drum at the top
    DoorRect(r, 0, 0, Wt, drum, 120, 128, 142);
    DoorRect(r, 0, 0, Wt, 3 * M, 214, 220, 232);
    DoorRect(r, 0, 3 * M, Wt, 3 * M, 168, 176, 190);
    DoorRect(r, 0, drum - 5 * M, Wt, 3 * M, 84, 90, 104);
    DoorRect(r, 0, drum - 2 * M, Wt, 2 * M, 30, 32, 42);
}

#define TAPE_FLY 28
static int TapeDelay(int i)
{
    int steep = i >= 14, j = steep ? i - 14 : i;
    return steep ? 30 + j * 4 : ((j * 5) % 14) * 3;
}

int Port_BossRushTapeStarts(int frame)
{
    int n = 0;
    for (int i = 0; i < 20; i++)
        if (TapeDelay(i) + 1 == frame)
            n++;
    return n;
}
static void DrawTapes(SDL_Renderer *r)
{
    static const float sShallow[14] = { -8, 6, -12, 10, -5, 14, -10, 4, -15, 9, -6, 12, -9, 5 };
    static const float sSteep[6] = { 80, -78, 84, -82, 76, -84 };
    static const int sTypesH[5] = { 0, 1, 2, 3, 4 };
    static const int sTypesV[3] = { 0, 4, 1 };
    float k = 1.0f, ox = 0.0f;
    int i, f, W, H;
    if (!sTapes.used)
        return;
    if ((Uint32)(SDL_GetTicks() - sTapes.stamp) > 60) {
        sTapes.used = false;
        return;
    }
    if (NativeScreen()) {
        k = 1.5f;
        ox = (DISPLAY_WIDTH - 360) / 2.0f;
    }
    W = Port_MenuViewW();
    H = Port_MenuViewH();
    f = sTapes.frame;
    if (sTapeTgt == NULL || sTapeTgtW != W || sTapeTgtH != H) {
        if (sTapeTgt != NULL)
            SDL_DestroyTexture(sTapeTgt);
        sTapeTgt = SDL_CreateTexture(r, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_TARGET, W * TAPE_M, H * TAPE_M);
        sTapeTgtW = W;
        sTapeTgtH = H;
        if (sTapeTgt != NULL) {
            SDL_SetTextureBlendMode(sTapeTgt, SDL_BLENDMODE_BLEND);
            SDL_SetTextureScaleMode(sTapeTgt, SDL_ScaleModeNearest);
        }
    }
    if (sTapeTgt == NULL)
        return;
    SDL_SetRenderTarget(r, sTapeTgt);
    SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_NONE);
    SDL_SetRenderDrawColor(r, 0, 0, 0, 0);
    SDL_RenderClear(r);
    SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
    for (i = 0; i < 20; i++) {
        int steep = i >= 14, j = steep ? i - 14 : i;
        int delay = TapeDelay(i);
        float p = (float)(f - delay) / TAPE_FLY, e, L, th = (float)(int)(H * 0.13f), off, cx, cy, ang;
        int dir = (j & 1) ? 1 : -1;
        if (p <= 0)
            continue;
        if (p > 1)
            p = 1;
        e = 1.0f - (1.0f - p) * (1.0f - p) * (1.0f - p);
        if (steep) {
            L = H * 1.6f;
            cx = (j + 0.5f) * W / 6;
            cy = H / 2.0f;
            ang = sSteep[j];
            off = (float)(int)((1.0f - e) * dir * (H + L) * 0.6f);
        } else {
            L = W * 1.4f;
            cx = W / 2.0f;
            cy = (j + 0.5f) * H / 14;
            ang = sShallow[j];
            off = (float)(int)((1.0f - e) * dir * (W + L) * 0.6f);
        }
        DrawTape(r, steep ? sTypesV[j % 3] : sTypesH[j % 5], L, th, ang, (float)(int)cx, (float)(int)cy, off);
    }
    DrawDoor(r, W * TAPE_M, H * TAPE_M, sDoorFrame);
    SDL_SetRenderTarget(r, NULL);
    {
        SDL_Rect dst = { (int)ox, 0, (int)(W * k + 0.5f), (int)(H * k + 0.5f) };
        SDL_RenderCopy(r, sTapeTgt, NULL, &dst);
    }
}

// ---- Boss Rush settings page: option plates and the danger START button ----
#define BR_PLATES 8
static struct {
    Uint32 stamp;
    int x, y, w, h, sel, pillW;
    bool used;
} sPlate[BR_PLATES];
static struct {
    Uint32 stamp;
    int x, y, w, h, sel, frame;
    bool used;
} sBtn;

void Port_BossRushPlate(int slot, int x, int y, int w, int h, int selected, int pillW)
{
    if (slot < 0 || slot >= BR_PLATES)
        return;
    sPlate[slot].used = true;
    sPlate[slot].stamp = SDL_GetTicks();
    sPlate[slot].x = x;
    sPlate[slot].y = y;
    sPlate[slot].w = w;
    sPlate[slot].h = h;
    sPlate[slot].sel = selected;
    sPlate[slot].pillW = pillW;
}

void Port_BossRushButton(int x, int y, int w, int h, int selected, int frame)
{
    sBtn.used = true;
    sBtn.stamp = SDL_GetTicks();
    sBtn.x = x;
    sBtn.y = y;
    sBtn.w = w;
    sBtn.h = h;
    sBtn.sel = selected;
    sBtn.frame = frame;
}

static float sGk, sGox;
static void FillG(SDL_Renderer *r, int x, int y, int w, int h, int cr, int cg, int cb, int ca)
{
    SDL_Rect rc = { (int)(sGox + x * sGk), (int)(y * sGk), (int)(w * sGk + 0.5f), (int)(h * sGk + 0.5f) };
    if (rc.w < 1)
        rc.w = 1;
    if (rc.h < 1)
        rc.h = 1;
    SDL_SetRenderDrawColor(r, cr, cg, cb, ca);
    SDL_RenderFillRect(r, &rc);
}

// diagonal yellow/black stripes inside a rectangle (period 12, scrolling with phase)
static void HazardG(SDL_Renderer *r, int x, int y, int w, int h, int phase, int alpha)
{
    FillG(r, x, y, w, h, 20, 10, 10, alpha);
    for (int row = 0; row < h; row++) {
        for (int st = -2; st * 12 < w + 24; st++) {
            int xs = st * 12 - ((row + phase) % 12) + 12, xe = xs + 6;
            if (xs < 0)
                xs = 0;
            if (xe > w)
                xe = w;
            if (xe > xs)
                FillG(r, x + xs, y + row, xe - xs, 1, 255, 205, 0, alpha);
        }
    }
}

static void DrawBossRushPlates(SDL_Renderer *r)
{
    sGk = 1.0f;
    sGox = 0.0f;
    if (NativeScreen()) {
        sGk = 1.5f;
        sGox = (DISPLAY_WIDTH - 360) / 2.0f;
    }
    SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
    for (int i = 0; i < BR_PLATES; i++) {
        int x, y, w, h;
        if (!sPlate[i].used)
            continue;
        if ((Uint32)(SDL_GetTicks() - sPlate[i].stamp) > 60) {
            sPlate[i].used = false;
            continue;
        }
        x = sPlate[i].x;
        y = sPlate[i].y;
        w = sPlate[i].w;
        h = sPlate[i].h;
        {
            int sel = sPlate[i].sel, f = sDeco.frame, c = h / 5 > 1 ? h / 5 : 1, row;
            // body with two cut corners and a vertical gradient
            for (row = 0; row < h; row++) {
                int left = (row >= h - c) ? c - (h - 1 - row) : 0, right = (row < c) ? c - row : 0;
                int t = row * 100 / (h > 1 ? h - 1 : 1);
                int cr = sel ? 150 - 70 * t / 100 : 66 - 40 * t / 100;
                int cg = sel ? 26 - 18 * t / 100 : 12 - 10 * t / 100;
                int cb = sel ? 18 - 12 * t / 100 : 10 - 8 * t / 100;
                FillG(r, x + left, y + row, w - left - right, 1, cr, cg, cb, sel ? 240 : 220);
            }
            // bevel: light top edge, dark bottom edge
            FillG(r, x, y + 1, w - c, 1, 255, sel ? 150 : 90, sel ? 90 : 60, sel ? 170 : 90);
            FillG(r, x + c, y + h - 1, w - c, 1, 8, 0, 0, 230);
            // left accent: moving hazard stripes when selected, a dark red bar with rivets otherwise
            if (sel) {
                HazardG(r, x, y + 1, 4, h - 2, f / 2, 255);
            } else {
                FillG(r, x, y + 1, 4, h - 2, 120, 22, 14, 255);
                FillG(r, x + 1, y + 2, 2, 2, 210, 70, 50, 255);
                FillG(r, x + 1, y + h - 4, 2, 2, 210, 70, 50, 255);
            }
            if (sel) {
                // yellow outline and a light band sweeping across
                int pos = (f * 3) % (w + 60) - 30;
                FillG(r, x + 4, y, w - 4 - c, 1, 255, 205, 0, 230);
                FillG(r, x + 4 + c, y + h - 1, w - 4 - c, 1, 255, 205, 0, 230);
                FillG(r, x + w - 1, y + c, 1, h - c, 255, 205, 0, 230);
                for (row = 1; row < h - 1; row++) {
                    int bx = pos - row, x0 = bx, x1 = bx + 9;
                    if (x0 < 5)
                        x0 = 5;
                    if (x1 > w - 2)
                        x1 = w - 2;
                    if (x1 > x0)
                        FillG(r, x + x0, y + row, x1 - x0, 1, 255, 230, 160, 38);
                }
            }
            if (sPlate[i].pillW > 0) {
                int pw = sPlate[i].pillW, px = x + w - pw - w * 8 / 100, py = y + 2, ph = h - 4, pc = 2;
                int aw = h / 4 > 3 ? h / 4 : 3, cy = py + ph / 2;
                for (row = 0; row < ph; row++) {
                    int left = (row < pc) ? pc - row : 0, right = (row >= ph - pc) ? pc - (ph - 1 - row) : 0;
                    int t = row * 100 / (ph > 1 ? ph - 1 : 1);
                    FillG(r, px + left, py + row, pw - left - right, 1, 6 + 20 * t / 100, 0, 0, 245);
                }
                FillG(r, px + pc, py, pw - 2 * pc, 1, 0, 0, 0, 255);              // inset: dark top...
                FillG(r, px + pc, py + ph - 1, pw - 2 * pc, 1, sel ? 255 : 150, sel ? 150 : 40, sel ? 60 : 24, 255); // ...light bottom
                FillG(r, px, py + pc, 1, ph - 2 * pc, 90, 16, 12, 255);
                FillG(r, px + pw - 1, py + pc, 1, ph - 2 * pc, 90, 16, 12, 255);
                // arrows on both sides of the value: bright yellow when selected, dim otherwise
                for (int a = 0; a < aw; a++) {
                    int hh = a * 2 + 1;
                    int cr = sel ? 255 : 140, cg = sel ? 205 : 36, cb = sel ? 0 : 24;
                    FillG(r, px - aw - 3 + a, cy - a, 1, hh, cr, cg, cb, 255);
                    FillG(r, px + pw + 3 + (aw - 1 - a), cy - a, 1, hh, cr, cg, cb, 255);
                }
            }
        }
    }
    if (sBtn.used) {
        if ((Uint32)(SDL_GetTicks() - sBtn.stamp) > 60) {
            sBtn.used = false;
        } else {
            int x = sBtn.x, y = sBtn.y, w = sBtn.w, h = sBtn.h, f = sBtn.frame, b = 4;
            // red glow that pulses while selected
            if (sBtn.sel) {
                int g = 40 + ((f / 3) % 8 < 4 ? 40 : 10);
                FillG(r, x - 3, y - 3, w + 6, h + 6, 255, 40, 20, g);
            }
            // hazard frame, scrolling
            HazardG(r, x, y, w, b, f / 2, 255);
            HazardG(r, x, y + h - b, w, b, f / 2, 255);
            HazardG(r, x, y + b, b, h - 2 * b, f / 2, 255);
            HazardG(r, x + w - b, y + b, b, h - 2 * b, f / 2, 255);
            // inner body: dark red with a lighter top half, flickers when selected
            {
                int fl = sBtn.sel && ((f / 5) % 6 == 0);
                int iw = w - 2 * b, ih = h - 2 * b;
                FillG(r, x + b, y + b, iw, ih, fl ? 235 : 170, fl ? 40 : 12, fl ? 20 : 8, 255);
                FillG(r, x + b, y + b, iw, ih / 2, fl ? 255 : 200, fl ? 70 : 24, fl ? 30 : 14, 255);
                FillG(r, x + b, y + b + ih - 2, iw, 2, 70, 0, 0, 255);
                FillG(r, x + b, y + b, iw, 1, 255, 120, 90, 160);
            }
        }
    }
}

// ---- Boss Rush settings page: threat meter (Eggman emblem white -> yellow -> red, blinking when it gets dangerous) ----
static struct {
    Uint32 stamp;
    int x, y, w, h, level, frame;
    bool used;
} sThreat;

void Port_BossRushThreat(int x, int y, int w, int h, int level, int frame)
{
    sThreat.used = true;
    sThreat.stamp = SDL_GetTicks();
    sThreat.x = x;
    sThreat.y = y;
    sThreat.w = w;
    sThreat.h = h;
    sThreat.level = level < 0 ? 0 : (level > 1000 ? 1000 : level); // tenths of a percent
    sThreat.frame = frame;
}

static void EnsureEggLogoTex(SDL_Renderer *r)
{
    if (sEggLogoTex != NULL)
        return;
    Uint32 *px = (Uint32 *)SDL_malloc((size_t)PORT_EGGLOGO_W * PORT_EGGLOGO_H * sizeof(Uint32));
    if (px == NULL)
        return;
    for (int j = 0; j < PORT_EGGLOGO_W * PORT_EGGLOGO_H; j++)
        px[j] = sPortEggLogo[j] ? 0xFFFFFFFFu : 0u;
    sEggLogoTex = SDL_CreateTexture(r, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, PORT_EGGLOGO_W, PORT_EGGLOGO_H);
    if (sEggLogoTex != NULL) {
        SDL_UpdateTexture(sEggLogoTex, NULL, px, PORT_EGGLOGO_W * 4);
        SDL_SetTextureBlendMode(sEggLogoTex, SDL_BLENDMODE_BLEND);
        SDL_SetTextureScaleMode(sEggLogoTex, SDL_ScaleModeNearest);
    }
    SDL_free(px);
}

static int Lerp(int a, int b, int t) { return a + (b - a) * t / 100; }

// white (0) -> yellow (50) -> red (100)
static void ThreatColor(int level, int *cr, int *cg, int *cb)
{
    if (level <= 50) {
        int t = level * 2;
        *cr = 255;
        *cg = Lerp(255, 210, t);
        *cb = Lerp(255, 0, t);
    } else {
        int t = (level - 50) * 2;
        *cr = Lerp(255, 230, t);
        *cg = Lerp(210, 24, t);
        *cb = Lerp(0, 24, t);
    }
}

static void DrawThreat(SDL_Renderer *r)
{
    int x, y, w, h, lv, f, cr, cg, cb, blinkOff = 0, seg;
#define TU(n) ((n)*w / 124) // panel units: the panel is 124 wide in its own units
    if (!sThreat.used)
        return;
    if ((Uint32)(SDL_GetTicks() - sThreat.stamp) > 60) {
        sThreat.used = false;
        return;
    }
    sGk = 1.0f;
    sGox = 0.0f;
    if (NativeScreen()) {
        sGk = 1.5f;
        sGox = (DISPLAY_WIDTH - 360) / 2.0f;
    }
    x = sThreat.x;
    y = sThreat.y;
    w = sThreat.w;
    h = sThreat.h;
    lv = sThreat.level / 10;
    f = sThreat.frame;
    ThreatColor(lv, &cr, &cg, &cb);
    // only the emblem blinks, faster the higher the threat
    if (lv >= 70) {
        int period = lv >= 90 ? 6 : (lv >= 80 ? 9 : 14);
        blinkOff = (f / period) & 1;
    }
    SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
    {
        int c = 4, row;
        for (row = 0; row < h; row++) {
            int left = (row >= h - c) ? c - (h - 1 - row) : 0, right = (row < c) ? c - row : 0;
            int t = row * 100 / (h > 1 ? h - 1 : 1);
            FillG(r, x + left, y + row, w - left - right, 1, 46 - 28 * t / 100, 4, 4, 232);
        }
        FillG(r, x, y + 1, w - c, 1, 255, 110, 80, 90);
        FillG(r, x + c, y + h - 1, w - c, 1, 8, 0, 0, 235);
        FillG(r, x, y + 1, 1, h - c - 1, 150, 30, 20, 220);
        FillG(r, x + w - 1, y + c, 1, h - c, 90, 14, 10, 220);
        HazardG(r, x + 1, y, w - c - 1, 2, f / 3, 255);
    }
    // emblem window: an inset frame whose rim takes the threat colour (steady), with the emblem inside
    {
        int fx = x + TU(6), fy = y + TU(7), fw = TU(36), fh = h - TU(14);
        FillG(r, fx - 1, fy - 1, fw + 2, fh + 2, cr * 70 / 100, cg * 70 / 100, cb * 70 / 100, 255);
        FillG(r, fx, fy, fw, fh, 14, 2, 2, 255);
        FillG(r, fx, fy, fw, fh / 2, 26, 4, 4, 255);
        FillG(r, fx, fy, fw, 1, 0, 0, 0, 255);
        EnsureEggLogoTex(r);
        if (sEggLogoTex != NULL) {
            int ew = fw - TU(6), eh = ew * PORT_EGGLOGO_H / PORT_EGGLOGO_W;
            int ex = fx + (fw - ew) / 2, ey = fy + (fh - eh) / 2;
            SDL_FRect dst = { sGox + ex * sGk, ey * sGk, ew * sGk, eh * sGk };
            SDL_FRect sh = { sGox + (ex + 1) * sGk, (ey + 1) * sGk, ew * sGk, eh * sGk };
            SDL_SetTextureColorMod(sEggLogoTex, 10, 0, 0);
            SDL_RenderCopyF(r, sEggLogoTex, NULL, &sh);
            if (blinkOff)
                SDL_SetTextureColorMod(sEggLogoTex, cr * 45 / 100, cg * 45 / 100, cb * 45 / 100);
            else
                SDL_SetTextureColorMod(sEggLogoTex, cr, cg, cb);
            SDL_RenderCopyF(r, sEggLogoTex, NULL, &dst);
        }
    }
    // ten-cell gauge: beveled cells that fill smoothly, steady colours from white to red
    {
        int bx = x + TU(46), bw = w - TU(46) - TU(7), by = y + h * 31 / 48, bh = h * 9 / 48;
        int n = 10, gap = 1, sw = (bw - (n - 1) * gap) / n;
        FillG(r, bx - 2, by - 2, n * sw + (n - 1) * gap + 4, bh + 4, 6, 0, 0, 255);
        for (seg = 0; seg < n; seg++) {
            int sx = bx + seg * (sw + gap);
            int frac = sThreat.level - seg * 100; // 0..100 of this cell
            int fw, pcr, pcg, pcb;
            if (frac < 0)
                frac = 0;
            if (frac > 100)
                frac = 100;
            fw = sw * frac / 100;
            ThreatColor(seg * 100 / (n - 1), &pcr, &pcg, &pcb);
            FillG(r, sx, by, sw, bh, 40, 8, 8, 255);
            FillG(r, sx, by + bh - 1, sw, 1, 22, 2, 2, 255);
            if (fw > 0) {
                FillG(r, sx, by, fw, bh, pcr, pcg, pcb, 255);
                FillG(r, sx, by, fw, 1, 255, 255, 255, 120);
                FillG(r, sx, by + bh - 1, fw, 1, pcr * 55 / 100, pcg * 55 / 100, pcb * 55 / 100, 255);
            }
        }
    }
#undef TU
}


// ---- Boss Rush in-stage counter: Eggman emblem x chances left (like the lives counter) ----
static struct {
    Uint32 stamp;
    int n; // -1 = infinite
    bool used;
} sChancesHud;

static int sRunCs = -1; // total run time in 1/100 s, -1 = hidden
void Port_BossRushTimeHud(int cs) { sRunCs = cs; sChancesHud.used = true; sChancesHud.stamp = SDL_GetTicks(); }

int Port_BossRushHudChances(void) { return sChancesHud.n; }
int Port_BossRushHudCs(void) { return sRunCs; }

void Port_BossRushChancesHud(int n)
{
    sChancesHud.used = true;
    sChancesHud.stamp = SDL_GetTicks();
    sChancesHud.n = n;
}

// ---- Boss Rush end screens (run over / run complete) ----
static struct {
    Uint32 stamp, t0;
    int mode, cs, best, done, total, record;
} sResult;

void Port_BossRushResult(int mode, int cs, int best, int done, int total, int record)
{
    if (mode != sResult.mode || (Uint32)(SDL_GetTicks() - sResult.stamp) > 200)
        sResult.t0 = SDL_GetTicks();
    sResult.mode = mode;
    sResult.cs = cs;
    sResult.best = best;
    sResult.done = done;
    sResult.total = total;
    sResult.record = record;
    sResult.stamp = SDL_GetTicks();
}

static int GfTextW(const char *t)
{
    int w = 0;
    for (; *t; t++) {
        int g = (*t == ' ') ? -1 : GfFind(*t);
        w += (g < 0) ? 5 : sGfW[g] + 1;
    }
    return w > 0 ? w - 1 : 0;
}

static void FmtTime(char *out, int cs)
{
    int t = cs / 100;
    sprintf(out, "%02d:%02d.%02d", t / 60, t % 60, cs % 100);
}

// The background is painted on a 240-pixel wide low-resolution canvas and scaled up without smoothing. The confetti
// and the flames are drawn like GBA sprites: 15-bit colours, a few flat colours each, small hand-made shapes, no
// transparency, animated by frames.
#define RES_W 240
#define RES_H 135
#define C5(v) ((Uint8)((v) & 0xF8))

static void ResultText(SDL_Renderer *r, float k, float ox, int vw, int y, const char *t, Uint32 col, Uint32 shade, float s)
{
    float x = ox + (vw - GfTextW(t) * s) * 0.5f * k, yy = y * k;
    DrawGfScaled(r, x + s * k * 0.7f, yy + s * k * 0.7f, t, shade, s * k);
    DrawGfScaled(r, x, yy, t, col, s * k);
}

static void ResultCanvas(SDL_Renderer *r, int win, float ms)
{
    int j;

    {
        // banded gradient; for the run over it is the glow of a fire that swells and dies down
        int n = 32, y0;
        static const Uint8 topW[3] = { 8, 8, 40 }, botW[3] = { 72, 24, 96 };
        for (y0 = 0; y0 < n; y0++) {
            SDL_Rect st = { 0, RES_H * y0 / n, RES_W, RES_H * (y0 + 1) / n - RES_H * y0 / n };
            int q = y0 * 255 / (n - 1);
            if (win) {
                SDL_SetRenderDrawColor(r, C5(topW[0] + (botW[0] - topW[0]) * q / 255), C5(topW[1] + (botW[1] - topW[1]) * q / 255),
                                       C5(topW[2] + (botW[2] - topW[2]) * q / 255), 255);
            } else {
                float swell = 0.5f + 0.5f * sinf(ms * 0.0009f);
                float flick = sinf(ms * 0.013f + y0 * 1.3f) * 0.04f + sinf(ms * 0.021f + y0 * 0.7f) * 0.03f;
                float top = 0.60f - 0.55f * swell; // fraction of the height where the glow starts (higher = fire is big)
                float t = ((float)y0 / (n - 1) - top) / (1.0f - top);
                float g;
                if (t < 0.0f)
                    t = 0.0f;
                g = t * (0.6f + 0.4f * swell) + (t > 0.0f ? flick : 0.0f);
                if (g < 0.0f)
                    g = 0.0f;
                if (g > 1.0f)
                    g = 1.0f;
                SDL_SetRenderDrawColor(r, C5(8 + (int)(g * 200)), C5((int)(g * g * 70)), C5((int)(g * g * g * 10)), 255);
            }
            SDL_RenderFillRect(r, &st);
        }
    }
    if (win) {
        // light rays: one blend level (the GBA has a single alpha-blend setting)
        int nr = 7;
        float cx = RES_W * 0.5f, cy = -RES_H * 0.15f, len = (float)(RES_W + RES_H) * 1.2f, rot = ms * 0.00006f;
        for (j = 0; j < nr; j++) {
            float a0 = rot + (float)j * 6.2831853f / nr, a1 = a0 + 0.17f;
            SDL_Vertex v[3];
            SDL_Color col = { 248, 224, 136, 28 };
            v[0].position.x = cx;
            v[0].position.y = cy;
            v[1].position.x = cx + cosf(a0) * len;
            v[1].position.y = cy + sinf(a0) * len;
            v[2].position.x = cx + cosf(a1) * len;
            v[2].position.y = cy + sinf(a1) * len;
            v[0].color = v[1].color = v[2].color = col;
            v[0].tex_coord.x = v[0].tex_coord.y = v[1].tex_coord.x = v[1].tex_coord.y = v[2].tex_coord.x = v[2].tex_coord.y = 0;
            SDL_RenderGeometry(r, NULL, v, 3, NULL, 0);
        }
        // confetti: hand-drawn 4-frame sprites (3 tones + a highlight pixel), streamers and twinkling stars
        for (j = 0; j < 40; j++) {
            static const Uint8 pal[6][3][3] = {
                { { 248, 120, 120 }, { 232, 56, 64 }, { 144, 24, 48 } },   { { 255, 240, 136 }, { 248, 200, 40 }, { 176, 112, 16 } },
                { { 168, 248, 176 }, { 72, 208, 112 }, { 24, 120, 72 } },  { { 168, 216, 255 }, { 72, 144, 240 }, { 32, 72, 168 } },
                { { 248, 176, 255 }, { 200, 96, 232 }, { 120, 48, 160 } }, { { 255, 255, 255 }, { 208, 208, 232 }, { 136, 136, 176 } }
            };
            // 4 frames: wide, medium, edge-on, medium (mirrored); 0 = empty, 1/2/3 = tone, 4 = highlight
            static const char frames[4][6][7] = {
                { "411110", "122220", "122220", "133330", "133330", "000000" },
                { "01110", "01220", "01220", "01330", "01330", "000000" },
                { "02", "02", "03", "03", "03", "00" },
                { "01110", "02210", "02210", "03310", "03310", "000000" }
            };
            float fx = (float)((j * 97) % 232), spd = 6.0f + (float)((j * 31) % 6);
            float span = RES_H + 16.0f;
            float fy = fmodf(ms * 0.001f * spd + (float)((j * 53) % 400) * span / 400.0f, span) - 8.0f;
            int sway = (int)(sinf(ms * 0.0012f + (float)j) * 5.0f);
            int px = (int)fx + sway, py = (int)fy, c = j % 6, kind = j % 5;
            if (kind == 4) {
                // streamer: a longer wavy ribbon, two tones
                int q;
                for (q = 0; q < 9; q++) {
                    int w2 = ((q + (int)(ms / 160.0f) + j) & 3) < 2 ? 0 : 1;
                    SDL_Rect sg = { px + w2, py + q, 2, 1 };
                    SDL_SetRenderDrawColor(r, pal[c][1 + (q & 1)][0], pal[c][1 + (q & 1)][1], pal[c][1 + (q & 1)][2], 255);
                    SDL_RenderFillRect(r, &sg);
                }
            } else if (kind == 3 && j % 2 == 1) {
                // twinkling star: plus shape that pulses
                int tw = ((int)(ms / 140.0f) + j) & 3;
                SDL_Rect hz = { px - (tw == 0 ? 1 : 2), py, (tw == 0 ? 3 : 5), 1 }, vt = { px, py - (tw == 0 ? 1 : 2), 1, (tw == 0 ? 3 : 5) };
                SDL_SetRenderDrawColor(r, 255, 250, 200, 255);
                if (tw != 3) {
                    SDL_RenderFillRect(r, &hz);
                    SDL_RenderFillRect(r, &vt);
                }
            } else {
                int fr = ((int)(ms / (120.0f + (j % 4) * 30.0f)) + j) & 3, row, col;
                for (row = 0; row < 6; row++)
                    for (col = 0; frames[fr][row][col] != 0; col++) {
                        char ch = frames[fr][row][col];
                        SDL_Rect px1 = { px + col, py + row, 1, 1 };
                        if (ch == '0')
                            continue;
                        if (ch == '4')
                            SDL_SetRenderDrawColor(r, 255, 255, 255, 255);
                        else
                            SDL_SetRenderDrawColor(r, pal[c][ch - '1'][0], pal[c][ch - '1'][1], pal[c][ch - '1'][2], 255);
                        SDL_RenderFillRect(r, &px1);
                    }
            }
        }
    } else {
        // run over: Eggman emblem (two palette shades, swapped slowly), hazard tape and pixel flames
        EnsureEggLogoTex(r);
        if (sEggLogoTex != NULL && ms > 300.0f) {
            int shade = ((int)(ms / 700.0f)) & 1;
            float lw = RES_H * 0.9f, lh = lw * PORT_EGGLOGO_H / PORT_EGGLOGO_W;
            SDL_FRect dst = { (RES_W - lw) * 0.5f, (RES_H - lh) * 0.5f, lw, lh };
            SDL_SetTextureBlendMode(sEggLogoTex, SDL_BLENDMODE_BLEND);
            SDL_SetTextureColorMod(sEggLogoTex, 200, 24, 8);
            SDL_SetTextureAlphaMod(sEggLogoTex, shade ? 56 : 40);
            SDL_RenderCopyF(r, sEggLogoTex, NULL, &dst);
            SDL_SetTextureAlphaMod(sEggLogoTex, 255);
        }
        for (j = 0; j < 2; j++) {
            int by = j ? RES_H - 8 : 0, off = ((int)(ms * 0.01f)) % 16, x, row;
            SDL_Rect bar = { 0, by, RES_W, 8 };
            SDL_SetRenderDrawColor(r, 24, 16, 0, 255);
            SDL_RenderFillRect(r, &bar);
            SDL_SetRenderDrawColor(r, 232, 168, 8, 255);
            for (x = -16; x < RES_W + 16; x += 16)
                for (row = 0; row < 8; row++) {
                    SDL_Rect st = { x + (j ? -off : off) + row, by + (7 - row), 8, 1 };
                    SDL_RenderFillRect(r, &st);
                }
        }
        // sparks: single flickering pixels that rise from the fire
        for (j = 0; j < 26; j++) {
            float fx = (float)((j * 89) % 238), spd = 14.0f + (float)((j * 37) % 14);
            float span = RES_H * 0.8f;
            float fy = RES_H - 8.0f - fmodf(ms * 0.001f * spd + (float)((j * 61) % 400) * span / 400.0f, span);
            int sway = (int)(sinf(ms * 0.002f + (float)j * 1.7f) * 4.0f);
            int on = (((int)(ms / 90.0f) + j * 3) % 5) != 0;
            float cool = (fy - (RES_H - 8.0f - span)) / span; // 1 near the fire, 0 high up
            SDL_Rect sp = { (int)fx + sway, (int)fy, 1, (j & 1) ? 2 : 1 };
            if (!on)
                continue;
            if (cool > 0.55f)
                SDL_SetRenderDrawColor(r, 255, 232, 96, 255);
            else if (cool > 0.25f)
                SDL_SetRenderDrawColor(r, 248, 136, 24, 255);
            else
                SDL_SetRenderDrawColor(r, 200, 48, 16, 255);
            SDL_RenderFillRect(r, &sp);
        }
    }
}

// Smooth (full resolution) fire along the bottom: layered tongues with vertex-colour gradients and additive glow.
static float FireH(float u, float t, float ph)
{
    float v = 0.5f + 0.28f * sinf(u + t + ph) + 0.17f * sinf(u * 2.3f - t * 1.4f + ph) + 0.10f * sinf(u * 5.1f + t * 2.2f);
    return v < 0.04f ? 0.04f : v;
}

static void FireLayer(SDL_Renderer *r, int pw, int base, float maxh, float t, float ph, const Uint8 *cb, const Uint8 *cm, const Uint8 *ct)
{
    int ncol = 110, i;
    for (i = 0; i < ncol; i++) {
        float xa = (float)pw * i / ncol, xb = (float)pw * (i + 1) / ncol;
        float ha = maxh * FireH(i * 0.21f, t, ph), hb = maxh * FireH((i + 1) * 0.21f, t, ph);
        SDL_Vertex v[6];
        SDL_Color cB = { cb[0], cb[1], cb[2], 235 }, cM = { cm[0], cm[1], cm[2], 200 }, cT = { ct[0], ct[1], ct[2], 0 };
        int q;
        // lower part: base colour -> middle colour at 55 % of the height
        v[0].position.x = xa; v[0].position.y = (float)base; v[0].color = cB;
        v[1].position.x = xb; v[1].position.y = (float)base; v[1].color = cB;
        v[2].position.x = xa; v[2].position.y = base - ha * 0.55f; v[2].color = cM;
        v[3].position.x = xb; v[3].position.y = base - hb * 0.55f; v[3].color = cM;
        v[4].position.x = xa; v[4].position.y = (float)base - ha; v[4].color = cT;
        v[5].position.x = xb; v[5].position.y = (float)base - hb; v[5].color = cT;
        for (q = 0; q < 6; q++)
            v[q].tex_coord.x = v[q].tex_coord.y = 0;
        {
            static const int idx[12] = { 0, 1, 2, 1, 3, 2, 2, 3, 4, 3, 5, 4 };
            SDL_RenderGeometry(r, NULL, v, 6, idx, 12);
        }
    }
}

static void DrawSmoothFire(SDL_Renderer *r, int pw, int ph2, float ms)
{
    float swell = 0.5f + 0.5f * sinf(ms * 0.0009f);
    int base = ph2 - ph2 * 7 / RES_H;
    float maxh = ph2 * (0.20f + 0.24f * swell), t = ms * 0.0042f;
    static const Uint8 red[3] = { 200, 30, 8 }, org[3] = { 255, 110, 16 }, org2[3] = { 255, 170, 30 }, yel[3] = { 255, 225, 90 }, wht[3] = { 255, 250, 210 },
                       dim[3] = { 120, 10, 0 }, gold[3] = { 255, 200, 60 };
    SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
    FireLayer(r, pw, base, maxh * 1.0f, t, 0.0f, red, org, dim);
    SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_ADD);
    FireLayer(r, pw, base, maxh * 0.78f, t * 1.15f, 1.7f, org, org2, red);
    FireLayer(r, pw, base, maxh * 0.5f, t * 1.3f, 3.1f, yel, gold, org);
    FireLayer(r, pw, base, maxh * 0.24f, t * 1.5f, 4.4f, wht, yel, org2);
    SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
}

static void DrawResult(SDL_Renderer *r)
{
    static SDL_Texture *sResTex;
    float ms;
    int pw = 0, ph2 = 0;
    float a;
    if (sResult.mode == 0 || (Uint32)(SDL_GetTicks() - sResult.stamp) > 60)
        return;
    ms = (float)(SDL_GetTicks() - sResult.t0);
    a = ms / 600.0f;
    if (a > 1.0f)
        a = 1.0f;
    SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
    SDL_RenderSetLogicalSize(r, 0, 0);
    SDL_GetRendererOutputSize(r, &pw, &ph2);
    if (sResTex == NULL) {
        sResTex = SDL_CreateTexture(r, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_TARGET, RES_W, RES_H);
        if (sResTex != NULL) {
            SDL_SetTextureScaleMode(sResTex, SDL_ScaleModeNearest);
            SDL_SetTextureBlendMode(sResTex, SDL_BLENDMODE_BLEND);
        }
    }
    if (sResTex != NULL) {
        SDL_Rect all = { 0, 0, pw, ph2 };
        SDL_SetRenderTarget(r, sResTex);
        SDL_RenderSetLogicalSize(r, 0, 0);
        ResultCanvas(r, sResult.mode == 2, ms);
        SDL_SetRenderTarget(r, NULL);
        SDL_RenderSetLogicalSize(r, 0, 0);
        SDL_SetTextureAlphaMod(sResTex, (Uint8)(255 * a));
        SDL_SetRenderDrawColor(r, 0, 0, 0, 255);
        SDL_RenderFillRect(r, &all);
        SDL_RenderCopy(r, sResTex, NULL, &all);
        if (sResult.mode == 1 && ms > 400.0f) {
            DrawSmoothFire(r, pw, ph2, ms);
        }
    }
    SDL_RenderSetLogicalSize(r, DISPLAY_WIDTH, DISPLAY_HEIGHT);
    if (ms >= 500.0f) {
        float k = 1.0f, ox = 0.0f;
        int vw = DISPLAY_WIDTH, vh = DISPLAY_HEIGHT, win = (sResult.mode == 2);
        Uint32 ph = (Uint32)(ms / 400.0f);
        char buf[48], tb[16];
        if (NativeScreen()) {
            k = 1.5f;
            ox = (DISPLAY_WIDTH - 360) / 2.0f;
            vw = 240;
            vh = 160;
        }
        if (win) {
            ResultText(r, k, ox, vw, 22, "CONGRATULATIONS!", (ph & 1) ? 0xFFFFE060u : 0xFFFFD000u, 0xFF3A1A00u, 2.0f);
            ResultText(r, k, ox, vw, 46, "RUN COMPLETE", 0xFFFFFFFFu, 0xFF101830u, 1.5f);
            FmtTime(tb, sResult.cs);
            sprintf(buf, "TIME %s", tb);
            ResultText(r, k, ox, vw, 72, buf, 0xFFFFFFFFu, 0xFF101830u, 1.5f);
            if (sResult.record) {
                ResultText(r, k, ox, vw, 94, "NEW RECORD!", (ph & 1) ? 0xFF60FF80u : 0xFFFFFF40u, 0xFF002000u, 1.5f);
            } else if (sResult.best > 0) {
                FmtTime(tb, sResult.best);
                sprintf(buf, "BEST %s", tb);
                ResultText(r, k, ox, vw, 94, buf, 0xFFFFD000u, 0xFF3A1A00u, 1.5f);
            }
        } else {
            ResultText(r, k, ox, vw, 40, "RUN OVER", 0xFFFF4030u, 0xFF200000u, 2.5f);
            sprintf(buf, "BOSSES DEFEATED %d/%d", sResult.done, sResult.total);
            ResultText(r, k, ox, vw, 76, buf, 0xFFFFFFFFu, 0xFF101830u, 1.0f);
        }
        if (ms > 1500.0f && ((int)(ms / 500.0f) & 1) == 0)
            ResultText(r, k, ox, vw, vh - 22, "PRESS START", 0xFFFFFFFFu, 0xFF101830u, 1.0f);
    }
}

static void DrawChancesHud(SDL_Renderer *r)
{
    // nothing is drawn here any more: the stage HUD shows the character's own life icon, the chances and the run time
    (void)r;
    sChancesHud.used = false;
}

int Port_MenuViewW(void) { return NativeScreen() ? 240 : DISPLAY_WIDTH; }
int Port_MenuViewH(void) { return NativeScreen() ? 160 : DISPLAY_HEIGHT; }

static void DrawBossRushDeco(SDL_Renderer *r)
{
    float k = 1.0f, ox = 0.0f;
    int f, i, W, H, S100;
    // rectangle in game coordinates -> screen
#define DR(X_, Y_, W_, H_, CR_, CG_, CB_, CA_)                                                                                            \
    do {                                                                                                                                  \
        SDL_Rect rc_ = { (int)(ox + (X_)*k), (int)((Y_)*k), (int)((W_)*k + 0.5f), (int)((H_)*k + 0.5f) };                                \
        if (rc_.w < 1)                                                                                                                    \
            rc_.w = 1;                                                                                                                    \
        if (rc_.h < 1)                                                                                                                    \
            rc_.h = 1;                                                                                                                    \
        SDL_SetRenderDrawColor(r, CR_, CG_, CB_, CA_);                                                                                    \
        SDL_RenderFillRect(r, &rc_);                                                                                                      \
    } while (0)

    if (!sDeco.used)
        return;
    if ((Uint32)(SDL_GetTicks() - sDeco.stamp) > 60) {
        sDeco.used = false;
        return;
    }
    if (NativeScreen()) {
        k = 1.5f;
        ox = (DISPLAY_WIDTH - 360) / 2.0f;
    }
    W = Port_MenuViewW();
    H = Port_MenuViewH();
    S100 = H * 100 / 160;
    f = sDeco.frame;
    SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);

    // darker left side so the menu reads well
    for (i = 0; i < 48; i++) {
        DR(i * W / 96, 0, W / 96 + 2, H, 30, 0, 0, 100 - i * 2);
    }

    // a few slow sparks rising from the bottom
    for (i = 0; i < 8; i++) {
        int y = H - ((f / 3 + i * (H / 8 + 7)) % H);
        int x = (i * 97 + 31) % W;
        int a = 30 + (y * 150 / H);
        DR(x, y, 2, 2, 255, 190, 40, a);
    }

    // hazard bands (still): yellow and black diagonal stripes
    {
        int bh = 6 * S100 / 100;
        for (int band = 0; band < 2; band++) {
            int by = band ? H - bh : 0;
            DR(0, by, W, bh, 20, 10, 10, 255);
            for (int row = 0; row < bh; row++) {
                for (int st = -1; st * 12 < W + 12; st++) {
                    DR(st * 12 - row, by + row, 6, 1, 255, 205, 0, 255);
                }
            }
        }
    }

    // record box (bottom right): beveled frame, dark gradient, yellow label plate on the left
    if (sDeco.pw > 0) {
        int px = sDeco.px, py = sDeco.py, pw = sDeco.pw, ph = sDeco.ph, plate = sDeco.plate;
        int cut = 4 * S100 / 100, bd = 2 * S100 / 100 > 0 ? 2 * S100 / 100 : 1;
        int row;
        if (cut < 2)
            cut = 2;
        // soft shadow
        for (row = 0; row < ph; row++) {
            int ins = cut - row > 0 ? cut - row : (cut - (ph - 1 - row) > 0 ? cut - (ph - 1 - row) : 0);
            DR(px + ins + 3, py + row + 3, pw - 2 * ins, 1, 0, 0, 0, 110);
        }
        for (row = 0; row < ph; row++) {
            int ins = cut - row > 0 ? cut - row : (cut - (ph - 1 - row) > 0 ? cut - (ph - 1 - row) : 0);
            int t = row * 100 / ph;
            int x0 = px + ins, w0 = pw - 2 * ins;
            // body: dark red gradient
            DR(x0, py + row, w0, 1, 70 - t * 45 / 100, 6, 8, 235);
            // yellow label plate with a slanted right edge
            if (row >= bd && row < ph - bd) {
                int pwid = plate - (row * 100 / ph) * (plate / 6) / 100 * 2 + (plate / 6);
                int yr = 255, yg = 235 - t * 70 / 100, yb = 60 - t * 60 / 100;
                DR(px + bd + (ins > bd ? ins - bd : 0), py + row, pwid, 1, yr, yg, yb, 255);
                // dark line right of the plate
                DR(px + bd + pwid + (ins > bd ? ins - bd : 0), py + row, bd, 1, 20, 8, 8, 255);
            }
            // frame: yellow border (left/right), top and bottom rows
            if (row < bd || row >= ph - bd) {
                DR(x0, py + row, w0, 1, 255, 205, 0, 255);
            } else {
                DR(x0, py + row, bd, 1, 255, 205, 0, 255);
                DR(x0 + w0 - bd, py + row, bd, 1, 255, 205, 0, 255);
            }
            // beveled corner steps
            if (ins > 0) {
                DR(x0, py + row, bd, 1, 255, 205, 0, 255);
                DR(x0 + w0 - bd, py + row, bd, 1, 255, 205, 0, 255);
            }
        }
        // thin inner highlight under the top border and hazard ticks on the right end of the plate area
        DR(px + cut + bd, py + bd, pw - 2 * (cut + bd), 1, 255, 120, 60, 120);
        for (i = 0; i < 4; i++) {
            DR(px + pw - bd - 10 * S100 / 100 - i * 4 * S100 / 100, py + ph - bd - 3 * S100 / 100, 2 * S100 / 100 + 1, 3 * S100 / 100, 255, 205, 0, 200);
        }
    }
#undef DR
}

#define MI_COUNT 2
static struct {
    Uint32 stamp;
    int x, y, sc, topLeft;
    bool used;
} sMi[MI_COUNT];
static SDL_Texture *sMiTex[MI_COUNT];

static const struct {
    const unsigned short *data;
    int w, h;
} sMiImg[MI_COUNT] = {
    { sPortEggman, PORT_EGGMAN_W, PORT_EGGMAN_H },
    { sPortBrLogo, PORT_BRLOGO_W, PORT_BRLOGO_H },
};

static void MenuImageSet(int image, int x, int y, int scale100, int topLeft)
{
    if (image < 0 || image >= MI_COUNT)
        return;
    sMi[image].used = true;
    sMi[image].stamp = SDL_GetTicks();
    sMi[image].x = x;
    sMi[image].y = y;
    sMi[image].sc = scale100;
    sMi[image].topLeft = topLeft;
}

static struct {
    Uint32 stamp;
    int level, frame;
} sEvil;
static SDL_Texture *sEggEyesTex;

void Port_MenuEggEvil(int level, int frame)
{
    sEvil.stamp = SDL_GetTicks();
    sEvil.level = level < 0 ? 0 : (level > 100 ? 100 : level);
    sEvil.frame = frame;
}

void Port_MenuImage(int image, int x, int y, int scale100) { MenuImageSet(image, x, y, scale100, 0); }
void Port_MenuImageAt(int image, int x, int y, int scale100) { MenuImageSet(image, x, y, scale100, 1); }

static void DrawMenuImages(SDL_Renderer *r)
{
    for (int i = 0; i < MI_COUNT; i++) {
        float k = 1.0f, ox = 0.0f, sc, x, y;
        int w = sMiImg[i].w, h = sMiImg[i].h;
        if (!sMi[i].used)
            continue;
        if ((Uint32)(SDL_GetTicks() - sMi[i].stamp) > 60) {
            sMi[i].used = false;
            continue;
        }
        if (sMiTex[i] == NULL) {
            Uint32 *px = (Uint32 *)SDL_malloc((size_t)w * h * sizeof(Uint32));
            if (px == NULL)
                continue;
            for (int j = 0; j < w * h; j++) {
                Uint32 c = sMiImg[i].data[j];
                if (c & 0x8000u) {
                    Uint32 cr = (c & 31) * 255 / 31, cg = ((c >> 5) & 31) * 255 / 31, cb = ((c >> 10) & 31) * 255 / 31;
                    px[j] = 0xFF000000u | (cr << 16) | (cg << 8) | cb;
                } else {
                    px[j] = 0;
                }
            }
            sMiTex[i] = SDL_CreateTexture(r, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, w, h);
            if (sMiTex[i] != NULL) {
                SDL_UpdateTexture(sMiTex[i], NULL, px, w * 4);
                SDL_SetTextureBlendMode(sMiTex[i], SDL_BLENDMODE_BLEND);
            }
            SDL_free(px);
        }
        if (sMiTex[i] == NULL)
            continue;
        if (NativeScreen()) {
            k = 1.5f;
            ox = (DISPLAY_WIDTH - 360) / 2.0f;
        }
        sc = sMi[i].sc / 100.0f * k;
        x = ox + sMi[i].x * k - (sMi[i].topLeft ? 0 : w * sc / 2);
        y = sMi[i].y * k - (sMi[i].topLeft ? 0 : h * sc / 2);
        {
            SDL_FRect dst = { x, y, w * sc, h * sc };
            int evil = 0;
            if (i == PORT_IMAGE_EGGMAN && (Uint32)(SDL_GetTicks() - sEvil.stamp) <= 60)
                evil = sEvil.level;
            if (evil >= 15) {
                // red aura behind him, getting stronger and more spread out with the threat
                SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
                for (int layer = 0; layer < 4; layer++) {
                    float grow = (4 - layer) * (4.0f + evil / 12.0f) * k;
                    float cx = dst.x + dst.w / 2, cy = dst.y + dst.h / 2;
                    float rx = dst.w / 2 + grow * 1.6f, ry = dst.h / 2 + grow;
                    int a = evil * (6 + layer * 2) / 100 + 4;
                    SDL_SetRenderDrawColor(r, 255, 40 + layer * 10, 10, a);
                    for (int row = 0; row < (int)(ry * 2); row += 2) {
                        float t = (row - ry) / ry, wv = rx * sqrtf(1.0f - t * t);
                        SDL_Rect rc = { (int)(cx - wv), (int)(cy - ry + row), (int)(wv * 2), 2 };
                        SDL_RenderFillRect(r, &rc);
                    }
                }
            }
            // skin turns redder as the threat grows
            SDL_SetTextureColorMod(sMiTex[i], 255, 255 - evil * 70 / 100, 255 - evil * 75 / 100);
            SDL_RenderCopyF(r, sMiTex[i], NULL, &dst);
            SDL_SetTextureColorMod(sMiTex[i], 255, 255, 255);
            if (evil >= 20) {
                // glowing red eyes, pulsing
                if (sEggEyesTex == NULL) {
                    Uint32 *px = (Uint32 *)SDL_calloc((size_t)w * h, sizeof(Uint32));
                    if (px != NULL) {
                        for (int yy = 18; yy < 42 && yy < h; yy++) {
                            for (int xx = 72; xx < 128 && xx < w; xx++) {
                                Uint32 c = sMiImg[i].data[yy * w + xx];
                                int cr, cg, cb;
                                if (!(c & 0x8000u))
                                    continue;
                                cr = (c & 31) * 255 / 31;
                                cg = ((c >> 5) & 31) * 255 / 31;
                                cb = ((c >> 10) & 31) * 255 / 31;
                                if ((abs(cr - cg) < 26 && abs(cg - cb) < 26 && cr > 190) || cb > cr + 25)
                                    px[yy * w + xx] = 0xFFFFFFFFu;
                            }
                        }
                        sEggEyesTex = SDL_CreateTexture(r, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, w, h);
                        if (sEggEyesTex != NULL) {
                            SDL_UpdateTexture(sEggEyesTex, NULL, px, w * 4);
                            SDL_SetTextureBlendMode(sEggEyesTex, SDL_BLENDMODE_BLEND);
                            SDL_SetTextureScaleMode(sEggEyesTex, SDL_ScaleModeNearest);
                        }
                        SDL_free(px);
                    }
                }
                if (sEggEyesTex != NULL) {
                    int pulse = (int)(128 + 127 * sinf(sEvil.frame * (0.12f + evil * 0.003f)));
                    int a = (evil * 255 / 100) * (140 + pulse * 115 / 255) / 255;
                    SDL_SetTextureColorMod(sEggEyesTex, 255, 255 - evil * 200 / 100, 255 - evil * 225 / 100);
                    SDL_SetTextureAlphaMod(sEggEyesTex, (Uint8)(a > 255 ? 255 : a));
                    SDL_RenderCopyF(r, sEggEyesTex, NULL, &dst);
                }
            }
        }
    }
}

static void DrawMenuTexts(SDL_Renderer *r)
{
    for (int i = 0; i < MT_SLOTS; i++) {
        float k = 1.0f, ox = 0.0f, s, x, y;
        int w = 0;
        SDL_Texture *tex;
        if (!sMt[i].used)
            continue;
        if ((Uint32)(SDL_GetTicks() - sMt[i].stamp) > 60) {
            sMt[i].used = false;
            continue;
        }
        if (NativeScreen()) {
            k = 1.5f;
            ox = (DISPLAY_WIDTH - 360) / 2.0f;
        }
        sGfAlpha = sMt[i].alpha;
        if (sMt[i].clipX > 0) {
            SDL_Rect cr = { sMt[i].clipX, 0, DISPLAY_WIDTH - sMt[i].clipX, DISPLAY_HEIGHT };
            SDL_RenderSetClipRect(r, &cr);
        } else {
            SDL_RenderSetClipRect(r, NULL);
        }
        if (sMt[i].font == PORT_FONT_LABEL) {
            // option-label lettering: white, or yellow when selected, with a dark shadow
            float gs = sMt[i].sc / 100.0f * k, gw = GfWidth(sMt[i].t) * gs;
            float gx = ox + sMt[i].x * k - (sMt[i].align == PORT_ALIGN_LEFT ? 0 : (sMt[i].align == PORT_ALIGN_RIGHT ? gw : gw / 2));
            float gy = sMt[i].y * k - 9 * gs / 2;
            if (sMt[i].sel == PORT_SEL_DARK) {
                DrawGfScaled(r, gx + gs * 0.5f, gy + gs * 0.5f, sMt[i].t, 0xFFFFE890u, gs);
                DrawGfScaled(r, gx, gy, sMt[i].t, 0xFF3A0A00u, gs);
                continue;
            }
            DrawGfScaled(r, gx + gs, gy + gs, sMt[i].t, 0xFF101830u, gs);
            DrawGfScaled(r, gx, gy, sMt[i].t, sMt[i].sel ? 0xFFFFD000u : 0xFFFFFFFFu, gs);
            continue;
        }
        tex = MfTexture(r, sMt[i].t, sMt[i].sel, &w);
        if (tex == NULL)
            continue;
        SDL_SetTextureAlphaMod(tex, (Uint8)sMt[i].alpha);
        s = sMt[i].sc / 100.0f * k;
        x = ox + sMt[i].x * k - (sMt[i].align == PORT_ALIGN_LEFT ? 0 : (sMt[i].align == PORT_ALIGN_RIGHT ? w * s : w * s / 2));
        y = sMt[i].y * k - MF_H * s / 2;
        {
            SDL_Rect src = { 0, 0, w, MF_H };
            SDL_FRect dst = { x, y, w * s, MF_H * s };
            SDL_RenderCopyF(r, tex, &src, &dst);
        }
    }
}


// ---- SONIC.EXE: frames of the user-supplied spritesheet, drawn over the stage (game-screen coordinates, feet-centre anchor) ----
#include "platform/port_exesheet.h"
static struct {
    Uint32 stamp;
    int frame, x, y, flip, alpha;
    bool used;
} sExeSpr;
static SDL_Texture *sExeTex[PORT_EXE_COUNT];

void Port_ExeFrame(int frame, int x, int y, int flip, int alpha)
{
    if (frame < 0 || frame >= PORT_EXE_COUNT)
        return;
    sExeSpr.frame = frame;
    sExeSpr.x = x;
    sExeSpr.y = y;
    sExeSpr.flip = flip;
    sExeSpr.alpha = alpha;
    sExeSpr.stamp = SDL_GetTicks();
    sExeSpr.used = true;
}

// SONIC.EXE loading screen: "???" in the slanted grey lettering of the zone name
static struct {
    Uint32 stamp;
    int x, y;
    bool used;
} sExeName;
static SDL_Texture *sExeNameTex;

void Port_ExeLoadName(int x, int y)
{
    sExeName.x = x;
    sExeName.y = y;
    sExeName.stamp = SDL_GetTicks();
    sExeName.used = true;
}

static void DrawExeLoadName(SDL_Renderer *r)
{
    // The zone-name lettering of the loading screen is a tall, narrow outline font (1 px double strokes) that the game
    // draws sheared along the slanted band. "?" is not in the game's font, so it is built the same way: a thick
    // stroke mask turned into its outline, then sheared with the same matrix.
    enum { GW = 15, GH = 29, GAP = 6, SW = 3 * GW + 2 * GAP + 2, SH = GH + 2, DW = 72, DH = 52 };
    static const struct {
        int x0, y0, x1, y1;
    } box[5] = { { 1, 0, 13, 3 }, { 10, 0, 13, 12 }, { 4, 9, 13, 12 }, { 4, 9, 7, 20 }, { 4, 24, 7, 27 } };
    const float A = 0.18f, B = 0.26f;
    SDL_FRect dst;
    if (!sExeName.used)
        return;
    if ((Uint32)(SDL_GetTicks() - sExeName.stamp) > 60) {
        sExeName.used = false;
        return;
    }
    if (sExeNameTex == NULL) {
        static Uint8 mask[SW * SH];
        static Uint32 src[SW * SH], px[DW * DH];
        int i, k, x, y;
        SDL_memset(mask, 0, sizeof mask);
        SDL_memset(src, 0, sizeof src);
        SDL_memset(px, 0, sizeof px);
        for (i = 0; i < 3; i++)
            for (k = 0; k < 5; k++)
                for (y = box[k].y0; y <= box[k].y1; y++)
                    for (x = box[k].x0; x <= box[k].x1; x++)
                        mask[(1 + y) * SW + 1 + i * (GW + GAP) + x] = 1;
        for (y = 1; y < SH - 1; y++)
            for (x = 1; x < SW - 1; x++)
                if (mask[y * SW + x] && (!mask[y * SW + x - 1] || !mask[y * SW + x + 1] || !mask[(y - 1) * SW + x] || !mask[(y + 1) * SW + x]))
                    src[y * SW + x] = 0xFFFFFFFFu;
        for (y = 0; y < SH; y++)
            for (x = 0; x < SW; x++)
                if (src[y * SW + x]) {
                    int fx = (int)(x + A * y + 0.5f), fy = (int)(y + B * x + 0.5f);
                    if (fx >= 0 && fx < DW && fy >= 0 && fy < DH)
                        px[fy * DW + fx] = 0xFFFFFFFFu;
                }
        sExeNameTex = SDL_CreateTexture(r, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, DW, DH);
        if (sExeNameTex == NULL)
            return;
        SDL_UpdateTexture(sExeNameTex, NULL, px, DW * 4);
        SDL_SetTextureBlendMode(sExeNameTex, SDL_BLENDMODE_BLEND);
    }
    dst.w = (float)DW;
    dst.h = (float)DH;
    dst.x = sExeName.x - dst.w / 2;
    dst.y = sExeName.y - dst.h / 2;
    SDL_RenderCopyF(r, sExeNameTex, NULL, &dst);
}

static void DrawExeTex(SDL_Renderer *r, int f, int x, int y, int flip, int alpha, int red)
{
    int w, h;
    SDL_Rect dst;
    if (f < 0 || f >= PORT_EXE_COUNT)
        return;
    w = sPortExeFrames[f].w;
    h = sPortExeFrames[f].h;
    if (sExeTex[f] == NULL) {
        sExeTex[f] = SDL_CreateTexture(r, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, w, h);
        if (sExeTex[f] == NULL)
            return;
        SDL_UpdateTexture(sExeTex[f], NULL, &sPortExePx[sPortExeFrames[f].off], w * 4);
        SDL_SetTextureBlendMode(sExeTex[f], SDL_BLENDMODE_BLEND);
    }
    SDL_SetTextureAlphaMod(sExeTex[f], (Uint8)alpha);
    if (red)
        SDL_SetTextureColorMod(sExeTex[f], 255, 60, 60);
    dst.x = x - w / 2;
    dst.y = y - h;
    dst.w = w;
    dst.h = h;
    SDL_RenderCopyEx(r, sExeTex[f], NULL, &dst, 0, NULL, flip ? SDL_FLIP_HORIZONTAL : SDL_FLIP_NONE);
    if (red)
        SDL_SetTextureColorMod(sExeTex[f], 255, 255, 255);
}

#define EXE_GHOSTS 12
static struct {
    Uint32 stamp;
    int frame, x, y, flip, alpha, red;
    bool used;
} sExeGhost[EXE_GHOSTS];

void Port_ExeGhost(int slot, int frame, int x, int y, int flip, int alpha, int red)
{
    if (slot < 0 || slot >= EXE_GHOSTS)
        return;
    sExeGhost[slot].frame = frame;
    sExeGhost[slot].x = x;
    sExeGhost[slot].y = y;
    sExeGhost[slot].flip = flip;
    sExeGhost[slot].alpha = alpha;
    sExeGhost[slot].red = red;
    sExeGhost[slot].stamp = SDL_GetTicks();
    sExeGhost[slot].used = true;
}

#define EXE_BOOMS 8
static struct {
    Uint32 stamp;
    int x, y, prog, size;
    bool used;
} sExeBoom[EXE_BOOMS];

void Port_ExeBoom(int slot, int x, int y, int prog, int size)
{
    if (slot < 0 || slot >= EXE_BOOMS)
        return;
    sExeBoom[slot].x = x;
    sExeBoom[slot].y = y;
    sExeBoom[slot].prog = prog;
    sExeBoom[slot].size = size;
    sExeBoom[slot].stamp = SDL_GetTicks();
    sExeBoom[slot].used = true;
}


// ---- SONIC.EXE attack graphics: beams, warning rings and blood drops (game-screen coordinates, call every frame) ----
#define EXE_BEAMS 24
static struct {
    Uint32 stamp;
    float x0, y0, x1, y1;
    int w, mode, t;
    bool used;
} sExeBeam[EXE_BEAMS];

void Port_ExeBeam(int slot, int x0, int y0, int x1, int y1, int w, int mode, int t)
{
    if (slot < 0 || slot >= EXE_BEAMS)
        return;
    sExeBeam[slot].x0 = (float)x0;
    sExeBeam[slot].y0 = (float)y0;
    sExeBeam[slot].x1 = (float)x1;
    sExeBeam[slot].y1 = (float)y1;
    sExeBeam[slot].w = w;
    sExeBeam[slot].mode = mode;
    sExeBeam[slot].t = t;
    sExeBeam[slot].stamp = SDL_GetTicks();
    sExeBeam[slot].used = true;
}

static unsigned ExeHash(unsigned a, unsigned b)
{
    unsigned h = a * 374761393u + b * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}




#define EXE_RINGS 4
static struct {
    Uint32 stamp;
    int x, y, rad, t;
    bool used;
} sExeRing[EXE_RINGS];

void Port_ExeRing(int slot, int x, int y, int rad, int t)
{
    if (slot < 0 || slot >= EXE_RINGS)
        return;
    sExeRing[slot].x = x;
    sExeRing[slot].y = y;
    sExeRing[slot].rad = rad;
    sExeRing[slot].t = t;
    sExeRing[slot].stamp = SDL_GetTicks();
    sExeRing[slot].used = true;
}


#define EXE_DROPS 40
static struct {
    Uint32 stamp;
    int x, y, sc, kind; // kind 0: falling teardrop with a streak, 1: splash (sc = progress 0..100)
    bool used;
} sExeDrop[EXE_DROPS];

void Port_ExeDrop(int slot, int x, int y, int sc, int kind)
{
    if (slot < 0 || slot >= EXE_DROPS)
        return;
    sExeDrop[slot].x = x;
    sExeDrop[slot].y = y;
    sExeDrop[slot].sc = sc;
    sExeDrop[slot].kind = kind;
    sExeDrop[slot].stamp = SDL_GetTicks();
    sExeDrop[slot].used = true;
}



// ---- SONIC.EXE attack graphics, GBA style ----
// Everything below is rasterised by hand into game-resolution layers (one texel = one game pixel, nearest scaling):
// a fixed 16-colour palette, hard edges, banded shading with ordered dithering instead of gradients, and one dark
// outline pixel around every shape, the way the game's own sprites are made.
#define FXL_W DISPLAY_WIDTH
#define FXL_H DISPLAY_HEIGHT
enum {
    FXC_K = 0xFF2A0618,  // outline
    FXC_R0 = 0xFF70001C, // dark red
    FXC_R1 = 0xFFB00C24, // red
    FXC_R2 = 0xFFE83030, // bright red
    FXC_RO = 0xFFFF6A30, // red-orange
    FXC_O = 0xFFFF9A30,  // orange
    FXC_Y = 0xFFFFD850,  // yellow
    FXC_P = 0xFFFFF0B8,  // pale
    FXC_W = 0xFFFFFFFF,  // white
    FXC_PK = 0xFFFF9488, // pink highlight
    FXC_S0 = 0xFF3C1C48, // smoke, dark
    FXC_S1 = 0xFF6C3C68, // smoke, mid
    FXC_S2 = 0xFF9C6478  // smoke, light
};
static Uint32 sFxl[2][FXL_W * FXL_H];
static Uint8 sFxlFlag[FXL_W * FXL_H];
static SDL_Texture *sFxlTex[2];
static Uint32 *sFxlCur;
static const Uint8 sBayer4[16] = { 0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5 };

static inline void FxPx(int x, int y, Uint32 c)
{
    if ((unsigned)x < (unsigned)FXL_W && (unsigned)y < (unsigned)FXL_H)
        sFxlCur[y * FXL_W + x] = c;
}

// ordered dither: lvl 0 = nothing, 16 = solid
static inline int FxDith(int x, int y, int lvl)
{
    return lvl > sBayer4[(y & 3) * 4 + (x & 3)];
}

static void FxBegin(int layer)
{
    sFxlCur = sFxl[layer];
    SDL_memset(sFxlCur, 0, sizeof(sFxl[layer]));
}

// one dark pixel around every opaque shape (4-neighbourhood), like the game's sprite outlines
static void FxOutline(void)
{
    int x, y;
    SDL_memset(sFxlFlag, 0, sizeof sFxlFlag);
    for (y = 0; y < FXL_H; y++)
        for (x = 0; x < FXL_W; x++) {
            if (sFxlCur[y * FXL_W + x])
                continue;
            if ((x > 0 && sFxlCur[y * FXL_W + x - 1]) || (x < FXL_W - 1 && sFxlCur[y * FXL_W + x + 1]) || (y > 0 && sFxlCur[(y - 1) * FXL_W + x])
                || (y < FXL_H - 1 && sFxlCur[(y + 1) * FXL_W + x]))
                sFxlFlag[y * FXL_W + x] = 1;
        }
    for (y = 0; y < FXL_H; y++)
        for (x = 0; x < FXL_W; x++)
            if (sFxlFlag[y * FXL_W + x])
                sFxlCur[y * FXL_W + x] = FXC_K;
}

static void FxFlush(SDL_Renderer *r, int layer)
{
    if (sFxlTex[layer] == NULL) {
        sFxlTex[layer] = SDL_CreateTexture(r, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, FXL_W, FXL_H);
        if (sFxlTex[layer] == NULL)
            return;
        SDL_SetTextureBlendMode(sFxlTex[layer], SDL_BLENDMODE_BLEND);
#if SDL_VERSION_ATLEAST(2, 0, 12)
        SDL_SetTextureScaleMode(sFxlTex[layer], SDL_ScaleModeNearest);
#endif
    }
    SDL_UpdateTexture(sFxlTex[layer], NULL, sFxl[layer], FXL_W * 4);
    SDL_RenderCopy(r, sFxlTex[layer], NULL, NULL);
}

static void FxDiscFill(int cx, int cy, int rad, Uint32 c, int lvl)
{
    int x, y;
    float rr = (rad + 0.5f) * (rad + 0.5f);
    for (y = -rad; y <= rad; y++)
        for (x = -rad; x <= rad; x++)
            if ((float)(x * x + y * y) <= rr && FxDith(cx + x, cy + y, lvl))
                FxPx(cx + x, cy + y, c);
}

// round blob with a lit top-left, a shaded bottom-right rim and a small specular dot
static void FxBlob(int cx, int cy, int rad, Uint32 base, Uint32 hi, Uint32 lo, int lvl)
{
    int x, y;
    float rr = (rad + 0.5f) * (rad + 0.5f);
    for (y = -rad; y <= rad; y++)
        for (x = -rad; x <= rad; x++) {
            float d2 = (float)(x * x + y * y);
            Uint32 c;
            if (d2 > rr)
                continue;
            if (!FxDith(cx + x, cy + y, lvl))
                continue;
            c = base;
            if (rad >= 3 && (x + y) * 10 > (int)(rad * 7.0f))
                c = lo;
            {
                float hx = x + rad * 0.35f, hy = y + rad * 0.35f;
                if (rad >= 2 && hx * hx + hy * hy < rad * rad * 0.22f)
                    c = hi;
            }
            FxPx(cx + x, cy + y, c);
        }
}

// ---- beams ----
// distance bands from the centre line outwards: white core, pale, orange, bright red, red. mode 0 is the dashed
// warning line, 1 the energy beam, 2 the crackling electric column.
static void DrawExeBeam(int slot)
{
    float x0 = sExeBeam[slot].x0, y0 = sExeBeam[slot].y0, x1 = sExeBeam[slot].x1, y1 = sExeBeam[slot].y1;
    float dx = x1 - x0, dy = y1 - y0, len = sqrtf(dx * dx + dy * dy), ux, uy;
    int w = sExeBeam[slot].w, mode = sExeBeam[slot].mode, t = sExeBeam[slot].t;
    int bx0, bx1, by0, by1, x, y;
    float R;
    if (len < 1.0f)
        return;
    ux = dx / len;
    uy = dy / len;
    if (mode == 0) {
        // warning line: crawling dashes, 3 px thick (5 for the wide ones), blinking between two tones
        float half = 2.0f + (w > 4 ? 1.0f : 0.0f);
        int on = (t >> 2) & 1;
        bx0 = (int)(fminf(x0, x1) - half - 2);
        bx1 = (int)(fmaxf(x0, x1) + half + 2);
        by0 = (int)(fminf(y0, y1) - half - 2);
        by1 = (int)(fmaxf(y0, y1) + half + 2);
        if (bx0 < 0) bx0 = 0;
        if (by0 < 0) by0 = 0;
        if (bx1 >= FXL_W) bx1 = FXL_W - 1;
        if (by1 >= FXL_H) by1 = FXL_H - 1;
        for (y = by0; y <= by1; y++)
            for (x = bx0; x <= bx1; x++) {
                float px = x + 0.5f - x0, py = y + 0.5f - y0;
                float s = px * ux + py * uy, d = fabsf(-px * uy + py * ux);
                int ph;
                Uint32 c;
                if (s < 0 || s > len || d > half)
                    continue;
                ph = ((int)(s) + t * 2) % 12;
                if (ph >= 8)
                    continue; // gap
                if (d > half - 1.0f || ph == 0 || ph == 7)
                    c = on ? FXC_R2 : FXC_R1;
                else
                    c = on ? FXC_P : FXC_O;
                FxPx(x, y, c);
            }
        return;
    }
    R = w * 1.25f + 1.5f;
    R *= 1.0f + 0.08f * (float)(((t >> 1) % 3) - 1);
    {
        float ext = R * 1.4f + 3.0f;
        bx0 = (int)(fminf(x0, x1) - ext);
        bx1 = (int)(fmaxf(x0, x1) + ext);
        by0 = (int)(fminf(y0, y1) - ext);
        by1 = (int)(fmaxf(y0, y1) + ext);
    }
    if (bx0 < 0) bx0 = 0;
    if (by0 < 0) by0 = 0;
    if (bx1 >= FXL_W) bx1 = FXL_W - 1;
    if (by1 >= FXL_H) by1 = FXL_H - 1;
    for (y = by0; y <= by1; y++)
        for (x = bx0; x <= bx1; x++) {
            float px = x + 0.5f - x0, py = y + 0.5f - y0;
            float s = px * ux + py * uy, d = -px * uy + py * ux, nd;
            static const float bound[5] = { 0.20f, 0.36f, 0.56f, 0.78f, 1.0f };
            static const Uint32 col[5] = { FXC_W, FXC_P, FXC_O, FXC_R2, FXC_R1 };
            int band;
            if (s < 0)
                nd = sqrtf(px * px + py * py) / R;
            else if (s > len)
                nd = sqrtf((px - dx) * (px - dx) + (py - dy) * (py - dy)) / ((mode == 1) ? R * 1.35f : R);
            else
                nd = fabsf(d) / R;
            if (mode == 2 && s >= 0 && s <= len && nd < 0.62f) {
                // electric: the hot core zigzags inside a steady glow, in 6 px steps
                int seg = (int)(s / 6.0f);
                int j = (int)(ExeHash((unsigned)(seg + 100), (unsigned)(t >> 1)) % 3u) - 1;
                nd = fabsf(d - j * (R * 0.16f + 0.5f)) / R;
                if (nd > 0.5f)
                    nd = 0.5f + (nd - 0.5f) * 0.5f;
            }
            if (s >= 0 && s <= len) {
                // energy pulses sliding along the beam: short stretches where the bands swell
                float ph = fmodf(s * 0.09f - t * 0.22f, 1.0f);
                if (ph < 0)
                    ph += 1.0f;
                if (ph < 0.22f)
                    nd *= 0.82f;
            }
            if (nd >= 1.0f)
                continue;
            for (band = 0; band < 4 && nd >= bound[band]; band++)
                ;
            FxPx(x, y, col[band]);
            if (mode == 2 && band == 4 && (ExeHash((unsigned)x, (unsigned)(y * 7 + t)) % 61u) == 0)
                FxPx(x + 2, y, FXC_Y);
        }
}

// ---- warning ring ----
static void DrawExeRing(int slot)
{
    int rad = sExeRing[slot].rad, t = sExeRing[slot].t, cx = sExeRing[slot].x, cy = sExeRing[slot].y;
    int x, y, on = (t >> 2) & 1;
    float spin = t * 0.07f;
    for (y = -rad - 3; y <= rad + 3; y++)
        for (x = -rad - 3; x <= rad + 3; x++) {
            float d = sqrtf((float)(x * x + y * y)), a;
            int seg;
            Uint32 c;
            if (d < rad - 2.0f || d > rad + 2.0f)
                continue;
            a = atan2f((float)y, (float)x) + spin;
            seg = (int)floorf(a * (10.0f / 6.2831853f)) & 1;
            // 10 alternating arcs rotating slowly: lit arcs get a light inner row
            if (seg)
                c = (d < rad - 0.6f) ? (on ? FXC_P : FXC_Y) : (on ? FXC_O : FXC_RO);
            else
                c = (d < rad - 0.6f) ? FXC_R2 : FXC_R1;
            FxPx(cx + x, cy + y, c);
        }
}

// ---- blood ----
static const char *const kDropArt[12] = {
    "...2...", "...2...", "..222..", "..232..", ".22322.", ".22332.", "2223332", "2243332", "2243322", "2233221", ".22221.", "..111..",
};

static void DrawExeDrop(int slot)
{
    int x = sExeDrop[slot].x, y = sExeDrop[slot].y, sc = sExeDrop[slot].sc, row, col, k;
    static const Uint32 dc[5] = { 0, FXC_R0, FXC_R1, FXC_R2, FXC_PK };
    if (sc < 1)
        sc = 1;
    if (sExeDrop[slot].kind == 1) {
        int p = sc; // splash: 0..100 progress
        int lvl = 16 - (p > 55 ? (p - 55) * 16 / 40 : 0);
        int pw = 7 + p / 10, ph, ix, iy;
        // puddle: a flat oval that spreads and dries up
        ph = p < 40 ? 2 : 1;
        for (iy = -ph; iy <= ph; iy++)
            for (ix = -pw; ix <= pw; ix++) {
                float e = (float)(ix * ix) / (float)(pw * pw) + (float)(iy * iy) / (float)((ph + 0.5f) * (ph + 0.5f));
                if (e > 1.0f || !FxDith(x + ix, y + iy, lvl))
                    continue;
                FxPx(x + ix, y + iy - 1, (iy < 0) ? FXC_R2 : ((iy == 0 && ix < -pw / 3) ? FXC_PK : FXC_R1));
            }
        // droplets thrown out in an arc
        for (k = 0; k < 6; k++) {
            float dir = (k & 1) ? 1.0f : -1.0f, sp = 0.5f + (k >> 1) * 0.35f;
            float fx = x + dir * (3.0f + p * 0.16f * sp * 2.2f);
            float fy = y - 2.0f - (14.0f + (k >> 1) * 6.0f) * sinf(p * 0.0314159f * sp) * sp;
            int rr = p < 60 ? 1 : 0;
            if (p > 90 || fy > y)
                continue;
            if (rr)
                FxBlob((int)(fx + 0.5f), (int)(fy + 0.5f), 1, FXC_R2, FXC_PK, FXC_R1, 16);
            else {
                FxPx((int)(fx + 0.5f), (int)(fy + 0.5f), FXC_R2);
                FxPx((int)(fx + 0.5f) + 1, (int)(fy + 0.5f), FXC_R1);
                FxPx((int)(fx + 0.5f), (int)(fy + 0.5f) - 1, FXC_PK);
                FxPx((int)(fx + 0.5f) + 1, (int)(fy + 0.5f) - 1, FXC_R2);
            }
        }
        return;
    }
    // falling drop, with a stretched trail above it fading out by dithering
    for (k = 1; k <= 3; k++) {
        int ty = y - 12 * sc - k * 3 * sc;
        if (FxDith(x, ty, 16 - k * 4) || k == 1) {
            int yy;
            for (yy = 0; yy < 2 * sc; yy++) {
                FxPx(x, ty + yy, k == 1 ? FXC_R1 : FXC_R0);
                if (sc > 1)
                    FxPx(x - 1, ty + yy, k == 1 ? FXC_R1 : FXC_R0);
            }
        }
    }
    for (row = 0; row < 12; row++)
        for (col = 0; col < 7; col++) {
            char ch = kDropArt[row][col];
            int px, py;
            if (ch == '.')
                continue;
            for (py = 0; py < sc; py++)
                for (px = 0; px < sc; px++)
                    FxPx(x + (col - 3) * sc + px, y + (row - 11) * sc + py, dc[ch - '0']);
        }
}

// ---- explosion ----
// a white flash star, a fireball and a ring of puffs that cool from white-yellow through orange and red down to smoke,
// plus a few flying embers; it dissolves with dithering at the end
static void DrawExeBoom(int slot, int x, int y, int prog, int size)
{
    static const Uint32 ramp[5][3] = {
        { FXC_W, FXC_P, FXC_Y },      // base, hi, lo   (0: white hot)
        { FXC_Y, FXC_P, FXC_O },      // 1: yellow
        { FXC_O, FXC_Y, FXC_R2 },     // 2: orange
        { FXC_R2, FXC_PK, FXC_R0 },   // 3: red
        { FXC_S1, FXC_S2, FXC_S0 }    // 4: smoke
    };
    int i, stage, st2, lvl;
    float e;
    if (prog < 0 || prog > 100)
        return;
    e = 1.0f - (1.0f - prog / 100.0f) * (1.0f - prog / 100.0f); // ease-out
    stage = prog * 5 / 100;
    if (stage > 4) stage = 4;
    lvl = prog > 62 ? 16 - (prog - 62) * 16 / 38 : 16;
    // flash star
    if (prog < 16) {
        int L = (int)(size * (0.9f + prog * 0.03f)), k;
        for (k = -L; k <= L; k++) {
            int th = (abs(k) < L / 3) ? 1 : 0;
            int tt;
            for (tt = -th; tt <= th; tt++) {
                FxPx(x + k, y + tt, FXC_W);
                FxPx(x + tt, y + k, FXC_W);
            }
        }
    }
    // shock ring
    if (prog < 45) {
        int rr = (int)(size * (0.3f + prog * 0.035f)), a2;
        for (a2 = 0; a2 < 360; a2++) {
            float an = a2 * 0.0174533f;
            FxPx(x + (int)lroundf(cosf(an) * rr), y + (int)lroundf(sinf(an) * rr * 0.85f), prog < 25 ? FXC_P : FXC_Y);
        }
    }
    // puffs flying outwards, each with its own dark rim
    for (i = 0; i < 8; i++) {
        unsigned h = ExeHash((unsigned)slot * 13u + 5u, (unsigned)i);
        float ang = i * 0.7853982f + (h & 15) * 0.02f;
        float dist = size * (0.3f + (0.5f + (h >> 8 & 3) * 0.05f) * e);
        int rr = (int)(size * 0.2f * (1.0f - prog / 140.0f)) + 2, px2, py2;
        st2 = stage + ((i & 1) ? 1 : 0);
        if (st2 > 4) st2 = 4;
        px2 = x + (int)(cosf(ang) * dist);
        py2 = y + (int)(sinf(ang) * dist * 0.85f);
        FxDiscFill(px2, py2, rr + 1, st2 >= 4 ? FXC_S0 : FXC_R0, lvl);
        FxBlob(px2, py2, rr, ramp[st2][0], ramp[st2][1], ramp[st2][2], lvl);
    }
    // fireball
    {
        int rr = (int)(size * (0.30f + 0.34f * sinf(prog * 0.0314159f * 0.9f)));
        if (rr > 1) {
            FxDiscFill(x, y, rr + 1, stage >= 4 ? FXC_S0 : FXC_R0, lvl);
            FxBlob(x, y, rr, ramp[stage][0], ramp[stage][1], ramp[stage][2], lvl);
        }
        if (stage < 3 && rr > 5)
            FxBlob(x - rr / 5, y - rr / 5, rr / 2, ramp[stage > 0 ? stage - 1 : 0][0], ramp[0][0], ramp[stage][0], lvl);
    }
    // embers
    for (i = 0; i < 8; i++) {
        unsigned h = ExeHash((unsigned)slot * 7u + 3u, (unsigned)i + 40u);
        float ang = (h & 63) * 0.098f, sp = 0.7f + (h >> 6 & 7) * 0.12f;
        int ex = x + (int)(cosf(ang) * size * 0.9f * sp * e), ey = y + (int)(sinf(ang) * size * 0.9f * sp * e + prog * prog * 0.004f);
        if (prog > 85)
            continue;
        FxPx(ex, ey, FXC_Y);
        FxPx(ex + 1, ey, FXC_O);
        FxPx(ex, ey + 1, FXC_R2);
        FxPx(ex + 1, ey + 1, FXC_R2);
    }
}

static void DrawExeSprite(SDL_Renderer *r)
{
    int i, any;
    DrawExeLoadName(r);
    // layer 0: beams and warning rings (behind the boss)
    any = 0;
    FxBegin(0);
    for (i = 0; i < EXE_BEAMS; i++) {
        if (!sExeBeam[i].used)
            continue;
        if ((Uint32)(SDL_GetTicks() - sExeBeam[i].stamp) > 60)
            sExeBeam[i].used = false;
        else {
            DrawExeBeam(i);
            any = 1;
        }
    }
    for (i = 0; i < EXE_RINGS; i++) {
        if (!sExeRing[i].used)
            continue;
        if ((Uint32)(SDL_GetTicks() - sExeRing[i].stamp) > 60)
            sExeRing[i].used = false;
        else {
            DrawExeRing(i);
            any = 1;
        }
    }
    if (any) {
        FxOutline();
        FxFlush(r, 0);
    }
    if (sExeSpr.used) {
        if ((Uint32)(SDL_GetTicks() - sExeSpr.stamp) > 60)
            sExeSpr.used = false;
        else
            DrawExeTex(r, sExeSpr.frame, sExeSpr.x, sExeSpr.y, sExeSpr.flip, sExeSpr.alpha, 0);
    }
    for (i = 0; i < EXE_GHOSTS; i++) {
        if (!sExeGhost[i].used)
            continue;
        if ((Uint32)(SDL_GetTicks() - sExeGhost[i].stamp) > 60) {
            sExeGhost[i].used = false;
            continue;
        }
        DrawExeTex(r, sExeGhost[i].frame, sExeGhost[i].x, sExeGhost[i].y, sExeGhost[i].flip, sExeGhost[i].alpha, sExeGhost[i].red);
    }
    // layer 1: blood and explosions (in front)
    any = 0;
    FxBegin(1);
    for (i = 0; i < EXE_DROPS; i++) {
        if (!sExeDrop[i].used)
            continue;
        if ((Uint32)(SDL_GetTicks() - sExeDrop[i].stamp) > 60)
            sExeDrop[i].used = false;
        else {
            DrawExeDrop(i);
            any = 1;
        }
    }
    for (i = 0; i < EXE_BOOMS; i++) {
        if (!sExeBoom[i].used)
            continue;
        if ((Uint32)(SDL_GetTicks() - sExeBoom[i].stamp) > 60) {
            sExeBoom[i].used = false;
            continue;
        }
        DrawExeBoom(i, sExeBoom[i].x, sExeBoom[i].y, sExeBoom[i].prog, sExeBoom[i].size);
        any = 1;
    }
    if (any) {
        FxOutline();
        FxFlush(r, 1);
    }
}

// ---- generic in-stage effects (SONIC.EXE): small coloured rectangles and a full-screen tint, in game-screen coordinates ----
#define FX_SLOTS 160
static struct {
    short x, y, w, h;
    Uint8 r, g, b, a;
    Uint8 kind, rad; // kind: 0 = plain rectangle, 1 = rounded gradient plate, 2 = arrow pointing right
    Uint8 r2, g2, b2; // plate: bottom colour of the gradient
    Uint8 br, bg, bb; // plate: border colour
    Uint32 stamp;
    bool used;
} sFx[FX_SLOTS];
static struct {
    Uint8 r, g, b, a;
    Uint32 stamp;
    bool used;
} sFxTint;

void Port_FxRect(int slot, int x, int y, int w, int h, int r, int g, int b, int a)
{
    if (slot < 0 || slot >= FX_SLOTS)
        return;
    sFx[slot].x = (short)x;
    sFx[slot].y = (short)y;
    sFx[slot].w = (short)w;
    sFx[slot].h = (short)h;
    sFx[slot].r = (Uint8)r;
    sFx[slot].g = (Uint8)g;
    sFx[slot].b = (Uint8)b;
    sFx[slot].a = (Uint8)a;
    sFx[slot].kind = 0;
    sFx[slot].stamp = SDL_GetTicks();
    sFx[slot].used = true;
}

// Rounded plate: gradient from (r1,g1,b1) at the top to (r2,g2,b2) at the bottom, a border, a soft shadow and a gloss line.
void Port_FxPlate(int slot, int x, int y, int w, int h, int rad, const int *top, const int *bottom, const int *border, int a)
{
    Port_FxRect(slot, x, y, w, h, top[0], top[1], top[2], a);
    sFx[slot].kind = 1;
    sFx[slot].rad = (Uint8)rad;
    sFx[slot].r2 = (Uint8)bottom[0];
    sFx[slot].g2 = (Uint8)bottom[1];
    sFx[slot].b2 = (Uint8)bottom[2];
    sFx[slot].br = (Uint8)border[0];
    sFx[slot].bg = (Uint8)border[1];
    sFx[slot].bb = (Uint8)border[2];
}

// Flat pixel-art plate in the game's own style: 2 px border, notched corners, flat fill.
// clip != 0: the part left of the yellow diagonal of the VS screen is hidden (plates slide in from behind it).
void Port_FxPixPlate(int slot, int x, int y, int w, int h, const int *fill, const int *border, int a, int clip)
{
    Port_FxRect(slot, x, y, w, h, fill[0], fill[1], fill[2], a);
    sFx[slot].kind = 3;
    sFx[slot].rad = (Uint8)(clip != 0);
    sFx[slot].br = (Uint8)border[0];
    sFx[slot].bg = (Uint8)border[1];
    sFx[slot].bb = (Uint8)border[2];
}

// Small arrow pointing right with a dark outline, h pixels tall
void Port_FxArrow(int slot, int x, int y, int h, int r, int g, int b, int a)
{
    Port_FxRect(slot, x, y, h, h, r, g, b, a);
    sFx[slot].kind = 2;
}

void Port_FxTint(int r, int g, int b, int a)
{
    sFxTint.r = (Uint8)r;
    sFxTint.g = (Uint8)g;
    sFxTint.b = (Uint8)b;
    sFxTint.a = (Uint8)a;
    sFxTint.stamp = SDL_GetTicks();
    sFxTint.used = true;
}

static void DrawFx(SDL_Renderer *r)
{
    float k = 1.0f, ox = 0.0f; // the stage always uses the full 426x240 view
    int i;
    Uint32 now = SDL_GetTicks();
    SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
    if (sFxTint.used) {
        if (now - sFxTint.stamp > 60) {
            sFxTint.used = false;
        } else {
            SDL_Rect all = { 0, 0, DISPLAY_WIDTH, DISPLAY_HEIGHT };
            SDL_SetRenderDrawColor(r, sFxTint.r, sFxTint.g, sFxTint.b, sFxTint.a);
            SDL_RenderFillRect(r, &all);
        }
    }
    for (i = 0; i < FX_SLOTS; i++) {
        SDL_FRect rc;
        if (!sFx[i].used)
            continue;
        if (now - sFx[i].stamp > 60) {
            sFx[i].used = false;
            continue;
        }
        if (sFx[i].kind == 1) {
            int x = sFx[i].x, y = sFx[i].y, w = sFx[i].w, h = sFx[i].h, rad = sFx[i].rad, a = sFx[i].a, yy;
            Uint8 sh[3] = { 0, 0, 0 }, bd[3] = { sFx[i].br, sFx[i].bg, sFx[i].bb };
            RoundRect(r, x + 1, y + 3, w, h, rad, sh, NULL, 0, (Uint8)(a * 85 / 255));
            RoundRect(r, x, y, w, h, rad, bd, NULL, 0, (Uint8)a);
            for (yy = 0; yy < h - 4; yy++) {
                Uint8 c[3];
                int rr = rad - 2 > 0 ? rad - 2 : 0, ib = h - 4, inset = 0;
                int edge = yy < rr ? yy : (yy >= ib - rr ? ib - 1 - yy : rr);
                if (edge < rr) {
                    float d = (float)rr - (float)edge - 0.5f;
                    inset = rr - (int)(sqrtf((float)(rr * rr) - d * d) + 0.5f);
                }
                c[0] = (Uint8)(sFx[i].r + (sFx[i].r2 - sFx[i].r) * yy / (ib > 1 ? ib - 1 : 1));
                c[1] = (Uint8)(sFx[i].g + (sFx[i].g2 - sFx[i].g) * yy / (ib > 1 ? ib - 1 : 1));
                c[2] = (Uint8)(sFx[i].b + (sFx[i].b2 - sFx[i].b) * yy / (ib > 1 ? ib - 1 : 1));
                FillRect(r, x + 2 + inset, y + 2 + yy, w - 4 - 2 * inset, 1, c[0], c[1], c[2], (Uint8)a);
            }
            FillRect(r, x + rad + 1, y + 3, w - 2 * rad - 2, 1, 255, 255, 255, (Uint8)(a * 80 / 255));
            continue;
        }
        if (sFx[i].kind == 3) {
            int x = sFx[i].x, y = sFx[i].y, w = sFx[i].w, h = sFx[i].h, a = sFx[i].a, yy;
            for (yy = 0; yy < h; yy++) {
                int cap = (yy < 2 || yy >= h - 2), inset = (yy == 0 || yy == h - 1) ? 2 : ((yy == 1 || yy == h - 2) ? 1 : 0);
                int x0 = x + inset, x1 = x + w - inset, minx = 0;
                if (sFx[i].rad) {
                    minx = (int)((y + yy) * 41 / 100) + 2; // right edge of the yellow diagonal
                    if (minx < 0)
                        minx = 0;
                }
                if (x0 < minx)
                    x0 = minx;
                if (x1 <= x0)
                    continue;
                if (cap) {
                    FillRect(r, x0, y + yy, x1 - x0, 1, sFx[i].br, sFx[i].bg, sFx[i].bb, (Uint8)a);
                } else {
                    int lb = x0, rb = x1 - 2, fl = x + 2;
                    if (fl < minx)
                        fl = minx;
                    if (x0 < x + 2)
                        FillRect(r, x0, y + yy, (x + 2 > x1 ? x1 : x + 2) - x0, 1, sFx[i].br, sFx[i].bg, sFx[i].bb, (Uint8)a);
                    if (rb > fl)
                        FillRect(r, fl, y + yy, rb - fl, 1, sFx[i].r, sFx[i].g, sFx[i].b, (Uint8)a);
                    if (rb < x1 && x1 > minx)
                        FillRect(r, rb > minx ? rb : minx, y + yy, x1 - (rb > minx ? rb : minx), 1, sFx[i].br, sFx[i].bg, sFx[i].bb, (Uint8)a);
                    (void)lb;
                }
            }
            continue;
        }
        if (sFx[i].kind == 2) {
            Uint8 col[3] = { sFx[i].r, sFx[i].g, sFx[i].b };
            DrawArrow(r, sFx[i].x, sFx[i].y, 1, sFx[i].h, col);
            continue;
        }
        rc.x = ox + sFx[i].x * k;
        rc.y = sFx[i].y * k;
        rc.w = sFx[i].w * k;
        rc.h = sFx[i].h * k;
        SDL_SetRenderDrawColor(r, sFx[i].r, sFx[i].g, sFx[i].b, sFx[i].a);
        SDL_RenderFillRectF(r, &rc);
    }
}

void Port_DrawUI(SDL_Renderer *r)
{
    SDL_RenderSetIntegerScale(r, IntegerScaleNow() ? SDL_TRUE : SDL_FALSE);
    SDL_RenderSetLogicalSize(r, DISPLAY_WIDTH, DISPLAY_HEIGHT);

    if (sRowActive) {
        float k = 1.0f;
        int ox = 0;
        if (NativeScreen()) {
            k = 1.5f; // 240x160 image shown at 1.5x, centered in 426x240
            ox = (DISPLAY_WIDTH - 360) / 2;
        }
        {
            // match the game's own rows: 200x12 bars, 15 px apart, flat dark lettering
            int bx = ox + (int)((sRowSel ? 32 : 40) * k);
            int by = (int)((sRowY + 2) * k);
            int bw = (int)(200 * k), bh = (int)(12 * k);
            int tx = bx + (int)(9 * k);
            int c1 = (int)k > 0 ? (int)k : 1;
            if (sRowSel) {
                FillRect(r, bx, by, bw, bh, 255, 205, 0, 255);
            } else {
                FillRect(r, bx + c1, by, bw - c1, bh, 49, 131, 164, 255);
                FillRect(r, bx, by + c1, c1, bh - 2 * c1, 49, 131, 164, 255);
            }
            {
                SDL_Texture *lt = GetLabelTexture(r, sRowSel ? 1 : 0);
                if (lt != NULL) {
                    SDL_Rect dst = { tx, by + (int)(1 * k), (int)(LABEL_MAXW * k), (int)(LABEL_H * k) };
                    SDL_RenderCopy(r, lt, NULL, &dst);
                }
            }
        }
        if ((Uint32)(SDL_GetTicks() - sRowStamp) > 60)
            sRowActive = false;
    }

    DrawBossRushDeco(r);
    DrawMenuImages(r);
    DrawBossRushPlates(r);
    DrawThreat(r);
    DrawChancesHud(r);
    DrawExeSprite(r);
    DrawFx(r);
    DrawMenuTexts(r);
    SDL_RenderSetClipRect(r, NULL);
    DrawResult(r);
    DrawTapes(r);
    DrawMenuFade(r);
    DrawOptionsBars(r);
    DrawBoostHud(r);
    {
        static Uint32 sLastInfo = 0;
        Uint32 nowi = SDL_GetTicks();
        float dti = (sLastInfo == 0) ? 0.016f : (float)(nowi - sLastInfo) / 1000.0f;
        sLastInfo = nowi;
        if (dti > 0.05f)
            dti = 0.05f;
        DrawCharInfo(r, dti);
        DrawShadowSelect(r);
        DrawShadowName(r);
#if (GAME == GAME_SA2)
        DrawAnimView(r);
        DrawShadowCourse(r);
        DrawShadowRecords(r);
        DrawShadowBody(r);
#endif
    }

    if (gPortOptions.showFps) {
        char text[24];
        snprintf(text, sizeof(text), "%d FPS", sFps);
        DrawText(r, DISPLAY_WIDTH - TextWidth(text) - 6, 4, text, 255, 255, 255);
    }

    {
        static Uint32 sLastUi = 0;
        Uint32 now = SDL_GetTicks();
        float dt = (sLastUi == 0) ? 0.016f : (float)(now - sLastUi) / 1000.0f;
        sLastUi = now;
        if (dt > 0.05f)
            dt = 0.05f;
        if (sMenuOpen && sEmbedded)
            sOpenT = 1.0f;
        else if (sMenuOpen)
            sOpenT = Approach(sOpenT, 1.0f, dt / 0.26f);
        else
            sOpenT = Approach(sOpenT, 0.0f, dt / 0.16f);
        if (sMenuOpen && sEmbedded) {
            // drawn into the game picture (Port_OptionsCompose)
        } else if (sOpenT > 0.0f) {
            DrawMenu(r, dt);
            if (sMenuOpen && !gPortOptions.vsync)
                SDL_Delay(4);
        }
        // the game logic runs at 60 Hz but this can draw much faster (vsync off): keep the strip for a few frames
        if (sTabsActive && (Uint32)(SDL_GetTicks() - sTabsStamp) > 60)
            sTabsActive = false;
    }
}

#endif // PORT_HAS_OPTIONS

/* Music / sound effect volume as a Q8 factor, applied per mixer channel. */
int Port_ChannelVolQ8(int isMusic)
{
    int v = isMusic ? gPortOptions.musicVol : gPortOptions.sfxVol;
    if (v > 10)
        v = 10;
    return v * 256 / 10;
}

/* Master volume as a Q8 factor (256 = 100%) for the audio mixer. */
int Port_VolumeQ8(void)
{
    static const int sTable[16] = { 0, 26, 51, 77, 102, 128, 154, 179, 205, 230, 256, 320, 384, 512, 640, 768 };
    int v = gPortOptions.volume;
    if (gPortOptions.muteUnfocused && SDL_GetKeyboardFocus() == NULL)
        return 0;
    return sTable[v > 15 ? 13 : v];
}
