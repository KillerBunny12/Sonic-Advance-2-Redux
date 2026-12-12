// Sonic Advance 2 Redux - asset extractor (see redux_extract.h)
#include "redux_extract.h"

#include <errno.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#ifdef _WIN32
#include <direct.h>
#define MKDIR(p) _mkdir(p)
#else
#define MKDIR(p) mkdir(p, 0777)
#endif

#define ROM_SIZE   (16 * 1024 * 1024)
#define FIELD_MARK "~@~"

typedef struct {
    const uint8_t *p;
    size_t n;
} Bytes;

/* ---------- small helpers ---------- */

static void set_err(char *err, int len, const char *fmt, ...)
{
    va_list ap;
    if (err == NULL || len <= 0)
        return;
    va_start(ap, fmt);
    vsnprintf(err, (size_t)len, fmt, ap);
    va_end(ap);
}

static uint8_t *read_file(const char *path, size_t *size)
{
    FILE *f = fopen(path, "rb");
    uint8_t *buf;
    long n;
    if (f == NULL)
        return NULL;
    fseek(f, 0, SEEK_END);
    n = ftell(f);
    fseek(f, 0, SEEK_SET);
    buf = (uint8_t *)malloc((size_t)n + 1);
    if (buf != NULL && fread(buf, 1, (size_t)n, f) != (size_t)n) {
        free(buf);
        buf = NULL;
    }
    fclose(f);
    if (buf != NULL) {
        buf[n] = 0;
        *size = (size_t)n;
    }
    return buf;
}

// creates every folder on the way to the file
static void make_parent_dirs(const char *path)
{
    char tmp[1024];
    size_t i;
    snprintf(tmp, sizeof(tmp), "%s", path);
    for (i = 1; tmp[i] != 0; i++) {
        if (tmp[i] == '/' || tmp[i] == '\\') {
            char c = tmp[i];
            tmp[i] = 0;
            MKDIR(tmp);
            tmp[i] = c;
        }
    }
}

static int write_file(const char *tree, const char *rel, const void *data, size_t n)
{
    char path[1024];
    FILE *f;
    snprintf(path, sizeof(path), "%s/%s", tree, rel);
    make_parent_dirs(path);
    f = fopen(path, "wb");
    if (f == NULL)
        return -1;
    if (n > 0 && fwrite(data, 1, n, f) != n) {
        fclose(f);
        return -1;
    }
    return fclose(f) == 0 ? 0 : -1;
}

/* growable text buffer */
typedef struct {
    char *s;
    size_t len, cap;
} Str;

static void str_add(Str *b, const char *s, size_t n)
{
    if (b->len + n + 1 > b->cap) {
        size_t c = b->cap ? b->cap * 2 : 4096;
        while (c < b->len + n + 1)
            c *= 2;
        b->s = (char *)realloc(b->s, c);
        b->cap = c;
    }
    memcpy(b->s + b->len, s, n);
    b->len += n;
    b->s[b->len] = 0;
}
static void str_puts(Str *b, const char *s) { str_add(b, s, strlen(s)); }
static void str_printf(Str *b, const char *fmt, ...)
{
    char tmp[512];
    va_list ap;
    int n;
    va_start(ap, fmt);
    n = vsnprintf(tmp, sizeof(tmp), fmt, ap);
    va_end(ap);
    str_add(b, tmp, (size_t)n);
}

/* ---------- SHA1 ---------- */

#define ROL(x, n) (((x) << (n)) | ((x) >> (32 - (n))))
static void sha1(const uint8_t *data, size_t len, char out[41])
{
    uint32_t h[5] = { 0x67452301, 0xEFCDAB89, 0x98BADCFE, 0x10325476, 0xC3D2E1F0 };
    uint64_t bits = (uint64_t)len * 8;
    size_t total = ((len + 9 + 63) / 64) * 64, i, j;
    for (i = 0; i < total; i += 64) {
        uint8_t blk[64];
        uint32_t w[80], a, b, c, d, e;
        for (j = 0; j < 64; j++) {
            size_t k = i + j;
            if (k < len)
                blk[j] = data[k];
            else if (k == len)
                blk[j] = 0x80;
            else if (k >= total - 8)
                blk[j] = (uint8_t)(bits >> (8 * (total - 1 - k)));
            else
                blk[j] = 0;
        }
        for (j = 0; j < 16; j++)
            w[j] = ((uint32_t)blk[4 * j] << 24) | ((uint32_t)blk[4 * j + 1] << 16) | ((uint32_t)blk[4 * j + 2] << 8) | blk[4 * j + 3];
        for (j = 16; j < 80; j++)
            w[j] = ROL(w[j - 3] ^ w[j - 8] ^ w[j - 14] ^ w[j - 16], 1);
        a = h[0], b = h[1], c = h[2], d = h[3], e = h[4];
        for (j = 0; j < 80; j++) {
            uint32_t f, k, t;
            if (j < 20)
                f = (b & c) | (~b & d), k = 0x5A827999;
            else if (j < 40)
                f = b ^ c ^ d, k = 0x6ED9EBA1;
            else if (j < 60)
                f = (b & c) | (b & d) | (c & d), k = 0x8F1BBCDC;
            else
                f = b ^ c ^ d, k = 0xCA62C1D6;
            t = ROL(a, 5) + f + e + k + w[j];
            e = d, d = c, c = ROL(b, 30), b = a, a = t;
        }
        h[0] += a, h[1] += b, h[2] += c, h[3] += d, h[4] += e;
    }
    for (i = 0; i < 5; i++)
        sprintf(out + 8 * i, "%08x", h[i]);
}

int rx_check_rom(const char *rom_path, char *sha1_out)
{
    size_t n = 0;
    uint8_t *rom = read_file(rom_path, &n);
    char hash[41] = "";
    int ok;
    if (rom == NULL)
        return 0;
    sha1(rom, n, hash);
    free(rom);
    if (sha1_out != NULL)
        memcpy(sha1_out, hash, 41);
    ok = (n == ROM_SIZE && strcmp(hash, RX_ROM_SHA1) == 0);
    return ok;
}

/* ---------- GBA LZ77 (BIOS format 0x10) ---------- */

static uint8_t *lz77_decompress(const uint8_t *src, size_t avail, size_t *out_size)
{
    size_t size, o = 0, i = 4;
    uint8_t *out;
    if (avail < 4 || src[0] != 0x10)
        return NULL;
    size = src[1] | (src[2] << 8) | (src[3] << 16);
    out = (uint8_t *)malloc(size ? size : 1);
    while (o < size) {
        uint8_t flags;
        int b;
        if (i >= avail)
            goto bad;
        flags = src[i++];
        for (b = 0; b < 8 && o < size; b++) {
            if (flags & (0x80 >> b)) {
                unsigned v, n, disp;
                if (i + 1 >= avail)
                    goto bad;
                v = (src[i] << 8) | src[i + 1];
                i += 2;
                n = (v >> 12) + 3;
                disp = (v & 0xFFF) + 1;
                if (disp > o)
                    goto bad;
                while (n-- && o < size) {
                    out[o] = out[o - disp];
                    o++;
                }
            } else {
                if (i >= avail)
                    goto bad;
                out[o++] = src[i++];
            }
        }
    }
    *out_size = size;
    return out;
bad:
    free(out);
    return NULL;
}

/* blobs: compressed programs inside the ROM, unpacked once when first needed */
#define MAX_BLOBS 8
typedef struct {
    long rom_off;
    uint8_t *data;
    size_t size;
} Blob;
static Blob sBlobs[MAX_BLOBS];
static int sNumBlobs;

static int get_space(const Bytes *rom, long space, Bytes *out)
{
    int i;
    if (space == 0) {
        *out = *rom;
        return 0;
    }
    for (i = 0; i < sNumBlobs; i++) {
        if (sBlobs[i].rom_off == space) {
            out->p = sBlobs[i].data;
            out->n = sBlobs[i].size;
            return 0;
        }
    }
    if (sNumBlobs >= MAX_BLOBS || space < 0 || (size_t)space >= rom->n)
        return -1;
    sBlobs[sNumBlobs].rom_off = space;
    sBlobs[sNumBlobs].data = lz77_decompress(rom->p + space, rom->n - (size_t)space, &sBlobs[sNumBlobs].size);
    if (sBlobs[sNumBlobs].data == NULL)
        return -1;
    out->p = sBlobs[sNumBlobs].data;
    out->n = sBlobs[sNumBlobs].size;
    sNumBlobs++;
    return 0;
}

static void free_blobs(void)
{
    int i;
    for (i = 0; i < sNumBlobs; i++)
        free(sBlobs[i].data);
    sNumBlobs = 0;
}

/* ---------- songs: the ROM's compiled song data, written as assembly for the build ---------- */

static int write_song(const Bytes *space, const char *tree, char **tok, int ntok)
{
    // S name dir space off len grp ntracks t... nptrs (pos target)...
    const char *name = tok[1], *dir = tok[2], *grp = tok[6];
    long off = atol(tok[4]), len = atol(tok[5]);
    int nt = atoi(tok[7]), np, i, k, rowLen = 0;
    long *tracks, *ppos, *ptgt, hdr;
    char **labels;
    Str s = { 0 };
    char rel[512];
    if (8 + nt >= ntok)
        return -1;
    np = atoi(tok[8 + nt]);
    if (9 + nt + 2 * np > ntok || off < 0 || (size_t)(off + len + 8) > space->n)
        return -1;
    tracks = (long *)calloc((size_t)nt + 1, sizeof(long));
    ppos = (long *)calloc((size_t)np + 1, sizeof(long));
    ptgt = (long *)calloc((size_t)np + 1, sizeof(long));
    labels = (char **)calloc((size_t)len + 1, sizeof(char *));
    for (i = 0; i < nt; i++)
        tracks[i] = atol(tok[8 + i]);
    for (i = 0; i < np; i++) {
        ppos[i] = atol(tok[9 + nt + 2 * i]);
        ptgt[i] = atol(tok[10 + nt + 2 * i]);
    }
    // labels: tracks first (a later track with the same start wins), then pointer targets
    for (i = 0; i < nt; i++) {
        char tmp[160];
        if (tracks[i] < 0 || tracks[i] > len)
            continue;
        snprintf(tmp, sizeof(tmp), "%s_T%d", name, i);
        free(labels[tracks[i]]);
        labels[tracks[i]] = strdup(tmp);
    }
    for (i = 0; i < np; i++) {
        char tmp[160];
        if (ptgt[i] < 0 || ptgt[i] > len || labels[ptgt[i]] != NULL)
            continue;
        snprintf(tmp, sizeof(tmp), "%s_L%ld", name, ptgt[i]);
        labels[ptgt[i]] = strdup(tmp);
    }
    str_printf(&s, "\t.include \"asm/macros/c_decl.inc\"\n\t.include \"asm/macros/portable.inc\"\n\n\tmSectionRodata\n\t.global\tC_DECL(%s)\n\tmAlignWord\n\n",
               name);
#define FLUSH()                \
    if (rowLen) {              \
        str_puts(&s, "\n");    \
        rowLen = 0;            \
    }
    for (k = 0; k < len;) {
        int isPtr = -1;
        if (labels[k] != NULL) {
            FLUSH();
            str_printf(&s, "%s:\n", labels[k]);
        }
        for (i = 0; i < np; i++)
            if (ppos[i] == k)
                isPtr = i;
        if (isPtr >= 0) {
            FLUSH();
            str_printf(&s, "\tmPtr\t%s\n", labels[ptgt[isPtr]] ? labels[ptgt[isPtr]] : "0");
            k += 4;
            continue;
        }
        str_printf(&s, rowLen ? ",%u" : "\t.byte\t%u", space->p[off + k]);
        k++;
        if (++rowLen >= 16) {
            FLUSH();
        }
    }
    FLUSH();
#undef FLUSH
    hdr = (off + len + 3) & ~3L;
    str_printf(&s, "\n\tmAlignWord\nC_DECL(%s):\n\t.byte\t%u,%u,%u,%u\n\n\tmAlignWord\n\tmPtr\t%s\n", name, space->p[hdr], space->p[hdr + 1],
               space->p[hdr + 2], space->p[hdr + 3], grp);
    for (i = 0; i < nt; i++)
        str_printf(&s, "\tmPtr\t%s\n", labels[tracks[i]] ? labels[tracks[i]] : "0");
    str_puts(&s, "\n\t.end\n");
    if (strcmp(dir, ".") == 0)
        snprintf(rel, sizeof(rel), "sound/sa2/songs/%s.s", name);
    else
        snprintf(rel, sizeof(rel), "sound/sa2/songs/%s/%s.s", dir, name);
    i = write_file(tree, rel, s.s, s.len);
    for (k = 0; k <= len; k++)
        free(labels[k]);
    free(labels);
    free(tracks);
    free(ppos);
    free(ptgt);
    free(s.s);
    return i;
}

/* ---------- templates: text files whose numbers come from the ROM ---------- */

static long field_value(const Bytes *rom, const uint8_t *f)
{
    uint32_t off = f[0] | (f[1] << 8) | (f[2] << 16) | ((uint32_t)f[3] << 24);
    int bo = f[4], bc = f[5], fl = f[6], nb = (bo + bc + 7) / 8, i;
    uint64_t v = 0;
    long r;
    for (i = 0; i < nb && off + i < rom->n; i++)
        v |= (uint64_t)rom->p[off + i] << (8 * i);
    v = (v >> bo) & ((bc >= 64) ? ~0ULL : ((1ULL << bc) - 1));
    if (fl & 2) // pan: only meaningful with the 0x80 flag set
        v = (v & 0x80) ? (v & 0x7F) : 0;
    r = (long)v;
    if ((fl & 1) && bc < 64 && (v >> (bc - 1)) & 1)
        r = (long)v - (long)(1ULL << bc);
    return r;
}

static int write_template(const Bytes *rom, const char *data_dir, const char *tree, const char *tmpl, const char *dst, const uint8_t *fields,
                          long nfields)
{
    char path[1024];
    size_t n = 0;
    uint8_t *t;
    const char *p, *q;
    long used = 0;
    Str s = { 0 };
    int r;
    snprintf(path, sizeof(path), "%s/%s", data_dir, tmpl);
    t = read_file(path, &n);
    if (t == NULL)
        return -1;
    p = (const char *)t;
    while ((q = strstr(p, FIELD_MARK)) != NULL) {
        const uint8_t *f = fields + 8 * used;
        long v;
        str_add(&s, p, (size_t)(q - p));
        if (used >= nfields)
            break;
        v = field_value(rom, f);
        if (f[7] == 1)
            str_printf(&s, v < 0 ? "-0x%lX" : "0x%lX", v < 0 ? -v : v);
        else if (f[7] == 2)
            str_printf(&s, "0x%02lX", v);
        else
            str_printf(&s, "%ld", v);
        used++;
        p = q + strlen(FIELD_MARK);
    }
    str_puts(&s, p);
    r = (used == nfields && q == NULL) ? write_file(tree, dst, s.s, s.len) : -1;
    free(s.s);
    free(t);
    return r;
}

/* ---------- main entry ---------- */

int rx_extract(const char *rom_path, const char *data_dir, const char *tree_dir, rx_progress_fn progress, void *user, char *err, int err_len)
{
    size_t romSize = 0, manSize = 0, fieldsSize = 0;
    uint8_t *romBuf = NULL, *man = NULL, *fields = NULL;
    char path[1024], hash[41];
    Bytes rom;
    char *line, *next;
    int total = 0, done = 0, result = -1;
    long fieldPos = 0;

    romBuf = read_file(rom_path, &romSize);
    if (romBuf == NULL) {
        set_err(err, err_len, "Can't open the ROM: %s", rom_path);
        goto out;
    }
    sha1(romBuf, romSize, hash);
    if (romSize != ROM_SIZE || strcmp(hash, RX_ROM_SHA1) != 0) {
        set_err(err, err_len, "This is not a Sonic Advance 2 (USA) ROM (sha1 %s)", hash);
        goto out;
    }
    rom.p = romBuf;
    rom.n = romSize;
    snprintf(path, sizeof(path), "%s/manifest.txt", data_dir);
    man = read_file(path, &manSize);
    snprintf(path, sizeof(path), "%s/fields.bin", data_dir);
    fields = read_file(path, &fieldsSize);
    if (man == NULL || fields == NULL) {
        set_err(err, err_len, "The extractor data is missing in %s", data_dir);
        goto out;
    }
    for (line = (char *)man; *line; line++)
        if (*line == '\n')
            total++;

    for (line = (char *)man; line != NULL && *line; line = next) {
        char *tok[4096];
        int ntok = 0, r = 0;
        char *c;
        next = strchr(line, '\n');
        if (next != NULL)
            *next++ = 0;
        if (line[0] == '#' || line[0] == 0) {
            done++;
            continue;
        }
        for (c = strtok(line, " \r"); c != NULL && ntok < 4096; c = strtok(NULL, " \r"))
            tok[ntok++] = c;
        if (ntok < 2)
            continue;
        switch (tok[0][0]) {
            case 'R': { // R path space off len: bytes copied from the ROM (or from a program packed inside it)
                Bytes sp;
                long off = atol(tok[3]), n = atol(tok[4]);
                if (ntok < 5 || get_space(&rom, atol(tok[2]), &sp) != 0 || off < 0 || (size_t)(off + n) > sp.n)
                    r = -1;
                else
                    r = write_file(tree_dir, tok[1], sp.p + off, (size_t)n);
                break;
            }
            case 'Z': { // Z path len: placeholder (assets of other regions, never shown in this version)
                long n = atol(tok[2]);
                uint8_t *z = (uint8_t *)calloc((size_t)n + 1, 1);
                r = write_file(tree_dir, tok[1], z, (size_t)n);
                free(z);
                break;
            }
            case 'P': { // P path off count: palette as a JASC file
                long off = atol(tok[2]), n = atol(tok[3]), i;
                Str s = { 0 };
                str_printf(&s, "JASC-PAL\r\n0100\r\n%ld\r\n", n);
                for (i = 0; i < n; i++) {
                    unsigned c = (off >= 0) ? (rom.p[off + 2 * i] | (rom.p[off + 2 * i + 1] << 8)) : 0;
                    str_printf(&s, "%u %u %u\r\n", (c & 31) << 3, ((c >> 5) & 31) << 3, ((c >> 10) & 31) << 3);
                }
                r = write_file(tree_dir, tok[1], s.s, s.len);
                free(s.s);
                break;
            }
            case 'S': { // S ...: one song
                Bytes sp;
                if (ntok < 9 || get_space(&rom, atol(tok[3]), &sp) != 0)
                    r = -1;
                else
                    r = write_song(&sp, tree_dir, tok, ntok);
                break;
            }
            case 'T': { // T template dest nfields: text whose numbers come from the ROM
                long nf = atol(tok[3]);
                if (ntok < 4 || (size_t)(fieldPos + nf) * 8 > fieldsSize)
                    r = -1;
                else
                    r = write_template(&rom, data_dir, tree_dir, tok[1], tok[2], fields + 8 * fieldPos, nf);
                fieldPos += nf;
                break;
            }
            default:
                break;
        }
        done++;
        if (r != 0) {
            set_err(err, err_len, "Failed while writing %s", tok[1]);
            goto out;
        }
        if (progress != NULL && (done % 64 == 0 || tok[0][0] == 'T'))
            progress(done, total, tok[1], user);
    }
    if (progress != NULL)
        progress(total, total, "done", user);
    result = 0;
out:
    free_blobs();
    free(romBuf);
    free(man);
    free(fields);
    return result;
}

/* ---------- command line ---------- */

#ifdef RX_MAIN
static void cli_progress(int done, int total, const char *what, void *user)
{
    (void)user;
    printf("\r[%3d%%] %-70.70s", total ? done * 100 / total : 100, what);
    fflush(stdout);
}

int main(int argc, char **argv)
{
    char err[512] = "";
    if (argc != 4) {
        fprintf(stderr, "usage: %s <Sonic Advance 2 USA rom.gba> <extractor data folder> <source tree>\n", argv[0]);
        return 2;
    }
    if (rx_extract(argv[1], argv[2], argv[3], cli_progress, NULL, err, sizeof(err)) != 0) {
        fprintf(stderr, "\nerror: %s\n", err);
        return 1;
    }
    printf("\nAll assets extracted.\n");
    return 0;
}
#endif
