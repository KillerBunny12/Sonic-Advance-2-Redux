#include "json.h"
#include <stdlib.h>
#include <string.h>

typedef struct { const char *p; int err; } P;

static void ws(P *s) { while (*s->p == ' ' || *s->p == '\t' || *s->p == '\n' || *s->p == '\r') s->p++; }

static JNode *node(int t)
{
    JNode *n = calloc(1, sizeof(JNode));
    n->type = t;
    return n;
}

static void put_utf8(char **o, unsigned c)
{
    char *q = *o;
    if (c < 0x80) *q++ = (char)c;
    else if (c < 0x800) { *q++ = 0xC0 | (c >> 6); *q++ = 0x80 | (c & 63); }
    else if (c < 0x10000) { *q++ = 0xE0 | (c >> 12); *q++ = 0x80 | ((c >> 6) & 63); *q++ = 0x80 | (c & 63); }
    else { *q++ = 0xF0 | (c >> 18); *q++ = 0x80 | ((c >> 12) & 63); *q++ = 0x80 | ((c >> 6) & 63); *q++ = 0x80 | (c & 63); }
    *o = q;
}

static unsigned hex4(const char *h)
{
    unsigned v = 0;
    for (int i = 0; i < 4; i++) {
        char c = h[i];
        v <<= 4;
        if (c >= '0' && c <= '9') v |= c - '0';
        else if (c >= 'a' && c <= 'f') v |= c - 'a' + 10;
        else if (c >= 'A' && c <= 'F') v |= c - 'A' + 10;
    }
    return v;
}

static char *pstr(P *s)
{
    if (*s->p != '"') { s->err = 1; return NULL; }
    s->p++;
    const char *b = s->p;
    size_t n = 0;
    while (b[n] && b[n] != '"') {
        if (b[n] == '\\' && b[n + 1]) n++;
        n++;
    }
    char *out = malloc(n * 2 + 4), *o = out;
    while (*s->p && *s->p != '"') {
        char c = *s->p++;
        if (c != '\\') { *o++ = c; continue; }
        c = *s->p++;
        switch (c) {
        case 'n': *o++ = '\n'; break;
        case 'r': *o++ = '\r'; break;
        case 't': *o++ = '\t'; break;
        case 'b': *o++ = '\b'; break;
        case 'f': *o++ = '\f'; break;
        case 'u': {
            unsigned cp = hex4(s->p);
            s->p += 4;
            if (cp >= 0xD800 && cp < 0xDC00 && s->p[0] == '\\' && s->p[1] == 'u') {
                unsigned lo = hex4(s->p + 2);
                s->p += 6;
                cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
            }
            put_utf8(&o, cp);
            break;
        }
        default: *o++ = c;
        }
    }
    *o = 0;
    if (*s->p == '"') s->p++;
    else s->err = 1;
    return out;
}

static JNode *pval(P *s, int depth)
{
    ws(s);
    if (depth > 64) { s->err = 1; return NULL; }
    char c = *s->p;
    if (c == '{' || c == '[') {
        int obj = c == '{';
        JNode *n = node(obj ? J_OBJ : J_ARR), *last = NULL;
        s->p++;
        ws(s);
        if (*s->p == (obj ? '}' : ']')) { s->p++; return n; }
        for (;;) {
            char *k = NULL;
            if (obj) {
                ws(s);
                k = pstr(s);
                ws(s);
                if (s->err || *s->p != ':') { free(k); s->err = 1; return n; }
                s->p++;
            }
            JNode *v = pval(s, depth + 1);
            if (!v) { free(k); return n; }
            v->key = k;
            if (last) last->next = v;
            else n->child = v;
            last = v;
            ws(s);
            if (*s->p == ',') { s->p++; continue; }
            if (*s->p == (obj ? '}' : ']')) { s->p++; return n; }
            s->err = 1;
            return n;
        }
    }
    if (c == '"') {
        JNode *n = node(J_STR);
        n->str = pstr(s);
        return n;
    }
    if (!strncmp(s->p, "true", 4)) { s->p += 4; JNode *n = node(J_BOOL); n->num = 1; return n; }
    if (!strncmp(s->p, "false", 5)) { s->p += 5; return node(J_BOOL); }
    if (!strncmp(s->p, "null", 4)) { s->p += 4; return node(J_NULL); }
    if (c == '-' || (c >= '0' && c <= '9')) {
        char *e;
        JNode *n = node(J_NUM);
        n->num = strtod(s->p, &e);
        s->p = e;
        return n;
    }
    s->err = 1;
    return NULL;
}

JNode *json_parse(const char *text)
{
    P s = { text, 0 };
    JNode *n = pval(&s, 0);
    if (s.err) { json_free(n); return NULL; }
    return n;
}

void json_free(JNode *n)
{
    while (n) {
        JNode *nx = n->next;
        json_free(n->child);
        free(n->key);
        free(n->str);
        free(n);
        n = nx;
    }
}

JNode *json_get(JNode *o, const char *key)
{
    if (!o || o->type != J_OBJ) return NULL;
    for (JNode *c = o->child; c; c = c->next)
        if (c->key && !strcmp(c->key, key)) return c;
    return NULL;
}

const char *json_str(JNode *o, const char *key, const char *def)
{
    JNode *n = json_get(o, key);
    return n && n->type == J_STR ? n->str : def;
}

int json_bool(JNode *o, const char *key)
{
    JNode *n = json_get(o, key);
    return n && n->type == J_BOOL && n->num != 0;
}
