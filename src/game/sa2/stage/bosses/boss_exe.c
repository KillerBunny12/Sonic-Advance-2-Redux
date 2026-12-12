// PC port only. SONIC.EXE: a bloodied, corrupted copy of Sonic fought in the Boss Rush menu easter egg.
// The original Sonic sprite data is never modified: tiles and palette are copied into private buffers on their way to VRAM
// (see gPortExeSprite in sprite.c) and the blood / eyes / tears are drawn by the SDL overlay.
#include "platform/port_options.h"
#include "platform/port_exesheet.h"
#include "core.h"
#include "flags.h"
#include "sprite.h"
#include "task.h"
#include "malloc_vram.h"
#include "trig.h"
#include "lib/m4a/m4a.h"
#include "lib/m4a/m4a_internal.h"

#include "game/shared/stage/collision.h"
#include "game/shared/stage/player.h"
#include "game/shared/stage/camera.h"
#include "game/shared/stage/terrain_collision.h"
#include "game/sa2/stage/bosses/boss_exe.h"
#include "game/sa2/stage/bosses/common.h"
#include "game/sa2/ui/boss_rush_run.h"
#include "game/globals.h"
#include "game/sa2/stage/player_callbacks.h"

#include "constants/sa2/animations.h"
#include "constants/sa2/char_states.h"
#include "constants/sa2/songs.h"
#include "constants/sa2/characters.h"

bool8 gBossRushExe = FALSE;

extern Sprite *gPortExeSprite;
int Port_ExeMusicStart(void);
void Port_ExeMusicStop(void);
void Port_ExeMusicDuck(int target256);
extern int gPortExeNight, gPortExeNightLive;
void Port_ExeMusicTick(void);


#define EXE_PAL 12

// ---------------------------------------------------------------------------------------------------------------------
// recolouring (applies only to the copy that goes to VRAM)
// ---------------------------------------------------------------------------------------------------------------------
static u16 sOrigPal[16];
static u8 sPalKnown;
static u8 sKind[16]; // 0 = other, 1 = pale (skin / gloves / eyes), 2 = blue body, 3 = red
static u8 sBlood = 15;
static u8 sTileBuf[64 * 32 * 2];

static void Rgb(u16 c, int *r, int *g, int *b)
{
    *r = c & 31;
    *g = (c >> 5) & 31;
    *b = (c >> 10) & 31;
}

static u16 Pack(int r, int g, int b)
{
    if (r < 0)
        r = 0;
    if (g < 0)
        g = 0;
    if (b < 0)
        b = 0;
    if (r > 31)
        r = 31;
    if (g > 31)
        g = 31;
    if (b > 31)
        b = 31;
    return (u16)(r | (g << 5) | (b << 10));
}

void Port_ExeFilterPalette(u16 *pal, int count)
{
    int i, best = -1, bestScore = 0;
    if (count > 16)
        count = 16;
    for (i = 0; i < count; i++) {
        int r, g, b;
        sOrigPal[i] = pal[i];
        Rgb(pal[i], &r, &g, &b);
        sKind[i] = 0;
        if (i == 0)
            continue;
        if (b > r + 4 && b > g + 1)
            sKind[i] = 2;
        else if (r >= 19 && g >= 17 && b >= 12)
            sKind[i] = 1;
        else if (r > g + 7 && r > b + 7) {
            sKind[i] = 3;
            if (r - g - b > bestScore) {
                bestScore = r - g - b;
                best = i;
            }
        }
    }
    sBlood = (best >= 0) ? (u8)best : 15;
    sPalKnown = 1;
    for (i = 1; i < count; i++) {
        int r, g, b;
        Rgb(sOrigPal[i], &r, &g, &b);
        switch (sKind[i]) {
            case 2: // blue fur -> near black blue
                pal[i] = Pack(r * 40 / 100, g * 38 / 100, b * 52 / 100);
                break;
            case 1: // skin / gloves / eye whites -> sickly grey
                pal[i] = Pack(r * 72 / 100 - 1, g * 70 / 100 - 1, b * 72 / 100 + 1);
                break;
            case 3: // shoes -> dried blood
                pal[i] = Pack(r * 62 / 100, g * 10 / 100, b * 10 / 100);
                break;
            default:
                pal[i] = Pack(r * 70 / 100, g * 68 / 100, b * 70 / 100);
                break;
        }
    }
    if (best >= 0)
        pal[sBlood] = Pack(21, 1, 1);
}

const void *Port_ExeFilterTiles(const void *src, u32 size)
{
    const u8 *in = (const u8 *)src;
    u32 i;
    if (!sPalKnown || size > sizeof(sTileBuf) || size == 0)
        return src;
    for (i = 0; i < size; i++) {
        u8 v = in[i];
        u8 lo = v & 15, hi = v >> 4;
        // deterministic blood speckles on the pale parts and splashes on the fur
        u32 h = (i * 2654435761u) ^ (i >> 3) * 40503u;
        if (lo && (sKind[lo] == 1) && ((h >> 5) & 7) < 3)
            lo = sBlood;
        else if (lo && sKind[lo] == 2 && ((h >> 9) & 31) == 0)
            lo = sBlood;
        h = (i * 2246822519u + 77) ^ (i >> 2) * 3266489917u;
        if (hi && (sKind[hi] == 1) && ((h >> 5) & 7) < 3)
            hi = sBlood;
        else if (hi && sKind[hi] == 2 && ((h >> 9) & 31) == 0)
            hi = sBlood;
        sTileBuf[i] = (u8)(lo | (hi << 4));
    }
    return sTileBuf;
}

// ---------------------------------------------------------------------------------------------------------------------
// the boss
// ---------------------------------------------------------------------------------------------------------------------
enum {
    EXE_INTRO, // free walk: the stage behaves like a normal one until Sonic has run far enough
    EXE_BRAKE, // cutscene: the camera stops and Sonic skids to a halt
    EXE_SPAWN, // cutscene: the world glitches and SONIC.EXE forms out of static and blood
    EXE_TALK,  // cutscene: he speaks
    EXE_IDLE,
    EXE_CHARGE,
    EXE_DASH,
    EXE_VANISH,
    EXE_APPEAR,
    EXE_DYING,
    EXE_PHASE,  // phase change glitch
    EXE_KICK,   // flying kick across the screen
    EXE_WHIRL,  // spinning slash close to the player
    EXE_RAIN,   // blood rain
    EXE_TELE,   // teleport behind the player and kick
    EXE_BALL,   // rolling spin along the floor
    EXE_STATIC, // curtains of static
    EXE_TIRED,  // resting after two attacks: the only moment he can be hurt
    EXE_STAGGER, // knocked back after a hit
    EXE_CLONE,  // phase 2: three copies, only one is real
};

#define NUM_DROPS 24

typedef struct {
    s32 x, y;       // world pixels, Q8 (x is derived from sx every frame)
    s32 sx;         // x on the screen, Q8: the boss stages scroll by themselves, so he lives in screen space
    s32 vx, vy;     // Q8 per frame
    s32 hov;        // Q8 height above the floor (he flies)
    s32 hovT;       // hover target while dying
    s32 dvx, dvy;   // dive velocity, Q8 per frame
    s16 groundY;    // world y of the floor (sprite origin)
    s16 homeX;
    u8 state;
    u8 health;
    u8 dir;         // 1 = faces right
    u8 shown;
    u16 timer;
    u16 invuln;
    u16 age;
    u8 dashes;
    u8 hurtFlash;
    u8 atk, lastAtk, combo, phase2, alpha, atkCount, clank;
    u16 tiredMax;
    u8 dodged, atkTot, hitYou, crash, shake, calm, real;
    s16 cp[3], cd[3];
    s16 lx, ly;      // locked attack target (screen coords)
    s16 jx;
    s16 tx;          // teleport / kick target
    s16 ky;          // kick height
    s8 bounces;
    struct { s16 x, y, w, h; s8 vy; u8 warn, life, splash; } hz[8];
    struct { s16 x, y; u8 age, dur, size, on; } boom[8];
    s32 startX;      // player world x when the level began
    s32 lockX;       // camera x frozen for the cutscene and the fight
    s16 spawnX;      // screen x where he forms
    s16 dropX[NUM_DROPS], dropY[NUM_DROPS], dropV[NUM_DROPS];
    u8 dropLife[NUM_DROPS];
    Sprite spr;
} SonicExe;

static u32 Rnd(void)
{
    gPseudoRandom = gPseudoRandom * 1103515245u + 12345u;
    return (gPseudoRandom >> 8) & 0xFFFF;
}

static void SetAnim(SonicExe *b, u16 anim, u8 variant)
{
    Sprite *s = &b->spr;
    s->graphics.anim = SA2_ANIM_CHAR(anim, CHARACTER_SONIC);
    s->variant = variant;
    s->prevVariant = -1;
}

static void TaskDestructor_SonicExe(Task *t)
{
    SonicExe *b = TASK_DATA(t);
    gPortExeSprite = NULL;
    gPortExeNight = 0;
    gFlags |= FLAGS_UPDATE_BACKGROUND_PALETTES;
    Port_ExeMusicStop();
    VramFree(b->spr.graphics.dest);
}

static void SpawnBlood(SonicExe *b, int n)
{
    int i, made = 0;
    for (i = 0; i < NUM_DROPS && made < n; i++) {
        if (b->dropLife[i])
            continue;
        b->dropX[i] = (s16)(I(b->x) + (int)(Rnd() % 17) - 8);
        b->dropY[i] = (s16)(b->groundY - 14 + (int)(Rnd() % 20));
        b->dropV[i] = -(s16)(Rnd() % 300);
        b->dropLife[i] = 1;
        made++;
    }
}

static void SetPlayerFree(bool32 free)
{
    if (free)
        gPlayer.moveState &= ~MOVESTATE_IGNORE_INPUT;
    else
        gPlayer.moveState |= MOVESTATE_IGNORE_INPUT;
}

static int ScreenW(void) { return DISPLAY_WIDTH; }
static int ArenaLeft(void) { return 26; }
static int ArenaRight(void) { return ScreenW() - 26; }

static int sForceAtk = -1;
static int sForceHit = 0;
#define DIVE_T(b) ((b)->phase2 ? 22 : 30)
#define CHARGE_W(b) ((b)->phase2 ? 36 : 48)
#define KICK_W(b) ((b)->phase2 ? 32 : 40)
#define WHIRL_W(b) ((b)->phase2 ? 30 : 38)
#define TELE_W(b) ((b)->phase2 ? 32 : 40)
#define BALL_W(b) ((b)->phase2 ? 22 : 28)

static int PlayerScreenX(void) { return I(gPlayer.qWorldX) - gCamera.x; }

static void FaceToPlayer(SonicExe *b)
{
    b->dir = (PlayerScreenX() >= I(b->sx)) ? 1 : 0;
}

static void PlaceNearPlayer(SonicExe *b)
{
    int px = PlayerScreenX();
    int side = (Rnd() & 1) ? 1 : -1;
    int x = px + side * (70 + (int)(Rnd() % 40));
    if (x < ArenaLeft() || x > ArenaRight())
        x = px - side * 80;
    if (x < ArenaLeft())
        x = ArenaLeft();
    if (x > ArenaRight())
        x = ArenaRight();
    b->sx = Q(x);
}

// keeps his feet on the road: the probe returns how far the point is inside (<= 0) or above (> 0) the ground
static void FollowGround(SonicExe *b, int iterations)
{
    int i;
    for (i = 0; i < iterations; i++) {
        s32 r = SA2_LABEL(sub_801F100)(b->groundY + 14, I(b->x), 1, 8, SA2_LABEL(sub_801EC3C));
        if (r == 0)
            break;
        if (r > 4)
            r = 4;
        if (r < -4)
            r = -4;
        b->groundY += (s16)r;
    }
}

// frame helpers: loop n frames of an animation, `every` game frames per picture
// glitching in flight: static frames mixed with the flying cycle (never the standing pose)
static int GlitchFrame(int n)
{
    if (n < 0)
        n = -n;
    switch (n % 4) {
        case 0: return PORT_EXE_GLITCH1;
        case 1: return PORT_EXE_FLYA0 + (n / 4) % 6;
        case 2: return PORT_EXE_GLITCH2;
        default: return PORT_EXE_ARMS;
    }
}

#define ANIM(first, n, every) ((first) + (int)((b->age / (every)) % (n)))

static int PickFrame(SonicExe *b)
{
    int t = b->timer;
    switch (b->state) {
        case EXE_IDLE:
            return ANIM(PORT_EXE_FLYA0, 6, 5); // flying cycle
        case EXE_CHARGE:
            return t < 14 ? PORT_EXE_ARMS : ANIM(PORT_EXE_PREP0, 2, 4); // raises his arms, then braces for the dive
        case EXE_DASH:
            return t <= DIVE_T(b) ? ANIM(PORT_EXE_DIVE0, 3, 2) : ANIM(PORT_EXE_FLYA0, 6, 3);
        case EXE_SPAWN:
            if (t >= 214)
                return PORT_EXE_IDLE1;
            return PORT_EXE_GLITCH0 + ((t / 2) % 3);
        case EXE_TALK:
            // eyes closed while he speaks, eyes open on the last line
            return (t / 110 >= 3) ? PORT_EXE_IDLE0 : PORT_EXE_IDLE1;
        case EXE_VANISH:
            if (t < 8 && b->hurtFlash)
                return PORT_EXE_HIT;
            return GlitchFrame(t / 2);
        case EXE_APPEAR:
            return t < 10 ? GlitchFrame(t) : ANIM(PORT_EXE_FLYA0, 6, 5);
        case EXE_DYING:
            if (t < 40)
                return PORT_EXE_HIT;
            if (t < 70)
                return PORT_EXE_DIE;
            return ((b->age >> 1) & 3) == 0 ? PORT_EXE_HIT : GlitchFrame(b->age >> 1);
        case EXE_PHASE:
            // arms raised while he gathers power, then glitching in flight
            return (t < 100) ? (((b->age >> 2) & 3) == 0 ? PORT_EXE_GLITCH1 : PORT_EXE_ARMS) : GlitchFrame(b->age / 2);
        case EXE_STATIC:
            return GlitchFrame(b->age / 2);
        case EXE_KICK:
            if (t <= KICK_W(b) - 12)
                return ANIM(PORT_EXE_PREP0, 2, 4);
            if (t <= KICK_W(b))
                return PORT_EXE_KA0;
            return t < KICK_W(b) + 6 ? PORT_EXE_KA1 : PORT_EXE_KA2 + ((b->age >> 2) % 3); // arc kick, then the flying kick loop
        case EXE_WHIRL:
            if (t < WHIRL_W(b))
                return ANIM(PORT_EXE_CURL1, 2, 5);
            return (b->age >> 1) % 5 == 4 ? PORT_EXE_WHIRL4 : PORT_EXE_WHIRL0 + ((b->age >> 1) % 5);
        case EXE_RAIN:
            return (t < 12 || t > 70) ? ANIM(PORT_EXE_FLYA0, 6, 5) : PORT_EXE_ARMS;
        case EXE_TELE:
            if (t < TELE_W(b))
                return PORT_EXE_PUNCH0;
            if (t < TELE_W(b) + 16)
                return PORT_EXE_PUNCH0 + (t - TELE_W(b)) * 6 / 16; // the punch combo from the sheet
            return ANIM(PORT_EXE_FLYA0, 6, 5);
        case EXE_STAGGER:
            return t < 26 ? PORT_EXE_HIT : GlitchFrame(b->age / 2);
        case EXE_CLONE:
            return t < 64 - 16 ? ANIM(PORT_EXE_FLYA0, 6, 5) : PORT_EXE_ARMS;
        case EXE_TIRED:
            if (b->crash && t < 34)
                return PORT_EXE_HIT;
            return PORT_EXE_HOVER2 + ((b->age / 22) & 1); // slow breathing
        case EXE_BALL:
            if (t <= 24)
                return ANIM(PORT_EXE_CURL1, 2, 4);
            return PORT_EXE_SPIN0 + ((b->age >> 1) & 3); // SPIN0..SPIN3 are consecutive
        default:
            return PORT_EXE_IDLE0 + ((b->age >> 4) & 1);
    }
}

static void Draw(SonicExe *b)
{
    Sprite *s = &b->spr;
    s->x = I(b->x) - gCamera.x;
    s->y = I(b->y) - gCamera.y;
    if (b->shown) {
        int fr = PickFrame(b), wind = 0;
        Port_ExeFrame(fr, I(b->sx) + b->jx, s->y + 14, b->dir ? 0 : 1, b->alpha);
        switch (b->state) {
            case EXE_CHARGE: wind = 1; break;
            case EXE_KICK: wind = b->timer <= 40; break;
            case EXE_WHIRL: wind = b->timer < 30; break;
            case EXE_BALL: wind = b->timer <= 24; break;
            case EXE_RAIN: wind = b->timer < 66; break;
            case EXE_STATIC: wind = b->timer < 46; break;
        }
        if (wind && (b->age & 2))
            Port_ExeGhost(11, fr, I(b->sx) + b->jx, s->y + 14, b->dir ? 0 : 1, 150, 1);
    }
}

static void Overlay(SonicExe *b)
{
    int i;
    int pulse = (b->age & 63) < 32 ? (b->age & 31) : (63 - (b->age & 63));

    // dark red vignette that breathes, stronger while he attacks
    if (b->state >= EXE_IDLE)
        Port_FxTint(90, 0, 8, 56 + (b->phase2 ? 24 : 0) + pulse * 3 / 2 + ((b->state == EXE_CHARGE || b->state == EXE_DASH) ? 40 : 0) + b->hurtFlash);

    for (i = 0; i < NUM_DROPS; i++) {
        if (!b->dropLife[i])
            continue;
        Port_ExeDrop(i, b->dropX[i] - gCamera.x, b->dropY[i] - gCamera.y + 4, 1, 0);
    }
}


#define EXE_WALK_DIST 1400

extern struct MP2KPlayerState gMPlayInfo_BGM;
extern unsigned char gPortExeBossCam;
void Port_ExeCameraRelease(void);

static void BgmOff(void) { MPlayStop(&gMPlayInfo_BGM); }

// freezes the camera where it is (the player can no longer scroll the stage)
static void KeepCamera(SonicExe *b)
{
    gCamera.minX = b->lockX;
    gCamera.maxX = b->lockX + DISPLAY_WIDTH + 1;
    gCamera.x = b->lockX + (b->shake ? ((b->age & 1) ? (int)(b->shake / 2) : -(int)(b->shake / 2)) : 0);
}

// keeps the player inside the frozen screen (there is no autoscroll to push him any more)
static void KeepPlayerOnScreen(SonicExe *b)
{
    if (gPlayer.moveState & MOVESTATE_IGNORE_INPUT)
        gPlayer.heldInput = 0; // IGNORE_INPUT freezes the last pressed keys instead of clearing them
    s32 lo = Q(b->lockX + 12), hi = Q(b->lockX + DISPLAY_WIDTH - 12);
    if (gPlayer.qWorldX < lo) {
        gPlayer.qWorldX = lo;
        if (gPlayer.qSpeedGround < 0)
            gPlayer.qSpeedGround = 0;
    } else if (gPlayer.qWorldX > hi) {
        gPlayer.qWorldX = hi;
        if (gPlayer.qSpeedGround > 0)
            gPlayer.qSpeedGround = 0;
    }
}

// dialogue box with typewriter text; returns when the line is complete
static void Say(int slot, const char *text, int t)
{
    char buf[64];
    int n = t / 2, len = (int)strlen(text);
    if (n > len)
        n = len;
    memcpy(buf, text, (size_t)n);
    buf[n] = 0;
    Port_FxRect(slot, 28, DISPLAY_HEIGHT - 62, DISPLAY_WIDTH - 56, 40, 10, 0, 0, 215);
    Port_FxRect(slot + 1, 28, DISPLAY_HEIGHT - 62, DISPLAY_WIDTH - 56, 2, 170, 0, 0, 255);
    Port_FxRect(slot + 2, 28, DISPLAY_HEIGHT - 24, DISPLAY_WIDTH - 56, 2, 170, 0, 0, 255);
    Port_MenuTextEx(1, 40, DISPLAY_HEIGHT - 50, "SONIC.EXE", 1, 90, PORT_ALIGN_LEFT, PORT_FONT_LABEL);
    Port_MenuTextEx(2, 40, DISPLAY_HEIGHT - 36, buf, 0, 90, PORT_ALIGN_LEFT, PORT_FONT_LABEL);
}

static void ExeHit(SonicExe *b)
{
    b->health--;
    b->invuln = 70;
    b->hurtFlash = 90;
    SpawnBlood(b, 14);
    m4aSongNumStart(SE_143);
    b->timer = 0;
    SetAnim(b, SA2_CHAR_ANIM_HIT, 0);
    b->combo = 0;
    b->dodged = 0;
    b->atkTot = 0;
    b->shake = 16;
    b->calm = 40;
    if (b->health == 0) {
        b->state = EXE_DYING;
        Port_ExeMusicStop();
        m4aMPlayAllStop();
        SetPlayerFree(FALSE);
    } else if (b->health == 5 && !b->phase2) {
        b->state = EXE_PHASE;
    } else {
        b->state = EXE_STAGGER;
    }
}

// yellow warning plate with a "!" (centre cx, cy); fx slot fs, text slot ts
static void WarnMark(int fs, int ts, int cx, int cy, int t)
{
    static const int top[3] = { 255, 225, 40 }, bot[3] = { 235, 150, 0 }, brd[3] = { 140, 0, 0 };
    int g = ((t >> 2) & 1) * 2;
    Port_FxPlate(fs, cx - 9 - g, cy - 9 - g, 18 + g * 2, 18 + g * 2, 3, top, bot, brd, 255);
    Port_MenuTextEx(ts, cx, cy - 1, "!", PORT_SEL_DARK, 100, PORT_ALIGN_CENTER, PORT_FONT_LABEL);
}

static void NewBoom(SonicExe *b, int x, int y, int size)
{
    int i;
    for (i = 0; i < 8; i++) {
        if (b->boom[i].on)
            continue;
        b->boom[i].x = (s16)x;
        b->boom[i].y = (s16)y;
        b->boom[i].age = 0;
        b->boom[i].size = (u8)(size > 250 ? 250 : size);
        b->boom[i].dur = (u8)(24 + size / 5);
        b->boom[i].on = 1;
        return;
    }
}

static void UpdateBooms(SonicExe *b, int advance)
{
    int i;
    for (i = 0; i < 8; i++) {
        if (!b->boom[i].on)
            continue;
        Port_ExeBoom(i, b->boom[i].x, b->boom[i].y, b->boom[i].age * 100 / b->boom[i].dur, b->boom[i].size);
        if (advance && ++b->boom[i].age >= b->boom[i].dur)
            b->boom[i].on = 0;
    }
}

static void AddHazard(SonicExe *b, int x, int y, int w, int h, int vy, int warn, int life)
{
    int i;
    for (i = 0; i < 8; i++) {
        if (b->hz[i].life)
            continue;
        b->hz[i].x = (s16)x;
        b->hz[i].y = (s16)y;
        b->hz[i].w = (s16)w;
        b->hz[i].h = (s16)h;
        b->hz[i].vy = (s8)vy;
        b->hz[i].warn = (u8)warn;
        b->hz[i].life = (u8)life;
        return;
    }
}

static void UpdateHazards(SonicExe *b)
{
    int i;
    Sprite *s = &b->spr;
    int floorY = b->groundY + 14 - gCamera.y;
    for (i = 0; i < 8; i++) {
        if (b->hz[i].splash) {
            Port_ExeDrop(32 + i, b->hz[i].x, floorY, b->hz[i].splash * 8, 1);
            if (++b->hz[i].splash > 12)
                b->hz[i].splash = 0;
        }
        if (!b->hz[i].life)
            continue;
        if (b->hz[i].warn) {
            b->hz[i].warn--;
            if (b->hz[i].vy) {
                // falling drop: warning plate on the spot where it will land + a faint guide line from above
                Port_ExeBeam(i, b->hz[i].x, 0, b->hz[i].x, floorY, 2, 0, b->age);
                WarnMark(90 + i, 3 + i, b->hz[i].x, floorY - 14, b->age);
                Port_ExeRing(i & 3, b->hz[i].x, floorY - 2, 10 + (b->hz[i].warn >> 2), b->age);
            } else {
                // curtain of static: translucent red column + plate at the top
                Port_ExeBeam(i, b->hz[i].x, 0, b->hz[i].x, floorY, b->hz[i].w / 3, 0, b->age);
                WarnMark(90 + i, 3 + i, b->hz[i].x, 16, b->age);
            }
            continue;
        }
        b->hz[i].y += b->hz[i].vy;
        if (--b->hz[i].life == 0 || (b->hz[i].vy > 0 && b->hz[i].y > floorY)) {
            if (b->hz[i].vy > 0 && b->hz[i].life) {
                b->hz[i].splash = 1;
                m4aSongNumStart(SE_PROJECTILE_IMPACT);
            }
            b->hz[i].life = 0;
            continue;
        }
        if (b->hz[i].vy)
            Port_ExeDrop(24 + i, b->hz[i].x, b->hz[i].y + 8, 2, 0);
        else
            Port_ExeBeam(i, b->hz[i].x, 0, b->hz[i].x, floorY, b->hz[i].w / 3, 2, b->age);
        s->hitboxes[0].index = 0;
        s->hitboxes[0].b.left = -(b->hz[i].w / 2);
        s->hitboxes[0].b.right = b->hz[i].w / 2;
        s->hitboxes[0].b.top = -(b->hz[i].h / 2);
        s->hitboxes[0].b.bottom = b->hz[i].h / 2;
        if (Coll_Player_Enemy(s, gCamera.x + b->hz[i].x, gCamera.y + b->hz[i].y, 0, &gPlayer) == TRUE)
            b->hitYou = 1;
    }
}

static int FarX(void)
{
    return PlayerScreenX() < ScreenW() / 2 ? ScreenW() - 44 : 44;
}

// every attack ends here: after two attacks he gets tired
static void EndAttack(SonicExe *b)
{
    int wasPos = (b->lastAtk == 0 || b->lastAtk == 1 || b->lastAtk == 5 || b->lastAtk == 6 || b->lastAtk == 8);
    b->timer = 0;
    b->atkTot++;
    if (b->hitYou) {
        b->hitYou = 0;
        b->dodged = 0;
    } else {
        b->dodged++;
    }
    // dodging wears him out: two attacks in a row that miss, or four in total
    if (b->dodged >= 2 || b->atkTot >= 4) {
        b->dodged = 0;
        b->atkTot = 0;
        b->crash = (u8)wasPos; // dive / kick / ball end in a crash against the edge of the arena
        b->state = EXE_TIRED;
    } else {
        b->state = EXE_IDLE;
    }
}

static void AtkLabel(const char *txt)
{
    (void)txt;
}

static void Task_SonicExe(void)
{
    SonicExe *b = TASK_DATA(gCurTask);
    Sprite *s = &b->spr;
    int i;

    b->age++;
    Port_ExeMusicTick();
    Port_ExeMusicDuck(b->state == EXE_TIRED ? 80 : 256);
    if (b->shake)
        b->shake--;
    if (b->hurtFlash > 60)
        Port_FxRect(159, 0, 0, ScreenW(), DISPLAY_HEIGHT, 255, 255, 255, (b->hurtFlash - 60) * 8);
    if (b->hurtFlash)
        b->hurtFlash -= (b->hurtFlash > 3) ? 3 : b->hurtFlash;

    // blood drops
    for (i = 0; i < NUM_DROPS; i++) {
        if (!b->dropLife[i])
            continue;
        b->dropV[i] += 28;
        b->dropY[i] += (b->dropV[i] >> 8);
        if (b->dropY[i] >= b->groundY + 12 || ++b->dropLife[i] > 90)
            b->dropLife[i] = 0;
    }
    if (b->shown && (b->age % 9) == 0 && b->state != EXE_DYING)
        SpawnBlood(b, 1);

    {
        // the stage turns to night: slowly while he is being approached, fully when he speaks, redder in phase 2
        int tgt = 0, cur = gPortExeNight, slow = 0;
        if (b->state == EXE_INTRO) {
            tgt = 128; // the stage is already at golden hour when it starts
            if (cur < 128)
                cur = 128;
        } else if (b->state == EXE_BRAKE || b->state == EXE_SPAWN) {
            tgt = 128; // golden hour while he forms
        } else if (b->state == EXE_TALK) {
            tgt = 256; // dusk falls slowly while he speaks
        } else if (b->state == EXE_DYING) {
            tgt = b->timer > 400 ? 256 : 330;
        } else {
            tgt = b->phase2 ? 320 : 256;
        }
        slow = (b->state == EXE_TALK);
        if (slow) {
            if ((b->age % 3) == 0 && cur < tgt) cur++;
        } else if (cur < tgt) cur += (tgt - cur > 3) ? 2 : 1;
        else if (cur > tgt) cur -= 2;
        if (cur != gPortExeNight || gPortExeNightLive == 0) {
            gPortExeNight = cur;
            gFlags |= FLAGS_UPDATE_BACKGROUND_PALETTES;
        }
        gPortExeNightLive = 3;
    }
    b->x = Q(gCamera.x) + b->sx;
    if (b->state >= EXE_SPAWN)
        FollowGround(b, 3);
    {
        static const s8 sBob[16] = { 0, 2, 4, 5, 6, 5, 4, 2, 0, -2, -4, -5, -6, -5, -4, -2 };
        if (b->state != EXE_DASH) {
            s32 tgt = 0;
            if (b->state == EXE_DYING)
                tgt = b->hovT;
            if (b->state >= EXE_IDLE && b->state != EXE_DYING) {
                tgt = Q(44 + sBob[(b->age >> 1) & 15]) + (b->state == EXE_CHARGE ? Q(22) : 0);
                switch (b->state) {
                    case EXE_KICK: tgt = Q(b->ky); break;
                    case EXE_WHIRL: tgt = Q(22); break;
                    case EXE_RAIN: tgt = Q(66); break;
                    case EXE_TELE: tgt = Q(14); break;
                    case EXE_BALL: tgt = 0; break;
                    case EXE_STATIC: tgt = Q(72); break;
                    case EXE_STAGGER: tgt = Q(34); break;
                    case EXE_TIRED: tgt = Q(26 + sBob[(b->age >> 2) & 15] / 2); break;
                    case EXE_PHASE: tgt = Q(55); break;
                }
            }
            b->hov += (tgt - b->hov) >> 3;
        }
    }
    b->y = Q(b->groundY) - b->hov;

    switch (b->state) {
        case EXE_INTRO: {
            b->timer++;
            BgmOff();
            b->shown = 0;
            if (b->timer == 1) {
                b->startX = I(gPlayer.qWorldX);
                SetPlayerFree(TRUE);
            }
            if (I(gPlayer.qWorldX) - b->startX >= EXE_WALK_DIST && (gPlayer.moveState & MOVESTATE_IN_AIR) == 0) {
                b->state = EXE_BRAKE;
                b->timer = 0;
                b->lockX = I(gPlayer.qWorldX) - 150;
                if (b->lockX < gCamera.minX)
                    b->lockX = gCamera.minX;
                KeepCamera(b);
                SetPlayerFree(FALSE);
                gPlayer.charState = CHARSTATE_BRAKE;
            }
            break;
        }
        case EXE_BRAKE: {
            b->timer++;
            BgmOff();
            KeepCamera(b);
            KeepPlayerOnScreen(b);
            if (gPlayer.qSpeedGround > 0) {
                gPlayer.qSpeedGround -= Q(0.35);
                if (gPlayer.qSpeedGround <= 0) {
                    gPlayer.qSpeedGround = 0;
                    gPlayer.charState = CHARSTATE_IDLE;
                }
            } else if (gPlayer.qSpeedGround < 0) {
                gPlayer.qSpeedGround += Q(0.35);
                if (gPlayer.qSpeedGround >= 0) {
                    gPlayer.qSpeedGround = 0;
                    gPlayer.charState = CHARSTATE_IDLE;
                }
            } else if (gPlayer.charState == CHARSTATE_BRAKE) {
                gPlayer.charState = CHARSTATE_IDLE;
            }
            if (b->timer > 20 && gPlayer.qSpeedGround == 0 && b->timer > 70) {
                b->state = EXE_SPAWN;
                b->timer = 0;
                b->groundY = (s16)I(gPlayer.qWorldY);
                {
                    int px = PlayerScreenX();
                    int x = px + 110;
                    if (x > ArenaRight())
                        x = px - 110;
                    b->spawnX = (s16)x;
                    b->sx = Q(x);
                }
                b->dir = 0;
                FollowGround(b, 40);
            }
            break;
        }
        case EXE_SPAWN: {
            // 0-80 the world goes quiet and dark, 80-200 glitching, blood and static gather where he will stand,
            // 200-230 he flickers into existence, a white flash hides the last frame
            int t, k;
            b->timer++;
            t = b->timer;
            BgmOff();
            KeepCamera(b);
            KeepPlayerOnScreen(b);
            b->shown = 0;
            Port_FxTint(60, 0, 6, t < 80 ? t * 3 / 2 : 120 + (t - 80) / 6);
            if (t > 70) {
                // static bars across the whole screen, more of them and more violent with time
                int bars = 2 + (t - 70) / 12;
                for (k = 0; k < bars && k < 10; k++) {
                    int y = (int)(Rnd() % DISPLAY_HEIGHT), h = 1 + (int)(Rnd() % 3);
                    int w = 40 + (int)(Rnd() % 200), x = (int)(Rnd() % DISPLAY_WIDTH) - 20;
                    if (((t + k) & 3) != 0)
                        Port_FxRect(16 + k, x, y, w, h, (Rnd() & 1) ? 200 : 20, 0, 0, 150);
                }
            }
            if (t > 100 && t < 205) {
                // blood rains into a column where he will stand, which thickens into a silhouette
                int h = (t - 100) * 40 / 105;
                for (k = 0; k < 6; k++) {
                    int dx = (int)(Rnd() % 13) - 6, dy = (int)(Rnd() % (h + 1));
                    Port_FxRect(28 + k, b->spawnX + dx, b->groundY + 14 - dy - gCamera.y, 1, 3 + (int)(Rnd() % 6), 190, 0, 0, 255);
                }
                Port_FxRect(34, b->spawnX - 7, b->groundY + 14 - h - gCamera.y, 14, h, 0, 0, 0, 60 + (t - 100));
            }
            if (t >= 190) {
                // flickering appearance
                b->shown = ((t & 3) < 2) || t > 225;
                b->dir = (PlayerScreenX() >= I(b->sx)) ? 1 : 0;
            }
            if (t >= 200 && t < 214)
                Port_FxTint(255, 255, 255, (214 - t) * 14);
            if (t == 200)
                m4aSongNumStart(SE_143);
            if (t > 240) {
                b->state = EXE_TALK;
                b->timer = 0;
            }
            break;
        }
        case EXE_TALK: {
            static const char *const sLines[] = {
                "HELLO, SONIC.",
                "YOU RUN. I WAIT.",
                "THERE IS NOTHING PAST THIS PLACE.",
                "DON'T STOP MOVING.",
            };
            int line, t;
            b->timer++;
            BgmOff();
            KeepCamera(b);
            KeepPlayerOnScreen(b);
            b->shown = 1;
            b->dir = (PlayerScreenX() >= I(b->sx)) ? 1 : 0;
            Port_FxTint(60, 0, 6, 100);
            line = b->timer / 110;
            t = b->timer % 110;
            if (line < 4) {
                Say(40, sLines[line], t);
            } else {
                SetPlayerFree(TRUE);
                Port_ExeCameraRelease();
                if (!Port_ExeMusicStart())
                    m4aSongNumStart(MUS_BOSS_KNUCKLES);
                b->state = EXE_IDLE;
                b->timer = 0;
            }
            break;
        }
        case EXE_IDLE:
            b->timer++;
            b->shown = 1;
            FaceToPlayer(b);
            if (sForceHit && b->timer == 5) {
                sForceHit = 0;
                ExeHit(b);
                break;
            }
            if (b->timer == 1)
                SetAnim(b, SA2_CHAR_ANIM_IDLE, 0);
            // he waits on the far side of the arena, so every attack starts from a distance
            b->sx += (Q(FarX()) - b->sx) >> 4;
            if (b->timer > (b->phase2 ? 34 : 50) + b->calm) {
                static const u8 sP1[4] = { 0, 1, 2, 3 };
                static const u8 sP2[6] = { 4, 5, 6, 7, 1, 8 };
                int a;
                do {
                    a = b->phase2 ? sP2[Rnd() % 6] : sP1[Rnd() % 4];
                } while (a == b->lastAtk);
                if (sForceAtk >= 0)
                    a = sForceAtk;
                b->lastAtk = (u8)a;
                b->calm = 0;
                b->hitYou = 0;
                b->timer = 0;
                b->combo = 0;
                b->lx = (s16)PlayerScreenX();
                b->ly = (s16)(b->groundY - 5 - gCamera.y);
                m4aSongNumStart(SE_238);
                switch (a) {
                    case 5: b->combo = 2; /* fallthrough */
                    case 0: b->state = EXE_CHARGE; SetAnim(b, SA2_CHAR_ANIM_SPIN_DASH, 0); break;
                    case 1: b->state = EXE_KICK; break;
                    case 2: b->state = EXE_WHIRL; break;
                    case 3: b->state = EXE_RAIN; break;
                    case 4: b->state = EXE_TELE; break;
                    case 6: b->state = EXE_BALL; break;
                    case 8: b->state = EXE_CLONE; break;
                    default: b->state = EXE_STATIC; break;
                }
            }
            break;
        case EXE_TIRED: {
            int W = ScreenW();
            b->timer++;
            b->shown = 1;
            FaceToPlayer(b);
            if (b->timer == 1) {
                b->tiredMax = b->phase2 ? 420 : 600;
                SetAnim(b, SA2_CHAR_ANIM_IDLE, 0);
                if (b->crash) {
                    // he overshot and slammed into the edge of the arena
                    NewBoom(b, I(b->sx), I(b->y) - gCamera.y, 28);
                    SpawnBlood(b, 10);
                    b->shake = 12;
                    m4aSongNumStart(SE_SONIC_BOUND_IMPACT);
                }
            }
            b->sx += (Q(W / 2) - b->sx) >> 4;
            if ((b->timer % 28) == 0)
                SpawnBlood(b, 1);
            if (b->timer > b->tiredMax) {
                // he recovers on his own if nobody hit him
                SpawnBlood(b, 6);
                b->crash = 0;
                b->calm = 40;
                b->state = EXE_VANISH;
                b->timer = 0;
            }
            break;
        }
        case EXE_STAGGER: {
            int v = Q(6) - (int)b->timer * Q(6) / 36;
            b->timer++;
            b->shown = 1;
            b->crash = 0;
            if (v < 0) v = 0;
            b->sx += b->dir ? -v : v;
            if (I(b->sx) < ArenaLeft()) b->sx = Q(ArenaLeft());
            if (I(b->sx) > ArenaRight()) b->sx = Q(ArenaRight());
            if ((b->timer % 3) == 0)
                SpawnBlood(b, 2);
            if (b->timer > 44) {
                b->state = EXE_VANISH;
                b->timer = 0;
            }
            break;
        }
        case EXE_CHARGE: {
            int tw = CHARGE_W(b);
            b->timer++;
            FaceToPlayer(b);
            AtkLabel(b->combo ? "TRIPLE DIVE!" : "DIVE!");
            if (b->timer < tw - 16) {
                b->lx = (s16)PlayerScreenX();
                b->ly = (s16)(b->groundY - 5 - gCamera.y);
            } else if (b->timer == tw - 16) {
                
            }
            if (b->timer > tw) {
                b->state = EXE_DASH;
                b->timer = 0;
                b->dvx = (Q(b->lx) - b->sx) / DIVE_T(b);
                b->dvy = (b->hov - Q(5)) / DIVE_T(b);
                b->dir = b->dvx >= 0;
                SetAnim(b, SA2_CHAR_ANIM_SPIN_ATTACK, 0);
                SpawnBlood(b, 6);
                m4aSongNumStart(SE_SPIN_DASH_RELEASE);
            } else {
                // trajectory preview: dashes from him to the spot where the dive ends; the spot stops following you at the lock
                int locked = b->timer >= tw - 16;
                int x0 = I(b->sx), y0 = I(b->y) - gCamera.y;
                Port_ExeBeam(8, x0, y0, b->lx, b->ly, locked ? 7 : 5, 0, b->timer * (locked ? 3 : 1));
                Port_ExeRing(0, b->lx, b->ly, locked ? 12 + ((b->timer >> 1) & 3) : 16, b->timer);
                WarnMark(80, 11, b->lx, b->ly - 28, locked ? b->timer * 2 : b->timer);
            }
            break;
        }
        case EXE_DASH:
            b->timer++;
            // swoop: dive onto the locked spot, then keep going and climb away
            b->sx += b->dvx;
            if (b->timer <= DIVE_T(b))
                Port_ExeBeam(12, I(b->sx) - ((b->dvx * 12) >> 8), I(b->y) - gCamera.y - ((b->dvy * 12) >> 8), I(b->sx), I(b->y) - gCamera.y, 4, 1, b->timer);
            if (b->timer > DIVE_T(b) + 4)
                FaceToPlayer(b);
            if (b->timer <= DIVE_T(b))
                b->hov -= b->dvy;
            else
                b->hov += Q(40) / DIVE_T(b);
            if (b->timer % 3 == 0)
                SpawnBlood(b, 1);
            if (b->timer > DIVE_T(b) * 2 + 6 || I(b->sx) < ArenaLeft() - 20 || I(b->sx) > ArenaRight() + 20) {
                if (I(b->sx) < ArenaLeft()) b->sx = Q(ArenaLeft());
                if (I(b->sx) > ArenaRight()) b->sx = Q(ArenaRight());
                if (b->combo > 0) {
                    b->combo--;
                    b->sx = Q(FarX());
                    b->state = EXE_CHARGE;
                    b->timer = CHARGE_W(b) - 22;
                    b->lx = (s16)PlayerScreenX();
                } else {
                    EndAttack(b);
                }
            }
            break;
        case EXE_VANISH:
            b->timer++;
            b->shown = ((b->timer & 3) < 2) && b->timer < 14;
            if (b->timer == 22) {
                PlaceNearPlayer(b);
                FaceToPlayer(b);
                b->state = EXE_APPEAR;
                b->timer = 0;
                SetAnim(b, SA2_CHAR_ANIM_IDLE, 0);
            }
            break;
        case EXE_APPEAR:
            b->timer++;
            FaceToPlayer(b);
            b->shown = (b->timer > 10) || ((b->timer & 3) < 2);
            if (b->timer > 28) {
                b->state = EXE_IDLE;
                b->timer = 0;
            }
            break;
        case EXE_KICK: {
            int W = ScreenW(), kw = KICK_W(b);
            b->timer++;
            if (b->timer == 1) {
                int fromRight = PlayerScreenX() < W / 2;
                b->tx = fromRight ? W - 20 : 20;
                b->ky = (Rnd() & 1) ? 14 : 58;
                b->dir = !fromRight;
            }
            if (b->timer <= kw) {
                AtkLabel("KICK!");
                b->sx += (Q(b->tx) - b->sx) >> 3;
                {
                    int by = I(b->y) - gCamera.y;
                    Port_ExeBeam(9, 0, by, W, by, 6, 0, b->timer * (b->timer > kw - 14 ? 3 : 1));
                    WarnMark(80, 11, b->dir ? W - 16 : 16, by, b->timer);
                    WarnMark(82, 12, b->dir ? 16 : W - 16, by, b->timer + 4);
                }
                if (b->timer == kw) {
                    b->vx = b->dir ? Q(b->phase2 ? 11.5 : 9) : -Q(b->phase2 ? 11.5 : 9);
                    m4aSongNumStart(SE_SONIC_SKID_ATTACK);
                }
            } else {
                b->sx += b->vx;
                Port_ExeBeam(9, I(b->sx) - (b->vx > 0 ? 70 : -70), I(b->y) - gCamera.y, I(b->sx), I(b->y) - gCamera.y, 5, 1, b->timer);
                if (b->timer % 3 == 0)
                    SpawnBlood(b, 1);
                if ((b->vx > 0 && I(b->sx) > W + 24) || (b->vx < 0 && I(b->sx) < -24) || b->timer > 130) {
                    b->sx = Q(b->vx > 0 ? W - 24 : 24);
                    EndAttack(b);
                }
            }
            break;
        }
        case EXE_WHIRL: {
            int ww = WHIRL_W(b);
            b->timer++;
            FaceToPlayer(b);
            if (b->timer < ww) {
                int locked = b->timer >= ww - 14;
                AtkLabel("SPIN!");
                if (!locked) {
                    b->lx = (s16)PlayerScreenX();
                    b->ly = (s16)(b->groundY - 22 - gCamera.y);
                } else if (b->timer == ww - 14) {
                }
                Port_ExeBeam(8, I(b->sx), I(b->y) - gCamera.y, b->lx, b->ly, locked ? 7 : 5, 0, b->timer * (locked ? 3 : 1));
                Port_ExeRing(0, b->lx, b->ly, 36 - ((b->timer * 14) / ww), b->timer);
                Port_ExeRing(1, b->lx, b->ly, 22, b->timer + 5);
                WarnMark(80, 11, b->lx, b->ly - 44, locked ? b->timer * 2 : b->timer);
            } else if (b->timer < ww + 12) {
                // rush to the locked spot
                b->sx += (Q(b->lx) - b->sx) / 3;
                if (b->timer == ww) {
                    SpawnBlood(b, 8);
                    m4aSongNumStart(SE_WHIRLWIND);
                }
            } else {
                b->sx += (Q(PlayerScreenX()) - b->sx) >> 6;
            }
            if (b->timer > ww + 48)
                EndAttack(b);
            break;
        }
        case EXE_RAIN:
            b->timer++;
            FaceToPlayer(b);
            if (b->timer < 50)
                AtkLabel("BLOOD RAIN!");
            if (b->timer < 12)
                WarnMark(80, 11, I(b->sx), I(b->y) - gCamera.y - 28, b->timer);
            if (b->timer == 6) {
                // a safe lane is chosen first: it is always reachable and no drop lands on it
                int px = PlayerScreenX(), W = ScreenW();
                b->jx = (s16)0;
                b->tx = (s16)(px + (px < W / 2 ? 34 : -34));
                if (b->tx < ArenaLeft() + 12) b->tx = (s16)(ArenaLeft() + 12);
                if (b->tx > ArenaRight() - 12) b->tx = (s16)(ArenaRight() - 12);
            }
            if (b->timer >= 8 && b->timer <= 58 && (b->timer % 10) == 0) {
                int x = PlayerScreenX() + (int)(Rnd() % 101) - 50;
                m4aSongNumStart(SE_PROJECTILE_DROP);
                if (x < ArenaLeft()) x = ArenaLeft();
                if (x > ArenaRight()) x = ArenaRight();
                if (x > b->tx - 24 && x < b->tx + 24)
                    x = (x >= b->tx) ? b->tx + 24 : b->tx - 24;
                AddHazard(b, x, -8, 8, 16, b->phase2 ? 5 : 4, 44, 200);
            }
            if (b->timer > 84)
                EndAttack(b);
            break;
        case EXE_CLONE: {
            int W = ScreenW(), i, tw = 64;
            b->timer++;
            b->shown = 1;
            FaceToPlayer(b);
            if (b->timer == 1) {
                b->cp[0] = (s16)(ArenaLeft() + 30);
                b->cp[1] = (s16)(W / 2);
                b->cp[2] = (s16)(ArenaRight() - 30);
                for (i = 0; i < 3; i++) b->cd[i] = b->cp[i];
                b->real = (u8)(Rnd() % 3);
                m4aSongNumStart(SE_SUCTION);
            }
            if (b->timer < tw - 16 && (b->timer % 10) == 0 && b->timer >= 10) {
                // shell game: two of the copies swap places
                int a = (int)(Rnd() % 3), c = (a + 1 + (int)(Rnd() % 2)) % 3;
                s16 t = b->cp[a]; b->cp[a] = b->cp[c]; b->cp[c] = t;
            }
            for (i = 0; i < 3; i++)
                b->cd[i] += (b->cp[i] - b->cd[i]) / 3;
            b->sx = Q(b->cd[b->real]);
            b->jx = (b->age & 1) ? 1 : -1; // the real one trembles a tiny bit
            if (b->timer < tw - 16) {
                b->lx = (s16)PlayerScreenX();
                b->ly = (s16)(b->groundY - 5 - gCamera.y);
            }
            {
                int fr = PickFrame(b), k = 0;
                int locked = b->timer >= tw - 16;
                for (i = 0; i < 3; i++) {
                    int y0 = I(b->y) - gCamera.y;
                    if (i != b->real) {
                        Port_ExeGhost(4 + k, fr, b->cd[i], y0 + 14, b->dir ? 0 : 1, 255, 0);
                        k++;
                    }
                    if (b->timer > 8)
                        Port_ExeBeam(14 + i, b->cd[i], y0, b->lx, b->ly, locked ? 6 : 3, 0, b->timer * (locked ? 3 : 1));
                }
                Port_ExeRing(0, b->lx, b->ly, locked ? 12 + ((b->timer >> 1) & 3) : 16, b->timer);
                WarnMark(80, 11, b->lx, b->ly - 28, locked ? b->timer * 2 : b->timer);
            }
            if (b->timer > tw) {
                // the copies pop, the real one dives
                for (i = 0; i < 3; i++)
                    if (i != b->real) {
                        NewBoom(b, b->cd[i], I(b->y) - gCamera.y, 14);
                    }
                SpawnBlood(b, 6);
                b->jx = 0;
                m4aSongNumStart(SE_SONIC_INSTA_SHIELD);
                b->state = EXE_DASH;
                b->timer = 0;
                b->combo = 0;
                b->dvx = (Q(b->lx) - b->sx) / DIVE_T(b);
                b->dvy = (b->hov - Q(5)) / DIVE_T(b);
                b->dir = b->dvx >= 0;
                SetAnim(b, SA2_CHAR_ANIM_SPIN_ATTACK, 0);
                m4aSongNumStart(SE_SPIN_DASH_RELEASE);
            }
            break;
        }
        case EXE_TELE: {
            int tw = TELE_W(b);
            b->timer++;
            if (b->timer < tw - 14) {
                if (b->timer == 1) {
                    b->homeX = (Rnd() & 1) ? 70 : -70;
                    m4aSongNumStart(SE_SUCTION);
                }
                b->tx = (s16)(PlayerScreenX() + b->homeX);
                if (b->tx < ArenaLeft()) b->tx = (s16)(PlayerScreenX() + 70);
                if (b->tx > ArenaRight()) b->tx = (s16)(PlayerScreenX() - 70);
                if (b->tx < ArenaLeft()) b->tx = ArenaLeft();
                if (b->tx > ArenaRight()) b->tx = ArenaRight();
            } else if (b->timer == tw - 14) {
            }
            if (b->timer < tw) {
                int locked = b->timer >= tw - 14;
                AtkLabel("AMBUSH!");
                b->shown = (b->timer < 8) && ((b->timer & 3) < 2);
                Port_ExeBeam(10, b->tx, 0, b->tx, b->groundY + 14 - gCamera.y, locked ? 7 : 5, 0, b->timer * (locked ? 3 : 1));
                Port_ExeRing(0, b->tx, b->groundY + 12 - gCamera.y, 12 + (b->timer & 3), b->timer);
                WarnMark(80, 11, b->tx, 16, b->timer);
                Port_ExeGhost(10, PORT_EXE_PUNCH0, b->tx, b->groundY + 14 - 14 - gCamera.y, PlayerScreenX() >= b->tx ? 0 : 1, (b->timer & 2) ? 130 : 60, 1);
            } else if (b->timer == tw) {
                b->sx = Q(b->tx);
                b->hov = Q(14);
                b->shown = 1;
                FaceToPlayer(b);
                SpawnBlood(b, 8);
                m4aSongNumStart(SE_SONIC_INSTA_SHIELD);
            } else {
                b->shown = 1;
                FaceToPlayer(b);
                if (b->timer < tw + 16)
                    b->sx += b->dir ? Q(4.2) : -Q(4.2); // the punch combo lunges at the player
            }
            if (b->timer > tw + 32)
                EndAttack(b);
            break;
        }
        case EXE_BALL: {
            int W = ScreenW(), bw = BALL_W(b);
            b->timer++;
            if (b->timer <= bw) {
                FaceToPlayer(b);
                AtkLabel("ROLL!");
                {
                    int fy = b->groundY + 14 - gCamera.y;
                    Port_ExeBeam(11, 0, fy - 6, W, fy - 6, 5, 0, b->timer * (b->timer > bw - 12 ? 3 : 1));
                    WarnMark(80, 11, 16, fy - 22, b->timer);
                    WarnMark(82, 12, W - 16, fy - 22, b->timer + 4);
                }
                if (b->timer == 1)
                    m4aSongNumStart(SE_SPIN_ATTACK);
                if (b->timer == bw) {
                    b->vx = b->dir ? Q(b->phase2 ? 8.5 : 7) : -Q(b->phase2 ? 8.5 : 7);
                    b->bounces = 0;
                    m4aSongNumStart(SE_SPIN_DASH_RELEASE);
                }
            } else {
                b->sx += b->vx;
                Port_ExeBeam(11, I(b->sx) - (b->vx > 0 ? 60 : -60), b->groundY + 8 - gCamera.y, I(b->sx), b->groundY + 8 - gCamera.y, 4, 1, b->timer);
                if (b->timer % 4 == 0)
                    SpawnBlood(b, 1);
                if ((b->vx > 0 && I(b->sx) > W - 18) || (b->vx < 0 && I(b->sx) < 18)) {
                    b->vx = -b->vx;
                    b->dir = b->vx > 0;
                    b->bounces++;
                    m4aSongNumStart(SE_SONIC_BOUND_IMPACT);
                }
                if (b->bounces >= 2 || b->timer > 170)
                    EndAttack(b);
            }
            break;
        }
        case EXE_STATIC: {
            int W = ScreenW();
            b->timer++;
            b->jx = (s16)((Rnd() % 3) - 1);
            b->sx += (Q(W / 2) - b->sx) >> 4;
            FaceToPlayer(b);
            if (b->timer < 46)
                AtkLabel("STATIC!");
            if (b->timer == 46)
                m4aSongNumStart(SE_DASH_RING);
            if (b->timer == 1) {
                int gx = 70 + (int)(Rnd() % (W - 140)), k;
                for (k = -2; k <= 2; k++) {
                    if (k == 0)
                        continue;
                    {
                        int x = gx + (k > 0 ? k * 48 - 12 : k * 48 + 12);
                        if (x > -10 && x < W + 10)
                            AddHazard(b, x, 80, 18, 160, 0, 45, 60);
                    }
                }
            }
            if (b->timer > 120) {
                b->jx = 0;
                EndAttack(b);
            }
            break;
        }
        case EXE_PHASE: {
            // phase 2 cinematic (about 5 s): he tears the stage apart, teleports all over the screen and comes back stronger
            int t, k, W = ScreenW(), H = 160;
            int flash = 0;
            b->timer++;
            t = b->timer;
            for (k = 0; k < 8; k++)
                b->hz[k].life = 0;
            BgmOff();
            b->jx = (s16)((Rnd() % 5) - 2);
            b->shown = !(t > 12 && (t % 11) == 0);
            FaceToPlayer(b);
            if (t == 1) {
                b->phase2 = 1;
                m4aSongNumStart(SE_143);
            }
            if (t == 100 || t == 175 || t == 235)
                m4aSongNumStart(SE_143);
            if (t < 14)
                flash = 255 - t * 18;
            if (t >= 100 && t < 106)
                flash = 200 - (t - 100) * 30;
            if (t >= 232 && t < 240)
                flash = 255 - (t - 232) * 20;
            // phase A: he rises to the middle; phase B: teleport frenzy; phase C: he comes back
            if (t < 100 || t >= 245) {
                b->sx += (Q(W / 2) - b->sx) >> 4;
            } else if ((t % 9) == 0) {
                b->sx = Q(30 + (int)(Rnd() % (W - 60)));
                b->hov = Q(20 + (int)(Rnd() % 70));
                SpawnBlood(b, 6);
                if ((t % 27) == 0)
                    m4aSongNumStart(SE_238);
            }
            if (t >= 100 && t < 235) {
                for (k = 0; k < 6; k++)
                    if ((t + k) % 5 != 0)
                        Port_ExeGhost(k, GlitchFrame((int)Rnd()), 20 + (int)(Rnd() % (W - 40)), 60 + (int)(Rnd() % 90), (int)(Rnd() & 1), 110, 1);
            }
            for (k = 0; k < 14; k++) {
                int y = (int)(Rnd() % H), w = 40 + (int)(Rnd() % 200), x = (int)(Rnd() % W) - 20;
                if (((t + k) & 3) != 0)
                    Port_FxRect(116 + k, x, y, w, 1 + (int)(Rnd() % 3), (Rnd() & 1) ? 200 : 20, 0, 0, 150);
            }
            if (t > 25 && t < 100)
                Port_MenuTextEx(0, W / 2, 40, "ENOUGH.", 0, 130, PORT_ALIGN_CENTER, PORT_FONT_LABEL);
            if (t > 125 && t < 215) {
                static char sT[24];
                static const char sB[] = "NO MORE GAMES.";
                int i, prob = (t - 125) / 2;
                if (t % 3 == 0) {
                    for (i = 0; sB[i]; i++) {
                        sT[i] = sB[i];
                        if (sB[i] != ' ' && (int)(Rnd() % 100) < prob / 2)
                            sT[i] = "#%&?/@0X"[Rnd() % 8];
                    }
                    sT[i] = 0;
                }
                if (t == 126)
                    memcpy(sT, sB, sizeof(sB));
                Port_MenuTextEx(0, W / 2, 40, sT, 1, 130, PORT_ALIGN_CENTER, PORT_FONT_LABEL);
            }
            if (flash > 0)
                Port_FxTint(255, 255, 255, flash);
            else
                Port_FxTint(90, 0, 8, 40 + (t < 150 ? t / 2 : 75) + (int)(Rnd() % 20));
            if (t == 240)
                m4aSongNumStart(SE_238);
            if (t >= 285) {
                b->jx = 0;
                b->invuln = 30;
                b->state = EXE_IDLE;
                b->timer = 0;
            }
            break;
        }
        case EXE_DYING: {
            // ending (about 14 s): slow-motion hit, he glitches / teleports all over the screen while the place explodes,
            // a huge final blast, then darkness and a last message
            static char sTxt[24];
            static const char sBase[] = "I'LL SEE YOU AGAIN...";
            int t, k, W = ScreenW(), H = 160;
            int flash = 0;
            for (k = 0; k < 8; k++)
                b->hz[k].life = 0;
            gPlayer.heldInput = 0;
            // slow motion: the boss only advances every other frame at the start
            if (b->timer < 70 && (b->age & 1)) {
                UpdateBooms(b, 0);
                Draw(b);
                Overlay(b);
                return;
            }
            b->timer++;
            t = b->timer;
            b->shown = 1;
            b->alpha = 255;
            b->jx = 0;
            if (t < 8)
                flash = 255 - t * 30;
            if (t < 70) {
                // hit: knocked back, then falls
                if (t % 6 == 0)
                    SpawnBlood(b, 3);
                b->hovT = (t < 30) ? Q(30) : 0;
                if (t == 25) {
                    NewBoom(b, I(b->sx), I(b->y) - gCamera.y, 34);
                    m4aSongNumStart(SE_EXPLOSION);
                }
                Port_FxTint(120, 0, 0, 30 + t);
            } else if (t < 400) {
                // unstable: he jumps around, ghosts everywhere, explosions
                int u = t - 70;
                int freq = (t < 300) ? 7 : 4;
                if ((t % ((t < 300) ? 8 : 5)) == 0) {
                    b->sx = Q(24 + (int)(Rnd() % (W - 48)));
                    b->hovT = Q(10 + (int)(Rnd() % 90));
                    b->hov = b->hovT;
                    SpawnBlood(b, 5);
                }
                b->jx = (s16)((int)(Rnd() % (3 + u / 40)) - (1 + u / 80));
                for (k = 0; k < 8; k++)
                    if ((t + k) % 4 != 0)
                        Port_ExeGhost(k, GlitchFrame((int)Rnd()), 16 + (int)(Rnd() % (W - 32)), 50 + (int)(Rnd() % 100), (int)(Rnd() & 1), 120, 1);
                if ((t % freq) == 0) {
                    int sl = (t / freq) % 8;
                    NewBoom(b, 16 + (int)(Rnd() % (W - 32)), 30 + (int)(Rnd() % 110), 20 + (int)(Rnd() % 30));
                    if ((t / freq) % 2 == 0)
                        m4aSongNumStart(SE_EXPLOSION);
                }
                if ((t % 50) < 4)
                    flash = 160 - (t % 50) * 35;
                for (k = 0; k < 14; k++) {
                    int y = (int)(Rnd() % H), w = 30 + (int)(Rnd() % 160), x = (int)(Rnd() % W) - 10;
                    if (((t + k) & 3) != 0)
                        Port_FxRect(116 + k, x, y, w, 1 + (int)(Rnd() % 4), (Rnd() & 1) ? 200 : 15, 0, 0, 170);
                }
                if (t % 5 == 0)
                    SpawnBlood(b, 2);
                Port_FxTint(120, 0, 0, 60 + (u > 200 ? 60 : u / 4));
                if (t >= 130) {
                    int prob = (t - 130) * 100 / 270, i;
                    if (prob > 90)
                        prob = 90;
                    if (t % 3 == 0) {
                        for (i = 0; sBase[i]; i++) {
                            sTxt[i] = sBase[i];
                            if (sBase[i] != ' ' && (int)(Rnd() % 100) < prob)
                                sTxt[i] = "#%&?/@0X"[Rnd() % 8];
                        }
                        sTxt[i] = 0;
                    }
                    if (t == 130)
                        memcpy(sTxt, sBase, sizeof(sBase));
                    Port_MenuTextEx(0, W / 2 + (int)(Rnd() % 3) - 1, 40, sTxt, 0, 120, PORT_ALIGN_CENTER, PORT_FONT_LABEL);
                }
            } else if (t < 500) {
                // he comes back to the middle and shakes apart: bigger and faster explosions
                int u = t - 400;
                b->sx += (Q(W / 2) - b->sx) >> 3;
                b->hovT = Q(60);
                b->hov += (b->hovT - b->hov) >> 3;
                b->jx = (s16)((int)(Rnd() % 9) - 4);
                if ((t % 3) == 0) {
                    int sl = (t / 3) % 8;
                    NewBoom(b, I(b->sx) + (int)(Rnd() % 71) - 35, I(b->y) - gCamera.y + (int)(Rnd() % 61) - 30, 30 + u / 3);
                    m4aSongNumStart(SE_EXPLOSION);
                }
                if ((t % 14) < 3)
                    flash = 200;
                for (k = 0; k < 14; k++) {
                    int y = (int)(Rnd() % H), w = 30 + (int)(Rnd() % 200), x = (int)(Rnd() % W) - 10;
                    Port_FxRect(116 + k, x, y, w, 1 + (int)(Rnd() % 5), (Rnd() & 1) ? 220 : 15, 0, 0, 190);
                }
                Port_FxTint(160, 20, 20, 90 + u / 2);
            } else if (t < 600) {
                // the final blast
                int u = t - 500;
                b->shown = u < 3;
                if (u == 0) {
                    m4aSongNumStart(SE_EXPLOSION);
                }
                if (u < 40 && (u % 6) == 0) {
                    NewBoom(b, 30 + (int)(Rnd() % (W - 60)), 25 + (int)(Rnd() % 110), 60 + (int)(Rnd() % 40));
                    m4aSongNumStart(SE_EXPLOSION);
                }
                if (u < 50)
                    flash = 255;
                else if (u < 90)
                    flash = 255 - (u - 50) * 6;
                if (u == 0 || u == 8 || u == 16)
                    NewBoom(b, W / 2 + (u - 8) * 3, I(b->y) - gCamera.y, 150 - u);
            } else {
                // darkness and the last message
                int u = t - 600;
                b->shown = 0;
                Port_FxTint(0, 0, 0, u * 8 > 255 ? 255 : u * 8);
                if (u > 60 && u < 260) {
                    Port_MenuTextAlpha(u < 90 ? (u - 60) * 8 : 255);
                    Port_MenuTextEx(0, W / 2, H / 2, "IT'S NOT OVER.", 1, 130, PORT_ALIGN_CENTER, PORT_FONT_LABEL);
                }
            }
            if (flash > 0)
                Port_FxTint(255, 255, 255, flash > 255 ? 255 : flash);
            if (t > 880) {
                gPortExeNight = 0;
                gFlags |= FLAGS_UPDATE_BACKGROUND_PALETTES;
                BossRushOnBossDone();
                TaskDestroy(gCurTask);
                return;
            }
            UpdateBooms(b, 1);
            Draw(b);
            if (t < 500)
                Overlay(b);
            return;
        }
    }

    // collisions (only while he is really on screen and not mid-teleport)
    if (b->shown && b->state >= EXE_IDLE && b->state != EXE_DYING) {
        s32 px = I(b->x), py = I(b->y);
        int harm = 0, hw = 9, hh = 14, canHit;
        switch (b->state) {
            case EXE_DASH: harm = 1; break;
            case EXE_KICK: harm = b->timer > KICK_W(b); hw = 16; hh = 10; break;
            case EXE_WHIRL: harm = b->timer >= WHIRL_W(b) && b->timer < WHIRL_W(b) + 48; hw = 22; hh = 17; break;
            case EXE_TELE: harm = b->timer >= TELE_W(b) && b->timer < TELE_W(b) + 16; hw = 18; hh = 12; break;
            case EXE_BALL: harm = b->timer > BALL_W(b); hw = 11; hh = 11; break;
        }
        // he can only be hurt while he rests (EXE_TIRED); the rest of the time he is invulnerable
        canHit = (b->state == EXE_TIRED && b->timer > 25 && b->invuln == 0);
        s->hitboxes[0].index = 0;
        s->hitboxes[0].b.left = -hw;
        s->hitboxes[0].b.top = -hh;
        s->hitboxes[0].b.right = hw;
        s->hitboxes[0].b.bottom = hh;
        s->x = px - gCamera.x;
        s->y = py - gCamera.y;
        if (b->invuln)
            b->invuln--;
        if (b->clank)
            b->clank--;
        if (canHit)
            Player_UpdateHomingPosition(QS(px), QS(py));
        if (canHit && Coll_Player_Boss_Attack(s, px, py, 0, &gPlayer) == TRUE) {
            ExeHit(b);
        } else if (harm) {
            if (Coll_Player_Enemy(s, px, py, 0, &gPlayer) == TRUE)
                b->hitYou = 1;
        } else if (!canHit && b->state != EXE_PHASE && b->state != EXE_TIRED && b->state != EXE_STAGGER && b->clank == 0
                   && Coll_Player_Boss_Attack(s, px, py, 0, &gPlayer) == TRUE) {
            // attacks bounce off him while he is not resting
            b->clank = 20;
            m4aSongNumStart(SE_SONIC_BOUND_IMPACT);
            SpawnBlood(b, 2);
        }
    }
    UpdateHazards(b);
    UpdateBooms(b, 1);

    Draw(b);
    Overlay(b);
}

void CreateSonicExe(void)
{
    Task *t;
    SonicExe *b;
    Sprite *s;

    gPseudoRandom = gStageTime * 7u + 1u;
    t = TaskCreate(Task_SonicExe, sizeof(SonicExe), 0x4000, 0, TaskDestructor_SonicExe);
    b = TASK_DATA(t);
    memset(b, 0, sizeof(SonicExe));
    b->health = 10;
    b->alpha = 255;
    b->lastAtk = 99;
    b->state = EXE_INTRO;
#ifndef _WIN32
    {
        extern char *getenv(const char *);
        extern int atoi(const char *);
        if (getenv("SA2_EXE_HP")) { b->health = (u8)atoi(getenv("SA2_EXE_HP")); b->phase2 = b->health <= 5; }
        if (getenv("SA2_EXE_ATK")) sForceAtk = atoi(getenv("SA2_EXE_ATK"));
        if (getenv("SA2_EXE_HIT")) sForceHit = 1;
    }
#endif
    gPortExeNight = 128;
    gPortExeNightLive = 3;
    gFlags |= FLAGS_UPDATE_BACKGROUND_PALETTES;
    b->dir = 0;
    b->shown = 0;
    sPalKnown = 0;
    gPortExeBossCam = 0;

    s = &b->spr;
    s->x = 0;
    s->y = 0;
    SPRITE_INIT(s, 64, SA2_ANIM_CHAR(SA2_CHAR_ANIM_IDLE, CHARACTER_SONIC), 0, 20, 2);
    s->palId = EXE_PAL;
    gPortExeSprite = s;
    UpdateSpriteAnimation(s);
    gActiveBossTask = NULL;
}
