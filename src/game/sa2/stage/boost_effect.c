#include <stdio.h>
#include "global.h"
#include "game/sa2/multiplayer/online_menu.h"
#include "core.h"
#include "flags.h"
#include "malloc_vram.h"

#include "game/globals.h"

#include "data/sa2/sprite_data.h"

#include "game/shared/stage/player.h"
#include "game/shared/stage/camera.h"
#include "game/sa2/stage/boost_effect.h"
#if PORTABLE
#include "game/shared/stage/mp_player.h"
#include "multi_sio.h"
#endif

#include "constants/sa2/animations.h"
#include "constants/anim_commands.h"
#include "constants/zones.h"

// TODO: Rename struct!
typedef struct {
    /* 0x00 */ AnimId anim;
    /* 0x02 */ u16 variant;
    /* 0x04 */ s32 flags;
    /* 0x08 */ s32 moveState;
    /* 0x0C */ u16 unkC;
    /* 0x0E */ u8 animSpeed;
} PlayerState;

#define BE_BUFFER_SIZE 16

#define BE_RING_INDEX(_bufferName, _num) ((_bufferName##Index + (_num)) % (unsigned)ARRAY_COUNT(_bufferName))

#define ADD_BE_INDEX(_bufferName, _num) _bufferName##Index = BE_RING_INDEX(_bufferName, (_num))

#define INC_BE_INDEX(_bufferName) ADD_BE_INDEX(_bufferName, 1)

#define DEC_BE_INDEX(_bufferName) ADD_BE_INDEX(_bufferName, -1)

// Ring Buffers storing the
static PlayerState ALIGNED(16) sPlayerStateBuffer[BE_BUFFER_SIZE] = { 0 };
static Vec2_32 sPlayerPosBuffer[BE_BUFFER_SIZE] = { 0 };
static u8 ALIGNED(16) sPlayerStateBufferIndex = 0;
static u8 ALIGNED(16) sPlayerPosBufferIndex = 0;

const u8 gUnknown_080D5674[3] = { 2, 4, 6 };

const AnimId sCharacterPalettesBoostEffect[NUM_CHARACTERS] = {
    SA2_ANIM_CHAR(SA2_CHAR_ANIM_BOOST_PALETTE, CHARACTER_SONIC), SA2_ANIM_CHAR(SA2_CHAR_ANIM_BOOST_PALETTE, CHARACTER_CREAM),
    SA2_ANIM_CHAR(SA2_CHAR_ANIM_BOOST_PALETTE, CHARACTER_TAILS), SA2_ANIM_CHAR(SA2_CHAR_ANIM_BOOST_PALETTE, CHARACTER_KNUCKLES),
    SA2_ANIM_CHAR(SA2_CHAR_ANIM_BOOST_PALETTE, CHARACTER_AMY),
};

void sub_801561C(void)
{
    s16 i;
    AnimId oldPlayerAnim = gPlayer.anim;
    u16 oldPlayerVariant = gPlayer.variant;
    u32 oldPlayerMovestate = gPlayer.moveState;
    PlayerSpriteInfo *unk5A70 = gPlayer.spriteInfoBody;
    u32 oldPlayerAnimSpeed = unk5A70->s.animSpeed;
    u32 oldPlayerUnk10 = unk5A70->s.frameFlags;
    u16 r6 = unk5A70->transform.rotation;

    oldPlayerMovestate &= ~MOVESTATE_80000000;

    if (GRAVITY_IS_INVERTED) {
        oldPlayerMovestate |= MOVESTATE_80000000;
    }

    for (i = 0; i < (s32)ARRAY_COUNT(sPlayerStateBuffer); i++) {
        sPlayerStateBuffer[i].anim = oldPlayerAnim;
        sPlayerStateBuffer[i].variant = oldPlayerVariant;
        sPlayerStateBuffer[i].moveState = oldPlayerMovestate;
        sPlayerStateBuffer[i].animSpeed = oldPlayerAnimSpeed;
        sPlayerStateBuffer[i].flags = oldPlayerUnk10;
        sPlayerStateBuffer[i].unkC = r6;
    }

    sPlayerStateBufferIndex = 0;
}

void BoostEffect_StorePlayerState(void)
{
    Player *p = &gPlayer;
    u32 oldMovestate = p->moveState;
    u32 i;

    INC_BE_INDEX(sPlayerStateBuffer);
    i = sPlayerStateBufferIndex;

    oldMovestate &= ~MOVESTATE_80000000;

    if (GRAVITY_IS_INVERTED) {
        oldMovestate |= MOVESTATE_80000000;
    }

    sPlayerStateBuffer[i].anim = p->anim;
    sPlayerStateBuffer[i].variant = p->variant;
    sPlayerStateBuffer[i].moveState = oldMovestate;
    sPlayerStateBuffer[i].animSpeed = p->spriteInfoBody->s.animSpeed;
    sPlayerStateBuffer[i].flags = p->spriteInfoBody->s.frameFlags;
    sPlayerStateBuffer[i].unkC = p->spriteInfoBody->transform.rotation;
}

void sub_8015750(void)
{
    s32 playerX = gPlayer.qWorldX;
    s32 playerY = gPlayer.qWorldY;
    s16 i;

    for (i = 0; i < (s32)ARRAY_COUNT(sPlayerPosBuffer); i++) {
        sPlayerPosBuffer[i].x = playerX;
        sPlayerPosBuffer[i].y = playerY;
    }

    sPlayerPosBufferIndex = 0;
}

void BoostEffect_StorePlayerPos(void)
{
    u32 index;

    INC_BE_INDEX(sPlayerPosBuffer);
    index = sPlayerPosBufferIndex;
    sPlayerPosBuffer[index].x = gPlayer.qWorldX;
    sPlayerPosBuffer[index].y = gPlayer.qWorldY;
}

void GetPreviousPlayerPos(Vec2_32 *pos, u8 pastFrameDelta)
{
    s32 index = BE_RING_INDEX(sPlayerPosBuffer, -pastFrameDelta);
    pos->x = sPlayerPosBuffer[index].x;
    pos->y = sPlayerPosBuffer[index].y;
}

void GetPreviousFramePlayerState(PlayerState *state, u8 pastFrameDelta)
{
    s32 index = BE_RING_INDEX(sPlayerStateBuffer, -pastFrameDelta);
    state->anim = sPlayerStateBuffer[index].anim;
    state->variant = sPlayerStateBuffer[index].variant;
    state->moveState = sPlayerStateBuffer[index].moveState;
    state->animSpeed = sPlayerStateBuffer[index].animSpeed;
    state->flags = sPlayerStateBuffer[index].flags;
    state->unkC = sPlayerStateBuffer[index].unkC;
}

typedef struct {
    /* 0x00 */ SpriteTransform transform;
    /* 0x0C */ Sprite s;
    /* 0x3C */ u8 filler3C[0x8];
    /* 0x44 */ Vec2_32 pos;
    /* 0x4C */ PlayerState plState;
    /* 0x5C */ u8 unk5C;
    /* 0x5D */ u8 unk5D;
} PlayerActions; /* size: 0x60 */

void Task_80159C8(void);
void TaskDestructor_8015B50(Task *);

#if PORTABLE
static u8 sTintOwnBoost;
#endif
static inline void sub_8015B64_inline(AnimId anim, u16 palId)
{
    const s32 *pAnim = (const s32 *)*gAnimations[anim];

    if (*pAnim++ == ANIM_CMD__PALETTE) {
        u32 animPalId;
        u16 numColors, insertOffset;

        animPalId = *pAnim++;
        insertOffset = (*pAnim >> 16);
#if PORTABLE
        // The afterimage palette lives in bank 'palId'; the animation data already points at bank 1.
        insertOffset += (palId - 1) * 16;
#elif !defined(BUG_FIX)
        // This only works on GBA because it's specifically using a 32bit DMA below and for that, addresses are aligned to the last word.
        // We can assume that this was supposed to be 'insertOffset += (palId * 16)', but that is taken care of by the animation data.
        insertOffset += palId;
#endif
        numColors = *pAnim % 256u;

        DmaCopy32(3, &gRefSpriteTables->palettes[animPalId * 16], &GET_PALETTE_COLOR_OBJ(0, insertOffset), numColors * sizeof(u16));
#if PORTABLE
        if (sTintOwnBoost) { extern void Port_BoostTint(u16 *pal, int count); Port_BoostTint((u16 *)&GET_PALETTE_COLOR_OBJ(0, insertOffset), numColors); } // the boost colour follows the character
#endif

        gFlags |= FLAGS_UPDATE_SPRITE_PALETTES;
    }
}

#if PORTABLE
static void CreateRemoteFxTask(u8 id);
#endif

void CreateBoostEffectTasks(void)
{
    Sprite *s;
    u8 i;

    if ((IS_SINGLE_PLAYER || OnlineStory_Active()) && !gBoostEffectTasksCreated && !IS_BOSS_STAGE(gCurrentLevel)) {
        gBoostEffectTasksCreated = TRUE;

        for (i = 0; i < ARRAY_COUNT(gUnknown_080D5674); i++) {
            Task *t = TaskCreate(Task_80159C8, sizeof(PlayerActions), 0x4000, 0, TaskDestructor_8015B50);
            PlayerActions *actions = TASK_DATA(t);

            actions->unk5C = i;
            actions->unk5D = 0;

            s = &actions->s;
#if PORTABLE
            { extern Sprite *gPortBoostFx[3]; if (i < 3) gPortBoostFx[i] = s; }
#endif
            s->graphics.dest = VramMalloc(64);
            s->oamFlags = SPRITE_OAM_ORDER(16);
            s->graphics.size = 0;
            s->animCursor = 0;
            s->qAnimDelay = 0;
            s->prevVariant = -1;
            s->animSpeed = SPRITE_ANIM_SPEED(1.0);
            s->hitboxes[0].index = -1;
            s->frameFlags = SPRITE_FLAG(PRIORITY, 2);
            s->palId = OnlineStory_Active() ? 2 : 1; // online play: banks 0/1 hold the two players' palettes
            s->graphics.anim = 0;
            s->variant = 0;
            s->x = 0;
            s->y = 0;

            actions->transform.qScaleY = +Q(1);
        }

        if (s->palId != 0) {
#if PORTABLE
            sTintOwnBoost = 1;
#endif
            sub_8015B64_inline(sCharacterPalettesBoostEffect[gPlayer.character], s->palId);
#if PORTABLE
            sTintOwnBoost = 0;
#endif
        }
#if PORTABLE
        if (OnlineStory_Active()) {
            for (i = 0; i < 4; i++) {
                if (CONNECTION_REGISTERED(i) && i != SIO_MULTI_CNT->id && gMultiplayerPlayerTasks[i] != NULL)
                    CreateRemoteFxTask(i);
            }
        }
#endif
    }
}


#if PORTABLE
// ---- Online play: afterimage for the OTHER player ----
// The other player's packet carries a boosting flag (bit 0x1000).
#define REMOTE_FX_HIST 8

typedef struct {
    Vec2_16 pos;
    u16 anim;
    u16 variant;
    u8 animSpeed;
    u8 flags; // copy of the relevant mpp->unk54 bits: 1 = rot/scale, 2 = facing left, 8 = flipped
    u16 rotation;
} RemoteFxHist;

typedef struct {
    RemoteFxHist hist[REMOTE_FX_HIST];
    SpriteTransform transform;
    Sprite s[3];
    u8 id;
    u8 idx;
    u8 show; // which of the 3 ghosts is drawn this frame
    u8 active;
    s16 speed; // smoothed speed in px per frame, x16
} RemoteFx;

static void TaskDestructor_RemoteFx(Task *t)
{
    RemoteFx *fx = TASK_DATA(t);
    u32 i;
    VramFree(fx->s[0].graphics.dest);
}

static void Task_RemoteFx(void)
{
    RemoteFx *fx = TASK_DATA(gCurTask);
    u32 i;
    MultiplayerPlayer *mpp;
    RemoteFxHist *cur, *prev;
    s32 dx, dy, dist;

    if (gMultiplayerPlayerTasks[fx->id] == NULL)
        return;
    mpp = TASK_DATA(gMultiplayerPlayerTasks[fx->id]);

    prev = &fx->hist[fx->idx];
    fx->idx = (fx->idx + 1) % REMOTE_FX_HIST;
    cur = &fx->hist[fx->idx];
    cur->pos = mpp->pos;
    cur->anim = mpp->s.graphics.anim;
    cur->variant = mpp->s.variant;
    cur->animSpeed = mpp->s.animSpeed;
    cur->flags = mpp->unk54 & (1 | 2 | 8);
    cur->rotation = mpp->transform.rotation;

    dx = cur->pos.x - prev->pos.x;
    dy = cur->pos.y - prev->pos.y;
    dist = ABS(dx) > ABS(dy) ? ABS(dx) : ABS(dy);
    if (dist > 40)
        dist = 0; // teleport / respawn
    fx->speed = (fx->speed * 3 + dist * 16) / 4;

    // the other player tells us whether it is boosting (bit 0x1000 of the stage packet)
    fx->active = (mpp->unk54 & 0x1000) != 0;

    if (mpp->unk5C & 1 || mpp->unk54 & 0x40)
        fx->active = FALSE; // finished the stage / not visible

    if (!fx->active)
        return;

    // One ghost with a full 64-tile block (a 32-tile one overflows into neighbouring sprites for big frames and corrupts them);
    // it alternates between two delays to look like two afterimages.
    for (i = 0; i < 1; i++) {
        static const u8 delays[2] = { 3, 6 };
        Sprite *s = &fx->s[0];
        RemoteFxHist *h = &fx->hist[(fx->idx + REMOTE_FX_HIST * 2 - delays[fx->show & 1]) % REMOTE_FX_HIST];

        s->graphics.anim = h->anim;
        s->variant = h->variant;
        s->animSpeed = h->animSpeed;
        s->frameFlags = SPRITE_FLAG(PRIORITY, 2) | SPRITE_FLAG_MASK_18;
        s->x = h->pos.x - gCamera.x;
        s->y = h->pos.y - gCamera.y;
        UpdateSpriteAnimation(s);

        if (fx->show != 2) {
            if (h->flags & 1) {
                SpriteTransform *tf = &fx->transform;
                tf->x = s->x;
                tf->y = s->y;
                tf->rotation = h->rotation;
                tf->qScaleY = +Q(1);
                tf->qScaleX = (h->flags & 2) ? -Q(1) : +Q(1);
                if (h->flags & 8)
                    tf->qScaleX = -tf->qScaleX;
                s->frameFlags &= ~SPRITE_FLAG_MASK_ROT_SCALE;
                s->frameFlags |= (gOamMatrixIndex++) | SPRITE_FLAG_MASK_ROT_SCALE_ENABLE;
                TransformSprite(s, tf);
            } else {
                s->frameFlags &= ~SPRITE_FLAG_MASK_ROT_SCALE_ENABLE;
                if (h->flags & 2)
                    s->frameFlags |= SPRITE_FLAG_MASK_X_FLIP;
                if (h->flags & 8)
                    s->frameFlags |= SPRITE_FLAG_MASK_Y_FLIP;
            }
            DisplaySprite(s);
        }
    }
    fx->show = (fx->show + 1) % 3;
}

static void CreateRemoteFxTask(u8 id)
{
    Task *t = TaskCreate(Task_RemoteFx, sizeof(RemoteFx), 0x4001, 0, TaskDestructor_RemoteFx);
    RemoteFx *fx = TASK_DATA(t);
    u32 i;

    memset(fx, 0, sizeof(*fx));
    fx->id = id;
    for (i = 0; i < 1; i++) {
        Sprite *s = &fx->s[i];
        s->graphics.dest = VramMalloc(64);
        s->oamFlags = SPRITE_OAM_ORDER(16);
        s->graphics.size = 0;
        s->animCursor = 0;
        s->qAnimDelay = 0;
        s->prevVariant = -1;
        s->animSpeed = SPRITE_ANIM_SPEED(1.0);
        s->hitboxes[0].index = -1;
        s->frameFlags = SPRITE_FLAG(PRIORITY, 2) | SPRITE_FLAG_MASK_18;
        s->palId = 3; // bank 3: the other player's boost palette (0/1 players, 2 our own boost palette)
        s->graphics.anim = 0;
        s->variant = 0;
    }
    sub_8015B64_inline(sCharacterPalettesBoostEffect[gMultiplayerCharacters[id]], 3);
}
#endif

void Task_80159C8(void)
{
    PlayerActions *actions = TASK_DATA(gCurTask);
    Sprite *s = &actions->s;
    SpriteTransform *transform = &actions->transform;

#ifndef NON_MATCHING
    register u32 r8 asm("r8") = gUnknown_080D5674[actions->unk5C];
#else
    u32 r8 = gUnknown_080D5674[actions->unk5C];
#endif

    if (!(gPlayer.moveState & MOVESTATE_4000000)) {
        if (gPlayer.moveState & MOVESTATE_GOAL_REACHED) {
            TaskDestroy(gCurTask);
            gBoostEffectTasksCreated = FALSE;
            return;
        }
    }

    if (PLAYER_IS_ALIVE) {
        if (gPlayer.isBoosting || (gPlayer.moveState & MOVESTATE_BOOST_EFFECT_ON)) {
#ifndef NON_MATCHING
            register PlayerState *pls asm("r0") = &actions->plState;
#else
            PlayerState *pls = &actions->plState;
#endif
            GetPreviousFramePlayerState(pls, r8);

            s->graphics.anim = actions->plState.anim;
            s->variant = actions->plState.variant;
            s->animSpeed = actions->plState.animSpeed;
            s->frameFlags = actions->plState.flags;
#if PORTABLE
            // In multiplayer the player's own sprite has bit 19 set (its tiles are managed elsewhere); the afterimage must upload its own.
            s->frameFlags &= ~SPRITE_FLAG_MASK_19;
#endif

            transform->rotation = actions->plState.unkC;
            s->frameFlags |= SPRITE_FLAG(18, 1);

            GetPreviousPlayerPos(&actions->pos, r8);
            s->x = I(actions->pos.x) - gCamera.x;
            s->y = I(actions->pos.y) - gCamera.y;

            transform->x = s->x;
            transform->y = s->y;
            UpdateSpriteAnimation(s);

            if (SPRITE_FLAG_GET(s, ROT_SCALE_ENABLE)) {
                SPRITE_FLAG_CLEAR(s, ROT_SCALE);
                s->frameFlags |= (gOamMatrixIndex++) | SPRITE_FLAG_MASK_ROT_SCALE_ENABLE;

                if (actions->plState.moveState & MOVESTATE_FACING_LEFT) {
                    transform->qScaleX = +Q(1);
                } else {
                    transform->qScaleX = -Q(1);
                }

                actions->plState.moveState &= MOVESTATE_80000000;

                if (actions->plState.moveState) {
                    transform->qScaleX = -transform->qScaleX;
                }

                TransformSprite(s, transform);
            } else {
                SPRITE_FLAG_CLEAR(s, ROT_SCALE_ENABLE);
            }

            if (++actions->unk5D > 2) {
                actions->unk5D = 0;
            }

            if (actions->unk5D == actions->unk5C) {
                DisplaySprite(s);
            }
        }
    }
}

void TaskDestructor_8015B50(Task *t)
{
    PlayerActions *actions = TASK_DATA(t);
    VramFree(actions->s.graphics.dest);
}

void sub_8015B64(AnimId anim, u16 palId) { sub_8015B64_inline(anim, palId); }
