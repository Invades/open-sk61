#ifndef USB_H
#define USB_H

#include <stdint.h>
#include <stdbool.h>

#define RAW_EPSIZE 32

void usb_init(void);
bool usb_is_configured(void);
bool usb_is_suspended(void);
uint8_t usb_get_kbd_leds(void);

bool usb_send_keyboard(const uint8_t report[8]);
bool usb_send_consumer(uint16_t usage);
bool usb_send_raw_hid(const uint8_t data[RAW_EPSIZE]);

/* Implemented by via.c: called from main loop when a 32-byte VIA Raw HID packet arrives */
void via_process_packet(uint8_t data[RAW_EPSIZE]);
void usb_task(void);

/* Interrupt handlers called from start.S */
void usb_bus_irq_handler(void);
void usb_ep_irq_handler(void);

/* Descriptors in usb_desc.c */
extern const uint8_t g_usb_dev_desc[18];
extern const uint8_t g_usb_cfg_desc[];
extern const uint16_t g_usb_cfg_desc_len;
extern const uint8_t g_hid_kbd_report_desc[];
extern const uint16_t g_hid_kbd_report_desc_len;
extern const uint8_t g_hid_cons_report_desc[];
extern const uint16_t g_hid_cons_report_desc_len;
extern const uint8_t g_hid_raw_report_desc[];
extern const uint16_t g_hid_raw_report_desc_len;
const uint8_t *usb_get_string_desc(uint8_t index, uint16_t *len_out);

#endif /* USB_H */
