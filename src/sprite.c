#include "platform/port_options.h"
#include <string.h> // memcpy
#include "global.h"
#include "platform/port_trace.h"
#include "core.h"
#include "flags.h"
#include "sprite.h"
#include "trig.h"
#include "lib/m4a/m4a.h"

#include "platform/platform.h"

#if !PLATFORM_GBA && (RENDERER != RENDERER_SOFTWARE)
extern void Platform_DisplaySprite(Sprite *sprite, u8 oamPaletteNum);
extern void Platform_TransformSprite(Sprite *sprite, SpriteTransform *transform);
#endif

#define ReadInstruction(script, cursor) ((void *)(script) + (cursor * sizeof(s32)))

static AnimCmdResult animCmd_GetTiles(void *cursor, Sprite *s);
static AnimCmdResult animCmd_GetPalette(void *cursor, Sprite *s);

#if PORTABLE
// PC port only: a sprite whose tiles/palette are recoloured on a private copy (the SONIC.EXE boss). The ROM tables are never touched.
Sprite *gPortExeSprite = NULL;
extern const void *Port_ExeFilterTiles(const void *src, u32 size);
extern void Port_ExeFilterPalette(u16 *pal, int count);
extern void Port_BoostTint(u16 *pal, int count);
Sprite *gPortBoostPart[2] = { NULL, NULL }; // the boost-mode burst particles (recoloured per character)

// Redux: the circles of the Sonic clone on the character select are drawn black. [0] = small circle on the wheel, [1] = big selected one.
Sprite *gPortBlackSprite[2] = { NULL, NULL };
// Redux: sprites that are not drawn by the game but by the SDL overlay (the SHADOW art on the character select). DisplaySprite only records
// where each one would have been drawn: [0] character, [1] sub name, [2] big name.
Sprite *gPortZsHide[2] = { NULL, NULL }; // stage select: the running character and the avatar icon, drawn by the overlay for SHADOW
s16 gPortZsXY[2][4];
u8 gPortZsSeen = 0;
Sprite *gPortHideSprite[4] = { NULL, NULL, NULL, NULL };
s16 gPortHideXY[4][2];
u8 gPortHideSeen = 0;
s16 gPortHideScale = 256; // vertical scale (Q8) of the big name this frame, so the overlay squashes like the game's own name
// Redux: the body sprite of the player when the character is SHADOW. The game does not draw it: the overlay draws SHADOW's sheet frame in its place.
Sprite *gPortShadowBody = NULL;
s16 gPortNameBox[4];   // SHADOW's name on the results screens: where Sonic's "SONIC" would be (x, y, w, h)
u8 gPortNameSeen = 0;
Sprite *gPortRedSprite = NULL; // its palette is loaded with blue and red swapped
u8 gPortShadowSeen = 0;
s16 gPortShadowX, gPortShadowY;
u16 gPortShadowRot = 0; // 1024 = full turn, set by TransformSprite
u8 gPortShadowRotated = 0;
u16 gPortShadowAnim;
s8 gPortShadowVariant;
u8 gPortShadowFaceLeft = 0;
s16 gPortShadowCX, gPortShadowCY; // where the centre of Sonic's frame is, from the sprite origin (the rotating handle poses are drawn off-centre)
u8 gPortShadowSpecial = 0; // the body sprite belongs to the special stage (seen from behind)
u8 gPortShadowSpAir = 0; // special stage: the player is in the air (jumping)
u8 gPortShadowBoost = 0; // the player is boosting: SHADOW skates
u8 gPortShadowPrio = 2; // OBJ priority of the body sprite
u16 gPortShadowSpeed = 16; // animation speed of the body sprite (16 = 1.0)
// the boost afterimages are Sonic-shaped; with SHADOW the overlay draws SHADOW's frame in their place
Sprite *gPortBoostFx[3] = { NULL, NULL, NULL };
u8 gPortFxSeen[3], gPortFxRotated[3], gPortFxLeft[3];
s16 gPortFxX[3], gPortFxY[3];
u16 gPortFxRot[3], gPortFxAnim[3];
s8 gPortFxVar[3];
extern s16 gPortSprShiftX, gPortSprShiftY;
static u8 sBlackTilesA[512], sBlackTilesB[2048];
static const void *Port_BlackCircleTiles(const void *src, u32 size, u8 *dst, u32 dstSize)
{
    const u8 *in = (const u8 *)src;
    u32 i;
    if (size > dstSize)
        return src;
    for (i = 0; i < size; i++) {
        u8 lo = in[i] & 15, hi = in[i] >> 4;
        // palette 172: 1 / 2 = the blue fill and its shade -> black (15), 15 = the black outline -> white (14)
        lo = (lo == 1 || lo == 2) ? 15 : (lo == 15 ? 14 : lo);
        hi = (hi == 1 || hi == 2) ? 15 : (hi == 15 ? 14 : hi);
        dst[i] = (u8)(lo | (hi << 4));
    }
    return dst;
}
#endif
static AnimCmdResult animCmd_JumpBack(void *cursor, Sprite *s);
static AnimCmdResult animCmd_End(void *cursor, Sprite *s);
static AnimCmdResult animCmd_PlaySoundEffect(void *cursor, Sprite *s);
static AnimCmdResult animCmd_AddHitbox(void *cursor, Sprite *s);
static AnimCmdResult animCmd_TranslateSprite(void *cursor, Sprite *s);
static AnimCmdResult animCmd_8(void *cursor, Sprite *s);
static AnimCmdResult animCmd_SetIdAndVariant(void *cursor, Sprite *s);
static AnimCmdResult animCmd_10(void *cursor, Sprite *s);
static AnimCmdResult animCmd_SetSpritePriority(void *cursor, Sprite *s);
static AnimCmdResult animCmd_SetOamOrder(void *cursor, Sprite *s);

// This function gets called as long as an enemy is on-screen.
// Potentially something to do with collision/distance?
//
// Vector-to-rotation(0-1023) ?
s16 SA2_LABEL(sub_8004418)(s16 x, s16 y)
{
    s16 fraction;
    s32 result;
    u8 index = 0;
    u8 array[] = {
        /* 0x00 */ I(Q(0.5 * 2)),
        /* 0x01 */ I(Q(0.0 * 2)),
        /* 0x02 */ I(Q(1.0 * 2)),
        /* 0x03 */ I(Q(1.5 * 2)),
        /* 0x04 */ I(Q(3.0 * 2)),
        /* 0x05 */ I(Q(3.5 * 2)),
        /* 0x06 */ I(Q(2.5 * 2)),
        /* 0x07 */ I(Q(2.0 * 2)),
    };

    if ((x | y) == 0) {
        result = -1;
    } else {
        if (x <= 0) {
            x = -x;
            index = 4;
        }
        if (y <= 0) {
            y = -y;
            index += 2;
        }
        if (x >= y) {
            // fraction = y*0.5 / x
            y *= Q(0.5);

            if (x == 0) {
                fraction = y;
            } else {
                fraction = y / x;
            }
        } else {
            index += 1;

            x *= Q(0.5);

            if (y == 0) {
                fraction = x;
            } else {
                fraction = x / y;
            }
        }

        if (array[index] & 0x01) {
            fraction = Q(0.5) - fraction;
        }

        {
            s32 val = array[index] * Q(0.5);
            fraction += val;
            result = ((u32)(fraction << 22) >> 22);
        }
    }

    return result;
}

#ifndef COLLECT_RINGS_ROM
void numToASCII(u8 digits[5], u16 number)
{
    u8 i;

    for (i = 0; i < 4; number <<= 4, i++) {
        u16 value = ((number & 0xF000) >> 12);
        if (value > 9) {
            digits[i] = value + 87;
        } else {
            digits[i] = value + '0';
        }
    }

    digits[i] = 0;
}
#endif

// This function takes a 16bit decimal number
// and returns a 32bit number which, viewed as hex,
// will contain the input number's digits in the lower 5 nibbles.
// Base10DigitsToHexNibbles(12345) -> 0x00012345
u32 Base10DigitsToHexNibbles(u16 num)
{
    u8 i;
    u16 result;
    u8 lowDigit;
    u16 remainder = num;

    result = 0;
    for (i = 0; i < 4; i++) {
        s32 divisor = Div(remainder, 10);
        lowDigit = remainder - (divisor * 10);
        remainder = divisor;

        result |= lowDigit << (i * 4);
    }

    return result;
}

AnimCmdResult UpdateSpriteAnimation(Sprite *s)
{
    static const AnimationCommandFunc animCmdTable[] = {
        // 0x080984AC
        animCmd_GetTiles,        animCmd_GetPalette, animCmd_JumpBack,        animCmd_End, animCmd_PlaySoundEffect,   animCmd_AddHitbox,
        animCmd_TranslateSprite, animCmd_8,          animCmd_SetIdAndVariant, animCmd_10,  animCmd_SetSpritePriority, animCmd_SetOamOrder,
    };
    SPRITE_INIT_ANIM_IF_CHANGED(s);

    if (s->frameFlags & SPRITE_FLAG_MASK_ANIM_OVER)
        return 0;

    if (s->qAnimDelay > 0)
        s->qAnimDelay -= s->animSpeed * SPRITE_ANIM_SPEED(1.0);
    else {
        /* Call all commands for the new frame */
        s32 ret;
        const ACmd *cmd;
        const ACmd *script;
        const ACmd **variants;

        // Handle all the "regular" Animation commands with an ID < 0
        variants = gRefSpriteTables->animations[GET_SPRITE_ANIM(s)];
        script = variants[s->variant];
        cmd = ReadInstruction(script, s->animCursor);
        while (cmd->id < 0) {
            // TODO: make this const void*
            ret = animCmdTable[~cmd->id]((void *)cmd, s);
            if (ret != ACMD_RESULT__RUNNING) {
#if (!defined(NON_MATCHING) && ((GAME == GAME_SA1) || (GAME == GAME_SA2)))
                register const ACmd *newScript asm("r2");
#else
                const ACmd *newScript;
#endif
                if (ret != ACMD_RESULT__ANIM_CHANGED) {
                    return ret;
                }

                // animation has changed
                variants = gRefSpriteTables->animations[GET_SPRITE_ANIM(s)];
                newScript = variants[s->variant];

                // reset cursor
                s->animCursor = 0;

                // load the new script
                script = newScript;
            }
            cmd = ReadInstruction(script, s->animCursor);
        }

        // Display the image 'index' for 'delay' frames
        s->qAnimDelay += Q_8_8(((ACmd_ShowFrame *)cmd)->delay);
        s->qAnimDelay -= s->animSpeed * 0x10;
        {
            s32 frame = ((ACmd_ShowFrame *)cmd)->index;

#if ((GAME == GAME_SA1) || (GAME == GAME_SA2))
            if (frame != -1) {
                const SpriteTables *sprTables = gRefSpriteTables;

                s->dimensions = &sprTables->dimensions[GET_SPRITE_ANIM(s)][frame];
            } else {
                s->dimensions = (void *)-1;
            }
#else
            s->frameNum = cmd->show.index;
            s->frameFlags |= SPRITE_FLAG_MASK_26;
#endif
        }

        s->animCursor += 2;
    }
    return 1;
}

#if (ENGINE >= ENGINE_3)
AnimCmdResult sub_80BF540(Sprite *s, u16 param1)
{
    s32 r6 = param1;
    s32 delay = 0;
    s32 r9 = 0;

    s->prevVariant = s->variant;
    s->prevAnim = s->graphics.anim;
    s->animCursor = 0;
    s->qAnimDelay = 0;
    s->frameFlags &= ~MOVESTATE_4000;

    {
        const ACmd **variants = gRefSpriteTables->animations[s->graphics.anim];
        const ACmd *script;
        const ACmd *cursor;
        script = variants[s->variant];

        {
            s32 ret;

            while (r6 >= 0) {
                const ACmd *cmd = ReadInstruction(script, s->animCursor);

                while (cmd->id < 0) {
                    const AnimationCommandFunc *animCmds = &animCmdTable[0];

                    if (cmd->id == ANIM_CMD__JUMP_BACK) {
                        r9 = delay;
                    }

                    ret = animCmds[~cmd->id]((void *)cmd, s);
                    if (ret != ACMD_RESULT__RUNNING) {
                        const ACmd *newScript;

                        if (ret != ACMD_RESULT__ANIM_CHANGED) {
                            return ret;
                        }

                        // animation has changed
                        variants = gRefSpriteTables->animations[s->graphics.anim];
                        newScript = variants[s->variant];

                        // reset cursor
                        s->animCursor = 0;

                        // load the new script
                        script = newScript;
                    }
                    cmd = ReadInstruction(script, s->animCursor);
                }

                s->qAnimDelay = Q_8_8(((ACmd_ShowFrame *)cmd)->delay);
                r6 -= (((ACmd_ShowFrame *)cmd)->delay);
                s->qAnimDelay = -Q(r6);

                if ((r9 != 0) && (r6 > 0)) {
                    r6 = Mod(r6, r9);
                } else {
                    delay += cmd->show.delay;
                }

                s->frameNum = cmd->show.index;
                s->frameFlags |= SPRITE_FLAG_MASK_26;
                s->animCursor += 2;
            }
        }
    }

    return ACMD_RESULT__RUNNING;
}
#endif // (GAME == GAME_SA3)

// (-1)
static AnimCmdResult animCmd_GetTiles(void *cursor, Sprite *s)
{
    ACmd_GetTiles *cmd = (ACmd_GetTiles *)cursor;
    s->animCursor += AnimCommandSizeInWords(ACmd_GetTiles);

    if ((s->frameFlags & SPRITE_FLAG_MASK_19) == 0) {
        s32 tileIndex = cmd->tileIndex;

        if (tileIndex < 0) {
#ifdef BUG_FIX
            // Compilers *should* optimize the multiplication with a '<< 6', clearing the
            // high-bit. But if they don't, it could underflow.
            tileIndex &= ~0x80000000;
#endif
            s->graphics.src = &gRefSpriteTables->tiles_8bpp[tileIndex * TILE_SIZE_8BPP];
            s->graphics.size = cmd->numTilesToCopy * TILE_SIZE_8BPP;
        } else {
            s->graphics.src = &gRefSpriteTables->tiles_4bpp[tileIndex * TILE_SIZE_4BPP];
            s->graphics.size = cmd->numTilesToCopy * TILE_SIZE_4BPP;
        }

#if PORTABLE
        if (s == gPortExeSprite) {
            s->graphics.src = Port_ExeFilterTiles(s->graphics.src, s->graphics.size);
        }
        if (s == gPortBlackSprite[0] && s != NULL) {
            s->graphics.src = Port_BlackCircleTiles(s->graphics.src, s->graphics.size, sBlackTilesA, sizeof(sBlackTilesA));
        } else if (s == gPortBlackSprite[1] && s != NULL) {
            s->graphics.src = Port_BlackCircleTiles(s->graphics.src, s->graphics.size, sBlackTilesB, sizeof(sBlackTilesB));
        }
#endif
        ADD_TO_GRAPHICS_QUEUE(&s->graphics)
    }

    return 1;
}

// Reordered in SA3
#if (ENGINE >= ENGINE_3)
// (-2)
static AnimCmdResult animCmd_GetPalette(void *cursor, Sprite *s)
{
    ACmd_GetPalette *cmd = (ACmd_GetPalette *)cursor;
    s->animCursor += AnimCommandSizeInWords(*cmd);

    if (!(s->frameFlags & SPRITE_FLAG_MASK_18)) {
        s32 paletteIndex = cmd->palId;

        if (gFlags & FLAGS_20000) {
            CopyPalette(&gRefSpriteTables->palettes[paletteIndex * PALETTE_LEN_4BPP], s->palId * PALETTE_LEN_4BPP + cmd->insertOffset,
                        cmd->numColors);
        } else {
            DmaCopy16(3, &gRefSpriteTables->palettes[paletteIndex * PALETTE_LEN_4BPP], &GET_PALETTE_COLOR_OBJ(s->palId, cmd->insertOffset),
                      cmd->numColors * sizeof(ColorRaw));

            gFlags |= FLAGS_UPDATE_SPRITE_PALETTES;
        }
    }

    return ACMD_RESULT__RUNNING;
}
#endif

// (-6)
// TODO: Remove volatile pointer
static AnimCmdResult animCmd_AddHitbox(void *cursor, Sprite *s)
{
    ACmd_Hitbox *cmd = (ACmd_Hitbox *)cursor;
    s32 hitboxId = cmd->hitbox.index % 16u;
    s->animCursor += AnimCommandSizeInWords(ACmd_Hitbox);

    DmaCopy32(3, &cmd->hitbox, &s->hitboxes[hitboxId].index, sizeof(Hitbox));
#if (GAME == GAME_SA3)
    if (((u8)cmd->hitbox.b.left == (u8)cmd->hitbox.b.right) && (*(volatile u8 *)&cmd->hitbox.b.top == (u8)cmd->hitbox.b.bottom))
#else
    if ((cmd->hitbox.b.left == 0) && (cmd->hitbox.b.top == 0) && (cmd->hitbox.b.right == 0) && (cmd->hitbox.b.bottom == 0))
#endif
    {
        s->hitboxes[hitboxId].index = -1;
    } else {
        if (s->frameFlags & SPRITE_FLAG_MASK_Y_FLIP) {
            SWAP_AND_NEGATE(s->hitboxes[hitboxId].b.top, s->hitboxes[hitboxId].b.bottom);
        }

        if (s->frameFlags & SPRITE_FLAG_MASK_X_FLIP) {
            SWAP_AND_NEGATE(s->hitboxes[hitboxId].b.left, s->hitboxes[hitboxId].b.right);
        }
    }

    return 1;
}

void SA2_LABEL(sub_80047A0)(u16 angle, s16 p1, s16 p2, u16 affineIndex)
{
    u16 *affine = &gOamBuffer[affineIndex * 4].all.affineParam;
    s16 res;

    res = Div(0x10000, p1);
    affine[0 * OAM_DATA_COUNT_AFFINE] = I(COS_24_8(angle) * res);

    res = Div(0x10000, p1);
    affine[1 * OAM_DATA_COUNT_AFFINE] = I(SIN_24_8(angle) * res);

    res = Div(0x10000, p2);
    affine[2 * OAM_DATA_COUNT_AFFINE] = I((-(SIN(angle)) >> 6) * res);

    res = Div(0x10000, p2);
    affine[3 * OAM_DATA_COUNT_AFFINE] = I(COS_24_8(angle) * res);
}

// Similar to sa2__sub_8004ABC and sa2__sub_8004E14
// (53.42%) https://decomp.me/scratch/llwGy
// (56.74%) https://decomp.me/scratch/rXgtp
NONMATCH("asm/non_matching/engine/TransformSprite.inc", void TransformSprite(Sprite *s, SpriteTransform *transform))
{
#if PORTABLE
    if (s == gPortShadowBody && s != NULL) {
        // rotated (running on the ground): the transform moves the sprite position, so the player's position is taken from here
        gPortShadowRot = (u16)transform->rotation;
        gPortShadowX = (s16)s->x;
        gPortShadowY = (s16)s->y;
        gPortShadowRotated = 1;
    }
    if (s != NULL && gPortShadowBody != NULL) {
        int fi;
        for (fi = 0; fi < 3; fi++) {
            if (s == gPortBoostFx[fi]) {
                gPortFxRot[fi] = (u16)transform->rotation;
                gPortFxX[fi] = (s16)s->x;
                gPortFxY[fi] = (s16)s->y;
                gPortFxLeft[fi] = (transform->qScaleX < 0) ? 1 : 0;
                gPortFxRotated[fi] = 1;
            }
        }
    }
    if (s == gPortHideSprite[2] && s != NULL) {
        // the position before the transform moves the sprite: that is where the name belongs
        gPortHideScale = (s16)transform->qScaleY;
        gPortHideXY[2][0] = (s16)(s->x + gPortSprShiftX);
        gPortHideXY[2][1] = (s16)(s->y + gPortSprShiftY);
        gPortHideSeen |= 0x10;
    }
#endif
    // sp24 = s
    UnkSpriteStruct big;
    const SpriteOffset *dimensions = s->dimensions;
#if PORTABLE && (RENDERER != RENDERER_SOFTWARE)
    Platform_TransformSprite(s, transform);
    return;
#endif
    if (dimensions != (SpriteOffset *)-1) {
        s16 res;
        s16 x16, y16;
        s16 *affine;
        big.affineIndex = s->frameFlags & SPRITE_FLAG_MASK_ROT_SCALE;

        affine = (void *)&gOamBuffer[big.affineIndex * 4].all.affineParam;
#if 0
        sub_80047A0(transform->rotation & ONE_CYCLE, transform->qScaleX, transform->qScaleY, big.affineIndex);
#else
        big.qDirX = COS_24_8(transform->rotation & ONE_CYCLE);
        big.qDirY = SIN_24_8(transform->rotation & ONE_CYCLE);

        big.unkC[0] = transform->qScaleX;
        big.unkC[1] = transform->qScaleY;
        // __set_UnkC

        res = Div(0x10000, big.unkC[0]);
        x16 = big.qDirX;
        affine[0 * OAM_DATA_COUNT_AFFINE] = (x16 * res) >> 8;

        res = Div(0x10000, big.unkC[0]);
        y16 = big.qDirY;
        affine[1 * OAM_DATA_COUNT_AFFINE] = (y16 * res) >> 8;

        res = Div(0x10000, big.unkC[1]);
        y16 = big.qDirY;
        affine[2 * OAM_DATA_COUNT_AFFINE] = (-y16 * res) >> 8;

        res = Div(0x10000, big.unkC[1]);
        x16 = big.qDirX;
        affine[3 * OAM_DATA_COUNT_AFFINE] = (x16 * res) >> 8;
#endif
        // __post_Divs

        if (transform->qScaleX < 0)
            big.unkC[0] = -transform->qScaleX;

        if (transform->qScaleY < 0)
            big.unkC[1] = -transform->qScaleY;

        // _0800497A
        x16 = big.qDirX;
        big.unk0[0] = (x16 * big.unkC[0]) >> 8;
        // __08004990
        y16 = big.qDirY;
        big.unk0[1] = (-y16 * big.unkC[0]) >> 8;
        // __080049AA
        y16 = big.qDirY;
        big.unk0[2] = (y16 * big.unkC[1]) >> 8;
        // __080049C2
        x16 = big.qDirX;
        big.unk0[3] = (x16 * big.unkC[1]) >> 8;

        big.unk18[0][0] = 0x100;
        big.unk18[0][1] = 0;
        big.unk18[1][0] = 0;
        big.unk18[1][1] = 0x100;

        big.posX = transform->x;
        big.posY = transform->y;

        // _08004A04
        {
            s32 r0;
            s32 r1;
            s32 r2;
            s32 r3;
            s32 r4;

            // __08004A04
            if (transform->qScaleX > 0) {
                // __08004A08
                r4 = dimensions->offsetX;
            } else {
                // _08004A20
                r4 = dimensions->width - dimensions->offsetX;
            }

            // _08004A2E
            if (transform->qScaleY > 0) {
                r3 = dimensions->offsetY;
            } else {
                // _08004A3E
                r3 = dimensions->height - dimensions->offsetY;
            }

            // _08004A4C
            r1 = big.unk0[0] * (r4 - (dimensions->width / 2));
            r0 = big.unk0[1] * (r3 - (dimensions->height / 2));
            r1 += r0;
            r1 = r1 + ((dimensions->width / 2) << 8);
            big.posX -= (r1 >> 8);

            // __080004A7E
            r1 = big.unk0[2] * (r4 - (dimensions->width / 2));
            r0 = big.unk0[3] * (r3 - (dimensions->height / 2));
            r1 += r0;
            r1 += ((dimensions->height / 2) << 8);
            big.posY -= r1 >> 8;

            s->x = big.posX;
            s->y = big.posY;
        }
    }
}
END_NONMATCH

// (0.00%)
// Not actually unused (SA1 Boss 1 calls it)
NONMATCH("asm/non_matching/engine/UnusedTransform.inc", void UnusedTransform(Sprite *sprite, SpriteTransform *transform))
{
    // TEMP
    TransformSprite(sprite, transform);
}
END_NONMATCH

// VERY similar to TransformSprite and UnusedTransform
// (41.14%) https://decomp.me/scratch/n3NXz
NONMATCH("asm/non_matching/engine/sa2__sub_8004E14.inc", void SA2_LABEL(sub_8004E14)(Sprite *sprite, SpriteTransform *transform))
{
    UnkSpriteStruct us;
    if (sprite->dimensions != (void *)-1) {
        const SpriteOffset *sprDims = sprite->dimensions;
        u16 *affine;

        us.affineIndex = sprite->frameFlags & SPRITE_FLAG_MASK_ROT_SCALE;
        affine = (u16 *)&gOamBuffer[us.affineIndex * 4].all.affineParam;

        us.qDirX = COS_24_8((transform->rotation + gSpriteTransformRotation) & ONE_CYCLE);
        us.qDirY = SIN_24_8((transform->rotation + gSpriteTransformRotation) & ONE_CYCLE);
        us.unkC[0] = I(transform->qScaleX * gSpriteTransformScaleX);
        us.unkC[1] = I(transform->qScaleY * gSpriteTransformScaleY);

        affine[0 * OAM_DATA_COUNT_AFFINE] = I(Div(Q(256), us.unkC[0]) * us.qDirX);
        affine[1 * OAM_DATA_COUNT_AFFINE] = I(Div(Q(256), us.unkC[0]) * us.qDirY);
        affine[2 * OAM_DATA_COUNT_AFFINE] = I(Div(Q(256), us.unkC[1]) * -us.qDirY);
        affine[3 * OAM_DATA_COUNT_AFFINE] = I(Div(Q(256), us.unkC[1]) * us.qDirX);

        if (transform->qScaleX < 0) {
            us.unkC[0] = I(-transform->qScaleX * gSpriteTransformScaleX);
        }
        // _08004F48

        if (transform->qScaleY < 0) {
            us.unkC[1] = I(-transform->qScaleY * gSpriteTransformScaleY);
        }
        // _08004F6A

        us.unk0[0] = I(+us.qDirX * us.unkC[0]);
        us.unk0[1] = I(-us.qDirY * us.unkC[0]);
        us.unk0[2] = I(+us.qDirY * us.unkC[1]);
        us.unk0[3] = I(+us.qDirX * us.unkC[1]);

        // 2D Rotation matrix:
        // { +cos(a), -sin(a) }
        // { +sin(a), +cos(a) }
        us.unk18[0][0] = I((Q(+COS_24_8(gSpriteTransformRotation)) * gSpriteTransformScaleX) >> 16)
            * (Q(us.unkC[0] * gSpriteTransformScaleUnknown >> 16));
        us.unk18[0][1] = I((Q(-SIN_24_8(gSpriteTransformRotation)) * gSpriteTransformScaleX) >> 16)
            * (Q(us.unkC[0] * gSpriteTransformScaleUnknown >> 16));
        us.unk18[1][0] = I((Q(+SIN_24_8(gSpriteTransformRotation)) * gSpriteTransformScaleY) >> 16)
            * (Q(us.unkC[1] * gSpriteTransformScaleUnknown >> 16));
        us.unk18[1][1] = I((Q(+COS_24_8(gSpriteTransformRotation)) * gSpriteTransformScaleY) >> 16)
            * (Q(us.unkC[1] * gSpriteTransformScaleUnknown >> 16));

        us.posX = I(transform->x * us.unk18[0][0] + transform->y * us.unk18[0][1] + Q(gSpriteTransformX));
        us.posY = I(transform->x * us.unk18[1][0] + transform->y * us.unk18[1][1] + Q(gSpriteTransformY));

        {
            u16 width, height;
            u16 halfWidth, halfHeight;
            s16 offsetX, offsetY;
            s32 x, y;

#ifdef BUG_FIX
            // TODO: TEMP..?
            //       Better way might be to have an assert(sprDims != NULL) at the top.
            //       sprite->dimensions gets set by UpdateSpriteAnimation().
            //       And if it wasn't set, that's a bug.
            if (sprDims)
#endif
            {
                if (transform->qScaleX > 0) {
                    offsetX = sprDims->offsetX;
                    width = sprDims->width;
                } else {
                    offsetX = sprDims->width - sprDims->offsetX;
                    width = sprDims->width;
                }
                // _0800515A

                if (transform->qScaleY > 0) {
                    offsetY = sprDims->offsetY;
                    height = sprDims->height;
                } else {
                    offsetY = sprDims->height - sprDims->offsetY;
                    height = sprDims->height;
                }
            }
            // _0800517A

            halfWidth = width / 2;
            offsetX -= halfWidth;
            x = offsetX * us.unk0[0];

            halfHeight = height / 2;
            offsetY -= halfHeight;
            x += offsetY * us.unk0[1];
            x = (x + Q(halfWidth));
            us.posX -= I(x);

            y = offsetX * us.unk0[2];
            y += offsetY * us.unk0[3];
            y = (y + Q(halfHeight));
            us.posY -= I(y);

            sprite->x = us.posX;
            sprite->y = us.posY;
        }
    }
}
END_NONMATCH

#if (GAME == GAME_SA3)
NONMATCH("asm/non_matching/engine/sub_80C07E0.inc", void sub_80C07E0(Sprite *sprite)) { }
END_NONMATCH
#endif // (GAME == GAME_SA3)

// used in background.c
const u8 gOamShapesSizes[12][2] = {
    // Square
    { 8, 8 },
    { 16, 16 },
    { 32, 32 },
    { 64, 64 },

    // Horizontal
    { 16, 8 },
    { 32, 8 },
    { 32, 16 },
    { 64, 32 },

    // Vertical
    { 8, 16 },
    { 8, 32 },
    { 16, 32 },
    { 32, 64 },
};

void DisplaySprite(Sprite *sprite)
{
#if PORTABLE
    // an OBJ window sprite is an invisible mask (the special stage results draw the player like that): no SHADOW there
    if (sprite != NULL && sprite == gPortShadowBody
        && ((sprite->frameFlags & SPRITE_FLAG_MASK_OBJ_MODE) >> SPRITE_FLAG_SHIFT_OBJ_MODE) != ST_OAM_OBJ_WINDOW) {
        if (!gPortShadowRotated) {
            gPortShadowX = (s16)sprite->x;
            gPortShadowY = (s16)sprite->y;
        }
        gPortShadowRotated = 0;
        gPortShadowAnim = (u16)sprite->graphics.anim;
        gPortShadowVariant = (s8)sprite->variant;
        gPortShadowSpeed = (u16)sprite->animSpeed;
        gPortShadowPrio = (u8)((sprite->frameFlags & SPRITE_FLAG_MASK_PRIORITY) >> SPRITE_FLAG_SHIFT_PRIORITY);
        {
            const SpriteOffset *sd = sprite->dimensions;
            if (sd != NULL && sd != (void *)-1) {
                s32 cx = (s32)sd->width / 2 - sd->offsetX;
                gPortShadowCX = (sprite->frameFlags & SPRITE_FLAG_MASK_X_FLIP) ? -cx : cx;
                gPortShadowCY = (s16)((s32)sd->height / 2 - sd->offsetY);
            } else {
                gPortShadowCX = 0;
                gPortShadowCY = 0;
            }
        }
        gPortShadowSeen = 1;
        {
            // a marker object keeps SHADOW's place in the OAM order (the renderer draws the body where the marker is, so things
            // that are in front of the player, like a semi-transparent shield, stay in front)
            OamData *mk = OamMalloc(GET_SPRITE_OAM_ORDER(sprite));
            if (mk != (OamData *)iwram_end) {
                mk->split.affineMode = 0;
                mk->split.objMode = 0;
                mk->split.mosaic = 0;
                mk->split.bpp = 1;
                mk->split.shape = 0;
                mk->split.size = 3;
                mk->split.matrixNum = 0;
                mk->split.tileNum = 1023;
                mk->split.priority = (sprite->frameFlags & SPRITE_FLAG_MASK_PRIORITY) >> SPRITE_FLAG_SHIFT_PRIORITY;
                mk->split.paletteNum = 0;
                OAM_INIT_X(mk, gPortShadowX + gPortSprNowX - 32, 0);
                OAM_INIT_Y(mk, gPortShadowY + gPortSprNowY - 32);
            }
        }
        return;
    }
    if (sprite != NULL && gPortShadowBody != NULL) {
        int fi;
        for (fi = 0; fi < 3; fi++) {
            if (sprite == gPortBoostFx[fi]) {
                if (!gPortFxRotated[fi]) {
                    gPortFxX[fi] = (s16)sprite->x;
                    gPortFxY[fi] = (s16)sprite->y;
                    gPortFxRot[fi] = 0;
                    gPortFxLeft[fi] = (sprite->frameFlags & SPRITE_FLAG_MASK_X_FLIP) ? 1 : 0;
                }
                gPortFxRotated[fi] = 0;
                gPortFxAnim[fi] = (u16)sprite->graphics.anim;
                gPortFxVar[fi] = (s8)sprite->variant;
                gPortFxSeen[fi] = 1;
                return;
            }
        }
    }
    if (sprite != NULL) {
        int zi;
        for (zi = 0; zi < 2; zi++) {
            if (sprite == gPortZsHide[zi]) {
                const SpriteOffset *zd = sprite->dimensions;
                s32 zx = 0, zy = 0;
                if (zd != NULL && zd != (void *)-1) {
                    zx = (s32)zd->width / 2 - zd->offsetX;
                    if (sprite->frameFlags & SPRITE_FLAG_MASK_X_FLIP)
                        zx = -zx;
                    zy = (s32)zd->height / 2 - zd->offsetY;
                }
                gPortZsXY[zi][0] = (s16)(sprite->x + gPortSprShiftX);
                gPortZsXY[zi][1] = (s16)(sprite->y + gPortSprShiftY);
                gPortZsXY[zi][2] = (s16)(gPortZsXY[zi][0] + zx);
                gPortZsXY[zi][3] = (s16)(gPortZsXY[zi][1] + zy);
                gPortZsSeen |= (u8)(1 << zi);
                return;
            }
        }
    }
    {
        // Redux: "SONIC" on the results screens is drawn as SHADOW's name by the overlay (anim 1121 = the names, variant 0 = SONIC)
        extern u8 gPortCloneSonic;
        extern u8 gGameMode;
        if (sprite != NULL && gPortCloneSonic && sprite->graphics.anim == 1121 && sprite->variant == 0 && gGameMode <= 1
            && sprite->dimensions != NULL && sprite->dimensions != (void *)-1) {
            const SpriteOffset *nd = sprite->dimensions;
            gPortNameBox[0] = (s16)(sprite->x - nd->offsetX + gPortSprShiftX);
            gPortNameBox[1] = (s16)(sprite->y - nd->offsetY + gPortSprShiftY);
            gPortNameBox[2] = (s16)nd->width;
            gPortNameBox[3] = (s16)nd->height;
            gPortNameSeen = 1;
            return;
        }
    }
    if (sprite != NULL) {
        int hi;
        for (hi = 0; hi < 4; hi++) {
            if (sprite == gPortHideSprite[hi]) {
                if (hi != 2 || !(gPortHideSeen & 0x10)) {
                    gPortHideXY[hi][0] = (s16)(sprite->x + gPortSprShiftX);
                    gPortHideXY[hi][1] = (s16)(sprite->y + gPortSprShiftY);
                }
                gPortHideSeen |= (u8)(1 << hi);
                return;
            }
        }
    }
#endif
    OamData *oam;
    s32 x, y, sprWidth, sprHeight;
    u8 i;
    u32 sprX, sprY;
    const u16 *oamData;

    if (sprite->dimensions != (void *)-1) {

        const SpriteOffset *sprDims = sprite->dimensions;

        sprite->numSubFrames = sprDims->numSubframes;
        x = sprite->x;
        y = sprite->y;

        if (sprite->frameFlags & SPRITE_FLAG_GLOBAL_OFFSET) {
            x -= gSpriteOffset.x;
            y -= gSpriteOffset.y;
        }

#if PORT_HAS_OPTIONS
        x += gPortSprNowX;
        y += gPortSprNowY;
        // the HUD (0x2102) and the stage intro (0x22xx) stay where they are
        if ((gPortTA53ShiftX | gPortTA53ShiftY) && !(gCurTask != NULL && gCurTask->priority >= 0x2100 && gCurTask->priority < 0x2300)) {
            x += gPortTA53ShiftX;
            y += gPortTA53ShiftY;
        }
#endif
        sprWidth = sprDims->width;
        sprHeight = sprDims->height;
        if (sprite->frameFlags & SPRITE_FLAG_MASK_ROT_SCALE_ENABLE) {
            if (sprite->frameFlags & SPRITE_FLAG_MASK_ROT_SCALE_DOUBLE_SIZE) {
                x -= sprDims->width / 2;
                y -= sprDims->height / 2;
                sprWidth *= 2;
                sprHeight *= 2;
            }
        } else {
            if (sprite->frameFlags & SPRITE_FLAG_MASK_Y_FLIP) {
                y -= sprHeight - sprDims->offsetY;
            } else {
                y -= sprDims->offsetY;
            }

            if (sprite->frameFlags & SPRITE_FLAG_MASK_X_FLIP) {
                x -= sprWidth - sprDims->offsetX;
            } else {
                x -= sprDims->offsetX;
            }
        }

        if (x + sprWidth >= 0 && x <= DISPLAY_WIDTH && // fmt
            y + sprHeight >= 0 && y <= DISPLAY_HEIGHT) {
#if (GAME == GAME_SA2)
            u8 mosaicHVSizes = gMosaicReg >> 8;
#endif

            for (i = 0; i < sprDims->numSubframes; i++) {
                oamData = gRefSpriteTables->oamData[sprite->graphics.anim];

                // oam gets zero-initialized(?)
                oam = OamMalloc(GET_SPRITE_OAM_ORDER(sprite));
                if (iwram_end == oam) {
                    return;
                }

                if (i == 0) {
                    sprite->oamBaseIndex = gOamFreeIndex - 1;
                }

                // oamIndex is a byte, why are they ANDing with 0x3FFF?
                DmaCopy16(3, &oamData[((sprDims->oamIndex & 0x3FFF) + i) * OAM_DATA_COUNT_NO_AFFINE], oam, sizeof(OamDataShort));
#if !EXTENDED_OAM
                sprX = oam->all.attr1 & 0x1FF;
                sprY = oam->all.attr0 & 0xFF;
                oam->all.attr1 &= 0xFE00;
                oam->all.attr0 &= 0xFE00;
                oam->all.attr2 += sprite->palId << 12;
#else
                sprX = oam->split.x;
                sprY = oam->split.y;
                oam->split.affineMode &= ~ST_OAM_AFFINE_ON_MASK;
                oam->split.paletteNum += sprite->palId;
#endif

#if !PLATFORM_GBA && (RENDERER != RENDERER_SOFTWARE)
                // TEMP
                // Quick hack for getting output in OpenGL test
                // The whole function call should be replaced by this!
                Platform_DisplaySprite(sprite, oam->split.paletteNum);
                return;
#endif
                if (sprite->frameFlags & SPRITE_FLAG_MASK_ROT_SCALE_ENABLE) {
#if !EXTENDED_OAM
                    oam->all.attr0 |= 0x100;
#else
                    oam->split.affineMode |= ST_OAM_AFFINE_NORMAL;
#endif
                    if (sprite->frameFlags & SPRITE_FLAG_MASK_ROT_SCALE_DOUBLE_SIZE) {
#if !EXTENDED_OAM
                        oam->all.attr0 |= 0x200;
#else
                        oam->split.affineMode |= ST_OAM_AFFINE_DOUBLE;
#endif
                    }
#if !EXTENDED_OAM
                    oam->all.attr1 |= (sprite->frameFlags & SPRITE_FLAG_MASK_ROT_SCALE) << 9;
#else
                    oam->split.matrixNum = (sprite->frameFlags & SPRITE_FLAG_MASK_ROT_SCALE);
#endif
                } else {
                    u32 flipY, r6, shapeAndSize;
#if !EXTENDED_OAM
                    shapeAndSize = ((oam->all.attr0 & 0xC000) >> 12);
                    shapeAndSize |= ((oam->all.attr1 & 0xC000) >> 14);
                    flipY = sprite->frameFlags >> SPRITE_FLAG_SHIFT_Y_FLIP;
#else
                    shapeAndSize = oam->split.shape << 2;
                    shapeAndSize |= oam->split.size;
                    flipY = sprite->frameFlags >> SPRITE_FLAG_SHIFT_Y_FLIP;
#endif
                    r6 = 1;

                    // y-flip
                    if ((((sprDims->flip >> 1) ^ flipY) & r6) != 0) {
#if !EXTENDED_OAM
                        oam->all.attr1 ^= 0x2000;
#else
                        oam->split.matrixNum ^= (1 << 4);
#endif
                        sprY = sprHeight - gOamShapesSizes[shapeAndSize][1] - sprY;
                    }

                    // x-flip
                    if (((sprite->frameFlags >> SPRITE_FLAG_SHIFT_X_FLIP) & r6) != (sprDims->flip & 1)) {
#if !EXTENDED_OAM
                        oam->all.attr1 ^= 0x1000;
#else
                        oam->split.matrixNum ^= (1 << 3);
#endif
                        sprX = sprWidth - gOamShapesSizes[shapeAndSize][0] - sprX;
                    }
                }

#if (GAME == GAME_SA2)
                if (mosaicHVSizes != 0 && (sprite->frameFlags & SPRITE_FLAG_MASK_MOSAIC) != 0) {
#if !EXTENDED_OAM
                    // Enable mosaic bit
                    oam->all.attr0 |= 0x1000;
#else
                    oam->split.mosaic = 1;
#endif
                }
#endif

#if !EXTENDED_OAM
                oam->all.attr0 |= (sprite->frameFlags & SPRITE_FLAG_MASK_OBJ_MODE) * 8;
                oam->all.attr2 |= (sprite->frameFlags & SPRITE_FLAG_MASK_PRIORITY) >> 2;
                oam->all.attr0 += ((y + sprY) & 0xFF);
                oam->all.attr1 += ((x + sprX) & 0x1FF);

                if (oam->all.attr0 & (ST_OAM_8BPP << 13)) {
                    oam->all.attr2 += oam->all.attr2 & 0x3FF;
                }
                oam->all.attr2 += GET_TILE_NUM(sprite->graphics.dest);
#else
                oam->split.objMode = (sprite->frameFlags & SPRITE_FLAG_MASK_OBJ_MODE) >> SPRITE_FLAG_SHIFT_OBJ_MODE;
                oam->split.priority = (sprite->frameFlags & SPRITE_FLAG_MASK_PRIORITY) >> SPRITE_FLAG_SHIFT_PRIORITY;
                oam->split.x = x + sprX;
                oam->split.y = y + sprY;

                if (oam->split.bpp) {
                    oam->split.tileNum += oam->split.tileNum;
                }
                oam->split.tileNum += GET_TILE_NUM(sprite->graphics.dest);
#endif
            }
        }
    }
}

// TODO: Make this compatible with EXTENDED_OAM, maybe?
//       It's unused though, anyway.
//       Technically this could just be a loop that calls DisplaySprite()...
UNUSED void DisplaySprites(Sprite *sprite, Vec2_16 *positions, u8 numPositions)
{
    vs32 x, y;
    s32 sprWidth, sprHeight;
    u8 subframe, i;
    s32 x1, y1, centerOffsetX, centerOffsetY;

    if (sprite->dimensions != (void *)-1) {
        const SpriteOffset *sprDims = sprite->dimensions;

        sprite->numSubFrames = sprDims->numSubframes;
        x = sprite->x;
        y = sprite->y;

        if (sprite->frameFlags & SPRITE_FLAG_GLOBAL_OFFSET) {
            x -= gSpriteOffset.x;
            y -= gSpriteOffset.y;
        }

        sprWidth = sprDims->width;
        sprHeight = sprDims->height;
        if (sprite->frameFlags & SPRITE_FLAG_MASK_ROT_SCALE_ENABLE) {
            if (sprite->frameFlags & SPRITE_FLAG_MASK_ROT_SCALE_DOUBLE_SIZE) {
                x -= sprDims->width / 2;
                y -= sprDims->height / 2;
                sprWidth *= 2;
                sprHeight *= 2;
            }
        } else {
            if (sprite->frameFlags & SPRITE_FLAG_MASK_Y_FLIP) {
                y -= sprHeight - sprDims->offsetY;
            } else {
                y -= sprDims->offsetY;
            }

            if (sprite->frameFlags & SPRITE_FLAG_MASK_X_FLIP) {
                x -= sprWidth - sprDims->offsetX;
            } else {
                x -= sprDims->offsetX;
            }
        }

        centerOffsetX = x - sprite->x;
        centerOffsetY = y - sprite->y;
        if (x + sprWidth >= 0 && x <= DISPLAY_WIDTH && y + sprHeight >= 0 && y <= DISPLAY_HEIGHT) {
            for (subframe = 0; subframe < sprDims->numSubframes; ++subframe) {
                const u16 *oamData = gRefSpriteTables->oamData[sprite->graphics.anim];
                OamData *oam = OamMalloc(GET_SPRITE_OAM_ORDER(sprite));

                if (iwram_end == oam) {
                    return;
                }

                // copy excluding affine params
                DmaCopy16(3, &oamData[(sizeof(OamDataShort) / sizeof(u16)) * ((sprDims->oamIndex & 0x3FFF) + subframe)], oam,
                          sizeof(OamDataShort));

                x1 = oam->all.attr1 & 0x1FF;
                y1 = oam->all.attr0 & 0xFF;
                oam->all.attr1 &= 0xFE00;
                oam->all.attr0 &= 0xFE00;
                oam->all.attr2 += sprite->palId << 12;

                if (sprite->frameFlags & SPRITE_FLAG_MASK_ROT_SCALE_ENABLE) {
                    oam->all.attr0 |= 0x100;
                    if (sprite->frameFlags & SPRITE_FLAG_MASK_ROT_SCALE_DOUBLE_SIZE) {
                        oam->all.attr0 |= 0x200;
                    }
                    oam->all.attr1 |= (sprite->frameFlags & SPRITE_FLAG_MASK_ROT_SCALE) << 9;
                } else {
                    u32 shapeAndSize = ((oam->all.attr0 & 0xC000) >> 12);
                    u32 flipY;
                    u32 r6;

                    shapeAndSize |= ((oam->all.attr1 & 0xC000) >> 14);
                    flipY = sprite->frameFlags >> 11;
                    r6 = 1;

                    // y-flip
                    if ((((sprDims->flip >> 1) ^ flipY) & r6) != 0) {
                        oam->all.attr1 ^= 0x2000;
                        y1 = sprHeight - gOamShapesSizes[shapeAndSize][1] - y1;
                    }

                    // x-flip
                    if (((sprite->frameFlags >> 10) & r6) != (sprDims->flip & 1)) {
                        oam->all.attr1 ^= 0x1000;
                        x1 = sprWidth - gOamShapesSizes[shapeAndSize][0] - x1;
                    }
                }

                oam->all.attr0 |= (sprite->frameFlags & SPRITE_FLAG_MASK_OBJ_MODE) * 8;
                oam->all.attr2 |= (sprite->frameFlags & SPRITE_FLAG_MASK_PRIORITY) >> 2;
                oam->all.attr0 += ((y + y1) & 0xFF);
                oam->all.attr1 += ((x + x1) & 0x1FF);

                if (oam->all.attr0 & (ST_OAM_8BPP << 13)) {
                    oam->all.attr2 += oam->all.attr2 & 0x3FF;
                }
                oam->all.attr2 += GET_TILE_NUM(sprite->graphics.dest);

                for (i = 0; i < numPositions; ++i) {
                    OamData *r5 = OamMalloc(GET_SPRITE_OAM_ORDER(sprite));

                    if (iwram_end == oam)
                        return;
                    DmaCopy16(3, oam, r5, sizeof(OamDataShort));
                    r5->all.attr1 &= 0xFE00;
                    r5->all.attr0 &= 0xFF00;
                    r5->all.attr0 += (positions[i].y + centerOffsetY + y1) & 0xFF;
                    r5->all.attr1 += (positions[i].x + centerOffsetX + x1) & 0x1FF;
                }
            }
        }
    }
}

// The parameter to this determines the order this sprite is expected to be drawn at.
//
// If you have created n Sprite instances, and you want them to be drawn in a certain
// order, you'd set their OAM order value (inside Sprite.oamFlags) accordingly.
// A higher value gets drawn first
// (Higher order value == Higher Priority -> Drawn first).
//  This only applies if these sprites all have the same priority value (0-3) in OAM.
//  For OAM priority values the same rule (Higher value == Higher Priority) applies.
//
// This behavior is used by the Pause Menu, whereby all existing OAM values get put to
// the end of the OAM buffer, while the pause menu itself gets put to the beginning.
OamData *OamMalloc(u8 order)
{
    if (order > 31) {
        order = 31;
    }

    if (gOamFreeIndex > OAM_ENTRY_COUNT - 1) {
        return (OamData *)iwram_end;
    }

    // This is the first oam in this layer
    if (gOamMallocOrders_StartIndex[order] == 0xFF) {
        gOamMallocBuffer[gOamFreeIndex].split.fractional = 0xFF;
        // And store the start of the chain
        gOamMallocOrders_StartIndex[order] = gOamFreeIndex;
        gOamMallocOrders_EndIndex[order] = gOamFreeIndex;
    } else {
        gOamMallocBuffer[gOamFreeIndex].split.fractional = 0xFF;
        // Store the next index on the previous in the chain
        // This is a bit of a hack cos it requires writing to the "fractional" part of the oam
        // but it's not used for this value
        gOamMallocBuffer[gOamMallocOrders_EndIndex[order]].split.fractional = gOamFreeIndex;
        gOamMallocOrders_EndIndex[order] = gOamFreeIndex;
    }

    gOamFreeIndex++;
    return &gOamMallocBuffer[gOamFreeIndex - 1];
}

void ProcessOamBuffers(void)
{
    OamData *dstOam = &gOamBuffer[0];
    u8 operationNumber = 0;
    s32 layer;
    u8 sOamSeen[OAM_ENTRY_COUNT];
    memset(sOamSeen, 0, sizeof(sOamSeen));

    for (layer = 0; layer < (signed)ARRAY_COUNT(gOamMallocOrders_StartIndex); layer++) {
        s8 oamMallocIndex = gOamMallocOrders_StartIndex[layer];

        while (oamMallocIndex != -1) {
            u8 *debugCopyOrders = gOamMallocCopiedOrder;
            if ((u8)oamMallocIndex >= OAM_ENTRY_COUNT || (dstOam - &gOamBuffer[0]) >= OAM_ENTRY_COUNT || sOamSeen[(u8)oamMallocIndex]) {
                {
                    static int dumped_;
                    if (dumped_++ < 3) {
                        int q;
                        TRACE("OAMCYCLE layer=%d idx=%d free=%d sizeofOam=%d", (int)layer, (int)oamMallocIndex, (int)gOamFreeIndex, (int)sizeof(OamData));
                        for (q = 0; q < 32; q++)
                            TRACE(" order %d start=%d end=%d", q, (int)gOamMallocOrders_StartIndex[q], (int)gOamMallocOrders_EndIndex[q]);
                        for (q = 0; q < (int)gOamFreeIndex + 2 && q < 128; q++) {
                            const u16 *w = (const u16 *)&gOamMallocBuffer[q];
                            TRACE(" oam %d: %04x %04x %04x %04x %04x %04x", q, w[0], w[1], w[2], w[3], w[4], w[5]);
                        }
                    }
                }
                break; // corrupt/cyclic chain (PC build): stop instead of writing past the buffer
            }
            sOamSeen[(u8)oamMallocIndex] = 1;
            DmaCopy16(3, &gOamMallocBuffer[oamMallocIndex], dstOam, sizeof(OamDataShort));
            dstOam++;

            debugCopyOrders += oamMallocIndex;
            *debugCopyOrders = operationNumber++;
            oamMallocIndex = gOamMallocBuffer[oamMallocIndex].split.fractional;
        };
    }

    if (gFlags & FLAGS_800) {
        layer = gOamFreeIndex;
        dstOam = &gOamBuffer[layer];

        while (layer < gOamFirstPausedIndex) {
            DmaFill16(3, 0x200, dstOam, sizeof(OamDataShort));
            dstOam++;
            layer++;
        }
    } else if (gFlags & FLAGS_PAUSE_GAME) {
        /* Push all active OAM entries to te end of OAM temporarily while
         * the game is paused */
        s32 k, l;
        layer = gOamFreeIndex - 1;
        dstOam = &gOamBuffer[layer];

        for (k = l = 0; layer >= 0;) {
            s32 size = sizeof(OamDataShort);
            DmaCopy16(3, dstOam - k, &gOamBuffer[OAM_ENTRY_COUNT - 1 - l], size);
            k++, layer--, l++;
        }

        // _08005A5E

        gOamFirstPausedIndex = OAM_ENTRY_COUNT - gOamFreeIndex;

        for (layer = 0; layer < gOamFirstPausedIndex; layer++) {
            DmaFill16(3, 0x200, &gOamBuffer[layer], sizeof(OamDataShort));
#ifndef NON_MATCHING
            // unlike when using --, using ++ changes the condition to something entirely
            // different unless we tell the compiler that we want to use r3's values
            // (without actually doing so)
            asm("" ::"r"(layer));
#endif
        }

    } else {
        gOamFirstPausedIndex = 0;
    }

    gOamFreeIndex = 0;
    if (gFlags & FLAGS_4000) {
        CpuFill32(-1, gOamMallocOrders_StartIndex, sizeof(gOamMallocOrders_StartIndex));
        CpuFill32(-1, gOamMallocOrders_EndIndex, sizeof(gOamMallocOrders_EndIndex));
    } else {
        DmaFill32(3, -1, gOamMallocOrders_StartIndex, sizeof(gOamMallocOrders_StartIndex));
        DmaFill32(3, -1, gOamMallocOrders_EndIndex, sizeof(gOamMallocOrders_EndIndex));
    }
}

// Reordered in SA3
#if (ENGINE <= ENGINE_2)
// (-2)
static AnimCmdResult animCmd_GetPalette(void *cursor, Sprite *s)
{
    ACmd_GetPalette *cmd = (ACmd_GetPalette *)cursor;
    s->animCursor += AnimCommandSizeInWords(*cmd);

    if (!(s->frameFlags & SPRITE_FLAG_MASK_18)) {
        s32 paletteIndex = cmd->palId;
        // NOTE: This has to be split off to match using a sizeof()
        const s32 colorSize = sizeof(ColorRaw);

        DmaCopy32(3, &gRefSpriteTables->palettes[paletteIndex * PALETTE_LEN_4BPP], &GET_PALETTE_COLOR_OBJ(s->palId, cmd->insertOffset),
                  cmd->numColors * colorSize);

#if PORTABLE
        if (s == gPortExeSprite) {
            Port_ExeFilterPalette((u16 *)&GET_PALETTE_COLOR_OBJ(s->palId, cmd->insertOffset), cmd->numColors);
        }
        if (s != NULL && (s == gPortBoostPart[0] || s == gPortBoostPart[1])) {
            Port_BoostTint((u16 *)&GET_PALETTE_COLOR_OBJ(s->palId, cmd->insertOffset), cmd->numColors);
        }
        if (s != NULL && s == gPortRedSprite) {
            // Redux: this sprite's colours with blue and red swapped (SHADOW's red where Sonic is blue)
            u16 *pc = (u16 *)&GET_PALETTE_COLOR_OBJ(s->palId, cmd->insertOffset);
            int ci;
            for (ci = 0; ci < cmd->numColors; ci++)
                pc[ci] = (u16)((pc[ci] & 0x83E0) | ((pc[ci] & 0x1F) << 10) | ((pc[ci] >> 10) & 0x1F));
        }
#endif
        gFlags |= FLAGS_UPDATE_SPRITE_PALETTES;
    }

    return ACMD_RESULT__RUNNING;
}
#endif

// (-3)
static AnimCmdResult animCmd_JumpBack(void *cursor, Sprite *s)
{
    ACmd_JumpBack *cmd = cursor;
    s->animCursor -= cmd->offset;

    return ACMD_RESULT__RUNNING;
}

// (-4)
static AnimCmdResult animCmd_End(void *cursor, Sprite *s)
{
    SPRITE_FLAG_SET(s, ANIM_OVER);

    return ACMD_RESULT__ENDED;
}

// (-5)
static AnimCmdResult animCmd_PlaySoundEffect(void *cursor, Sprite *s)
{
    ACmd_PlaySoundEffect *cmd = cursor;
    s->animCursor += AnimCommandSizeInWords(*cmd);

    m4aSongNumStart(cmd->songId);

    return ACMD_RESULT__RUNNING;
}

// (-7)
static AnimCmdResult animCmd_TranslateSprite(void *cursor, Sprite *s)
{
    ACmd_TranslateSprite *cmd = cursor;
    s->animCursor += AnimCommandSizeInWords(*cmd);

    s->x += cmd->x;
    s->y += cmd->y;

    return ACMD_RESULT__RUNNING;
}

// (-8)
static AnimCmdResult animCmd_8(void *cursor, Sprite *s)
{
    ACmd_8 *cmd = cursor;
    s->animCursor += AnimCommandSizeInWords(*cmd);

    return ACMD_RESULT__RUNNING;
}

// (-9)
static AnimCmdResult animCmd_SetIdAndVariant(void *cursor, Sprite *s)
{
    ACmd_SetIdAndVariant *cmd = cursor;
    s->animCursor += AnimCommandSizeInWords(*cmd);

    s->graphics.anim = cmd->animId;
    s->prevVariant = -1;
    s->variant = cmd->variant;

    return ACMD_RESULT__ANIM_CHANGED;
}

// (-10)
static AnimCmdResult animCmd_10(void *cursor, Sprite *s)
{
    ACmd_10 *cmd = cursor;
    s->animCursor += AnimCommandSizeInWords(*cmd);

#ifdef BUG_FIX
    return ACMD_RESULT__RUNNING; // I think this should be the correct behavior?
#else
    return (s32)cursor;
#endif
}

// (-11)
// Sets the priority the sprite has in OAM (0 - 3)
static AnimCmdResult animCmd_SetSpritePriority(void *cursor, Sprite *s)
{
    ACmd_SetSpritePriority *cmd = cursor;
    s->animCursor += AnimCommandSizeInWords(*cmd);

    SPRITE_FLAG_CLEAR(s, PRIORITY);
    SPRITE_FLAG_SET_VALUE(s, PRIORITY, cmd->priority);

    return ACMD_RESULT__RUNNING;
}

// (-12)
// Sets the index 's' is expected to be put at in OAM
// compared to sprites with a lower/higher value (0 - 31)
static AnimCmdResult animCmd_SetOamOrder(void *cursor, Sprite *s)
{
    ACmd_SetOamOrder *cmd = cursor;

    s->animCursor += AnimCommandSizeInWords(*cmd);
    s->oamFlags = SPRITE_OAM_ORDER(cmd->orderIndex);

    return ACMD_RESULT__RUNNING;
}
