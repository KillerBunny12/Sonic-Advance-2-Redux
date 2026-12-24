// Linux stand-ins so the launcher UI can be rendered and checked in the cloud (not shipped).
#include "plat.h"
#include "video.h"
#include <stdio.h>
#include <string.h>
#include <unistd.h>
void plat_exe_path(char *o, int c) { snprintf(o, c, "/tmp/lt/Redux Launcher.exe"); }
void plat_exe_dir(char *o, int c) { snprintf(o, c, "/tmp/lt"); }
int plat_exists(const char *p) { return access(p, 0) == 0; }
int plat_is_dir(const char *p) { (void)p; return 0; }
int plat_copy(const char *a, const char *b) { (void)a; (void)b; return 0; }
int plat_move(const char *a, const char *b) { return rename(a, b); }
int plat_delete(const char *p) { (void)p; return 0; }
int plat_rmtree(const char *p) { (void)p; return 0; }
int plat_delete_build_leftovers(const char *d) { (void)d; return 0; }
long long plat_free_space(const char *p) { (void)p; return 50LL << 30; }
int plat_writable(const char *d) { (void)d; return 1; }
long long plat_mtime(const char *p) { (void)p; return 0; }
int plat_cpu_count(void) { return 2; }
int plat_open_file(const char *t, char *o, int c) { (void)t; (void)o; (void)c; return 0; }
int plat_pick_folder(const char *t, char *o, int c) { (void)t; (void)o; (void)c; return 0; }
void plat_open_url(const char *u) { (void)u; }
void plat_open_folder(const char *p) { (void)p; }
int plat_run_hidden(const char *a, const char *b, const char *c, plat_line_fn cb, void *ud, volatile int *x) { (void)a;(void)b;(void)c;(void)cb;(void)ud;(void)x; return -1; }
void *plat_spawn(const char *e, const char *c) { (void)e; (void)c; return 0; }
int plat_wait(void *h, int ms) { (void)h; (void)ms; return 1; }
void plat_close(void *h) { (void)h; }
void plat_self_delete(const char *e, const char *d) { (void)e; (void)d; }
int plat_finish_uninstall(const char *p, const char *e, const char *d) { (void)p; (void)e; (void)d; return 0; }
void plat_message(const char *t, const char *x) { fprintf(stderr, "%s: %s\n", t, x); }
int net_download(const char *u, const char *d, net_progress_fn cb, void *ud, char *e, int n) { (void)u;(void)d;(void)cb;(void)ud; snprintf(e, n, "offline"); return -1; }
int video_start(const void *d, size_t l, int w, int h) { (void)d;(void)l;(void)w;(void)h; return 0; }
void video_pause(int p) { (void)p; }
int video_upload(SDL_Texture *t) { (void)t; return 0; }
void video_stop(void) {}
#include <stdlib.h>
int net_get(const char *u, int api, char **out, char *e, int n)
{
    (void)u; (void)api;
    const char *f = getenv("RL_RELEASES");
    if (!f) { snprintf(e, n, "offline"); return -1; }
    FILE *fp = fopen(f, "rb");
    if (!fp) { snprintf(e, n, "offline"); return -1; }
    fseek(fp, 0, SEEK_END); long L = ftell(fp); fseek(fp, 0, SEEK_SET);
    *out = malloc(L + 1); fread(*out, 1, L, fp); (*out)[L] = 0; fclose(fp);
    return 0;
}
int plat_rename_self(const char *e) { (void)e; return -1; }
