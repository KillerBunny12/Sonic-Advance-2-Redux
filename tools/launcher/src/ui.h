#pragma once
#include <SDL.h>
#include <stdint.h>

typedef struct { uint8_t r, g, b, a; } Col;
#define HEX(h) ((Col){ ((h) >> 16) & 255, ((h) >> 8) & 255, (h) & 255, 255 })
#define HEXA(h, al) ((Col){ ((h) >> 16) & 255, ((h) >> 8) & 255, (h) & 255, (al) })

enum { F_REG, F_SEMI, F_BOLD, F_BOLDIT, F_SAIRA, F_COUNT };
enum { IC_REFRESH, IC_GEAR, IC_FOLDER, IC_MUSIC, IC_MUSIC_OFF, IC_CLOSE, IC_BACK, IC_LIST, IC_GITHUB, IC_CHECK, IC_ROM, IC_X,
       IC_COUNT };

#define C_BG 0x0A1238
#define C_ACCENT 0xFFC21A
#define C_RED 0xE0263A
#define C_PANEL 0x111B4D
#define C_INK 0x050A1F
#define C_BTN 0x1B2C7A
#define C_TEXT2 0xC9D4FF
#define C_MUTED 0x8796D6
#define C_GREEN 0x3DDC84

typedef struct {
    SDL_Window *win;
    SDL_Renderer *ren;
    float scale, ox, oy; // design (960x540) -> pixels
    int mx, my;          // mouse in design coords
    int mdown, clicked, rclicked, wheel;
    int hot_id, active_id; // simple immediate-mode ids
    int cursor_hand;
} UI;

extern UI ui;

int ui_init(SDL_Window *win, SDL_Renderer *ren, const unsigned char *const fonts[F_COUNT], const int font_sizes[F_COUNT]);
void ui_layout(void); // recompute scale from window size
void ui_frame_begin(void);
void ui_frame_end(void);

void ui_rect(float x, float y, float w, float h, Col c);
void ui_quad(float x0, float y0, float x1, float y1, float x2, float y2, float x3, float y3, Col c);
void ui_rot_rect(float x, float y, float w, float h, float deg, Col c);
void ui_skew(float x, float y, float w, float h, Col c); // skewX(-14deg) parallelogram
// Helmet-style bar: shadow + 3px ink outline + fill.
void ui_bar(float x, float y, float w, float h, Col fill, float border, float shadow, Col shadow_col);
void ui_box(float x, float y, float w, float h, Col fill, float border, float shadow); // straight panel
void ui_tri(float x0, float y0, float x1, float y1, float x2, float y2, Col c);

float ui_text_w(int font, float size, const char *s, float spacing);
float ui_text(int font, float size, float x, float y, Col c, const char *s, float spacing); // y = top
void ui_text_shadow(int font, float size, float x, float y, Col c, const char *s, float spacing, float off, Col sc);
// Wraps text inside width; returns height used.
float ui_text_wrap(int font, float size, float x, float y, float w, float line_h, Col c, const char *s, int draw);

void ui_icon(int icon, float cx, float cy, float size, Col c);
void ui_image(SDL_Texture *t, float x, float y, float w, float h);
void ui_clip(float x, float y, float w, float h);
void ui_noclip(void);

int ui_hover(float x, float y, float w, float h);
int ui_click(float x, float y, float w, float h);
