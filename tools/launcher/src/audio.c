// Launcher music: intro OGG once, then the loop OGG forever with no gap.
#include <SDL.h>
#include "audio.h"

#define STB_VORBIS_NO_PUSHDATA_API
#define STB_VORBIS_NO_STDIO
#include "../third/stb_vorbis.c"

static stb_vorbis *sIntro, *sLoop, *sCur;
static SDL_AudioDeviceID sDev;
static int sChannels = 2;
static volatile int sVolume = 80; // 0..100
static volatile int sMuted;
static volatile float sFade = 1.0f;
static float sFadeIn = 0.0f; // 0..1 ramp when the music starts
#define FADE_IN_SECONDS 3.0f
static int sRate = 48000;

static void cb(void *ud, Uint8 *stream, int len)
{
    (void)ud;
    short *out = (short *)stream;
    int frames = len / (int)(sizeof(short) * 2);
    int done = 0;
    while (done < frames && sCur) {
        int n = stb_vorbis_get_samples_short_interleaved(sCur, 2, out + done * 2, (frames - done) * 2);
        if (n == 0) {
            if (sCur == sIntro) sCur = sLoop;
            else stb_vorbis_seek_start(sLoop);
            continue;
        }
        done += n;
    }
    for (int i = done * 2; i < frames * 2; i++) out[i] = 0;
    float v = sMuted ? 0.0f : sVolume / 100.0f;
    float step = 1.0f / (FADE_IN_SECONDS * sRate);
    for (int i = 0; i < frames; i++) {
        float t = sFade + (v - sFade) * (float)i / frames;
        if (sFadeIn < 1.0f) sFadeIn += step;
        float k = t * sFadeIn * sFadeIn; // eased
        out[i * 2] = (short)(out[i * 2] * k);
        out[i * 2 + 1] = (short)(out[i * 2 + 1] * k);
    }
    sFade = v;
}

int audio_start(const void *intro, int intro_len, const void *loop, int loop_len)
{
    int e;
    sIntro = stb_vorbis_open_memory((const unsigned char *)intro, intro_len, &e, NULL);
    sLoop = stb_vorbis_open_memory((const unsigned char *)loop, loop_len, &e, NULL);
    if (!sLoop) return -1;
    stb_vorbis_info inf = stb_vorbis_get_info(sLoop);
    sChannels = inf.channels;
    sCur = sIntro ? sIntro : sLoop;
    SDL_AudioSpec want, have;
    SDL_zero(want);
    want.freq = (int)inf.sample_rate;
    want.format = AUDIO_S16SYS;
    want.channels = 2;
    want.samples = 2048;
    want.callback = cb;
    sDev = SDL_OpenAudioDevice(NULL, 0, &want, &have, 0);
    sRate = have.freq;
    if (!sDev) return -1;
    sFade = 0;
    SDL_PauseAudioDevice(sDev, 0);
    return 0;
}

void audio_set_volume(int v) { sVolume = v < 0 ? 0 : v > 100 ? 100 : v; }
void audio_mute(int m) { sMuted = m; }
void audio_pause(int p)
{
    if (!p) sFadeIn = 0.0f; // fade in again when coming back from the game
    if (sDev) SDL_PauseAudioDevice(sDev, p);
}
void audio_stop(void)
{
    if (sDev) SDL_CloseAudioDevice(sDev);
    sDev = 0;
}
