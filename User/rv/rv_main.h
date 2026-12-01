#ifndef RV_MAIN_H
#define RV_MAIN_H

/* Set up USB as WCH-Link RV mode (1a86:8010). */
void rv_main(void);
/* Call from the main loop. */
void rv_poll(void);

#endif
