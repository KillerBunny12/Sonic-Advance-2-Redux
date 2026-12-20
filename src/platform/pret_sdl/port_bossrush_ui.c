// PC port only: the Boss Rush screens (main page, run setup, records, run complete, run over).
// They are drawn straight into the game picture, one game pixel per pixel, from the art in port_bossrush_gfx.h
// (tools/bossrush_ui). The game's own tasks still run the menus; every frame they say which screen to show and
// what is on it, and the picture is drawn once the GBA layers are done.

#include <math.h>
#include <stdio.h>
#include <string.h>
#include "global.h"
#include "platform/port_options.h"

#if PORT_HAS_OPTIONS
#include "platform/port_bossrush_ui.h"

typedef struct {
    u16 w, h;
    const u16 *px;
} BrPiece;
typedef struct {
    s16 piece, x, y;
} BrPlace;
typedef struct {
    u8 hasValue;
    BrPlace bar[2], label[2], arrowL[2], arrowR[2]; // [0] selected, [1] not selected
} BrRow;
typedef struct {
    s16 glyph[13]; // 0-9 : - /
    u16 fill, outline;
} BrDigits;
typedef struct {
    char c;
    s16 piece;
    double off;
    s16 lead, dy;
} BrCapGlyph;

#include "port_bossrush_gfx.h"

enum { BR_NONE, BR_MAIN, BR_SETUP, BR_RECORDS, BR_WIN, BR_LOSE };
enum { DIG_WHITE, DIG_ORANGE, DIG_TALLY };

static struct {
    u8 screen;
    u8 cursor, items, chr, mode, chances, rings, rank, record, done, total, showStart;
    int cs, best, n, t; // t: frames since the page came in (its intro animation), < 0: draw nothing
    int recCs[10];
    u8 recChr[10];
} sBr;

// set while drawing the main page: only the white page is drawn on, so things pass behind the band
static u8 sBehindBand;
// the game's own screen fade darkens the white page; what is drawn on it is darkened by the same amount
static int sPageLevel = 31;
static u16 sPageWhite = 0x7FFF;

static u16 FadeColor(u16 c)
{
    int r = c & 31, g = (c >> 5) & 31, b = (c >> 10) & 31;
    if (sPageLevel >= 31)
        return c & 0x7FFF;
    r = r * sPageLevel / 31, g = g * sPageLevel / 31, b = b * sPageLevel / 31;
    return r | (g << 5) | (b << 10);
}

#define CAN_DRAW(dst, i) (!sBehindBand || ((dst)[i] & 0x7FFF) == sPageWhite)

static void Piece(u16 *dst, int id, int x, int y)
{
    const BrPiece *p;
    int i, j;
    if (id < 0)
        return;
    p = &sBrPieces[id];
    for (j = 0; j < p->h; j++) {
        int Y = y + j;
        if (Y < 0 || Y >= DISPLAY_HEIGHT)
            continue;
        for (i = 0; i < p->w; i++) {
            int X = x + i;
            u16 c = p->px[j * p->w + i];
            if ((c & 0x8000) && X >= 0 && X < DISPLAY_WIDTH && CAN_DRAW(dst, Y * DISPLAY_WIDTH + X))
                dst[Y * DISPLAY_WIDTH + X] = FadeColor(c);
        }
    }
}

static void Place(u16 *dst, const BrPlace *p) { Piece(dst, p->piece, p->x, p->y); }
static void PlaceAt(u16 *dst, const BrPlace *p, int dx, int dy) { Piece(dst, p->piece, p->x + dx, p->y + dy); }

// slide in from the left: hidden before frame s, then dur frames moving in by step pixels a frame
static int SlideIn(int t, int s, int dur, int step)
{
    if (t < s)
        return -DISPLAY_WIDTH;
    if (t < s + dur)
        return (t - s - dur) * step;
    return 0;
}

static void FmtTime(char *out, int cs)
{
    if (cs > 99 * 6000 + 59 * 100 + 99)
        cs = 99 * 6000 + 59 * 100 + 99;
    if (cs < 0)
        cs = 0;
    sprintf(out, "%02d:%02d:%02d", cs / 6000, cs / 100 % 60, cs % 100);
}

// caption font: character i at round(x + i * pitch + off) + lead, rounding halves to even
static void CaptionText(u16 *dst, int x, int y, const char *s)
{
    int i, k;
    for (i = 0; s[i]; i++) {
        if (s[i] == ' ')
            continue;
        for (k = 0; k < (int)(sizeof(sBrCapGlyphs) / sizeof(sBrCapGlyphs[0])); k++) {
            const BrCapGlyph *g = &sBrCapGlyphs[k];
            if (g->c == s[i]) {
                Piece(dst, g->piece, (int)rint(x + i * BR_CAP_PITCH + g->off) + g->lead, y + g->dy);
                break;
            }
        }
    }
}

// record digits: glyphs left to right on a layer, the closed insides filled, then (merge) the 1-3 pixel gaps
// between neighbouring outlines closed, except around a colon
#define DL_W 200
#define DL_H 15
static void DigitString(u16 *dst, int x, int y, const char *s, int variant, int gap, int merge)
{
    static u16 layer[DL_H][DL_W]; // 0 = empty, else colour | 0x8000
    static u8 out[DL_H][DL_W];
    static s16 stack[DL_H * DL_W * 4][2];
    const BrDigits *v = &sBrDigits[variant];
    int xs[16], colons[8], nc = 0, cx = 0, n = 0, W, i, j, sp = 0;
    for (i = 0; s[i] && n < 16; i++, n++) {
        if (s[i] == ':') {
            cx += gap;
            xs[n] = cx;
            if (nc < 8)
                colons[nc++] = cx;
            cx += 8 + gap;
        } else {
            xs[n] = cx;
            cx += 16;
        }
    }
    W = cx + 1;
    if (W > DL_W)
        W = DL_W;
    memset(layer, 0, sizeof(layer));
    memset(out, 0, sizeof(out));
    for (i = 0; i < n; i++) {
        const char *g = strchr("0123456789:-/", s[i]);
        const BrPiece *p;
        int pi, pj;
        if (!g)
            continue;
        p = &sBrPieces[v->glyph[g - "0123456789:-/"]];
        for (pj = 0; pj < p->h && pj < DL_H; pj++)
            for (pi = 0; pi < p->w; pi++) {
                u16 c = p->px[pj * p->w + pi];
                if ((c & 0x8000) && xs[i] + pi < W)
                    layer[pj][xs[i] + pi] = c;
            }
    }
    // flood from the border through empty cells; empty cells it cannot reach are inside a glyph
    for (j = 0; j < DL_H; j++) {
        stack[sp][0] = j, stack[sp++][1] = 0;
        stack[sp][0] = j, stack[sp++][1] = W - 1;
    }
    for (i = 0; i < W; i++) {
        stack[sp][0] = 0, stack[sp++][1] = i;
        stack[sp][0] = DL_H - 1, stack[sp++][1] = i;
    }
    while (sp > 0) {
        int a, b;
        sp--;
        a = stack[sp][0], b = stack[sp][1];
        if (a < 0 || a >= DL_H || b < 0 || b >= W || out[a][b] || layer[a][b])
            continue;
        out[a][b] = 1;
        if (sp + 4 > (int)(sizeof(stack) / sizeof(stack[0])))
            continue;
        stack[sp][0] = a + 1, stack[sp++][1] = b;
        stack[sp][0] = a - 1, stack[sp++][1] = b;
        stack[sp][0] = a, stack[sp++][1] = b + 1;
        stack[sp][0] = a, stack[sp++][1] = b - 1;
    }
    for (j = 0; j < DL_H; j++)
        for (i = 0; i < W; i++)
            if (!layer[j][i] && !out[j][i])
                layer[j][i] = v->fill | 0x8000;
    if (merge) {
        static u8 nearColon[DL_W];
        static u16 add[DL_H][DL_W];
        memset(nearColon, 0, sizeof(nearColon));
        memset(add, 0, sizeof(add));
        for (i = 0; i < nc; i++)
            for (j = colons[i] - gap; j < colons[i] + 8 + gap; j++)
                if (j >= 0 && j < W)
                    nearColon[j] = 1;
        for (j = 0; j < DL_H; j++) {
            int prev = -1;
            for (i = 0; i < W; i++) {
                if (!layer[j][i])
                    continue;
                if (prev >= 0 && i - prev > 1 && i - prev <= 4) {
                    int k, blocked = 0;
                    for (k = prev + 1; k < i; k++)
                        blocked |= nearColon[k];
                    if (!blocked)
                        for (k = prev + 1; k < i; k++)
                            add[j][k] = 1;
                }
                prev = i;
            }
        }
        for (j = 0; j < DL_H; j++)
            for (i = 0; i < W; i++)
                if (add[j][i])
                    layer[j][i] = v->outline | 0x8000;
    }
    for (j = 0; j < DL_H; j++) {
        int Y = y + j;
        if (Y < 0 || Y >= DISPLAY_HEIGHT)
            continue;
        for (i = 0; i < W; i++)
            if (layer[j][i] && x + i >= 0 && x + i < DISPLAY_WIDTH && CAN_DRAW(dst, Y * DISPLAY_WIDTH + x + i))
                dst[Y * DISPLAY_WIDTH + x + i] = FadeColor(layer[j][i]);
    }
}

static int Chr(int c) { return (c < 0 || c > 4) ? 0 : c; }

// The white page and the scrolling red band are the game's own backgrounds (like Time Attack); this draws what
// is on the page, behind the band, coming in the way the Time Attack menu does: the title from the left, then the
// items one by one.
static void DrawMain(u16 *f)
{
    int i, sh = sBr.items > 2 ? BR_MAIN_DEBUG_SHIFT : 0, t = sBr.t, dx, boxDy;
    char tm[16];
    if (t < 0)
        return;
    PlaceAt(f, &sBrMainTitle, t < 10 ? t * 10 - 100 : 0, 0);
    boxDy = t < 10 ? DISPLAY_HEIGHT : (t < 18 ? (18 - t) * 8 : 0);
    PlaceAt(f, &sBrMainBox, 0, boxDy);
    for (i = 0; i < sBr.items && i < 3; i++)
        PlaceAt(f, &sBrMainItems[i][sBr.cursor == i ? 0 : 1], SlideIn(t, 10 + 8 * i, 8, 20), 0);
    dx = SlideIn(t, 10 + 8 * sBr.items, 8, 20);
    Piece(f, sBrMainBestLabel.piece, sBrMainBestLabel.x + dx, sBrMainBestLabel.y + sh);
    if (sBr.best > 0) {
        Piece(f, sBrMainBestMedal.piece, sBrMainBestMedal.x + dx, sBrMainBestMedal.y + sh);
        FmtTime(tm, sBr.best);
        DigitString(f, BR_MAIN_TIME_X + dx, BR_MAIN_TIME_Y + sh, tm, DIG_WHITE, 4, 0);
    } else {
        DigitString(f, BR_MAIN_EMPTY_X + dx, BR_MAIN_EMPTY_Y + sh, "--:--:--", DIG_WHITE, 4, 0);
    }
}

static void DrawSetup(u16 *f)
{
    static const u8 sValueCount[4] = { 5, 5, 4, 4 };
    int i, c = Chr(sBr.chr), cap;
    u8 val[4];
    val[0] = c, val[1] = sBr.mode, val[2] = sBr.chances, val[3] = sBr.rings;
    Piece(f, BR_BG_SETUP, 0, 0);
    // the rows come in from the left one after another, the character from the right
    for (i = 0; i < 6; i++) {
        const BrRow *r = &sBrRows[i];
        int st = sBr.cursor == i ? 0 : 1, dx = SlideIn(sBr.t, 2 * i, 8, 32);
        PlaceAt(f, &r->bar[st], dx, 0);
        PlaceAt(f, &r->label[st], dx, 0);
        if (r->hasValue) {
            int v = val[i] < sValueCount[i] ? val[i] : 0;
            PlaceAt(f, &sBrValues[i][v][st], dx, 0);
            PlaceAt(f, &r->arrowL[st], dx, 0);
            PlaceAt(f, &r->arrowR[st], dx, 0);
        }
    }
    for (i = 0; i < 3; i++)
        PlaceAt(f, &sBrSetupChar[c][i], sBr.t < 14 ? (14 - sBr.t) * 12 : 0, 0);
    if (sBr.t < 12)
        return;
    // captions: CHARACTER, MODE (one per mode), CHANCES, RINGS, BACK, START
    cap = sBr.cursor == 0 ? 0 : (sBr.cursor == 1 ? 1 + (sBr.mode > 4 ? 1 : sBr.mode) : sBr.cursor + 4);
    Place(f, &sBrCaptions[cap][0]);
    Place(f, &sBrCaptions[cap][1]);
}

static void DrawRecords(u16 *f)
{
    int i;
    char t[16];
    Piece(f, BR_BG_RECORDS, 0, 0);
    // the times come in from the left one after another, the #1 character from the right
    for (i = 0; i < 10; i++) {
        int dx = SlideIn(sBr.t, 2 * (i % 5) + (i >= 5 ? 3 : 0), 8, 32);
        if (i < sBr.n) {
            FmtTime(t, sBr.recCs[i]);
            DigitString(f, sBrRecRow[i][0] + dx, sBrRecRow[i][1], t, DIG_WHITE, BR_REC_GAP, 0);
        } else {
            DigitString(f, sBrRecRow[i][0] + dx, sBrRecRow[i][1], "--:--:--", DIG_WHITE, BR_REC_GAP, 0);
        }
    }
    if (sBr.n > 0)
        PlaceAt(f, &sBrRecArt[Chr(sBr.recChr[0])], sBr.t < 14 ? (14 - sBr.t) * 12 : 0, 0);
}

static void DrawWin(u16 *f)
{
    int c = Chr(sBr.chr);
    char t[16], b[24];
    Piece(f, BR_BG_WIN, 0, 0);
    Place(f, &sBrWinName[c]);
    Place(f, &sBrWinArt[c]);
    FmtTime(t, sBr.cs);
    if (sBr.rank >= 1 && sBr.rank <= 3) {
        Place(f, &sBrWinMedal[sBr.rank - 1]);
        DigitString(f, BR_WIN_TIME_X_MEDAL, BR_WIN_TIME_Y, t, DIG_WHITE, BR_WIN_GAP, 1);
    } else {
        DigitString(f, BR_WIN_TIME_X_PLAIN, BR_WIN_TIME_Y, t, DIG_WHITE, BR_WIN_GAP, 1);
    }
    if (sBr.record) {
        Place(f, &sBrWinNewRecord);
    } else if (sBr.best > 0) {
        Place(f, &sBrWinBestBox);
        FmtTime(t, sBr.best);
        snprintf(b, sizeof(b), "BEST %s", t);
        CaptionText(f, BR_WIN_BEST_X, BR_WIN_BEST_Y, b);
    }
    if (sBr.showStart) {
        Place(f, &sBrWinPsBox);
        Place(f, &sBrWinPsText);
    }
}

static void DrawLose(u16 *f)
{
    char t[8];
    Piece(f, BR_BG_LOSE, 0, 0);
    Place(f, &sBrLoseFull[Chr(sBr.chr)]);
    snprintf(t, sizeof(t), "%d/%d", sBr.done < 0 ? 0 : (sBr.done > 9 ? 9 : sBr.done), sBr.total > 9 ? 9 : sBr.total);
    DigitString(f, BR_LOSE_TALLY_X, BR_LOSE_TALLY_Y, t, DIG_TALLY, 4, 1);
    if (sBr.showStart) {
        Place(f, &sBrLosePsBox);
        Place(f, &sBrLosePsText);
    }
}

void Port_BrMain(int cursor, int items, int bestCs, int t)
{
    sBr.screen = BR_MAIN;
    sBr.t = t;
    sBr.cursor = cursor;
    sBr.items = items;
    sBr.best = bestCs;
}

void Port_BrSetup(int cursor, int chr, int mode, int chances, int rings, int t)
{
    sBr.screen = BR_SETUP;
    sBr.t = t;
    sBr.cursor = cursor;
    sBr.chr = chr;
    sBr.mode = mode;
    sBr.chances = chances;
    sBr.rings = rings;
}

void Port_BrRecords(int n, const int *cs, const int *chr, int t)
{
    int i;
    sBr.screen = BR_RECORDS;
    sBr.t = t;
    sBr.n = n < 0 ? 0 : (n > 10 ? 10 : n);
    for (i = 0; i < sBr.n; i++) {
        sBr.recCs[i] = cs[i];
        sBr.recChr[i] = chr[i];
    }
}

void Port_BrWin(int chr, int cs, int rank, int record, int bestCs, int showStart)
{
    sBr.screen = BR_WIN;
    sBr.chr = chr;
    sBr.cs = cs;
    sBr.rank = rank;
    sBr.record = record;
    sBr.best = bestCs;
    sBr.showStart = showStart;
}

void Port_BrLose(int chr, int done, int total, int showStart)
{
    sBr.screen = BR_LOSE;
    sBr.chr = chr;
    sBr.done = done;
    sBr.total = total;
    sBr.showStart = showStart;
}

int Port_BrActive(void) { return sBr.screen != BR_NONE; }

// Called once per frame after the GBA picture is drawn: draws the screen asked for this frame, if any.
void Port_BrCompose(u16 *frame)
{
    // the top right corner is always the page on the menu screens
    sPageWhite = 0x7FFF, sPageLevel = 31;
    if (sBr.screen == BR_MAIN || sBr.screen == BR_SETUP || sBr.screen == BR_RECORDS) {
        u16 c = frame[DISPLAY_WIDTH - 1] & 0x7FFF;
        if ((c & 31) == ((c >> 5) & 31) && (c & 31) == ((c >> 10) & 31)) // grey: the page, not the band
            sPageWhite = c, sPageLevel = c & 31;
    }
    switch (sBr.screen) {
        case BR_MAIN:
            sBehindBand = 1;
            DrawMain(frame);
            sBehindBand = 0;
            break;
        case BR_SETUP:
            DrawSetup(frame);
            break;
        case BR_RECORDS:
            DrawRecords(frame);
            break;
        case BR_WIN:
            DrawWin(frame);
            break;
        case BR_LOSE:
            DrawLose(frame);
            break;
    }
    sBr.screen = BR_NONE;
}

#endif // PORT_HAS_OPTIONS
