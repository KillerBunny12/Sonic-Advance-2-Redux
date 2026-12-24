#ifndef GUARD_ONLINE_MENU_H
#define GUARD_ONLINE_MENU_H

#include "global.h"

// Port: online multiplayer menus (host a room / join with a code). UI only for now.
#define ONLINE_CODE_LEN 4 // 4 shapes: square, triangle, circle, star

// The room code being hosted, or the one the player typed in (NUL-terminated).
extern char gOnlineRoomCode[ONLINE_CODE_LEN + 1];

// 0 = Race (the normal VS flow), 1 = Story (both players play the stages together). Set by the host, sent to the guest.
extern u8 gOnlineStoryMode;
extern u8 gOnlineBossPick;

#include "global.h"
#define ROOMEVENT_TYPE_STORY_READY 9
#define ROOMEVENT_TYPE_STORY_START 10
#define ROOMEVENT_TYPE_STORY_BOSS_HIT 11
// Story mode helpers (stage flow shared by both players)
bool8 OnlineStory_Active(void);
void OnlineStory_BossHitLocal(void);
void OnlineStory_BossRemoteHitRecv(u8 id);
bool8 OnlineStory_BossPeekRemote(void);
void OnlineStory_BossBegin(void);
void OnlineStory_BossEnd(void);
// Apply the hits the other player landed on the boss: while `cond` allows it, run `stmt` once per pending hit
#define STORY_BOSS_APPLY_REMOTE(cond, stmt)                                                                                                \
    do {                                                                                                                                   \
        while (OnlineStory_BossPeekRemote() && (cond)) {                                                                                   \
            OnlineStory_BossBegin();                                                                                                       \
            stmt;                                                                                                                          \
            OnlineStory_BossEnd();                                                                                                         \
        }                                                                                                                                  \
    } while (0)
bool8 OnlineStory_BossSupported(u32 zone);
// Story: called every frame at the end of the stage intro; TRUE once every player is ready to start
bool8 OnlineStory_StartBarrier(void);
void OnlineStory_StartRemote(u8 id, u8 level);
void OnlineStory_Reset(void);
void OnlineStory_Congrats(void);
void OnlineStory_LocalReady(void);
void OnlineStory_RemoteReady(u8 id, u8 level);
// Story: while we wait for the other player at the end of the stage, the camera follows them
bool8 OnlineStory_SpectatePos(s32 *x, s32 *y);
// Character ids of the two players, host first (for the "X and Y got through" panel)
u8 OnlineStory_CharOf(u8 sioId);

void CreateOnlineHostScreen(void);
void CreateOnlineJoinScreen(void);

#endif
