#include "global.h"
#include "game/shared/stage/stage.h"

#if PORTABLE
#include <string.h>
#include <stdio.h>
char *getenv(const char *);
#include "core.h"
#include "flags.h"
#include "task.h"
#include "sprite.h"
#include "background.h"
#include "lib/m4a/m4a.h"
#include "game/sa2/multiplayer/online_menu.h"
#include "game/sa2/multiplayer/mode_select.h"
#include "game/sa2/stage/screen_fade.h"
#include "constants/sa2/songs.h"
#include "constants/sa2/tilemaps.h"
#include "platform/port_options.h"
#include "platform/port_mp_ui.h"
#include "platform/port_net.h"
#include "multi_sio.h"
#include "game/sa2/multiplayer/multipak_connection.h"

// Room codes: 4 shapes. On the network they travel as the letters A..D: A square, B triangle, C circle, D star.
static const char sAlphabet[] = "ABCD";
#define ALPHABET_LEN 4

#define MODE_HOST   0
#define MODE_ENTER  1
#define MODE_SEARCH 2
#define MODE_PICK   3
#define MODE_CONGRATS 4

#define SLOT_BASE 20

char gOnlineRoomCode[ONLINE_CODE_LEN + 1];
u8 gOnlineStoryMode = 0;
u8 gOnlineBossPick = 0;

struct OnlineScreen {
    Background bg;
    ScreenFade fade;
    u8 mode;
    s8 chars[ONLINE_CODE_LEN]; // index into sAlphabet, -1 = empty
    u8 cursor;
    u16 timer;
};

static void Task_OnlineMain(void);

static void SetupChaoScreen(struct OnlineScreen *scr)
{
    Background *background;
    ScreenFade *fade;

    gDispCnt = 0x1141;
    gBgCntRegs[0] = 0x1401;
    gBgScrollRegs[0][0] = 0;
    gBgScrollRegs[0][1] = 0;
    gBgScrollRegs[1][0] = 0;
    gBgScrollRegs[1][1] = 0;

    fade = &scr->fade;
    fade->window = 1;
    fade->brightness = 0;
    fade->flags = 2;
    fade->speed = 0x100;
    fade->bldCnt = 0x3FFF;
    fade->bldAlpha = 0;
    UpdateScreenFade(fade);

    background = &scr->bg;
    background->graphics.dest = (void *)BG_SCREEN_ADDR(0);
    background->graphics.anim = 0;
    background->layoutVram = (void *)BG_SCREEN_ADDR(20);
    background->unk18 = 0;
    background->unk1A = 0;
    background->tilemapId = TM_MP_WAIT_CONNECTION;
    background->unk1E = 0;
    background->unk20 = 0;
    background->unk22 = 0;
    background->unk24 = 0;
    background->targetTilesX = 0x1E;
    background->targetTilesY = 0x14;
    background->paletteOffset = 0;
    background->flags = BACKGROUND_FLAGS_BG_ID(0);
    DrawBackground(background);
}

static struct OnlineScreen *CreateScreen(u8 mode)
{
    Task *t = TaskCreate(Task_OnlineMain, sizeof(struct OnlineScreen), 0x2000, 0, NULL);
    struct OnlineScreen *scr = TASK_DATA(t);
    int i;
    scr->mode = mode;
    scr->cursor = 0;
    scr->timer = 0;
    for (i = 0; i < ONLINE_CODE_LEN; i++)
        scr->chars[i] = -1;
    SetupChaoScreen(scr);
    return scr;
}

static void ReserveRoom(struct OnlineScreen *scr)
{
    int i;
    static u32 sRerolls;
    u32 seed = gFrameCount * 2654435761u + gPseudoRandom + (++sRerolls) * 40503u;
    int tries;
    for (tries = 0; tries < 30; tries++) {
        for (i = 0; i < ONLINE_CODE_LEN; i++) {
            seed = seed * 1664525u + 1013904223u;
            scr->chars[i] = (s8)((seed >> 16) % ALPHABET_LEN);
            gOnlineRoomCode[i] = sAlphabet[(int)scr->chars[i]];
        }
        gOnlineRoomCode[ONLINE_CODE_LEN] = '\0';
        if (tries == 0 && sRerolls == 1 && getenv("SA2_ROOM_CODE") != NULL && strlen(getenv("SA2_ROOM_CODE")) == ONLINE_CODE_LEN) {
            memcpy(gOnlineRoomCode, getenv("SA2_ROOM_CODE"), ONLINE_CODE_LEN);
            for (i = 0; i < ONLINE_CODE_LEN; i++)
                scr->chars[i] = (s8)(strchr(sAlphabet, gOnlineRoomCode[i]) - sAlphabet);
        }
        if (Port_NetHost(gOnlineRoomCode))
            break;
    }
    Port_NetSetMode(gOnlineStoryMode);
}

void CreateOnlineHostScreen(void)
{
    struct OnlineScreen *scr = CreateScreen(MODE_PICK);
    scr->cursor = gOnlineStoryMode;
    if (getenv("SA2_ROOM_MODE") != NULL) { // handy for testing with two windows
        gOnlineStoryMode = (u8)(getenv("SA2_ROOM_MODE")[0] == 'S');
        scr->mode = MODE_HOST;
        ReserveRoom(scr);
    }
}

void CreateOnlineJoinScreen(void)
{
    struct OnlineScreen *scr = CreateScreen(MODE_ENTER);
    const char *autoCode = getenv("SA2_JOIN_CODE"); // handy for testing with two windows
    if (autoCode != NULL && strlen(autoCode) == ONLINE_CODE_LEN) {
        memcpy(gOnlineRoomCode, autoCode, ONLINE_CODE_LEN);
        gOnlineRoomCode[ONLINE_CODE_LEN] = '\0';
        scr->mode = MODE_SEARCH;
        Port_NetJoin(gOnlineRoomCode);
    }
}

static void ExitToModeSelect(void)
{
    Port_NetClose();
    gMultiSioEnabled = FALSE;
    TasksDestroyAll();
    PAUSE_BACKGROUNDS_QUEUE();
    gBgSpritesCount = 0;
    PAUSE_GRAPHICS_QUEUE();
    INIT_BG_SPRITES_LAYER_32(0);
    CreateMultiplayerModeSelectScreen();
}


// ---- Status (a box in the bottom right corner while the room is made or the link opens) and the host's countdown.
// Details go to the console. ----
static int sNetStatus, sNetSecs;
static void DrawStatusBox(void)
{
    const char *t = Port_NetStatusText();
    sNetStatus = 0;
    if (!strcmp(t, "FINDING YOUR ADDRESS") || !strcmp(t, "CREATING THE ROOM"))
        sNetStatus = 1;
    else if (!strcmp(t, "PLAYER FOUND - LINKING") || !strcmp(t, "LOOKING FOR THE ROOM"))
        sNetStatus = 2;
    sNetSecs = Port_NetRoomSecondsLeft(); // host: the room closes by itself
}

// Returns TRUE while an error box is showing; A closes it (and the caller leaves the online screens)
static bool8 DrawErrorBox(bool8 *closed)
{
    *closed = FALSE;
    if (Port_NetError() == 0)
        return FALSE;
    Port_MpError(Port_NetErrorText(0), Port_NetErrorText(1), Port_NetErrorText(2));
    if (gPressedKeys & (A_BUTTON)) {
        m4aSongNumStart(SE_SELECT);
        Port_NetErrorAck();
        *closed = TRUE;
    }
    return TRUE;
}

static u32 sMenuDrewFrame;
static void ExitToModeSelect(void);

// Called every frame from the input code, also during the game: shows an error that no online screen is showing
// (link lost / other player left) and takes the player back to the menu when A is pressed.
void OnlineLink_Idle(void)
{
    bool8 closed;
    if (Port_NetError() == 0 || gFrameCount - sMenuDrewFrame < 3)
        return;
    DrawErrorBox(&closed);
    if (closed) {
        bool8 inGame = Port_NetEngaged();
        gPressedKeys &= ~A_BUTTON;
        gRepeatedKeys &= ~A_BUTTON;
        if (inGame)
            ExitToModeSelect();
    }
}

// Called every frame from the virtual link while a game is running
void OnlineLink_Frame(void)
{
    if (Port_NetEngaged())
        Port_NetWatch();
}

static void StartLinkSession(void)
{
    gOnlineStoryMode = (u8)Port_NetGetMode();
    OnlineStory_Reset();
    gOnlineBossPick = 0;
    Port_NetEngage();
    TasksDestroyAll();
    PAUSE_BACKGROUNDS_QUEUE();
    gBgSpritesCount = 0;
    PAUSE_GRAPHICS_QUEUE();
    INIT_BG_SPRITES_LAYER_32(0);
    gMultiSioEnabled = TRUE;
    gMultiSioStatusFlags = MultiSioMain(&gMultiSioSend, gMultiSioRecv, 0);
    StartMultiPakConnect();
}

static void Task_OnlineMain(void)
{
    struct OnlineScreen *scr = TASK_DATA(gCurTask);
    int i;

    gPortImgBgs = 1; // wide Chao picture, without the baked "PLEASE WAIT" text
    UpdateScreenFade(&scr->fade);
    scr->timer++;

    if (scr->mode == MODE_CONGRATS) {
        Port_MpCongrats(OnlineStory_CharOf(0), OnlineStory_CharOf(1), scr->timer > 90, scr->timer);
        if (scr->timer > 360 || (scr->timer > 90 && (gPressedKeys & (A_BUTTON | START_BUTTON | B_BUTTON)))) {
            ExitToModeSelect();
        }
        return;
    }

    if (scr->mode != MODE_PICK && scr->mode != MODE_ENTER) {
        bool8 closed;
        Port_NetPoll();
        sMenuDrewFrame = gFrameCount;
        if (DrawErrorBox(&closed)) {
            if (closed)
                ExitToModeSelect();
            return;
        }
        if (Port_NetConnected()) {
            StartLinkSession();
            return;
        }
        if (scr->mode == MODE_HOST && Port_NetCodeTaken())
            ReserveRoom(scr); // someone else is using this code: new combination
        DrawStatusBox();
    }

    if (gPressedKeys & B_BUTTON) {
        m4aSongNumStart(SE_RETURN);
        ExitToModeSelect();
        return;
    }

    if (scr->mode == MODE_PICK) {
        if ((gRepeatedKeys & (DPAD_UP | DPAD_DOWN)) || (gPressedKeys & (DPAD_UP | DPAD_DOWN))) {
            scr->cursor ^= 1;
            m4aSongNumStart(SE_MENU_CURSOR_MOVE);
        }
        if (gPressedKeys & (A_BUTTON | START_BUTTON)) {
            m4aSongNumStart(SE_SELECT);
            gOnlineStoryMode = scr->cursor;
            scr->mode = MODE_HOST;
            scr->timer = 0;
            ReserveRoom(scr);
            return;
        }
        Port_MpMode(scr->cursor);
        return;
    }

    if (scr->mode == MODE_HOST) {
        Port_MpRoom(scr->chars, gOnlineStoryMode, sNetStatus, sNetSecs);
    } else if (scr->mode == MODE_ENTER) {
        bool8 full = TRUE;
        if (gRepeatedKeys & DPAD_UP) {
            s8 *c = &scr->chars[scr->cursor];
            *c = (*c < 0) ? ALPHABET_LEN - 1 : (*c + 1) % ALPHABET_LEN;
            m4aSongNumStart(SE_MENU_CURSOR_MOVE);
        } else if (gRepeatedKeys & DPAD_DOWN) {
            s8 *c = &scr->chars[scr->cursor];
            *c = (*c <= 0) ? ALPHABET_LEN - 1 : *c - 1;
            m4aSongNumStart(SE_MENU_CURSOR_MOVE);
        }
        if ((gPressedKeys & DPAD_LEFT) && scr->cursor > 0) {
            scr->cursor--;
            m4aSongNumStart(SE_MENU_CURSOR_MOVE);
        }
        if ((gPressedKeys & DPAD_RIGHT) && scr->cursor < ONLINE_CODE_LEN - 1) {
            scr->cursor++;
            m4aSongNumStart(SE_MENU_CURSOR_MOVE);
        }
        for (i = 0; i < ONLINE_CODE_LEN; i++)
            if (scr->chars[i] < 0)
                full = FALSE;
        if (gPressedKeys & (A_BUTTON | START_BUTTON)) {
            if (scr->chars[scr->cursor] < 0) {
                scr->chars[scr->cursor] = 0;
            } else if (scr->cursor < ONLINE_CODE_LEN - 1 && !(gPressedKeys & START_BUTTON)) {
                scr->cursor++;
                m4aSongNumStart(SE_MENU_CURSOR_MOVE);
            } else if (full) {
                for (i = 0; i < ONLINE_CODE_LEN; i++)
                    gOnlineRoomCode[i] = sAlphabet[(int)scr->chars[i]];
                gOnlineRoomCode[ONLINE_CODE_LEN] = '\0';
                m4aSongNumStart(SE_SELECT);
                scr->mode = MODE_SEARCH;
                scr->timer = 0;
                Port_NetJoin(gOnlineRoomCode);
                return;
            }
        }
        Port_MpEnter(scr->chars, scr->cursor);
    } else {
        for (i = 0; i < ONLINE_CODE_LEN; i++)
            scr->chars[i] = (s8)(strchr(sAlphabet, gOnlineRoomCode[i]) - sAlphabet);
        Port_MpSearch(scr->chars, (scr->timer / 20) & 3, sNetStatus);
    }
}

// ---- Story mode: both players must be done before the results panel shows ----
#include "game/shared/stage/mp_event_mgr.h"
#include "game/sa2/ui/stage_results.h"
#include "game/globals.h"
#include "game/shared/stage/mp_player.h"
#include "constants/zones.h"

// The start and finish messages carry the stage they are for, and are sent again every second while a player waits.
// A message can be lost when the two games set up a stage at different moments (each one resets its link state),
// and a message meant for another stage must not count for this one.
#define STORY_RESEND_FRAMES 60
static u8 sStoryLocalReady, sStoryRemoteMask;
u8 gOnlineStoryForce; // test harness only
static u8 sStartSent, sStartRemoteMask;
static u16 sStartWait;
static u16 sReadyWait;
// the stage each other player has said it is ready to start (+1, 0 = none). Kept until this player reaches that stage:
// the other one may get there first and stop repeating it.
static u8 sStartRemoteLevel[4];
static u8 sReadyRemoteLevel[4]; // the same for "finished the stage"

static u8 ReadyRemoteMask(void)
{
    u8 m = 0, j;
    for (j = 0; j < 4; j++) {
        if (sReadyRemoteLevel[j] == (u8)(gCurrentLevel + 1))
            m |= 1 << j;
    }
    return m;
}

static void SendStoryEvent(u8 type)
{
    RoomEvent *ev = CreateRoomEvent();
    ev->type = type;
    ev->opaque[0] = (u8)gCurrentLevel;
}

bool8 OnlineStory_Active(void)
{
    return gOnlineStoryForce || (gOnlineStoryMode && gGameMode == GAME_MODE_MULTI_PLAYER && Port_NetEngaged());
}

u8 OnlineStory_CharOf(u8 sioId)
{
    if (gOnlineStoryForce)
        return sioId ? 2 : 0;
    return gMultiplayerCharacters[sioId];
}

static u8 OthersMask(void)
{
    u8 m = 0, i;
    for (i = 0; i < 4; i++) {
        if (CONNECTION_REGISTERED(i) && i != SIO_MULTI_CNT->id)
            m |= 1 << i;
    }
    return m;
}

bool8 OnlineStory_SpectatePos(s32 *x, s32 *y)
{
    u8 need, j;
    if (!sStoryLocalReady || !OnlineStory_Active())
        return FALSE;
    need = OthersMask();
    if ((ReadyRemoteMask() & need) == need)
        return FALSE;
    for (j = 0; j < 4; j++) {
        if ((need & (1 << j)) && gMultiplayerPlayerTasks[j] != NULL) {
            MultiplayerPlayer *mpp = TASK_DATA(gMultiplayerPlayerTasks[j]);
            *x = mpp->pos.x;
            *y = mpp->pos.y;
            return TRUE;
        }
    }
    return FALSE;
}

static void Task_StoryWaitOthers(void)
{
    u8 need = OthersMask();
    if ((gFrameCount & 63) < 40)
        Port_MpSpectating();
    if (++sReadyWait % STORY_RESEND_FRAMES == 0)
        SendStoryEvent(ROOMEVENT_TYPE_STORY_READY);
    if ((ReadyRemoteMask() & need) == need) {
        sStoryRemoteMask = 0;
        memset(sReadyRemoteLevel, 0, sizeof(sReadyRemoteLevel));
        sStoryLocalReady = 0;
        CreateStageResults(gCourseTime, gRingCount, gSpecialRingCount);
        TaskDestroy(gCurTask);
    }
}

void OnlineStory_LocalReady(void)
{
    if (sStoryLocalReady)
        return;
    Port_NetLog("story: stage finished here, waiting for the other player");
    sStoryLocalReady = 1;
    sReadyWait = 0;
    SendStoryEvent(ROOMEVENT_TYPE_STORY_READY);
    TaskCreate(Task_StoryWaitOthers, 0, 0x2000, 0, NULL);
}

void OnlineStory_Congrats(void)
{
    Port_NetLog("story: last boss beaten, congratulations screen");
    OnlineStory_Reset();
    TasksDestroyAll();
    PAUSE_BACKGROUNDS_QUEUE();
    gBgSpritesCount = 0;
    PAUSE_GRAPHICS_QUEUE();
    INIT_BG_SPRITES_LAYER_32(0);
    CreateScreen(MODE_CONGRATS);
}

static u8 sBossRemoteHits;
static u8 sBossApplyingRemote;

void OnlineStory_Reset(void)
{
    sBossRemoteHits = 0;
    sBossApplyingRemote = 0;
    sStoryLocalReady = sStoryRemoteMask = 0;
    sStartSent = sStartRemoteMask = 0;
    sStartWait = sReadyWait = 0;
    memset(sStartRemoteLevel, 0, sizeof(sStartRemoteLevel));
    memset(sReadyRemoteLevel, 0, sizeof(sReadyRemoteLevel));
}

void OnlineStory_StartRemote(u8 id, u8 level)
{
    if (id < 4)
        sStartRemoteLevel[id] = level + 1;
}

// ---- Story bosses: the boss health is shared, every hit by either player counts ----
void OnlineStory_BossHitLocal(void)
{
    RoomEvent *ev;
    if (!OnlineStory_Active() || sBossApplyingRemote)
        return;
    ev = CreateRoomEvent();
    Port_NetLog("story: boss hit sent");
    ev->type = ROOMEVENT_TYPE_STORY_BOSS_HIT;
}

void OnlineStory_BossRemoteHitRecv(u8 id)
{
    Port_NetLog("story: boss hit received from player %d", (int)id);
    if (sBossRemoteHits < 20)
        sBossRemoteHits++;
}

bool8 OnlineStory_BossPeekRemote(void)
{
    return sBossRemoteHits != 0;
}

void OnlineStory_BossBegin(void)
{
    if (sBossRemoteHits > 0)
        sBossRemoteHits--;
    sBossApplyingRemote = 1;
}

void OnlineStory_BossEnd(void)
{
    sBossApplyingRemote = 0;
}

bool8 OnlineStory_BossSupported(u32 zone)
{
    return zone <= 6; // every zone boss shares its health; the final zone is not part of Story
}

bool8 OnlineStory_StartBarrier(void)
{
    u8 need = OthersMask();
    if (!sStartSent) {
        Port_NetLog("story: ready to start the stage, waiting for the other player");
        SendStoryEvent(ROOMEVENT_TYPE_STORY_START);
        sStartSent = 1;
        sStartWait = 0;
    } else if ((sStartWait + 1) % STORY_RESEND_FRAMES == 0) {
        SendStoryEvent(ROOMEVENT_TYPE_STORY_START);
    }
    {
        u8 j;
        for (j = 0; j < 4; j++) {
            if (sStartRemoteLevel[j] == (u8)(gCurrentLevel + 1))
                sStartRemoteMask |= 1 << j;
        }
    }
    if ((sStartRemoteMask & need) == need || ++sStartWait > 900) { // 15 s safety timeout
        Port_NetLog(sStartWait > 900 ? "story: start wait timed out (15 s), going on" : "story: both players ready, stage starts");
        sStartRemoteMask = 0;
        sStartSent = 0;
        sStartWait = 0;
        memset(sStartRemoteLevel, 0, sizeof(sStartRemoteLevel));
        return TRUE;
    }
    return FALSE;
}

// The other player has beaten the boss but ours is still standing (a hit got lost, or we fell behind):
// if it is not down soon, this player finishes the stage anyway, so nobody is left in it alone.
static void Task_StoryBossCatchUp(void)
{
    u16 *frames = TASK_DATA(gCurTask);
    if (sStoryLocalReady) {
        TaskDestroy(gCurTask);
        return;
    }
    if (++*frames > 20 * 60) {
        Port_NetLog("story: the boss did not go down here, finishing the stage with the other player");
        TaskDestroy(gCurTask);
        OnlineStory_LocalReady();
    }
}

void OnlineStory_RemoteReady(u8 id, u8 level)
{
    if (id >= 4 || sReadyRemoteLevel[id] == (u8)(level + 1))
        return; // already counted: the message is sent again while that player waits
    sReadyRemoteLevel[id] = level + 1;
    if (level != (u8)gCurrentLevel)
        return; // a late repeat for the stage before
    sStoryRemoteMask |= 1 << id;
    // a boss is beaten by both players together: when it went down for the other player, it goes down here too
    if (IS_BOSS_STAGE(gCurrentLevel) && !sStoryLocalReady && OnlineStory_Active()) {
        u16 *frames;
        Port_NetLog("story: boss beaten by player %d, finishing it here", (int)id);
        sBossRemoteHits = 20;
        frames = TASK_DATA(TaskCreate(Task_StoryBossCatchUp, sizeof(u16), 0x2000, 0, NULL));
        *frames = 0;
    }
}

#include "game/shared/stage/player.h"
#include "constants/sa2/player_transitions.h"
void OnlineStory_DebugBoost(void) { gPlayer.isBoosting = TRUE; gPlayer.moveState |= MOVESTATE_BOOST_EFFECT_ON; }
void OnlineStory_DebugGoal(void) // test harness only
{
    gPlayer.transition = PLTRANS_REACHED_GOAL;
    gStageFlags |= STAGE_FLAG__DISABLE_PAUSE_MENU;
    gStageGoalX = I(gPlayer.qWorldX);
}

void OnlineStory_DebugLevel(int lvl) // test harness only
{
    gCurrentLevel = lvl;
    TasksDestroyAll();
    PAUSE_BACKGROUNDS_QUEUE();
    gBgSpritesCount = 0;
    PAUSE_GRAPHICS_QUEUE();
    GameStageStart();
}
#endif

int gOnlineStoryDebugBossHit; // test harness only
