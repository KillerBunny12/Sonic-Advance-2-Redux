// PC port only: the OPTIONS screen (the game's own page and the PC tabs), drawn straight into the game picture,
// one game pixel per pixel, from the art in port_options_gfx.h (tools/options_ui). Each frame the options code
// says what is on the page (Port_OpUi*); the picture is drawn once the GBA layers are done (Port_OpUiCompose).

#include <math.h>
#include <stdio.h>
#include <string.h>
#include "global.h"
#include "platform/port_options.h"

#if PORT_HAS_OPTIONS
#include "platform/port_options_ui.h"

typedef struct {
    u16 w, h;
    const u16 *px;
} OpPiece;
typedef struct {
    u16 ch;
    u8 w, h;
    double off;
    const u8 *lv; // blend level per pixel: 0 none, 1..3 = 1/3, 2/3, all of the ink
} OpGlyph;

#include "port_options_gfx.h"

#define OP_MAX_ROWS 12
#define OP_MAX_TABS 8

typedef struct {
    char label[40];
    char value[40];
    u8 hasValue, arrows, capture, captureOn;
} OpRow;

static struct {
    u8 asked, keepPopups;
    u8 ntabs, curTab, nrows;
    s8 cursor;
    char tabs[OP_MAX_TABS][16];
    OpRow rows[OP_MAX_ROWS];
    char help[128];
} sOp;

static u8 sLv[32]; // 8-bit value of each 5-bit level, as the art uses them

static void InitLevels(void)
{
    int k;
    if (sLv[31])
        return;
    for (k = 0; k < 32; k++)
        sLv[k] = (u8)((k * 255) / 31);
}

// nearest 5-bit level (ties go to the lower one)
static int Snap(double v)
{
    int k, best = 0;
    for (k = 1; k < 32; k++)
        if (fabs(sLv[k] - v) < fabs(sLv[best] - v))
            best = k;
    return best;
}

static u16 C555(const u8 *rgb) { return (rgb[0] >> 3) | ((rgb[1] >> 3) << 5) | ((rgb[2] >> 3) << 10); }

static void Piece(u16 *dst, const OpPiece *p, int x, int y)
{
    int i, j;
    for (j = 0; j < p->h; j++) {
        int Y = y + j;
        if (Y < 0 || Y >= DISPLAY_HEIGHT)
            continue;
        for (i = 0; i < p->w; i++) {
            u16 c = p->px[j * p->w + i];
            int X = x + i;
            if ((c & 0x8000) && X >= 0 && X < DISPLAY_WIDTH)
                dst[Y * DISPLAY_WIDTH + X] = c & 0x7FFF;
        }
    }
}

static void FillRow(u16 *dst, int x, int y, int w, u16 c)
{
    int i;
    if (y < 0 || y >= DISPLAY_HEIGHT)
        return;
    for (i = x < 0 ? 0 : x; i < x + w && i < DISPLAY_WIDTH; i++)
        dst[y * DISPLAY_WIDTH + i] = c;
}

// option bar, 12 rows: row j is w - 3 + (11 - j) * 3 / 12 + 1 wide
static void SlantBar(u16 *dst, int x, int y, int w, u16 c)
{
    int j;
    for (j = 0; j < 12; j++)
        FillRow(dst, x, y + j, w - 3 + (11 - j) * 3 / 12 + 1, c);
}

// value tag / tab, 12 rows: row j starts (11 - j) * 3 / 12 pixels right of x
static void Tag(u16 *dst, int x, int y, int w, u16 c)
{
    int j;
    for (j = 0; j < 12; j++)
        FillRow(dst, x + (11 - j) * 3 / 12, y + j, w, c);
}

static int TextW(double pitch, const char *s) { return (int)rint(strlen(s) * pitch); }

// glyph i at round(x + i * pitch + off); every glyph pixel mixes the ink into what is there
static void Text(u16 *dst, const OpGlyph *glyphs, int count, double pitch, const double *ramp, const u8 *ink, int x, int y,
                 const char *s)
{
    int i, k, gi, gj;
    for (i = 0; s[i]; i++) {
        int ch = s[i];
        const OpGlyph *g = NULL;
        int gx;
        if (ch >= 'a' && ch <= 'z')
            ch -= 32;
        if (ch == ' ')
            continue;
        for (k = 0; k < count; k++)
            if (glyphs[k].ch == ch) {
                g = &glyphs[k];
                break;
            }
        if (g == NULL)
            continue;
        gx = (int)rint(x + i * pitch + g->off);
        for (gj = 0; gj < g->h; gj++) {
            int Y = y + gj;
            if (Y < 0 || Y >= DISPLAY_HEIGHT)
                continue;
            for (gi = 0; gi < g->w; gi++) {
                int X = gx + gi, l = g->lv[gj * g->w + gi];
                u16 *p, c;
                double q;
                int r, gg, b;
                if (!l || X < 0 || X >= DISPLAY_WIDTH)
                    continue;
                q = ramp[l];
                p = &dst[Y * DISPLAY_WIDTH + X];
                c = *p;
                r = Snap(sLv[c & 31] * (1 - q) + ink[0] * q);
                gg = Snap(sLv[(c >> 5) & 31] * (1 - q) + ink[1] * q);
                b = Snap(sLv[(c >> 10) & 31] * (1 - q) + ink[2] * q);
                *p = r | (gg << 5) | (b << 10);
            }
        }
    }
}

#define ROW_TEXT(dst, inkArr, x, y, s)                                                                                \
    Text(dst, sOpGlyphs_row, (int)(sizeof(sOpGlyphs_row) / sizeof(sOpGlyphs_row[0])), OP_PITCH_ROW, sOpRamp_row, inkArr, \
         x, y, s)
#define CAP_TEXT(dst, inkArr, x, y, s)                                                                                  \
    Text(dst, sOpGlyphs_caption, (int)(sizeof(sOpGlyphs_caption) / sizeof(sOpGlyphs_caption[0])), OP_PITCH_CAPTION,   \
         sOpRamp_caption, inkArr, x, y, s)

// help text: one line if it fits, else the most even split into two lines, else into three
static int SplitHelp(const char *s, char out[3][64])
{
    char words[24][40];
    int nw = 0, len = (int)strlen(s), i, k, l, best = 1000, bk = -1, bl = -1;
    const char *p = s;
    if (len <= 37) {
        snprintf(out[0], 64, "%s", s);
        return 1;
    }
    while (*p && nw < 24) {
        int n = 0;
        while (*p == ' ')
            p++;
        if (!*p)
            break;
        while (*p && *p != ' ' && n < 39)
            words[nw][n++] = *p++;
        words[nw][n] = 0;
        nw++;
    }
#define SPAN(a, b, buf)                                                                                                \
    do {                                                                                                               \
        int q_;                                                                                                        \
        buf[0] = 0;                                                                                                    \
        for (q_ = (a); q_ < (b); q_++) {                                                                               \
            if (q_ > (a))                                                                                              \
                strcat(buf, " ");                                                                                      \
            strcat(buf, words[q_]);                                                                                    \
        }                                                                                                              \
    } while (0)
    for (k = 1; k < nw; k++) {
        char a[64], b[64];
        int m;
        SPAN(0, k, a);
        SPAN(k, nw, b);
        if ((int)strlen(a) <= 37 && (int)strlen(b) <= 37) {
            m = (int)strlen(a) > (int)strlen(b) ? (int)strlen(a) : (int)strlen(b);
            if (m < best) {
                best = m;
                bk = k;
            }
        }
    }
    if (bk >= 0) {
        SPAN(0, bk, out[0]);
        SPAN(bk, nw, out[1]);
        return 2;
    }
    for (k = 1; k < nw; k++)
        for (l = k + 1; l < nw; l++) {
            char a[64], b[64], c[64];
            int m;
            SPAN(0, k, a);
            SPAN(k, l, b);
            SPAN(l, nw, c);
            if ((int)strlen(a) <= 37 && (int)strlen(b) <= 37 && (int)strlen(c) <= 37) {
                m = (int)strlen(a);
                if ((int)strlen(b) > m)
                    m = (int)strlen(b);
                if ((int)strlen(c) > m)
                    m = (int)strlen(c);
                if (m < best) {
                    best = m;
                    bk = k;
                    bl = l;
                }
            }
        }
    if (bk >= 0) {
        SPAN(0, bk, out[0]);
        SPAN(bk, bl, out[1]);
        SPAN(bl, nw, out[2]);
        return 3;
    }
#undef SPAN
    for (i = 0; i < 3; i++)
        snprintf(out[i], 64, "%.37s", len > i * 37 ? s + i * 37 : "");
    return 3;
}

void Port_OpUiBegin(int ntabs, int curTab)
{
    memset(&sOp, 0, sizeof(sOp));
    sOp.ntabs = ntabs > OP_MAX_TABS ? OP_MAX_TABS : ntabs;
    sOp.curTab = curTab;
    sOp.cursor = -1;
}

void Port_OpUiTab(int i, const char *name)
{
    if (i >= 0 && i < OP_MAX_TABS)
        snprintf(sOp.tabs[i], sizeof(sOp.tabs[i]), "%s", name);
}

void Port_OpUiRow(const char *label, const char *value, int arrows, int capture, int captureOn)
{
    OpRow *r;
    if (sOp.nrows >= OP_MAX_ROWS)
        return;
    r = &sOp.rows[sOp.nrows++];
    snprintf(r->label, sizeof(r->label), "%s", label);
    r->hasValue = value != NULL;
    snprintf(r->value, sizeof(r->value), "%s", (value == NULL || value[0] == 0 || !strcmp(value, "-")) ? "--" : value);
    r->arrows = arrows;
    r->capture = capture;
    r->captureOn = captureOn;
}

void Port_OpUiEnd(int cursor, const char *help, int keepPopups)
{
    sOp.cursor = cursor;
    snprintf(sOp.help, sizeof(sOp.help), "%s", help ? help : "");
    sOp.keepPopups = keepPopups;
    sOp.asked = 1;
}

int Port_OpUiActive(void) { return sOp.asked; }

static u16 sGba[DISPLAY_WIDTH * DISPLAY_HEIGHT];

void Port_OpUiCompose(u16 *f)
{
    static const u8 inkTabSel[3] = OP_INK_TAB_SEL, inkTabUnsel[3] = OP_INK_TAB_UNSEL;
    static const u8 inkLabSel[3] = OP_INK_LABEL_SEL, inkLabUnsel[3] = OP_INK_LABEL_UNSEL;
    static const u8 inkValSel[3] = OP_INK_VALUE_SEL, inkValUnsel[3] = OP_INK_VALUE_UNSEL;
    static const u8 inkCap[3] = OP_INK_VALUE_CAPTURE, inkHelp[3] = OP_INK_CAPTION;
    static const u8 colTab[3] = OP_TAB_COL, colTabCur[3] = OP_TAB_CUR_COL;
    static const u8 colRow[3] = OP_ROW_COL, colSel[3] = OP_ROW_SEL_COL, colTag[3] = OP_ROW_TAG_COL;
    static const u8 white[3] = { 255, 255, 255 };
    char lines[3][64];
    int i, n, pitch, tagw = 0, nl;
    if (!sOp.asked)
        return;
    sOp.asked = 0;
    InitLevels();
    if (sOp.keepPopups)
        memcpy(sGba, f, sizeof(sGba));

    Piece(f, &sOp_bg_options, 0, 0);
    // tab column
    for (i = 0; i < sOp.ntabs; i++) {
        int y = OP_TAB_Y0 + i * OP_TAB_PITCH;
        if (i == sOp.curTab) {
            Tag(f, 0, y, OP_TAB_W + OP_TAB_CUR_EXTRA, C555(colTabCur));
            ROW_TEXT(f, inkTabSel, OP_TAB_TEXT_X, y + 1, sOp.tabs[i]);
        } else {
            Tag(f, 0, y, OP_TAB_W, C555(colTab));
            ROW_TEXT(f, inkTabUnsel, OP_TAB_TEXT_X, y + 1, sOp.tabs[i]);
        }
    }
    Piece(f, &sOp_icon_L, OP_TAB_ICON_X, OP_TAB_Y0 - 13);
    Piece(f, &sOp_icon_R, OP_TAB_ICON_X, OP_TAB_Y0 + sOp.ntabs * OP_TAB_PITCH + 1);

    // rows
    n = sOp.nrows;
    if (n > 0) {
        pitch = OP_ROW_BAND / n;
        if (pitch > OP_ROW_MAX_PITCH)
            pitch = OP_ROW_MAX_PITCH;
        for (i = 0; i < n; i++)
            if (sOp.rows[i].hasValue && TextW(OP_PITCH_ROW, sOp.rows[i].value) > tagw)
                tagw = TextW(OP_PITCH_ROW, sOp.rows[i].value);
        if (tagw < OP_ROW_TAG_MIN_TEXT)
            tagw = OP_ROW_TAG_MIN_TEXT;
        tagw += OP_ROW_TAG_PAD;
        for (i = 0; i < n; i++) {
            const OpRow *r = &sOp.rows[i];
            int y = OP_ROW_Y0 + i * pitch, s = i == sOp.cursor;
            int bx = OP_ROW_X0 - (s ? OP_ROW_SEL_SHIFT : 0);
            SlantBar(f, bx, y, OP_ROW_X1 - bx, C555(s ? colSel : colRow));
            ROW_TEXT(f, s ? inkLabSel : inkLabUnsel, bx + 8, y + 1, r->label);
            if (!r->hasValue)
                continue;
            if (r->capture) {
                const char *v = r->capture == 2 ? "PRESS A BUTTON" : "PRESS A KEY";
                int w = TextW(OP_PITCH_ROW, v) + OP_ROW_TAG_PAD, tx;
                if (w < tagw)
                    w = tagw;
                tx = OP_ROW_X1 - w;
                Tag(f, tx, y, w, C555(white));
                if (r->captureOn)
                    ROW_TEXT(f, inkCap, tx + 2 + (w - TextW(OP_PITCH_ROW, v)) / 2, y + 1, v);
                continue;
            }
            {
                int tx = OP_ROW_X1 - tagw;
                Tag(f, tx, y, tagw, C555(s ? white : colTag));
                ROW_TEXT(f, s ? inkValSel : inkValUnsel, tx + 2 + (tagw - TextW(OP_PITCH_ROW, r->value)) / 2, y + 1, r->value);
                if (s && r->arrows) {
                    Piece(f, &sOp_arrow_l, tx + 3, y);
                    Piece(f, &sOp_arrow_r, tx + tagw - 9, y);
                }
            }
        }
    }

    // help box
    nl = SplitHelp(sOp.help, lines);
    {
        const OpPiece *box = nl == 3 ? &sOp_help_box3 : &sOp_help_box12;
        int bx = nl == 3 ? OP_HELP_BOX3_X : OP_HELP_BOX12_X, by = nl == 3 ? OP_HELP_BOX3_Y : OP_HELP_BOX12_Y;
        int bw = nl == 3 ? OP_HELP_BOX3_W : OP_HELP_BOX12_W, bh = nl == 3 ? OP_HELP_BOX3_H : OP_HELP_BOX12_H;
        Piece(f, box, bx, by);
        for (i = 0; i < nl; i++)
            CAP_TEXT(f, inkHelp, bx + (bw - TextW(OP_PITCH_CAPTION, lines[i])) / 2, by + (bh - nl * 15) / 2 + i * 15 - 1, lines[i]);
    }

    // the screen fades of the game's own page darken everything drawn here the same way
    {
        int bld = REG_BLDCNT, evy = REG_BLDY & 31, mode = (bld >> 6) & 3, k;
        if (evy > 16)
            evy = 16;
        if ((mode == 2 || mode == 3) && evy > 0 && (bld & 0x3F)) {
            for (k = 0; k < DISPLAY_WIDTH * DISPLAY_HEIGHT; k++) {
                int c = f[k], r = c & 31, g = (c >> 5) & 31, b = (c >> 10) & 31;
                if (mode == 3) {
                    r -= r * evy / 16, g -= g * evy / 16, b -= b * evy / 16;
                } else {
                    r += (31 - r) * evy / 16, g += (31 - g) * evy / 16, b += (31 - b) * evy / 16;
                }
                f[k] = r | (g << 5) | (b << 10);
            }
        }
    }

    // a menu of the game's own (PLAYER DATA, LEVEL, TIME UP) is open: keep its pixels, the ones that are not plain background
    if (sOp.keepPopups) {
        int k;
        for (k = 0; k < DISPLAY_WIDTH * DISPLAY_HEIGHT; k++) {
            u16 b = sOp_bg_options.px[k] & 0x7FFF;
            if ((sGba[k] & 0x7FFF) != b)
                f[k] = sGba[k];
        }
    }
}

#endif // PORT_HAS_OPTIONS
