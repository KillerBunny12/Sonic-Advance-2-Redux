#ifndef GUARD_BOSS_RUSH_RUN_H
#define GUARD_BOSS_RUSH_RUN_H

#include "global.h"

// PC port only: the actual Boss Rush run (a chain of boss fights with the menu settings).
extern bool8 gBossRushActive;

void BossRushQuit(void);          // pause menu Exit during a run: back to the Boss Rush menu
void BossRushStartExe(void);   // the SONIC.EXE easter egg fight
void BossRushStart(void);      // begin a run with the settings from the menu
bool32 BossRushOnBossDone(void); // called when a boss is beaten; returns TRUE if the run took over
bool32 BossRushOnDeath(void);    // called when the player dies; returns TRUE if the run took over
bool32 BossRushNoStageRings(void);
int BossRushChancesLeft(void); // -1 = infinite
void BossRushForceWin(void); // debug F5 during a run: skip to the next boss

#endif
