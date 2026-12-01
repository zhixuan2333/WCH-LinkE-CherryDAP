#ifndef RV_PHY_H
#define RV_PHY_H

#include <stdint.h>

/*
 * Physical layers of the WCH RISC-V debug interface. Both carry plain
 * "DM register (7-bit address) <- / -> 32-bit value" transactions.
 *
 *  RVSWD (2-wire, SWDIO + SWCLK): CH32V10x/20x/30x, CH5xx (e.g. CH572), ...
 *    Host frame, MSB first, bits sampled on SWCLK rising edge:
 *      start (DIO low while CLK high) | addr[7] | R/W(1=write) | parity |
 *      3 turnaround bits | 2 bits "0 0" | data[32] | parity |
 *      3 turnaround bits | "1 0" | stop
 *    Parity is even over addr+R/W and over data respectively.
 *
 *  SDI / SWIO (1-wire, SWDIO only): CH32V003/V00x, CH641, CH643, X035, ...
 *    start '1' | addr[7] | R/W(1=write) | data[32], pulse-width encoded:
 *    '1' = short low pulse, '0' = long low pulse. For a read the host sends
 *    32 short pulses and the target stretches the low phase to send '0'.
 *
 * References: ch32fun minichlink/funprog/funprog_rvswdio.h and its
 * platform PHYs (esp32s2-cookbook, rv003usb), QingKe debug manuals.
 *
 * Pins (WCH-LinkE): SWDIO = PA13, SWCLK = PA14.
 */

typedef enum {
    RV_PHY_NONE = 0,
    RV_PHY_SDI = 1,
    RV_PHY_RVSWD = 2,
} rv_phy_mode_t;

/* wlink Speed values (SetSpeed command) */
typedef enum {
    RV_SPEED_HIGH = 1,
    RV_SPEED_MEDIUM = 2,
    RV_SPEED_LOW = 3,
} rv_speed_t;

void rv_phy_init(void);
void rv_phy_release(void); /* tri-state the debug pins */
void rv_phy_set_mode(rv_phy_mode_t mode);
rv_phy_mode_t rv_phy_get_mode(void);
void rv_phy_set_speed(rv_speed_t speed);

void rv_phy_write(uint8_t addr, uint32_t value);
/* 0 on success, negative on parity error / no answer */
int rv_phy_read(uint8_t addr, uint32_t *value);

/* target nRESET (PC8), open drain */
void rv_phy_reset_pin(int asserted);

#endif
