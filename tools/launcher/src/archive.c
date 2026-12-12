// Archive readers for the launcher: 7z (LZMA SDK, also inside a 7z SFX .exe) and zip (sinfl).
#include "archive.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

#include "../third/lzma/7z.h"
#include "../third/lzma/7zAlloc.h"
#include "../third/lzma/7zBuf.h"
#include "../third/lzma/7zCrc.h"

#define SINFL_IMPLEMENTATION
#include "../third/sinfl.h"

#ifdef _WIN32
#include <windows.h>
#define fseek64 _fseeki64
#define ftell64 _ftelli64
#else
#include <sys/stat.h>
#include <utime.h>
#define fseek64 fseeko
#define ftell64 ftello
#endif

/* ---------------- small file helpers ---------------- */

int ar_mkdirs(const char *path)
{
    char tmp[1024];
    size_t n = strlen(path);
    if (n >= sizeof(tmp)) return -1;
    memcpy(tmp, path, n + 1);
    for (size_t i = 1; i <= n; i++) {
        if (tmp[i] == '/' || tmp[i] == '\\' || tmp[i] == 0) {
            char c = tmp[i];
            tmp[i] = 0;
            if (!(i == 2 && tmp[1] == ':')) {
#ifdef _WIN32
                wchar_t w[1024];
                MultiByteToWideChar(CP_UTF8, 0, tmp, -1, w, 1024);
                CreateDirectoryW(w, NULL);
#else
                mkdir(tmp, 0755);
#endif
            }
            tmp[i] = c;
        }
    }
    return 0;
}

FILE *ar_fopen(const char *path, const char *mode)
{
#ifdef _WIN32
    wchar_t w[1024], m[8];
    MultiByteToWideChar(CP_UTF8, 0, path, -1, w, 1024);
    MultiByteToWideChar(CP_UTF8, 0, mode, -1, m, 8);
    return _wfopen(w, m);
#else
    return fopen(path, mode);
#endif
}

static FILE *open_out(const char *path)
{
    FILE *f = ar_fopen(path, "wb");
    if (!f) {
        char d[1024];
        snprintf(d, sizeof(d), "%s", path);
        char *s = strrchr(d, '/');
        char *b = strrchr(d, '\\');
        if (b > s) s = b;
        if (s) { *s = 0; ar_mkdirs(d); }
        f = ar_fopen(path, "wb");
    }
    return f;
}

// Writes a file only when its content changed (so make rebuilds only what changed on updates).
// Returns 1 if written, 0 if identical, -1 on error.
static int write_if_changed(const char *path, const void *data, size_t len, int only_changed)
{
    if (only_changed) {
        FILE *f = ar_fopen(path, "rb");
        if (f) {
            fseek64(f, 0, SEEK_END);
            long long sz = ftell64(f);
            int same = 0;
            if (sz == (long long)len) {
                fseek64(f, 0, SEEK_SET);
                unsigned char buf[65536];
                size_t off = 0;
                same = 1;
                while (off < len) {
                    size_t r = fread(buf, 1, sizeof(buf), f);
                    if (r == 0 || memcmp(buf, (const char *)data + off, r) != 0) { same = 0; break; }
                    off += r;
                }
            }
            fclose(f);
            if (same) return 0;
        }
    }
    FILE *f = open_out(path);
    if (!f) return -1;
    if (len && fwrite(data, 1, len, f) != len) { fclose(f); return -1; }
    fclose(f);
    return 1;
}

static void join(char *out, size_t cap, const char *dir, const char *name)
{
    size_t n = strlen(dir);
    if (n && (dir[n - 1] == '/' || dir[n - 1] == '\\'))
        snprintf(out, cap, "%s%s", dir, name);
    else
        snprintf(out, cap, "%s/%s", dir, name);
}

static int safe_name(const char *name)
{
    if (!name[0] || name[0] == '/' || name[0] == '\\' || strchr(name, ':')) return 0;
    const char *p = name;
    while (*p) {
        if (p[0] == '.' && p[1] == '.' && (p[2] == '/' || p[2] == '\\' || p[2] == 0) &&
            (p == name || p[-1] == '/' || p[-1] == '\\'))
            return 0;
        p++;
    }
    return 1;
}

/* ---------------- 7z ---------------- */

typedef struct {
    ISeekInStream vt;
    FILE *f;
    long long base;
} OffsetStream;

static SRes os_read(const ISeekInStream *pp, void *buf, size_t *size)
{
    OffsetStream *p = CONTAINER_FROM_VTBL(pp, OffsetStream, vt);
    size_t r = fread(buf, 1, *size, p->f);
    *size = r;
    return (r == 0 && ferror(p->f)) ? SZ_ERROR_READ : SZ_OK;
}

static SRes os_seek(const ISeekInStream *pp, Int64 *pos, ESzSeek origin)
{
    OffsetStream *p = CONTAINER_FROM_VTBL(pp, OffsetStream, vt);
    long long target;
    if (origin == SZ_SEEK_SET) target = p->base + *pos;
    else if (origin == SZ_SEEK_CUR) target = ftell64(p->f) + *pos;
    else { fseek64(p->f, 0, SEEK_END); target = ftell64(p->f) + *pos; }
    if (fseek64(p->f, target, SEEK_SET) != 0) return SZ_ERROR_READ;
    *pos = ftell64(p->f) - p->base;
    return SZ_OK;
}

static long long find_7z_sig(FILE *f)
{
    static const unsigned char sig[6] = { '7', 'z', 0xBC, 0xAF, 0x27, 0x1C };
    unsigned char *buf = malloc(1 << 20);
    long long found = -1;
    fseek64(f, 0, SEEK_SET);
    size_t n = fread(buf, 1, 1 << 20, f);
    for (size_t i = 0; i + 32 <= n; i++) {
        if (memcmp(buf + i, sig, 6) == 0 && buf[i + 6] == 0) { found = (long long)i; break; }
    }
    free(buf);
    return found;
}

static void utf16_to_utf8(const UInt16 *s, char *out, size_t cap)
{
    size_t o = 0;
    for (; *s && o + 4 < cap; s++) {
        unsigned c = *s;
        if (c >= 0xD800 && c < 0xDC00 && s[1] >= 0xDC00 && s[1] < 0xE000) {
            c = 0x10000 + ((c - 0xD800) << 10) + (s[1] - 0xDC00);
            s++;
        }
        if (c < 0x80) out[o++] = (char)c;
        else if (c < 0x800) { out[o++] = 0xC0 | (c >> 6); out[o++] = 0x80 | (c & 63); }
        else if (c < 0x10000) { out[o++] = 0xE0 | (c >> 12); out[o++] = 0x80 | ((c >> 6) & 63); out[o++] = 0x80 | (c & 63); }
        else { out[o++] = 0xF0 | (c >> 18); out[o++] = 0x80 | ((c >> 12) & 63); out[o++] = 0x80 | ((c >> 6) & 63); out[o++] = 0x80 | (c & 63); }
    }
    out[o] = 0;
}

int ar_extract_7z(const char *archive, const char *dest, ar_filter_fn filter, ar_progress_fn progress, void *ud,
                  char *err, int errlen)
{
    static int crc_ready = 0;
    if (!crc_ready) { CrcGenerateTable(); crc_ready = 1; }

    FILE *f = ar_fopen(archive, "rb");
    if (!f) { snprintf(err, errlen, "Can't open %s", archive); return -1; }
    long long base = find_7z_sig(f);
    if (base < 0) { fclose(f); snprintf(err, errlen, "Not a 7z archive: %s", archive); return -1; }

    OffsetStream os;
    os.vt.Read = os_read;
    os.vt.Seek = os_seek;
    os.f = f;
    os.base = base;
    fseek64(f, base, SEEK_SET);

    ISzAlloc allocImp = { SzAlloc, SzFree };
    ISzAlloc allocTempImp = { SzAllocTemp, SzFreeTemp };
    CLookToRead2 look;
    LookToRead2_CreateVTable(&look, False);
    look.buf = (Byte *)ISzAlloc_Alloc(&allocImp, 1 << 18);
    look.bufSize = 1 << 18;
    look.realStream = &os.vt;
    LookToRead2_Init(&look);

    CSzArEx db;
    SzArEx_Init(&db);
    SRes res = SzArEx_Open(&db, &look.vt, &allocImp, &allocTempImp);
    int ret = 0;
    if (res != SZ_OK) {
        snprintf(err, errlen, "7z open failed (%d)", (int)res);
        ret = -1;
    } else {
        UInt32 blockIndex = 0xFFFFFFFF;
        Byte *outBuffer = NULL;
        size_t outBufferSize = 0;
        UInt16 name16[1024];
        char name[2048], full[2048];
        unsigned long long total = 0, done = 0;
        for (UInt32 i = 0; i < db.NumFiles; i++)
            if (!SzArEx_IsDir(&db, i)) total += SzArEx_GetFileSize(&db, i);

        for (UInt32 i = 0; i < db.NumFiles && ret == 0; i++) {
            size_t len = SzArEx_GetFileNameUtf16(&db, i, NULL);
            if (len >= 1024) continue;
            SzArEx_GetFileNameUtf16(&db, i, name16);
            utf16_to_utf8(name16, name, sizeof(name));
            for (char *c = name; *c; c++) if (*c == '\\') *c = '/';
            if (!safe_name(name)) continue;
            int isDir = SzArEx_IsDir(&db, i);
            if (filter && !filter(name, isDir, ud)) {
                if (!isDir) done += SzArEx_GetFileSize(&db, i);
                continue;
            }
            join(full, sizeof(full), dest, name);
            if (isDir) { ar_mkdirs(full); continue; }
            size_t offset = 0, outSizeProcessed = 0;
            res = SzArEx_Extract(&db, &look.vt, i, &blockIndex, &outBuffer, &outBufferSize, &offset,
                                 &outSizeProcessed, &allocImp, &allocTempImp);
            if (res != SZ_OK) { snprintf(err, errlen, "7z extract failed (%d) at %s", (int)res, name); ret = -1; break; }
            if (write_if_changed(full, outBuffer + offset, outSizeProcessed, 0) < 0) {
                snprintf(err, errlen, "Can't write %s", full);
                ret = -1;
                break;
            }
            done += outSizeProcessed;
            if (progress && progress(total ? (double)done / (double)total : 1.0, name, ud)) {
                snprintf(err, errlen, "Cancelled");
                ret = -2;
            }
        }
        ISzAlloc_Free(&allocImp, outBuffer);
    }
    SzArEx_Free(&db, &allocImp);
    ISzAlloc_Free(&allocImp, look.buf);
    fclose(f);
    return ret;
}

/* ---------------- zip ---------------- */

static unsigned rd16(const unsigned char *p) { return p[0] | (p[1] << 8); }
static unsigned rd32(const unsigned char *p) { return p[0] | (p[1] << 8) | (p[2] << 16) | ((unsigned)p[3] << 24); }

int ar_extract_zip(const char *archive, const char *dest, const char *strip_prefix, int only_changed,
                   ar_filter_fn filter, ar_progress_fn progress, void *ud, int *changed_out, char *err, int errlen)
{
    FILE *f = ar_fopen(archive, "rb");
    if (!f) { snprintf(err, errlen, "Can't open %s", archive); return -1; }
    fseek64(f, 0, SEEK_END);
    long long fsz = ftell64(f);
    long long tail = fsz < 70000 ? fsz : 70000;
    unsigned char *tb = malloc((size_t)tail);
    fseek64(f, fsz - tail, SEEK_SET);
    if (fread(tb, 1, (size_t)tail, f) != (size_t)tail) { free(tb); fclose(f); snprintf(err, errlen, "zip read error"); return -1; }
    long long eocd = -1;
    for (long long i = tail - 22; i >= 0; i--)
        if (rd32(tb + i) == 0x06054b50) { eocd = i; break; }
    if (eocd < 0) { free(tb); fclose(f); snprintf(err, errlen, "Not a zip: %s", archive); return -1; }
    unsigned count = rd16(tb + eocd + 10);
    unsigned cdsize = rd32(tb + eocd + 12);
    unsigned cdoff = rd32(tb + eocd + 16);
    free(tb);

    unsigned char *cd = malloc(cdsize);
    fseek64(f, cdoff, SEEK_SET);
    if (fread(cd, 1, cdsize, f) != cdsize) { free(cd); fclose(f); snprintf(err, errlen, "zip read error"); return -1; }

    unsigned long long total = 0, done = 0;
    {
        const unsigned char *p = cd;
        for (unsigned i = 0; i < count && p + 46 <= cd + cdsize; i++) {
            total += rd32(p + 24);
            p += 46 + rd16(p + 28) + rd16(p + 30) + rd16(p + 32);
        }
    }

    int ret = 0, changed = 0;
    size_t plen = strip_prefix ? strlen(strip_prefix) : 0;
    const unsigned char *p = cd;
    char name[1024], full[2048];
    for (unsigned i = 0; i < count && ret == 0; i++) {
        if (p + 46 > cd + cdsize || rd32(p) != 0x02014b50) { snprintf(err, errlen, "zip directory corrupt"); ret = -1; break; }
        unsigned method = rd16(p + 10);
        unsigned csize = rd32(p + 20), usize = rd32(p + 24);
        unsigned nlen = rd16(p + 28), xlen = rd16(p + 30), clen = rd16(p + 32);
        unsigned loff = rd32(p + 42);
        if (nlen >= sizeof(name)) nlen = sizeof(name) - 1;
        memcpy(name, p + 46, nlen);
        name[nlen] = 0;
        p += 46 + rd16(p + 28) + xlen + clen;

        for (char *c = name; *c; c++) if (*c == '\\') *c = '/';
        const char *rel = name;
        if (plen) {
            if (strncmp(name, strip_prefix, plen) != 0) continue;
            rel = name + plen;
        }
        if (!rel[0] || !safe_name(rel)) continue;
        int isDir = rel[strlen(rel) - 1] == '/';
        if (filter && !filter(rel, isDir, ud)) { done += usize; continue; }
        join(full, sizeof(full), dest, rel);
        if (isDir) { ar_mkdirs(full); continue; }

        unsigned char lh[30];
        fseek64(f, loff, SEEK_SET);
        if (fread(lh, 1, 30, f) != 30 || rd32(lh) != 0x04034b50) { snprintf(err, errlen, "zip entry corrupt: %s", name); ret = -1; break; }
        fseek64(f, (long long)loff + 30 + rd16(lh + 26) + rd16(lh + 28), SEEK_SET);
        unsigned char *cbuf = malloc(csize ? csize : 1);
        if (csize && fread(cbuf, 1, csize, f) != csize) { free(cbuf); snprintf(err, errlen, "zip read error: %s", name); ret = -1; break; }
        unsigned char *ubuf;
        if (method == 0) {
            ubuf = cbuf;
        } else if (method == 8) {
            ubuf = malloc(usize ? usize : 1);
            int got = sinflate(ubuf, (int)usize, cbuf, (int)csize);
            free(cbuf);
            if (got != (int)usize) { free(ubuf); snprintf(err, errlen, "zip inflate failed: %s", name); ret = -1; break; }
        } else {
            free(cbuf);
            snprintf(err, errlen, "zip method %u unsupported: %s", method, name);
            ret = -1;
            break;
        }
        int w = write_if_changed(full, ubuf, usize, only_changed);
        free(ubuf);
        if (w < 0) { snprintf(err, errlen, "Can't write %s", full); ret = -1; break; }
        changed += w;
        done += usize;
        if (progress && progress(total ? (double)done / (double)total : 1.0, rel, ud)) {
            snprintf(err, errlen, "Cancelled");
            ret = -2;
        }
    }
    free(cd);
    fclose(f);
    if (changed_out) *changed_out = changed;
    return ret;
}

// Finds the common top-level folder of a zip ("repo-abc123/"), as GitHub zipballs have. Empty if none.
int ar_zip_root(const char *archive, char *out, int cap)
{
    out[0] = 0;
    FILE *f = ar_fopen(archive, "rb");
    if (!f) return -1;
    fseek64(f, 0, SEEK_END);
    long long fsz = ftell64(f);
    long long tail = fsz < 70000 ? fsz : 70000;
    unsigned char *tb = malloc((size_t)tail);
    fseek64(f, fsz - tail, SEEK_SET);
    size_t got = fread(tb, 1, (size_t)tail, f);
    long long eocd = -1;
    for (long long i = (long long)got - 22; i >= 0; i--)
        if (rd32(tb + i) == 0x06054b50) { eocd = i; break; }
    if (eocd < 0) { free(tb); fclose(f); return -1; }
    unsigned count = rd16(tb + eocd + 10), cdsize = rd32(tb + eocd + 12), cdoff = rd32(tb + eocd + 16);
    free(tb);
    unsigned char *cd = malloc(cdsize);
    fseek64(f, cdoff, SEEK_SET);
    size_t r = fread(cd, 1, cdsize, f);
    fclose(f);
    if (r != cdsize) { free(cd); return -1; }
    const unsigned char *p = cd;
    char root[512] = "";
    int ok = 1;
    for (unsigned i = 0; i < count; i++) {
        unsigned nlen = rd16(p + 28);
        char name[1024];
        if (nlen >= sizeof(name)) nlen = sizeof(name) - 1;
        memcpy(name, p + 46, nlen);
        name[nlen] = 0;
        p += 46 + rd16(p + 28) + rd16(p + 30) + rd16(p + 32);
        char *s = strchr(name, '/');
        if (!s) { ok = 0; break; }
        s[1] = 0;
        if (!root[0]) snprintf(root, sizeof(root), "%s", name);
        else if (strcmp(root, name) != 0) { ok = 0; break; }
    }
    free(cd);
    if (ok) snprintf(out, cap, "%s", root);
    return 0;
}
