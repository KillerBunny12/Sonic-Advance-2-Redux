#ifndef GUARD_PLATFORM_PORT_OPTIONS_SDL_H
#define GUARD_PLATFORM_PORT_OPTIONS_SDL_H

#include <stdbool.h>
#include <SDL.h>

#include "global.h"
#include "platform/port_options.h"

#if PORT_HAS_OPTIONS

// Called by the SDL platform layer (src/platform/pret_sdl/sdl2.c).

void Port_Load(void); // reads port_settings.cfg (call before creating the window)
void Port_Init(void); // creates overlay textures + applies settings (call after the renderer/texture exist)
void Port_Shutdown(void);

int Port_InitialWindowWidth(void);
int Port_InitialWindowHeight(void);

const u16 *Port_ProcessFrame(const u16 *src); // colour correction, returns the buffer to upload
void Port_FrameTick(void); // call once per emulated frame
void Port_ShadowPrepare(void); // call before the frame is rendered

void Port_DrawGame(SDL_Renderer *renderer, SDL_Texture *gameTexture); // replaces the plain RenderCopy
void Port_DrawUI(SDL_Renderer *renderer); // fps counter + menu

bool Port_MenuIsOpen(void);
void Port_MenuAudioTick(void);
void Port_MenuKeyDown(SDL_Keycode key, Uint16 mod);
void Port_MenuPadButton(int button); // SDL_GameControllerButton, or 100/101 for the triggers
u16 Port_KeyMask(SDL_Keycode key);   // button mask bound to a key (0 if none)
u16 Port_PadMask(int button);        // button mask bound to a gamepad button / trigger

void Port_ToggleFullscreen(void);

#endif // PORT_HAS_OPTIONS

#endif // GUARD_PLATFORM_PORT_OPTIONS_SDL_H
