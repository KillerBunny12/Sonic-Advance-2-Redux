#pragma once
// Tiny key=value file kept in order (unknown lines are preserved when saving).
typedef struct {
    int n;
    char key[160][48];
    char val[160][256];
    char path[1024];
} Cfg;

void cfg_load(Cfg *c, const char *path);
int cfg_save(Cfg *c);
const char *cfg_get(Cfg *c, const char *key, const char *def);
int cfg_int(Cfg *c, const char *key, int def);
void cfg_set(Cfg *c, const char *key, const char *val);
void cfg_seti(Cfg *c, const char *key, int v);
