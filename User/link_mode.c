#include "link_mode.h"
#include "ch32v30x.h"
#include "debug.h"

/*
 * Where the mode lives
 * --------------------
 * Candidates were a BKP data register (kept across system reset, lost on
 * power loss because WCH-LinkE has no VBAT battery) and the last flash page
 * (kept across power cycles).
 *
 * The genuine WCH-LinkE keeps its RV/DAP mode across unplugging, and wlink's
 * mode-switch expects the new mode to come back after re-enumeration, so the
 * mode has to survive both the software reset and a power cycle. A BKP
 * register only covers the first, so the flash page is used and BKP is not
 * needed at all. Switches are rare (user action), so wear is not a concern,
 * and the page is only rewritten when the stored value actually changes.
 *
 * The record is a magic word plus the mode and its complement, so an erased
 * page or an interrupted erase/program falls back to LINK_MODE_DEFAULT.
 *
 * The page is the last standard (4 KB) erase page of the 128 KB zero-wait
 * area. Ld/Link.ld stops the image before it.
 */
#define LINK_MODE_PAGE_ADDR 0x0001F000UL /* read address (zero-wait alias) */
#define LINK_MODE_PROG_ADDR 0x0801F000UL /* same page, address used for erase/program */
#define LINK_MODE_MAGIC     0x4B4E494CUL /* "LINK" */

typedef struct {
    uint32_t magic;
    uint32_t mode; /* mode | (~mode << 16) */
} link_mode_record_t;

static volatile int8_t pending_mode = -1;
static volatile uint8_t pending_isp;

static uint32_t encode(link_mode_t mode)
{
    return ((uint32_t)mode & 0xFFFF) | ((~(uint32_t)mode & 0xFFFF) << 16);
}

link_mode_t link_mode_load(void)
{
    const volatile link_mode_record_t *rec = (const volatile link_mode_record_t *)LINK_MODE_PAGE_ADDR;

    if (rec->magic == LINK_MODE_MAGIC) {
        uint32_t v = rec->mode;
        if (v == encode(LINK_MODE_RV)) {
            return LINK_MODE_RV;
        }
        if (v == encode(LINK_MODE_DAP)) {
            return LINK_MODE_DAP;
        }
    }
    return LINK_MODE_DEFAULT;
}

void link_mode_save(link_mode_t mode)
{
    const volatile link_mode_record_t *rec = (const volatile link_mode_record_t *)LINK_MODE_PAGE_ADDR;

    if (rec->magic == LINK_MODE_MAGIC && rec->mode == encode(mode)) {
        return;
    }

    __disable_irq();
    FLASH_Unlock();
    FLASH_ClearFlag(FLASH_FLAG_BSY | FLASH_FLAG_EOP | FLASH_FLAG_WRPRTERR);
    if (FLASH_ErasePage(LINK_MODE_PROG_ADDR) == FLASH_COMPLETE) {
        /* mode first, magic last: a torn write never looks valid */
        uint32_t v = encode(mode);
        FLASH_ProgramHalfWord(LINK_MODE_PROG_ADDR + 4, (uint16_t)v);
        FLASH_ProgramHalfWord(LINK_MODE_PROG_ADDR + 6, (uint16_t)(v >> 16));
        FLASH_ProgramHalfWord(LINK_MODE_PROG_ADDR + 0, (uint16_t)LINK_MODE_MAGIC);
        FLASH_ProgramHalfWord(LINK_MODE_PROG_ADDR + 2, (uint16_t)(LINK_MODE_MAGIC >> 16));
    }
    FLASH_Lock();
    __enable_irq();
}

void link_mode_request_switch(link_mode_t mode)
{
    pending_mode = (int8_t)mode;
}

void link_mode_request_isp(void)
{
    pending_isp = 1;
}

/*
 * Boot into the system (ROM) bootloader on the next software reset by
 * setting FLASH_STATR.BOOT_MODE (bit 14), unlocked through BOOT_MODEKEYR
 * (offset 0x28). This is what WCH's SystemReset_StartMode(Start_Mode_BOOT)
 * does in the CH32V00x/V20x SPLs; the bundled V30x SPL predates it, so the
 * register is accessed by address. A power cycle always boots the user
 * application again, so this cannot lock the probe out.
 */
static void set_boot_to_rom(void)
{
    volatile uint32_t *boot_modekeyr = (volatile uint32_t *)(FLASH_R_BASE + 0x28);

    FLASH_Unlock();
    *boot_modekeyr = 0x45670123;
    *boot_modekeyr = 0xCDEF89AB;
    FLASH->STATR |= (1u << 14);
    FLASH_Lock();
}

void link_mode_poll(void)
{
    if (pending_mode < 0 && !pending_isp) {
        return;
    }

    /* let the response (if any) leave the endpoint before USB goes away */
    Delay_Ms(20);
    if (pending_isp) {
        set_boot_to_rom();
    } else {
        link_mode_save((link_mode_t)pending_mode);
    }

    /* drop the D+ pull-up first so the host sees a clean disconnect */
    USBHSD->CONTROL &= ~(1 << 4); /* USBHS_DEV_PU_EN */
    Delay_Ms(10);
    NVIC_SystemReset();
}
