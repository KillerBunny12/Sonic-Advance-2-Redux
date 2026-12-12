#include <SDL.h>
#include "global.h"
#include "core.h"
#include "gba/defines.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
extern SDL_Renderer *sdlRenderer;
struct Cmd { int frame; char act[16]; char arg[96]; };
static struct Cmd cmds[2048];
static int ncmd = 0, idx = 0, frameNo = 0, loaded = 0;
static char shotName[128] = "";
static void Load(void){ const char *path=getenv("SA2_TEST_SCRIPT"); FILE *f; char line[256]; loaded=1; if(!path)return; f=fopen(path,"r"); if(!f)return;
 while(fgets(line,sizeof line,f)&&ncmd<2048){ struct Cmd*c=&cmds[ncmd]; c->arg[0]=0; if(sscanf(line,"%d %15s %95s",&c->frame,c->act,c->arg)>=2)ncmd++; } fclose(f); }
static void PushKey(const char *name,int down){ SDL_Event e; SDL_Keycode k=SDL_GetKeyFromName(name); memset(&e,0,sizeof e);
 e.type=down?SDL_KEYDOWN:SDL_KEYUP; e.key.state=down?SDL_PRESSED:SDL_RELEASED; e.key.keysym.sym=k; e.key.keysym.scancode=SDL_GetScancodeFromKey(k); SDL_PushEvent(&e); }
void TestHarness_Frame(void){ if(!loaded)Load(); frameNo++;
 while(idx<ncmd&&cmds[idx].frame<=frameNo){ struct Cmd*c=&cmds[idx++];
  if(!strcmp(c->act,"down"))PushKey(c->arg,1); else if(!strcmp(c->act,"up"))PushKey(c->arg,0);
  else if(!strcmp(c->act,"shot"))snprintf(shotName,sizeof shotName,"%s",c->arg);
  else if(!strcmp(c->act,"vram")){ u16*m=(u16*)BG_SCREEN_ADDR((gBgCntRegs[0]>>8)&0x3F); int r,k; printf("cnt0=%04x cnt2=%04x disp=%04x\n",gBgCntRegs[0],gBgCntRegs[2],gDispCnt); for(r=0;r<4;r++){ for(k=0;k<36;k++) printf("%04x ",m[r*32+(k<32?k:1024-32+k)]); printf("\n"); } }
  else if(!strcmp(c->act,"quit")){SDL_Event e;memset(&e,0,sizeof e);e.type=SDL_QUIT;SDL_PushEvent(&e);} } }
void TestHarness_BeforePresent(void){ if(shotName[0]){ int w,h; SDL_Surface*s; SDL_GetRendererOutputSize(sdlRenderer,&w,&h);
 s=SDL_CreateRGBSurfaceWithFormat(0,w,h,32,SDL_PIXELFORMAT_ARGB8888); SDL_RenderReadPixels(sdlRenderer,NULL,SDL_PIXELFORMAT_ARGB8888,s->pixels,s->pitch); SDL_SaveBMP(s,shotName); SDL_FreeSurface(s); shotName[0]=0; } }
