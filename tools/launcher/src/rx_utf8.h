// Forced into redux_extract.c in the launcher so ROM/install paths with any characters work on Windows.
#include <stdio.h>
#ifdef _WIN32
#include <direct.h>
#endif
FILE *ar_fopen(const char *path, const char *mode);
int ar_mkdirs(const char *path);
#define fopen ar_fopen
#define _mkdir(p) ar_mkdirs(p)
