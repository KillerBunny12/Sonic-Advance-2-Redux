// Tiny Chao Garden runtime: memory map, BIOS calls, interrupts and the hand-off to the port each frame.
#include <math.h>
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "global.h"
#include "core.h"
#include "lib/agb_flash/flash_internal.h"
#define TCG_TYPES_DEFINED
#include "platform/tcg_rt.h"

extern void VBlankIntrWait(void);
extern void Platform_StoreSaveFile(void);

// the program itself, as SA2 carries it (extracted from the ROM with the other assets)
#define TCG_IMAGE_SIZE 0x2EB6C // chao_garden/data/rom_data.bin
#ifdef TCG_LAB
extern const u8 sTcgImage[TCG_IMAGE_SIZE]; // the test program embeds it itself
#else
static const u8 sTcgImage[] = INCBIN_U8("chao_garden/data/rom_data.bin");
#endif

u32 gTcgR[16];
u8 gTcgEwram[TCG_EWRAM_SIZE];
u8 gTcgIwram[TCG_IWRAM_SIZE];

static u8 sIo[0x400];  // the program's I/O registers, GBA layout
static u8 sOam[0x400]; // the program's OAM, GBA layout

static jmp_buf sExit;
static u32 sPolls;
static u8 sSaveDirty;

#define IO16(off) (*(u16 *)&sIo[(off)])
#define IO32(off) (*(u32 *)&sIo[(off)])

// ---------------------------------------------------------------- code copied to IWRAM

// IntrMain and the sound mixer are copied from EWRAM into IWRAM and called there
static struct {
    u32 dst, src, len;
} sCodeCopies[16];
static int sCodeCopyCount;

static void NoteCopy(u32 src, u32 dst, u32 bytes)
{
    if ((src >> 24) == 2 && (dst >> 24) == 3 && src < 0x02012510 && sCodeCopyCount < 16) {
        sCodeCopies[sCodeCopyCount].dst = dst;
        sCodeCopies[sCodeCopyCount].src = src;
        sCodeCopies[sCodeCopyCount].len = bytes;
        sCodeCopyCount++;
    }
}

static u32 CodeAddress(u32 a, u32 thumb)
{
    int k;
    if ((a >> 24) == 3) {
        u32 m = 0x03000000 | (a & (TCG_IWRAM_SIZE - 1));
        for (k = 0; k < sCodeCopyCount; k++)
            if (m >= sCodeCopies[k].dst && m < sCodeCopies[k].dst + sCodeCopies[k].len)
                return sCodeCopies[k].src + (m - sCodeCopies[k].dst);
        {
            // copied some other way (a loop onto the stack, like the flash helpers): find the translated function
            // whose first bytes are the same
            const u8 *p = &gTcgIwram[m & (TCG_IWRAM_SIZE - 1)];
            u32 room = TCG_IWRAM_SIZE - (m & (TCG_IWRAM_SIZE - 1));
            u32 n, best = 0;
            for (n = 4; n <= 32 && n <= room; n += 4) {
                int i, hits = 0;
                u32 one = 0;
                for (i = 0; i < gTcgFuncCount; i++) {
                    u32 e = gTcgFuncs[i].addr;
                    u32 off = (e & ~1u) - 0x02000000;
                    if ((e & 1) != thumb || off + n > TCG_IMAGE_SIZE)
                        continue;
                    if (memcmp(&sTcgImage[off], p, n) == 0) {
                        hits++;
                        one = e & ~1u;
                    }
                }
                if (hits == 0)
                    break;
                best = one;
                if (hits == 1)
                    break;
            }
            if (best) // not remembered: the same stack space holds different helpers over time
                return best;
        }
    }
    return a;
}

static void Fail(const char *what, u32 a)
{
    fprintf(stderr, "[tcg] %s %08X (lr %08X)\n", what, a, gTcgR[14]);
    longjmp(sExit, 2);
}

u32 gTcgUnwind;

#define TCG_RET_TOKEN 0xFFFFFFE1u // see tcg_dec.h

void tcg_call(u32 addr)
{
    if ((addr | 1) == TCG_RET_TOKEN) { // translated code returning to decompiled code through a saved copy of lr
        gTcgUnwind = TCG_RET_TOKEN;
        return;
    }
    u32 a = CodeAddress(addr & ~1u, addr & 1) | (addr & 1);
    int lo = 0, hi = gTcgFuncCount - 1;
    while (lo <= hi) {
        int mid = (lo + hi) / 2;
        u32 m = gTcgFuncs[mid].addr;
        if (m == a) {
            gTcgFuncs[mid].fn();
            return;
        }
        if (m < a)
            lo = mid + 1;
        else
            hi = mid - 1;
    }
    if ((a >> 24) == 2 && (a & ~1u) < 0x02012510) {
        gTcgUnwind = a | 1; // never 0, even for an ARM address
        return;
    }
    Fail("no translated function at", addr);
}

u32 tcg_cpsr(u32 n, u32 z, u32 c, u32 v) { return (n << 31) | (z << 30) | (c << 29) | (v << 28) | 0x1F; }

// ---------------------------------------------------------------- flash (sectors 10-15 of SA2's 64KB chip)

static u8 sFlashState, sFlashCmd, sFlashId;

static u32 FlashRead(u32 a)
{
    a &= 0xFFFF;
    if (sFlashId)
        return a == 0 ? 0xC2 : a == 1 ? 0x1C : 0xFF; // Macronix MX29L512
    return FLASH_BASE[a];
}

static void FlashWrite(u32 a, u8 v)
{
    a &= 0xFFFF;
    if (sFlashCmd == 0xA0) { // program one byte
        FLASH_BASE[a] &= v;
        sFlashCmd = 0;
        sSaveDirty = 1;
        return;
    }
    switch (sFlashState) {
        case 0:
            if (a == 0x5555 && v == 0xAA)
                sFlashState = 1;
            else if (v == 0xF0)
                sFlashId = 0;
            break;
        case 1:
            sFlashState = (a == 0x2AAA && v == 0x55) ? 2 : 0;
            break;
        case 2:
            sFlashState = 0;
            if (sFlashCmd == 0x80 && v == 0x30) { // sector erase
                memset(&FLASH_BASE[a & 0xF000], 0xFF, 0x1000);
                sFlashCmd = 0;
                sSaveDirty = 1;
            } else if (sFlashCmd == 0x80 && v == 0x10 && a == 0x5555) {
                // chip erase: the garden only ever erases its own sectors, never SA2's
                sFlashCmd = 0;
            } else if (v == 0x90) {
                sFlashId = 1;
            } else if (v == 0xF0) {
                sFlashId = 0;
            } else {
                sFlashCmd = v;
            }
            break;
    }
}

// ---------------------------------------------------------------- I/O

static u32 sVcount;

static u32 IoRead16(u32 off)
{
    switch (off) {
        case 0x004: { // DISPSTAT
            u32 v = IO16(0x004) & 0xFFF8;
            if (sVcount >= 160 && sVcount < 227)
                v |= 1;
            if (sVcount == (u32)(IO16(0x004) >> 8))
                v |= 4;
            return v | ((sVcount & 1) << 1);
        }
        case 0x006: // VCOUNT: moves on every read so waiting loops finish
            sVcount = (sVcount + 1) % 228;
            return sVcount;
        case 0x100:
        case 0x104:
        case 0x108:
        case 0x10C: // timer counters
            IO16(off) += 0x31;
            return IO16(off);
        case 0x130:
            return REG_KEYINPUT;
        case 0x206:
            return 0;
    }
    return IO16(off);
}

static void RunDma(int ch);
static void BuildTerrain(void);
static void PsgWrite8(u32 off, u32 v);
static void StartFifo(int ch);

static void IoWrite16(u32 off, u32 v)
{
    if (off >= 0x60 && off < 0xA0) {
        IO16(off) = (u16)v;
        PsgWrite8(off, v & 0xFF);
        PsgWrite8(off + 1, v >> 8);
        return;
    }
    switch (off) {
        case 0x202: // IF: writing 1 acknowledges
            IO16(0x202) &= ~v;
            return;
        case 0x0BA:
        case 0x0C6:
        case 0x0D2:
        case 0x0DE: {
            int ch = (off - 0x0BA) / 12;
            u32 was = IO16(off);
            IO16(off) = (u16)v;
            if ((v & 0x8000) && !(was & 0x8000) && ((v >> 12) & 3) == 0)
                RunDma(ch);
            if ((v & 0x8000) && !(was & 0x8000) && ((v >> 12) & 3) == 3 && (ch == 1 || ch == 2))
                StartFifo(ch);
            return;
        }
    }
    IO16(off) = (u16)v;
}

// ---------------------------------------------------------------- sound
// The garden's m4a mixer writes 8-bit samples that DMA 1 and 2 feed to the sound FIFOs at the
// sample rate. Each frame takes the samples the hardware would have played and queues them.

extern void Platform_QueueAudio(const s16 *data, uint32_t bytesCount);
#if PORT_HAS_OPTIONS
extern int Port_VolumeQ8(void);
#endif

static u32 sFifoPos[2]; // next byte to play, FIFO A and FIFO B
static int sFifoOn[2];

static void StartFifo(int ch)
{
    u32 base = 0xB0 + ch * 12;
    int fifo = (IO32(base + 4) & 0xFF) == 0xA4;
    sFifoPos[fifo] = IO32(base);
    sFifoOn[fifo] = 1;
}

#define TCG_OUT_RATE 48000
#define TCG_OUT_PER_FRAME (TCG_OUT_RATE / 60)


// The GB sound channels (two squares, wave, noise), driven by the garden's writes to their registers
// and rendered at the output rate. m4a plays instruments and many sound effects on them.

static struct {
    int on, dac, vol, vol0, envDir, envPer, envTimer, len, lenOn, freq, duty;
    u32 pos; // phase, 16.16 of one waveform period (wave: of the whole sample table)
    int swPer, swDir, swShift, swTimer;
    u16 lfsr;
    int width7, ratio, shift;
    u32 noiseAcc;
} sCh[4];
static u8 sWave[2][16];
static int sWaveDim, sWaveBank, sWaveVolCode, sWaveForce75, sPsgOn = 1;
static u32 sSeqAcc;
static int sSeqStep;

static void PsgTrigger(int c)
{
    sCh[c].on = sCh[c].dac;
    if (sCh[c].len == 0)
        sCh[c].len = c == 2 ? 256 : 64;
    sCh[c].vol = sCh[c].vol0;
    sCh[c].envTimer = sCh[c].envPer;
    sCh[c].pos = 0;
    if (c == 0)
        sCh[0].swTimer = sCh[0].swPer ? sCh[0].swPer : 8;
    if (c == 3)
        sCh[3].lfsr = 0x7FFF;
}

static void PsgEnvelope(int c, u32 v)
{
    sCh[c].vol0 = v >> 4;
    sCh[c].envDir = (v >> 3) & 1;
    sCh[c].envPer = v & 7;
    sCh[c].dac = (v & 0xF8) != 0;
    if (!sCh[c].dac)
        sCh[c].on = 0;
}

static void PsgWrite8(u32 off, u32 v)
{
    v &= 0xFF;
    if (off >= 0x90 && off < 0xA0) { // the CPU reaches the bank that isn't playing
        sWave[sWaveBank ^ 1][off - 0x90] = (u8)v;
        return;
    }
    switch (off) {
        case 0x60:
            sCh[0].swPer = (v >> 4) & 7;
            sCh[0].swDir = (v >> 3) & 1;
            sCh[0].swShift = v & 7;
            break;
        case 0x62:
        case 0x68:
            sCh[off == 0x62 ? 0 : 1].duty = v >> 6;
            sCh[off == 0x62 ? 0 : 1].len = 64 - (v & 63);
            break;
        case 0x63:
        case 0x69:
            PsgEnvelope(off == 0x63 ? 0 : 1, v);
            break;
        case 0x64:
        case 0x6C:
        case 0x74:
            sCh[off == 0x64 ? 0 : off == 0x6C ? 1 : 2].freq = (sCh[off == 0x64 ? 0 : off == 0x6C ? 1 : 2].freq & 0x700) | v;
            break;
        case 0x65:
        case 0x6D:
        case 0x75:
        case 0x7D: {
            int c = off == 0x65 ? 0 : off == 0x6D ? 1 : off == 0x75 ? 2 : 3;
            if (c != 3)
                sCh[c].freq = (sCh[c].freq & 0xFF) | ((v & 7) << 8);
            sCh[c].lenOn = (v >> 6) & 1;
            if (v & 0x80)
                PsgTrigger(c);
            break;
        }
        case 0x70:
            sWaveDim = (v >> 5) & 1;
            sWaveBank = (v >> 6) & 1;
            sCh[2].dac = (v >> 7) & 1;
            if (!sCh[2].dac)
                sCh[2].on = 0;
            break;
        case 0x72:
            sCh[2].len = 256 - v;
            break;
        case 0x73:
            sWaveVolCode = (v >> 5) & 3;
            sWaveForce75 = v >> 7;
            break;
        case 0x78:
            sCh[3].len = 64 - (v & 63);
            break;
        case 0x79:
            PsgEnvelope(3, v);
            break;
        case 0x7C:
            sCh[3].ratio = v & 7;
            sCh[3].width7 = (v >> 3) & 1;
            sCh[3].shift = v >> 4;
            break;
        case 0x84:
            sPsgOn = (v >> 7) & 1;
            if (!sPsgOn) {
                int c;
                for (c = 0; c < 4; c++)
                    sCh[c].on = 0;
            }
            break;
    }
}

// one 512 Hz step of the frame sequencer: lengths, sweep, envelopes
static void PsgSequencer(void)
{
    int c;
    if ((sSeqStep & 1) == 0)
        for (c = 0; c < 4; c++)
            if (sCh[c].lenOn && sCh[c].len > 0 && --sCh[c].len == 0)
                sCh[c].on = 0;
    if ((sSeqStep & 3) == 2 && sCh[0].swPer && --sCh[0].swTimer <= 0) {
        int nf;
        sCh[0].swTimer = sCh[0].swPer;
        nf = sCh[0].freq + (sCh[0].swDir ? -(sCh[0].freq >> sCh[0].swShift) : (sCh[0].freq >> sCh[0].swShift));
        if (nf > 2047)
            sCh[0].on = 0;
        else if (sCh[0].swShift && nf >= 0)
            sCh[0].freq = nf;
    }
    if ((sSeqStep & 7) == 7)
        for (c = 0; c < 4; c++)
            if (c != 2 && sCh[c].envPer && --sCh[c].envTimer <= 0) {
                sCh[c].envTimer = sCh[c].envPer;
                if (sCh[c].envDir && sCh[c].vol < 15)
                    sCh[c].vol++;
                else if (!sCh[c].envDir && sCh[c].vol > 0)
                    sCh[c].vol--;
            }
    sSeqStep = (sSeqStep + 1) & 7;
}

// this sample of each channel, -15..15
static void PsgSample(int out[4])
{
    static const u8 sDuty[4] = { 1, 2, 4, 6 }; // high steps out of 8
    int c;
    for (c = 0; c < 4; c++)
        out[c] = 0;
    for (c = 0; c < 2; c++)
        if (sCh[c].on) {
            u32 hz = 131072 / (2048 - (sCh[c].freq & 0x7FF));
            out[c] = ((sCh[c].pos >> 13) & 7) < sDuty[sCh[c].duty] ? sCh[c].vol : -sCh[c].vol;
            sCh[c].pos += (u32)((u64)hz * 65536 / TCG_OUT_RATE);
        }
    if (sCh[2].on) {
        static const u8 sShift[4] = { 8, 0, 1, 2 };
        u32 steps = sWaveDim ? 64 : 32;
        u32 hz = 2097152 / (2048 - (sCh[2].freq & 0x7FF)); // samples per second
        u32 i = (sCh[2].pos >> 16) % steps;
        int bank = sWaveDim ? (int)(i >> 5) ^ sWaveBank : sWaveBank;
        int n = (sWave[bank][(i & 31) >> 1] >> ((i & 1) ? 0 : 4)) & 15;
        int v = (n - 8) * 2;
        out[2] = sWaveForce75 ? v * 3 / 4 : (sShift[sWaveVolCode] == 8 ? 0 : v >> sShift[sWaveVolCode]);
        sCh[2].pos += (u32)((u64)hz * 65536 / TCG_OUT_RATE);
    }
    if (sCh[3].on) {
        u32 hz = (sCh[3].ratio ? 524288 / sCh[3].ratio : 1048576) >> (sCh[3].shift + 1);
        sCh[3].noiseAcc += hz;
        while (sCh[3].noiseAcc >= TCG_OUT_RATE) {
            u16 bit = (sCh[3].lfsr ^ (sCh[3].lfsr >> 1)) & 1;
            sCh[3].noiseAcc -= TCG_OUT_RATE;
            sCh[3].lfsr = (u16)((sCh[3].lfsr >> 1) | (bit << 14));
            if (sCh[3].width7)
                sCh[3].lfsr = (u16)((sCh[3].lfsr & ~0x40) | (bit << 6));
        }
        out[3] = (sCh[3].lfsr & 1) ? -sCh[3].vol : sCh[3].vol;
    }
}

// left and right for one output frame, in the DMA channels' units (a full-volume 8-bit sample)
static void PsgRender(s32 *left, s32 *right, int count)
{
    u16 cntl = IO16(0x80), cnth = IO16(0x82);
    static const int sRatio[4] = { 1, 2, 4, 4 }; // 25%, 50%, 100%
    int k, c, ratio = sRatio[cnth & 3];
    for (k = 0; k < count; k++) {
        int out[4];
        s32 l = 0, r = 0;
        sSeqAcc += 512;
        while (sSeqAcc >= TCG_OUT_RATE) {
            sSeqAcc -= TCG_OUT_RATE;
            PsgSequencer();
        }
        PsgSample(out);
        if (!sPsgOn) {
            left[k] = right[k] = 0;
            continue;
        }
        for (c = 0; c < 4; c++) {
            if ((cntl >> (12 + c)) & 1)
                l += out[c];
            if ((cntl >> (8 + c)) & 1)
                r += out[c];
        }
        // on the GBA a channel at full volume with both master levels up spans a quarter of what a
        // full DMA sample does (+-0x80 against +-0x200)
        left[k] = l * (1 + ((cntl >> 4) & 7)) * ratio / 15;
        right[k] = r * (1 + (cntl & 7)) * ratio / 15;
    }
}

static u32 sFrame;
static void PlaySound(void)
{
    static s16 sOut[TCG_OUT_PER_FRAME * 2];
    static s32 sPsg[2][TCG_OUT_PER_FRAME];
    u32 info = tcg_rd32(0x03007FF0);
    s32 n = 0;
    int k, side, haveDma;
    u32 buf[2] = { 0, 0 };
    u16 cnth = IO16(0x82);

    PsgRender(sPsg[0], sPsg[1], TCG_OUT_PER_FRAME);
    // The garden's m4a uses 4 of the 12 sample channels its mixer has, so sound effects took notes away
    // from the music. Let it use all of them.
    if ((info >> 24) == 3 && tcg_rd32(info) - 0x68736D53u <= 1 && tcg_rd8(info + 6) < 12)
        tcg_wr8(info + 6, 12);
    if ((info >> 24) == 3 && tcg_rd32(info) - 0x68736D53u <= 1)
        n = (s32)tcg_rd32(info + 0x10); // samples per frame
    haveDma = n > 0 && n <= 2048 && (sFifoOn[0] || sFifoOn[1]);
    if (haveDma) {
        // The buffer holds one segment per frame of the DMA period; the counter says which one the
        // FIFOs played during the frame that just ended (it counts down before the next VBlank).
        s32 period = tcg_rd8(info + 0x0B), counter = tcg_rd8(info + 0x04), seg = period - counter;
        if (seg < 0 || seg >= period)
            seg = 0;
        buf[0] = info + 0x350 + (u32)(seg * n); // FIFO A (DMA 1)
        buf[1] = buf[0] + 0x630;                // FIFO B (DMA 2)
    }
    for (side = 0; side < 2; side++) { // left, right
        s16 *o = sOut + side;
        // SOUNDCNT_H: FIFO A to the right (bit 8) or left (bit 9), FIFO B bits 12 and 13; bits 2 and 3 full volume
        int use[2], full[2];
        use[0] = (cnth >> (side ? 8 : 9)) & 1;
        use[1] = (cnth >> (side ? 12 : 13)) & 1;
        full[0] = (cnth >> 2) & 1;
        full[1] = (cnth >> 3) & 1;
        for (k = 0; k < TCG_OUT_PER_FRAME; k++) {
            s32 v = sPsg[side][k];
            int q;
            if (haveDma) {
                u32 pos = (u32)k * (u32)n * 256 / TCG_OUT_PER_FRAME;
                u32 i = pos >> 8, f = pos & 255, j = i + 1 < (u32)n ? i + 1 : i;
                for (q = 0; q < 2; q++)
                    if (use[q]) {
                        s32 d = ((s8)tcg_rd8(buf[q] + i) * (s32)(256 - f) + (s8)tcg_rd8(buf[q] + j) * (s32)f) >> 8;
                        v += full[q] ? d : d / 2;
                    }
            }
            v *= 80; // a little under the GBA's full level, closer to the main game's volume
#if PORT_HAS_OPTIONS
            v = v * Port_VolumeQ8() >> 8;
#endif
            if (v > 32767)
                v = 32767;
            if (v < -32768)
                v = -32768;
            o[k * 2] = (s16)v;
        }
    }
    Platform_QueueAudio(sOut, sizeof(sOut));
}

static void RunDma(int ch)
{
    u32 base = 0xB0 + ch * 12;
    u32 src = IO32(base), dst = IO32(base + 4);
    u32 cnt = IO16(base + 8), ctl = IO16(base + 10);
    int word = (ctl >> 10) & 1, step = word ? 4 : 2;
    int dstc = (ctl >> 5) & 3, srcc = (ctl >> 7) & 3;
    u32 k;

    if (cnt == 0)
        cnt = ch == 3 ? 0x10000 : 0x4000;
    for (k = 0; k < cnt; k++) {
        if (word)
            tcg_wr32(dst, tcg_rd32(src));
        else
            tcg_wr16(dst, tcg_rd16(src));
        if (srcc == 0)
            src += step;
        else if (srcc == 1)
            src -= step;
        if (dstc == 0 || dstc == 3)
            dst += step;
        else if (dstc == 1)
            dst -= step;
    }
    if (!(ctl & 0x0200) || ((ctl >> 12) & 3) == 0)
        IO16(base + 10) = (u16)(ctl & ~0x8000);
}

// ---------------------------------------------------------------- slow memory paths

static u32 VramOff(u32 a)
{
    u32 off = a & 0x1FFFF;
    if (off >= 0x18000)
        off -= 0x8000;
    return off;
}

static u32 sRomReads;

static u32 RomRead8(u32 a)
{
    static const char sGameCode[4] = { 'A', '2', 'N', 'E' }; // Sonic Advance 2 (USA)
    if ((a & 0x01FFFFFF) == 0xB2)
        return 0x96; // the fixed header byte: a cartridge is there
    if ((a & 0x01FFFFFF) >= 0xAC && (a & 0x01FFFFFF) < 0xB0)
        return (u8)sGameCode[(a & 0x01FFFFFF) - 0xAC];
    if (sRomReads++ < 16)
        fprintf(stderr, "[tcg] cartridge read %08X\n", a);
    return 0;
}

u32 tcg_rd8_slow(u32 a)
{
    a &= 0x0FFFFFFF; // the bus ignores the top address bits
    switch (a >> 24) {
        case 4:
            return (a & 0x3FF) < 0x400 ? (IoRead16(a & 0x3FE) >> ((a & 1) * 8)) & 0xFF : 0;
        case 5:
            return ((u8 *)PLTT)[a & 0x3FF];
        case 6:
            return VRAM[VramOff(a)];
        case 7:
            return sOam[a & 0x3FF];
        case 8:
        case 9:
        case 10:
        case 11:
        case 12:
        case 13:
            return RomRead8(a);
        case 14:
        case 15:
            return FlashRead(a);
    }
    return 0;
}

u32 tcg_rd16_slow(u32 a)
{
    a &= 0x0FFFFFFF; // the bus ignores the top address bits
    switch (a >> 24) {
        case 4:
            return IoRead16(a & 0x3FE);
        case 5:
            return *(u16 *)&((u8 *)PLTT)[a & 0x3FE];
        case 6:
            return *(u16 *)&VRAM[VramOff(a & ~1u)];
        case 7:
            return *(u16 *)&sOam[a & 0x3FE];
    }
    return tcg_rd8_slow(a) | (tcg_rd8_slow(a + 1) << 8);
}

u32 tcg_rd32_slow(u32 a)
{
    a &= 0x0FFFFFFF; // the bus ignores the top address bits
    if ((a >> 24) == 4)
        return IoRead16(a & 0x3FC) | (IoRead16((a & 0x3FC) + 2) << 16);
    return tcg_rd16_slow(a) | (tcg_rd16_slow(a + 2) << 16);
}

static u8 sGamePal[256]; // BG colours the game has loaded, even into banks no map uses yet (the speech bubble's)

void tcg_wr16_slow(u32 a, u32 v)
{
    a &= 0x0FFFFFFF; // the bus ignores the top address bits
    switch (a >> 24) {
        case 4:
            IoWrite16(a & 0x3FE, v & 0xFFFF);
            return;
        case 5:
            *(u16 *)&((u8 *)PLTT)[a & 0x3FE] = (u16)v;
            if ((a & 0x3FE) < 0x200 && (v & 0x7FFF))
                sGamePal[(a & 0x1FE) >> 1] = 1;
            return;
        case 6:
            *(u16 *)&VRAM[VramOff(a & ~1u)] = (u16)v;
            return;
        case 7:
            *(u16 *)&sOam[a & 0x3FE] = (u16)v;
            return;
        case 14:
        case 15:
            FlashWrite(a, (u8)v);
            return;
    }
}

void tcg_wr8_slow(u32 a, u32 v)
{
    a &= 0x0FFFFFFF; // the bus ignores the top address bits
    switch (a >> 24) {
        case 4: {
            u32 off = a & 0x3FF;
            if (off == 0x202 || off == 0x203) { // IF
                IO16(0x202) &= ~((v & 0xFF) << ((off & 1) * 8));
                return;
            }
            sIo[off] = (u8)v;
            if (off >= 0x60 && off < 0xA0)
                PsgWrite8(off, v);
            if (off == 0x0BB || off == 0x0C7 || off == 0x0D3 || off == 0x0DF) {
                u32 h = off & ~1u;
                u32 ctl = IO16(h);
                IO16(h) = (u16)(ctl & 0x7FFF);
                IoWrite16(h, ctl);
            }
            return;
        }
        case 5: // 8-bit palette / BG VRAM writes store the byte in both halves
            *(u16 *)&((u8 *)PLTT)[a & 0x3FE] = (u16)((v & 0xFF) * 0x101);
            if ((a & 0x3FE) < 0x200 && (v & 0xFF))
                sGamePal[(a & 0x1FE) >> 1] = 1;
            return;
        case 6:
            if (VramOff(a) < 0x10000)
                *(u16 *)&VRAM[VramOff(a & ~1u)] = (u16)((v & 0xFF) * 0x101);
            return;
        case 7:
            return; // ignored by the hardware
        case 14:
        case 15:
            FlashWrite(a, (u8)v);
            return;
    }
}

void tcg_wr32_slow(u32 a, u32 v)
{
    a &= 0x0FFFFFFF; // the bus ignores the top address bits
    tcg_wr16_slow(a, v & 0xFFFF);
    tcg_wr16_slow(a + 2, v >> 16);
}

// ---------------------------------------------------------------- BIOS

static void Lz77(u32 src, u32 dst, int vram)
{
    u32 hdr = tcg_rd32(src);
    u32 size = hdr >> 8, done = 0;
    u8 buf[2] = { 0, 0 };
    src += 4;
#define PUT(b)                                                                                                                             \
    do {                                                                                                                                   \
        if (vram) {                                                                                                                        \
            buf[done & 1] = (u8)(b);                                                                                                       \
            if (done & 1)                                                                                                                  \
                tcg_wr16(dst + done - 1, buf[0] | (buf[1] << 8));                                                                         \
        } else {                                                                                                                           \
            tcg_wr8(dst + done, (b));                                                                                                      \
        }                                                                                                                                  \
        done++;                                                                                                                            \
    } while (0)
    while (done < size) {
        u32 flags = tcg_rd8(src++);
        int b;
        for (b = 0; b < 8 && done < size; b++, flags <<= 1) {
            if (flags & 0x80) {
                u32 x = (tcg_rd8(src) << 8) | tcg_rd8(src + 1);
                u32 len = (x >> 12) + 3, disp = (x & 0xFFF) + 1, n;
                src += 2;
                for (n = 0; n < len && done < size; n++) {
                    u32 from = dst + done - disp;
                    u32 c = vram ? ((from >= dst + (done & ~1u)) ? buf[from & 1] : tcg_rd8(from)) : tcg_rd8(from);
                    PUT(c);
                }
            } else {
                PUT(tcg_rd8(src++));
            }
        }
    }
#undef PUT
}

static void CpuSetSwi(u32 src, u32 dst, u32 ctl, int fast)
{
    u32 n = ctl & 0x1FFFFF, k;
    int fill = (ctl >> 24) & 1;
    int word = fast || ((ctl >> 26) & 1);
    if (fast)
        n = (n + 7) & ~7u;
    src &= word ? ~3u : ~1u; // the BIOS ignores the low address bits
    dst &= word ? ~3u : ~1u;
    NoteCopy(src, dst, n * (word ? 4 : 2));
    for (k = 0; k < n; k++) {
        if (word)
            tcg_wr32(dst + k * 4, tcg_rd32(src + (fill ? 0 : k * 4)));
        else
            tcg_wr16(dst + k * 2, tcg_rd16(src + (fill ? 0 : k * 2)));
    }
}

static void TcgFrame(void);

void tcg_swi(int num)
{
    switch (num) {
        case 0x00: // SoftReset: the player left the garden
            longjmp(sExit, 1);
        case 0x01: // RegisterRamReset (just before leaving)
            return;
        case 0x05: // VBlankIntrWait
            TcgFrame();
            return;
        case 0x06: { // Div
            s32 a = (s32)gTcgR[0], b = (s32)gTcgR[1];
            if (b == 0)
                b = 1;
            gTcgR[0] = (u32)(a / b);
            gTcgR[1] = (u32)(a % b);
            gTcgR[3] = (u32)((a / b) < 0 ? -(a / b) : (a / b));
            return;
        }
        case 0x08: // Sqrt
            gTcgR[0] = (u32)sqrt((double)gTcgR[0]);
            return;
        case 0x0A: { // ArcTan2(x, y)
            double ang = atan2((double)(s16)gTcgR[1], (double)(s16)gTcgR[0]);
            if (ang < 0)
                ang += 2 * M_PI;
            gTcgR[0] = (u32)(ang / (2 * M_PI) * 65536.0) & 0xFFFF;
            return;
        }
        case 0x0B:
            CpuSetSwi(gTcgR[0], gTcgR[1], gTcgR[2], 0);
            return;
        case 0x0C:
            CpuSetSwi(gTcgR[0], gTcgR[1], gTcgR[2], 1);
            return;
        case 0x0F: { // ObjAffineSet(src, dst, count, stride)
            u32 src = gTcgR[0], dst = gTcgR[1], n = gTcgR[2], st = gTcgR[3], k;
            for (k = 0; k < n; k++, src += 8) {
                s32 sx = (s16)tcg_rd16(src), sy = (s16)tcg_rd16(src + 2);
                double th = (tcg_rd16(src + 4) >> 8) * (2 * M_PI / 256.0);
                s32 c = (s32)lround(cos(th) * 16384.0), s = (s32)lround(sin(th) * 16384.0);
                tcg_wr16(dst, (u16)((c * sx) >> 14));
                tcg_wr16(dst + st, (u16)((-s * sx) >> 14));
                tcg_wr16(dst + st * 2, (u16)((s * sy) >> 14));
                tcg_wr16(dst + st * 3, (u16)((c * sy) >> 14));
                dst += st * 4;
            }
            return;
        }
        case 0x11:
            Lz77(gTcgR[0], gTcgR[1], 0);
            return;
        case 0x12:
            Lz77(gTcgR[0], gTcgR[1], 1);
            return;
    }
    Fail("unhandled BIOS call", (u32)num);
}

// ---------------------------------------------------------------- interrupts and frames

static void Interrupt(u32 flag)
{
    u32 save[16];
    IO16(0x202) |= (u16)flag;
    if (!(IO16(0x208) & 1) || !(IO16(0x200) & flag))
        return;
    memcpy(save, gTcgR, sizeof(save));
    gTcgR[13] = 0x03007FA0; // the IRQ stack
    gTcgR[14] = 0xFFFFFFF0; // returns to the "BIOS"
    tcg_call(0x0200005C);   // IntrMain (ARM)
    memcpy(gTcgR, save, sizeof(save));
}

// I/O and OAM of the program -> the port's registers (different layout in widescreen builds)
// ---------------------------------------------------------------- wide screen
// The garden is a 240x160 program. On the wide screen its other screens sit in the middle and their
// bottom background continues past the edges as a mirror image. The garden itself keeps its field's
// top-left corner (the GBA screen edges) and grows right and down: the field continues as a mirror
// image, the status panel moves to the right edge at full height, and the cursor and the chao may use
// all of it (their limits are raised in the translated code, see emit.py).

extern int (*gPortTcgBgPix)(unsigned layer, int x, int y);
extern u8 gPortWideScreen;

#define TCG_OX       ((DISPLAY_WIDTH - 240) / 2)
#define TCG_OY       ((DISPLAY_HEIGHT - 160) / 2)
#define PANEL_LX     174 // the panel's left edge in the garden's own picture
#define PANEL_W      (240 - PANEL_LX)
#define PANEL_SX     (DISPLAY_WIDTH - PANEL_W)
#define PANEL_DX     (PANEL_SX - PANEL_LX)
#define PANEL_DY     TCG_OY

static int sGardenLayout;
static int sBottomBg;
// Other screens: the margins repeat a patch of the bottom background that repeats itself (a plaid, a
// pattern), so menus and text drawn on that background are not copied; mirroring is the fallback.
static int sPatchP; // size of that patch (0: none)
static u8 sPatch[32][32];
static u32 sPatchKey;
static u8 sRowOnField[3][160]; // BG0..BG2 rows with something left of the panel: a box over the field
// The chao's speech bubble can't follow it past the GBA screen's width: there it is moved over, so its
// tail points at the chao again.
static int sBubShift, sBubX0, sBubX1, sBubY0, sBubY1;
static void FindSpeechBubble(void);
// A box centred on the GBA screen (the pause menu) is moved to the middle of the wide play area, with the
// sprites on it.
static int sBoxShift, sBoxX0, sBoxX1, sBoxY0, sBoxY1, sBoxPrio;
static void FindCenteredBox(int right, int centre);

// The minigames: a play area on the left and a score panel on the right (x sPanelLX..239). The panel goes
// to the screen's right edge at full height (extended with its own checker strip) and the play area is
// centred in the rest, its background continued: the memory game's grid of cells, the ring game's tall
// picture (more of it above and below, repeated sideways).
static int sPanelLayout, sPanelLX, sBandY0, sTallBg3, sTallH;
#define MG_PANEL_W  (240 - sPanelLX)
#define MG_PANEL_SX (DISPLAY_WIDTH - MG_PANEL_W)
#define MG_PANEL_DX (MG_PANEL_SX - sPanelLX)
#define MG_FIELD_OX (sTallBg3 ? MG_PANEL_SX - sPanelLX : (MG_PANEL_SX - sPanelLX) / 2)
// The ring game's picture has a house cut off by the panel at its right edge, so it stays against the panel
// and grows to the left only, out of a strip with no houses or rainbow in it (sky, stars, grass, bushes),
// mirrored back and forth; under the picture there is plain grass.
// Its height: what lies below it in video memory is left over from the screen before (the memory game's)
#define RING_PIC_H   320
#define RING_STRIP_X 72
#define RING_STRIP_W 48
#define RING_GRASS_X 32 // a 16x16 patch of plain grass at the bottom of the picture
#define RING_GRASS_Y 296
// A house stands at the field's left edge, against the invisible wall Cream stops at. Its colours go in
// palette entries that neither the picture nor the other backgrounds use.
#include "tcg_house.h"
// The clouds are sprites that only drift across the GBA's field. They are drawn into the picture instead,
// so they pass behind the house, and a second set fills the sky over the grown part (turned round and
// higher up, over the roofs).
#define CLOUD_TILE 60
#define CLOUD_PAL  1
#define CLOUD_DY   (-48)
#define MAX_CLOUDS 8
static s16 sCloudX[MAX_CLOUDS], sCloudY[MAX_CLOUDS], sCloudOX[MAX_CLOUDS];
static int sCloudCount;
static u16 sCloudPal[15];
static u8 sHouseSlot[HOUSE_COLORS + 15];
static u8 sHouseTaken[256]; // entries the game itself rewrites every frame
static int sHouseOn;
static u8 sVanillaFrame;
// The picture's sky continued by mirroring cuts its stars in half where the copies meet. There, the sky is
// its plain colour for the row instead, with whole stars, copied from the picture, scattered over it.
#define STAR_MAX   16
#define STAR_SZ    12
#define STAR_CELLW 40
#define STAR_CELLH 36
static u8 sSkyColor[512], sSkyRow[512];
static u8 sStarPix[STAR_MAX][STAR_SZ][STAR_SZ], sStarW[STAR_MAX], sStarH[STAR_MAX];
static int sStarCount, sStarsReady, sTallFrames;
// The memory game: the chao walks in and out through the ring of cells just outside the GBA's field
// (6x5 cells of 32 pixels). Those cells are green, and the chao goes behind them.
#define CELL_SZ   32
#define FIELD_COLS 6
#define FIELD_ROWS 5
static const u16 sCellBlue[3] = { 0x7E8D, 0x7F35, 0x7FDD }; // the cells' three blues
static const u16 sCellMint[3] = { 0x32C8, 0x5794, 0x77FD };
static u8 sCellSlot[3];
static int sCellOn;
// The garden screen's added scenery and flowers (see tcg_house.h), in palette entries nothing else uses, or
// in the nearest colours there are when no entries are free
static u8 sGardenSlot[GARDEN_ADD_COLORS];
static int sGardenOn;
static u8 sFlowerLayer[GARDEN_ADD_H][GARDEN_ADD_W];
static u8 sFlowerPose[GARDEN_FLOWERS];
static u16 sFlowerTick;
static u16 sVanillaTick;

// The grown field: the scenery is mirrored at the right and bottom edges, but the grass checkerboard is
// drawn on (a mirrored checkerboard would show doubled cells along the seam), and the pond is left out
// on the right side, where a mirrored half pond would look wrong.
#define FIELD_W 176 // BG3's picture is 22 tiles wide; the panel covers its last 2 pixels
#define GRASS_X 56  // a 16x16 patch of plain grass, on the checkerboard's own grid
#define GRASS_Y 16
static u8 sField[160][FIELD_W];
static u8 sPond[160][FIELD_W];
static u8 sGrass0, sGrass1;

// What each pixel of the original field is, for building the part to its right
enum { KIND_GRASS, KIND_POND, KIND_DIRT, KIND_DECOR };
static u8 sKind[160][FIELD_W];
static u8 sDecor[160][FIELD_W]; // 1 + which bush or tree clump, 0 for none
#define MAX_DECOR 48
static int sDecorCount;
static s16 sDecorShift[MAX_DECOR + 1]; // how far right its copy moves
// The dirt patch ran off the GBA screen's right edge. Past it, each row where the patch reached the edge
// gets the patch's own left edge for that row, turned round (DIRT_W pixels from its first dirt pixel),
// narrowing over the last rows into a rounded corner with the patch's border colour along the bottom.
#define DIRT_W 24
static u8 sDirtW[160];  // width of the closing piece in this row (0: the patch doesn't reach the edge)
static s16 sDirtL[160]; // the patch's left edge in this row
static u8 sDirtEdge;    // its border colour

static int Reflect(int v, int n)
{
    int p = 2 * n;
    v %= p;
    if (v < 0)
        v += p;
    return v < n ? v : p - 1 - v;
}

// palette index of a background pixel at a point of the garden's own 240x160 picture, -1 if clear
static int BgSample(unsigned bg, int px, int py);

static int BgPixel(unsigned bg, int lx, int ly)
{
    return BgSample(bg, lx + (IO16(0x10 + bg * 4) & 0x1FF), ly + (IO16(0x12 + bg * 4) & 0x1FF));
}

// palette index at a point of a background's whole map, -1 if clear
static int BgSample(unsigned bg, int px, int py)
{
    const u8 *vram = (const u8 *)VRAM;
    u16 cnt = IO16(0x08 + bg * 2);
    int size = cnt >> 14, w = (size & 1) ? 512 : 256, h = (size & 2) ? 512 : 256;
    int tx, ty, fx, fy;
    u32 blk;
    px &= w - 1;
    py &= h - 1;
    tx = px >> 3;
    ty = py >> 3;
    fx = px & 7;
    fy = py & 7;
    blk = (tx >> 5) + (ty >> 5) * (w == 512 ? 2 : 1);
    u32 mo = ((cnt >> 8) & 31) * 0x800 + blk * 0x800 + ((ty & 31) * 32 + (tx & 31)) * 2;
    u16 e;
    u32 to;

    if (mo + 1 >= 0x10000)
        return -1;
    e = *(const u16 *)&vram[mo];
    if (e & 0x400)
        fx = 7 - fx;
    if (e & 0x800)
        fy = 7 - fy;
    if (cnt & 0x80) {
        to = ((cnt >> 2) & 3) * 0x4000 + (e & 0x3FF) * 64 + fy * 8 + fx;
        if (to >= 0x10000)
            return -1;
        return vram[to] ? vram[to] : -1;
    }
    to = ((cnt >> 2) & 3) * 0x4000 + (e & 0x3FF) * 32 + fy * 4 + (fx >> 1);
    if (to >= 0x10000)
        return -1;
    {
        int v = (fx & 1) ? vram[to] >> 4 : vram[to] & 15;
        return v ? (e >> 12) * 16 + v : -1;
    }
}

static int TcgBgPix(unsigned layer, int x, int y)
{
    int lx, ly;
    if (sGardenLayout) {
        if (layer == 3) { // field
            int fy, v, k;
            if (x >= PANEL_SX)
                return -1;
            if (sGardenOn && x >= GARDEN_ADD_X && x < GARDEN_ADD_X + GARDEN_ADD_W && y >= GARDEN_ADD_Y && y < GARDEN_ADD_Y + GARDEN_ADD_H) {
                int c = sFlowerLayer[y - GARDEN_ADD_Y][x - GARDEN_ADD_X];
                if (!c)
                    c = sGardenAddPix[y - GARDEN_ADD_Y][x - GARDEN_ADD_X];
                if (c)
                    return sGardenSlot[c - 1];
            }
            if (x < FIELD_W && y < 160)
                return BgPixel(3, x, y);
            fy = Reflect(y, 160);
            if (x < FIELD_W) { // below the original field: the pond carries on down
                v = sField[fy][x];
            } else {
                v = -1;
                if (y < 160 && x < FIELD_W + sDirtW[y]) {
                    int d = x - FIELD_W, src = sDirtL[y] + sDirtW[y] - 1 - d;
                    if (y + 1 < 160 && x >= FIELD_W + sDirtW[y + 1] && sKind[y][src] == KIND_DIRT)
                        v = sDirtEdge; // the bottom of the corner
                    else if (src >= 0 && sKind[y][src] == KIND_DIRT)
                        v = sField[y][src];
                }
                for (k = 0; v < 0 && k <= sDecorCount; k++) { // k == 0: the clumps that stay put
                    int sx = x - (k ? sDecorShift[k] : 0), fx, c;
                    if (k && !sDecorShift[k])
                        continue;
                    if (sx < FIELD_W)
                        continue;
                    fx = Reflect(sx, FIELD_W);
                    c = sDecor[fy][fx];
                    if (c && (k ? c == k : !sDecorShift[c]))
                        v = sField[fy][fx];
                }
                if (v < 0)
                    v = sGrass0;
            }
            if (v == sGrass0 || v == sGrass1)
                v = sField[GRASS_Y + ((y - GRASS_Y) & 15)][GRASS_X + ((x - GRASS_X) & 15)];
            return v ? v : -1;
        }
        ly = y - PANEL_DY;
        if (layer == 2) { // status panel, extended with its own blank rows
            if (x < PANEL_SX)
                return -1;
            if (ly < 0 || ly >= 160)
                ly = ((ly % 4) + 4) % 4;
            return BgPixel(2, x - PANEL_DX, ly);
        }
        // boxes over the field stay where they are, text on the panel moves with it
        if (x >= PANEL_SX && ly >= 0 && ly < 160 && !sRowOnField[layer & 1][ly]) {
            int v = BgPixel(layer, x - PANEL_DX, ly);
            if (v > 0)
                return v;
        }
        if (sBubShift && y >= sBubY0 && y <= sBubY1) {
            int sx = x - sBubShift;
            return (sx >= sBubX0 && sx <= sBubX1 && sRowOnField[layer & 1][y]) ? BgPixel(layer, sx, y) : -1;
        }
        if (sBoxShift && y >= sBoxY0 && y <= sBoxY1) {
            int sx = x - sBoxShift;
            return (sx >= sBoxX0 && sx <= sBoxX1 && sRowOnField[layer & 1][y]) ? BgPixel(layer, sx, y) : -1;
        }
        if (x < 240 && y < 160 && sRowOnField[layer & 1][y])
            return BgPixel(layer, x, y);
        return -1;
    }
    if (sPanelLayout) {
        ly = y - TCG_OY;
        if (layer == 3) {
            if (x >= MG_PANEL_SX)
                return -1;
            lx = x - MG_FIELD_OX;
            if (sTallBg3) {
                int row = ly + (IO16(0x1E) & 0x1FF), col = lx;
                if (sHouseOn) {
                    int hx = col + (IO16(0x1C) & 0x1FF) + HOUSE_W + 3, hy = row - (sTallH - HOUSE_H);
                    int vx = hx - VANILLA_X, vy = hy - VANILLA_Y;
                    if (vx >= 0 && vx < VANILLA_W && vy >= 0 && vy < VANILLA_H && sVanillaPix[sVanillaFrame][vy][vx])
                        return sHouseSlot[sVanillaPix[sVanillaFrame][vy][vx] - 1];
                    if (hx >= 0 && hx < HOUSE_W && hy >= 0 && hy < HOUSE_H && sHousePix[hy][hx])
                        return sHouseSlot[sHousePix[hy][hx] - 1];
                }
                if (sHouseOn) {
                    int c;
                    for (c = 0; c < sCloudCount * 2; c++) {
                        int cx = c & 1 ? 31 - (x - sCloudX[c >> 1]) : x - sCloudOX[c >> 1];
                        int cy = y - sCloudY[c >> 1] - (c & 1 ? CLOUD_DY : 0);
                        if (cx >= 0 && cx < 32 && cy >= 0 && cy < 32) {
                            const u8 *t = (const u8 *)VRAM + 0x10000 + (CLOUD_TILE + (cy >> 3) * 4 + (cx >> 3)) * 32;
                            int v = t[(cy & 7) * 4 + ((cx & 7) >> 1)];
                            v = (cx & 1) ? v >> 4 : v & 15;
                            if (v)
                                return sHouseSlot[HOUSE_COLORS + v - 1];
                        }
                    }
                }
                if ((row < 0 || col < 0) && sStarsReady && row < sTallH) {
                    int mrow = row < 0 ? -1 - row : row;
                    if (sSkyRow[mrow]) {
                        int cx = col >= 0 ? col / STAR_CELLW : -1 - (-1 - col) / STAR_CELLW;
                        int cy = row >= 0 ? row / STAR_CELLH : -1 - (-1 - row) / STAR_CELLH;
                        u32 h = (u32)(cx * 73856093) ^ (u32)(cy * 19349663);
                        h ^= h >> 13;
                        h *= 0x5BD1E995u;
                        if (sStarCount && h % 10 < 6) {
                            int st = (h >> 4) % sStarCount;
                            int sx = col - cx * STAR_CELLW - 2 - (int)((h >> 8) % (STAR_CELLW - STAR_SZ - 4));
                            int sy = row - cy * STAR_CELLH - 2 - (int)((h >> 16) % (STAR_CELLH - STAR_SZ - 4));
                            if (sx >= 0 && sx < sStarW[st] && sy >= 0 && sy < sStarH[st] && sStarPix[st][sy][sx])
                                return sStarPix[st][sy][sx];
                        }
                        return sSkyColor[mrow] ? sSkyColor[mrow] : -1;
                    }
                }
                if (row >= sTallH) // below the picture: grass
                    return BgSample(3, RING_GRASS_X + ((lx - RING_GRASS_X) & 15), RING_GRASS_Y + ((row - RING_GRASS_Y) & 15));
                if (row < 0)
                    row = -1 - row; // above it: its top, mirrored (night sky)
                if (col < 0 && col >= -12)
                    col = -1 - col; // the bush the GBA screen cut off at the picture's edge, completed
                else if (col < 0)
                    col = RING_STRIP_X + Reflect(-13 - col, RING_STRIP_W);
                else if (col >= sPanelLX)
                    col = sPanelLX - 1;
                return BgSample(3, col + (IO16(0x1C) & 0x1FF), row);
            }
            if (sCellOn && lx >= -CELL_SZ && lx < (FIELD_COLS + 1) * CELL_SZ && ly >= -CELL_SZ && ly < (FIELD_ROWS + 1) * CELL_SZ
                && (lx < 0 || lx >= FIELD_COLS * CELL_SZ) != (ly < 0 || ly >= FIELD_ROWS * CELL_SZ)) {
                int v = BgPixel(3, ((lx % 32) + 32) % 32, ((ly % 32) + 32) % 32), k;
                for (k = 0; v > 0 && k < 3; k++)
                    if ((((const u16 *)PLTT)[v] & 0x7FFF) == sCellBlue[k])
                        return sCellSlot[k];
                return v;
            }
            if (lx >= 0 && lx < sPanelLX && ly >= 0 && ly < 160)
                return BgPixel(3, lx, ly);
            return BgPixel(3, ((lx % 32) + 32) % 32, ((ly % 32) + 32) % 32); // the grid's outer cells
        }
        if (layer == 2 && x >= MG_PANEL_SX) {
            int py = ly;
            if (py < 0 || py >= 160)
                py = sBandY0 + (((py - sBandY0) % 16) + 16) % 16;
            return BgPixel(2, x - MG_PANEL_DX, py);
        }
        if (ly < 0 || ly >= 160)
            return -1;
        if (x >= MG_PANEL_SX && !sRowOnField[layer][ly]) { // text written on the panel
            int v = BgPixel(layer, x - MG_PANEL_DX, ly);
            if (v > 0)
                return v;
        }
        lx = x - MG_FIELD_OX;
        if (sBoxShift && layer < 2 && ly >= sBoxY0 && ly <= sBoxY1) {
            lx -= sBoxShift;
            return (lx >= sBoxX0 && lx <= sBoxX1 && sRowOnField[layer][ly]) ? BgPixel(layer, lx, ly) : -1;
        }
        if (lx >= 0 && lx < (sRowOnField[layer][ly] ? 240 : sPanelLX))
            return BgPixel(layer, lx, ly);
        return -1;
    }
    lx = x - TCG_OX;
    ly = y - TCG_OY;
    if ((int)layer == sBottomBg && (lx < 0 || lx >= 240 || ly < 0 || ly >= 160)) {
        if (sPatchP) {
            int v = sPatch[((ly % sPatchP) + sPatchP) % sPatchP][((lx % sPatchP) + sPatchP) % sPatchP];
            return v ? v : -1;
        }
        return BgPixel(layer, Reflect(lx, 240), Reflect(ly, 160));
    }
    if ((int)layer == sBottomBg)
        return BgPixel(layer, lx, ly);
    if (lx < 0 || lx >= 240 || ly < 0 || ly >= 160)
        return -1;
    return BgPixel(layer, lx, ly);
}

static int FindFreeSlots(u8 *slot, int count, int rows, int skipLoaded)
{
    static u8 used[256];
    int x, y, b, n = 0;
    memset(used, 0, sizeof(used));
    used[0] = 1;
    for (y = 0; y < rows; y++)
        for (x = 0; x < 256; x++) {
            int v = BgSample(3, x, y);
            if (v > 0)
                used[v] = 1;
        }
    for (b = 0; b < 3; b++) { // 16-colour backgrounds: every palette bank their maps name
        const u8 *vram = (const u8 *)VRAM;
        u16 cnt = IO16(0x08 + b * 2);
        u32 base = ((cnt >> 8) & 31) * 0x800, size = 0x800u << ((cnt >> 14) == 3 ? 2 : (cnt >> 14) ? 1 : 0);
        if (!((IO16(0x00) >> (8 + b)) & 1))
            continue;
        if (cnt & 0x80)
            return 0;
        for (x = 0; x < (int)size && base + x + 1 < 0x10000; x += 2)
            memset(&used[(*(const u16 *)&vram[base + x] >> 12) * 16], 1, 16);
    }
    for (x = 255; x > 0 && n < count; x--)
        if (!used[x] && !sHouseTaken[x] && !(skipLoaded && sGamePal[x]))
            slot[n++] = (u8)x;
    return n == count;
}

static void FindSkyAndStars(void)
{
    static u8 seen[512][256];
    int x, y, n, sx = IO16(0x1C) & 0x1FF;
    if (sTallH > 512)
        return;
    for (y = 0; y < sTallH; y++) { // the row's main colour, and whether it is plain sky (three fifths of it)
        int count[256] = { 0 }, best = 0;
        for (x = 0; x < sPanelLX; x++) {
            int v = BgSample(3, x + sx, y);
            count[v < 0 ? 0 : v]++;
        }
        for (n = 1; n < 256; n++)
            if (count[n] > count[best])
                best = n;
        sSkyColor[y] = (u8)best;
        sSkyRow[y] = best && count[best] * 5 >= sPanelLX * 3;
    }
    memset(seen, 0, sizeof(seen));
    sStarCount = 0;
    for (y = 0; y < sTallH && sStarCount < STAR_MAX; y++)
        for (x = 0; x < sPanelLX && sStarCount < STAR_MAX; x++) {
            static s16 stack[STAR_SZ * STAR_SZ * 4][2];
            int sp = 0, x0 = x, x1 = x, y0 = y, y1 = y, ok = 1, i, j, v = BgSample(3, x + sx, y);
            if (!sSkyRow[y] || seen[y][x] || v < 0 || v == sSkyColor[y])
                continue;
            stack[sp][0] = (s16)x, stack[sp++][1] = (s16)y; // the star: everything off the sky colour touching it
            seen[y][x] = 1;
            while (sp > 0) {
                int px = stack[--sp][0], py = stack[sp][1], dx, dy;
                if (px < x0) x0 = px;
                if (px > x1) x1 = px;
                if (py < y0) y0 = py;
                if (py > y1) y1 = py;
                for (dy = -1; dy <= 1; dy++)
                    for (dx = -1; dx <= 1; dx++) {
                        int qx = px + dx, qy = py + dy, qv;
                        if (qx < 0 || qx >= sPanelLX || qy < 0 || qy >= sTallH || seen[qy][qx])
                            continue;
                        qv = BgSample(3, qx + sx, qy);
                        if (qv < 0 || qv == sSkyColor[qy])
                            continue;
                        if (!sSkyRow[qy] || sp >= (int)(sizeof(stack) / sizeof(stack[0]))) {
                            ok = 0;
                            continue;
                        }
                        seen[qy][qx] = 1;
                        stack[sp][0] = (s16)qx, stack[sp++][1] = (s16)qy;
                    }
            }
            if (!ok || x1 - x0 >= STAR_SZ || y1 - y0 >= STAR_SZ || x1 - x0 < 2 || y1 - y0 < 2 || x0 == 0 || x1 == sPanelLX - 1)
                continue;
            sStarW[sStarCount] = (u8)(x1 - x0 + 1);
            sStarH[sStarCount] = (u8)(y1 - y0 + 1);
            for (j = 0; j < STAR_SZ; j++)
                for (i = 0; i < STAR_SZ; i++) {
                    int qv = (j <= y1 - y0 && i <= x1 - x0) ? BgSample(3, x0 + i + sx, y0 + j) : -1;
                    sStarPix[sStarCount][j][i] = (qv > 0 && qv != sSkyColor[y0 + j]) ? (u8)qv : 0;
                }
            sStarCount++;
        }
    sStarsReady = 1;
}

static void HouseFindSlots(void)
{
    sHouseOn = FindFreeSlots(sHouseSlot, HOUSE_COLORS + 15, sTallH, 0);
}

static void GardenPlaceFlower(int f, int pose, u8 draw)
{
    int i;
    for (i = sFlowers[f][3 + pose]; i < sFlowers[f][4 + pose]; i++) {
        int x = sFlowers[f][0] + sFlowerPix[i][0] - GARDEN_ADD_X, y = sFlowers[f][1] + sFlowerPix[i][1] - GARDEN_ADD_Y;
        if (x >= 0 && x < GARDEN_ADD_W && y >= 0 && y < GARDEN_ADD_H)
            sFlowerLayer[y][x] = draw ? (u8)sFlowerPix[i][2] : 0;
    }
}

static void GardenUpdate(void)
{
    static const u8 sSway[4] = { 0, 1, 0, 2 }; // upright, left, upright, right
    const u16 *pal = (const u16 *)PLTT;
    int k, f, step;
    for (k = 0; sGardenOn && k < GARDEN_ADD_COLORS; k++)
        if (pal[sGardenSlot[k]] != sGardenAddPal[k] && sGardenOn == 1) {
            sHouseTaken[sGardenSlot[k]] = 1;
            sGardenOn = 0;
        }
    if (!sGardenOn) {
        if (FindFreeSlots(sGardenSlot, GARDEN_ADD_COLORS, 256, 1))
            sGardenOn = 1;
        else {
            for (k = 0; k < GARDEN_ADD_COLORS; k++) { // the nearest colour already there
                int r = sGardenAddPal[k] & 31, g = (sGardenAddPal[k] >> 5) & 31, b = (sGardenAddPal[k] >> 10) & 31, i, best = 1, bd = 1 << 30;
                for (i = 1; i < 256; i++) {
                    int dr = (pal[i] & 31) - r, dg = ((pal[i] >> 5) & 31) - g, db = ((pal[i] >> 10) & 31) - b, d = dr * dr + dg * dg + db * db;
                    if (d < bd) {
                        bd = d;
                        best = i;
                    }
                }
                sGardenSlot[k] = (u8)best;
            }
            sGardenOn = 2;
        }
        memset(sFlowerPose, 0xFF, sizeof(sFlowerPose));
        memset(sFlowerLayer, 0, sizeof(sFlowerLayer));
    }
    if (sGardenOn == 1)
        for (k = 0; k < GARDEN_ADD_COLORS; k++)
            ((u16 *)PLTT)[sGardenSlot[k]] = sGardenAddPal[k];
    step = ++sFlowerTick / 15;
    for (f = 0; f < GARDEN_FLOWERS; f++) {
        int pose = sSway[(step - sFlowers[f][2]) & 3];
        if (pose == sFlowerPose[f])
            continue;
        if (sFlowerPose[f] != 0xFF)
            GardenPlaceFlower(f, sFlowerPose[f], 0);
        GardenPlaceFlower(f, pose, 1);
        sFlowerPose[f] = (u8)pose;
    }
}

static void ChooseLayout(void)
{
    int k, best = -1, bestPrio = -1;
    u16 disp = IO16(0x00);
    // the garden screen: field on BG3 (256 colours), panel on BG2 scrolled to the right side
    sGardenLayout = (disp & 0x0C00) == 0x0C00 && (IO16(0x0E) & 0x80) && IO16(0x18) == (u16)(-171);
    for (k = 0; k < 4; k++) {
        int prio = IO16(0x08 + k * 2) & 3;
        if ((disp >> (8 + k)) & 1)
            if (prio > bestPrio || (prio == bestPrio && k > best)) {
                best = k;
                bestPrio = prio;
            }
    }
    sBottomBg = best;
    if (best >= 0) {
        // find the repeating patch again when the bottom background changes (checked every half second)
        u32 key = IO16(0x08 + best * 2) ^ (IO32(0x10 + best * 4) << 3) ^ ((u32)best << 30) ^ ((sFrame / 30) << 20);
        if (key != sPatchKey) {
            // the pattern the screen's border strips repeat (menus and text sit further in), by majority vote
            static const int sSizes[3] = { 8, 16, 32 };
            static u8 sVote[32][32][4], sVoteN[32][32][4];
            int si, bestRatio = 0;
            static u8 sBestPatch[32][32];
            sPatchKey = key;
            sPatchP = 0;
            for (si = 0; si < 3; si++) {
                int P = sSizes[si], xx, yy, u, v, agree = 0, total = 0;
                memset(sVoteN, 0, sizeof(sVoteN));
                for (yy = 0; yy < 160; yy++)
                    for (xx = 0; xx < 240; xx++) {
                        int c, k;
                        if (yy >= P && yy < 160 - P && xx >= P && xx < 240 - P)
                            continue; // only the border strips
                        c = BgPixel(best, xx, yy);
                        if (c < 0)
                            c = 0;
                        u = xx % P;
                        v = yy % P;
                        for (k = 0; k < 4; k++)
                            if (sVoteN[v][u][k] && sVote[v][u][k] == c) {
                                if (sVoteN[v][u][k] < 255)
                                    sVoteN[v][u][k]++;
                                break;
                            }
                        if (k == 4)
                            for (k = 0; k < 4; k++)
                                if (!sVoteN[v][u][k]) {
                                    sVote[v][u][k] = (u8)c;
                                    sVoteN[v][u][k] = 1;
                                    break;
                                }
                    }
                for (v = 0; v < P; v++)
                    for (u = 0; u < P; u++) {
                        int k, bestK = 0;
                        for (k = 1; k < 4; k++)
                            if (sVoteN[v][u][k] > sVoteN[v][u][bestK])
                                bestK = k;
                        sPatch[v][u] = sVote[v][u][bestK];
                        agree += sVoteN[v][u][bestK];
                        for (k = 0; k < 4; k++)
                            total += sVoteN[v][u][k];
                    }
                // the size the border agrees with best (menus can cover part of it), if it is a clear pattern
                if (total && agree * 100 / total > bestRatio && agree * 100 / total >= 65) {
                    bestRatio = agree * 100 / total;
                    sPatchP = P;
                    memcpy(sBestPatch, sPatch, sizeof(sPatch));
                }
            }
            if (sPatchP)
                memcpy(sPatch, sBestPatch, sizeof(sPatch));
        }
    }
    sPanelLayout = 0;
    sTallBg3 = 0;
    sBoxShift = 0;
    if (!sGardenLayout && (disp & 0x0C00) == 0x0C00) {
        // a panel on BG2 at the right, nothing of BG2 in the middle
        int x, y, lx = -1;
        for (x = 160; x < 236 && lx < 0; x += 8)
            if (BgPixel(2, x + 4, 60) > 0 && BgPixel(2, x + 4, 100) > 0)
                lx = x;
        if (lx > 0 && BgPixel(2, 96, 60) < 0 && BgPixel(2, 96, 100) < 0) {
            int r;
            sPanelLayout = 1;
            sPanelLX = lx;
            // a 16-row checker strip in the panel, for its extra height
            sBandY0 = 0;
            for (r = 0; r <= 144; r += 8) {
                int ok = 1, yy;
                for (yy = r; yy < r + 16 && ok; yy++) {
                    int a = BgPixel(2, lx + 8, yy), b = BgPixel(2, lx + 16, yy);
                    if (a <= 0 || b <= 0 || a == b || BgPixel(2, lx + 24, yy) != a)
                        ok = 0;
                }
                if (ok) {
                    sBandY0 = r;
                    break;
                }
            }
            sTallBg3 = (IO16(0x0E) >> 14) == 2; // a 256x512 picture, scrolled up and down
            if (sTallBg3) {
                sTallH = RING_PIC_H;
                for (k = 0; sHouseOn && k < HOUSE_COLORS + 15; k++)
                    if (((u16 *)PLTT)[sHouseSlot[k]] != (k < HOUSE_COLORS ? sHousePal[k] : sCloudPal[k - HOUSE_COLORS])) {
                        sHouseTaken[sHouseSlot[k]] = 1;
                        sHouseOn = 0;
                    }
                if (!sHouseOn)
                    HouseFindSlots();
                if (++sTallFrames == 2 || sTallFrames == 30) // once the picture is in, and again to be sure
                    FindSkyAndStars();
                k = ++sVanillaTick % 200; // a blink every few seconds
                sVanillaFrame = (k >= 189 && k < 195) ? 2 : (k >= 186 && k < 198) ? 1 : 0;
                for (k = 0; k < 15; k++)
                    sCloudPal[k] = ((const u16 *)PLTT)[0x100 + CLOUD_PAL * 16 + 1 + k];
                if (sHouseOn)
                    for (k = 0; k < HOUSE_COLORS + 15; k++)
                        ((u16 *)PLTT)[sHouseSlot[k]] = k < HOUSE_COLORS ? sHousePal[k] : sCloudPal[k - HOUSE_COLORS];
            }
            for (r = 0; r < 3; r++)
                for (y = 0; y < 160; y++) {
                    sRowOnField[r][y] = 0;
                    if (r < 2 && ((disp >> (8 + r)) & 1))
                        for (x = 0; x < lx; x += 2)
                            if (BgPixel(r, x, y) > 0) {
                                sRowOnField[r][y] = 1;
                                break;
                            }
                }
            FindCenteredBox(lx, MG_PANEL_SX / 2 - MG_FIELD_OX);
        }
    }
    if (!sTallBg3)
        sHouseOn = sStarsReady = sTallFrames = 0;
    if (sGardenLayout)
        GardenUpdate();
    else
        sGardenOn = 0;
    if (sPanelLayout && !sTallBg3) {
        for (k = 0; sCellOn && k < 3; k++)
            if (((u16 *)PLTT)[sCellSlot[k]] != sCellMint[k]) {
                sHouseTaken[sCellSlot[k]] = 1;
                sCellOn = 0;
            }
        if (!sCellOn)
            sCellOn = FindFreeSlots(sCellSlot, 3, 256, 0);
        for (k = 0; sCellOn && k < 3; k++)
            ((u16 *)PLTT)[sCellSlot[k]] = sCellMint[k];
    } else
        sCellOn = 0;
    if (sGardenLayout) {
        int l, y, x;
        static u8 sWater[160][FIELD_W];
        const u16 *pal = (const u16 *)PLTT;
        for (y = 0; y < 160; y++)
            for (x = 0; x < FIELD_W; x++) {
                int v = BgPixel(3, x, y), r, g, b;
                if (v < 0)
                    v = 0;
                sField[y][x] = (u8)v;
                r = pal[v] & 31;
                g = (pal[v] >> 5) & 31;
                b = (pal[v] >> 10) & 31;
                sWater[y][x] = v && b > g && b > r && b >= 12; // blue: water
            }
        sGrass0 = sField[GRASS_Y][GRASS_X];
        sGrass1 = sField[GRASS_Y][GRASS_X + 8];
        // the pond: water and its rim (everything near the water except the bushes, which are green)
        for (y = 0; y < 160; y++)
            for (x = 0; x < FIELD_W; x++) {
                int dx, dy, nearWater = 0, v = sField[y][x];
                int g = (pal[v] >> 5) & 31, r = pal[v] & 31, b = (pal[v] >> 10) & 31;
                for (dy = -9; dy <= 9 && !nearWater; dy++)
                    for (dx = -9; dx <= 9; dx++) {
                        int yy = y + dy, xx = x + dx;
                        if (yy >= 0 && yy < 160 && xx >= 0 && xx < FIELD_W && sWater[yy][xx]) {
                            nearWater = 1;
                            break;
                        }
                    }
                // bushes are the bluish greens; the rim's grass-coloured edge pixels go with the pond
                sPond[y][x] = sWater[y][x] || (nearWater && !(g > r * 2 && b >= 8));
            }
        for (y = 0; y < 160; y++)
            for (x = 0; x < FIELD_W; x++) {
                int v = sField[y][x], r = pal[v] & 31, g = (pal[v] >> 5) & 31, b = (pal[v] >> 10) & 31;
                if (v == sGrass0 || v == sGrass1 || v == 0)
                    sKind[y][x] = KIND_GRASS;
                else if (sPond[y][x])
                    sKind[y][x] = KIND_POND;
                else if (g > r * 2 && b >= 8)
                    sKind[y][x] = KIND_DECOR; // bushes and trees: the bluish greens
                else if (r >= 12 && b < 8 && g >= 10)
                    sKind[y][x] = KIND_DIRT;
                else
                    sKind[y][x] = KIND_DECOR;
            }
        // the patch's border (dark and grass-coloured shades next to the dirt) belongs to the dirt
        {
            static u8 sCore[160][FIELD_W];
            int counts[256];
            memset(counts, 0, sizeof(counts));
            for (y = 0; y < 160; y++)
                for (x = 0; x < FIELD_W; x++)
                    sCore[y][x] = sKind[y][x] == KIND_DIRT;
            for (y = 0; y < 160; y++)
                for (x = 0; x < FIELD_W; x++) {
                    int v = sField[y][x], dx, dy, near = 0;
                    int r = pal[v] & 31, g = (pal[v] >> 5) & 31, b = (pal[v] >> 10) & 31;
                    if (sCore[y][x] || sKind[y][x] == KIND_POND || v == sGrass0 || v == sGrass1 || (g > r * 2 && b >= 8))
                        continue;
                    for (dy = -3; dy <= 3 && !near; dy++)
                        for (dx = -3; dx <= 3; dx++)
                            if (y + dy >= 0 && y + dy < 160 && x + dx >= 0 && x + dx < FIELD_W && sCore[y + dy][x + dx]) {
                                near = 1;
                                break;
                            }
                    if (near) {
                        sKind[y][x] = KIND_DIRT;
                        counts[v]++;
                    }
                }
            sDirtEdge = 0;
            for (x = 1; x < 256; x++)
                if (counts[x] > counts[sDirtEdge])
                    sDirtEdge = (u8)x;
        }
        {
            int last = -1;
            for (y = 0; y < 160; y++) {
                sDirtW[y] = 0;
                sDirtL[y] = 0;
                if (sKind[y][FIELD_W - 1] == KIND_DIRT || sKind[y][FIELD_W - 2] == KIND_DIRT) {
                    for (x = 80; x < FIELD_W && sKind[y][x] != KIND_DIRT; x++)
                        ;
                    sDirtL[y] = (s16)x;
                    sDirtW[y] = DIRT_W;
                    last = y;
                }
            }
            // round the bottom corner over its last rows
            for (y = 0; y < 10 && last - y >= 0; y++) {
                static const u8 sRound[10] = { 6, 11, 14, 17, 19, 21, 22, 23, 24, 24 };
                if (sDirtW[last - y] > sRound[y])
                    sDirtW[last - y] = sRound[y];
            }
        }
        // bush and tree clumps (8-connected), each with the centre that decides where its copy goes
        {
            static s16 sStack[160 * FIELD_W][2];
            int minx[MAX_DECOR + 1], maxx[MAX_DECOR + 1], miny[MAX_DECOR + 1], maxy[MAX_DECOR + 1];
            memset(sDecor, 0, sizeof(sDecor));
            sDecorCount = 0;
            for (y = 0; y < 160; y++)
                for (x = 0; x < FIELD_W; x++) {
                    int sp = 0, id;
                    if (sKind[y][x] != KIND_DECOR || sDecor[y][x] || sDecorCount >= MAX_DECOR)
                        continue;
                    id = ++sDecorCount;
                    minx[id] = maxx[id] = x;
                    miny[id] = maxy[id] = y;
                    sDecor[y][x] = (u8)id;
                    sStack[sp][0] = (s16)x;
                    sStack[sp++][1] = (s16)y;
                    while (sp) {
                        int cx = sStack[--sp][0], cy = sStack[sp][1], dx, dy;
                        for (dy = -1; dy <= 1; dy++)
                            for (dx = -1; dx <= 1; dx++) {
                                int nx = cx + dx, ny = cy + dy;
                                if (nx < 0 || ny < 0 || nx >= FIELD_W || ny >= 160 || sDecor[ny][nx] || sKind[ny][nx] != KIND_DECOR)
                                    continue;
                                sDecor[ny][nx] = (u8)id;
                                if (nx < minx[id]) minx[id] = nx;
                                if (nx > maxx[id]) maxx[id] = nx;
                                if (ny < miny[id]) miny[id] = ny;
                                if (ny > maxy[id]) maxy[id] = ny;
                                sStack[sp][0] = (s16)nx;
                                sStack[sp++][1] = (s16)ny;
                            }
                    }
                }
            for (x = 1; x <= sDecorCount; x++) {
                int cx = (minx[x] + maxx[x]) / 2, cy = (miny[x] + maxy[x]) / 2;
                // the bushes beside the pond: their copy would sit right next to the seam, so it goes
                // further out into the new grass
                sDecorShift[x] = (cx >= 88 && cx < 144 && cy >= 112) ? 56 : 0;
            }
        }
        for (l = 0; l < 2; l++)
            for (y = 0; y < 160; y++) {
                sRowOnField[l][y] = 0;
                if ((disp >> (8 + l)) & 1)
                    for (x = 0; x < PANEL_LX; x += 2)
                        if (BgPixel(l, x, y) > 0 || BgPixel(l, x + 1, y) > 0) {
                            sRowOnField[l][y] = 1;
                            break;
                        }
            }
        FindSpeechBubble();
        if (!sBubShift)
            FindCenteredBox(PANEL_LX, PANEL_SX / 2);
    }
}

// right: where the field ends in the GBA picture; centre: the middle of the wide play area, in the same terms
static void FindCenteredBox(int right, int centre)
{
    int x, y, l, n = 0, x0 = 999, x1 = -1, y0 = 999, y1 = -1;
    for (l = 0; l < 2; l++)
        for (y = 0; y < 160; y++)
            if (sRowOnField[l][y])
                for (x = 0; x < right; x++)
                    if (BgPixel(l, x, y) > 0) {
                        if (x < x0) x0 = x;
                        if (x > x1) x1 = x;
                        if (y < y0) y0 = y;
                        if (y > y1) y1 = y;
                        sBoxPrio = IO16(0x08 + l * 2) & 3;
                    }
    // the box may run on over the panel's place: follow its middle row to its right end
    y = (y0 + y1) / 2;
    while (x1 >= 0 && x1 < 239 && (BgPixel(0, x1 + 1, y) > 0 || BgPixel(1, x1 + 1, y) > 0))
        x1++;
    if (x1 < 0 || x1 - x0 < 80 || x1 - x0 > 200 || ABS(x0 + x1 + 1 - 240) > 16)
        return;
    for (x = x0; x <= x1; x++) // a box, not a speech bubble: its bottom row is as wide as the box
        for (l = 0; l < 2; l++)
            if (BgPixel(l, x, y1) > 0) {
                n++;
                break;
            }
    if (n * 2 < x1 - x0 + 1)
        return;
    sBoxShift = centre - (x0 + x1 + 1) / 2;
    sBoxX0 = x0, sBoxX1 = x1, sBoxY0 = y0, sBoxY1 = y1;
}

static void FindSpeechBubble(void)
{
    int x, y, l, x0 = 999, x1 = -1, y0 = 999, y1 = -1, n = 0, tx = 0, chao, t = (int)tcg_rd32(0x03001510);
    sBubShift = 0;
    if ((t >> 24) != 3)
        return;
    chao = (s16)tcg_rd16((u32)t + 0xA);
    for (l = 0; l < 2; l++)
        for (y = 0; y < 160; y++)
            if (sRowOnField[l][y])
                for (x = 0; x < PANEL_LX; x++)
                    if (BgPixel(l, x, y) > 0) {
                        if (x < x0) x0 = x;
                        if (x > x1) x1 = x;
                        if (y < y0) y0 = y;
                        if (y > y1) y1 = y;
                    }
    if (x1 < 0 || x1 - x0 > 200)
        return;
    for (x = x0; x <= x1; x++) // the tail: the few pixels of the bottom row, under a much wider box
        for (l = 0; l < 2; l++)
            if (BgPixel(l, x, y1) > 0) {
                n++;
                tx += x;
                break;
            }
    if (n == 0 || n * 4 > x1 - x0 + 1)
        return;
    tx /= n;
    if (chao <= tx + 8)
        return;
    sBubShift = chao - tx;
    if (sBubShift > PANEL_SX - 1 - x1)
        sBubShift = PANEL_SX - 1 - x1;
    sBubX0 = x0, sBubX1 = x1, sBubY0 = y0, sBubY1 = y1;
}

static int WideX(int x)
{
    if (sGardenLayout) // the garden works in screen coordinates (see WIDE_IMM in the recompiler)
        return x;
    if (sPanelLayout)
        return x + (x >= sPanelLX ? MG_PANEL_DX : MG_FIELD_OX);
    return x + TCG_OX;
}
static int WideY(int y) { return sGardenLayout ? y : y + TCG_OY; }
// a window's right or bottom edge at the GBA screen's edge goes to the wide screen's
static int WideWinX(int x) { return (sGardenLayout && x >= 240) ? DISPLAY_WIDTH : WideX(x); }
static int WideWinY(int y) { return (sGardenLayout && y >= 160) ? DISPLAY_HEIGHT : WideY(y); }
static int WideSpriteY(int x, int y) { (void)x; return WideY(y); }

#define CHAO_SHADOW_TILE 0x16C
static u8 sOamOrder[OAM_ENTRY_COUNT];

static void SyncToPort(void)
{
    int j, k;
    REG_DISPCNT = IO16(0x00);
    for (k = 0; k < 4; k++) {
        (&REG_BG0CNT)[k] = IO16(0x08 + k * 2);
        (&REG_BG0HOFS)[k * 2] = IO16(0x10 + k * 4);
        (&REG_BG0HOFS)[k * 2 + 1] = IO16(0x12 + k * 4);
    }
    REG_BG2PA = IO16(0x20);
    REG_BG2PB = IO16(0x22);
    REG_BG2PC = IO16(0x24);
    REG_BG2PD = IO16(0x26);
    REG_BG2X = IO32(0x28);
    REG_BG2Y = IO32(0x2C);
    REG_BG3PA = IO16(0x30);
    REG_BG3PB = IO16(0x32);
    REG_BG3PC = IO16(0x34);
    REG_BG3PD = IO16(0x36);
    REG_BG3X = IO32(0x38);
    REG_BG3Y = IO32(0x3C);
    ChooseLayout();
    REG_WIN0H = WIN_RANGE(WideX(IO16(0x40) >> 8), WideWinX(IO16(0x40) & 0xFF));
    REG_WIN1H = WIN_RANGE(WideX(IO16(0x42) >> 8), WideWinX(IO16(0x42) & 0xFF));
    REG_WIN0V = WIN_RANGE(WideY(IO16(0x44) >> 8), WideWinY(IO16(0x44) & 0xFF));
    REG_WIN1V = WIN_RANGE(WideY(IO16(0x46) >> 8), WideWinY(IO16(0x46) & 0xFF));
    REG_WININ = IO16(0x48);
    REG_WINOUT = IO16(0x4A);
    if (sCellOn && !(IO16(0x00) & 0xE000)) {
        // sprites show on the field (window 0) and away from it, but not on the ring around it (window 1)
        int fx = MG_FIELD_OX, fy = TCG_OY;
        REG_DISPCNT |= DISPCNT_WIN0_ON | DISPCNT_WIN1_ON;
        REG_WIN0H = WIN_RANGE(fx, fx + FIELD_COLS * CELL_SZ);
        REG_WIN0V = WIN_RANGE(fy, fy + FIELD_ROWS * CELL_SZ);
        REG_WIN1H = WIN_RANGE(fx - CELL_SZ, fx + (FIELD_COLS + 1) * CELL_SZ);
        REG_WIN1V = WIN_RANGE(fy - CELL_SZ, fy + (FIELD_ROWS + 1) * CELL_SZ);
        REG_WININ = 0x3F | (0x2F << 8);
        REG_WINOUT = 0x3F;
    }
    REG_MOSAIC = IO16(0x4C);
    REG_BLDCNT = IO16(0x50);
    REG_BLDALPHA = IO16(0x52);
    REG_BLDY = IO16(0x54);

    sCloudCount = 0;
    // The garden sorts its sprites by height in a byte, so low on the grown field the chao's shadow sorted in
    // front of the chao and covered its feet. Shadows go behind every other sprite.
    {
        int j = 0, pass;
        for (pass = 0; pass < 2; pass++)
            for (k = 0; k < OAM_ENTRY_COUNT; k++) {
                u16 s0 = *(u16 *)&sOam[k * 8], s2 = *(u16 *)&sOam[k * 8 + 4];
                int shadow = sGardenLayout && ((s0 >> 10) & 3) == 1 && (s2 & 0x3FF) == CHAO_SHADOW_TILE;
                if (shadow == pass)
                    sOamOrder[j++] = (u8)k;
            }
    }
    for (j = 0; j < OAM_ENTRY_COUNT; j++) {
        OamData *o = &((OamData *)OAM)[j];
        u16 a0, a1, a2;
        k = sOamOrder[j];
        a0 = *(u16 *)&sOam[k * 8], a1 = *(u16 *)&sOam[k * 8 + 2], a2 = *(u16 *)&sOam[k * 8 + 4];
        s32 x = a1 & 0x1FF, y = a0 & 0xFF;
        // the coordinates wrap: in the grown garden and below a minigame's field more of the range is on screen
        if (x >= (sGardenLayout ? 448 : 256))
            x -= 512;
        if (y >= (sGardenLayout ? 240 : sPanelLayout ? 160 + TCG_OY : 160))
            y -= 256;
        if (sTallBg3 && sHouseOn && (a2 & 0x3FF) == CLOUD_TILE && (a2 >> 12) == CLOUD_PAL && !(a0 & 0x300) && sCloudCount < MAX_CLOUDS) {
            sCloudOX[sCloudCount] = (s16)WideX(x);
            sCloudX[sCloudCount] = (s16)(WideX(x) - sPanelLX);
            sCloudY[sCloudCount++] = (s16)WideY(y);
            o->split.affineMode = ST_OAM_AFFINE_ERASE;
            continue;
        }
        o->split.affineMode = (a0 >> 8) & 3;
        // The garden parks its unused affine sprites at x 176, behind its panel, which no longer covers them
        // there; an affine sprite with a zero matrix only draws stripes anywhere.
        if (a0 & 0x100) {
            u32 m = ((a1 >> 9) & 31) * 32;
            if ((sGardenLayout && x == PANEL_LX + 2)
                || !(*(u16 *)&sOam[m + 6] | *(u16 *)&sOam[m + 14] | *(u16 *)&sOam[m + 22] | *(u16 *)&sOam[m + 30]))
                o->split.affineMode = ST_OAM_AFFINE_ERASE;
        }
        o->split.x = (s16)WideX(x);
        if (sBoxShift && !(a0 & 0x300)) { // a sprite on the box: inside it and drawn in front of it
            static const u8 sW[3][4] = { { 8, 16, 32, 64 }, { 16, 32, 32, 64 }, { 8, 8, 16, 32 } };
            static const u8 sH[3][4] = { { 8, 16, 32, 64 }, { 8, 8, 16, 32 }, { 16, 32, 32, 64 } };
            int sh = (a0 >> 14) & 3, sz = (a1 >> 14) & 3;
            if (sh < 3 && x >= sBoxX0 && x + sW[sh][sz] <= sBoxX1 + 1 && y >= sBoxY0 && y + sH[sh][sz] <= sBoxY1 + 1
                && ((a2 >> 10) & 3) <= sBoxPrio)
                o->split.x += sBoxShift;
        }
        o->split.y = (s16)WideSpriteY(x, y);
        o->split.objMode = (a0 >> 10) & 3;
        o->split.mosaic = (a0 >> 12) & 1;
        o->split.bpp = (a0 >> 13) & 1;
        o->split.shape = (a0 >> 14) & 3;
        o->split.matrixNum = (a1 >> 9) & 31;
        o->split.size = (a1 >> 14) & 3;
        o->split.tileNum = a2 & 0x3FF;
        o->split.priority = (a2 >> 10) & 3;
        o->split.paletteNum = (a2 >> 12) & 15;
        o->all.affineParam = *(u16 *)&sOam[j * 8 + 6]; // the matrices stay where they are
    }
}

static u32 sFrame;

static void TcgFrame(void)
{
    int ch;
    sFrame++;
    SyncToPort();
    gPortWideScreen = 1; // laid out over the whole wide screen (see TcgBgPix)
    VBlankIntrWait();
    sPolls = 0;
    sVcount = 160;
    for (ch = 0; ch < 4; ch++) {
        u32 ctl = IO16(0xBA + ch * 12);
        if ((ctl & 0x8000) && ((ctl >> 12) & 3) == 1)
            RunDma(ch);
    }
    if (sSaveDirty) {
        sSaveDirty = 0;
        Platform_StoreSaveFile();
    }
    PlaySound();
    Interrupt(1);
}

void tcg_poll(void)
{
    if (++sPolls > 3000000) {
        sPolls = 0;
        TcgFrame();
    }
}

static u32 sScoreLeft;

void Tcg_Run(u32 score, u32 language, u32 seed)
{
    u16 savedDispstat = REG_DISPSTAT;
    int k;

    memset(gTcgEwram, 0, sizeof(gTcgEwram));
    memset(gTcgIwram, 0, sizeof(gTcgIwram));
    memset(sIo, 0, sizeof(sIo));
    memset(sOam, 0, sizeof(sOam));
    memcpy(gTcgEwram, sTcgImage, TCG_IMAGE_SIZE < sizeof(gTcgEwram) ? TCG_IMAGE_SIZE : sizeof(gTcgEwram));
    *(u32 *)&gTcgEwram[0x08] = score;
    *(u32 *)&gTcgEwram[0x0C] = language;
    *(u32 *)&gTcgEwram[0x10] = seed;
    memset(gTcgR, 0, sizeof(gTcgR));
    sCodeCopyCount = 0;
    sFlashState = sFlashCmd = sFlashId = 0;
    IO16(0x130) = 0x3FF;

    // SA2's own DMAs and VBlank handler stay off while the garden runs
    for (k = 0; k < 4; k++)
        (&REG_DMA0CNT_H)[k * 6] = 0;
    REG_DISPSTAT &= ~DISPSTAT_VBLANK_INTR;

    gPortTcgBgPix = TcgBgPix;
    if (setjmp(sExit) == 0) {
        BuildTerrain();
        gTcgUnwind = 0;
        sFifoOn[0] = sFifoOn[1] = 0;
        memset(sCh, 0, sizeof(sCh));
        sPsgOn = 1;
        gTcgR[13] = 0x03007F00;
        gTcgR[14] = 0xFFFFFFF0;
        tcg_call(0x02000000); // start_vector (ARM): sets the stacks and calls AgbMain
        if (gTcgUnwind)
            Fail("returned to an unknown caller", gTcgUnwind);
    }
    gPortTcgBgPix = NULL;
    // The garden fades out to white. Leave the screen white for the game's restart, not the garden's
    // pictures read as the game's own.
    memset((void *)VRAM, 0, VRAM_SIZE);
    for (k = 0; k < 0x200; k++)
        ((u16 *)PLTT)[k] = RGB_WHITE;
    sScoreLeft = *(u32 *)&gTcgEwram[0x08];
    REG_DISPSTAT = savedDispstat;
}

// Decompiled code calling into the garden: arguments in r0-r3, result in r0
u32 TcgCall(u32 fn, u32 a0, u32 a1, u32 a2, u32 a3)
{
    gTcgR[0] = a0;
    gTcgR[1] = a1;
    gTcgR[2] = a2;
    gTcgR[3] = a3;
    gTcgR[14] = TCG_RET_TOKEN;
    tcg_call(fn);
    if (gTcgUnwind == TCG_RET_TOKEN)
        gTcgUnwind = 0;
    return gTcgR[0];
}

// The terrain map of the grown garden (see TERRAIN_MAP in the recompiler): the original 22x20 cells, the pond
// carried on downward the way the wide screen draws it, land everywhere else.
#define TERRAIN_MAP  0x03006C00
#define TERRAIN_W    45
#define TERRAIN_H    30
#define TERRAIN_ORIG (0x02021F34 - 0x02000000)
// row, first and last cell. Its top row stays land: a swimming chao is drawn above where it is, and there it
// would show over the grass.
static const u8 sSmallPond[][3] = { { 28, 34, 42 }, { 29, 33, 42 } };

static void BuildTerrain(void)
{
    int cx, cy;
    for (cy = 0; cy < TERRAIN_H; cy++)
        for (cx = 0; cx < TERRAIN_W; cx++) {
            u8 t = 0;
            if (cx < 22 && cy < 20)
                t = sTcgImage[TERRAIN_ORIG + cy * 22 + cx];
            else if (cx < 22 && cy < 40)
                t = sTcgImage[TERRAIN_ORIG + (39 - cy) * 22 + cx];
            gTcgIwram[(TERRAIN_MAP & 0x7FFF) + cy * TERRAIN_W + cx] = t;
        }
    // the small pond drawn in the bottom right corner (tcg_house.h) is water too
    for (cy = 0; cy < (int)(sizeof(sSmallPond) / sizeof(sSmallPond[0])); cy++)
        for (cx = sSmallPond[cy][1]; cx <= sSmallPond[cy][2]; cx++)
            gTcgIwram[(TERRAIN_MAP & 0x7FFF) + sSmallPond[cy][0] * TERRAIN_W + cx] = 1;
}

u32 Tcg_ExitScore(void) { return sScoreLeft; }
