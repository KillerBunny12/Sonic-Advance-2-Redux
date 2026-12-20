// PC port only: the multiplayer menus (VS host/join page, the online screens on the Chao picture, the story
// congratulations screen and the SPECTATING label). They are drawn straight into the game picture, one game
// pixel per pixel, from the art in port_mp_gfx.h (tools/mp_ui). The game's own tasks still run the menus;
// every frame they say which screen to show and what is on it, and the picture is drawn once the GBA layers
// are done.

#include <stdio.h>
#include <string.h>
#include "global.h"
#include "platform/port_options.h"

#if PORT_HAS_OPTIONS
#include "platform/port_mp_ui.h"

typedef struct {
    u16 w, h;
    const u16 *px;
} MpPiece;

#include "port_mp_gfx.h"

enum { MP_NONE, MP_VS, MP_MODE, MP_ROOM, MP_ENTER, MP_SEARCH, MP_ERROR, MP_CONGRATS };

static struct {
    u8 screen, spectating;
    int sel, t, mode, status, secs, cursor, dots, chr1, chr2;
    s8 code[4];
    char title[32], body[2][32];
} sMp;

// the VS page: things pass behind the band, so only the white page is drawn on
static u8 sBehindBand;
// the game's own screen fade darkens the page; what is drawn on it is darkened by the same amount
static int sLevel = 31;
static u16 sPage = 0x7FFF;

static u16 Fade(u16 c)
{
    int r = c & 31, g = (c >> 5) & 31, b = (c >> 10) & 31;
    if (sLevel >= 31)
        return c & 0x7FFF;
    r = r * sLevel / 31, g = g * sLevel / 31, b = b * sLevel / 31;
    return r | (g << 5) | (b << 10);
}

static void Put(u16 *f, int x, int y, u16 c)
{
    int i;
    if (x < 0 || x >= DISPLAY_WIDTH || y < 0 || y >= DISPLAY_HEIGHT)
        return;
    i = y * DISPLAY_WIDTH + x;
    if (sBehindBand && (f[i] & 0x7FFF) != sPage)
        return;
    f[i] = Fade(c);
}

static void Piece(u16 *f, int id, int x, int y)
{
    const MpPiece *p = &sMpPieces[id];
    int i, j;
    for (j = 0; j < p->h; j++)
        for (i = 0; i < p->w; i++) {
            u16 c = p->px[j * p->w + i];
            if (c & 0x8000)
                Put(f, x + i, y + j, c);
        }
}

static void Rect(u16 *f, int x, int y, int w, int h, u16 c)
{
    int i, j;
    for (j = 0; j < h; j++)
        for (i = 0; i < w; i++)
            Put(f, x + i, y + j, c);
}

static int SlideIn(int t, int s, int dur, int step)
{
    if (t < s)
        return -DISPLAY_WIDTH;
    if (t < s + dur)
        return (t - s - dur) * step;
    return 0;
}

static char Up(char c) { return (c >= 'a' && c <= 'z') ? c - 32 : c; }

// the small font: each glyph overlaps the one before by a column; a white rim only goes where nothing of the
// string is yet, the ink always
static int SmallWidth(const char *s)
{
    int w = 0;
    for (; *s; s++) {
        int id = sMpFont_small[(u8)Up(*s) & 127];
        w += (*s == ' ' || id < 0) ? MP_SMALL_SPACE : sMpPieces[id].w - 1;
    }
    return w + 1;
}

static void SmallText(u16 *f, int x, int y, const char *s, const s16 *font)
{
    static u16 layer[9][DISPLAY_WIDTH];
    int W = SmallWidth(s) + 2, xx = 0, i, j;
    if (W > DISPLAY_WIDTH)
        W = DISPLAY_WIDTH;
    memset(layer, 0, sizeof(layer));
    for (; *s; s++) {
        int id = font[(u8)Up(*s) & 127];
        const MpPiece *p;
        if (*s == ' ' || id < 0) {
            xx += MP_SMALL_SPACE;
            continue;
        }
        p = &sMpPieces[id];
        for (j = 0; j < p->h && j < 9; j++)
            for (i = 0; i < p->w && xx + i < W; i++) {
                u16 c = p->px[j * p->w + i];
                if (!(c & 0x8000))
                    continue;
                if ((c & 0x7FFF) != 0x7FFF || !layer[j][xx + i])
                    layer[j][xx + i] = c;
            }
        xx += p->w - 1;
    }
    for (j = 0; j < 9; j++)
        for (i = 0; i < W; i++)
            if (layer[j][i])
                Put(f, x + i, y + j, layer[j][i]);
}

static void SmallCentred(u16 *f, int cx, int y, const char *s) { SmallText(f, cx - (SmallWidth(s) + 2) / 2, y, s, sMpFont_small); }

// the outlined title fonts: every ring pixel of the string first, then every fill pixel
static int TitleWidth(const char *s, const u8 *wid, int gap, int space)
{
    int w = 0;
    for (; *s; s++)
        w += (*s == ' ' || !wid[(u8)*s & 127]) ? space : wid[(u8)*s & 127] + gap;
    return w - gap + 4;
}

static void TitleText(u16 *f, int x0, int y, const char *s, const s16 *font, const u8 *wid, int gap, int space, u16 ring)
{
    int pass, x, i, j;
    const char *c;
    for (pass = 0; pass < 2; pass++)
        for (x = 0, c = s; *c; c++) {
            int id = font[(u8)*c & 127];
            const MpPiece *p;
            if (*c == ' ' || id < 0) {
                x += space;
                continue;
            }
            p = &sMpPieces[id];
            for (j = 0; j < p->h; j++)
                for (i = 0; i < p->w; i++) {
                    u16 v = p->px[j * p->w + i];
                    if ((v & 0x8000) && (((v & 0x7FFF) == ring) == (pass == 0)))
                        Put(f, x0 + x + i, y + j, v);
                }
            x += wid[(u8)*c & 127] + gap;
        }
}

static void Slots(u16 *f, int y, const s8 *code, int cursor)
{
    int i;
    for (i = 0; i < 4; i++) {
        int x = MPL_SLOTS_X0 + i * MPL_SLOTS_STEP;
        Piece(f, i == cursor ? MP_SLOT_CURSOR : MP_SLOT, x, y);
        if (code[i] >= 0 && code[i] < 4)
            Piece(f, sMpCodeSym[(int)code[i]], x + MPL_SLOTS_SYMBOL_OFFSET_0, y + MPL_SLOTS_SYMBOL_OFFSET_1);
        else
            Rect(f, x + MPL_SLOTS_EMPTY_DASH_X, y + MPL_SLOTS_EMPTY_DASH_Y, MPL_SLOTS_EMPTY_DASH_W, MPL_SLOTS_EMPTY_DASH_H,
                 (MPL_SLOTS_EMPTY_DASH_COLOUR_0 >> 3) | ((MPL_SLOTS_EMPTY_DASH_COLOUR_1 >> 3) << 5) | ((MPL_SLOTS_EMPTY_DASH_COLOUR_2 >> 3) << 10));
    }
}

#define PLACE(f, name) Piece(f, name##_P, name##_X, name##_Y)
#define PLACE_DX(f, name, dx) Piece(f, name##_P, name##_X + (dx), name##_Y)

static void DrawVs(u16 *f)
{
    int t = sMp.t, h = sMp.sel == 0, boxDy;
    if (t < 0)
        return;
    Piece(f, MP_VS_TITLE, MP_VS_TITLE_X + (t < 10 ? t * 10 - 100 : 0), MP_VS_TITLE_Y);
    if (h) {
        PLACE_DX(f, MPL_VS_ITEMS_HOST_SEL, SlideIn(t, 10, 8, 20));
        PLACE_DX(f, MPL_VS_ITEMS_JOIN_UNSEL, SlideIn(t, 18, 8, 20));
    } else {
        PLACE_DX(f, MPL_VS_ITEMS_HOST_UNSEL, SlideIn(t, 10, 8, 20));
        PLACE_DX(f, MPL_VS_ITEMS_JOIN_SEL, SlideIn(t, 18, 8, 20));
    }
    boxDy = t < 10 ? DISPLAY_HEIGHT : (t < 18 ? (18 - t) * 8 : 0);
    Piece(f, MPL_VS_CAPTION_BOX_P, MPL_VS_CAPTION_BOX_X, MPL_VS_CAPTION_BOX_Y + boxDy);
    if (t >= 18) {
        sBehindBand = 0; // on the box
        if (h) {
            PLACE(f, MPL_VS_CAPTION_HOST_0);
            PLACE(f, MPL_VS_CAPTION_HOST_1);
        } else {
            PLACE(f, MPL_VS_CAPTION_JOIN_0);
            PLACE(f, MPL_VS_CAPTION_JOIN_1);
        }
    }
}

static void DrawMode(u16 *f)
{
    PLACE(f, MPL_TITLES_SELECT_A_MODE);
    if (sMp.sel == 0) {
        PLACE(f, MPL_MODE_ITEMS_RACE_SEL);
        PLACE(f, MPL_MODE_ITEMS_STORY_UNSEL);
        PLACE(f, MPL_MODE_DESC_RACE_0);
        PLACE(f, MPL_MODE_DESC_RACE_1);
    } else {
        PLACE(f, MPL_MODE_ITEMS_RACE_UNSEL);
        PLACE(f, MPL_MODE_ITEMS_STORY_SEL);
        PLACE(f, MPL_MODE_DESC_STORY_0);
        PLACE(f, MPL_MODE_DESC_STORY_1);
    }
}

static void DrawRoom(u16 *f)
{
    PLACE(f, MPL_TITLES_YOUR_ROOM_CODE);
    Slots(f, MPL_ROOM_Y_SLOTS, sMp.code, -1);
    if (sMp.mode)
        PLACE(f, MPL_ROOM_MODE_STORY);
    else
        PLACE(f, MPL_ROOM_MODE_RACE);
    {
        const MpPiece *p = &sMpPieces[MP_S_WAITING];
        char n[16];
        int w, x;
        if (sMp.secs >= 0) {
            snprintf(n, sizeof(n), "%d", sMp.secs);
            w = p->w + MPL_ROOM_WAITING_NUMBER_GAP + SmallWidth(n) + 2;
        } else {
            n[0] = '\0';
            w = p->w;
        }
        x = MPL_ROOM_WAITING_CX - w / 2;
        Piece(f, MP_S_WAITING, x, MPL_ROOM_WAITING_Y);
        if (n[0])
            SmallText(f, x + p->w + MPL_ROOM_WAITING_NUMBER_GAP, MPL_ROOM_WAITING_Y, n, sMp.secs <= 10 ? sMpFont_small_red : sMpFont_small);
    }
    PLACE(f, MPL_ROOM_HINT_BACK);
}

static void DrawEnter(u16 *f)
{
    int sx = MPL_SLOTS_X0 + sMp.cursor * MPL_SLOTS_STEP + MPL_SLOTS_SIZE / 2, y = MPL_ENTER_Y_SLOTS;
    const MpPiece *up = &sMpPieces[MP_ARROW_UP], *dn = &sMpPieces[MP_ARROW_DOWN];
    PLACE(f, MPL_TITLES_ENTER_ROOM_CODE);
    Slots(f, y, sMp.code, sMp.cursor);
    Piece(f, MP_ARROW_UP, sx - up->w / 2, y - up->h - 1);
    Piece(f, MP_ARROW_DOWN, sx - dn->w / 2, y + MPL_SLOTS_SIZE + 1);
    PLACE(f, MPL_ENTER_HELP_0);
    PLACE(f, MPL_ENTER_HELP_1);
    PLACE(f, MPL_ENTER_HINT_OKBACK);
}

static void DrawSearch(u16 *f)
{
    static const char sText[] = "SEARCHING FOR ROOM";
    char s[32];
    int x0 = MPL_SEARCH_TITLE_CX - TitleWidth(sText, sMpFontW_title_white, MP_TITLE_WHITE_GAP, MP_TITLE_WHITE_SPACE) / 2;
    snprintf(s, sizeof(s), "%s%.*s", sText, sMp.dots & 3, "...");
    TitleText(f, x0, MPL_SEARCH_TITLE_Y, s, sMpFont_title_white, sMpFontW_title_white, MP_TITLE_WHITE_GAP, MP_TITLE_WHITE_SPACE,
              MP_TITLE_WHITE_RING);
    Slots(f, MPL_SEARCH_Y_SLOTS, sMp.code, -1);
    PLACE(f, MPL_SEARCH_HINT_BACK);
}

static void DrawError(u16 *f)
{
    int j, x0;
    Rect(f, MPL_ERROR_PANEL_X, MPL_ERROR_PANEL_Y, MPL_ERROR_PANEL_W, MPL_ERROR_PANEL_H, (255 >> 3) | ((205 >> 3) << 5));
    for (j = 4; j < MPL_ERROR_PANEL_H - 4; j++)
        if (((j - 4) / 2) % 2 == 0)
            Rect(f, MPL_ERROR_PANEL_X + 4, MPL_ERROR_PANEL_Y + j, MPL_ERROR_PANEL_W - 8, 1, (255 >> 3) | ((230 >> 3) << 5) | ((41 >> 3) << 10));
    x0 = MPL_ERROR_TITLE_CX - TitleWidth(sMp.title, sMpFontW_title_orange, MP_TITLE_GAP, MP_TITLE_SPACE) / 2;
    TitleText(f, x0, MPL_ERROR_TITLE_Y, sMp.title, sMpFont_title_orange, sMpFontW_title_orange, MP_TITLE_GAP, MP_TITLE_SPACE, MP_TITLE_RING);
    SmallCentred(f, MPL_ERROR_BODY_CX, MPL_ERROR_BODY_Y_0, sMp.body[0]);
    SmallCentred(f, MPL_ERROR_BODY_CX, MPL_ERROR_BODY_Y_1, sMp.body[1]);
    PLACE(f, MPL_ERROR_OK_BUTTON);
}

static void DrawCongrats(u16 *f)
{
    int c1 = sMp.chr1 < 5 ? sMp.chr1 : 0, c2 = sMp.chr2 < 5 ? sMp.chr2 : 0, x, base, tot;
    const MpPiece *a1 = &sMpPieces[sMpArt[c1]], *a2 = &sMpPieces[sMpArt[c2]];
    Piece(f, MP_BG_CONGRATS, 0, 0);
    x = MPL_CONGRATS_NAMES_X0;
    Piece(f, sMpName[c1], x, MPL_CONGRATS_NAMES_BOTTOM - sMpPieces[sMpName[c1]].h);
    x += sMpPieces[sMpName[c1]].w + MPL_CONGRATS_NAMES_GAP;
    Piece(f, sMpName[c2], x, MPL_CONGRATS_NAMES_BOTTOM - sMpPieces[sMpName[c2]].h);
    tot = a1->w + MPL_CONGRATS_ARTS_GAP + a2->w;
    x = MPL_CONGRATS_ARTS_PANEL_X + (DISPLAY_WIDTH - MPL_CONGRATS_ARTS_PANEL_X - tot) / 2;
    base = 60 + (180 + (a1->h > a2->h ? a1->h : a2->h)) / 2;
    Piece(f, sMpArt[c1], x, base - a1->h);
    x += a1->w + MPL_CONGRATS_ARTS_GAP;
    Piece(f, sMpArt[c2], x, base - a2->h);
    if (sMp.sel) { // PRESS START, blinking
        PLACE(f, MPL_CONGRATS_PRESS_START_BOX);
        if ((sMp.t & 31) < 20)
            PLACE(f, MPL_CONGRATS_PRESS_START_TEXT);
    }
}

void Port_MpVs(int sel, int t)
{
    sMp.screen = MP_VS;
    sMp.sel = sel;
    sMp.t = t;
}

void Port_MpMode(int sel)
{
    sMp.screen = MP_MODE;
    sMp.sel = sel;
}

static void SetCode(const s8 *code)
{
    int i;
    for (i = 0; i < 4; i++)
        sMp.code[i] = code ? code[i] : -1;
}

void Port_MpRoom(const s8 *code, int storyMode, int status, int secs)
{
    sMp.screen = MP_ROOM;
    SetCode(code);
    sMp.mode = storyMode;
    sMp.status = status;
    sMp.secs = secs;
}

void Port_MpEnter(const s8 *code, int cursor)
{
    sMp.screen = MP_ENTER;
    SetCode(code);
    sMp.cursor = cursor;
}

void Port_MpSearch(const s8 *code, int dots, int status)
{
    sMp.screen = MP_SEARCH;
    SetCode(code);
    sMp.dots = dots;
    sMp.status = status;
}

static void Copy(char *dst, const char *src)
{
    int i;
    for (i = 0; src && src[i] && i < 31; i++)
        dst[i] = Up(src[i]);
    dst[i] = '\0';
}

void Port_MpError(const char *title, const char *l1, const char *l2)
{
    sMp.screen = MP_ERROR;
    Copy(sMp.title, title);
    Copy(sMp.body[0], l1);
    Copy(sMp.body[1], l2);
}

void Port_MpCongrats(int chr1, int chr2, int showStart, int t)
{
    sMp.screen = MP_CONGRATS;
    sMp.chr1 = chr1;
    sMp.chr2 = chr2;
    sMp.sel = showStart;
    sMp.t = t;
}

void Port_MpSpectating(void) { sMp.spectating = 1; }

void Port_MpCompose(u16 *frame)
{
    // what the game draws under the screens is a white page: its brightness is the fade's
    u16 ref = frame[DISPLAY_WIDTH - 1] & 0x7FFF;
    if (sMp.screen == MP_VS)
        ref = frame[DISPLAY_WIDTH - 1] & 0x7FFF; // the page's top right corner
    else if (sMp.screen != MP_NONE)
        ref = frame[20 * DISPLAY_WIDTH + 20] & 0x7FFF; // inside the Chao's speech bubble
    sPage = 0x7FFF;
    sLevel = 31;
    if (sMp.screen != MP_NONE && (ref & 31) == ((ref >> 5) & 31) && (ref & 31) == ((ref >> 10) & 31))
        sPage = ref, sLevel = ref & 31;
    sBehindBand = sMp.screen == MP_VS;
    switch (sMp.screen) {
        case MP_VS: DrawVs(frame); break;
        case MP_MODE: DrawMode(frame); break;
        case MP_ROOM: DrawRoom(frame); break;
        case MP_ENTER: DrawEnter(frame); break;
        case MP_SEARCH: DrawSearch(frame); break;
        case MP_ERROR: DrawError(frame); break;
        case MP_CONGRATS: DrawCongrats(frame); break;
    }
    sBehindBand = 0;
    if (sMp.screen == MP_ROOM || sMp.screen == MP_SEARCH) {
        if (sMp.status == 1)
            PLACE(frame, MPL_STATUS_CREATING);
        else if (sMp.status == 2)
            PLACE(frame, MPL_STATUS_CONNECTING);
    }
    if (sMp.spectating) {
        sLevel = 31;
        PLACE(frame, MPL_TITLES_SPECTATING);
    }
    sMp.screen = MP_NONE;
    sMp.spectating = 0;
}

#endif // PORT_HAS_OPTIONS
