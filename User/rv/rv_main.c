/*
 * WCH-Link "RV mode" (1a86:8010): the native WCH RISC-V debug protocol, as
 * used by wlink, probe-rs (wlink driver) and minichlink.
 *
 * USB layout copied from a genuine WCH-LinkE v2.18 in RV mode: full speed,
 * interface 0 vendor class ff/80/55 with bulk EP 0x01/0x81 (commands) and
 * 0x02/0x82 (data), 64-byte packets, plus a CDC ACM serial port. probe-rs
 * requires the product string to be exactly "WCH-Link".
 *
 * Command frame:  81 <cmd> <len> <payload...>   (host -> EP 0x01)
 * Reply:          82 <cmd> <len> <payload...>   (EP 0x81 -> host)
 * Error reply:    81 55 01 01                    (as sent by the genuine probe)
 */
#include <string.h>
#include "rv_main.h"
#include "rv_phy.h"
#include "rv_dm.h"
#include "dap_main.h"
#include "link_mode.h"

#define RV_CMD_OUT_EP  0x01
#define RV_CMD_IN_EP   0x81
#define RV_DATA_OUT_EP 0x02
#define RV_DATA_IN_EP  0x82
#define RV_MPS         64

/* Reported firmware version / variant: identical to the genuine LinkE this
 * was tested against (820d04 02 12 12 00 => v2.18, WCH-LinkE-CH32V305). */
#define RV_FW_MAJOR   0x02
#define RV_FW_MINOR   0x12
#define RV_FW_VARIANT 0x12

/* ------------------------------------------------------------------------ */
/* Descriptors                                                               */
/* ------------------------------------------------------------------------ */

#define RV_INTF_SIZE    (9 + 4 * 7)
#define RV_CONFIG_SIZE  (9 + RV_INTF_SIZE + CDC_ACM_DESCRIPTOR_LEN)

static const uint8_t rv_device_descriptor[] = {
    USB_DEVICE_DESCRIPTOR_INIT(USB_1_1, 0xEF, 0x02, 0x01, 0x1A86, 0x8010, 0x0218, 0x01),
};

static const uint8_t rv_config_descriptor[] = {
    USB_CONFIG_DESCRIPTOR_INIT(RV_CONFIG_SIZE, 0x03, 0x01, USB_CONFIG_BUS_POWERED, 500),
    USB_INTERFACE_DESCRIPTOR_INIT(0x00, 0x00, 0x04, 0xFF, 0x80, 0x55, 0x00),
    USB_ENDPOINT_DESCRIPTOR_INIT(RV_DATA_IN_EP, USB_ENDPOINT_TYPE_BULK, RV_MPS, 0x00),
    USB_ENDPOINT_DESCRIPTOR_INIT(RV_DATA_OUT_EP, USB_ENDPOINT_TYPE_BULK, RV_MPS, 0x00),
    USB_ENDPOINT_DESCRIPTOR_INIT(RV_CMD_IN_EP, USB_ENDPOINT_TYPE_BULK, RV_MPS, 0x00),
    USB_ENDPOINT_DESCRIPTOR_INIT(RV_CMD_OUT_EP, USB_ENDPOINT_TYPE_BULK, RV_MPS, 0x00),
    CDC_ACM_DESCRIPTOR_INIT(0x01, CDC_INT_EP, CDC_OUT_EP, CDC_IN_EP, RV_MPS, 0x00),
};

static const char *rv_string_descriptors[] = {
    (const char[]){ 0x09, 0x04 },
    "CherryDAP",
    "WCH-Link", /* probe-rs matches this exactly */
};

static const uint8_t *rv_device_descriptor_cb(uint8_t speed)
{
    (void)speed;
    return rv_device_descriptor;
}

static const uint8_t *rv_config_descriptor_cb(uint8_t speed)
{
    (void)speed;
    return rv_config_descriptor;
}

static const uint8_t *rv_null_descriptor_cb(uint8_t speed)
{
    (void)speed;
    return NULL;
}

static const char *rv_string_descriptor_cb(uint8_t speed, uint8_t index)
{
    (void)speed;
    if (index == 3) {
        return serial_number_dynamic;
    }
    if (index >= sizeof(rv_string_descriptors) / sizeof(rv_string_descriptors[0])) {
        return NULL;
    }
    return rv_string_descriptors[index];
}

static const struct usb_descriptor rv_descriptor = {
    .device_descriptor_callback = rv_device_descriptor_cb,
    .config_descriptor_callback = rv_config_descriptor_cb,
    .device_quality_descriptor_callback = rv_null_descriptor_cb,
    .other_speed_descriptor_callback = rv_null_descriptor_cb,
    .string_descriptor_callback = rv_string_descriptor_cb,
};

/* ------------------------------------------------------------------------ */
/* Endpoints                                                                 */
/* ------------------------------------------------------------------------ */

static USB_NOCACHE_RAM_SECTION USB_MEM_ALIGNX uint8_t rv_cmd_buf[RV_MPS];
static USB_NOCACHE_RAM_SECTION USB_MEM_ALIGNX uint8_t rv_resp_buf[RV_MPS];
static volatile uint16_t rv_cmd_len;     /* != 0: a command is waiting */
static volatile uint8_t rv_resp_busy;

static void rv_cmd_out_cb(uint8_t busid, uint8_t ep, uint32_t nbytes)
{
    (void)busid;
    (void)ep;
    rv_cmd_len = nbytes ? (uint16_t)nbytes : 0xFFFF;
}

static void rv_cmd_in_cb(uint8_t busid, uint8_t ep, uint32_t nbytes)
{
    (void)busid;
    (void)ep;
    (void)nbytes;
    rv_resp_busy = 0;
}

static void rv_data_cb(uint8_t busid, uint8_t ep, uint32_t nbytes)
{
    (void)busid;
    (void)ep;
    (void)nbytes;
}

static struct usbd_endpoint rv_cmd_out_ep = { .ep_addr = RV_CMD_OUT_EP, .ep_cb = rv_cmd_out_cb };
static struct usbd_endpoint rv_cmd_in_ep = { .ep_addr = RV_CMD_IN_EP, .ep_cb = rv_cmd_in_cb };
static struct usbd_endpoint rv_data_out_ep = { .ep_addr = RV_DATA_OUT_EP, .ep_cb = rv_data_cb };
static struct usbd_endpoint rv_data_in_ep = { .ep_addr = RV_DATA_IN_EP, .ep_cb = rv_data_cb };
static struct usbd_interface rv_intf;

/* CDC ACM objects and buffers come from CherryDAP/dap_main.c (unused in RV
 * mode otherwise); its usb2uart bridge is reused unchanged. */
extern struct usbd_endpoint cdc_out_ep;
extern struct usbd_endpoint cdc_in_ep;
extern struct usbd_interface intf1;
extern struct usbd_interface intf2;
extern uint8_t uartrx_ringbuffer[];
extern uint8_t usbrx_ringbuffer[];
extern uint8_t usb_tmpbuffer[];

static void rv_usbd_event_handler(uint8_t busid, uint8_t event)
{
    (void)busid;
    if (event == USBD_EVENT_CONFIGURED) {
        rv_resp_busy = 0;
        rv_cmd_len = 0;
        usbd_ep_start_read(0, RV_CMD_OUT_EP, rv_cmd_buf, RV_MPS);
        usbd_ep_start_read(0, CDC_OUT_EP, usb_tmpbuffer, RV_MPS);
    }
}

/* ------------------------------------------------------------------------ */
/* Commands                                                                  */
/* ------------------------------------------------------------------------ */

static uint8_t speed_family = RV_FAMILY_CH32V103;
static rv_speed_t host_speed = RV_SPEED_HIGH;

static int reply(uint8_t *resp, uint8_t cmd, const uint8_t *payload, uint8_t len)
{
    if (len > RV_MPS - 3) {
        len = RV_MPS - 3;
    }
    resp[0] = 0x82;
    resp[1] = cmd;
    resp[2] = len;
    memcpy(&resp[3], payload, len);
    return 3 + len;
}

static int reply_error(uint8_t *resp)
{
    resp[0] = 0x81;
    resp[1] = 0x55;
    resp[2] = 0x01;
    resp[3] = 0x01;
    return 4;
}

static void put_be32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)v;
}

static uint32_t get_be32(const uint8_t *p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
}

/* 0x08: raw DMI access. payload: addr, data(BE32), op; reply: same layout,
 * op = 0 ok / 2 failed / 3 busy. A read returns its own result. */
static int cmd_dmi(const uint8_t *p, uint8_t len, uint8_t *resp)
{
    uint8_t out[6];
    uint32_t data;

    if (len < 6) {
        return reply_error(resp);
    }
    out[0] = p[0];
    data = get_be32(&p[1]);
    out[5] = 0;

    if (rv_phy_get_mode() == RV_PHY_NONE) {
        /* wlink's "not attached" marker */
        out[0] = 0x7D;
        data = 0xFFFFFFFF;
        out[5] = 3;
    } else if (p[5] == 1) {
        if (rv_dm_read(p[0], &data) != 0) {
            out[5] = 2;
        }
    } else if (p[5] == 2) {
        rv_dm_write(p[0], data);
    }
    put_be32(&out[1], data);
    return reply(resp, 0x08, out, 6);
}

/* 0x11: ESIG (flash size, UID, chip id), non-standard raw layout */
static int cmd_chip_info(uint8_t *resp)
{
    static const uint32_t addrs[] = { 0x1FFFF7E0, 0x1FFFF7E8, 0x1FFFF7EC, 0x1FFFF7F0, 0x1FFFF7C4 };
    uint32_t v;

    if (!rv_target.attached) {
        return reply_error(resp);
    }
    for (int i = 0; i < 5; i++) {
        if (rv_dm_read_mem32(addrs[i], &v) != 0) {
            return reply_error(resp);
        }
        put_be32(&resp[i * 4], v);
    }
    return 20;
}

/* 0x06 0x01: read protection. 01 = protected, 02 = not protected */
static int cmd_check_protect(uint8_t *resp)
{
    uint32_t v = 0;
    uint8_t r = 0x02;

    if (!rv_target.attached) {
        return reply_error(resp);
    }
    if (rv_target.family == RV_FAMILY_CH570) {
        /* funprog: options at 0x40001058, bit 23 or 21 => protected */
        if (rv_dm_read_mem32(0x40001058, &v) == 0 && (v & 0x00A00000)) {
            r = 0x01;
        }
    } else if (rv_dm_read_mem32(0x4002201C, &v) == 0 && (v & 0x2)) { /* FLASH_OBR.RDPRT */
        r = 0x01;
    }
    return reply(resp, 0x06, &r, 1);
}

static int cmd_control(const uint8_t *p, uint8_t len, uint8_t *resp)
{
    uint8_t out[5];

    if (len < 1) {
        return reply_error(resp);
    }
    switch (p[0]) {
        case 0x01: /* GetProbeInfo */
            out[0] = RV_FW_MAJOR;
            out[1] = RV_FW_MINOR;
            out[2] = RV_FW_VARIANT;
            out[3] = 0x00;
            return reply(resp, 0x0D, out, 4);

        case 0x02: /* AttachChip */
            if (rv_dm_attach(speed_family, host_speed) != 0) {
                return reply_error(resp);
            }
            out[0] = rv_target.family;
            put_be32(&out[1], rv_target.chip_id);
            return reply(resp, 0x0D, out, 5);

        case 0x09: /* power outputs are switched on at boot (main.c) */
        case 0x0B:
            return reply(resp, 0x0D, p, 1);

        case 0x0E: /* RST pin: 13 low, 14 high, 15 float */
            if (len >= 2) {
                rv_phy_reset_pin(p[1] == 0x13);
                return reply(resp, 0x0D, p, 1);
            }
            return reply_error(resp);

        case 0xEE: /* SDI print: not supported yet */
            out[0] = 0xFF;
            return reply(resp, 0x0D, out, 1);

        case 0xFF: /* OptEnd / detach */
            rv_dm_detach();
            return reply(resp, 0x0D, p, 1);

        default:
            return reply_error(resp);
    }
}

static int rv_process(const uint8_t *req, uint16_t n, uint8_t *resp)
{
    if (n < 3 || req[0] != 0x81 || req[2] > n - 3) {
        return reply_error(resp);
    }
    uint8_t cmd = req[1];
    uint8_t len = req[2];
    const uint8_t *p = &req[3];

    switch (cmd) {
        case 0x0D:
            return cmd_control(p, len, resp);

        case 0x0C: /* SetSpeed: riscvchip, speed */
            if (len >= 2) {
                speed_family = p[0];
                host_speed = (p[1] >= RV_SPEED_HIGH && p[1] <= RV_SPEED_LOW) ? (rv_speed_t)p[1] : RV_SPEED_HIGH;
                rv_phy_set_speed(host_speed);
                uint8_t ok = 0x01;
                return reply(resp, 0x0C, &ok, 1);
            }
            return reply_error(resp);

        case 0x08:
            return cmd_dmi(p, len, resp);

        case 0x11:
            return cmd_chip_info(resp);

        case 0x06:
            if (len >= 1 && p[0] == 0x01) {
                return cmd_check_protect(resp);
            }
            if (len >= 1 && p[0] == 0x04) { /* CheckReadProtectEx: not write protected */
                uint8_t r = 0x00;
                return reply(resp, 0x06, &r, 1);
            }
            return reply_error(resp);

        case 0x0B: /* Reset: 01 quit reset (run), 02 chip, 03 normal */
            if (!rv_target.attached) {
                return reply_error(resp);
            }
            rv_dm_reset_run();
            return reply(resp, 0x0B, p, len);

        case 0x0E: /* DisableDebug */
            return reply(resp, 0x0E, p, len);

        case 0x0F: /* 0F 01: SetIAPMode -> ROM bootloader */
            if (len >= 1 && p[0] == 0x01) {
                link_mode_request_isp();
                return reply(resp, 0x0F, p, 1);
            }
            return reply_error(resp);

        case 0xFF: /* FF 41: switch to DAP mode */
            if (len >= 1 && p[0] == 0x41) {
                link_mode_request_switch(LINK_MODE_DAP);
                return reply(resp, 0xFF, p, 1);
            }
            return reply_error(resp);

        default:
            return reply_error(resp);
    }
}

/* ------------------------------------------------------------------------ */

void rv_main(void)
{
    rv_phy_init();

    chry_ringbuffer_init(&g_uartrx, uartrx_ringbuffer, CONFIG_UARTRX_RINGBUF_SIZE);
    chry_ringbuffer_init(&g_usbrx, usbrx_ringbuffer, CONFIG_USBRX_RINGBUF_SIZE);

    usbd_desc_register(0, &rv_descriptor);
    usbd_add_interface(0, &rv_intf);
    usbd_add_endpoint(0, &rv_cmd_out_ep);
    usbd_add_endpoint(0, &rv_cmd_in_ep);
    usbd_add_endpoint(0, &rv_data_out_ep);
    usbd_add_endpoint(0, &rv_data_in_ep);
    usbd_add_interface(0, usbd_cdc_acm_init_intf(0, &intf1));
    usbd_add_interface(0, usbd_cdc_acm_init_intf(0, &intf2));
    usbd_add_endpoint(0, &cdc_out_ep);
    usbd_add_endpoint(0, &cdc_in_ep);
    usbd_initialize(0, USBHS_BASE, rv_usbd_event_handler);

    /* The genuine RV mode is full speed with 64-byte packets. The CherryUSB
     * port selects HS at build time, so drop the pull-up, switch the
     * controller to FS and reconnect before the host starts enumerating. */
    USBHSD->CONTROL &= ~((1 << 4) | (3 << 5)); /* DEV_PU_EN, speed = FS */
    Delay_Ms(2);
    USBHSD->CONTROL |= (1 << 4);
}

void rv_poll(void)
{
    if (rv_cmd_len && !rv_resp_busy) {
        uint16_t n = (rv_cmd_len == 0xFFFF) ? 0 : rv_cmd_len;
        int len = rv_process(rv_cmd_buf, n, rv_resp_buf);

        rv_cmd_len = 0;
        rv_resp_busy = 1;
        usbd_ep_start_write(0, RV_CMD_IN_EP, rv_resp_buf, (uint32_t)len);
        usbd_ep_start_read(0, RV_CMD_OUT_EP, rv_cmd_buf, RV_MPS);
    }
    chry_dap_usb2uart_handle();
}
