#ifndef LINK_MODE_H
#define LINK_MODE_H

#include <stdint.h>

typedef enum {
    LINK_MODE_RV = 0,  /* WCH-Link RV mode, 1a86:8010 */
    LINK_MODE_DAP = 1, /* CMSIS-DAP mode,   1a86:8012 */
} link_mode_t;

/* Mode used when nothing valid is stored (fresh flash, interrupted write).
 * DAP is the default because it is the fully working mode of this firmware;
 * the genuine WCH-LinkE ships in RV mode. */
#ifndef LINK_MODE_DEFAULT
#define LINK_MODE_DEFAULT LINK_MODE_DAP
#endif

link_mode_t link_mode_load(void);
void link_mode_save(link_mode_t mode);

/* Ask the main loop to store `mode` and reset. Safe to call from command
 * handlers: the switch happens after the current response has been sent. */
void link_mode_request_switch(link_mode_t mode);

/* Ask the main loop to reboot into the ROM USB ISP bootloader (wchisp),
 * the software equivalent of holding the IAP button. */
void link_mode_request_isp(void);

/* Call from the main loop. Performs a pending switch (does not return). */
void link_mode_poll(void);

#endif
