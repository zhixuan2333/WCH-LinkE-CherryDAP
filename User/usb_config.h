/*
 * Copyright (c) 2022, sakumisu
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef CHERRYUSB_CONFIG_H
#define CHERRYUSB_CONFIG_H

/* CherryUSB v1.6.x device-only configuration for CH32V305 (USBHS) */

/* ================ USB common Configuration ================ */

#define CONFIG_USB_PRINTF(...)

#ifndef CONFIG_USB_DBG_LEVEL
#define CONFIG_USB_DBG_LEVEL USB_DBG_ERROR
#endif

#define CONFIG_USB_HS

/* data align size when use dma */
#define CONFIG_USB_ALIGN_SIZE 4

/* attribute data into no cache ram.
 * CH32V305 has no D-cache; ".bss.*" makes GCC emit NOBITS so the buffers are
 * zeroed by startup and not stored in flash. */
#define USB_NOCACHE_RAM_SECTION __attribute__((section(".bss.noncacheable")))

/* ================= USB Device Stack Configuration ================ */

/* Ep0 in and out transfer buffer */
#define CONFIG_USBDEV_REQUEST_BUFFER_LEN 512

/* descriptors are provided through struct usb_descriptor callbacks */
#define CONFIG_USBDEV_ADVANCE_DESC

#define CONFIG_USBDEV_MSC_MAX_LUN             1
#define CONFIG_USBDEV_MSC_MAX_BUFSIZE         512
#define CONFIG_USBDEV_MSC_MANUFACTURER_STRING ""
#define CONFIG_USBDEV_MSC_PRODUCT_STRING      ""
#define CONFIG_USBDEV_MSC_VERSION_STRING      "0.01"

/* ================ USB Device Port Configuration ================*/

#define CONFIG_USBDEV_MAX_BUS 1
#define CONFIG_USBDEV_EP_NUM  16

#define USBD_VID           0x0D28
#define USBD_PID           0x0204
#define USBD_MAX_POWER     500
#define USBD_LANGID_STRING 1033

#endif
