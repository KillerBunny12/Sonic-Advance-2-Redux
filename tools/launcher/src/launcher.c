// Sonic Advance 2 Redux - launcher / installer.
#define SDL_MAIN_HANDLED
#include <SDL.h>
#ifdef _WIN32
#include <SDL_syswm.h>
#endif
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "archive.h"
#include "audio.h"
#include "cfg.h"
#include "jobs.h"
#include "plat.h"
#include "redux_extract.h"
#include "rel.h"
#include "ui.h"
#include "video.h"
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#include "../third/stb_image.h"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

#define LAUNCHER_VERSION "1.1.0"
#define TWITTER_URL "https://x.com/AdvanceRedux"
#define REPO_URL GH_PAGE
#define DEFAULT_INSTALL "C:\\Games\\Sonic Advance 2 Redux"

/* ---------------- embedded resources (res.S) ---------------- */
#define RES(n) extern const unsigned char res_##n[], res_##n##_end[];
RES(font_reg) RES(font_semi) RES(font_bold) RES(font_boldit) RES(font_saira) RES(logo) RES(shadow) RES(intro) RES(loop)
RES(video)
#define RLEN(n) ((int)(res_##n##_end - res_##n))

/* ---------------- state ---------------- */
enum { S_SETUP, S_WORK, S_HOME, S_UPDATE, S_CHANGELOG, S_OPTIONS };
enum { M_NONE, M_UNINSTALL, M_ERROR, M_INFO };

static struct {
    int screen, prev_screen;
    int modal;
    char modal_title[96], modal_text[512];
    int keep_saves;
    char exe[1024], exe_dir[1024], install[1024];
    int installed;
    Cfg lc;   // launcher\launcher.cfg
    Cfg ps;   // port_settings.cfg
    char rom[1024];
    int rom_ok;
    char rom_msg[128];
    int show_details;
    int opt_tab;
    int bind_wait; // index+1 of a key being rebound
    int cl_tab;    // changelog version tab
    float cl_scroll;
    char toast[128];
    Uint32 toast_until;
    void *game;    // running game process
    int music_on, music_vol, video_on, check_updates, fullscreen;
    SDL_Texture *logo, *shadow, *video;
    int quit;
    int uninstalled;
    int auto_shown; // the update screen was opened once after the startup check
} g;

static void toast(const char *s)
{
    snprintf(g.toast, sizeof(g.toast), "%s", s);
    g.toast_until = SDL_GetTicks() + 2600;
}

/* ---------------- the launcher updates itself ---------------- */
static void path_join(char *out, const char *a, const char *b) { snprintf(out, 1024, "%s\\%s", a, b); }
// When a release on GitHub carries a launcher newer than this one ("Redux.Launcher.<x.y.z>.exe"), it is downloaded in
// the background, put in place of this exe (Windows lets a running exe be renamed) and started; this one closes.
enum { SELF_IDLE, SELF_CHECKED, SELF_DOWNLOADING, SELF_READY, SELF_FAILED };
static struct {
    volatile int state;
    char url[512], ver[32], tmp[1024];
} sSelf;

static int self_newest(void)
{
    int cur[3], best = -1;
    ver_parse(LAUNCHER_VERSION, cur);
    for (int i = 0; i < rel.n; i++)
        if (rel.r[i].launcher[0] && ver_cmp(rel.r[i].lv, cur) > 0 && (best < 0 || ver_cmp(rel.r[i].lv, rel.r[best].lv) > 0))
            best = i;
    return best;
}

static int self_worker(void *ud)
{
    (void)ud;
    char err[256] = "";
    if (net_download(sSelf.url, sSelf.tmp, NULL, NULL, err, sizeof(err)) || !plat_exists(sSelf.tmp)) {
        sSelf.state = SELF_FAILED;
        return 0;
    }
    if (plat_rename_self(g.exe) != 0) {
        plat_delete(sSelf.tmp);
        sSelf.state = SELF_FAILED;
        return 0;
    }
    if (plat_copy(sSelf.tmp, g.exe) != 0) {
        char old[1100];
        snprintf(old, sizeof(old), "%s.old", g.exe);
        plat_move(old, g.exe); // put this one back
        plat_delete(sSelf.tmp);
        sSelf.state = SELF_FAILED;
        return 0;
    }
    plat_delete(sSelf.tmp);
    sSelf.state = SELF_READY;
    return 0;
}

static int sDevMode;
static void self_update_tick(void)
{
    int busy = g.screen == S_WORK || g.modal != M_NONE;
    if (sSelf.state == SELF_IDLE && rel.state == REL_OK && !busy) {
        int i = self_newest();
        sSelf.state = SELF_CHECKED;
        if (i < 0 || sDevMode)
            return;
        snprintf(sSelf.url, sizeof(sSelf.url), "%s", rel.r[i].launcher);
        snprintf(sSelf.ver, sizeof(sSelf.ver), "%d.%d.%d", rel.r[i].lv[0], rel.r[i].lv[1], rel.r[i].lv[2]);
        path_join(sSelf.tmp, g.exe_dir, "Redux Launcher.new.exe");
        sSelf.state = SELF_DOWNLOADING;
        SDL_Thread *t = SDL_CreateThread(self_worker, "self_update", NULL);
        if (t) SDL_DetachThread(t);
        else sSelf.state = SELF_FAILED;
        return;
    }
    if (sSelf.state == SELF_READY && !busy) {
        // the new launcher is in place: start it and close this one
        plat_spawn(g.exe, g.exe_dir);
        g.quit = 1;
    }
}

static void error_box(const char *title, const char *text)
{
    g.modal = M_ERROR;
    snprintf(g.modal_title, sizeof(g.modal_title), "%s", title);
    snprintf(g.modal_text, sizeof(g.modal_text), "%s", text);
}


static void save_lc(void)
{
    if (!g.installed) return;
    cfg_seti(&g.lc, "music", g.music_on);
    cfg_seti(&g.lc, "music_volume", g.music_vol);
    cfg_seti(&g.lc, "video", g.video_on);
    cfg_seti(&g.lc, "check_updates", g.check_updates);
    cfg_seti(&g.lc, "fullscreen", g.fullscreen);
    cfg_save(&g.lc);
}

static void load_install(void)
{
    char p[1024];
    path_join(p, g.install, "launcher\\launcher.cfg");
    cfg_load(&g.lc, p);
    path_join(p, g.install, "port_settings.cfg");
    cfg_load(&g.ps, p);
    g.music_on = cfg_int(&g.lc, "music", 1);
    g.music_vol = cfg_int(&g.lc, "music_volume", 50);
    g.video_on = cfg_int(&g.lc, "video", 1);
    g.check_updates = cfg_int(&g.lc, "check_updates", 1);
    g.fullscreen = cfg_int(&g.lc, "fullscreen", 0);
}

/* ---------------- common widgets ---------------- */

static Col lighten(Col c, int amt)
{
    Col r = c;
    r.r = c.r + amt > 255 ? 255 : c.r + amt;
    r.g = c.g + amt > 255 ? 255 : c.g + amt;
    r.b = c.b + amt > 255 ? 255 : c.b + amt;
    return r;
}

// Slanted button. Returns 1 when clicked.
static int button(float x, float y, float w, float h, const char *label, int icon, Col fill, Col fg, float fsize, int center)
{
    int hv = ui_hover(x - h * 0.13f, y, w + h * 0.26f, h);
    int press = hv && ui.mdown;
    float o = press ? 2 : 0;
    ui_bar(x + o, y + o, w, h, hv ? lighten(fill, 22) : fill, 3, 5 - o, HEX(C_INK));
    float tw = ui_text_w(F_BOLDIT, fsize, label, 1);
    float ix = x + 18 + o;
    float ty = y + o + (h - fsize * 1.25f) / 2;
    int light_text = fg.r > 128 && fg.g > 128 && fg.b > 128;
    if (center) {
        float total = tw + (icon >= 0 ? 32 : 0);
        ix = x + o + (w - total) / 2;
    }
    if (icon >= 0) {
        ui_icon(icon, ix + 10, y + o + h / 2, 20, light_text ? HEX(C_ACCENT) : fg);
        ix += 32;
    }
    if (light_text) ui_text_shadow(F_BOLDIT, fsize, ix, ty, fg, label, 1, 2, HEX(C_INK));
    else ui_text(F_BOLDIT, fsize, ix, ty, fg, label, 1);
    return ui_click(x - h * 0.13f, y, w + h * 0.26f, h);
}

static int big_button(float x, float y, float w, float h, const char *label, float fsize, int enabled)
{
    int hv = enabled && ui_hover(x - h * 0.13f, y, w + h * 0.26f, h);
    float o = hv && ui.mdown ? 2 : 0;
    Col fill = enabled ? (hv ? HEX(0xFFD65C) : HEX(C_ACCENT)) : HEX(0x5A6290);
    ui_bar(x + o, y + o, w, h, fill, 4, 7 - o, enabled ? HEX(C_RED) : HEX(C_INK));
    float tw = ui_text_w(F_SAIRA, fsize, label, 4);
    float tx = x + o + (w - tw) / 2, ty = y + o + (h - fsize * 1.18f) / 2;
    if (enabled) {
        ui_text(F_SAIRA, fsize, tx + 6, ty + 6, HEX(C_RED), label, 4);
        ui_text(F_SAIRA, fsize, tx + 3, ty + 3, HEX(0xFFFFFF), label, 4);
    }
    ui_text(F_SAIRA, fsize, tx, ty, enabled ? HEX(C_BG) : HEX(0x2A3160), label, 4);
    return enabled && ui_click(x - h * 0.13f, y, w + h * 0.26f, h);
}

static int chip(float x, float y, int icon, Col fill)
{
    int hv = ui_hover(x - 5, y, 52, 42);
    float o = hv && ui.mdown ? 2 : 0;
    ui_bar(x + o, y + o, 42, 42, hv ? lighten(fill, 22) : fill, 3, 4 - o, HEX(C_INK));
    ui_icon(icon, x + 21 + o, y + 21 + o, 18, HEX(0xFFFFFF));
    return ui_click(x - 5, y, 52, 42);
}

static int link(float x, float y, float size, const char *s)
{
    float w = ui_text_w(F_SEMI, size, s, 0);
    int hv = ui_hover(x, y, w, size * 1.4f);
    Col c = hv ? HEX(0xFFD65C) : HEX(C_ACCENT);
    ui_text(F_SEMI, size, x, y, c, s, 0);
    ui_rect(x, y + size * 1.22f, w, 1, c);
    return ui_click(x, y, w, size * 1.4f);
}

static void background(int stripes, int overlay_alpha)
{
    ui_rect(0, 0, 960, 540, HEX(C_BG));
    if (g.video_on && g.video) {
        video_upload(g.video);
        ui_image(g.video, 0, 0, 960, 540);
    }
    ui_rect(0, 0, 960, 540, HEXA(C_BG, overlay_alpha));
    if (stripes == 1) {
        ui_rot_rect(-120, 350, 1300, 110, -8, HEX(C_BTN));
        ui_rot_rect(-120, 452, 1300, 14, -8, HEX(C_ACCENT));
        ui_rot_rect(-120, 474, 1300, 6, -8, HEX(C_RED));
    } else if (stripes == 2) {
        ui_rot_rect(-120, 455, 1300, 10, -4, HEX(C_ACCENT));
        ui_rot_rect(-120, 471, 1300, 5, -4, HEX(C_RED));
    }
}

static const char *inst_ver(void) { return cfg_get(&g.lc, "version", "0.0.0"); }

static int update_available(void)
{
    if (rel.state != REL_OK || rel.n == 0) return 0;
    int v[3];
    ver_parse(inst_ver(), v);
    return ver_cmp(rel.r[0].v, v) > 0;
}

static void top_bar(void)
{
    char v[128];
    int upd = update_available();
    const char *st = rel.state == REL_CHECKING ? "CHECKING FOR UPDATES" : rel.state == REL_FAILED ? "COULDN'T REACH GITHUB"
                   : rel.state == REL_IDLE ? "" : upd ? "UPDATE AVAILABLE" : "UP TO DATE";
    snprintf(v, sizeof(v), "VERSION %s%s%s", inst_ver(), st[0] ? "  \xC2\xB7  " : "", st);
    float tw = ui_text_w(F_BOLD, 12, v, 0.5f);
    ui_skew(24, 18, tw + 44, 28, HEX(C_INK));
    Col dot = upd ? HEX(C_ACCENT) : rel.state == REL_OK ? HEX(C_GREEN) : HEX(C_MUTED);
    ui_rect(40, 28, 8, 8, dot);
    ui_text(F_BOLD, 12, 56, 23, HEX(C_TEXT2), v, 0.5f);
    if (chip(960 - 24 - 42 - 12 - 42, 14, g.music_on ? IC_MUSIC : IC_MUSIC_OFF, HEX(C_BTN))) {
        g.music_on = !g.music_on;
        audio_mute(!g.music_on);
        save_lc();
    }
    if (chip(960 - 24 - 42, 14, IC_CLOSE, HEX(C_RED))) g.quit = 1;
}

/* ---------------- screens ---------------- */

// Development only: "Redux Launcher.exe --dev" builds from redux_src_test.zip next to the exe instead of GitHub.
static int dev_zip(char *out)
{
    if (!sDevMode) return 0;
    path_join(out, g.exe_dir, "redux_src_test.zip");
    return plat_exists(out);
}

static void start_job(int kind)
{
    snprintf(job.install, sizeof(job.install), "%s", g.install);
    snprintf(job.rom, sizeof(job.rom), "%s", g.rom);
    snprintf(job.self_exe, sizeof(job.self_exe), "%s", g.exe);
    char dz[1024];
    if (dev_zip(dz)) snprintf(job.dev_source, sizeof(job.dev_source), "%s", dz);
    else job.dev_source[0] = 0;
    // which release: the newest one, except a repair reinstalls the version already installed
    job.source_url[0] = job.launcher_url[0] = job.target_ver[0] = job.target_tag[0] = 0;
    int ri = rel.state == REL_OK && rel.n > 0 ? 0 : -1;
    if (kind == JOB_REPAIR) {
        int k = rel_find(inst_ver());
        if (k >= 0) ri = k;
    }
    if (ri >= 0) {
        snprintf(job.source_url, sizeof(job.source_url), "%s", rel.r[ri].zip);
        int cur[3];
        ver_parse(LAUNCHER_VERSION, cur);
        if (ver_cmp(rel.r[ri].lv, cur) > 0)
            snprintf(job.launcher_url, sizeof(job.launcher_url), "%s", rel.r[ri].launcher);
        snprintf(job.target_ver, sizeof(job.target_ver), "%s", rel.r[ri].ver);
        snprintf(job.target_tag, sizeof(job.target_tag), "%s", rel.r[ri].tag);
    }
    job.keep_saves = g.keep_saves;
    if (kind == JOB_UNINSTALL) job.log_path[0] = 0;
    else path_join(job.log_path, g.exe_dir, "Redux Launcher.log");
    g.show_details = 0;
    g.prev_screen = g.screen;
    g.screen = S_WORK;
    job_start(kind);
}

static void set_rom(const char *path)
{
    snprintf(g.rom, sizeof(g.rom), "%s", path);
    char sha[48] = "";
    g.rom_ok = rx_check_rom(path, sha);
    snprintf(g.rom_msg, sizeof(g.rom_msg), "%s", g.rom_ok ? "Sonic Advance 2 (USA) \xC2\xB7 verified" : "Not the Sonic Advance 2 (USA) ROM");
}

static const char *base_name(const char *p)
{
    const char *a = strrchr(p, '\\'), *b = strrchr(p, '/');
    if (b > a) a = b;
    return a ? a + 1 : p;
}

static void steps_header(int active)
{
    const char *names[3] = { "Choose ROM", "Install", "Play" };
    float x = 960 - 32 - 70;
    float widths[3];
    float total = 0;
    for (int i = 0; i < 3; i++) {
        widths[i] = 26 + 8 + ui_text_w(F_SEMI, 13, names[i], 0);
        total += widths[i];
    }
    total += 2 * (28 + 20);
    x -= total;
    for (int i = 0; i < 3; i++) {
        int on = i <= active;
        // circle approximated by an octagon-ish quad pair
        float cx = x + 13, cy = 37;
        Col c = on ? HEX(C_ACCENT) : HEX(0x16225C);
        for (int k = 0; k < 16; k++) {
            float a0 = k * 6.2831853f / 16, a1 = (k + 1) * 6.2831853f / 16;
            ui_tri(cx, cy, cx + 13 * cosf(a0), cy + 13 * sinf(a0), cx + 13 * cosf(a1), cy + 13 * sinf(a1), c);
        }
        char n[2] = { (char)('1' + i), 0 };
        ui_text(F_BOLD, 13, cx - ui_text_w(F_BOLD, 13, n, 0) / 2, cy - 9, on ? HEX(C_BG) : HEX(C_MUTED), n, 0);
        ui_text(F_SEMI, 13, x + 34, cy - 9, on ? HEX(0xFFFFFF) : HEX(C_MUTED), names[i], 0);
        x += widths[i];
        if (i < 2) {
            ui_rect(x + 10, cy - 1, 28, 2, HEX(0x22307A));
            x += 48;
        }
    }
}

static void screen_setup(void)
{
    background(2, 184);
    ui_image(g.logo, 32, 20, 200, 200 * 2000.0f / 4800);
    steps_header(0);
    ui_text_shadow(F_BOLDIT, 36, 32, 118, HEX(0xFFFFFF), "SETUP", 0.5f, 3, HEX(C_INK));
    const char *k[3] = { "DISK SPACE", "INTERNET", "INSTALL TIME" };
    const char *v[3] = { "450 MB", "Required for setup", "2\xE2\x80\x93" "5 min" };
    for (int i = 0; i < 3; i++) {
        ui_text(F_REG, 13, 32, 182 + i * 24, HEX(C_MUTED), k[i], 1);
        ui_text(F_REG, 13, 32 + 120, 182 + i * 24, HEX(C_TEXT2), v[i], 0);
    }
    ui_text_wrap(F_REG, 12, 32, 270, 420, 18, HEX(C_MUTED),
                 "Redux is built on your PC from its source code. The graphics, music and sound come from your own "
                 "copy of Sonic Advance 2 (USA), so the ROM is only needed during setup.",
                 1);

    float rx = 528, rw = 400;
    // drop zone
    float dy = 112;
    ui_rect(rx, dy, rw, 140, HEX(0x0F1A4A));
    Col dash = HEX(0x3A4CA8);
    for (float t = 0; t < rw; t += 14) {
        ui_rect(rx + t, dy, 8, 3, dash);
        ui_rect(rx + t, dy + 137, 8, 3, dash);
    }
    for (float t = 0; t < 140; t += 14) {
        ui_rect(rx, dy + t, 3, 8, dash);
        ui_rect(rx + rw - 3, dy + t, 3, 8, dash);
    }
    ui_icon(IC_ROM, rx + rw / 2, dy + 30, 30, HEX(0xAFC0FF));
    const char *dz = "Drop your ROM here";
    ui_text(F_SEMI, 14, rx + (rw - ui_text_w(F_SEMI, 14, dz, 0)) / 2, dy + 50, HEX(0xFFFFFF), dz, 0);
    if (button(rx + rw / 2 - 60, dy + 80, 120, 38, "BROWSE\xE2\x80\xA6", -1, HEX(C_BTN), HEX(0xFFFFFF), 16, 1)) {
        char p[1024];
        if (plat_open_file("Choose your Sonic Advance 2 (USA) ROM", p, sizeof(p))) set_rom(p);
    }
    float cy = dy + 140 + 14;
    if (g.rom[0]) {
        Col cf = g.rom_ok ? HEX(0x0E2A2A) : HEX(0x3A0E18);
        ui_box(rx, cy, rw, 56, cf, 3, 5);
        ui_icon(g.rom_ok ? IC_CHECK : IC_CLOSE, rx + 26, cy + 28, 22, g.rom_ok ? HEX(C_GREEN) : HEX(0xFF6B7A));
        ui_text(F_SEMI, 14, rx + 48, cy + 10, HEX(0xFFFFFF), base_name(g.rom), 0);
        ui_text(F_REG, 12, rx + 48, cy + 30, g.rom_ok ? HEX(0x9FD9BE) : HEX(0xFFB0B8), g.rom_msg, 0);
        cy += 56 + 12;
    }
    ui_text(F_REG, 12, rx, cy, HEX(C_MUTED), "INSTALL LOCATION", 1);
    cy += 20;
    ui_box(rx, cy, rw - 130, 38, HEX(C_PANEL), 3, 4);
    ui_clip(rx + 3, cy, rw - 136, 38);
    ui_text(F_REG, 13, rx + 12, cy + 11, HEX(0xFFFFFF), g.install, 0);
    ui_noclip();
    if (button(rx + rw - 112, cy, 112, 38, "CHANGE\xE2\x80\xA6", -1, HEX(C_BTN), HEX(0xFFFFFF), 15, 1)) {
        char p[1024];
        snprintf(p, sizeof(p), "%s", g.install);
        if (plat_pick_folder("Choose where to install Sonic Advance 2 Redux", p, sizeof(p))) {
            // installing straight into a drive root or an existing folder gets its own subfolder
            size_t n = strlen(p);
            if (n > 0 && p[n - 1] == '\\') p[n - 1] = 0;
            if (strstr(p, "Sonic Advance 2 Redux") == NULL)
                snprintf(g.install, sizeof(g.install), "%s\\Sonic Advance 2 Redux", p);
            else
                snprintf(g.install, sizeof(g.install), "%s", p);
        }
    }
    long long fs = plat_free_space(g.install);
    int space_ok = fs < 0 || fs > 500LL * 1024 * 1024;
    int writable = plat_writable(g.install);
    const char *warn = !writable ? "Windows won't let the launcher write there. Pick another folder."
                     : !space_ok ? "Not enough free space there (450 MB needed)."
                                 : NULL;
    if (warn) ui_text(F_REG, 12, rx, cy + 46, HEX(0xFF8A96), warn, 0);

    if (g.rom[0] && link(32, 540 - 24 - 20, 13, "Choose another file")) {
        char p[1024];
        if (plat_open_file("Choose your Sonic Advance 2 (USA) ROM", p, sizeof(p))) set_rom(p);
    }
    // what will be installed
    char dzip[1024];
    int dev = dev_zip(dzip);
    int have_src = dev || (rel.state == REL_OK && rel.n > 0);
    char vl[300];
    Col vc = HEX(C_TEXT2);
    if (dev) snprintf(vl, sizeof(vl), "Installs from the local source zip (development)");
    else if (rel.state == REL_CHECKING || rel.state == REL_IDLE) snprintf(vl, sizeof(vl), "Looking for the latest version on GitHub\xE2\x80\xA6");
    else if (rel.state == REL_OK && rel.n > 0) snprintf(vl, sizeof(vl), "Installs version %s from GitHub", rel.r[0].ver);
    else if (rel.state == REL_OK) { snprintf(vl, sizeof(vl), "No version has been published on GitHub yet."); vc = HEX(0xFF8A96); }
    else { snprintf(vl, sizeof(vl), "Couldn't reach GitHub."); vc = HEX(0xFF8A96); }
    ui_text(F_SEMI, 13, 32, 330, vc, vl, 0);
    if (!dev && (rel.state == REL_FAILED || (rel.state == REL_OK && rel.n == 0)) && link(32, 352, 13, "Try again")) rel_check();
    int can = g.rom_ok && writable && space_ok && have_src;
    if (big_button(960 - 32 - 250, 540 - 24 - 64, 250, 64, "INSTALL", 40, can)) start_job(JOB_INSTALL);
}

static void screen_work(void)
{
    background(2, 184);
    int uninst = job.kind == JOB_UNINSTALL;
    ui_image(g.logo, 32, 20, 200, 200 * 2000.0f / 4800);
    if (!uninst && job.kind == JOB_INSTALL) steps_header(job.done == 1 ? 2 : 1);
    ui_image(g.shadow, 960 - 56 - 150, 116, 150, 150 * 404.0f / 256);

    SDL_LockMutex(job.lock);
    double frac = job.frac;
    int step = job.step, done = job.done;
    char status[160];
    snprintf(status, sizeof(status), "%s", job.status);
    SDL_UnlockMutex(job.lock);

    const char *title = uninst ? (done ? "UNINSTALLED" : "UNINSTALLING\xE2\x80\xA6")
                      : done == -1 ? "SOMETHING WENT WRONG"
                      : job.kind == JOB_UPDATE ? "UPDATING\xE2\x80\xA6"
                      : job.kind == JOB_REPAIR ? "REPAIRING\xE2\x80\xA6"
                                               : "INSTALLING\xE2\x80\xA6";
    ui_text_shadow(F_BOLDIT, 36, 32, 112, HEX(0xFFFFFF), title, 0.5f, 3, HEX(C_INK));
    char pct[16];
    snprintf(pct, sizeof(pct), "%d%%", (int)(frac * 100 + 0.5));
    ui_text(F_REG, 13, 32, 166, HEX(C_TEXT2), done == -1 ? "Stopped" : status, 0);
    ui_text(F_REG, 13, 32 + 640 - ui_text_w(F_REG, 13, pct, 0), 166, HEX(C_TEXT2), pct, 0);
    ui_bar(32, 190, 640, 22, HEX(C_PANEL), 3, 4, HEX(C_INK));
    if (frac > 0) {
        Col bc = uninst ? HEX(C_RED) : done == -1 ? HEX(0x8A3040) : HEX(C_ACCENT);
        ui_skew(35 + 0.8f, 193, (640 - 6) * (float)frac, 16, bc);
    }

    if (g.show_details) {
        ui_box(32, 228, 640, 236, HEX(0x070C26), 3, 4);
        SDL_LockMutex(job.lock);
        int n = job.log_count, show = 15;
        int start = n > show ? n - show : 0;
        for (int i = start; i < n; i++) {
            const char *l = job.log[(job.log_head + i) % LOG_LINES];
            ui_clip(40, 232, 624, 228);
            ui_text(F_REG, 11, 42, 236 + (i - start) * 14.8f, HEX(0xA9B6E8), l, 0);
            ui_noclip();
        }
        SDL_UnlockMutex(job.lock);
    } else {
        for (int i = 0; i < job.nsteps; i++) {
            float y = 236 + i * 30;
            int is_done = i < step || (done == 1 && !(uninst && i == job.nsteps - 1));
            int is_cur = i == step && !is_done;
            if (is_done) {
                ui_icon(IC_CHECK, 41, y + 9, 18, HEX(C_GREEN));
                ui_text(F_REG, 14, 60, y, HEX(0x9FD9BE), job.steps[i], 0);
            } else if (is_cur) {
                Col cc = done == -1 ? HEX(0xFF6B7A) : HEX(C_ACCENT);
                if (done == -1) ui_icon(IC_CLOSE, 41, y + 9, 16, cc);
                else {
                    // spinner
                    float a = SDL_GetTicks() / 160.0f;
                    for (int k = 0; k < 8; k++) {
                        float aa = a + k * 0.785f;
                        Col sc = cc;
                        sc.a = (Uint8)(60 + k * 24);
                        ui_rect(41 + 6 * cosf(aa) - 1.5f, y + 9 + 6 * sinf(aa) - 1.5f, 3, 3, sc);
                    }
                }
                ui_text(F_SEMI, 14, 60, y, HEX(0xFFFFFF), job.steps[i], 0);
            } else {
                ui_text(F_REG, 14, 60, y, HEX(0x6F7FC4), job.steps[i], 0);
            }
        }
    }

    // bottom row
    float by = 540 - 24 - 44;
    if (done == -1) {
        ui_text_wrap(F_REG, 13, 32, 396, 640, 18, HEX(0xFFB0B8), job.error, 1);
        if (button(960 - 32 - 140 - 24 - 190, by, 190, 44, g.show_details ? "HIDE DETAILS" : "SHOW DETAILS", -1, HEX(C_BTN), HEX(0xFFFFFF), 16, 1))
            g.show_details = !g.show_details;
        if (button(960 - 32 - 140, by, 140, 44, "BACK", -1, HEX(C_RED), HEX(0xFFFFFF), 16, 1)) {
            g.screen = g.installed ? S_HOME : S_SETUP;
        }
        return;
    }
    if (uninst && done == 1) {
        char m[1200];
        if (job.keep_saves) snprintf(m, sizeof(m), "Your save and settings were kept in %s", g.install);
        else snprintf(m, sizeof(m), "Everything was removed.");
        ui_text(F_REG, 13, 32, 404, HEX(0x9FB0F0), m, 0);
        if (button(960 - 32 - 130, by, 130, 44, "CLOSE", -1, HEX(C_RED), HEX(0xFFFFFF), 16, 1)) g.quit = 1;
        return;
    }
    if (done == -2) {
        g.screen = g.installed ? S_HOME : S_SETUP;
        toast(job.kind == JOB_INSTALL ? "Install cancelled, its files were removed" : "Cancelled");
        return;
    }
    if (done == 1 && job.relaunch) {
        // the release came with a newer launcher: start it and leave
        plat_spawn(g.exe, g.install);
        g.quit = 1;
        return;
    }
    if (done == 1) {
        // finished: go to the home screen of the installed launcher
        g.installed = 1;
        load_install();
        g.screen = S_HOME;
        toast(job.kind == JOB_UPDATE ? "Update installed" : job.kind == JOB_REPAIR ? "Repair finished" : "Installed. Have fun!");
        return;
    }
    Uint32 el = SDL_GetTicks() - job.started;
    char eta[64] = "";
    if (frac > 0.04 && !uninst) {
        double left = el / 1000.0 * (1 - frac) / frac;
        if (left < 60) snprintf(eta, sizeof(eta), "Less than a minute left");
        else snprintf(eta, sizeof(eta), "About %d min left", (int)(left / 60 + 0.5));
    }
    if (job.cancel) snprintf(eta, sizeof(eta), "%s", job.kind == JOB_INSTALL ? "Cancelling, removing the installed files\xE2\x80\xA6" : "Cancelling\xE2\x80\xA6");
    ui_text(F_REG, 13, 32, 404, HEX(0x9FB0F0), eta, 0);
    if (!uninst &&
        button(960 - 32 - 190 - 24 - 140, by, 190, 44, g.show_details ? "HIDE DETAILS" : "SHOW DETAILS", -1, HEX(C_BTN), HEX(0xFFFFFF), 16, 1))
        g.show_details = !g.show_details;
    if (!uninst && !job.cancel &&
        button(960 - 32 - 140, by, 140, 44, "CANCEL", -1, HEX(C_RED), HEX(0xFFFFFF), 16, 1))
        job.cancel = 1;
}

static void play_game(void)
{
    char exe[1024];
    path_join(exe, g.install, "Sonic Advance 2 Redux.exe");
    if (!plat_exists(exe)) {
        error_box("GAME NOT FOUND", "The game exe is missing. Use Options > Launcher > Repair install.");
        return;
    }
    g.game = plat_spawn(exe, g.install);
    if (!g.game) {
        error_box("COULDN'T START THE GAME", exe);
        return;
    }
    audio_pause(1);
    video_pause(1);
    SDL_MinimizeWindow(ui.win);
}

static void right_menu(int with_github)
{
    float y = 540 - 34 - 50;
    if (big_button(960 - 36 - 300, y - 14 - 50 - 14 - 50 - 14 - 70, 300, 70, "PLAY", 46, 1)) play_game();
    if (button(960 - 36 - 22 - 268, y - 14 - 50 - 14 - 50, 268, 50, "UPDATES", IC_REFRESH, HEX(C_BTN), HEX(0xFFFFFF), 19, 0)) {
        g.screen = S_UPDATE;
        if (rel.state != REL_CHECKING) rel_check();
    }
    if (button(960 - 36 - 44 - 268, y - 14 - 50, 268, 50, "OPTIONS", IC_GEAR, HEX(C_BTN), HEX(0xFFFFFF), 19, 0)) {
        load_install();
        g.screen = S_OPTIONS;
    }
    if (with_github) {
        float fx = 960 - 36 - 66 - 200;
        int hv = ui_hover(fx - 14 - 54 - 6, y, 66, 50);
        float o = hv && ui.mdown ? 2 : 0;
        ui_bar(fx - 14 - 54 + o, y + o, 54, 50, hv ? lighten(HEX(C_BTN), 22) : HEX(C_BTN), 3, 5 - o, HEX(C_INK));
        ui_icon(IC_GITHUB, fx - 14 - 27 + o, y + 25 + o, 24, HEX(0xFFFFFF));
        if (ui_click(fx - 14 - 54 - 6, y, 66, 50)) plat_open_url(REPO_URL);
        float tx = fx - 14 - 54 - 14 - 54;
        int th = ui_hover(tx - 6, y, 66, 50);
        float to = th && ui.mdown ? 2 : 0;
        ui_bar(tx + to, y + to, 54, 50, th ? lighten(HEX(C_BTN), 22) : HEX(C_BTN), 3, 5 - to, HEX(C_INK));
        ui_icon(IC_X, tx + 27 + to, y + 25 + to, 20, HEX(0xFFFFFF));
        if (ui_click(tx - 6, y, 66, 50)) plat_open_url(TWITTER_URL);
        if (button(fx, y, 200, 50, "GAME FOLDER", IC_FOLDER, HEX(C_BTN), HEX(0xFFFFFF), 19, 0)) plat_open_folder(g.install);
    } else if (button(960 - 36 - 66 - 268, y, 268, 50, "GAME FOLDER", IC_FOLDER, HEX(C_BTN), HEX(0xFFFFFF), 19, 0))
        plat_open_folder(g.install);
}

static float bullet_list(float x, float y, float w, char items[][200], int n, int fsize, float lh, int draw)
{
    float y0 = y;
    for (int i = 0; i < n; i++) {
        if (draw) ui_text(F_REG, (float)fsize, x, y, HEX(C_TEXT2), "\xE2\x80\xA2", 0);
        y += ui_text_wrap(F_REG, (float)fsize, x + 16, y, w - 16, lh, HEX(C_TEXT2), items[i], draw);
    }
    return y - y0;
}

// Home summary of a release: its Highlights, else its Fixes, else nothing.
static int summary_items(const Rel *r, char items[][200], int max)
{
    int n = rel_section(r, "highlights", items, max);
    if (n == 0) n = rel_section(r, "fixes", items, max);
    return n;
}

static void open_changelog(int from)
{
    g.cl_tab = 0;
    int k = rel_find(inst_ver());
    if (from == S_HOME && k >= 0) g.cl_tab = k;
    g.cl_scroll = 0;
    g.prev_screen = from;
    g.screen = S_CHANGELOG;
}

static void screen_home(void)
{
    background(1, 184);
    top_bar();
    ui_image(g.logo, 30, 66, 430, 430 * 2000.0f / 4800);
    ui_image(g.shadow, 960 - 96 - 120, 44, 120, 120 * 404.0f / 256);
    // what's new in the installed version
    static char items[4][200];
    int k = rel_find(inst_ver());
    int n = k >= 0 ? summary_items(&rel.r[k], items, 4) : 0;
    float px = 36, py = 270, pw = 410;
    float listh = bullet_list(0, 0, pw - 40, items, n, 13, 22, 0);
    float ph = 34 + 12 + listh + (n ? 10 : 0) + 42 + 16;
    ui_box(px, py, pw, ph, HEX(C_PANEL), 3, 6);
    char t[64];
    snprintf(t, sizeof(t), "WHAT'S NEW \xE2\x80\xA2 V%s", inst_ver());
    float tw = ui_text_w(F_BOLDIT, 16, t, 1);
    ui_rect(px, py, tw + 38, 36, HEX(C_INK));
    ui_rect(px + 3, py + 3, tw + 32, 30, HEX(C_RED));
    ui_text_shadow(F_BOLDIT, 16, px + 19, py + 8, HEX(0xFFFFFF), t, 1, 2, HEX(C_INK));
    bullet_list(px + 22, py + 46, pw - 40, items, n, 13, 22, 1);
    if (button(px + 22, py + 46 + listh + (n ? 10 : 0), 220, 42, "FULL CHANGELOG", IC_LIST, HEX(C_BTN), HEX(0xFFFFFF), 16, 0))
        open_changelog(S_HOME);
    ui_text(F_REG, 11, 36, 540 - 18 - 13, HEX(C_MUTED), "Fan-made PC port. Sonic Advance 2 \xC2\xA9 SEGA. Not affiliated with SEGA.", 0);
    right_menu(1);
}

static void screen_update(void)
{
    background(1, 184);
    top_bar();
    ui_image(g.logo, 30, 66, 430, 430 * 2000.0f / 4800);
    ui_image(g.shadow, 960 - 96 - 120, 44, 120, 120 * 404.0f / 256);
    char title[96], sub[160] = "";
    int upd = update_available();
    static char items[5][200];
    int n = 0;
    if (rel.state == REL_CHECKING || rel.state == REL_IDLE) snprintf(title, sizeof(title), "CHECKING FOR UPDATES\xE2\x80\xA6");
    else if (rel.state == REL_FAILED) {
        snprintf(title, sizeof(title), "COULDN'T REACH GITHUB");
    } else if (!upd) {
        snprintf(title, sizeof(title), "YOU'RE UP TO DATE");
        snprintf(sub, sizeof(sub), "Version %s is the latest one.", inst_ver());
    } else {
        snprintf(title, sizeof(title), "VERSION %s IS READY", rel.r[0].ver);
        // every version skipped since the installed one, newest first
        int iv[3], behind = 0;
        ver_parse(inst_ver(), iv);
        for (int i = 0; i < rel.n && ver_cmp(rel.r[i].v, iv) > 0; i++) {
            behind++;
            char tmp[5][200];
            int m = summary_items(&rel.r[i], tmp, 5);
            for (int k = 0; k < m && n < 4; k++) {
                if (behind > 1 || ver_cmp(rel.r[0].v, rel.r[i].v)) snprintf(items[n++], 200, "%s: %s", rel.r[i].ver, tmp[k]);
                else snprintf(items[n++], 200, "%s", tmp[k]);
            }
        }
        if (behind > 1) snprintf(sub, sizeof(sub), "You're %d versions behind. Updating keeps your saves and settings.", behind);
    }
    float tw = ui_text_w(F_BOLDIT, 22, title, 0);
    float pw = (tw > 380 ? tw : 380) + 44;
    if (pw > 520) pw = 520;
    float px = 40, py = 250;
    float listh = bullet_list(0, 0, pw - 48, items, n, 13, 20, 0);
    float subh = sub[0] ? ui_text_wrap(F_REG, 12, 0, 0, pw - 44, 17, HEX(0), sub, 0) : 0;
    float ph = 16 + 30 + subh + (n ? listh + 8 : 0) + 8 + 44 + (upd ? 12 + 42 : 0) + 18;
    ui_box(px, py, pw, ph, HEX(C_PANEL), 3, 6);
    float y = py + 16;
    ui_text_shadow(F_BOLDIT, 22, px + 22, y, HEX(C_ACCENT), title, 0, 2, HEX(C_INK));
    y += 32;
    if (sub[0]) y += ui_text_wrap(F_REG, 12, px + 22, y, pw - 44, 17, HEX(C_MUTED), sub, 1);
    if (n) y += bullet_list(px + 24, y + 4, pw - 48, items, n, 13, 20, 1) + 8;
    y += 8;
    if (upd) {
        if (button(px + 26, y, 160, 44, "UPDATE NOW", -1, HEX(C_ACCENT), HEX(C_BG), 18, 1)) start_job(JOB_UPDATE);
        if (button(px + 26 + 160 + 22, y, 110, 44, "LATER", -1, HEX(C_BTN), HEX(0xFFFFFF), 18, 1)) g.screen = S_HOME;
        if (button(px + 26, y + 56, 220, 42, "FULL CHANGELOG", IC_LIST, HEX(C_BTN), HEX(0xFFFFFF), 16, 0)) open_changelog(S_UPDATE);
    } else if (rel.state != REL_CHECKING) {
        if (button(px + 26, y, 180, 44, "CHECK AGAIN", -1, HEX(C_BTN), HEX(0xFFFFFF), 18, 1)) rel_check();
        if (button(px + 26 + 180 + 22, y, 110, 44, "BACK", -1, HEX(C_BTN), HEX(0xFFFFFF), 18, 1)) g.screen = S_HOME;
    }
    right_menu(0);
}

static float md_block(const char *body, float x, float y, float w, int draw)
{
    static MdLine ml[300];
    int n = md_lines(body, ml, 300);
    float y0 = y;
    if (n == 0) {
        if (draw) ui_text(F_REG, 13, x, y, HEX(C_MUTED), "No notes for this version.", 0);
        return 24;
    }
    for (int i = 0; i < n; i++) {
        switch (ml[i].kind) {
        case ML_HEAD: {
            char up[400];
            snprintf(up, sizeof(up), "%s", ml[i].text);
            for (char *c = up; *c; c++) if (*c >= 'a' && *c <= 'z') *c -= 32;
            y += 2;
            if (draw) ui_text(F_BOLD, 14, x, y, HEX(0xFFFFFF), up, 1);
            y += 24;
            break;
        }
        case ML_BULLET:
            if (draw) ui_text(F_REG, 13, x + 4, y, HEX(C_TEXT2), "\xE2\x80\xA2", 0);
            y += ui_text_wrap(F_REG, 13, x + 20, y, w - 20, 21, HEX(C_TEXT2), ml[i].text, draw);
            break;
        case ML_TEXT: y += ui_text_wrap(F_REG, 13, x, y, w, 21, HEX(C_TEXT2), ml[i].text, draw); break;
        case ML_GAP: y += 8; break;
        }
    }
    return y - y0;
}

static float changelog_body(const Rel *r, float x, float y, float w, int draw)
{
    float y0 = y;
    char t[64];
    snprintf(t, sizeof(t), "Version %s", r->ver);
    if (draw) {
        ui_text_shadow(F_BOLDIT, 24, x, y, HEX(C_ACCENT), t, 0, 2, HEX(C_INK));
        ui_text(F_REG, 12, x + w - ui_text_w(F_REG, 12, r->date, 0), y + 10, HEX(C_MUTED), r->date, 0);
    }
    y += 40;
    y += md_block(r->body, x, y, w, draw);
    return y - y0 + 8;
}

static int back_header(const char *title)
{
    int b = chip(32, 74, IC_BACK, HEX(C_BTN));
    ui_text_shadow(F_BOLDIT, 34, 32 + 42 + 18, 70, HEX(0xFFFFFF), title, 0, 3, HEX(C_INK));
    return b;
}

static void screen_changelog(void)
{
    background(2, 184);
    top_bar();
    if (back_header("CHANGELOG")) g.screen = g.prev_screen == S_UPDATE ? S_UPDATE : S_HOME;
    if (rel.n == 0) {
        const char *m = rel.state == REL_CHECKING ? "Loading the release notes from GitHub\xE2\x80\xA6"
                      : rel.state == REL_FAILED ? "Couldn't reach GitHub." : "No versions have been published yet.";
        ui_box(272, 140, 640, 120, HEX(C_PANEL), 3, 6);
        ui_text_wrap(F_REG, 14, 296, 168, 590, 20, HEX(C_TEXT2), m, 1);
        if (rel.state != REL_CHECKING && button(296, 200, 160, 40, "TRY AGAIN", -1, HEX(C_BTN), HEX(0xFFFFFF), 16, 1)) rel_check();
        return;
    }
    if (g.cl_tab >= rel.n) g.cl_tab = 0;
    int iv[3];
    ver_parse(inst_ver(), iv);
    int ntabs = rel.n < 6 ? rel.n : 6;
    // keep the selected version visible when there are more than 6
    int first = g.cl_tab >= ntabs ? g.cl_tab - ntabs + 1 : 0;
    for (int t = 0; t < ntabs; t++) {
        int i = first + t;
        float y = 140 + t * 52;
        int on = g.cl_tab == i;
        int hv = ui_hover(34, y, 202, 42);
        Col fill = on ? HEX(C_ACCENT) : hv ? lighten(HEX(C_BTN), 22) : HEX(C_BTN);
        ui_bar(40, y, 190, 42, fill, 3, 5, HEX(C_INK));
        Col fg = on ? HEX(C_BG) : HEX(0xFFFFFF);
        if (on) ui_text(F_BOLDIT, 18, 58, y + 10, fg, rel.r[i].ver, 1);
        else ui_text_shadow(F_BOLDIT, 18, 58, y + 10, fg, rel.r[i].ver, 1, 2, HEX(C_INK));
        int c = ver_cmp(rel.r[i].v, iv);
        const char *tag = c > 0 ? "NEW" : c == 0 ? "INSTALLED" : "";
        ui_text(F_BOLDIT, 12, 40 + 190 - 18 - ui_text_w(F_BOLDIT, 12, tag, 1), y + 15, fg, tag, 1);
        if (ui_click(34, y, 202, 42)) {
            g.cl_tab = i;
            g.cl_scroll = 0;
        }
    }
    if (rel.n > ntabs) {
        if (first > 0 && link(44, 140 + ntabs * 52, 12, "Newer")) g.cl_tab = first - 1;
        if (first + ntabs < rel.n && link(120, 140 + ntabs * 52, 12, "Older")) g.cl_tab = first + ntabs;
    }
    float bx = 272, by = 140, bw = 640, bh = 312;
    ui_box(bx, by, bw, bh, HEX(C_PANEL), 3, 6);
    float cw = bw - 22 - 22 - 26;
    // the selected version first, followed by the older ones
    float total = 0;
    for (int i = g.cl_tab; i < rel.n; i++) total += changelog_body(&rel.r[i], 0, 0, cw, 0) + 14;
    float view = bh - 6 - 36;
    float maxs = total > view ? total - view : 0;
    if (ui_hover(bx, by, bw, bh) && ui.wheel) g.cl_scroll -= ui.wheel * 40;
    if (g.cl_scroll < 0) g.cl_scroll = 0;
    if (g.cl_scroll > maxs) g.cl_scroll = maxs;
    ui_clip(bx + 3, by + 3, bw - 6, bh - 6);
    float y = by + 18 - g.cl_scroll;
    for (int i = g.cl_tab; i < rel.n; i++) {
        float h = changelog_body(&rel.r[i], 0, 0, cw, 0);
        if (y + h > by && y < by + bh) changelog_body(&rel.r[i], bx + 22, y, cw, 1);
        y += h + 14;
    }
    ui_noclip();
    float sx = bx + bw - 3 - 12 - 14, sy = by + 12, sh = bh - 24;
    ui_rect(sx, sy, 14, sh, HEX(C_INK));
    ui_rect(sx + 2, sy + 2, 10, sh - 4, HEX(C_BG));
    float th = maxs > 0 ? (sh - 8) * view / total : sh - 8;
    if (th < 30) th = 30;
    float tpos = maxs > 0 ? (sh - 8 - th) * g.cl_scroll / maxs : 0;
    ui_rect(sx + 3, sy + 4 + tpos, 8, th, HEX(C_ACCENT));

    if (link(272, 540 - 22 - 16, 13, "Open this release on GitHub")) plat_open_url(rel.r[g.cl_tab].html);
    if (update_available()) {
        char b[48];
        snprintf(b, sizeof(b), "UPDATE TO %s", rel.r[0].ver);
        float w = ui_text_w(F_BOLDIT, 20, b, 1) + 48;
        if (button(960 - 48 - w, 540 - 26 - 50, w, 50, b, -1, HEX(C_ACCENT), HEX(C_BG), 20, 1)) start_job(JOB_UPDATE);
    }
}

/* ---------------- options ---------------- */

typedef struct {
    const char *label;
    const char *key;   // port_settings.cfg key, or launcher key starting with '@'
    int min, max, def;
    const char *const *names;
} Opt;

static const char *const sOffOn[] = { "OFF", "ON" };
static const char *const sWin[] = { "1X", "2X", "3X", "4X", "5X", "6X" };
static const char *const sScal[] = { "PIXEL PERFECT", "SMOOTH", "SHARP" };
static const char *const sScan[] = { "OFF", "LIGHT", "MEDIUM", "STRONG" };
static const char *const sColor[] = { "ORIGINAL", "GBA LCD", "VIVID", "GRAYSCALE" };
static const char *const sVol[] = { "0% (MUTE)", "10%", "20%", "30%", "40%", "50%", "60%", "70%", "80%", "90%", "100%", "125%", "150%", "200%", "250%", "300%" };
static const char *const sMix[] = { "0%", "10%", "20%", "30%", "40%", "50%", "60%", "70%", "80%", "90%", "100%" };
static const char *const sPower[] = { "NORMAL", "FAST", "MAX" };
static const char *const sSpeedo[] = { "OFF", "NUMBER", "NUMBER + BAR", "ROUND DIAL" };
static const char *const sUnits[] = { "KM/H", "MPH", "PX/SEC" };
static const char *const sSpSide[] = { "BOTTOM RIGHT", "BOTTOM LEFT" };
static const char *const sWinMode[] = { "WINDOWED", "FULLSCREEN" };

static const Opt sDisplay[] = { { "Fullscreen", "fullscreen", 0, 1, 0, sOffOn }, { "Window size", "window_scale", 1, 6, 3, sWin },
                                { "Scaling", "scaling", 0, 2, 0, sScal }, { "VSync", "vsync", 0, 1, 1, sOffOn },
                                { "Scanlines", "scanlines", 0, 3, 0, sScan }, { "LCD grid", "lcd_grid", 0, 1, 0, sOffOn },
                                { "Color", "color_mode", 0, 3, 0, sColor }, { 0 } };
static const Opt sSound[] = { { "Master volume", "volume", 0, 15, 13, sVol }, { "Music volume", "music_volume", 0, 10, 10, sMix },
                              { "SFX volume", "sfx_volume", 0, 10, 10, sMix }, { "Mute in background", "mute_unfocused", 0, 1, 0, sOffOn },
                              { 0 } };
static const Opt sGameplay[] = { { "Drop dash", "drop_dash", 0, 1, 0, sOffOn }, { "Peel out", "peel_out", 0, 1, 0, sOffOn },
                                 { "Boost", "boost", 0, 1, 0, sOffOn }, { "Boost speed", "boost_power", 0, 2, 1, sPower }, { 0 } };
static const Opt sHud[] = { { "Speedometer", "speedometer", 0, 3, 0, sSpeedo },
                            { "Speed units", "speedo_units", 0, 2, 0, sUnits }, { "Speedo position", "speedo_side", 0, 1, 0, sSpSide },
                            { 0 } };
static const Opt sLauncher[] = { { "Music", "@music", 0, 1, 1, sOffOn }, { "Music volume", "@music_volume", 0, 10, 5, sMix },
                                 { "Background video", "@video", 0, 1, 1, sOffOn }, { "Window", "@fullscreen", 0, 1, 0, sWinMode },
                                 { "Check updates on start", "@check_updates", 0, 1, 1, sOffOn }, { 0 } };
static const Opt sAdvanced[] = { { "Show console", "ShowConsole", 0, 1, 0, sOffOn }, { "Debug menu", "DebugEnabled", 0, 1, 0, sOffOn }, { 0 } };

static const char *const sBindName[10] = { "A / Jump", "B / Attack", "Start", "Select", "L / Boost", "R / Peel out", "Up", "Down", "Left", "Right" };
static const int sBindDef[10] = { SDLK_c, SDLK_x, SDLK_RETURN, SDLK_BACKSLASH, SDLK_s, SDLK_d, SDLK_UP, SDLK_DOWN, SDLK_LEFT, SDLK_RIGHT };

static const char *const sTabs[7] = { "DISPLAY", "SOUND", "GAMEPLAY", "HUD", "CONTROLS", "LAUNCHER", "ADVANCED" };
static const Opt *const sTabOpts[7] = { sDisplay, sSound, sGameplay, sHud, NULL, sLauncher, sAdvanced };

static int opt_get(const Opt *o)
{
    if (o->key[0] == '@') {
        const char *k = o->key + 1;
        if (!strcmp(k, "music")) return g.music_on;
        if (!strcmp(k, "music_volume")) return g.music_vol / 10;
        if (!strcmp(k, "video")) return g.video_on;
        if (!strcmp(k, "fullscreen")) return g.fullscreen;
        if (!strcmp(k, "check_updates")) return g.check_updates;
        return 0;
    }
    int v = cfg_int(&g.ps, o->key, o->def);
    if (v < o->min) v = o->min;
    if (v > o->max) v = o->max;
    return v;
}

static void save_ps(void)
{
    if (cfg_save(&g.ps)) toast("Couldn't save port_settings.cfg");
}

static void opt_set(const Opt *o, int v)
{
    if (v < o->min) v = o->max;
    if (v > o->max) v = o->min;
    if (o->key[0] == '@') {
        const char *k = o->key + 1;
        if (!strcmp(k, "music")) { g.music_on = v; audio_mute(!v); }
        if (!strcmp(k, "music_volume")) { g.music_vol = v * 10; audio_set_volume(g.music_vol); }
        if (!strcmp(k, "video")) { g.video_on = v; video_pause(!v); }
        if (!strcmp(k, "fullscreen")) { g.fullscreen = v; SDL_SetWindowFullscreen(ui.win, v ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0); }
        if (!strcmp(k, "check_updates")) g.check_updates = v;
        save_lc();
        return;
    }
    cfg_seti(&g.ps, o->key, v);
    save_ps();
}

static void reset_tab(const Opt *opts)
{
    for (int i = 0; opts[i].label; i++) cfg_seti(&g.ps, opts[i].key, opts[i].def);
    save_ps();
    toast("Back to the defaults");
}

static int arrow_row(float x, float y, float w, const char *label, const char *value, int *delta)
{
    *delta = 0;
    char up[64];
    snprintf(up, sizeof(up), "%s", label);
    for (char *c = up; *c; c++) if (*c >= 'a' && *c <= 'z') *c -= 32;
    int hv = ui_hover(x, y, w, 38);
    if (hv) ui_rect(x - 6, y + 2, w + 12, 34, HEXA(0x1B2C7A, 110));
    ui_text(F_SEMI, 15, x, y + 10, HEX(0xFFFFFF), up, 0.5f);
    ui_rect(x, y + 37, w, 1, HEX(0x1E2B6E));
    float vx = x + w - 170;
    float tw = ui_text_w(F_BOLDIT, 15, value, 0);
    ui_text(F_BOLDIT, 15, vx + 20 + (130 - tw) / 2, y + 10, HEX(C_ACCENT), value, 0);
    int lh = ui_hover(vx - 4, y, 24, 38), rh = ui_hover(vx + 150, y, 24, 38);
    Col lc = lh ? HEX(0xFFFFFF) : HEX(C_MUTED), rc = rh ? HEX(0xFFFFFF) : HEX(C_MUTED);
    ui_tri(vx + 4, y + 19, vx + 14, y + 13, vx + 14, y + 25, lc);
    ui_tri(vx + 166, y + 19, vx + 156, y + 13, vx + 156, y + 25, rc);
    if (ui_click(vx - 4, y, 24, 38)) *delta = -1;
    else if (ui_click(vx + 150, y, 24, 38)) *delta = 1;
    else if (ui_click(vx + 20, y, 130, 38)) *delta = 1;
    return hv;
}

static void screen_options(void)
{
    background(0, 204);
    top_bar();
    if (back_header("OPTIONS")) {
        g.bind_wait = 0;
        g.screen = S_HOME;
    }
    for (int i = 0; i < 7; i++) {
        float y = 136 + i * 49;
        int on = g.opt_tab == i, hv = ui_hover(34, y, 192, 40);
        Col fill = on ? HEX(C_ACCENT) : hv ? lighten(HEX(C_BTN), 22) : HEX(C_BTN);
        ui_bar(40, y, 180, 40, fill, 3, 5, HEX(C_INK));
        if (on) ui_text(F_BOLDIT, 16, 58, y + 10, HEX(C_BG), sTabs[i], 1);
        else ui_text_shadow(F_BOLDIT, 16, 58, y + 10, HEX(0xFFFFFF), sTabs[i], 1, 2, HEX(C_INK));
        if (ui_click(34, y, 192, 40)) {
            g.opt_tab = i;
            g.bind_wait = 0;
        }
    }
    float px = 260, py = 136, pw = 652, ph = 376;
    ui_box(px, py, pw, ph, HEX(C_PANEL), 3, 6);
    float x = px + 21, w = pw - 42, y = py + 14;
    const Opt *opts = sTabOpts[g.opt_tab];
    int d;
    if (opts) {
        for (int i = 0; opts[i].label; i++) {
            int v = opt_get(&opts[i]);
            arrow_row(x, y, w, opts[i].label, opts[i].names[v - opts[i].min], &d);
            if (d) opt_set(&opts[i], v + d);
            y += 38;
        }
    } else {
        // controls: keyboard bindings
        for (int i = 0; i < 6; i++) {
            char key[24];
            snprintf(key, sizeof(key), "bind_key_%d", i);
            int kc = cfg_int(&g.ps, key, sBindDef[i]);
            const char *nm = g.bind_wait == i + 1 ? "PRESS A KEY" : SDL_GetKeyName((SDL_Keycode)kc);
            char up[48];
            snprintf(up, sizeof(up), "%s", nm[0] ? nm : "?");
            for (char *c = up; *c; c++) if (*c >= 'a' && *c <= 'z') *c -= 32;
            arrow_row(x, y, w, sBindName[i], up, &d);
            if (d) g.bind_wait = i + 1;
            y += 38;
        }
        ui_text(F_REG, 12, x, y + 8, HEX(C_MUTED), "Click a key, then press the new one. Gamepad buttons are set in the game (F1).", 0);
        y += 24;
    }
    // actions
    y += 16;
    float ax = x + 6;
    const char *acts[3] = { NULL, NULL, NULL };
    int nact = 0;
    switch (g.opt_tab) {
    case 0: acts[nact++] = "RESET DISPLAY"; break;
    case 1: acts[nact++] = "RESET SOUND"; break;
    case 2: acts[nact++] = "RESET GAMEPLAY"; break;
    case 4: acts[nact++] = "RESET CONTROLS"; break;
    case 5:
        acts[nact++] = "REPAIR INSTALL";
        acts[nact++] = "CLEAN UP BUILD FILES";
        acts[nact++] = "UNINSTALL";
        break;
    }
    for (int i = 0; i < nact; i++) {
        float bw = ui_text_w(F_BOLDIT, 15, acts[i], 1) + 36;
        int red = !strcmp(acts[i], "UNINSTALL");
        if (button(ax, y, bw, 38, acts[i], -1, red ? HEX(C_RED) : HEX(C_BTN), HEX(0xFFFFFF), 15, 1)) {
            if (!strcmp(acts[i], "RESET DISPLAY")) reset_tab(sDisplay);
            else if (!strcmp(acts[i], "RESET SOUND")) reset_tab(sSound);
            else if (!strcmp(acts[i], "RESET GAMEPLAY")) reset_tab(sGameplay);
            else if (!strcmp(acts[i], "RESET CONTROLS")) {
                for (int k = 0; k < 10; k++) {
                    char key[24];
                    snprintf(key, sizeof(key), "bind_key_%d", k);
                    cfg_seti(&g.ps, key, sBindDef[k]);
                }
                save_ps();
                toast("Back to the default keys");
            } else if (!strcmp(acts[i], "REPAIR INSTALL")) {
                char p[1024];
                if (plat_open_file("Repair needs your Sonic Advance 2 (USA) ROM again", p, sizeof(p))) {
                    set_rom(p);
                    if (g.rom_ok) start_job(JOB_REPAIR);
                    else error_box("WRONG ROM", "That file is not Sonic Advance 2 (USA).");
                }
            } else if (!strcmp(acts[i], "CLEAN UP BUILD FILES")) {
                char b[1024];
                path_join(b, g.install, "launcher\\source\\build");
                if (!plat_is_dir(b)) toast("Nothing to clean up");
                else if (plat_rmtree(b) == 0) toast("Build files removed");
                else toast("Some build files couldn't be removed");
            } else if (!strcmp(acts[i], "UNINSTALL")) {
                g.keep_saves = 1;
                g.modal = M_UNINSTALL;
            }
        }
        ax += bw + 22;
    }
    if (g.opt_tab == 6)
        ui_text(F_REG, 12, x, py + ph - 30, HEX(C_MUTED), "Saved to port_settings.cfg. Takes effect the next time the game starts.", 0);
}

/* ---------------- modals / toast ---------------- */

static void modal(void)
{
    if (g.modal == M_NONE) return;
    ui_rect(0, 0, 960, 540, HEXA(0x050A1F, 170));
    float w = 520, h = g.modal == M_UNINSTALL ? 250 : 200, x = (960 - w) / 2, y = (540 - h) / 2;
    ui_box(x, y, w, h, HEX(C_PANEL), 3, 7);
    if (g.modal == M_UNINSTALL) {
        ui_text_shadow(F_BOLDIT, 22, x + 24, y + 20, HEX(0xFFFFFF), "UNINSTALL SONIC ADVANCE 2 REDUX?", 0, 2, HEX(C_INK));
        ui_text(F_REG, 13, x + 24, y + 62, HEX(C_TEXT2), "This removes the game, the launcher and everything it downloaded from:", 0);
        ui_clip(x + 24, y + 80, w - 48, 22);
        ui_text(F_SEMI, 13, x + 24, y + 84, HEX(0xFFFFFF), g.install, 0);
        ui_noclip();
        // checkbox
        float cx = x + 24, cy = y + 120;
        int hv = ui_hover(cx, cy, 300, 24);
        ui_box(cx, cy, 22, 22, hv ? HEX(0x24389A) : HEX(C_BG), 2, 0);
        if (g.keep_saves) ui_icon(IC_CHECK, cx + 11, cy + 11, 18, HEX(C_ACCENT));
        ui_text(F_SEMI, 14, cx + 34, cy + 2, HEX(0xFFFFFF), "Keep my save and settings", 0);
        if (ui_click(cx, cy, 300, 24)) g.keep_saves = !g.keep_saves;
        if (button(x + w - 24 - 150 - 22 - 120, y + h - 24 - 44, 120, 44, "CANCEL", -1, HEX(C_BTN), HEX(0xFFFFFF), 17, 1)) g.modal = M_NONE;
        if (button(x + w - 24 - 150, y + h - 24 - 44, 150, 44, "UNINSTALL", -1, HEX(C_RED), HEX(0xFFFFFF), 17, 1)) {
            g.modal = M_NONE;
            start_job(JOB_UNINSTALL);
        }
        // Cancel is the default: Enter / Escape both cancel (see key handling)
    } else {
        ui_text_shadow(F_BOLDIT, 22, x + 24, y + 20, HEX(0xFFFFFF), g.modal_title, 0, 2, HEX(C_INK));
        ui_text_wrap(F_REG, 13, x + 24, y + 64, w - 48, 19, HEX(C_TEXT2), g.modal_text, 1);
        if (button(x + w - 24 - 100, y + h - 24 - 44, 100, 44, "OK", -1, HEX(C_BTN), HEX(0xFFFFFF), 17, 1)) g.modal = M_NONE;
    }
}

static void draw_toast(void)
{
    if (!g.toast[0] || SDL_GetTicks() > g.toast_until) return;
    float tw = ui_text_w(F_BOLDIT, 15, g.toast, 0.5f);
    float x = (960 - tw - 40) / 2, y = 540 - 24 - 40 - 50;
    ui_bar(x, y, tw + 40, 40, HEX(C_INK), 3, 0, HEX(C_INK));
    ui_text(F_BOLDIT, 15, x + 20, y + 11, HEX(C_ACCENT), g.toast, 0.5f);
}

/* ---------------- window: hit test + 16:9 sizing ---------------- */

static SDL_HitTestResult hit_test(SDL_Window *win, const SDL_Point *pt, void *data)
{
    (void)data;
    int w, h;
    SDL_GetWindowSize(win, &w, &h);
    const int b = 6;
    if (!(SDL_GetWindowFlags(win) & SDL_WINDOW_FULLSCREEN_DESKTOP)) {
        int l = pt->x < b, r = pt->x >= w - b, t = pt->y < b, bo = pt->y >= h - b;
        if (t && l) return SDL_HITTEST_RESIZE_TOPLEFT;
        if (t && r) return SDL_HITTEST_RESIZE_TOPRIGHT;
        if (bo && l) return SDL_HITTEST_RESIZE_BOTTOMLEFT;
        if (bo && r) return SDL_HITTEST_RESIZE_BOTTOMRIGHT;
        if (t) return SDL_HITTEST_RESIZE_TOP;
        if (bo) return SDL_HITTEST_RESIZE_BOTTOM;
        if (l) return SDL_HITTEST_RESIZE_LEFT;
        if (r) return SDL_HITTEST_RESIZE_RIGHT;
    }
    // top strip of the window drags it, except where the chips are
    float s = (float)w / 960.0f;
    if (pt->y < 60 * s && pt->x < w - 130 * s) return SDL_HITTEST_DRAGGABLE;
    return SDL_HITTEST_NORMAL;
}

#ifdef _WIN32
static WNDPROC sOldProc;
static LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg == WM_SIZING) {
        RECT *r = (RECT *)lp;
        RECT cr = { 0, 0, 0, 0 };
        AdjustWindowRectEx(&cr, (DWORD)GetWindowLongPtr(hwnd, GWL_STYLE), FALSE, (DWORD)GetWindowLongPtr(hwnd, GWL_EXSTYLE));
        int fw = cr.right - cr.left, fh = cr.bottom - cr.top;
        int cw = r->right - r->left - fw, ch = r->bottom - r->top - fh;
        if (wp == WMSZ_TOP || wp == WMSZ_BOTTOM) cw = ch * 16 / 9;
        else ch = cw * 9 / 16;
        if (cw < 960) { cw = 960; ch = 540; }
        if (wp == WMSZ_TOP || wp == WMSZ_TOPLEFT || wp == WMSZ_TOPRIGHT) r->top = r->bottom - ch - fh;
        else r->bottom = r->top + ch + fh;
        if (wp == WMSZ_LEFT || wp == WMSZ_TOPLEFT || wp == WMSZ_BOTTOMLEFT) r->left = r->right - cw - fw;
        else r->right = r->left + cw + fw;
        return TRUE;
    }
    return CallWindowProc(sOldProc, hwnd, msg, wp, lp);
}
#endif

static SDL_Texture *load_png(const unsigned char *d, int len, int nearest)
{
    int w, h, n;
    unsigned char *px = stbi_load_from_memory(d, len, &w, &h, &n, 4);
    if (!px) return NULL;
    SDL_Texture *t = SDL_CreateTexture(ui.ren, SDL_PIXELFORMAT_ABGR8888, SDL_TEXTUREACCESS_STATIC, w, h);
    SDL_UpdateTexture(t, NULL, px, w * 4);
    SDL_SetTextureBlendMode(t, SDL_BLENDMODE_BLEND);
    SDL_SetTextureScaleMode(t, nearest ? SDL_ScaleModeNearest : SDL_ScaleModeBest);
    stbi_image_free(px);
    return t;
}

int main(int argc, char **argv);
#ifdef _WIN32
int WINAPI WinMain(HINSTANCE a, HINSTANCE b, LPSTR c, int d)
{
    (void)a; (void)b; (void)c; (void)d;
    return main(__argc, __argv);
}
#endif

int main(int argc, char **argv)
{
    if (argc == 5 && !strcmp(argv[1], "--finish-uninstall")) return plat_finish_uninstall(argv[2], argv[3], argv[4]);
    for (int i = 1; i < argc; i++)
        if (!strcmp(argv[i], "--dev")) sDevMode = 1;
    plat_exe_path(g.exe, sizeof(g.exe));
    plat_exe_dir(g.exe_dir, sizeof(g.exe_dir));
    {
        // what an earlier self-update left behind
        char old[1100];
        snprintf(old, sizeof(old), "%s.old", g.exe);
        plat_delete(old);
    }
    char p[1024];
    path_join(p, g.exe_dir, "launcher\\launcher.cfg");
    Cfg probe;
    cfg_load(&probe, p);
    if (cfg_int(&probe, "installed", 0)) {
        g.installed = 1;
        snprintf(g.install, sizeof(g.install), "%s", g.exe_dir);
        load_install();
        g.screen = S_HOME;
    } else {
        snprintf(g.install, sizeof(g.install), "%s", DEFAULT_INSTALL);
        g.music_on = 1;
        g.music_vol = 50;
        g.video_on = 1;
        g.screen = S_SETUP;
        // a ROM next to the launcher is picked up automatically
        path_join(p, g.exe_dir, "baserom.gba");
        if (plat_exists(p)) set_rom(p);
    }

#ifndef _WIN32
    if (getenv("RL_SCREEN")) {
        g.screen = atoi(getenv("RL_SCREEN"));
        g.installed = 1;
        g.music_on = 1;
        g.video_on = 1;
        if (getenv("RL_TAB")) g.opt_tab = atoi(getenv("RL_TAB"));
        if (getenv("RL_VER")) cfg_set(&g.lc, "version", getenv("RL_VER"));
        g.check_updates = 1;
        if (getenv("RL_MODAL")) { g.modal = M_UNINSTALL; g.keep_saves = 1; }
        if (g.screen == S_WORK) {
            job_start(atoi(getenv("RL_JOB")));
            SDL_Delay(50);
        }
    }
#endif
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "1");
    SDL_SetHint(SDL_HINT_MOUSE_FOCUS_CLICKTHROUGH, "1");
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_EVENTS) != 0) {
        plat_message("Redux Launcher", SDL_GetError());
        return 1;
    }
    int ww = cfg_int(&g.lc, "window_w", 960);
    if (ww < 960) ww = 960;
    SDL_Window *win = SDL_CreateWindow("Sonic Advance 2 Redux", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, ww, ww * 9 / 16,
                                       SDL_WINDOW_BORDERLESS | SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIDDEN | SDL_WINDOW_ALLOW_HIGHDPI);
    if (!win) {
        plat_message("Redux Launcher", SDL_GetError());
        return 1;
    }
    SDL_SetWindowMinimumSize(win, 960, 540);
    SDL_SetWindowHitTest(win, hit_test, NULL);
#ifdef _WIN32
    SDL_SysWMinfo wi;
    SDL_VERSION(&wi.version);
    if (SDL_GetWindowWMInfo(win, &wi)) {
        HWND hwnd = wi.info.win.window;
        sOldProc = (WNDPROC)SetWindowLongPtr(hwnd, GWLP_WNDPROC, (LONG_PTR)wnd_proc);
        HICON ic = LoadIcon(GetModuleHandle(NULL), MAKEINTRESOURCE(1));
        if (ic) {
            SendMessage(hwnd, WM_SETICON, ICON_BIG, (LPARAM)ic);
            SendMessage(hwnd, WM_SETICON, ICON_SMALL, (LPARAM)ic);
        }
    }
#endif
    SDL_Renderer *ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
    if (!ren) ren = SDL_CreateRenderer(win, -1, 0);
    const unsigned char *fonts[F_COUNT] = { res_font_reg, res_font_semi, res_font_bold, res_font_boldit, res_font_saira };
    if (ui_init(win, ren, fonts, NULL)) {
        plat_message("Redux Launcher", "Font error");
        return 1;
    }
    g.logo = load_png(res_logo, RLEN(logo), 0);
    g.shadow = load_png(res_shadow, RLEN(shadow), 1);
    g.video = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, 960, 540);
    SDL_SetTextureBlendMode(g.video, SDL_BLENDMODE_NONE);
    {
        // first frame black until the decoder starts
        void *pix;
        int pitch;
        if (SDL_LockTexture(g.video, NULL, &pix, &pitch) == 0) {
            memset(pix, 0, (size_t)pitch * 540);
            SDL_UnlockTexture(g.video);
        }
    }
    video_start(res_video, (size_t)RLEN(video), 960, 540);
    if (!g.video_on) video_pause(1);
    audio_set_volume(g.music_vol);
    audio_mute(!g.music_on);
    audio_start(res_intro, RLEN(intro), res_loop, RLEN(loop));
    if (g.fullscreen) SDL_SetWindowFullscreen(win, SDL_WINDOW_FULLSCREEN_DESKTOP);
    {
        // left over by a self-update
        char old[1100];
        snprintf(old, sizeof(old), "%s.old", g.exe);
        if (plat_exists(old)) plat_delete(old);
    }
    if (!g.installed || g.check_updates) rel_check();
    SDL_ShowWindow(win);

    while (!g.quit) {
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            switch (e.type) {
            case SDL_QUIT: g.quit = 1; break;
            case SDL_MOUSEBUTTONDOWN:
                if (e.button.button == SDL_BUTTON_RIGHT) ui.rclicked = 1;
                break;
            case SDL_MOUSEBUTTONUP:
                if (e.button.button == SDL_BUTTON_LEFT) ui.clicked = 1;
                break;
            case SDL_MOUSEWHEEL: ui.wheel += e.wheel.y; break;
            case SDL_DROPFILE:
                if (g.screen == S_SETUP) set_rom(e.drop.file);
                SDL_free(e.drop.file);
                break;
            case SDL_WINDOWEVENT:
                if (e.window.event == SDL_WINDOWEVENT_SIZE_CHANGED) {
                    ui_layout();
                    if (!g.fullscreen && g.installed) {
                        cfg_seti(&g.lc, "window_w", e.window.data1);
                        cfg_save(&g.lc);
                    }
                }
                break;
            case SDL_KEYDOWN:
                if (g.bind_wait) {
                    if (e.key.keysym.sym != SDLK_ESCAPE) {
                        char key[24];
                        snprintf(key, sizeof(key), "bind_key_%d", g.bind_wait - 1);
                        cfg_seti(&g.ps, key, e.key.keysym.sym);
                        save_ps();
                    }
                    g.bind_wait = 0;
                    break;
                }
                if (e.key.keysym.sym == SDLK_ESCAPE || e.key.keysym.sym == SDLK_RETURN) {
                    if (g.modal) g.modal = M_NONE;
                    else if (e.key.keysym.sym == SDLK_ESCAPE && (g.screen == S_OPTIONS || g.screen == S_CHANGELOG || g.screen == S_UPDATE))
                        g.screen = g.screen == S_CHANGELOG && g.prev_screen == S_UPDATE ? S_UPDATE : S_HOME;
                }
                if (e.key.keysym.sym == SDLK_RETURN && (e.key.keysym.mod & KMOD_ALT)) {
                    g.fullscreen = !g.fullscreen;
                    SDL_SetWindowFullscreen(win, g.fullscreen ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0);
                    save_lc();
                }
                break;
            }
        }
        // game finished: bring the launcher back
        if (g.game && plat_wait(g.game, 0)) {
            plat_close(g.game);
            g.game = NULL;
            audio_pause(0);
            if (g.video_on) video_pause(0);
            SDL_RestoreWindow(win);
            SDL_RaiseWindow(win);
            load_install(); // the game may have changed its settings
        }
        if (g.game) {
            SDL_Delay(100);
            continue;
        }
        self_update_tick();

        // the startup check found a newer version: show it once
        if (g.installed && !g.auto_shown && rel.state == REL_OK) {
            g.auto_shown = 1;
            if (update_available() && g.screen == S_HOME) g.screen = S_UPDATE;
        }
        ui_frame_begin();
        int blocked = g.modal != M_NONE;
        int saved_click = ui.clicked;
        if (blocked) ui.clicked = 0; // the screen behind a dialog doesn't react
        SDL_SetRenderDrawColor(ren, 5, 10, 31, 255);
        SDL_RenderClear(ren);
        switch (g.screen) {
        case S_SETUP: screen_setup(); break;
        case S_WORK: screen_work(); break;
        case S_HOME: screen_home(); break;
        case S_UPDATE: screen_update(); break;
        case S_CHANGELOG: screen_changelog(); break;
        case S_OPTIONS: screen_options(); break;
        }
        if (blocked) ui.clicked = saved_click;
        modal();
        draw_toast();
        // during setup there is no top bar: still let the user close the window
        if (g.screen == S_SETUP || g.screen == S_WORK) {
            if (g.screen == S_SETUP || job.done || job.kind != JOB_UNINSTALL) {
                if (chip(960 - 24 - 42, 14, IC_CLOSE, HEX(C_RED))) g.quit = 1;
            }
        }
        ui_frame_end();
#ifndef _WIN32
        {
            static int frames;
            const char *shot = getenv("RL_SHOT");
            if (shot && ++frames == 40) {
                int w, h;
                SDL_GetRendererOutputSize(ren, &w, &h);
                SDL_Surface *s = SDL_CreateRGBSurfaceWithFormat(0, w, h, 32, SDL_PIXELFORMAT_ARGB8888);
                SDL_RenderReadPixels(ren, NULL, SDL_PIXELFORMAT_ARGB8888, s->pixels, s->pitch);
                SDL_SaveBMP(s, shot);
                g.quit = 1;
            }
        }
#endif
        SDL_RenderPresent(ren);
    }

    // a job still running (e.g. the window was closed mid-install) is told to stop
    if (g.screen == S_WORK && !job.done) {
        job.cancel = 1;
        SDL_HideWindow(win);
        for (int i = 0; i < 600 && !job.done; i++) SDL_Delay(50); // up to 30 s to stop make and clean up
    }
    video_stop();
    audio_stop();
    if (job.kind == JOB_UNINSTALL && job.done == 1) plat_self_delete(g.exe, g.install);
    SDL_DestroyRenderer(ren);
    SDL_DestroyWindow(win);
    SDL_Quit();
    return 0;
}
