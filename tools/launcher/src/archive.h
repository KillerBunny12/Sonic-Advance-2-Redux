#pragma once
#include <stdio.h>

// Return nonzero to keep the entry.
typedef int (*ar_filter_fn)(const char *name, int isDir, void *ud);
// Return nonzero to cancel.
typedef int (*ar_progress_fn)(double frac, const char *name, void *ud);

int ar_mkdirs(const char *path);
FILE *ar_fopen(const char *path, const char *mode);
int ar_extract_7z(const char *archive, const char *dest, ar_filter_fn filter, ar_progress_fn progress, void *ud,
                  char *err, int errlen);
int ar_extract_zip(const char *archive, const char *dest, const char *strip_prefix, int only_changed,
                   ar_filter_fn filter, ar_progress_fn progress, void *ud, int *changed_out, char *err, int errlen);
int ar_zip_root(const char *archive, char *out, int cap);
