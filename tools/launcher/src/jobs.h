#pragma once
#include <SDL.h>

enum { JOB_NONE, JOB_INSTALL, JOB_UPDATE, JOB_REPAIR, JOB_UNINSTALL };

#define MAX_STEPS 6
#define LOG_LINES 300

typedef struct {
    int kind;
    // inputs
    char rom[1024];
    char install[1024];
    char dev_source[1024];
    char self_exe[1024];
    char log_path[1024];
    char source_url[512];   // GitHub zipball of the release to install
    char launcher_url[512]; // newer launcher exe from that release (optional)
    char target_ver[32];
    char target_tag[48];    // that release's git tag (the compiler package is read from it)
    int relaunch;           // set when the launcher replaced itself
    int keep_saves;
    // live state (written by the worker, read by the UI)
    SDL_mutex *lock;
    int nsteps;
    char steps[MAX_STEPS][96];
    int step;           // current step index
    double step_frac;   // 0..1 of the current step
    double frac;        // overall 0..1
    char status[160];   // label above the bar
    char log[LOG_LINES][200];
    int log_head, log_count;
    volatile int done;  // 1 = finished OK, -1 = failed, -2 = cancelled and cleaned up
    volatile int cleaning;
    volatile int cancel;
    char error[512];
    Uint32 started;
    int build_lines_expected;
    int build_lines;
} Job;

extern Job job;

void job_start(int kind);
void job_log(const char *fmt, ...);
