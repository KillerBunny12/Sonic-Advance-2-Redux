#include "global.h"
#include "lib/agb_flash/flash_internal.h"

#ifndef AGBFLASH_USE_V126
static const char AgbLibFlash512KVersion[] = "FLASH512_V130";
const struct FlashSetupInfo *const gSetup512KInfos[] = {
    &LE39FW512,
    &MN63F805MNP,
    &MX29L512,
    &DefaultFlash512K,
};

#if PORTABLE
#include <string.h>
extern void Platform_StoreSaveFile(void);
static u16 PortFlashProgramSector(u16 sectorNum, void *src)
{
    memcpy(FLASH_BASE + ((u32)sectorNum << 12), src, 4096);
    Platform_StoreSaveFile();
    return 0;
}
static u16 PortFlashEraseChip(void)
{
    memset(FLASH_BASE, 0xFF, 16 * 4096);
    memset(FLASH_BASE + 0x100000, 0xFF, 33 * 4); // Boss Rush records (see port_options.c) go with the rest of the data
    Platform_StoreSaveFile();
    return 0;
}
static u16 PortFlashEraseSector(u16 sectorNum)
{
    memset(FLASH_BASE + ((u32)sectorNum << 12), 0xFF, 4096);
    Platform_StoreSaveFile();
    return 0;
}
#endif

u16 IdentifyFlash(void)
{

    u16 result;
    u16 flashId;
    const struct FlashSetupInfo *const *setupInfo;

#if PORTABLE
    // PC port: emulate the flash chip with a RAM buffer that is written to sa2.sav
    result = 0;
    ProgramFlashSector = PortFlashProgramSector;
    EraseFlashChip = PortFlashEraseChip;
    EraseFlashSector = PortFlashEraseSector;
    WaitForFlashWrite = WaitForFlashWrite512K_Common;
    gFlashMaxTime = DefaultFlash512K.maxTime;
    gFlash = &DefaultFlash512K.type;
    (void)flashId;
    (void)setupInfo;
#else
    REG_WAITCNT = (REG_WAITCNT & ~WAITCNT_SRAM_MASK) | WAITCNT_SRAM_8;

    flashId = ReadFlashId();

    setupInfo = gSetup512KInfos;
    result = 1;

    for (;;) {
        if ((*setupInfo)->type.ids.separate.makerId == 0)
            break;

        if (flashId == (*setupInfo)->type.ids.joined) {
            result = 0;
            break;
        }

        setupInfo++;
    }

    ProgramFlashSector = (*setupInfo)->programFlashSector;
    EraseFlashChip = (*setupInfo)->eraseFlashChip;
    EraseFlashSector = (*setupInfo)->eraseFlashSector;
    WaitForFlashWrite = (*setupInfo)->WaitForFlashWrite;
    gFlashMaxTime = (*setupInfo)->maxTime;
    gFlash = &(*setupInfo)->type;
#endif

    return result;
}

u16 WaitForFlashWrite512K_Common(u8 phase, u8 *addr, u8 lastData)
{
    u16 result = 0;
    u8 status;

    StartFlashTimer(phase);

    while ((status = PollFlashStatus(addr)) != lastData) {
        if (gFlashTimeoutFlag) {
            if (PollFlashStatus(addr) == lastData)
                break;

            if (gFlash->ids.separate.makerId == 0xc2)
                FLASH_WRITE(0x5555, 0xF0);

            result = phase | 0xC000u;
            break;
        }
    }

    StopFlashTimer();

    return result;
}
#endif
