#include "wt59f164.h"
#include "usb.h"

/* WT59F164 Full-Speed USB Device Driver.
 *
 * Key hardware notes:
 *  - USB_USBFI2 (0x207844) clears interrupt bits by writing ~bit (write-0-to-clear).
 *  - USB_USBFI_CLR (0x207840) clears endpoint bits by writing bit (write-1-to-clear).
 *  - USB_EPINDEX is saved and restored across both USB ISRs.
 *  - SET_ADDRESS commits USB_FADDR only AFTER the EP0 status-stage ZLP ACK.
 */

static volatile uint8_t  g_usb_config = 0;
static volatile uint8_t  g_usb_pending_addr = 0;
static volatile bool     g_usb_set_addr_flag = false;
static volatile bool     g_usb_suspended = false;
static volatile uint8_t  g_kbd_leds = 0;
static volatile uint8_t  g_hid_protocol = 1;
static volatile uint8_t  g_hid_idle = 0;

/* EP0 multi-packet IN transfer state */
static const uint8_t *g_ep0_tx_ptr = 0;
static volatile uint16_t g_ep0_tx_rem = 0;
static volatile bool g_ep0_expect_led_out = false;

/* Endpoint TX ready flags */
static volatile bool g_ep1_busy = false;
static volatile bool g_ep2_busy = false;
static volatile bool g_ep3_busy = false;

/* Pending VIA Raw HID OUT buffer (processed in main loop, never in ISR) */
static uint8_t g_raw_rx_buf[RAW_EPSIZE];
static volatile bool g_raw_rx_ready = false;

static void ep0_stall(void) {
    USB_EPINDEX = 0;
    USB_EPCON |= 0xC0UL; /* RXSTL | TXSTL */
}

static void usb_tx_clear_fifo(void) {
    USB_TXCON = 0x80UL;
    /* WT59F164 TXCLR crosses the APB->USB clock domain; writing USB_TXDAT
     * immediately (1 cycle under -O2 loop unrolling) drops byte 0! */
    for (volatile uint32_t d = 0; d < 8U; d++) {
        (void)USB_TXFLG;
    }
}

static void ep0_send_chunk(void) {
    USB_EPINDEX = 0;
    if (USB_TXFLG & 0x04UL) return; /* TXFULL */
    if (USB_TXFLG & 0x01UL) usb_tx_clear_fifo(); /* Clear overflow */

    uint16_t n = g_ep0_tx_rem;
    if (n > 64U) n = 64U;
    for (uint16_t i = 0; i < n; i++) {
        USB_TXDAT = g_ep0_tx_ptr[i];
    }
    g_ep0_tx_ptr += n;
    g_ep0_tx_rem -= n;
    USB_TXCNT = n;
}

static void ep0_start_in(const uint8_t *data, uint16_t len, uint16_t req_len) {
    if (len > req_len) len = req_len;
    g_ep0_tx_ptr = data;
    g_ep0_tx_rem = len;
    ep0_send_chunk();
}

static void ep0_send_zlp(void) {
    g_ep0_tx_ptr = 0;
    g_ep0_tx_rem = 0;
    USB_EPINDEX = 0;
    USB_TXCON = 0x80UL;
    USB_TXCNT = 0;
}

static void ep_config_in(uint8_t ep) {
    USB_EPINDEX = ep;
    USB_EPCON  = 0x03UL;        /* TXOE | TXEPEN */
    USB_TXCON  = 0x80UL;        /* TXCLR */
    USB_TXSTAT = ~0x80UL;       /* Reset DATA0 toggle */
}

static void ep_config_out(uint8_t ep) {
    USB_EPINDEX = ep;
    USB_EPCON  = 0x0CUL;        /* RXIE | RXEPEN */
    USB_RXCON  = 0x90UL;        /* RXCLR | RXFFRC */
    USB_RXSTAT = ~0x80UL;       /* Reset DATA0 toggle */
}

static void ep_disable(uint8_t ep) {
    USB_EPINDEX = ep;
    USB_EPCON = 0;
}

static void usb_reset_state(void) {
    g_usb_config = 0;
    g_usb_pending_addr = 0;
    g_usb_set_addr_flag = false;
    g_usb_suspended = false;
    g_ep0_tx_ptr = 0;
    g_ep0_tx_rem = 0;
    g_ep0_expect_led_out = false;
    g_ep1_busy = false;
    g_ep2_busy = false;
    g_ep3_busy = false;
    g_raw_rx_ready = false;

    USB_FADDR   = 0;
    USB_USBFIE  = 0x3FUL;       /* EP0 TX/RX + EP1..EP4 */
    USB_USBFIE2 = 0x62UL;       /* RESUME | SUSPEND | USBRST */

    USB_EPINDEX = 0;
    USB_TXCON   = 0x80UL;
    USB_RXCON   = 0x90UL;
    USB_EPCON   = 0x2FUL;       /* CTLEP | RXIE | RXEPEN | TXOE | TXEPEN */

    ep_disable(1);
    ep_disable(2);
    ep_disable(3);
    ep_disable(4);
}

static void handle_setup(const uint8_t s[8]) {
    uint8_t  bmReq  = s[0];
    uint8_t  bReq   = s[1];
    uint16_t wValue = (uint16_t)s[2] | ((uint16_t)s[3] << 8);
    uint16_t wIndex = (uint16_t)s[4] | ((uint16_t)s[5] << 8);
    uint16_t wLen   = (uint16_t)s[6] | ((uint16_t)s[7] << 8);

    static uint8_t small_buf[2];
    g_ep0_expect_led_out = false;

    uint8_t req_type = bmReq & 0x60U;
    if (req_type == 0x00U) {
        /* Standard USB Device / Interface / Endpoint Requests */
        switch (bReq) {
            case 0x00: /* GET_STATUS */
                small_buf[0] = 0;
                small_buf[1] = 0;
                ep0_start_in(small_buf, 2, wLen);
                return;
            case 0x01: /* CLEAR_FEATURE */
            case 0x03: /* SET_FEATURE */
                if ((bmReq & 0x1FU) == 0x02U && wValue == 0) {
                    uint8_t ep = (uint8_t)(wIndex & 0x0FU);
                    if (ep >= 1 && ep <= 4) {
                        USB_EPINDEX = ep;
                        if (bReq == 0x01) {
                            USB_EPCON &= ~0xC0UL;
                            if (wIndex & 0x80U) USB_TXSTAT = ~0x80UL;
                            else                USB_RXSTAT = ~0x80UL;
                        } else {
                            USB_EPCON |= 0xC0UL;
                        }
                    }
                }
                ep0_send_zlp();
                return;
            case 0x05: /* SET_ADDRESS (deferred until status ZLP ACK!) */
                g_usb_pending_addr = (uint8_t)(wValue & 0x7FU);
                g_usb_set_addr_flag = true;
                ep0_send_zlp();
                return;
            case 0x06: { /* GET_DESCRIPTOR */
                uint8_t dtype  = (uint8_t)(wValue >> 8);
                uint8_t dindex = (uint8_t)(wValue & 0xFFU);
                if (dtype == 0x01) {
                    ep0_start_in(g_usb_dev_desc, sizeof(g_usb_dev_desc), wLen);
                    return;
                } else if (dtype == 0x02) {
                    ep0_start_in(g_usb_cfg_desc, g_usb_cfg_desc_len, wLen);
                    return;
                } else if (dtype == 0x03) {
                    uint16_t slen = 0;
                    const uint8_t *sd = usb_get_string_desc(dindex, &slen);
                    if (sd) { ep0_start_in(sd, slen, wLen); return; }
                } else if (dtype == 0x21) { /* HID Descriptor (within Config Descriptor) */
                    if (wIndex == 0) {
                        ep0_start_in(&g_usb_cfg_desc[18], 9, wLen);
                        return;
                    } else if (wIndex == 1) {
                        ep0_start_in(&g_usb_cfg_desc[43], 9, wLen);
                        return;
                    } else if (wIndex == 2) {
                        ep0_start_in(&g_usb_cfg_desc[68], 9, wLen);
                        return;
                    }
                } else if (dtype == 0x22) { /* HID Report Descriptor */
                    if (wIndex == 0) {
                        ep0_start_in(g_hid_kbd_report_desc, g_hid_kbd_report_desc_len, wLen);
                        return;
                    } else if (wIndex == 1) {
                        ep0_start_in(g_hid_cons_report_desc, g_hid_cons_report_desc_len, wLen);
                        return;
                    } else if (wIndex == 2) {
                        ep0_start_in(g_hid_raw_report_desc, g_hid_raw_report_desc_len, wLen);
                        return;
                    }
                }
                ep0_stall();
                return;
            }
            case 0x08: /* GET_CONFIGURATION */
                small_buf[0] = g_usb_config;
                ep0_start_in(small_buf, 1, wLen);
                return;
            case 0x09: /* SET_CONFIGURATION */
                g_usb_config = (uint8_t)(wValue & 0xFFU);
                if (g_usb_config == 1) {
                    ep_config_in(1);
                    ep_config_in(2);
                    ep_config_in(3);
                    ep_config_out(4);
                    g_ep1_busy = g_ep2_busy = g_ep3_busy = false;
                } else {
                    ep_disable(1); ep_disable(2); ep_disable(3); ep_disable(4);
                }
                ep0_send_zlp();
                return;
            case 0x0A: /* GET_INTERFACE */
                small_buf[0] = 0;
                ep0_start_in(small_buf, 1, wLen);
                return;
            case 0x0B: /* SET_INTERFACE */
                ep0_send_zlp();
                return;
            default:
                ep0_stall();
                return;
        }
    } else if (req_type == 0x20U) {
        /* HID Class Requests */
        switch (bReq) {
            case 0x01: /* GET_REPORT */
                small_buf[0] = 0;
                ep0_start_in(small_buf, 1, wLen);
                return;
            case 0x02: /* GET_IDLE */
                small_buf[0] = g_hid_idle;
                ep0_start_in(small_buf, 1, wLen);
                return;
            case 0x03: /* GET_PROTOCOL */
                small_buf[0] = g_hid_protocol;
                ep0_start_in(small_buf, 1, wLen);
                return;
            case 0x09: /* SET_REPORT (e.g., CapsLock LEDs on Interface 0) */
                if (wLen > 0) {
                    g_ep0_expect_led_out = (wIndex == 0);
                    /* Data arrives in subsequent EP0 OUT packet; status ZLP sent there */
                    return;
                }
                ep0_send_zlp();
                return;
            case 0x0A: /* SET_IDLE */
                g_hid_idle = (uint8_t)(wValue >> 8);
                ep0_send_zlp();
                return;
            case 0x0B: /* SET_PROTOCOL */
                g_hid_protocol = (uint8_t)(wValue & 0xFFU);
                ep0_send_zlp();
                return;
            default:
                ep0_stall();
                return;
        }
    } else {
        ep0_stall();
    }
}

void usb_init(void) {
    /* Mux GPIOA11 (DM) and GPIOA12 (DP) to USB special function (cleared by SYS_RST!) */
    GPIOA->ACT &= ~((1UL << 11) | (1UL << 12));
    GPIOA->REN |=  ((1UL << 11) | (1UL << 12)); /* Disable GPIO pull-ups on DM/DP */

    /* USB transceiver bring-up sequence */
    USB_SIEI = 0x00UL;
    delay_ms(5);
    USB_SIEI = 0xA8UL;          /* Enable transceiver + PSOF (DP pull-up still OFF) */
    usb_reset_state();
    USB_USBFI_CLR = 0xFFUL;
    USB_SIEI = 0xAAUL;          /* Enable 1.5k DP pull-up -> host detects device */
}

void usb_bus_irq_handler(void) {
    uint32_t saved_ep = USB_EPINDEX & 0x07UL;
    uint32_t fi2 = USB_USBFI2;

    if (fi2 & 0x80UL) {         /* USBRST_INT */
        USB_USBFI2 = ~0x80UL;   /* Write-0-to-clear quirk! */
        usb_reset_state();
    }
    if (fi2 & 0x40UL) {         /* RESUME_INT */
        USB_USBFI2 = ~0x40UL;
        g_usb_suspended = false;
    }
    if (fi2 & 0x20UL) {         /* SUSPEND_INT */
        USB_USBFI2 = ~0x20UL;
        g_usb_suspended = true;
    }
    if (fi2 & 0x08UL) {         /* SOF_INT */
        USB_USBFI2 = ~0x08UL;
    }

    USB_EPINDEX = saved_ep;
}

void usb_ep_irq_handler(void) {
    uint32_t saved_ep = USB_EPINDEX & 0x07UL;
    uint32_t fi = USB_USBFI;

    /* Bit 0: EP0 TX complete */
    if (fi & 0x01UL) {
        USB_USBFI_CLR = 0x01UL;
        USB_EPINDEX = 0;
        if (USB_TXSTAT & 0x01UL) { /* TXACK */
            if (g_usb_set_addr_flag) {
                g_usb_set_addr_flag = false;
                USB_FADDR = g_usb_pending_addr;
            } else if (g_ep0_tx_rem > 0) {
                ep0_send_chunk();
            }
        }
    }

    /* Bit 1: EP0 RX (SETUP or OUT data stage) */
    if (fi & 0x02UL) {
        USB_USBFI_CLR = 0x02UL;
        USB_EPINDEX = 0;
        uint32_t rstat = USB_RXSTAT & 0xFFUL;
        uint32_t rcnt  = USB_RXCNT  & 0x7FUL;

        if (rstat & 0x01UL) { /* RXACK */
            if (rstat & 0x10UL) { /* RXSETUP */
                USB_RXSTAT &= ~0x10UL;
                USB_EPCON  &= ~0xC0UL;
                USB_TXCON   = 0x80UL;
                uint8_t setup[8] = { 0 };
                for (uint32_t i = 0; i < rcnt && i < 8; i++) {
                    setup[i] = (uint8_t)(USB_RXDAT & 0xFFUL);
                }
                USB_RXSTAT = ~0x40UL; /* Clear STOVW */
                USB_RXCON  = 0x90UL;
                USB_EPCON  = 0x2FUL;
                handle_setup(setup);
            } else {
                /* Control OUT data stage (e.g. CapsLock LED report or status OUT ZLP) */
                uint8_t out_first = 0;
                for (uint32_t i = 0; i < rcnt; i++) {
                    uint8_t b = (uint8_t)(USB_RXDAT & 0xFFUL);
                    if (i == 0) out_first = b;
                }
                USB_RXCON = 0x90UL;
                if (g_ep0_expect_led_out) {
                    g_ep0_expect_led_out = false;
                    g_kbd_leds = out_first;
                    ep0_send_zlp();
                }
            }
        } else {
            USB_RXCON = 0x90UL;
        }
    }

    /* Bit 2: EP1 IN complete (Keyboard) */
    if (fi & 0x04UL) {
        USB_USBFI_CLR = 0x04UL;
        g_ep1_busy = false;
    }

    /* Bit 3: EP2 IN complete (Consumer) */
    if (fi & 0x08UL) {
        USB_USBFI_CLR = 0x08UL;
        g_ep2_busy = false;
    }

    /* Bit 4: EP3 IN complete (VIA Raw HID IN) */
    if (fi & 0x10UL) {
        USB_USBFI_CLR = 0x10UL;
        g_ep3_busy = false;
    }

    /* Bit 5: EP4 OUT received (VIA Raw HID OUT) */
    if (fi & 0x20UL) {
        USB_USBFI_CLR = 0x20UL;
        USB_EPINDEX = 4;
        uint32_t cnt = USB_RXCNT & 0x7FUL;
        if (!g_raw_rx_ready) {
            for (uint32_t i = 0; i < RAW_EPSIZE; i++) g_raw_rx_buf[i] = 0;
            for (uint32_t i = 0; i < cnt; i++) {
                uint8_t b = (uint8_t)(USB_RXDAT & 0xFFUL);
                if (i < RAW_EPSIZE) g_raw_rx_buf[i] = b;
            }
            if (cnt > 0) g_raw_rx_ready = true;
        } else {
            for (uint32_t i = 0; i < cnt; i++) (void)USB_RXDAT;
        }
        USB_RXCON = 0x90UL;
    }

    USB_EPINDEX = saved_ep;
}

static bool ep_send_in(uint8_t ep, volatile bool *busy, const uint8_t *data, uint8_t len) {
    if (g_usb_config != 1 || *busy) return false;
    irq_disable();
    *busy = true;
    USB_EPINDEX = ep;
    usb_tx_clear_fifo();
    for (uint8_t i = 0; i < len; i++) {
        USB_TXDAT = data[i];
    }
    USB_TXCNT = len;
    irq_enable();
    return true;
}

bool usb_is_configured(void) { return g_usb_config == 1; }
bool usb_is_suspended(void)  { return g_usb_suspended; }
uint8_t usb_get_kbd_leds(void) { return g_kbd_leds; }

bool usb_send_keyboard(const uint8_t report[8]) {
    return ep_send_in(1, &g_ep1_busy, report, 8);
}

bool usb_send_consumer(uint16_t usage) {
    uint8_t pkt[2] = { (uint8_t)(usage & 0xFFU), (uint8_t)(usage >> 8) };
    return ep_send_in(2, &g_ep2_busy, pkt, 2);
}

bool usb_send_raw_hid(const uint8_t data[RAW_EPSIZE]) {
    return ep_send_in(3, &g_ep3_busy, data, RAW_EPSIZE);
}

void usb_task(void) {
    if (g_raw_rx_ready) {
        uint8_t pkt[RAW_EPSIZE];
        irq_disable();
        for (uint8_t i = 0; i < RAW_EPSIZE; i++) pkt[i] = g_raw_rx_buf[i];
        g_raw_rx_ready = false;
        irq_enable();

        via_process_packet(pkt);
        /* Wait briefly if EP3 is still sending previous reply */
        uint32_t start = timer_read_ms();
        while (!usb_send_raw_hid(pkt)) {
            if ((uint32_t)(timer_read_ms() - start) > 50U) break;
        }
    }
}
