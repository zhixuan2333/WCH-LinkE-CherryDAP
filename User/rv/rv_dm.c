#include "rv_dm.h"
#include "rv_phy.h"
#include "debug.h"

/*
 * Debug-module level operations. Sequences follow ch32fun
 * minichlink/funprog/funprog_rvswdio.h (InitializeSWDSWIO,
 * DetermineChipTypeAndSectorInfo, ReadWord) and the RISC-V debug spec 0.13.
 */

rv_target_t rv_target;

#define DMSTATUS_ANYHALTED  (1u << 8)
#define DMSTATUS_ALLHALTED  (1u << 9)
#define ABSTRACTCS_BUSY     (1u << 12)
#define ABSTRACTCS_CMDERR   (7u << 8)

/* abstract commands on x8 (s0) */
#define CMD_READ_X8         0x00221008u /* data0 <- x8 */
#define CMD_WRITE_X8        0x00231008u /* x8 <- data0 */
#define CMD_WRITE_X8_EXEC   0x00271008u /* x8 <- data0, then run progbuf */

#define PROGBUF_LW_X8       0x90024000u /* c.lw x8,0(x8); c.ebreak */
#define PROGBUF_LB_X8       0x00040403u /* lb x8,0(x8) */
#define PROGBUF_EBREAK      0x00100073u

static uint8_t access_depth;
static uint8_t halted_by_us;
static uint32_t saved_x8;

void rv_dm_write(uint8_t addr, uint32_t value)
{
    rv_phy_write(addr, value);
}

int rv_dm_read(uint8_t addr, uint32_t *value)
{
    for (int i = 0; i < 3; i++) {
        if (rv_phy_read(addr, value) == 0) {
            return 0;
        }
    }
    return -1;
}

static int wait_abstract(void)
{
    uint32_t cs = 0;

    for (int i = 0; i < 100; i++) {
        if (rv_dm_read(DM_ABSTRACTCS, &cs) != 0) {
            return -1;
        }
        if (!(cs & ABSTRACTCS_BUSY)) {
            if (cs & ABSTRACTCS_CMDERR) {
                rv_dm_write(DM_ABSTRACTCS, ABSTRACTCS_CMDERR); /* W1C */
                return -2;
            }
            return 0;
        }
    }
    return -3;
}

static int access_begin(void)
{
    uint32_t st = 0;

    if (access_depth++) {
        return 0;
    }
    if (rv_dm_read(DM_STATUS, &st) != 0) {
        goto fail;
    }
    halted_by_us = 0;
    if (!(st & DMSTATUS_ALLHALTED)) {
        rv_dm_write(DM_CONTROL, 0x80000001); /* haltreq | dmactive */
        int halted = 0;
        for (int i = 0; i < 50 && !halted; i++) {
            halted = rv_dm_read(DM_STATUS, &st) == 0 && (st & DMSTATUS_ALLHALTED);
        }
        rv_dm_write(DM_CONTROL, 0x00000001);
        if (!halted) {
            goto fail;
        }
        halted_by_us = 1;
    }
    rv_dm_write(DM_ABSTRACTCS, ABSTRACTCS_CMDERR);
    rv_dm_write(DM_ABSTRACTAUTO, 0);
    rv_dm_write(DM_COMMAND, CMD_READ_X8);
    if (wait_abstract() != 0 || rv_dm_read(DM_DATA0, &saved_x8) != 0) {
        goto fail;
    }
    return 0;

fail:
    if (halted_by_us) {
        rv_dm_write(DM_CONTROL, 0x40000001);
        Delay_Us(100);
        rv_dm_write(DM_CONTROL, 0x00000001);
        halted_by_us = 0;
    }
    access_depth = 0;
    return -1;
}

static void access_end(void)
{
    if (access_depth == 0 || --access_depth) {
        return;
    }
    rv_dm_write(DM_DATA0, saved_x8);
    rv_dm_write(DM_COMMAND, CMD_WRITE_X8);
    wait_abstract();
    if (halted_by_us) {
        rv_dm_write(DM_CONTROL, 0x40000001); /* resumereq | dmactive */
        Delay_Us(100);
        rv_dm_write(DM_CONTROL, 0x00000001);
        halted_by_us = 0;
    }
}

static int load_x8_and_run(uint32_t addr, uint32_t *result)
{
    rv_dm_write(DM_DATA0, addr);
    rv_dm_write(DM_COMMAND, CMD_WRITE_X8_EXEC);
    if (wait_abstract() != 0) {
        return -1;
    }
    rv_dm_write(DM_COMMAND, CMD_READ_X8);
    if (wait_abstract() != 0) {
        return -1;
    }
    return rv_dm_read(DM_DATA0, result);
}

int rv_dm_read_mem32(uint32_t addr, uint32_t *value)
{
    int r;

    if (access_begin() != 0) {
        return -1;
    }
    rv_dm_write(DM_PROGBUF0, PROGBUF_LW_X8);
    r = load_x8_and_run(addr, value);
    access_end();
    return r;
}

int rv_dm_read_mem8(uint32_t addr, uint8_t *value)
{
    uint32_t v = 0;
    int r;

    if (access_begin() != 0) {
        return -1;
    }
    rv_dm_write(DM_PROGBUF0, PROGBUF_LB_X8);
    rv_dm_write(DM_PROGBUF1, PROGBUF_EBREAK);
    r = load_x8_and_run(addr, &v);
    access_end();
    *value = (uint8_t)v;
    return r;
}

void rv_dm_halt(void)
{
    uint32_t st = 0;

    rv_dm_write(DM_CONTROL, 0x80000001);
    for (int i = 0; i < 50; i++) {
        if (rv_dm_read(DM_STATUS, &st) == 0 && (st & DMSTATUS_ALLHALTED)) {
            break;
        }
    }
    rv_dm_write(DM_CONTROL, 0x00000001);
}

void rv_dm_resume(void)
{
    rv_dm_write(DM_CONTROL, 0x40000001);
    Delay_Us(100);
    rv_dm_write(DM_CONTROL, 0x00000001);
}

void rv_dm_reset_run(void)
{
    rv_dm_write(DM_CONTROL, 0x00000003); /* ndmreset | dmactive */
    Delay_Ms(2);
    rv_dm_write(DM_CONTROL, 0x00000001);
    Delay_Ms(2);
    rv_dm_write(DM_CONTROL, 0x10000001); /* ackhavereset */
}

/* ------------------------------------------------------------------------ */

static int probe_rvswd(void)
{
    uint32_t st = 0, ctl = 0;

    rv_phy_set_mode(RV_PHY_RVSWD);
    rv_dm_write(DM_CONTROL, 0x00000001);
    if (rv_phy_read(DM_STATUS, &st) != 0 || rv_phy_read(DM_CONTROL, &ctl) != 0) {
        return -1;
    }
    uint32_t run = (st >> 8) & 0xF;
    if ((run != 0x0C && run != 0x03) || (ctl & 0x3FFFFFFF) != 1) {
        return -1;
    }
    rv_dm_write(DM_ABSTRACTCS, 0x08000302); /* as ch32fun: clear abstractcs state */
    return 0;
}

static int probe_sdi(void)
{
    uint32_t cfg = 0;

    rv_phy_set_mode(RV_PHY_SDI);
    for (int i = 0; i < 2; i++) {
        rv_dm_write(DM_SHDWCFGR, 0x5AA50000 | (1u << 10)); /* allow output from target */
        rv_dm_write(DM_CFGR, 0x5AA50000 | (1u << 10));
    }
    rv_dm_write(DM_CONTROL, 0x00000001);
    rv_dm_write(DM_CONTROL, 0x00000001);
    if (rv_phy_read(DM_CFGR, &cfg) != 0 || (cfg & 0xFFFF0000) != 0x5AA50000) {
        return -1;
    }
    return 0;
}

static int family_prefers_sdi(uint8_t family)
{
    switch (family) {
        case RV_FAMILY_CH32V003:
        case RV_FAMILY_CH32V00X:
        case RV_FAMILY_CH641:
        case RV_FAMILY_CH643:
        case RV_FAMILY_CH32X035:
            return 1;
        default:
            return 0;
    }
}

/* Identify the chip. Fills rv_target.family / chip_id.
 * Note: CH32V103 and CH56x (DM 0x7f and ROM ID byte both read 0) are not
 * identified yet; ch32fun has extra probes for them. */
static int identify(void)
{
    uint32_t id = 0;

    rv_dm_halt(); /* ch32fun halts before reading 0x7f; attach leaves it halted anyway */

    if (rv_dm_read(DM_CHIPID, &id) != 0) {
        return -1;
    }

    if (id != 0) {
        uint32_t m1 = id & 0xFFF00000;
        uint32_t m2 = id & 0xFFF00F00;
        uint8_t fam = 0;

        if (m2 == 0x00300500) {
            fam = RV_FAMILY_CH32V003;
        } else if (m1 == 0x00200000 || m1 == 0x00400000 || m1 == 0x00500000 || m1 == 0x00600000 ||
                   m1 == 0x00700000) {
            fam = RV_FAMILY_CH32V00X;
        } else if (m2 == 0x64100500) {
            fam = RV_FAMILY_CH641;
        } else if (m2 == 0x64300600) {
            fam = RV_FAMILY_CH643;
        } else if (m2 == 0x03500600) {
            fam = RV_FAMILY_CH32X035;
        } else if (m2 == 0x10300700) {
            fam = RV_FAMILY_CH32L103;
        } else if ((id & 0x20000500) == 0x20000500 || (id & 0x30000500) == 0x30000500) {
            switch (m1 >> 20) {
                case 0x203:
                case 0x208:
                    fam = RV_FAMILY_CH32V20X;
                    break;
                case 0x303:
                case 0x305:
                case 0x307:
                    fam = RV_FAMILY_CH32V30X;
                    break;
                default:
                    break;
            }
        }
        if (!fam) {
            return -1;
        }
        rv_target.family = fam;
        rv_target.chip_id = id; /* same value as ESIG chip ID */
        return 0;
    }

    /* CH5xx / CH32V103: no chip ID register, read the ROM ID byte */
    uint8_t b = 0;
    if (rv_dm_read_mem8(0x40001041, &b) != 0) {
        return -1;
    }
    if (b == 0x70 || b == 0x72) {
        rv_target.family = RV_FAMILY_CH570;
    } else if (b == 0x71 || b == 0x73) {
        rv_target.family = RV_FAMILY_CH57X;
    } else if (b == 0x82 || b == 0x83) {
        rv_target.family = RV_FAMILY_CH582;
    } else if ((b & 0xF0) == 0x90) {
        uint32_t cpbr = 0;
        rv_dm_read(DM_CPBR, &cpbr);
        rv_target.family = (cpbr & 0x30000) ? RV_FAMILY_CH585 : RV_FAMILY_CH59X;
    } else {
        return -1;
    }
    /* Chip ID as reported by the genuine probe: ID byte in the top byte
     * (probe-rs matches chip_id & 0xff000000 against 0x70000000/0x72000000). */
    rv_target.chip_id = (uint32_t)b << 24;
    return 0;
}

int rv_dm_attach(uint8_t family_hint, rv_speed_t speed)
{
    int sdi_first = family_prefers_sdi(family_hint);

    rv_target.attached = 0;
    access_depth = 0;

    for (int attempt = 0; attempt < 4; attempt++) {
        int ok;
        if (attempt == 2) {
            rv_phy_set_speed(RV_SPEED_LOW); /* last tries at low speed */
        }
        ok = (sdi_first ? probe_sdi() : probe_rvswd()) == 0;
        if (!ok) {
            ok = (sdi_first ? probe_rvswd() : probe_sdi()) == 0;
        }
        if (ok && identify() == 0) {
            /* Leave the hart halted like the genuine probe: wlink `status`
             * reads CSRs with abstract commands right after AttachChip. */
            rv_dm_halt();
            rv_phy_set_speed(speed); /* undo the low-speed fallback */
            rv_target.attached = 1;
            return 0;
        }
        Delay_Ms(5);
    }
    rv_phy_set_speed(speed);
    rv_phy_release();
    return -1;
}

void rv_dm_detach(void)
{
    /* OptEnd: wlink expects the MCU to run again after detach */
    if (rv_target.attached) {
        rv_dm_resume();
    }
    rv_target.attached = 0;
}
