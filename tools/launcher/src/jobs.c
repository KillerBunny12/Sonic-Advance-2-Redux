// Install / update / repair / uninstall, run on a worker thread so the window stays responsive.
#include "jobs.h"
#include "archive.h"
#include "cfg.h"
#include "plat.h"
#include "redux_extract.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <unistd.h>
#define RemoveDirectoryA rmdir
#endif

Job job;
static FILE *sLogFile;
static char sExisting[1024]; // deepest part of the install path that existed before installing

#define W64_URL "https://github.com/skeeto/w64devkit/releases/download/v2.12.0/w64devkit-x64-2.12.0.7z.exe"
// The same compiler cut down to what the game's build uses (166 MB instead of 414 MB unpacked). It carries a marker
// file; when the build fails with it, the full w64devkit above is fetched and the build runs again.
// It lives in the repository (tools/toolchain_pack) and is read from the release being installed, else from main.
#define SLIM_TAG "toolchain-1"
#define SLIM_RAW "https://raw.githubusercontent.com/KillerBunny12/Sonic-Advance-2-Redux/"
#define SLIM_PATH "/tools/toolchain_pack/redux-toolchain-1.7z"
#define SLIM_MARKER "REDUX_TOOLCHAIN.txt"
#define SDL_URL "https://github.com/libsdl-org/SDL/releases/download/release-2.30.3/SDL2-devel-2.30.3-mingw.zip"
#define GAME_EXE "Sonic Advance 2 Redux.exe"
#define LAUNCHER_EXE "Redux Launcher.exe"

void job_log(const char *fmt, ...)
{
    char b[200];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(b, sizeof(b), fmt, ap);
    va_end(ap);
    SDL_LockMutex(job.lock);
    int i = (job.log_head + job.log_count) % LOG_LINES;
    if (job.log_count == LOG_LINES) job.log_head = (job.log_head + 1) % LOG_LINES;
    else job.log_count++;
    snprintf(job.log[i], sizeof(job.log[i]), "%s", b);
    if (sLogFile) {
        fprintf(sLogFile, "%s\n", b);
        fflush(sLogFile);
    }
    SDL_UnlockMutex(job.lock);
}

static void set_step(int s, const char *status)
{
    SDL_LockMutex(job.lock);
    job.step = s;
    job.step_frac = 0;
    snprintf(job.status, sizeof(job.status), "%s", status);
    SDL_UnlockMutex(job.lock);
    job_log("== %s", status);
}

// weights of each step in the overall bar
static double sWeight[MAX_STEPS];

static void set_frac(double f)
{
    if (f < 0) f = 0;
    if (f > 1) f = 1;
    double before = 0, tot = 0;
    for (int i = 0; i < job.nsteps; i++) {
        tot += sWeight[i];
        if (i < job.step) before += sWeight[i];
    }
    SDL_LockMutex(job.lock);
    job.step_frac = f;
    job.frac = tot > 0 ? (before + sWeight[job.step] * f) / tot : 0;
    SDL_UnlockMutex(job.lock);
}

static int fail(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(job.error, sizeof(job.error), fmt, ap);
    va_end(ap);
    job_log("ERROR: %s", job.error);
    return -1;
}

static void P(char *out, const char *a, const char *b) { snprintf(out, 1024, "%s\\%s", a, b); }

/* ---- progress adapters ---- */
typedef struct { double lo, hi; } Range;
static int dl_cb(long long got, long long total, void *ud)
{
    Range *r = ud;
    if (total > 0) set_frac(r->lo + (r->hi - r->lo) * (double)got / (double)total);
    return job.cancel;
}
static int ar_cb(double f, const char *name, void *ud)
{
    (void)name;
    Range *r = ud;
    set_frac(r->lo + (r->hi - r->lo) * f);
    return job.cancel;
}
static void rx_cb(int done, int total, const char *what, void *ud)
{
    (void)ud;
    (void)what;
    if (total > 0) set_frac((double)done / total);
}

// Parts of w64devkit the build never uses (docs, cmake, vim, fortran, debugger, 32-bit libs): ~300 MB saved.
static int w64_filter(const char *name, int isDir, void *ud)
{
    (void)isDir;
    (void)ud;
    static const char *const skip[] = {
        "w64devkit/share/", "w64devkit/lib32/", "w64devkit/src/", "w64devkit/Dockerfile",
        "w64devkit/bin/cmake.exe", "w64devkit/bin/ccmake.exe", "w64devkit/bin/cpack.exe", "w64devkit/bin/ctest.exe",
        "w64devkit/bin/gdb.exe", "w64devkit/bin/gfortran.exe", "w64devkit/bin/dcmake.exe", "w64devkit/bin/cmcldeps.exe",
        "w64devkit/bin/vim.exe", "w64devkit/bin/ctags.exe", "w64devkit/bin/cppcheck.exe",
    };
    for (size_t i = 0; i < sizeof(skip) / sizeof(skip[0]); i++)
        if (!strncmp(name, skip[i], strlen(skip[i]))) return 0;
    if (strstr(name, "/f951.exe") || strstr(name, "gfortran")) return 0;
    return 1;
}

static int toolchain_is_slim(const char *tc)
{
    char m[1024];
    snprintf(m, sizeof(m), "%s\\w64devkit\\" SLIM_MARKER, tc);
    return plat_exists(m);
}

// The small package into <dest>; 0 when it is there and complete
static int install_slim(const char *ldir, const char *dest)
{
    char dl[1024], pkg[1024], make[1024];
    P(dl, ldir, "download");
    ar_mkdirs(dl);
    P(pkg, dl, "redux-toolchain.7z");
    snprintf(make, sizeof(make), "%s\\w64devkit\\bin\\make.exe", dest);
    char url[512];
    int bad = 1;
    job_log("Downloading the compiler (22 MB)");
    for (int k = job.target_tag[0] ? 0 : 1; k < 2 && bad; k++) {
        Range r = { 0, 0.55 };
        snprintf(url, sizeof(url), "%s%s%s", SLIM_RAW, k == 0 ? job.target_tag : "main", SLIM_PATH);
        bad = net_download(url, pkg, dl_cb, &r, job.error, sizeof(job.error));
    }
    if (!bad) {
        job_log("Unpacking the compiler");
        Range r2 = { 0.55, 0.85 };
        bad = ar_extract_7z(pkg, dest, NULL, ar_cb, &r2, job.error, sizeof(job.error));
    }
    plat_delete(pkg);
    if (!bad && plat_exists(make) && toolchain_is_slim(dest)) return 0;
    job_log("The small compiler package isn't available (%s)", job.error[0] ? job.error : "incomplete");
    job.error[0] = 0;
    plat_rmtree(dest);
    return -1;
}

// The complete w64devkit into <dest>
static int install_full(const char *ldir, const char *dest)
{
    char dl[1024], pkg[1024], make[1024];
    P(dl, ldir, "download");
    ar_mkdirs(dl);
    P(pkg, dl, "w64devkit.7z.exe");
    snprintf(make, sizeof(make), "%s\\w64devkit\\bin\\make.exe", dest);
    if (!plat_exists(pkg)) {
        job_log("Downloading the compiler (w64devkit, 70 MB)");
        Range r = { 0, 0.55 };
        if (net_download(W64_URL, pkg, dl_cb, &r, job.error, sizeof(job.error))) return -1;
    }
    job_log("Unpacking the compiler");
    Range r = { 0.55, 0.85 };
    if (ar_extract_7z(pkg, dest, w64_filter, ar_cb, &r, job.error, sizeof(job.error))) return -1;
    if (!plat_exists(make)) return fail("The compiler did not unpack correctly");
    plat_delete(pkg); // unpacked: no need to keep the installer
    return 0;
}

// The small package, unless it already failed to build the game here (then the full w64devkit)
static int want_full(Cfg *lc)
{
    const char *f = cfg_get(lc, "slim_failed", NULL);
    return f && !strcmp(f, SLIM_TAG);
}

static int step_toolchain(const char *ldir, Cfg *lc)
{
    char tc[1024], make[1024];
    P(tc, ldir, "toolchain");
    snprintf(make, sizeof(make), "%s\\w64devkit\\bin\\make.exe", tc);
    if (plat_exists(make) && !toolchain_is_slim(tc) && !want_full(lc)) {
        // installed before the small package existed: swap the full w64devkit (414 MB) for it, if it can be had
        char nt[1024];
        P(nt, ldir, "toolchain.new");
        plat_rmtree(nt);
        job_log("Replacing the compiler with the smaller package");
        if (install_slim(ldir, nt) == 0) {
            plat_rmtree(tc);
            if (plat_move(nt, tc)) return fail("Can't move the new compiler into place");
        }
    }
    if (!plat_exists(make)) {
        if (want_full(lc) || install_slim(ldir, tc) != 0)
            if (install_full(ldir, tc)) return -1;
    }
    set_frac(0.85);
    char src[1024], sdl[1024], zip[1024], ext[1024], dl[1024];
    P(dl, ldir, "download");
    ar_mkdirs(dl);
    P(src, ldir, "source");
    snprintf(ext, sizeof(ext), "%s\\ext", src);
    snprintf(sdl, sizeof(sdl), "%s\\SDL2-2.30.3\\x86_64-w64-mingw32\\bin\\SDL2.dll", ext);
    if (!plat_exists(sdl)) {
        P(zip, dl, "SDL2-devel-2.30.3-mingw.zip");
        if (!plat_exists(zip)) {
            job_log("Downloading SDL2 (16 MB)");
            Range r = { 0.85, 0.97 };
            if (net_download(SDL_URL, zip, dl_cb, &r, job.error, sizeof(job.error))) return -1;
        }
        ar_mkdirs(ext);
        Range r = { 0.97, 1.0 };
        if (ar_extract_zip(zip, ext, NULL, 0, NULL, ar_cb, &r, NULL, job.error, sizeof(job.error))) return -1;
        if (!plat_exists(sdl)) return fail("SDL2 did not unpack correctly");
        plat_delete(zip);
    }
    set_frac(1);
    return 0;
}

static int step_source(const char *ldir)
{
    char src[1024], zip[1024], dl[1024];
    P(src, ldir, "source");
    ar_mkdirs(src);
    const char *from = NULL;
    if (job.dev_source[0] && plat_exists(job.dev_source)) {
        from = job.dev_source; // development: local source zip next to the launcher
    } else {
        if (!job.source_url[0]) return fail("No release to install was found on GitHub");
        P(dl, ldir, "download");
        ar_mkdirs(dl);
        P(zip, dl, "source.zip");
        job_log("Downloading %s (%s)", job.target_ver, job.source_url);
        Range r = { 0, 0.7 };
        if (net_download(job.source_url, zip, dl_cb, &r, job.error, sizeof(job.error))) return -1;
        from = zip;
    }
    char root[512];
    ar_zip_root(from, root, sizeof(root));
    job_log("Unpacking %s", from);
    Range r = { from == job.dev_source ? 0 : 0.7, 1 };
    int changed = 0;
    if (ar_extract_zip(from, src, root[0] ? root : NULL, 1, NULL, ar_cb, &r, &changed, job.error, sizeof(job.error)))
        return -1;
    job_log("%d files new or changed", changed);
    if (from != job.dev_source)
        plat_delete(from); // unpacked: the downloaded zip isn't needed any more
    return 0;
}

static int step_extract(const char *ldir)
{
    char src[1024], data[1024];
    P(src, ldir, "source");
    snprintf(data, sizeof(data), "%s\\tools\\redux_extract\\data", src);
    if (!job.rom[0]) return fail("No ROM selected");
    if (!rx_check_rom(job.rom, NULL)) return fail("This ROM is not Sonic Advance 2 (USA)");
    job_log("Extracting from %s", job.rom);
    if (rx_extract(job.rom, data, src, rx_cb, NULL, job.error, sizeof(job.error))) return -1;
    return 0;
}

static int make_line(const char *line, void *ud)
{
    (void)ud;
    job_log("%s", line);
    job.build_lines++;
    int exp = job.build_lines_expected > 50 ? job.build_lines_expected : 900;
    double f = (double)job.build_lines / exp;
    set_frac(f > 0.99 ? 0.99 : f);
    return 0;
}

static int step_build(const char *ldir, Cfg *lc)
{
    char src[1024], bin[1024], cmd[2048], exe[1024];
    P(src, ldir, "source");
    snprintf(bin, sizeof(bin), "%s\\toolchain\\w64devkit\\bin", ldir);
    snprintf(exe, sizeof(exe), "%s\\sa2.sdl_win32.exe", src);
    long long before = plat_mtime(exe);
    int n = plat_cpu_count();
    {
        // older versions kept the compiler's temporary files (about 220 MB); the build deletes them now
        char bd[1024];
        snprintf(bd, sizeof(bd), "%s\\build", src);
        int k = plat_delete_build_leftovers(bd);
        if (k > 0) job_log("Removed %d temporary build files", k);
    }
    snprintf(cmd, sizeof(cmd),
             "\"%s\\make.exe\" PLATFORM=sdl_win32 CPU_ARCH=i386 PREFIX= REDUX_PREBUILT_TOOLS=1 -k -j%d", bin, n);
    job.build_lines = 0;
    job.build_lines_expected = cfg_int(lc, "build_lines", 900);
    // an incremental build prints far fewer lines; it was measured last time too
    if (plat_exists(exe) && job.kind == JOB_UPDATE) job.build_lines_expected = cfg_int(lc, "update_lines", 200);
    job_log("%s", cmd);
    int code = plat_run_hidden(cmd, src, bin, make_line, NULL, &job.cancel);
    if (job.cancel) return fail("Cancelled");
    long long after = plat_mtime(exe);
    if (code != 0 || !after || (before && after < before))
        return fail("The game didn't compile (make exited with %d). Open \"Show details\" for the log.", code);
    if (job.kind == JOB_UPDATE) cfg_seti(lc, "update_lines", job.build_lines);
    else cfg_seti(lc, "build_lines", job.build_lines);
    set_frac(1);
    return 0;
}

static int step_finish(const char *ldir, Cfg *lc)
{
    char src[1024], a[1024], b[1024];
    P(src, ldir, "source");
    snprintf(a, sizeof(a), "%s\\sa2.sdl_win32.exe", src);
    P(b, job.install, GAME_EXE);
    if (plat_copy(a, b)) return fail("Can't write %s. Is the game still open?", b);
    snprintf(a, sizeof(a), "%s\\ext\\SDL2-2.30.3\\x86_64-w64-mingw32\\bin\\SDL2.dll", src);
    P(b, job.install, "SDL2.dll");
    if (plat_copy(a, b)) return fail("Can't write %s", b);
    set_frac(0.4);
    // the launcher lives next to the game; a release can ship a newer one
    P(b, job.install, LAUNCHER_EXE);
    char newl[1024] = "";
    if (job.launcher_url[0]) {
        char dl[1024];
        P(dl, ldir, "download");
        ar_mkdirs(dl);
        P(newl, dl, "launcher_new.exe");
        job_log("Downloading the new launcher");
        if (net_download(job.launcher_url, newl, NULL, NULL, job.error, sizeof(job.error))) {
            job_log("Launcher download failed (%s), keeping this one", job.error);
            job.error[0] = 0;
            newl[0] = 0;
        }
    }
    if (_stricmp(job.self_exe, b) != 0) {
        if (plat_copy(newl[0] ? newl : job.self_exe, b)) return fail("Can't copy the launcher to %s", b);
    } else if (newl[0]) {
        // replacing the running exe: move it aside first (Windows allows renaming a running exe)
        if (plat_rename_self(b) == 0 && plat_copy(newl, b) == 0) job.relaunch = 1;
        else job_log("Couldn't replace the launcher, keeping this one");
    }
    if (job.target_ver[0]) cfg_set(lc, "version", job.target_ver);
    else if (!cfg_get(lc, "version", NULL)) cfg_set(lc, "version", "0.0.0");
    cfg_set(lc, "dev_source", ""); // never remembered: --dev is per run
    cfg_seti(lc, "installed", 1);
    if (cfg_save(lc)) return fail("Can't write %s", lc->path);
    set_frac(0.7);
    char dl[1024];
    P(dl, ldir, "download");
    plat_rmtree(dl);
    set_frac(1);
    return 0;
}

static int run_install(void)
{
    char ldir[1024], cfgp[1024];
    P(ldir, job.install, "launcher");
    ar_mkdirs(ldir);
    if (!plat_is_dir(ldir)) return fail("Can't create %s", ldir);
    P(cfgp, ldir, "launcher.cfg");
    Cfg *lc = malloc(sizeof(Cfg));
    cfg_load(lc, cfgp);
    int r = -1;
    if (job.kind == JOB_REPAIR) {
        char src[1024];
        P(src, ldir, "source");
        job_log("Removing the old source tree");
        plat_rmtree(src);
    }
    int s = 0;
    set_step(s, "Preparing the compiler");
    if (step_toolchain(ldir, lc)) goto out;
    if (job.cancel) { fail("Cancelled"); goto out; }
    s++;
    set_step(s, job.steps[s]);
    if (step_source(ldir)) goto out;
    if (job.kind != JOB_UPDATE) {
        if (job.cancel) { fail("Cancelled"); goto out; }
        set_step(++s, "Extracting graphics, music and sound from your ROM");
        if (step_extract(ldir)) goto out;
    }
    if (job.cancel) { fail("Cancelled"); goto out; }
    set_step(++s, "Compiling the game");
    if (step_build(ldir, lc)) {
        char tc[1024];
        P(tc, ldir, "toolchain");
        if (job.cancel || !toolchain_is_slim(tc)) goto out;
        // the small compiler package couldn't build this version: build again with the full w64devkit
        job_log("Building again with the full compiler");
        job.error[0] = 0;
        cfg_set(lc, "slim_failed", SLIM_TAG);
        cfg_save(lc);
        plat_rmtree(tc);
        set_step(0, "Preparing the compiler");
        if (step_toolchain(ldir, lc)) goto out;
        set_step(s, "Compiling the game");
        if (step_build(ldir, lc)) goto out;
    }
    if (job.cancel) { fail("Cancelled"); goto out; }
    set_step(++s, "Finishing up");
    if (step_finish(ldir, lc)) goto out;
    r = 0;
out:
    free(lc);
    return r;
}

static int run_uninstall(void)
{
    char a[1024];
    int s = 0;
    set_step(s, "Removing the game");
    P(a, job.install, GAME_EXE);
    plat_delete(a);
    P(a, job.install, "SDL2.dll");
    plat_delete(a);
    P(a, job.install, "sa2_crash.txt");
    plat_delete(a);
    P(a, job.install, "Redux Launcher.log");
    plat_delete(a);
    set_frac(1);
    set_step(++s, "Removing build files and source code");
    P(a, job.install, "launcher\\source");
    plat_rmtree(a);
    P(a, job.install, "launcher\\download");
    plat_rmtree(a);
    set_frac(1);
    set_step(++s, "Removing the compiler");
    P(a, job.install, "launcher\\toolchain");
    plat_rmtree(a);
    set_frac(1);
    set_step(++s, "Removing launcher settings and addon music");
    P(a, job.install, "launcher");
    plat_rmtree(a);
    P(a, job.install, "addon music");
    plat_rmtree(a);
    if (!job.keep_saves) {
        P(a, job.install, "sa2.sav");
        plat_delete(a);
        P(a, job.install, "port_settings.cfg");
        plat_delete(a);
    }
    set_frac(1);
    set_step(++s, "Removing the launcher when you close it");
    return 0;
}

// Undo a cancelled first install: everything the launcher created goes away.
static void cleanup_install(void)
{
    job.cleaning = 1;
    SDL_LockMutex(job.lock);
    snprintf(job.status, sizeof(job.status), "Cancelling, removing the files it created");
    SDL_UnlockMutex(job.lock);
    job_log("== Cancelled: removing what was installed");
    SDL_Delay(500); // let make and its compilers exit
    char a[1024];
    for (int tries = 0; tries < 5; tries++) {
        P(a, job.install, "launcher");
        int bad = plat_rmtree(a);
        P(a, job.install, "Sonic Advance 2 Redux.exe");
        plat_delete(a);
        P(a, job.install, "SDL2.dll");
        plat_delete(a);
        P(a, job.install, LAUNCHER_EXE);
        if (_stricmp(a, job.self_exe) != 0) plat_delete(a);
        if (!bad) break;
        SDL_Delay(700);
    }
    // folders the install created (it may have made "C:\\Games" too), only when empty
    char d[1024];
    snprintf(d, sizeof(d), "%s", job.install);
    while (strlen(d) > strlen(sExisting) && _stricmp(d, sExisting) != 0) {
        RemoveDirectoryA(d);
        char *s = strrchr(d, '\\');
        if (!s) break;
        *s = 0;
    }
}

static int worker(void *ud)
{
    (void)ud;
    int r = job.kind == JOB_UNINSTALL ? run_uninstall() : run_install();
    if (r != 0 && job.cancel) {
        if (job.kind == JOB_INSTALL) cleanup_install();
        job_log("Cancelled");
        if (sLogFile) { fclose(sLogFile); sLogFile = NULL; }
        job.done = -2;
        return 0;
    }
    if (r == 0 && job.kind != JOB_UNINSTALL) {
        SDL_LockMutex(job.lock);
        job.step = job.nsteps;
        job.frac = 1;
        snprintf(job.status, sizeof(job.status), "Done");
        SDL_UnlockMutex(job.lock);
    }
    if (r == 0 && job.kind == JOB_UNINSTALL) {
        SDL_LockMutex(job.lock);
        job.frac = 1;
        snprintf(job.status, sizeof(job.status), "Done");
        SDL_UnlockMutex(job.lock);
    }
    if (sLogFile) { fclose(sLogFile); sLogFile = NULL; }
    job.done = r == 0 ? 1 : -1;
    return 0;
}

void job_start(int kind)
{
    if (!job.lock) job.lock = SDL_CreateMutex();
    job.kind = kind;
    job.done = 0;
    job.cancel = 0;
    job.error[0] = 0;
    job.log_head = job.log_count = 0;
    job.step = 0;
    job.frac = job.step_frac = 0;
    job.started = SDL_GetTicks();
    job.cleaning = 0;
    job.relaunch = 0;
    if (sLogFile) fclose(sLogFile);
    sLogFile = job.log_path[0] ? ar_fopen(job.log_path, "wb") : NULL;
    // remember which part of the install path already existed
    snprintf(sExisting, sizeof(sExisting), "%s", job.install);
    while (sExisting[0] && !plat_is_dir(sExisting)) {
        char *s = strrchr(sExisting, '\\');
        if (!s) { sExisting[0] = 0; break; }
        *s = 0;
    }
    int n = 0;
    if (kind == JOB_UNINSTALL) {
        const char *s[] = { "Removing the game", "Removing build files and source code", "Removing the compiler",
                            "Removing launcher settings and addon music", "Removing the launcher when you close it" };
        for (int i = 0; i < 5; i++) {
            snprintf(job.steps[n], 96, "%s", s[i]);
            sWeight[n++] = 1;
        }
    } else {
        snprintf(job.steps[n], 96, "Preparing the compiler");
        sWeight[n++] = 3;
        snprintf(job.steps[n], 96, "%s", job.dev_source[0] && plat_exists(job.dev_source) ? "Unpacking the Redux code" : "Downloading the Redux code");
        sWeight[n++] = 0.5;
        if (kind != JOB_UPDATE) {
            snprintf(job.steps[n], 96, "Extracting graphics, music and sound from your ROM");
            sWeight[n++] = 0.5;
        }
        snprintf(job.steps[n], 96, "Compiling the game");
        sWeight[n++] = kind == JOB_UPDATE ? 3 : 6;
        snprintf(job.steps[n], 96, "Finishing up");
        sWeight[n++] = 0.2;
    }
    job.nsteps = n;
    SDL_Thread *t = SDL_CreateThread(worker, "job", NULL);
    SDL_DetachThread(t);
}
