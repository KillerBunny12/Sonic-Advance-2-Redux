#include "rel.h"
#include "json.h"
#include "plat.h"
#include <SDL.h>
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

RelList rel;

int ver_parse(const char *s, int v[3])
{
    v[0] = v[1] = v[2] = 0;
    while (*s && !isdigit((unsigned char)*s)) s++;
    if (!*s) return -1;
    sscanf(s, "%d.%d.%d", &v[0], &v[1], &v[2]);
    return 0;
}

int ver_cmp(const int a[3], const int b[3])
{
    for (int i = 0; i < 3; i++)
        if (a[i] != b[i]) return a[i] < b[i] ? -1 : 1;
    return 0;
}

int rel_find(const char *ver)
{
    int v[3];
    if (ver_parse(ver, v)) return -1;
    for (int i = 0; i < rel.n; i++)
        if (!ver_cmp(rel.r[i].v, v)) return i;
    return -1;
}

static int cmp_rel(const void *a, const void *b)
{
    return -ver_cmp(((const Rel *)a)->v, ((const Rel *)b)->v);
}

static int worker(void *ud)
{
    (void)ud;
    char *txt = NULL;
    char err[256];
    if (net_get("https://api.github.com/repos/" GH_OWNER "/" GH_REPO "/releases?per_page=40", 1, &txt, err, sizeof(err))) {
        snprintf(rel.err, sizeof(rel.err), "%s", err);
        rel.state = REL_FAILED;
        return 0;
    }
    JNode *root = json_parse(txt);
    free(txt);
    if (!root || root->type != J_ARR) {
        json_free(root);
        snprintf(rel.err, sizeof(rel.err), "Unexpected answer from GitHub");
        rel.state = REL_FAILED;
        return 0;
    }
    static Rel tmp[40];
    int n = 0;
    for (JNode *it = root->child; it && n < 40; it = it->next) {
        if (json_bool(it, "draft") || json_bool(it, "prerelease")) continue;
        Rel *r = &tmp[n];
        memset(r, 0, sizeof(*r));
        snprintf(r->tag, sizeof(r->tag), "%s", json_str(it, "tag_name", ""));
        if (ver_parse(r->tag, r->v)) continue;
        snprintf(r->ver, sizeof(r->ver), "%d.%d.%d", r->v[0], r->v[1], r->v[2]);
        snprintf(r->date, sizeof(r->date), "%.10s", json_str(it, "published_at", ""));
        snprintf(r->html, sizeof(r->html), "%s", json_str(it, "html_url", GH_PAGE "/releases"));
        snprintf(r->zip, sizeof(r->zip), "%s", json_str(it, "zipball_url", ""));
        const char *b = json_str(it, "body", "");
        r->body = strdup(b ? b : "");
        JNode *assets = json_get(it, "assets");
        for (JNode *a = assets ? assets->child : NULL; a; a = a->next) {
            const char *nm = json_str(a, "name", "");
            char low[256];
            snprintf(low, sizeof(low), "%s", nm);
            for (char *c = low; *c; c++) *c = (char)tolower((unsigned char)*c);
            size_t L = strlen(low);
            if (L > 4 && !strcmp(low + L - 4, ".exe") && strstr(low, "launcher")) {
                snprintf(r->launcher, sizeof(r->launcher), "%s", json_str(a, "browser_download_url", ""));
                // the last "x.y.z" in the name is the launcher's own version
                for (const char *c = low; *c; c++) {
                    int a1, b1, c1, used = 0;
                    if (isdigit((unsigned char)*c) && (c == low || !isdigit((unsigned char)c[-1]))
                        && sscanf(c, "%d.%d.%d%n", &a1, &b1, &c1, &used) == 3 && used > 4) {
                        r->lv[0] = a1, r->lv[1] = b1, r->lv[2] = c1;
                        c += used - 1;
                    }
                }
            }
        }
        n++;
    }
    json_free(root);
    qsort(tmp, n, sizeof(Rel), cmp_rel);
    for (int i = 0; i < rel.n; i++) free(rel.r[i].body);
    memcpy(rel.r, tmp, sizeof(Rel) * n);
    rel.n = n;
    rel.err[0] = 0;
    rel.state = REL_OK;
    return 0;
}

void rel_check(void)
{
    if (rel.state == REL_CHECKING) return;
    rel.state = REL_CHECKING;
    SDL_Thread *t = SDL_CreateThread(worker, "releases", NULL);
    if (t) SDL_DetachThread(t);
    else rel.state = REL_FAILED;
}

/* ---------------- markdown ---------------- */

// Removes **bold**, `code`, _em_ markers and turns [text](url) into text.
static void clean_inline(const char *s, char *out, int cap)
{
    int o = 0;
    while (*s && o < cap - 1) {
        if ((s[0] == '*' && s[1] == '*') || (s[0] == '_' && s[1] == '_')) { s += 2; continue; }
        if (*s == '`') { s++; continue; }
        if (*s == '[') {
            const char *close = strstr(s, "](");
            const char *end = close ? strchr(close, ')') : NULL;
            if (close && end) {
                for (const char *q = s + 1; q < close && o < cap - 1; q++) out[o++] = *q;
                s = end + 1;
                continue;
            }
        }
        if (*s == '\r') { s++; continue; }
        out[o++] = *s++;
    }
    out[o] = 0;
    while (o > 0 && (out[o - 1] == ' ' || out[o - 1] == '\t')) out[--o] = 0;
}

int md_lines(const char *body, MdLine *out, int max)
{
    int n = 0, last_gap = 1;
    const char *p = body ? body : "";
    while (*p && n < max) {
        const char *e = strchr(p, '\n');
        size_t len = e ? (size_t)(e - p) : strlen(p);
        char line[1024];
        if (len >= sizeof(line)) len = sizeof(line) - 1;
        memcpy(line, p, len);
        line[len] = 0;
        p = e ? e + 1 : p + len;
        char *t = line;
        while (*t == ' ' || *t == '\t') t++;
        if (!*t || *t == '\r') {
            if (!last_gap) {
                out[n].kind = ML_GAP;
                out[n].text[0] = 0;
                n++;
                last_gap = 1;
            }
            continue;
        }
        last_gap = 0;
        if (*t == '#') {
            while (*t == '#') t++;
            while (*t == ' ') t++;
            out[n].kind = ML_HEAD;
        } else if ((*t == '-' || *t == '*' || *t == '+') && t[1] == ' ') {
            t += 2;
            out[n].kind = ML_BULLET;
        } else if (!strncmp(t, "---", 3)) {
            continue;
        } else {
            out[n].kind = ML_TEXT;
        }
        clean_inline(t, out[n].text, sizeof(out[n].text));
        n++;
    }
    while (n > 0 && out[n - 1].kind == ML_GAP) n--;
    return n;
}

static int ncase_prefix(const char *a, const char *b)
{
    for (; *b; a++, b++)
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b)) return 0;
    return 1;
}

int rel_section(const Rel *r, const char *section, char items[][200], int max)
{
    static MdLine ml[400];
    int nl = md_lines(r->body, ml, 400);
    int in = 0, cnt = 0;
    for (int i = 0; i < nl && cnt < max; i++) {
        if (ml[i].kind == ML_HEAD) {
            in = ncase_prefix(ml[i].text, section);
            continue;
        }
        if (in && ml[i].kind == ML_BULLET) snprintf(items[cnt++], 200, "%s", ml[i].text);
    }
    return cnt;
}
