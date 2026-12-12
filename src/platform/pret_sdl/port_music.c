// PC-only extra music for the SONIC.EXE fight: Ogg Vorbis files (decoded with the public-domain stb_vorbis) that are mixed
// on top of the game audio. "intro" plays once, then "loop" repeats until it is stopped.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int stb_vorbis_decode_filename(const char *filename, int *channels, int *sample_rate, short **output);

typedef struct {
    short *pcm; // interleaved stereo
    int frames;
} Track;

static Track sIntro, sLoop;
static int sLoaded;
static int sOn, sInLoop, sIdle;
static int sPos;
static int sGain = 256; // 8.8 fixed point, set at load so that the loudness matches the game's own music (RMS ~1300 of 32768)
#define TARGET_RMS 1300.0

static int LoadOne(Track *t, const char *name)
{
    static const char *const dirs[] = { "addon music/", "../addon music/", "", "../" };
    unsigned i;
    for (i = 0; i < sizeof dirs / sizeof dirs[0]; i++) {
        char path[256];
        int ch = 0, sr = 0, n;
        short *pcm = NULL;
        snprintf(path, sizeof path, "%s%s.ogg", dirs[i], name);
        n = stb_vorbis_decode_filename(path, &ch, &sr, &pcm);
        if (n <= 0 || pcm == NULL)
            continue;
        if (ch == 1 || sr != 48000) {
            // bring it to 48 kHz stereo
            int outN = (int)((long long)n * 48000 / sr), k;
            short *out = (short *)malloc((size_t)outN * 4);
            if (out == NULL) {
                free(pcm);
                continue;
            }
            for (k = 0; k < outN; k++) {
                int s = (int)((long long)k * sr / 48000);
                if (s >= n)
                    s = n - 1;
                out[k * 2] = pcm[s * ch];
                out[k * 2 + 1] = pcm[s * ch + (ch > 1 ? 1 : 0)];
            }
            free(pcm);
            pcm = out;
            n = outN;
        }
        t->pcm = pcm;
        t->frames = n;
        return 1;
    }
    return 0;
}

// decodes the files (once); returns 1 if at least the loop is available
int Port_ExeMusicLoad(void)
{
    if (!sLoaded) {
        sLoaded = 1;
        LoadOne(&sIntro, "Exe_fight_intro");
        LoadOne(&sLoop, "Exe_fight_loop");
        {
            // the game's songs sit around RMS 1500-2100; measure the (longer) loop and scale both tracks by the same amount
            const Track *m = sLoop.pcm ? &sLoop : &sIntro;
            if (m->pcm != NULL && m->frames > 0) {
                double acc = 0.0, rms;
                long long i, n = (long long)m->frames * 2;
                for (i = 0; i < n; i++)
                    acc += (double)m->pcm[i] * m->pcm[i];
                rms = __builtin_sqrt(acc / (double)n);
                if (rms > 1.0) {
                    double g = TARGET_RMS / rms;
                    sGain = (int)(g * 256.0);
                    if (sGain < 8)
                        sGain = 8;
                    if (sGain > 1024)
                        sGain = 1024;
                }
            }
        }
    }
    return sLoop.pcm != NULL;
}

int Port_ExeMusicStart(void)
{
    if (!Port_ExeMusicLoad())
        return 0;
    sPos = 0;
    sInLoop = (sIntro.pcm == NULL);
    sIdle = 0;
    sOn = 1;
    return 1;
}

static int sDuck = 256, sDuckT = 256;
void Port_ExeMusicDuck(int t) { sDuckT = t; }
void Port_ExeMusicStop(void) { sOn = 0; sDuckT = 256; sDuck = 256; }

int Port_ExeMusicOn(void) { return sOn; }

// called once per game frame by the boss: when the game stops calling it (pause, menu) the music waits
void Port_ExeMusicTick(void) { sIdle = 0; }

void Port_ExeMusicMix(short *buf, unsigned samples)
{
    unsigned i;
    if (!sOn)
        return;
    if (++sIdle > 6)
        return;
    for (i = 0; i + 1 < samples; i += 2) {
        const Track *t = sInLoop ? &sLoop : &sIntro;
        int l, r;
        if (sPos >= t->frames) {
            sPos = 0;
            sInLoop = 1;
            t = &sLoop;
        }
        if ((sPos & 63) == 0) {
            if (sDuck < sDuckT) sDuck++;
            else if (sDuck > sDuckT) sDuck--;
        }
        l = buf[i] + ((((t->pcm[sPos * 2] * sGain) >> 8) * sDuck) >> 8);
        r = buf[i + 1] + ((((t->pcm[sPos * 2 + 1] * sGain) >> 8) * sDuck) >> 8);
        buf[i] = (short)(l > 32767 ? 32767 : (l < -32768 ? -32768 : l));
        buf[i + 1] = (short)(r > 32767 ? 32767 : (r < -32768 ? -32768 : r));
        sPos++;
    }
}
