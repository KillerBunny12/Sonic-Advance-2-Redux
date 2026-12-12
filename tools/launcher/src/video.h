#pragma once
#include <SDL.h>
#include <stddef.h>
int video_start(const void *data, size_t len, int w, int h); // frames are BGRA (SDL_PIXELFORMAT_ARGB8888)
void video_pause(int p);
int video_upload(SDL_Texture *tex);
void video_stop(void);
