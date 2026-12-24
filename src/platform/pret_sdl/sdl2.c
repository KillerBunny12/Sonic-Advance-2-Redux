#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifdef _WIN32
#include <windows.h>
#include <xinput.h>
#endif

#ifdef __PSP__
#include <pspkernel.h>
#include <pspdebug.h>
#include <pspgu.h>
#endif

#include <SDL.h>
#include "platform/port_trace.h"
#include "task.h"
#include "game/globals.h"

#include "global.h"
#include "core.h"
#include "lib/agb_flash/flash_internal.h"
#include "platform/shared/dma.h"
#include "platform/shared/input.h"
#include "platform/shared/video/gpsp_renderer.h"
#include "platform/port_options_sdl.h"
#include "platform/port_bossrush_ui.h"
#include "platform/port_mp_ui.h"

#if ENABLE_AUDIO
#include "platform/shared/audio/cgb_audio.h"
#endif

ALIGNED(256) uint16_t gameImage[DISPLAY_WIDTH * DISPLAY_HEIGHT];

#if ENABLE_VRAM_VIEW
uint16_t vramBuffer[VRAM_VIEW_WIDTH * VRAM_VIEW_HEIGHT];
#endif

SDL_Window *sdlWindow;
SDL_Renderer *sdlRenderer;
SDL_Texture *sdlTexture;
#if ENABLE_VRAM_VIEW
SDL_Window *vramWindow;
SDL_Renderer *vramRenderer;
SDL_Texture *vramTexture;
#endif
#define INITIAL_VIDEO_SCALE 1
unsigned int videoScale = INITIAL_VIDEO_SCALE;
unsigned int preFullscreenVideoScale = INITIAL_VIDEO_SCALE;

bool speedUp = false;
bool videoScaleChanged = false;
bool isRunning = true;
bool paused = false;
bool stepOneFrame = false;
bool headless = false;

#if PORT_HAS_OPTIONS
static SDL_GameController *sController = NULL;
static u16 padKeys = 0;
// the directions of the left stick, kept apart from the buttons: a stick that moves a little at rest
// must not let go of a direction held on the D-pad
static u16 stickKeys = 0;
#endif

#ifdef __PSP__
static SDL_Joystick *joystick = NULL;
static SDL_Rect pspDestRect;
#endif

double lastGameTime = 0;
#if PORT_HAS_OPTIONS
static bool sDbgMuted = false;
double Port_GameSpeed(void);

int gPortRumbleCount = 0, gPortRumbleLow = 0, gPortRumbleHigh = 0, gPortRumbleMs = 0, gPortRumbleOk = 0;

int Port_RumbleAvailable(void)
{
    return sController != NULL;
}

void Port_Rumble(int low, int high, int ms)
{
    static const int mul[4] = { 0, 50, 100, 150 };
    int level = gPortOptions.rumble > 3 ? 3 : gPortOptions.rumble;

    if (level == 0 || sController == NULL || Port_MenuIsOpen()) {
        return;
    }
    low = low * mul[level] / 100;
    high = high * mul[level] / 100;
    if (low > 100) low = 100;
    if (high > 100) high = 100;
    gPortRumbleCount++;
    gPortRumbleLow = low;
    gPortRumbleHigh = high;
    gPortRumbleMs = ms;
    gPortRumbleOk = (SDL_GameControllerRumble(sController, (Uint16)(low * 65535 / 100), (Uint16)(high * 65535 / 100), (Uint32)ms) == 0);
}
#endif
double curGameTime = 0;
double fixedTimestep = 1.0 / 60.0; // 16.666667ms
double timeScale = 1.0;
double accumulator = 0.0;

static FILE *sSaveFile = NULL;

extern void AgbMain(void);
void DoSoftReset(void) {};

void ProcessSDLEvents(void);
void VDraw(SDL_Texture *texture);
void VramDraw(SDL_Texture *texture);

static void ReadSaveFile(char *path);
static void StoreSaveFile(void);
static void CloseSaveFile(void);

u16 Platform_GetKeyInput(void);

#ifdef _WIN32
void *Platform_malloc(size_t numBytes) { return HeapAlloc(GetProcessHeap(), HEAP_GENERATE_EXCEPTIONS | HEAP_ZERO_MEMORY, numBytes); }
void Platform_free(void *ptr) { HeapFree(GetProcessHeap(), 0, ptr); }
#endif

#ifdef __PSP__
PSP_MODULE_INFO("SonicAdvance2", 0, 1, 0);
PSP_MAIN_THREAD_ATTR(THREAD_ATTR_USER | THREAD_ATTR_VFPU);
PSP_HEAP_SIZE_KB(-1024);

unsigned int sce_newlib_stack_size = 512 * 1024;

extern bool isRunning;

int exitCallback(int arg1, int arg2, void *common)
{
    (void)arg1;
    (void)arg2;
    (void)common;
    isRunning = false;
    return 0;
}

int callbackThread(SceSize args, void *argp)
{
    (void)args;
    (void)argp;
    int cbid = sceKernelCreateCallback("Exit Callback", exitCallback, NULL);
    sceKernelRegisterExitCallback(cbid);
    sceKernelSleepThreadCB();
    return 0;
}

int setupPspCallbacks(void)
{
    int thid = sceKernelCreateThread("update_thread", callbackThread, 0x11, 0xFA0, 0, 0);
    if (thid >= 0) {
        sceKernelStartThread(thid, 0, 0);
    }
    return thid;
}
#endif

#ifdef _WIN32
// Hang watchdog: the main loop bumps sPortHeartbeat every iteration; if it stops for 10 s the state of the
// main thread is written to sa2_crash.txt so the stuck function can be looked up.
static volatile unsigned sPortHeartbeat;
static HANDLE sPortMainThread;
static DWORD WINAPI PortWatchdog(LPVOID arg)
{
    unsigned last = 0;
    int still = 0;
    (void)arg;
    for (;;) {
        Sleep(1000);
        if (sPortHeartbeat != last) {
            last = sPortHeartbeat;
            still = 0;
        } else if (last != 0 && ++still == 10) {
            FILE *f = fopen("sa2_crash.txt", "w");
            if (f != NULL) {
                CONTEXT c;
                char *base = (char *)GetModuleHandle(NULL);
                memset(&c, 0, sizeof(c));
                c.ContextFlags = CONTEXT_FULL;
                fprintf(f, "HANG: the main loop stopped for 10 seconds\n");
                if (SuspendThread(sPortMainThread) != (DWORD)-1) {
                    if (GetThreadContext(sPortMainThread, &c)) {
                        unsigned long long *sp = (unsigned long long *)c.Rsp;
                        fprintf(f, "rip_rva=%llx\n", (unsigned long long)((char *)c.Rip - base));
                        for (int i = 0; i < 400; i++) {
                            unsigned long long v;
                            if (IsBadReadPtr(&sp[i], 8))
                                break;
                            v = sp[i];
                            if (v >= (unsigned long long)base && v < (unsigned long long)base + 0x2000000)
                                fprintf(f, "stack_rva=%llx\n", v - (unsigned long long)base);
                        }
                    }
                    ResumeThread(sPortMainThread);
                }
                fclose(f);
            }
        }
    }
    return 0;
}
// Writes sa2_crash.txt next to the game when it crashes, so the failing function can be looked up
static LONG WINAPI PortCrashFilter(EXCEPTION_POINTERS *ep)
{
    FILE *f = fopen("sa2_crash.txt", "w");
    if (f != NULL) {
        char *base = (char *)GetModuleHandle(NULL);
        unsigned long long *sp = (unsigned long long *)ep->ContextRecord->Rsp;
        fprintf(f, "code=%08lx fault_addr=%p base=%p\n", ep->ExceptionRecord->ExceptionCode, (void *)ep->ExceptionRecord->ExceptionInformation[1], (void *)base);
        fprintf(f, "rip_rva=%llx\n", (unsigned long long)((char *)ep->ContextRecord->Rip - base));
        for (int i = 0; i < 400; i++) {
            unsigned long long v;
            if (IsBadReadPtr(&sp[i], 8))
                break;
            v = sp[i];
            if (v >= (unsigned long long)base && v < (unsigned long long)base + 0x2000000)
                fprintf(f, "stack_rva=%llx\n", v - (unsigned long long)base);
        }
        fclose(f);
    }
    return EXCEPTION_EXECUTE_HANDLER;
}
#endif

int main(int argc, char **argv)
{
#ifdef _WIN32
    SetUnhandledExceptionFilter(PortCrashFilter);
    DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &sPortMainThread, 0, FALSE, DUPLICATE_SAME_ACCESS);
    CreateThread(NULL, 0, PortWatchdog, NULL, 0, NULL);
#endif
#ifdef __PSP__
    setupPspCallbacks();
#endif

    const char *headlessEnv = getenv("HEADLESS");

    if (headlessEnv && strcmp(headlessEnv, "true") == 0) {
        headless = true;
    }

    const char *parentEnv = getenv("SIO_PARENT");

    if (parentEnv && strcmp(parentEnv, "true") == 0) {
        SIO_MULTI_CNT->id = 0;
        SIO_MULTI_CNT->si = 1;
        SIO_MULTI_CNT->sd = 1;
        SIO_MULTI_CNT->enable = false;
    }

    // Open an output console on Windows
#if (defined _WIN32)
    if ((DEBUG != 0)
#if PORT_HAS_OPTIONS
        || Port_ConfigFlag("ShowConsole", 0)
#endif
    ) {
        AllocConsole();
        AttachConsole(GetCurrentProcessId());
        freopen("CON", "w", stdout);
        freopen("CON", "w", stderr);
    }
#endif

    ReadSaveFile("sa2.sav");

    // Prevent the multiplayer screen from being drawn ( see core.c:EngineInit() )
    REG_RCNT = 0x8000;
    REG_KEYINPUT = 0x3FF;

    if (headless) {
#if ENABLE_AUDIO
        // Required or it makes an infinite loop
        cgb_audio_init(48000);
#endif
        AgbMain();
        return 1;
    }

#if PORT_HAS_OPTIONS
    Port_Load();
#endif

    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_JOYSTICK | SDL_INIT_GAMECONTROLLER) < 0) {
        fprintf(stderr, "SDL could not initialize! SDL_Error: %s\n", SDL_GetError());
        return 1;
    }

#ifdef __PSP__
    if (SDL_NumJoysticks() > 0) {
        joystick = SDL_JoystickOpen(0);
    }
#endif

#if PORT_HAS_OPTIONS
    for (int i = 0; i < SDL_NumJoysticks(); i++) {
        if (SDL_IsGameController(i)) {
            sController = SDL_GameControllerOpen(i);
            if (sController != NULL)
                break;
        }
    }
#endif

#ifdef TITLE_BAR
    const char *title = "Sonic Advance 2 Redux";
#else
    const char *title = "Sonic Advance 2 Redux";
#endif

#ifdef __PSP__
    sdlWindow = SDL_CreateWindow(title, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, 480, 272, SDL_WINDOW_SHOWN);
#else
#if PORT_HAS_OPTIONS
    sdlWindow = SDL_CreateWindow(title, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, Port_InitialWindowWidth(),
                                 Port_InitialWindowHeight(), SDL_WINDOW_SHOWN | SDL_WINDOW_RESIZABLE);
#else
    sdlWindow = SDL_CreateWindow(title, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, DISPLAY_WIDTH * videoScale,
                                 DISPLAY_HEIGHT * videoScale, SDL_WINDOW_SHOWN | SDL_WINDOW_RESIZABLE);
#endif
#endif
    if (sdlWindow == NULL) {
        fprintf(stderr, "Window could not be created! SDL_Error: %s\n", SDL_GetError());
        return 1;
    }

#if ENABLE_VRAM_VIEW
    int mainWindowX;
    int mainWindowWidth;
    SDL_GetWindowPosition(sdlWindow, &mainWindowX, NULL);
    SDL_GetWindowSize(sdlWindow, &mainWindowWidth, NULL);
    int vramWindowX = mainWindowX + mainWindowWidth;
    u16 vramWindowWidth = VRAM_VIEW_WIDTH;
    u16 vramWindowHeight = VRAM_VIEW_HEIGHT;
    vramWindow = SDL_CreateWindow("VRAM View", vramWindowX, SDL_WINDOWPOS_CENTERED, vramWindowWidth, vramWindowHeight,
                                  SDL_WINDOW_SHOWN | SDL_WINDOW_RESIZABLE);
    if (vramWindow == NULL) {
        fprintf(stderr, "VRAM Window could not be created! SDL_Error: %s\n", SDL_GetError());
        return 1;
    }
#endif

#ifdef __PSP__
    sdlRenderer = SDL_CreateRenderer(sdlWindow, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
    if (sdlRenderer == NULL)
        sdlRenderer = SDL_CreateRenderer(sdlWindow, -1, SDL_RENDERER_ACCELERATED);
    if (sdlRenderer == NULL)
        sdlRenderer = SDL_CreateRenderer(sdlWindow, -1, 0);
#else
#ifdef _WIN32
    // Direct3D 11 hands frames to the screen at a steadier beat than Direct3D 9 in a window,
    // which now and then held one back a refresh and sent the next one early
    {
        int i, n = SDL_GetNumRenderDrivers();
        for (i = 0; i < n && sdlRenderer == NULL; i++) {
            SDL_RendererInfo info;
            if (SDL_GetRenderDriverInfo(i, &info) == 0 && SDL_strcmp(info.name, "direct3d11") == 0)
                sdlRenderer = SDL_CreateRenderer(sdlWindow, i, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
        }
    }
    if (sdlRenderer == NULL)
#endif
        sdlRenderer = SDL_CreateRenderer(sdlWindow, -1, SDL_RENDERER_PRESENTVSYNC);
#endif
    if (sdlRenderer == NULL) {
        fprintf(stderr, "Renderer could not be created! SDL_Error: %s\n", SDL_GetError());
        return 1;
    }

#if ENABLE_VRAM_VIEW
    vramRenderer = SDL_CreateRenderer(vramWindow, -1, SDL_RENDERER_PRESENTVSYNC);
    if (vramRenderer == NULL) {
        fprintf(stderr, "VRAM Renderer could not be created! SDL_Error: %s\n", SDL_GetError());
        return 1;
    }
#endif

    SDL_SetRenderDrawColor(sdlRenderer, 0, 0, 0, 255);
    SDL_RenderClear(sdlRenderer);
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "0");
#ifdef __PSP__
    // SDL_RenderSetLogicalSize is broken on PSP, stretch to fill manually
    pspDestRect = (SDL_Rect) { 0, 0, GU_SCR_WIDTH, GU_SCR_HEIGHT };
#else
    SDL_RenderSetLogicalSize(sdlRenderer, DISPLAY_WIDTH, DISPLAY_HEIGHT);
#endif
#if ENABLE_VRAM_VIEW
    SDL_SetRenderDrawColor(vramRenderer, 0, 0, 0, 255);
    SDL_RenderClear(vramRenderer);
    SDL_RenderSetLogicalSize(vramRenderer, vramWindowWidth, vramWindowHeight);
#endif

    sdlTexture = SDL_CreateTexture(sdlRenderer, SDL_PIXELFORMAT_ABGR1555, SDL_TEXTUREACCESS_STREAMING, DISPLAY_WIDTH, DISPLAY_HEIGHT);
    if (sdlTexture == NULL) {
        fprintf(stderr, "Texture could not be created! SDL_Error: %s\n", SDL_GetError());
        return 1;
    }

#if PORT_HAS_OPTIONS
    Port_Init();
#endif

#if ENABLE_VRAM_VIEW
    vramTexture = SDL_CreateTexture(vramRenderer, SDL_PIXELFORMAT_ABGR1555, SDL_TEXTUREACCESS_STREAMING, vramWindowWidth, vramWindowHeight);
    if (vramTexture == NULL) {
        fprintf(stderr, "Texture could not be created! SDL_Error: %s\n", SDL_GetError());
        return 1;
    }
#endif

#if ENABLE_AUDIO
    SDL_AudioSpec want;

    SDL_memset(&want, 0, sizeof(want)); /* or SDL_zero(want) */
    want.freq = 48000;
    want.format = AUDIO_S16;
    want.channels = 2;
    want.samples = (want.freq / 60);
    cgb_audio_init(want.freq);

    if (SDL_OpenAudio(&want, 0) < 0) {
        SDL_Log("Failed to open audio: %s", SDL_GetError());
    } else {
        if (want.format != AUDIO_S16) /* we let this one thing change. */
            SDL_Log("We didn't get S16 audio format.");
        SDL_PauseAudio(0);
    }
#endif

    VDraw(sdlTexture);
#if ENABLE_VRAM_VIEW
    VramDraw(vramTexture);
#endif
    AgbMain();

    return 0;
}

bool newFrameRequested = FALSE;

// called every gba frame. we process sdl events and render as many times
// as vsync needs, then return when a new game frame is needed.
void VBlankIntrWait(void)
{
#define HANDLE_VBLANK_INTRS()                                                                                                              \
    ({                                                                                                                                     \
        REG_DISPSTAT |= INTR_FLAG_VBLANK;                                                                                                  \
        TRACE("b1 dma");                                                                                                                   \
        RunDMAs(DMA_VBLANK);                                                                                                               \
        TRACE("b2 intr");                                                                                                                  \
        if (REG_DISPSTAT & DISPSTAT_VBLANK_INTR)                                                                                           \
            gIntrTable[INTR_INDEX_VBLANK]();                                                                                               \
        REG_DISPSTAT &= ~INTR_FLAG_VBLANK;                                                                                                 \
    })

    if (headless) {
        REG_VCOUNT = DISPLAY_HEIGHT + 1;
        HANDLE_VBLANK_INTRS();
        return;
    }

    bool frameAvailable = TRUE;
    bool frameDrawn = false;

    TRACE("main loop start");
    while (isRunning) {
#ifndef __PSP__
        ProcessSDLEvents();
#endif

        if (!paused || stepOneFrame) {
#if PORT_HAS_OPTIONS
            double dt = fixedTimestep / (timeScale * Port_GameSpeed());
            {
                bool slow = (Port_GameSpeed() != 1.0);
                if (slow != sDbgMuted) {
                    sDbgMuted = slow;
                    if (slow) {
                        SDL_ClearQueuedAudio(1);
                        SDL_PauseAudio(1);
                    } else if (!speedUp) {
                        SDL_PauseAudio(0);
                    }
                }
            }
#else
            double dt = fixedTimestep / timeScale; // TODO: Fix speedup
#endif

            // don't accumulate time if we already requested a new frame
            // this frame cycle (emulates threaded sdl behavior)
            if (!newFrameRequested) {
                double deltaTime = 0;

                curGameTime = SDL_GetPerformanceCounter();
                if (stepOneFrame) {
                    deltaTime = dt;
                } else {
                    deltaTime = (double)((curGameTime - lastGameTime) / (double)SDL_GetPerformanceFrequency());
#if PORT_HAS_OPTIONS
                    if (gPortOptions.vsync && lastGameTime != 0) {
                        // With VSync the game's frames are counted in screen refreshes, not read off the
                        // clock: the time between two refreshes wobbles around 1/60 s, so the clock
                        // gave a refresh no frame now and then and two to the next (a stutter). On a
                        // 60 Hz screen it is now exactly one frame per refresh; on others a steady
                        // pattern (120 Hz: every second refresh, 144 Hz: five over twelve)
                        static double sRefresh = 1.0 / 60.0;
                        double per;
                        if (deltaTime < 0.25)
                            sRefresh = sRefresh * 0.95 + deltaTime * 0.05;
                        per = sRefresh / dt;
                        if (per > 0.92 && per < 1.08)
                            per = 1;
                        if (per > 4)
                            per = 4;
                        deltaTime = per * dt;
                    }
#endif
                    if (deltaTime > (dt * 5))
                        deltaTime = dt * 5;
                }
                lastGameTime = curGameTime;

                accumulator += deltaTime;
            } else {
                newFrameRequested = FALSE;
            }

            while (accumulator >= dt) {
                {
                    static unsigned sFr;
                    TRACE("frame %u task=%llx mode=%d paused=%d intr0=%llx intr1=%llx intr2=%llx intr3=%llx dispstat=%x", sFr++, gCurTask ? PortRva((const void *)gCurTask->main) : 0ULL, (int)gGameMode, (int)paused, (unsigned long long)(size_t)gIntrTable[0], (unsigned long long)(size_t)gIntrTable[1], (unsigned long long)(size_t)gIntrTable[2], (unsigned long long)(size_t)gIntrTable[3], (unsigned)REG_DISPSTAT);
                }
                TRACE("k0 getkeys");
                {
                    u16 kk_ = Platform_GetKeyInput();
                    TRACE("k6 got %x", (unsigned)kk_);
                    REG_KEYINPUT = KEYS_MASK ^ kk_;
                }
                TRACE("k7 stored fa=%d", (int)frameAvailable);
                if (frameAvailable) {
                    VDraw(sdlTexture);
                    TRACE("b vblank");
                    frameAvailable = FALSE;
                    frameDrawn = true;

                    HANDLE_VBLANK_INTRS();
                    TRACE("c vblank done");

                    accumulator -= dt;
                } else {
                    newFrameRequested = TRUE;
                    return;
                }
            }

            if (paused && stepOneFrame) {
                stepOneFrame = false;
            }
        }
#if PORT_HAS_OPTIONS
        else if (Port_MenuIsOpen()) {
            Port_MenuAudioTick(); // keep the music going while the stage is frozen
        }
#endif

        // present
#ifdef __PSP__
        // manual blit since SDL_RenderSetLogicalSize doesn't work on psp
        SDL_RenderCopy(sdlRenderer, sdlTexture, NULL, &pspDestRect);
        SDL_RenderPresent(sdlRenderer);
#else
        // always clear to black: the clear colour is whatever the last UI draw left set, which
        // showed up as an orange/white 1px column on the sides when the window is not an exact multiple
        SDL_SetRenderDrawColor(sdlRenderer, 0, 0, 0, 255);
        SDL_RenderClear(sdlRenderer);
#if PORT_HAS_OPTIONS
        TRACE("draw game");
        Port_DrawGame(sdlRenderer, sdlTexture);
        TRACE("draw ui");
        Port_DrawUI(sdlRenderer);
        TRACE("draw done");
#else
        SDL_RenderCopy(sdlRenderer, sdlTexture, NULL, NULL);
#endif

#if ENABLE_VRAM_VIEW
        VramDraw(vramTexture);
        SDL_RenderClear(vramRenderer);
        SDL_RenderCopy(vramRenderer, vramTexture, NULL, NULL);
#endif
#if !PORT_HAS_OPTIONS
        if (videoScaleChanged) {
            SDL_SetWindowSize(sdlWindow, DISPLAY_WIDTH * videoScale, DISPLAY_HEIGHT * videoScale);
            videoScaleChanged = false;
        }
#endif

#ifdef _WIN32
        sPortHeartbeat++;
#endif
        SDL_RenderPresent(sdlRenderer);
#if ENABLE_VRAM_VIEW
        SDL_RenderPresent(vramRenderer);
#endif
#if PORT_HAS_OPTIONS
        // VSync off: sleep until the next game frame is due instead of redrawing the same frame nonstop
        if (!gPortOptions.vsync) {
            Uint64 freq = SDL_GetPerformanceFrequency();
            double wait;

            if (!paused) {
                double dtNext = fixedTimestep / (timeScale * Port_GameSpeed());
                wait = dtNext - accumulator - (double)(SDL_GetPerformanceCounter() - lastGameTime) / (double)freq;
            } else {
                static Uint64 sLastPausedPresent = 0;
                Uint64 now = SDL_GetPerformanceCounter();
                wait = fixedTimestep - (double)(now - sLastPausedPresent) / (double)freq;
                sLastPausedPresent = now;
                if (wait < 0)
                    wait = 0;
                sLastPausedPresent += (Uint64)(wait * (double)freq);
            }
            // SDL_Delay can oversleep by about 1 ms, so leave that part to the next loop
            if (wait > 0.002)
                SDL_Delay((Uint32)((wait - 0.001) * 1000.0));
        }
#endif
#endif
    }

#if PORT_HAS_OPTIONS
    Port_Shutdown();
#endif
    CloseSaveFile();

    SDL_DestroyWindow(sdlWindow);
    SDL_Quit();
#ifdef __PSP__
    sceKernelExitGame();
#endif
    exit(0);
#undef HANDLE_VBLANK_INTRS
}

static void ReadSaveFile(char *path)
{
    extern const char *Port_DataFilePath(const char *name, char *out, size_t outSize);
    char full[1024];
    const char *where = Port_DataFilePath(path, full, sizeof(full));

    sSaveFile = (where != NULL) ? fopen(where, "r+b") : NULL;
    if (sSaveFile == NULL) {
        // play without saving instead of crashing
        memset(FLASH_BASE, 0xFF, sizeof(FLASH_BASE));
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_WARNING, "Sonic Advance 2 Redux",
                                 "The save file can't be opened or created, so progress won't be saved this session.\n\n"
                                 "Move the game to a folder you can write to, or check that sa2.sav isn't read-only "
                                 "or open in another program.",
                                 NULL);
        return;
    }

    fseek(sSaveFile, 0, SEEK_END);
    int fileSize = ftell(sSaveFile);
    fseek(sSaveFile, 0, SEEK_SET);

    // Only read as many bytes as fit inside the buffer
    // or as many bytes as are in the file
    int bytesToRead = (fileSize < sizeof(FLASH_BASE)) ? fileSize : sizeof(FLASH_BASE);

    int bytesRead = fread(FLASH_BASE, 1, bytesToRead, sSaveFile);

    // Fill the buffer if the savefile was just created or smaller than the buffer itself
    for (int i = bytesRead; i < sizeof(FLASH_BASE); i++) {
        FLASH_BASE[i] = 0xFF;
    }
}

static void StoreSaveFile()
{
    if (sSaveFile != NULL) {
        fseek(sSaveFile, 0, SEEK_SET);
        fwrite(FLASH_BASE, 1, sizeof(FLASH_BASE), sSaveFile);
        fflush(sSaveFile);
    }
}

void Platform_StoreSaveFile(void) { StoreSaveFile(); }

static void CloseSaveFile()
{
    if (sSaveFile != NULL) {
        fclose(sSaveFile);
    }
}

static u16 keys;

// Key mappings
#define KEY_A_BUTTON      SDLK_c
#define KEY_B_BUTTON      SDLK_x
#define KEY_START_BUTTON  SDLK_RETURN
#define KEY_SELECT_BUTTON SDLK_BACKSLASH
#define KEY_L_BUTTON      SDLK_s
#define KEY_R_BUTTON      SDLK_d
#define KEY_DPAD_UP       SDLK_UP
#define KEY_DPAD_DOWN     SDLK_DOWN
#define KEY_DPAD_LEFT     SDLK_LEFT
#define KEY_DPAD_RIGHT    SDLK_RIGHT

#define HANDLE_KEYUP(key)                                                                                                                  \
    case KEY_##key:                                                                                                                        \
        keys &= ~key;                                                                                                                      \
        break;

#define HANDLE_KEYDOWN(key)                                                                                                                \
    case KEY_##key:                                                                                                                        \
        keys |= key;                                                                                                                       \
        break;

#ifdef __PSP__
#define BTN_TRIANGLE 0
#define BTN_CIRCLE   1
#define BTN_CROSS    2
#define BTN_SQUARE   3
#define BTN_LTRIGGER 4
#define BTN_RTRIGGER 5
#define BTN_DOWN     6
#define BTN_LEFT     7
#define BTN_UP       8
#define BTN_RIGHT    9
#define BTN_SELECT   10
#define BTN_START    11

static u16 PollJoystickButtons(void)
{
    u16 newKeys = 0;
    if (joystick == NULL)
        return newKeys;

    SDL_JoystickUpdate();

    if (SDL_JoystickGetButton(joystick, BTN_CROSS))
        newKeys |= A_BUTTON;
    if (SDL_JoystickGetButton(joystick, BTN_CIRCLE))
        newKeys |= B_BUTTON;
    if (SDL_JoystickGetButton(joystick, BTN_SQUARE))
        newKeys |= B_BUTTON; // Square also B
    if (SDL_JoystickGetButton(joystick, BTN_START))
        newKeys |= START_BUTTON;
    if (SDL_JoystickGetButton(joystick, BTN_SELECT))
        newKeys |= SELECT_BUTTON;
    if (SDL_JoystickGetButton(joystick, BTN_LTRIGGER))
        newKeys |= L_BUTTON;
    if (SDL_JoystickGetButton(joystick, BTN_RTRIGGER))
        newKeys |= R_BUTTON;
    if (SDL_JoystickGetButton(joystick, BTN_UP))
        newKeys |= DPAD_UP;
    if (SDL_JoystickGetButton(joystick, BTN_DOWN))
        newKeys |= DPAD_DOWN;
    if (SDL_JoystickGetButton(joystick, BTN_LEFT))
        newKeys |= DPAD_LEFT;
    if (SDL_JoystickGetButton(joystick, BTN_RIGHT))
        newKeys |= DPAD_RIGHT;

    return newKeys;
}

#endif

u32 fullScreenFlags = 0;
static SDL_DisplayMode sdlDispMode = { 0 };

// PC-only sound effects for the Boss Rush test (mono 48 kHz signed 16-bit), mixed on top of the game audio
__asm__(".section .rdata,\"dr\"\n"
        ".global sPortDoorRaw\n"
        "sPortDoorRaw:\n"
        ".incbin \"data/port/door.raw\"\n"
        ".global sPortDoorRawEnd\n"
        "sPortDoorRawEnd:\n"
        ".byte 0\n"
        ".global sPortTapeRaw\n"
        "sPortTapeRaw:\n"
        ".incbin \"data/port/tape.raw\"\n"
        ".global sPortTapeRawEnd\n"
        "sPortTapeRawEnd:\n"
        ".byte 0\n"
        ".global sPortShadowRaw\n"
        "sPortShadowRaw:\n"
        ".incbin \"data/port/shadow.raw\"\n"
        ".global sPortShadowRawEnd\n"
        "sPortShadowRawEnd:\n"
        ".byte 0\n"
        ".text\n");
extern const char sPortDoorRaw[], sPortDoorRawEnd[], sPortTapeRaw[], sPortTapeRawEnd[], sPortShadowRaw[], sPortShadowRawEnd[];

#define SFX_VOICES 16
static struct {
    const s16 *data;
    int total;
    uint64_t pos; // 16.16 fixed point (64-bit: a long sound overflows 32 bits and would loop)
    unsigned step;
    int vol; // 0..256
    bool on;
} sVoice[SFX_VOICES];

void Port_PlaySfx(int id, int pitchPct, int volPct)
{
    const char *a = id == 0 ? sPortDoorRaw : id == 2 ? sPortShadowRaw : sPortTapeRaw, *b = id == 0 ? sPortDoorRawEnd : id == 2 ? sPortShadowRawEnd : sPortTapeRawEnd;
    for (int i = 0; i < SFX_VOICES; i++) {
        if (!sVoice[i].on) {
            sVoice[i].data = (const s16 *)a;
            sVoice[i].total = (int)((b - a) / 2);
            sVoice[i].pos = 0;
            sVoice[i].step = (unsigned)(65536 * pitchPct / 100);
            sVoice[i].vol = 256 * volPct / 100;
            sVoice[i].on = true;
            return;
        }
    }
}

void Port_PlayDoorSfx(void)
{
    Port_PlaySfx(0, 100, 80);
}

static bool AnySfx(void)
{
    for (int i = 0; i < SFX_VOICES; i++)
        if (sVoice[i].on)
            return true;
    return false;
}

static void MixSfx(s16 *buf, uint32_t samples)
{
    for (uint32_t i = 0; i + 1 < samples; i += 2) {
        int acc = 0;
        for (int k = 0; k < SFX_VOICES; k++) {
            if (!sVoice[k].on)
                continue;
            int idx = (int)(sVoice[k].pos >> 16);
            if (idx + 1 >= sVoice[k].total) {
                sVoice[k].on = false;
                continue;
            }
            {
                int f = (int)(sVoice[k].pos & 0xFFFF);
                int v = (sVoice[k].data[idx] * (65536 - f) + sVoice[k].data[idx + 1] * f) >> 16;
                acc += v * sVoice[k].vol >> 8;
            }
            sVoice[k].pos += sVoice[k].step;
        }
        {
            int l = buf[i] + acc, r = buf[i + 1] + acc;
            buf[i] = (s16)(l > 32767 ? 32767 : (l < -32768 ? -32768 : l));
            buf[i + 1] = (s16)(r > 32767 ? 32767 : (r < -32768 ? -32768 : r));
        }
    }
}

int Port_ExeMusicOn(void);
void Port_ExeMusicMix(short *buf, unsigned samples);

void Platform_QueueAudio(const s16 *data, uint32_t bytesCount)
{
    static s16 sMix[32768];

    if (headless) {
        return;
    }
    // Reset the audio buffer if we are 10 frames out of sync
    // If this happens it suggests there was some OS level lag
    // in playing audio. The queue length should remain stable at < 10 otherwise
    if (SDL_GetQueuedAudioSize(1) > (bytesCount * 10)) {
        SDL_ClearQueuedAudio(1);
    }

    if ((AnySfx() || Port_ExeMusicOn()) && bytesCount <= sizeof(sMix)) {
        memcpy(sMix, data, bytesCount);
        if (AnySfx())
            MixSfx(sMix, bytesCount / 2);
        Port_ExeMusicMix(sMix, bytesCount / 2);
        data = sMix;
    }
    SDL_QueueAudio(1, data, bytesCount);
    // printf("Queueing %d\n, QueueSize %d\n", bytesCount, SDL_GetQueuedAudioSize(1));
}

void ProcessSDLEvents(void)
{
    SDL_Event event;

    while (SDL_PollEvent(&event)) {
        SDL_Keycode keyCode = event.key.keysym.sym;
        Uint16 keyMod = event.key.keysym.mod;

        switch (event.type) {
            case SDL_QUIT:
                isRunning = false;
                break;
            case SDL_KEYUP:
#if PORT_HAS_OPTIONS
                keys &= ~Port_KeyMask(event.key.keysym.sym);
#endif
                switch (event.key.keysym.sym) {
#if !PORT_HAS_OPTIONS
                    HANDLE_KEYUP(A_BUTTON)
                    HANDLE_KEYUP(B_BUTTON)
                    HANDLE_KEYUP(START_BUTTON)
                    HANDLE_KEYUP(SELECT_BUTTON)
                    HANDLE_KEYUP(L_BUTTON)
                    HANDLE_KEYUP(R_BUTTON)
                    HANDLE_KEYUP(DPAD_UP)
                    HANDLE_KEYUP(DPAD_DOWN)
                    HANDLE_KEYUP(DPAD_LEFT)
                    HANDLE_KEYUP(DPAD_RIGHT)
#endif
                    case SDLK_SPACE:
                        if (speedUp) {
                            speedUp = false;
                            timeScale = 1.0;
                            SDL_ClearQueuedAudio(1);
                            SDL_PauseAudio(0);
                        }
                        break;
                }
                break;
            case SDL_KEYDOWN:
#if PORT_HAS_OPTIONS
                if (Port_MenuIsOpen()) {
                    Port_MenuKeyDown(keyCode, keyMod);
                    break;
                }
                if (keyCode == SDLK_ESCAPE || keyCode == SDLK_F1) {
                    Port_OpenOptionsMenu();
                    break;
                }
                if (keyCode == SDLK_RETURN && (keyMod & KMOD_ALT)) {
                    Port_ToggleFullscreen();
                } else
#else
                if (keyCode == SDLK_RETURN && (keyMod & KMOD_ALT)) {
                    fullScreenFlags ^= SDL_WINDOW_FULLSCREEN_DESKTOP;
                    if (fullScreenFlags & SDL_WINDOW_FULLSCREEN_DESKTOP) {
                        SDL_GetWindowDisplayMode(sdlWindow, &sdlDispMode);
                        preFullscreenVideoScale = videoScale;
                    } else {
                        SDL_SetWindowDisplayMode(sdlWindow, &sdlDispMode);
                        videoScale = preFullscreenVideoScale;
                    }
                    SDL_SetWindowFullscreen(sdlWindow, fullScreenFlags);

                    SDL_SetWindowSize(sdlWindow, DISPLAY_WIDTH * videoScale, DISPLAY_HEIGHT * videoScale);
                    videoScaleChanged = FALSE;
                } else
#endif
                {
#if PORT_HAS_OPTIONS
                    keys |= Port_KeyMask(event.key.keysym.sym);
#endif
                    switch (event.key.keysym.sym) {
#if !PORT_HAS_OPTIONS
                        HANDLE_KEYDOWN(A_BUTTON)
                        HANDLE_KEYDOWN(B_BUTTON)
                        HANDLE_KEYDOWN(START_BUTTON)
                        HANDLE_KEYDOWN(SELECT_BUTTON)
                        HANDLE_KEYDOWN(L_BUTTON)
                        HANDLE_KEYDOWN(R_BUTTON)
                        HANDLE_KEYDOWN(DPAD_UP)
                        HANDLE_KEYDOWN(DPAD_DOWN)
                        HANDLE_KEYDOWN(DPAD_LEFT)
                        HANDLE_KEYDOWN(DPAD_RIGHT)
#endif
                        case SDLK_r:
                            if (PORT_DBG_KEYS() && (event.key.keysym.mod & (KMOD_LCTRL | KMOD_RCTRL))) {
                                DoSoftReset();
                            }
                            break;
                        case SDLK_p:
                            if (PORT_DBG_KEYS() && (event.key.keysym.mod & (KMOD_LCTRL | KMOD_RCTRL))) {
                                paused = !paused;
                            }
                            break;
                        case SDLK_SPACE:
                            if (PORT_DBG_KEYS() && !speedUp) {
                                speedUp = true;
                                timeScale = SPEEDUP_SCALE;
                                SDL_PauseAudio(1);
                            }
                            break;
                        case SDLK_F5:
                            Port_BossKillRequest();
                            break;
                        case SDLK_F10:
                            if (!PORT_DBG_KEYS())
                                break;
                            paused = true;
                            stepOneFrame = true;
                            break;
                    }
                }
                break;
#if PORT_HAS_OPTIONS
            case SDL_CONTROLLERDEVICEADDED:
                if (sController == NULL)
                    sController = SDL_GameControllerOpen(event.cdevice.which);
                break;
            case SDL_CONTROLLERDEVICEREMOVED:
                if (sController != NULL && event.cdevice.which == SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(sController))) {
                    SDL_GameControllerClose(sController);
                    sController = NULL;
                    padKeys = 0;
                    stickKeys = 0;
                }
                break;
            case SDL_CONTROLLERBUTTONDOWN:
            case SDL_CONTROLLERBUTTONUP: {
                bool down = (event.type == SDL_CONTROLLERBUTTONDOWN);
                SDL_GameControllerButton btn = (SDL_GameControllerButton)event.cbutton.button;
                u16 mask = 0;

                if (down && Port_MenuIsOpen()) {
                    Port_MenuPadButton(btn);
                    break;
                }

                mask = Port_PadMask((int)btn);
                switch (btn) {
                    case SDL_CONTROLLER_BUTTON_GUIDE:
                        if (down && gPortOptions.menuButton == 0)
                            Port_OpenOptionsMenu();
                        break;
#if SDL_VERSION_ATLEAST(2, 0, 14)
                    case SDL_CONTROLLER_BUTTON_TOUCHPAD:
                        if (down)
                            Port_OpenOptionsMenu();
                        break;
#endif
                    default: break;
                }
                // SELECT, or SELECT held with START, can open the menu instead (some handhelds keep GUIDE for themselves)
                if (down && sController != NULL &&
                    ((gPortOptions.menuButton == 1 && btn == SDL_CONTROLLER_BUTTON_BACK) ||
                     (gPortOptions.menuButton == 2 &&
                      ((btn == SDL_CONTROLLER_BUTTON_START && SDL_GameControllerGetButton(sController, SDL_CONTROLLER_BUTTON_BACK)) ||
                       (btn == SDL_CONTROLLER_BUTTON_BACK && SDL_GameControllerGetButton(sController, SDL_CONTROLLER_BUTTON_START)))))) {
                    padKeys &= ~(Port_PadMask(SDL_CONTROLLER_BUTTON_BACK) | Port_PadMask(SDL_CONTROLLER_BUTTON_START));
                    Port_OpenOptionsMenu();
                    break;
                }

                if (down)
                    padKeys |= mask;
                else
                    padKeys &= ~mask;
            } break;
            case SDL_CONTROLLERAXISMOTION:
                if (event.caxis.axis == SDL_CONTROLLER_AXIS_TRIGGERLEFT || event.caxis.axis == SDL_CONTROLLER_AXIS_TRIGGERRIGHT) {
                    static bool trigDown[2] = { false, false };
                    int ti = (event.caxis.axis == SDL_CONTROLLER_AXIS_TRIGGERRIGHT) ? 1 : 0;
                    bool nowDown = event.caxis.value > 16000;
                    if (nowDown != trigDown[ti]) {
                        u16 tm = Port_PadMask(100 + ti);
                        trigDown[ti] = nowDown;
                        if (nowDown && Port_MenuIsOpen())
                            Port_MenuPadButton(100 + ti);
                        else if (nowDown)
                            padKeys |= tm;
                        else
                            padKeys &= ~tm;
                    }
                } else if (event.caxis.axis == SDL_CONTROLLER_AXIS_LEFTX) {
                    stickKeys &= ~(DPAD_LEFT | DPAD_RIGHT);
                    if (event.caxis.value < -16000)
                        stickKeys |= DPAD_LEFT;
                    else if (event.caxis.value > 16000)
                        stickKeys |= DPAD_RIGHT;
                } else if (event.caxis.axis == SDL_CONTROLLER_AXIS_LEFTY) {
                    stickKeys &= ~(DPAD_UP | DPAD_DOWN);
                    if (event.caxis.value < -16000)
                        stickKeys |= DPAD_UP;
                    else if (event.caxis.value > 16000)
                        stickKeys |= DPAD_DOWN;
                }
                break;
#endif
            case SDL_WINDOWEVENT:
                if (event.window.event == SDL_WINDOWEVENT_SIZE_CHANGED) {
                    unsigned int w = event.window.data1;
                    unsigned int h = event.window.data2;

                    videoScale = 0;
                    if (w / DISPLAY_WIDTH > videoScale)
                        videoScale = w / DISPLAY_WIDTH;
                    if (h / DISPLAY_HEIGHT > videoScale)
                        videoScale = h / DISPLAY_HEIGHT;
                    if (videoScale < 1)
                        videoScale = 1;

#if !PORT_HAS_OPTIONS
                    videoScaleChanged = true;
#endif
                }
                break;
        }
    }
}

u16 Platform_GetKeyInput(void)
{
#ifdef _WIN32
    SharedKeys gamepadKeys = GetXInputKeys();

    TRACE("k1 xinput done");
    speedUp = (gamepadKeys & KEY_SPEEDUP) ? true : false;

    {
        static int sPauseState = -1;
        int want;
        if (speedUp) {
            timeScale = SPEEDUP_SCALE;
            want = 1;
        } else {
            timeScale = 1.0f;
#if PORT_HAS_OPTIONS
            want = sDbgMuted ? -2 : 0;
#else
            want = 0;
#endif
        }
        if (want != -2 && want != sPauseState) {
            TRACE("k2 pause %d", want);
            SDL_PauseAudio(want);
            TRACE("k3 pause done");
            sPauseState = want;
        }
    }

#if PORT_HAS_OPTIONS
    TRACE("k4 before menu");
    if (Port_MenuIsOpen())
        return 0; // the menu owns the input
    TRACE("k5 keys=%x pad=%x gp=%x", (unsigned)keys, (unsigned)padKeys, (unsigned)gamepadKeys);
    return gamepadKeys | keys | padKeys | stickKeys;
#else
    return (gamepadKeys != 0) ? gamepadKeys : keys;
#endif
#endif

#ifdef __PSP__
    return keys | PollJoystickButtons();
#endif

#if PORT_HAS_OPTIONS
    if (Port_MenuIsOpen())
        return 0; // the menu owns the input
    return keys | padKeys | stickKeys;
#else
    return keys;
#endif
}

#if ENABLE_VRAM_VIEW
void VramDraw(SDL_Texture *texture)
{
    memset(vramBuffer, 0, sizeof(vramBuffer));
    gpsp_draw_vram_view(vramBuffer);
    SDL_UpdateTexture(texture, NULL, vramBuffer, VRAM_VIEW_WIDTH * sizeof(Uint16));
}
#endif

void VDraw(SDL_Texture *texture)
{
#if PORT_HAS_OPTIONS
    extern void Port_PreDraw(void);
    Port_ShadowPrepare();
    Port_PreDraw();
#endif
    gpsp_draw_frame(gameImage);
#if PORT_HAS_OPTIONS
    Port_BrCompose(gameImage);
    Port_MpCompose(gameImage);
    Port_OptionsCompose(gameImage);
    SDL_UpdateTexture(texture, NULL, Port_ProcessFrame(gameImage), DISPLAY_WIDTH * sizeof(Uint16));
    Port_FrameTick();
#else
    SDL_UpdateTexture(texture, NULL, gameImage, DISPLAY_WIDTH * sizeof(Uint16));
#endif
    REG_VCOUNT = DISPLAY_HEIGHT + 1; // prep for being in VBlank period
}
