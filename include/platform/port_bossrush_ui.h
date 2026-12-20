#ifndef GUARD_PORT_BOSSRUSH_UI_H
#define GUARD_PORT_BOSSRUSH_UI_H

// PC port only: the Boss Rush screens, drawn into the game picture (src/platform/pret_sdl/port_bossrush_ui.c).
// Call one of these every frame the screen is up; the picture is drawn by Port_BrCompose after the GBA layers.
// t: frames since the page came in (drives its intro animation); main page: t < 0 draws nothing (the band sweeps in)
void Port_BrMain(int cursor, int items, int bestCs, int t);
void Port_BrSetup(int cursor, int chr, int mode, int chances, int rings, int t);
void Port_BrRecords(int n, const int *cs, const int *chr, int t);
void Port_BrWin(int chr, int cs, int rank, int record, int bestCs, int showStart); // rank: 1 = best
void Port_BrLose(int chr, int done, int total, int showStart); // bosses beaten out of total
int Port_BrActive(void);
void Port_BrCompose(unsigned short *frame);

#endif // GUARD_PORT_BOSSRUSH_UI_H
