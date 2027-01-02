#include "wt59f164.h"
#include "matrix.h"
#include "board.h"
#include "usb.h"
#include "keymap.h"
#include "macro.h"
#include "rgb.h"
#include "spi_flash.h"
#include "storage.h"

/* Auto-recovery timeout: if USB fails to enumerate within 60 seconds
 * of power-up, automatically reboot straight back into factory CDBoot (1EA7:0905). */
#ifndef USB_ENUM_GUARD_MS
#define USB_ENUM_GUARD_MS 60000UL
#endif

void hw0_irq_handler(void) {
    uint32_t flags = INT0_0_FLAG;
    if (flags & INT0_TIMER0_BIT) {
        timer0_irq();
    }
    if (flags & INT0_TIMER1_BIT) {
        rgb_timer1_irq();
    }
    if (flags & INT0_TIMER3_BIT) {
        matrix_timer3_irq();
    }
}

int main(void) {
    /* WDT (~8.1s on independent 128 kHz RC) + BMIA mailbox were ALREADY armed
     * by _start before reaching main(). */

    /* 1. Reset peripherals cleanly */
    SYS_RST = 0xFFFFFFFFUL;
    SYS_RST = 0x00000000UL;

    /* Re-arm WDT + BMIA mailbox immediately after SYS_RST (in case SYS_RST resets WDT!) */
    wdt_arm_safe();

    /* 2. Configure 16 MHz XTAL -> 48 MHz USB PLL -> 24 MHz MCU_CLK (JTAG_EN kept = 1) */
    sys_clock_init();
    wdt_kick();

    /* 3. Enable CPU interrupt mask: HW0 (Timers) + HW2 (USB Bus) + HW3 (USB EP) */
    nds32_set_int_mask(0x0DUL);
    timer0_init();
    irq_enable();

    /* 4. Select the board wiring, then OPTICAL BOOTMAGIC: If Esc is held on plug-in,
     *    immediately jump back into factory CDBoot (1EA7:0905)! */
    board_init();
    if (bootmagic_esc_held()) {
        reboot_to_cdboot();
    }

    /* 5. Initialize keymap, macros, RGB defaults, optical matrix, SPI1, persistent config, USB & RGB */
    keymap_init();
    macro_init();
    rgb_reset_defaults();
    matrix_init();
    spi_flash_init();
    storage_load();
    usb_init();
    rgb_init();

    /* 6. Main loop with dual recovery guards:
     *    (a) Only kick WDT when Timer0 1ms tick actually advances (proves IRQs live).
     *    (b) If USB has not configured within USB_ENUM_GUARD_MS, reboot to CDBoot! */
    uint32_t boot_ms = timer_read_ms();
    uint32_t last_ms = boot_ms;
    bool usb_ever_configured = false;

    for (;;) {
        uint32_t now_ms = timer_read_ms();
        if (now_ms != last_ms) {
            last_ms = now_ms;
            wdt_kick();
        }

        if (usb_is_configured()) {
            usb_ever_configured = true;
        } else if (!usb_ever_configured && (uint32_t)(now_ms - boot_ms) >= USB_ENUM_GUARD_MS) {
            reboot_to_cdboot();
        }

        bool changed = matrix_scan();
        keymap_task(changed);
        usb_task();
        rgb_task();
        storage_task();
    }
}
