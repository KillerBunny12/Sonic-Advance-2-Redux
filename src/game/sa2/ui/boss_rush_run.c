#include "global.h"
#include "core.h"
#include "task.h"
#include "sprite.h"
#include "background.h"
#include "flags.h"

#include "game/globals.h"
#include "game/shared/stage/stage.h"
#include "game/sa2/ui/boss_rush_menu.h"
#include "game/sa2/ui/boss_rush_run.h"
#include "game/sa2/stage/bosses/boss_exe.h"
#include "lib/m4a/m4a.h"

#include "constants/zones.h"
#include "constants/sa2/songs.h"
#include "constants/sa2/characters.h"
#include "platform/port_options.h"
#include "platform/port_bossrush_ui.h"

extern u8 gBossRushCharacter, gBossRushChances, gBossRushRings, gBossRushMode;

bool8 gBossRushActive = FALSE;
unsigned char gPortExeLaunch = 0; // set only by LaunchCurrent while the SONIC.EXE run is the active one
static bool8 sExeRun;

#define BR_MAX_STAGES 9

static s8 sStage;        // index in the boss chain
static s16 sChances;     // attempts left, -1 = infinite
static u16 sCarryRings;  // rings the next boss starts with
static u32 sTotalFrames; // total time of the run (60 fps)
static u8 sChar;
static u8 sNumStages;
static u8 sLevels[BR_MAX_STAGES];
static bool8 sPendingNext; // advance task: TRUE = next boss, FALSE = retry
static bool8 sPendingEnd;
static u8 sWait;
static bool8 sBusy;

static u16 sBossDownFrames;

// Safety net: once the boss is down (the stage turns its timer off) the run moves on by itself
// after the defeat scene, even if the boss's own ending never gets to the results screen.
static void Task_Watch(void)
{
    Port_BossRushChancesHud(sChances);
    Port_BossRushTimeHud((int)(((sBusy ? 0 : gCourseTime) + sTotalFrames) * 100u / 60u));
    if (!gBossRushActive || sBusy)
        return;
    if (gCurrentLevel == LEVEL_INDEX(ZONE_FINAL, ACT_XX_FINAL_ZONE))
        return;
    if (gStageFlags & STAGE_FLAG__TURN_OFF_TIMER) {
        if (++sBossDownFrames > 150)
            BossRushOnBossDone();
    } else {
        sBossDownFrames = 0;
    }
}

// The previous boss leaves the display in its own state (HBlank effects, windows, blending, half-written
// background tiles...). Coming from a menu the game cleans all that, so clean it here as well.
static void ResetDisplayState(void)
{
    int i;
    gFlags &= ~FLAGS_EXECUTE_HBLANK_COPY;
    gHBlankCopyTarget = NULL;
    gHBlankCopySize = 0;
    gNumHBlankCallbacks = 0;
    gNumHBlankIntrs = 0;
    for (i = 0; i < 6; i++)
        gWinRegs[i] = 0;
    gBldRegs.bldCnt = 0;
    gBldRegs.bldAlpha = 0;
    gBldRegs.bldY = 0;
    gMosaicReg = 0;
    for (i = 0; i < NUM_BACKGROUNDS; i++) {
        gBgScrollRegs[i][0] = 0;
        gBgScrollRegs[i][1] = 0;
    }
    CpuFill32(0, (void *)BG_VRAM, BG_VRAM_SIZE);
}

static void LaunchCurrent(void)
{
    TasksDestroyAll();
    PAUSE_BACKGROUNDS_QUEUE();
    gBgSpritesCount = 0;
    PAUSE_GRAPHICS_QUEUE();
    gGameStageTask = NULL;
    ResetDisplayState();

    // the Final Zone and True Area 53 are not part of boss time attack: they only work as normal single-player stages
    gGameMode = (ACT_INDEX(sLevels[sStage]) == ACT_BOSS && LEVEL_TO_ZONE(sLevels[sStage]) != ZONE_FINAL) ? GAME_MODE_BOSS_TIME_ATTACK
                                                                                                    : GAME_MODE_SINGLE_PLAYER;
    gStageFlags &= ~STAGE_FLAG__TURN_OFF_TIMER;
    sBossDownFrames = 0;
    gStageFlags &= ~STAGE_FLAG__TURN_OFF_TIMER;
    sBossDownFrames = 0;
    gPortExeLaunch = sExeRun;
    gSelectedCharacter = sChar;
    gCurrentLevel = sLevels[sStage];
    ApplyGameStageSettings();
    GameStageStart();
    gDifficultyLevel = DIFFICULTY_NORMAL;
    // Super Sonic (True Area 53) always starts with the normal ring count
    if (gCurrentLevel != LEVEL_INDEX(ZONE_FINAL, ACT_TRUE_AREA_53))
        gRingCount = sCarryRings;
    TaskCreate(Task_Watch, 0, 0xFF01, 0, NULL);
}

static void ExitToMenu(void)
{
    sExeRun = FALSE;
    gBossRushActive = FALSE;
    gBossRushExe = FALSE;
    TasksDestroyAll();
    PAUSE_BACKGROUNDS_QUEUE();
    gBgSpritesCount = 0;
    PAUSE_GRAPHICS_QUEUE();
    gGameStageTask = NULL;
    gGameMode = GAME_MODE_SINGLE_PLAYER;
    CreateBossRushMenu();
}

static bool8 sResultWon, sResultRecord;
static int sResultBest, sResultRank;
static u16 sResultT;

static void Task_Result(void)
{
    int cs = (int)((sTotalFrames * 100u) / 60u);
    // PRESS START shows after a second and a half, then blinks
    int showStart = sResultT > 90 && ((sResultT / 30) & 1) == 0;
    if (sResultWon)
        Port_BrWin(gBossRushCharacter, cs, sResultRank, sResultRecord, sResultBest, showStart);
    else
        Port_BrLose(gBossRushCharacter, sStage < 0 ? 0 : sStage, sNumStages, showStart);
    gPortWideScreen = 1;
    Port_MenuFade(0);
    sResultT++;
    // longer victory music: the final fanfare, then the ending theme
    if (sResultWon && sResultT == 480)
        m4aSongNumStart(MUS_FINAL_ENDING);
    if (sResultT > 90 && (gPressedKeys & (A_BUTTON | START_BUTTON))) {
        m4aMPlayAllStop();
        ExitToMenu();
    }
}

static void FinishRun(bool32 won)
{
    if (gBossRushExe) {
        // SONIC.EXE easter egg: no results screen or leaderboard, straight back to the menu
        gBossRushExe = FALSE;
        sExeRun = FALSE;
        m4aMPlayAllStop();
        ExitToMenu();
        return;
    }
    int cs = (int)((sTotalFrames * 100u) / 60u);
    int best = Port_BossRushBest();

    sResultWon = won;
    sResultRecord = FALSE;
    sResultRank = 0;
    if (won) {
        int rank = Port_BossRushAddTime(cs, gBossRushCharacter, gBossRushMode);
        sResultRank = rank + 1; // 1 = the best time; 0 when it did not make the top 10
        if (rank == 0) {
            sResultRecord = TRUE;
            best = cs;
        }
    }
    sResultBest = best;
    sResultT = 0;
    gBossRushActive = FALSE;
    TasksDestroyAll();
    PAUSE_BACKGROUNDS_QUEUE();
    gBgSpritesCount = 0;
    PAUSE_GRAPHICS_QUEUE();
    gGameStageTask = NULL;
    ResetDisplayState();
    m4aMPlayAllStop();
    m4aSongNumStart(won ? MUS_FINAL_CLEAR : MUS_GAME_OVER);
    TaskCreate(Task_Result, 0, 0xFF01, 0, NULL);
}

static void Task_Advance(void)
{
    if (sWait < 40) {
        Port_MenuFade(++sWait * 255 / 40);
        return;
    }
    sBusy = FALSE;
    if (sPendingEnd) {
        FinishRun(sStage >= (s8)sNumStages);
        return;
    }
    LaunchCurrent();
}

static void CreateAdvanceTask(void)
{
    sWait = 0;
    sBusy = TRUE;
    TaskCreate(Task_Advance, 0, 0xFF00, 0, NULL);
}

void BossRushStart(void)
{
    u8 n = 0;
    int z;
    static const u8 chars[5] = { CHARACTER_SONIC, CHARACTER_TAILS, CHARACTER_KNUCKLES, CHARACTER_AMY, CHARACTER_SONIC };

    {
        extern unsigned char gPortExeBossCam;
        gBossRushExe = FALSE; // regular Boss Rush: never the SONIC.EXE fight
        sExeRun = FALSE;
        gPortExeBossCam = 0;
    }
    {
        extern u8 gPortCloneSonic;
        gPortCloneSonic = (gBossRushCharacter == 4); // SHADOW = the Sonic clone
    }
    sChar = chars[gBossRushCharacter > 4 ? 0 : gBossRushCharacter];
    for (z = ZONE_1; z <= ZONE_7; z++)
        sLevels[n++] = LEVEL_INDEX(z, ACT_BOSS);
    sLevels[n++] = LEVEL_INDEX(ZONE_FINAL, ACT_XX_FINAL_ZONE);
    // True Area 53 is Super Sonic's fight: only Sonic gets it, not SHADOW
    if (sChar == CHARACTER_SONIC && gBossRushCharacter != 4)
        sLevels[n++] = LEVEL_INDEX(ZONE_FINAL, ACT_TRUE_AREA_53);
    sNumStages = n;
    sStage = 0;
    sTotalFrames = 0;
    sPendingEnd = FALSE;
    sBusy = FALSE;
    sChances = (gBossRushChances == 0) ? 1 : (gBossRushChances == 1) ? 3 : (gBossRushChances == 2) ? 5 : -1;
    sCarryRings = (gBossRushRings == 2) ? 20 : (gBossRushRings == 3) ? 50 : 0;
    gBossRushActive = TRUE;
    LaunchCurrent();
}

// Pause menu "Exit" during a Boss Rush (or the SONIC.EXE fight): straight back to the Boss Rush menu
// (the vanilla Time Attack lobby it used to open does not work for these runs)
void BossRushQuit(void)
{
    sExeRun = FALSE;
    gBossRushExe = FALSE;
    TasksDestroyAll();
    ResetDisplayState();
    m4aMPlayAllStop();
    Port_MenuFade(0);
    ExitToMenu();
}

void BossRushStartExe(void)
{
#if !PORT_SONIC_EXE
    return;
#endif
    { extern u8 gPortCloneSonic; gPortCloneSonic = 0; }
    sChar = CHARACTER_SONIC;
    sLevels[0] = LEVEL_INDEX(ZONE_1, ACT_BOSS);
    sNumStages = 1;
    sStage = 0;
    sTotalFrames = 0;
    sPendingEnd = FALSE;
    sBusy = FALSE;
    sChances = -1;
    sCarryRings = 30;
    gBossRushExe = TRUE;
    sExeRun = TRUE;
    gBossRushActive = TRUE;
    {
        extern int Port_ExeMusicLoad(void);
        Port_ExeMusicLoad(); // decode the fight music now, behind the loading screen
    }
    m4aMPlayAllStop(); // the menu music must not carry over to the loading screen
    LaunchCurrent();
}

bool32 BossRushOnBossDone(void)
{
    if (!gBossRushActive || sBusy)
        return gBossRushActive;
    sTotalFrames += gCourseTime;
    if (gBossRushRings >= 2) {
        sCarryRings = gRingCount;
    }
    sStage++;
    sPendingEnd = (sStage >= (s8)sNumStages);
    CreateAdvanceTask();
    return TRUE;
}

bool32 BossRushOnDeath(void)
{
    if (!gBossRushActive || sBusy)
        return gBossRushActive;
    sTotalFrames += gCourseTime;
    if (sChances > 0)
        sChances--;
    sPendingEnd = (sChances == 0);
    CreateAdvanceTask();
    return TRUE;
}

bool32 BossRushNoStageRings(void)
{
    return gBossRushActive && gBossRushRings != 0 && gCurrentLevel != LEVEL_INDEX(ZONE_FINAL, ACT_TRUE_AREA_53);
}

void BossRushForceWin(void)
{
    if (gBossRushActive && !sBusy)
        BossRushOnBossDone();
}

int BossRushChancesLeft(void) { return sChances; }
