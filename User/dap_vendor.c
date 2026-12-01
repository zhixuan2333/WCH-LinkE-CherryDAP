/*
 * CMSIS-DAP vendor commands for WCH-LinkE.
 *
 * Replaces CherryDAP/DAP/Source/DAP_vendor.c (excluded from the build) by
 * overriding the weak DAP_ProcessVendorCommand() in DAP.c.
 */
#include "DAP_config.h"
#include "DAP.h"
#include "link_mode.h"

/*
 * ID_DAP_Vendor1 (0x81): WCH mode switch.
 *
 * wlink `mode-switch --rv` writes the raw bytes 81 ff 01 52 to the DAP OUT
 * endpoint (src/probe.rs, switch_from_dap_to_rv) and does not read a reply.
 * The bytes after the command ID mirror the RV-mode frame layout:
 * [cmd=0xff] [len=0x01] [arg=0x52 'R'].
 */
#define WCH_MODE_CMD    0xFF
#define WCH_MODE_TO_RV  0x52
#define WCH_MODE_TO_DAP 0x41
/* Extension (not in the genuine firmware's DAP mode): 81 0f 01 01 reboots
 * into the ROM ISP bootloader, same bytes as RV-mode SetIAPMode. */
#define WCH_IAP_CMD     0x0F

uint32_t DAP_ProcessVendorCommand(const uint8_t *request, uint8_t *response)
{
    uint32_t num = (1U << 16) | 1U;

    *response++ = *request; /* copy Command ID */

    switch (*request++) {
        case ID_DAP_Vendor1:
            if (request[0] == WCH_MODE_CMD && request[1] == 0x01) {
                num += 3U << 16;
                if (request[2] == WCH_MODE_TO_RV) {
                    link_mode_request_switch(LINK_MODE_RV);
                    *response = DAP_OK;
                } else {
                    *response = DAP_ERROR;
                }
                num++;
            } else if (request[0] == WCH_IAP_CMD && request[1] == 0x01 && request[2] == 0x01) {
                num += 3U << 16;
                link_mode_request_isp();
                *response = DAP_OK;
                num++;
            }
            break;

        default:
            break;
    }

    return num;
}
