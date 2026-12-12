// Immediate-mode drawing helpers for the launcher (SDL_Renderer + stb_truetype + nanosvg).
#include "ui.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_STATIC
#include "../third/stb_truetype.h"
#define NANOSVG_IMPLEMENTATION
#include "../third/nanosvg.h"
#define NANOSVGRAST_IMPLEMENTATION
#include "../third/nanosvgrast.h"

UI ui;

#define SKEW 0.24933f // tan(14 deg)

static stbtt_fontinfo sFont[F_COUNT];
static const unsigned char *sFontData[F_COUNT];

static const int sExtra[] = { 0x2022, 0x2026, 0x2013, 0x2014, 0xA9, 0xB7, 0x2019, 0x201C, 0x201D, 0xE9, 0xF1, 0xBF, 0xA1 };
#define NEXTRA ((int)(sizeof(sExtra) / sizeof(sExtra[0])))

typedef struct {
    int font, px;
    SDL_Texture *tex;
    int tw, th;
    stbtt_packedchar ascii[95];
    stbtt_packedchar extra[NEXTRA];
    float ascent;
    unsigned last_used;
} Atlas;

#define MAX_ATLAS 48
static Atlas sAtlas[MAX_ATLAS];
static int sAtlasCount;
static unsigned sFrame;

typedef struct {
    int icon, px;
    SDL_Texture *tex;
} IconTex;
#define MAX_ICONS 64
static IconTex sIcons[MAX_ICONS];
static int sIconCount;

static const char *const sIconSvg[IC_COUNT] = {
    [IC_REFRESH] = "<svg viewBox='0 0 24 24' fill='none' stroke='#FFFFFF' stroke-width='2.5' stroke-linecap='round' stroke-linejoin='round'><path d='M21 12a9 9 0 1 1-3-6.7L21 8'/><path d='M21 3v5h-5'/></svg>",
    [IC_GEAR] = "<svg viewBox='0 0 24 24' fill='none' stroke='#FFFFFF' stroke-width='2.5' stroke-linecap='round' stroke-linejoin='round'><circle cx='12' cy='12' r='3'/><path d='M12 2v3M12 19v3M4.2 4.2l2.1 2.1M17.7 17.7l2.1 2.1M2 12h3M19 12h3M4.2 19.8l2.1-2.1M17.7 6.3l2.1-2.1'/></svg>",
    [IC_FOLDER] = "<svg viewBox='0 0 24 24' fill='none' stroke='#FFFFFF' stroke-width='2.5' stroke-linecap='round' stroke-linejoin='round'><path d='M3 7a2 2 0 0 1 2-2h4l2 2h8a2 2 0 0 1 2 2v8a2 2 0 0 1-2 2H5a2 2 0 0 1-2-2z'/></svg>",
    [IC_MUSIC] = "<svg viewBox='0 0 24 24' fill='none' stroke='#FFFFFF' stroke-width='2.5' stroke-linecap='round' stroke-linejoin='round'><path d='M9 18V5l12-2v13'/><circle cx='6' cy='18' r='3'/><circle cx='18' cy='16' r='3'/></svg>",
    [IC_MUSIC_OFF] = "<svg viewBox='0 0 24 24' fill='none' stroke='#FFFFFF' stroke-width='2.5' stroke-linecap='round' stroke-linejoin='round'><path d='M9 18V5l12-2v13'/><circle cx='6' cy='18' r='3'/><circle cx='18' cy='16' r='3'/><path d='M3 3l18 18'/></svg>",
    [IC_CLOSE] = "<svg viewBox='0 0 24 24' fill='none' stroke='#FFFFFF' stroke-width='3' stroke-linecap='round'><path d='M6 6l12 12M18 6L6 18'/></svg>",
    [IC_BACK] = "<svg viewBox='0 0 24 24' fill='none' stroke='#FFFFFF' stroke-width='3' stroke-linecap='round' stroke-linejoin='round'><path d='M15 18l-6-6 6-6'/></svg>",
    [IC_LIST] = "<svg viewBox='0 0 24 24' fill='none' stroke='#FFFFFF' stroke-width='2.5' stroke-linecap='round' stroke-linejoin='round'><path d='M4 6h16M4 12h16M4 18h10'/></svg>",
    [IC_GITHUB] = "<svg viewBox='0 0 16 16' fill='#FFFFFF'><path d='M8 0C3.58 0 0 3.58 0 8c0 3.54 2.29 6.53 5.47 7.59.4.07.55-.17.55-.38 0-.19-.01-.82-.01-1.49-2.01.37-2.53-.49-2.69-.94-.09-.23-.48-.94-.82-1.13-.28-.15-.68-.52-.01-.53.63-.01 1.08.58 1.23.82.72 1.21 1.87.87 2.33.66.07-.52.28-.87.51-1.07-1.78-.2-3.64-.89-3.64-3.95 0-.87.31-1.59.82-2.15-.08-.2-.36-1.02.08-2.12 0 0 .67-.21 2.2.82.64-.18 1.32-.27 2-.27.68 0 1.36.09 2 .27 1.53-1.04 2.2-.82 2.2-.82.44 1.1.16 1.92.08 2.12.51.56.82 1.27.82 2.15 0 3.07-1.87 3.75-3.65 3.95.29.25.54.73.54 1.48 0 1.07-.01 1.93-.01 2.2 0 .21.15.46.55.38A8.013 8.013 0 0 0 16 8c0-4.42-3.58-8-8-8z'/></svg>",
    [IC_CHECK] = "<svg viewBox='0 0 24 24' fill='none' stroke='#FFFFFF' stroke-width='2.5' stroke-linecap='round' stroke-linejoin='round'><path d='M20 6L9 17l-5-5'/></svg>",
    [IC_X] = "<svg viewBox='0 0 24 24' fill='#FFFFFF'><path d='M18.244 2.25h3.308l-7.227 8.26 8.502 11.24H16.17l-5.214-6.817L4.99 21.75H1.68l7.73-8.835L1.254 2.25H8.08l4.713 6.231zm-1.161 17.52h1.833L7.084 4.126H5.117z'/></svg>",
    [IC_ROM] = "<svg viewBox='0 0 24 24' fill='none' stroke='#FFFFFF' stroke-width='2' stroke-linecap='round' stroke-linejoin='round'><rect x='3' y='6' width='18' height='12' rx='2'/><path d='M7 10v4M5 12h4'/><circle cx='16' cy='11' r='1'/><circle cx='18' cy='13' r='1'/></svg>",
};

int ui_init(SDL_Window *win, SDL_Renderer *ren, const unsigned char *const fonts[F_COUNT], const int font_sizes[F_COUNT])
{
    (void)font_sizes;
    memset(&ui, 0, sizeof(ui));
    ui.win = win;
    ui.ren = ren;
    for (int i = 0; i < F_COUNT; i++) {
        sFontData[i] = fonts[i];
        if (!stbtt_InitFont(&sFont[i], fonts[i], stbtt_GetFontOffsetForIndex(fonts[i], 0))) return -1;
    }
    SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_BLEND);
    ui_layout();
    return 0;
}

void ui_layout(void)
{
    int w, h;
    SDL_GetRendererOutputSize(ui.ren, &w, &h);
    float sx = w / 960.0f, sy = h / 540.0f;
    ui.scale = sx < sy ? sx : sy;
    ui.ox = (w - 960.0f * ui.scale) * 0.5f;
    ui.oy = (h - 540.0f * ui.scale) * 0.5f;
}

void ui_frame_begin(void)
{
    sFrame++;
    ui.cursor_hand = 0;
    int px, py;
    Uint32 b = SDL_GetMouseState(&px, &py);
    // mouse coords are in window points; convert to output pixels
    int ww, wh, ow, oh;
    SDL_GetWindowSize(ui.win, &ww, &wh);
    SDL_GetRendererOutputSize(ui.ren, &ow, &oh);
    float fx = ww ? (float)ow / ww : 1, fy = wh ? (float)oh / wh : 1;
    ui.mx = (int)((px * fx - ui.ox) / ui.scale);
    ui.my = (int)((py * fy - ui.oy) / ui.scale);
    ui.mdown = (b & SDL_BUTTON_LMASK) != 0;
}

static SDL_Cursor *sHand, *sArrow;
void ui_frame_end(void)
{
    if (!sHand) {
        sHand = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_HAND);
        sArrow = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_ARROW);
    }
    SDL_SetCursor(ui.cursor_hand ? sHand : sArrow);
    ui.clicked = 0;
    ui.rclicked = 0;
    ui.wheel = 0;
}

static inline float X(float x) { return ui.ox + x * ui.scale; }
static inline float Y(float y) { return ui.oy + y * ui.scale; }

static SDL_Color sc(Col c) { return (SDL_Color){ c.r, c.g, c.b, c.a }; }

void ui_quad(float x0, float y0, float x1, float y1, float x2, float y2, float x3, float y3, Col c)
{
    SDL_Vertex v[4];
    float xs[4] = { x0, x1, x2, x3 }, ys[4] = { y0, y1, y2, y3 };
    for (int i = 0; i < 4; i++) {
        v[i].position.x = X(xs[i]);
        v[i].position.y = Y(ys[i]);
        v[i].color = sc(c);
        v[i].tex_coord.x = v[i].tex_coord.y = 0;
    }
    int idx[6] = { 0, 1, 2, 0, 2, 3 };
    SDL_RenderGeometry(ui.ren, NULL, v, 4, idx, 6);
}

void ui_tri(float x0, float y0, float x1, float y1, float x2, float y2, Col c)
{
    SDL_Vertex v[3];
    float xs[3] = { x0, x1, x2 }, ys[3] = { y0, y1, y2 };
    for (int i = 0; i < 3; i++) {
        v[i].position.x = X(xs[i]);
        v[i].position.y = Y(ys[i]);
        v[i].color = sc(c);
        v[i].tex_coord.x = v[i].tex_coord.y = 0;
    }
    SDL_RenderGeometry(ui.ren, NULL, v, 3, NULL, 0);
}

void ui_rect(float x, float y, float w, float h, Col c) { ui_quad(x, y, x + w, y, x + w, y + h, x, y + h, c); }

void ui_rot_rect(float x, float y, float w, float h, float deg, Col c)
{
    float a = deg * 3.14159265f / 180.0f, cs = cosf(a), sn = sinf(a);
    float cx = x + w / 2, cy = y + h / 2;
    float px[4] = { -w / 2, w / 2, w / 2, -w / 2 }, py[4] = { -h / 2, -h / 2, h / 2, h / 2 };
    float rx[4], ry[4];
    for (int i = 0; i < 4; i++) {
        rx[i] = cx + px[i] * cs - py[i] * sn;
        ry[i] = cy + px[i] * sn + py[i] * cs;
    }
    ui_quad(rx[0], ry[0], rx[1], ry[1], rx[2], ry[2], rx[3], ry[3], c);
}

void ui_skew(float x, float y, float w, float h, Col c)
{
    float d = h * 0.5f * SKEW;
    ui_quad(x + d, y, x + w + d, y, x + w - d, y + h, x - d, y + h, c);
}

void ui_bar(float x, float y, float w, float h, Col fill, float border, float shadow, Col shadow_col)
{
    if (shadow > 0) ui_skew(x + shadow, y + shadow, w, h, shadow_col);
    ui_skew(x, y, w, h, HEX(C_INK));
    // inner parallelogram inset by border (horizontal inset grows a bit with the slant)
    float b = border;
    ui_skew(x + b * 1.03f, y + b, w - 2 * b * 1.03f, h - 2 * b, fill);
}

void ui_box(float x, float y, float w, float h, Col fill, float border, float shadow)
{
    if (shadow > 0) ui_rect(x + shadow, y + shadow, w, h, HEX(C_INK));
    ui_rect(x, y, w, h, HEX(C_INK));
    ui_rect(x + border, y + border, w - 2 * border, h - 2 * border, fill);
}

/* ---------------- text ---------------- */

static Atlas *get_atlas(int font, float size)
{
    int px = (int)lroundf(size * ui.scale);
    if (px < 4) px = 4;
    for (int i = 0; i < sAtlasCount; i++)
        if (sAtlas[i].font == font && sAtlas[i].px == px) {
            sAtlas[i].last_used = sFrame;
            return &sAtlas[i];
        }
    Atlas *a;
    if (sAtlasCount < MAX_ATLAS) a = &sAtlas[sAtlasCount++];
    else {
        a = &sAtlas[0];
        for (int i = 1; i < MAX_ATLAS; i++)
            if (sAtlas[i].last_used < a->last_used) a = &sAtlas[i];
        SDL_DestroyTexture(a->tex);
    }
    memset(a, 0, sizeof(*a));
    a->font = font;
    a->px = px;
    a->last_used = sFrame;
    int tw = 512, th = 256;
    unsigned char *bmp = NULL;
    for (;;) {
        bmp = calloc(tw, th);
        stbtt_pack_context pc;
        stbtt_PackBegin(&pc, bmp, tw, th, 0, 1, NULL);
        stbtt_PackSetOversampling(&pc, px < 40 ? 2 : 1, 1);
        stbtt_pack_range r[2];
        memset(r, 0, sizeof(r));
        r[0].font_size = (float)px;
        r[0].first_unicode_codepoint_in_range = 32;
        r[0].num_chars = 95;
        r[0].chardata_for_range = a->ascii;
        r[1].font_size = (float)px;
        r[1].array_of_unicode_codepoints = (int *)sExtra;
        r[1].num_chars = NEXTRA;
        r[1].chardata_for_range = a->extra;
        int ok = stbtt_PackFontRanges(&pc, sFontData[font], 0, r, 2);
        stbtt_PackEnd(&pc);
        if (ok || tw >= 4096) break;
        free(bmp);
        if (th < tw) th *= 2;
        else tw *= 2;
    }
    Uint32 *rgba = malloc((size_t)tw * th * 4);
    for (int i = 0; i < tw * th; i++) rgba[i] = ((Uint32)bmp[i] << 24) | 0xFFFFFF;
    free(bmp);
    a->tex = SDL_CreateTexture(ui.ren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, tw, th);
    SDL_UpdateTexture(a->tex, NULL, rgba, tw * 4);
    SDL_SetTextureBlendMode(a->tex, SDL_BLENDMODE_BLEND);
    free(rgba);
    a->tw = tw;
    a->th = th;
    int asc, desc, gap;
    stbtt_GetFontVMetrics(&sFont[font], &asc, &desc, &gap);
    a->ascent = asc * stbtt_ScaleForPixelHeight(&sFont[font], (float)px);
    return a;
}

static int next_cp(const char **s)
{
    const unsigned char *p = (const unsigned char *)*s;
    int c = *p;
    if (c < 0x80) { *s += 1; return c; }
    if ((c & 0xE0) == 0xC0 && p[1]) { *s += 2; return ((c & 31) << 6) | (p[1] & 63); }
    if ((c & 0xF0) == 0xE0 && p[1] && p[2]) { *s += 3; return ((c & 15) << 12) | ((p[1] & 63) << 6) | (p[2] & 63); }
    *s += 1;
    return '?';
}

static stbtt_packedchar *glyph(Atlas *a, int cp)
{
    if (cp >= 32 && cp < 127) return &a->ascii[cp - 32];
    for (int i = 0; i < NEXTRA; i++)
        if (sExtra[i] == cp) return &a->extra[i];
    return &a->ascii['?' - 32];
}

float ui_text_w(int font, float size, const char *s, float spacing)
{
    Atlas *a = get_atlas(font, size);
    float w = 0;
    int n = 0;
    while (*s) {
        int cp = next_cp(&s);
        w += glyph(a, cp)->xadvance;
        n++;
    }
    return w / ui.scale + (n > 0 ? (n - 1) * spacing : 0);
}

float ui_text(int font, float size, float x, float y, Col c, const char *s, float spacing)
{
    Atlas *a = get_atlas(font, size);
    float px = X(x), py = Y(y) + a->ascent;
    px = floorf(px + 0.5f);
    py = floorf(py + 0.5f);
    SDL_SetTextureColorMod(a->tex, c.r, c.g, c.b);
    SDL_SetTextureAlphaMod(a->tex, c.a);
    float x0 = px;
    while (*s) {
        int cp = next_cp(&s);
        stbtt_aligned_quad q;
        float fx = px, fy = py;
        stbtt_packedchar *g = glyph(a, cp);
        // stbtt_GetPackedQuad needs an array base; emulate it for a single char
        float ipw = 1.0f / a->tw, iph = 1.0f / a->th;
        q.x0 = fx + g->xoff;
        q.y0 = fy + g->yoff;
        q.x1 = fx + g->xoff2;
        q.y1 = fy + g->yoff2;
        q.s0 = g->x0 * ipw;
        q.t0 = g->y0 * iph;
        q.s1 = g->x1 * ipw;
        q.t1 = g->y1 * iph;
        if (cp != ' ') {
            SDL_Rect src = { g->x0, g->y0, g->x1 - g->x0, g->y1 - g->y0 };
            SDL_FRect dst = { q.x0, q.y0, q.x1 - q.x0, q.y1 - q.y0 };
            SDL_RenderCopyF(ui.ren, a->tex, &src, &dst);
        }
        px += g->xadvance + spacing * ui.scale;
    }
    return (px - x0) / ui.scale;
}

void ui_text_shadow(int font, float size, float x, float y, Col c, const char *s, float spacing, float off, Col sc_)
{
    ui_text(font, size, x + off, y + off, sc_, s, spacing);
    ui_text(font, size, x, y, c, s, spacing);
}

float ui_text_wrap(int font, float size, float x, float y, float w, float line_h, Col c, const char *s, int draw)
{
    char line[1024];
    float cy = y;
    const char *p = s;
    while (*p) {
        // take words while they fit
        int len = 0, last_space = -1;
        const char *q = p;
        while (*q && *q != '\n') {
            if (len >= (int)sizeof(line) - 2) break;
            line[len++] = *q;
            line[len] = 0;
            if (*q == ' ') last_space = len - 1;
            if (ui_text_w(font, size, line, 0) > w && last_space > 0) {
                len = last_space;
                line[len] = 0;
                q = p + len + 1;
                goto emit;
            }
            q++;
        }
        line[len] = 0;
        if (*q == '\n') q++;
    emit:
        if (draw) ui_text(font, size, x, cy, c, line, 0);
        cy += line_h;
        p = q;
    }
    return cy - y;
}

/* ---------------- icons / images ---------------- */

void ui_icon(int icon, float cx, float cy, float size, Col c)
{
    int px = (int)lroundf(size * ui.scale);
    if (px < 4) px = 4;
    SDL_Texture *t = NULL;
    for (int i = 0; i < sIconCount; i++)
        if (sIcons[i].icon == icon && sIcons[i].px == px) { t = sIcons[i].tex; break; }
    if (!t) {
        char *buf = strdup(sIconSvg[icon]);
        NSVGimage *img = nsvgParse(buf, "px", 96);
        free(buf);
        if (!img) return;
        unsigned char *pix = calloc((size_t)px * px, 4);
        NSVGrasterizer *r = nsvgCreateRasterizer();
        float sc = px / (img->width > img->height ? img->width : img->height);
        nsvgRasterize(r, img, 0, 0, sc, pix, px, px, px * 4);
        nsvgDeleteRasterizer(r);
        nsvgDelete(img);
        t = SDL_CreateTexture(ui.ren, SDL_PIXELFORMAT_ABGR8888, SDL_TEXTUREACCESS_STATIC, px, px);
        SDL_UpdateTexture(t, NULL, pix, px * 4);
        SDL_SetTextureBlendMode(t, SDL_BLENDMODE_BLEND);
        free(pix);
        if (sIconCount == MAX_ICONS) {
            SDL_DestroyTexture(sIcons[0].tex);
            memmove(sIcons, sIcons + 1, sizeof(IconTex) * (MAX_ICONS - 1));
            sIconCount--;
        }
        sIcons[sIconCount++] = (IconTex){ icon, px, t };
    }
    SDL_SetTextureColorMod(t, c.r, c.g, c.b);
    SDL_SetTextureAlphaMod(t, c.a);
    SDL_FRect d = { floorf(X(cx) - px / 2.0f + 0.5f), floorf(Y(cy) - px / 2.0f + 0.5f), (float)px, (float)px };
    SDL_RenderCopyF(ui.ren, t, NULL, &d);
}

void ui_image(SDL_Texture *t, float x, float y, float w, float h)
{
    if (!t) return;
    SDL_FRect d = { X(x), Y(y), w * ui.scale, h * ui.scale };
    SDL_RenderCopyF(ui.ren, t, NULL, &d);
}

void ui_clip(float x, float y, float w, float h)
{
    SDL_Rect r = { (int)X(x), (int)Y(y), (int)ceilf(w * ui.scale), (int)ceilf(h * ui.scale) };
    SDL_RenderSetClipRect(ui.ren, &r);
}
void ui_noclip(void) { SDL_RenderSetClipRect(ui.ren, NULL); }

int ui_hover(float x, float y, float w, float h)
{
    return ui.mx >= x && ui.mx < x + w && ui.my >= y && ui.my < y + h;
}

int ui_click(float x, float y, float w, float h)
{
    int hv = ui_hover(x, y, w, h);
    if (hv) ui.cursor_hand = 1;
    return hv && ui.clicked;
}
