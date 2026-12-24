#pragma once
#include <stdint.h>

typedef int (*plat_line_fn)(const char *line, void *ud);   // return nonzero to stop
typedef int (*net_progress_fn)(long long got, long long total, void *ud); // return nonzero to cancel

void plat_exe_path(char *out, int cap);
void plat_exe_dir(char *out, int cap);
int plat_exists(const char *path);
int plat_is_dir(const char *path);
int plat_copy(const char *src, const char *dst);
int plat_move(const char *src, const char *dst);
int plat_delete(const char *path);
int plat_rmtree(const char *path);
// Deletes the compiler's temporary .i and .s files under a build folder; returns how many
int plat_delete_build_leftovers(const char *dir);
long long plat_free_space(const char *path);
int plat_writable(const char *dir);
long long plat_mtime(const char *path);
int plat_cpu_count(void);

int plat_open_file(const char *title, char *out, int cap);
int plat_pick_folder(const char *title, char *out, int cap);
void plat_open_url(const char *url);
void plat_open_folder(const char *path);

// Runs a command with no window; each output line goes to cb. Returns exit code, or -1.
int plat_run_hidden(const char *cmdline, const char *cwd, const char *path_prepend, plat_line_fn cb, void *ud,
                    volatile int *cancel);
// Starts the game; returns an opaque handle (0 on error).
void *plat_spawn(const char *exe, const char *cwd);
int plat_wait(void *h, int ms); // 1 when the process ended
void plat_close(void *h);
void plat_self_delete(const char *exe, const char *dir_if_empty);
// Run by the temp copy plat_self_delete starts: waits for the launcher to close, then removes it
int plat_finish_uninstall(const char *pid, const char *exe, const char *dir);
int plat_rename_self(const char *exe); // moves the running exe aside to <exe>.old
void plat_message(const char *title, const char *text);

// GET into memory (caller frees *out). api=1 adds the GitHub API headers.
int net_get(const char *url, int api, char **out, char *err, int errlen);
int net_download(const char *url, const char *dest, net_progress_fn cb, void *ud, char *err, int errlen);
