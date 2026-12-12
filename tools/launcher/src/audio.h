#pragma once
int audio_start(const void *intro, int intro_len, const void *loop, int loop_len);
void audio_set_volume(int v);
void audio_mute(int m);
void audio_pause(int p);
void audio_stop(void);
