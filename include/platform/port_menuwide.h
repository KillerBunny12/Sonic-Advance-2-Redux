#ifndef GUARD_PORT_MENUWIDE_H
#define GUARD_PORT_MENUWIDE_H

// Widescreen helper for the multiplayer menus: rebuilds a 30x(n) tile map as a regular GBA
// 512x256 layout (two 32x32 screen blocks side by side) that covers the whole 426px view.
// Left/right ends are kept, the middle repeats, so capsules and boxes simply get longer.
#include "global.h"

#define PORT_MW_COLS 64
#define PORT_MW_VIEW_COLS 54

// rowMode: 0 = rows beyond the source are empty, 1 = checker (rows >= 8 repeat every 4),
//          2 = zigzag (rows repeat every 4 starting at source row 20), 3 = always row 0
// L/R: source columns kept on each end. P: period of the repeated middle. shift >= 0 means the
//      whole map is moved right by `shift` columns (the left is filled with column 0).
static inline void PortMenuWide_Build(u16 *blockA, const u16 *map, int sw, int sh, int L, int R, int P, int shift,
                                      int rowMode)
{
    int r, c;
    for (r = 0; r < 32; r++) {
        int sr;
        switch (rowMode) {
            case 1:
                sr = (r < 20) ? r : 8 + ((r - 8) % 4);
                break;
            case 2:
                sr = 20 + (r % 4);
                break;
            case 3:
                sr = 0;
                break;
            default:
                sr = (r < sh) ? r : -1;
                break;
        }
        for (c = 0; c < PORT_MW_COLS; c++) {
            int sc;
            u16 v;
            if (shift >= 0) {
                sc = c - shift;
                if (sc < 0)
                    sc = 0;
                if (sc > sw - 1)
                    sc = sw - 1;
            } else if (c < L) {
                sc = c;
            } else if (c >= PORT_MW_VIEW_COLS - R) {
                sc = sw - R + (c - (PORT_MW_VIEW_COLS - R));
                if (sc > sw - 1)
                    sc = sw - 1;
            } else {
                sc = L + ((c - L) % P);
            }
            v = (sr < 0) ? 0 : map[sr * sw + sc];
            blockA[((c >= 32) ? 1024 : 0) + r * 32 + (c & 31)] = v;
        }
    }
}

#endif
