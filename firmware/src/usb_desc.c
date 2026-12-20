#include "usb.h"

/* Open-source VID/PID for VIA-compatible SK61 WT59F164 firmware
 * Matches firmware/via/sk61_wt59f164_via.json */
#define USB_VID 0x1209
#define USB_PID 0x6159

const uint8_t g_hid_kbd_report_desc[] = {
    0x05, 0x01,       /* Usage Page (Generic Desktop) */
    0x09, 0x06,       /* Usage (Keyboard) */
    0xA1, 0x01,       /* Collection (Application) */
    /* Modifiers (8 bits) */
    0x05, 0x07,       /*   Usage Page (Key Codes) */
    0x19, 0xE0,       /*   Usage Minimum (224) */
    0x29, 0xE7,       /*   Usage Maximum (231) */
    0x15, 0x00,       /*   Logical Minimum (0) */
    0x25, 0x01,       /*   Logical Maximum (1) */
    0x75, 0x01,       /*   Report Size (1) */
    0x95, 0x08,       /*   Report Count (8) */
    0x81, 0x02,       /*   Input (Data, Variable, Absolute) */
    /* Reserved byte */
    0x95, 0x01,       /*   Report Count (1) */
    0x75, 0x08,       /*   Report Size (8) */
    0x81, 0x01,       /*   Input (Constant) */
    /* LED output report (5 bits + 3 pad) */
    0x95, 0x05,       /*   Report Count (5) */
    0x75, 0x01,       /*   Report Size (1) */
    0x05, 0x08,       /*   Usage Page (LEDs) */
    0x19, 0x01,       /*   Usage Minimum (1) */
    0x29, 0x05,       /*   Usage Maximum (5) */
    0x91, 0x02,       /*   Output (Data, Variable, Absolute) */
    0x95, 0x01,       /*   Report Count (1) */
    0x75, 0x03,       /*   Report Size (3) */
    0x91, 0x01,       /*   Output (Constant) */
    /* 6-key rollover array */
    0x95, 0x06,       /*   Report Count (6) */
    0x75, 0x08,       /*   Report Size (8) */
    0x15, 0x00,       /*   Logical Minimum (0) */
    0x25, 0xFF,       /*   Logical Maximum (255) */
    0x05, 0x07,       /*   Usage Page (Key Codes) */
    0x19, 0x00,       /*   Usage Minimum (0) */
    0x29, 0xFF,       /*   Usage Maximum (255) */
    0x81, 0x00,       /*   Input (Data, Array) */
    0xC0              /* End Collection */
};
const uint16_t g_hid_kbd_report_desc_len = sizeof(g_hid_kbd_report_desc);

/* Standard Windows/QMK-compatible Consumer Control HID Report Descriptor:
 * Logical/Usage Minimum = 1 (so 0x0000 is the Array "no key" release value on Windows),
 * Maximum = 0x02FF, single 16-bit LE usage word (no Report ID needed on dedicated interface). */
const uint8_t g_hid_cons_report_desc[] = {
    0x05, 0x0C,       /* Usage Page (Consumer) */
    0x09, 0x01,       /* Usage (Consumer Control) */
    0xA1, 0x01,       /* Collection (Application) */
    0x15, 0x01,       /*   Logical Minimum (1) */
    0x26, 0xFF, 0x02, /*   Logical Maximum (0x02FF) */
    0x19, 0x01,       /*   Usage Minimum (1) */
    0x2A, 0xFF, 0x02, /*   Usage Maximum (0x02FF) */
    0x75, 0x10,       /*   Report Size (16) */
    0x95, 0x01,       /*   Report Count (1) */
    0x81, 0x00,       /*   Input (Data, Array, Absolute) */
    0xC0              /* End Collection */
};
const uint16_t g_hid_cons_report_desc_len = sizeof(g_hid_cons_report_desc);

/* Standard VIA Raw HID Report Descriptor (Usage Page 0xFF60, Usage 0x61, 32-byte packets) */
const uint8_t g_hid_raw_report_desc[] = {
    0x06, 0x60, 0xFF, /* Usage Page (Vendor Defined 0xFF60) */
    0x09, 0x61,       /* Usage (0x61) */
    0xA1, 0x01,       /* Collection (Application) */
    0x09, 0x62,       /*   Usage (0x62) */
    0x15, 0x00,       /*   Logical Minimum (0) */
    0x26, 0xFF, 0x00, /*   Logical Maximum (255) */
    0x95, RAW_EPSIZE, /*   Report Count (32) */
    0x75, 0x08,       /*   Report Size (8) */
    0x81, 0x02,       /*   Input (Data, Variable, Absolute) */
    0x09, 0x63,       /*   Usage (0x63) */
    0x15, 0x00,       /*   Logical Minimum (0) */
    0x26, 0xFF, 0x00, /*   Logical Maximum (255) */
    0x95, RAW_EPSIZE, /*   Report Count (32) */
    0x75, 0x08,       /*   Report Size (8) */
    0x91, 0x02,       /*   Output (Data, Variable, Absolute) */
    0xC0              /* End Collection */
};
const uint16_t g_hid_raw_report_desc_len = sizeof(g_hid_raw_report_desc);

const uint8_t g_usb_dev_desc[18] = {
    18,               /* bLength */
    0x01,             /* bDescriptorType (Device) */
    0x00, 0x02,       /* bcdUSB 2.00 */
    0x00, 0x00, 0x00, /* Class/Sub/Proto defined per interface */
    64,               /* bMaxPacketSize0 */
    (uint8_t)(USB_VID & 0xFF), (uint8_t)(USB_VID >> 8),
    (uint8_t)(USB_PID & 0xFF), (uint8_t)(USB_PID >> 8),
    0x00, 0x02,       /* bcdDevice 2.00 (forces Windows to refresh cached HID descriptors) */
    1,                /* iManufacturer */
    2,                /* iProduct */
    0,                /* iSerialNumber */
    1                 /* bNumConfigurations */
};

#define CFG_TOTAL_LEN (9 + (9 + 9 + 7) + (9 + 9 + 7) + (9 + 9 + 7 + 7))

const uint8_t g_usb_cfg_desc[] = {
    /* Configuration Descriptor (9 bytes) */
    9, 0x02,
    (uint8_t)(CFG_TOTAL_LEN & 0xFF), (uint8_t)(CFG_TOTAL_LEN >> 8),
    3,                /* bNumInterfaces: 0=Keyboard, 1=Consumer, 2=VIA Raw HID */
    1,                /* bConfigurationValue */
    0,                /* iConfiguration */
    0xA0,             /* bmAttributes: Bus-powered + Remote Wakeup */
    250,              /* bMaxPower: 500 mA */

    /* Interface 0: Boot Keyboard (EP1 IN, 8 bytes) */
    9, 0x04, 0, 0, 1, 0x03, 0x01, 0x01, 0,
    9, 0x21, 0x11, 0x01, 0x00, 1, 0x22,
    (uint8_t)(sizeof(g_hid_kbd_report_desc) & 0xFF),
    (uint8_t)(sizeof(g_hid_kbd_report_desc) >> 8),
    7, 0x05, 0x81, 0x03, 8, 0, 1,

    /* Interface 1: Consumer Control (EP2 IN, 8 bytes) */
    9, 0x04, 1, 0, 1, 0x03, 0x00, 0x00, 0,
    9, 0x21, 0x11, 0x01, 0x00, 1, 0x22,
    (uint8_t)(sizeof(g_hid_cons_report_desc) & 0xFF),
    (uint8_t)(sizeof(g_hid_cons_report_desc) >> 8),
    7, 0x05, 0x82, 0x03, 8, 0, 10,

    /* Interface 2: VIA Raw HID (EP3 IN + EP4 OUT, 32 bytes) */
    9, 0x04, 2, 0, 2, 0x03, 0x00, 0x00, 0,
    9, 0x21, 0x11, 0x01, 0x00, 1, 0x22,
    (uint8_t)(sizeof(g_hid_raw_report_desc) & 0xFF),
    (uint8_t)(sizeof(g_hid_raw_report_desc) >> 8),
    7, 0x05, 0x83, 0x03, RAW_EPSIZE, 0, 1,
    7, 0x05, 0x04, 0x03, RAW_EPSIZE, 0, 1,
};
const uint16_t g_usb_cfg_desc_len = sizeof(g_usb_cfg_desc);

static const uint8_t s_lang_desc[] = { 4, 0x03, 0x09, 0x04 };
static const uint8_t s_mfr_desc[] = {
    18, 0x03,
    'S',0,'K',0,'Y',0,'L',0,'O',0,'O',0,'N',0,'G',0
};
static const uint8_t s_prod_desc[] = {
    34, 0x03,
    'S',0,'K',0,'6',0,'1',0,' ',0,'O',0,'p',0,'e',0,'n',0,' ',0,'V',0,'I',0,'A',0,' ',0,'F',0,'W',0
};

const uint8_t *usb_get_string_desc(uint8_t index, uint16_t *len_out) {
    switch (index) {
        case 0: *len_out = sizeof(s_lang_desc); return s_lang_desc;
        case 1: *len_out = sizeof(s_mfr_desc);  return s_mfr_desc;
        case 2: *len_out = sizeof(s_prod_desc); return s_prod_desc;
        default: return 0;
    }
}
