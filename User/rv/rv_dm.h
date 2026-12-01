#ifndef RV_DM_H
#define RV_DM_H

#include <stdint.h>
#include "rv_phy.h"

/* RISC-V debug module registers (DMI addresses) */
#define DM_DATA0        0x04
#define DM_DATA1        0x05
#define DM_CONTROL      0x10
#define DM_STATUS       0x11
#define DM_HARTINFO     0x12
#define DM_ABSTRACTCS   0x16
#define DM_COMMAND      0x17
#define DM_ABSTRACTAUTO 0x18
#define DM_PROGBUF0     0x20
#define DM_PROGBUF1     0x21
#define DM_CPBR         0x7C
#define DM_CFGR         0x7D
#define DM_SHDWCFGR     0x7E
#define DM_CHIPID       0x7F /* WCH: chip ID on newer parts, 0 on CH5xx/V103 */

/* wlink "riscvchip" family codes (wlink src/lib.rs) */
#define RV_FAMILY_CH32V103 0x01
#define RV_FAMILY_CH57X    0x02
#define RV_FAMILY_CH56X    0x03
#define RV_FAMILY_CH32V20X 0x05
#define RV_FAMILY_CH32V30X 0x06
#define RV_FAMILY_CH582    0x07
#define RV_FAMILY_CH32V003 0x09
#define RV_FAMILY_CH59X    0x0B
#define RV_FAMILY_CH643    0x0C
#define RV_FAMILY_CH32X035 0x0D
#define RV_FAMILY_CH32L103 0x0E
#define RV_FAMILY_CH641    0x49
#define RV_FAMILY_CH585    0x4B
#define RV_FAMILY_CH32V00X 0x4E
#define RV_FAMILY_CH570    0x8B

typedef struct {
    uint8_t attached;
    uint8_t family;
    uint32_t chip_id;
} rv_target_t;

extern rv_target_t rv_target;

/* AttachChip: find the target on RVSWD or SDI, identify it.
 * family_hint is the riscvchip from the last SetSpeed (0x01 = unknown).
 * Returns 0 on success. */
int rv_dm_attach(uint8_t family_hint, rv_speed_t speed);
void rv_dm_detach(void);

/* Raw DMI access with retry on SDI/RVSWD level errors. */
void rv_dm_write(uint8_t addr, uint32_t value);
int rv_dm_read(uint8_t addr, uint32_t *value);

/* Memory access through the program buffer. The hart is halted for the
 * duration and resumed afterwards if it was running. These clobber DATA0,
 * PROGBUF0/1 and ABSTRACTAUTO, so the 0x11 / 06 01 commands that use them
 * must not be interleaved with a host's own progbuf/autoexec setup (wlink
 * and probe-rs only send them right after attach). */
int rv_dm_read_mem32(uint32_t addr, uint32_t *value);
int rv_dm_read_mem8(uint32_t addr, uint8_t *value);

void rv_dm_halt(void);
void rv_dm_resume(void);

/* ndmreset pulse; the hart runs afterwards. */
void rv_dm_reset_run(void);

#endif
