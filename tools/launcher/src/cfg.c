#include "cfg.h"
#include "archive.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void cfg_load(Cfg *c, const char *path)
{
    memset(c, 0, sizeof(*c));
    snprintf(c->path, sizeof(c->path), "%s", path);
    FILE *f = ar_fopen(path, "rb");
    if (!f) return;
    char line[512];
    while (fgets(line, sizeof(line), f) && c->n < 160) {
        line[strcspn(line, "\r\n")] = 0;
        char *eq = strchr(line, '=');
        if (!eq) continue;
        *eq = 0;
        snprintf(c->key[c->n], 48, "%s", line);
        snprintf(c->val[c->n], 256, "%s", eq + 1);
        c->n++;
    }
    fclose(f);
}

int cfg_save(Cfg *c)
{
    FILE *f = ar_fopen(c->path, "wb");
    if (!f) return -1;
    for (int i = 0; i < c->n; i++) fprintf(f, "%s=%s\n", c->key[i], c->val[i]);
    fclose(f);
    return 0;
}

const char *cfg_get(Cfg *c, const char *key, const char *def)
{
    for (int i = 0; i < c->n; i++)
        if (!strcmp(c->key[i], key)) return c->val[i];
    return def;
}

int cfg_int(Cfg *c, const char *key, int def)
{
    const char *v = cfg_get(c, key, NULL);
    return v && *v ? atoi(v) : def;
}

void cfg_set(Cfg *c, const char *key, const char *val)
{
    for (int i = 0; i < c->n; i++)
        if (!strcmp(c->key[i], key)) {
            snprintf(c->val[i], 256, "%s", val);
            return;
        }
    if (c->n >= 160) return;
    snprintf(c->key[c->n], 48, "%s", key);
    snprintf(c->val[c->n], 256, "%s", val);
    c->n++;
}

void cfg_seti(Cfg *c, const char *key, int v)
{
    char b[32];
    snprintf(b, sizeof(b), "%d", v);
    cfg_set(c, key, b);
}
