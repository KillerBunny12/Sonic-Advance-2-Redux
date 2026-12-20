#ifndef GUARD_TCG_RT_H
#define GUARD_TCG_RT_H

// Tiny Chao Garden runtime.
//
// Tiny Chao Garden is a separate GBA program. Its code is translated to C (tcg_code.c) and runs on these
// helpers: the program keeps its own registers and its own GBA memory map (EWRAM, IWRAM, I/O, OAM), so
// the GBA addresses stored in its data tables stay valid. Palette and VRAM are the port's own; the I/O
// registers and OAM are converted to the port's layout once per frame.

#include <stdint.h>

#ifndef TCG_TYPES_DEFINED
#define TCG_TYPES_DEFINED
typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;
typedef int8_t s8;
typedef int16_t s16;
typedef int32_t s32;
typedef int64_t s64;
#endif

#define TCG_EWRAM_SIZE 0x40000
#define TCG_IWRAM_SIZE 0x8000

typedef struct {
    u32 addr; // GBA address, bit 0 set for THUMB code
    void (*fn)(void);
} TcgFunc;

extern u32 gTcgR[16];
#define R gTcgR

extern u8 gTcgEwram[TCG_EWRAM_SIZE];
extern u8 gTcgIwram[TCG_IWRAM_SIZE];

extern const TcgFunc gTcgFuncs[];
extern const int gTcgFuncCount;

u32 tcg_rd8_slow(u32 a);
u32 tcg_rd16_slow(u32 a);
u32 tcg_rd32_slow(u32 a);
void tcg_wr8_slow(u32 a, u32 v);
void tcg_wr16_slow(u32 a, u32 v);
void tcg_wr32_slow(u32 a, u32 v);

// EWRAM and IWRAM are by far the most used: they get an inline path
static inline u32 tcg_rd8(u32 a)
{
    if (((a >> 24) & 0xF) == 2)
        return gTcgEwram[a & (TCG_EWRAM_SIZE - 1)];
    if (((a >> 24) & 0xF) == 3)
        return gTcgIwram[a & (TCG_IWRAM_SIZE - 1)];
    return tcg_rd8_slow(a);
}

static inline u32 tcg_rd16(u32 a)
{
    a &= ~1u;
    if (((a >> 24) & 0xF) == 2) {
        const u8 *p = &gTcgEwram[a & (TCG_EWRAM_SIZE - 1)];
        return p[0] | (p[1] << 8);
    }
    if (((a >> 24) & 0xF) == 3) {
        const u8 *p = &gTcgIwram[a & (TCG_IWRAM_SIZE - 1)];
        return p[0] | (p[1] << 8);
    }
    return tcg_rd16_slow(a);
}

static inline u32 tcg_rd32(u32 a)
{
    a &= ~3u;
    if (((a >> 24) & 0xF) == 2) {
        const u8 *p = &gTcgEwram[a & (TCG_EWRAM_SIZE - 1)];
        return p[0] | (p[1] << 8) | (p[2] << 16) | ((u32)p[3] << 24);
    }
    if (((a >> 24) & 0xF) == 3) {
        const u8 *p = &gTcgIwram[a & (TCG_IWRAM_SIZE - 1)];
        return p[0] | (p[1] << 8) | (p[2] << 16) | ((u32)p[3] << 24);
    }
    return tcg_rd32_slow(a);
}

// ldr from a misaligned address rotates the word (ARM7TDMI)
static inline u32 tcg_rd32r(u32 a)
{
    u32 v = tcg_rd32(a);
    u32 r = (a & 3) * 8;
    return r ? (v >> r) | (v << (32 - r)) : v;
}

static inline void tcg_wr8(u32 a, u32 v)
{
    if (((a >> 24) & 0xF) == 2) {
        gTcgEwram[a & (TCG_EWRAM_SIZE - 1)] = (u8)v;
        return;
    }
    if (((a >> 24) & 0xF) == 3) {
        gTcgIwram[a & (TCG_IWRAM_SIZE - 1)] = (u8)v;
        return;
    }
    tcg_wr8_slow(a, v);
}

// a placed item's x in the save: one byte, 241 and up count in steps of 8 (x 241..352)
static inline void tcg_wr8_itemx(u32 a, u32 v)
{
    s32 x = (s32)(s16)v;
    if (x > 240)
        x = 241 + (x - 241) / 8;
    if (x > 254)
        x = 254;
    tcg_wr8(a, (u32)x);
}

// where the duck floats to: the big pond's middle, or the small pond's (x 264..343, y 216..239)
static inline u32 tcg_duck_home_x(u32 task)
{
    return (s16)tcg_rd16(task + 34) >= 248 ? 304 : 64;
}

static inline u32 tcg_duck_home_y(u32 task)
{
    return (s16)tcg_rd16(task + 34) >= 248 ? 228 : 159;
}

static inline u32 tcg_rd8_itemx(u32 a)
{
    u32 b = tcg_rd8(a);
    if (b > 240 && b < 255)
        b = 241 + (b - 241) * 8 + 4;
    return b;
}

static inline void tcg_wr16(u32 a, u32 v)
{
    a &= ~1u;
    if (((a >> 24) & 0xF) == 2) {
        u8 *p = &gTcgEwram[a & (TCG_EWRAM_SIZE - 1)];
        p[0] = (u8)v;
        p[1] = (u8)(v >> 8);
        return;
    }
    if (((a >> 24) & 0xF) == 3) {
        u8 *p = &gTcgIwram[a & (TCG_IWRAM_SIZE - 1)];
        p[0] = (u8)v;
        p[1] = (u8)(v >> 8);
        return;
    }
    tcg_wr16_slow(a, v);
}

static inline void tcg_wr32(u32 a, u32 v)
{
    a &= ~3u;
    if (((a >> 24) & 0xF) == 2) {
        u8 *p = &gTcgEwram[a & (TCG_EWRAM_SIZE - 1)];
        p[0] = (u8)v;
        p[1] = (u8)(v >> 8);
        p[2] = (u8)(v >> 16);
        p[3] = (u8)(v >> 24);
        return;
    }
    if (((a >> 24) & 0xF) == 3) {
        u8 *p = &gTcgIwram[a & (TCG_IWRAM_SIZE - 1)];
        p[0] = (u8)v;
        p[1] = (u8)(v >> 8);
        p[2] = (u8)(v >> 16);
        p[3] = (u8)(v >> 24);
        return;
    }
    tcg_wr32_slow(a, v);
}

void tcg_call(u32 addr);

// A jump to an address that is no function entry is a return to a caller further up (code that used lr as a
// scratch register returns through a saved copy). Calls return until the one waiting for that address.
extern u32 gTcgUnwind;
#define TCG_RETURNED(next)                                     \
    do {                                                       \
        if (gTcgUnwind) {                                      \
            if (((gTcgUnwind ^ (next)) & ~1u) == 0)            \
                gTcgUnwind = 0;                                \
            else                                               \
                return;                                        \
        }                                                      \
    } while (0) // call the function at a GBA address (bit 0: THUMB)
#define tcg_jump tcg_call  // a tail jump returns to the same caller
void tcg_swi(int num);
void tcg_poll(void); // a backward branch: long waits for an interrupt get one
#define POLL() tcg_poll()
u32 tcg_cpsr(u32 n, u32 z, u32 c, u32 v);

static inline u32 thumb_shift_lsl(u32 v, u32 s, u32 *c)
{
    if (s == 0)
        return v;
    if (s < 32) {
        *c = (v >> (32 - s)) & 1;
        return v << s;
    }
    *c = (s == 32) ? (v & 1) : 0;
    return 0;
}

static inline u32 thumb_shift_lsr(u32 v, u32 s, u32 *c)
{
    if (s == 0)
        return v;
    if (s < 32) {
        *c = (v >> (s - 1)) & 1;
        return v >> s;
    }
    *c = (s == 32) ? (v >> 31) : 0;
    return 0;
}

static inline u32 thumb_shift_asr(u32 v, u32 s, u32 *c)
{
    if (s == 0)
        return v;
    if (s < 32) {
        *c = (v >> (s - 1)) & 1;
        return (u32)((s32)v >> s);
    }
    *c = v >> 31;
    return (u32)((s32)v >> 31);
}

static inline u32 thumb_shift_ror(u32 v, u32 s, u32 *c)
{
    if (s == 0)
        return v;
    s &= 31;
    if (s == 0) {
        *c = v >> 31;
        return v;
    }
    *c = (v >> (s - 1)) & 1;
    return (v >> s) | (v << (32 - s));
}

// ARM register-specified shifts: the carry goes to *sc (left alone for a zero amount)
static inline u32 arm_shift_reg_lsl(u32 v, u32 s, u32 *sc, u32 c)
{
    *sc = c;
    return thumb_shift_lsl(v, s, sc);
}
static inline u32 arm_shift_reg_lsr(u32 v, u32 s, u32 *sc, u32 c)
{
    *sc = c;
    return thumb_shift_lsr(v, s, sc);
}
static inline u32 arm_shift_reg_asr(u32 v, u32 s, u32 *sc, u32 c)
{
    *sc = c;
    return thumb_shift_asr(v, s, sc);
}
static inline u32 arm_shift_reg_ror(u32 v, u32 s, u32 *sc, u32 c)
{
    *sc = c;
    return thumb_shift_ror(v, s, sc);
}

// Port side
void Tcg_Run(u32 score, u32 language, u32 seed); // returns when the player leaves the garden
u32 Tcg_ExitScore(void);                         // rings left after the visit

#endif // GUARD_TCG_RT_H
