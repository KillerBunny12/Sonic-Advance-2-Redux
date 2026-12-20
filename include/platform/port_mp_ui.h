#ifndef GUARD_PORT_MP_UI_H
#define GUARD_PORT_MP_UI_H

// PC port only: the multiplayer menus, drawn into the game picture (src/platform/pret_sdl/port_mp_ui.c).
// Call one of these every frame the screen is up; the picture is drawn by Port_MpCompose after the GBA layers.
// code: 4 entries, 0-3 = square, triangle, circle, star (the room code alphabet), -1 = empty
// status: 0 nothing, 1 CREATING THE ROOM, 2 CONNECTING (a box in the bottom right corner)
void Port_MpVs(int sel, int t); // sel 0 HOST, 1 JOIN; t: frames since the page came in, < 0 draws nothing
void Port_MpMode(int sel);      // 0 RACE, 1 STORY
void Port_MpRoom(const signed char *code, int storyMode, int status, int secs); // secs < 0: no countdown
void Port_MpEnter(const signed char *code, int cursor);
void Port_MpSearch(const signed char *code, int dots, int status);
void Port_MpError(const char *title, const char *line1, const char *line2);
void Port_MpCongrats(int chr1, int chr2, int showStart, int t);
void Port_MpSpectating(void);
void Port_MpCompose(unsigned short *frame);

#endif // GUARD_PORT_MP_UI_H
