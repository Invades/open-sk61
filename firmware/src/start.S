/* Startup & NDS32 Interrupt Vector Table for SKYLOONG SK61 RGB (WT59F164)
 *
 * Recovery invariants:
 * 1. WT59F164 N903-S (NDS32 v2) initialization:
 *    - Initializes $dlmb = 0x00100003.
 *    - Immediately writes BOOT_MAGIC_CDBOOT ("BMIA" = 0x424D4941) to SRAM 0x101FFC
 *      and arms hardware WDT at 0x00200800 (128 kHz RC, ~8.1s timeout).
 *    - Writes 0x0015F848 (instruction `j -0x0FD600`, forwarding 0x100000+4i -> 0x2A00+4i)
 *      into all 16 slots of SRAM 0x100000..0x10003C and sets $ivb = 0x100000.
 * 2. Every CPU exception vector (entries 1..8) jumps to _fault_to_cdboot,
 *    which writes "BMIA" to 0x101FFC and triggers an immediate 33ms WDT reset to CDBoot.
 * 3. Stack pointer starts at 0x101FF8 so 0x101FFC (mailbox) is never clobbered.
 */

    .section .vectors, "ax"
    .align 2
    .global _vectors
_vectors:
    j _start                /* 0x00: Reset / Entry from CDBoot (0x2A00) */
    j _fault_to_cdboot      /* 0x04: TLB fill */
    j _fault_to_cdboot      /* 0x08: PTE not present */
    j _fault_to_cdboot      /* 0x0C: TLB misc */
    j _fault_to_cdboot      /* 0x10: TLB VLPT miss */
    j _fault_to_cdboot      /* 0x14: Machine error */
    j _fault_to_cdboot      /* 0x18: Debug related */
    j _fault_to_cdboot      /* 0x1C: General exception */
    j _fault_to_cdboot      /* 0x20: Syscall */
    j _irq_hw0              /* 0x24: HW0 (Timers 0/1/3 via 0x200D00) */
    j _irq_unhandled        /* 0x28: HW1 */
    j _irq_hw2              /* 0x2C: HW2 (USB Bus events USBFI2) */
    j _irq_hw3              /* 0x30: HW3 (USB Endpoint events USBFI) */
    j _irq_unhandled        /* 0x34: HW4 */
    j _irq_unhandled        /* 0x38: HW5 */
    j _irq_unhandled        /* 0x3C: SW0 */

    .section .text.startup, "ax"
    .align 2
    .global _start
_start:
    /* 1. Disable interrupts & ensure DLM (SRAM @ 0x100000) is mapped */
    setgie.d
    dsb
    sethi   $r0, hi20(0x00100003)
    ori     $r0, $r0, lo12(0x00100003)
    mtsr    $r0, $dlmb

    /* 2. SAFETY GUARD: Store "BMIA" (0x424D4941) in mailbox 0x00101FFC
     *    and arm WDT at 0x00200800 (~8.1s timeout on independent 128 kHz RC).
     *    If ANYTHING faults or hangs before USB comes up, WDT resets to CDBoot! */
    sethi   $r0, hi20(0x00101FFC)
    ori     $r0, $r0, lo12(0x00101FFC)
    sethi   $r1, hi20(0x424D4941)
    ori     $r1, $r1, lo12(0x424D4941)
    swi     $r1, [$r0 + 0]

    sethi   $r0, hi20(0x00200800)
    ori     $r0, $r0, lo12(0x00200800)
    movi    $r1, 0x80           /* Disable first to cleanly configure */
    swi     $r1, [$r0 + 0x00]
    movi    $r1, 0
    swi     $r1, [$r0 + 0x08]   /* WDT_DET = 0 */
    movi    $r1, 4
    swi     $r1, [$r0 + 0x04]   /* WDT_RST = 4 (~8.1s recovery window) */
    movi    $r1, 0x40           /* Enable WDT on independent 128 kHz RC clock */
    swi     $r1, [$r0 + 0x00]

    /* 3. Initialize stack pointer, frame pointer, global pointer */
    la      $sp, _stack_top
    movi    $fp, 0
    la      $gp, _SDA_BASE_

    /* 4. Install SRAM vector trampoline at 0x00100000..0x0010003C
     *    Word 0x0015F848 in memory = big-endian instruction 48 F8 15 00
     *    = `j -0x0FD600`, forwarding 0x100000+4i -> 0x002A00+4i */
    sethi   $r0, hi20(0x00100000)
    sethi   $r1, hi20(0x0015F848)
    ori     $r1, $r1, lo12(0x0015F848)
    sethi   $r2, hi20(0x00100040)
    ori     $r2, $r2, lo12(0x00100040)
1:
    swi.bi  $r1, [$r0], 4
    bne     $r0, $r2, 1b

    movi    $r0, 0
    mtsr    $r0, $misc_ctl
    sethi   $r0, hi20(0x00100000)
    mtsr    $r0, $ivb
    mfsr    $r0, $psw
    bclr    $r0, $r0, 1
    mtsr    $r0, $psw
    dsb

    /* 5. Copy .data from FLASH to SRAM */
    la      $r0, _data_load
    la      $r1, _data_start
    la      $r2, _data_end
    beq     $r1, $r2, 3f
2:
    lwi.bi  $r3, [$r0], 4
    swi.bi  $r3, [$r1], 4
    bne     $r1, $r2, 2b

    /* 6. Zero .bss */
3:
    la      $r1, _bss_start
    la      $r2, _bss_end
    movi    $r3, 0
    beq     $r1, $r2, 5f
4:
    swi.bi  $r3, [$r1], 4
    bne     $r1, $r2, 4b

    /* 7. Call C main() */
5:
    bal     main

    /* If main() ever returns or any CPU fault occurs, reboot cleanly into CDBoot */
    .global _fault_to_cdboot
_fault_to_cdboot:
    setgie.d
    dsb
    sethi   $r0, hi20(0x00101FFC)
    ori     $r0, $r0, lo12(0x00101FFC)
    sethi   $r1, hi20(0x424D4941)
    ori     $r1, $r1, lo12(0x424D4941)
    swi     $r1, [$r0 + 0]

    sethi   $r0, hi20(0x00200800)
    ori     $r0, $r0, lo12(0x00200800)
    movi    $r1, 0
    swi     $r1, [$r0 + 0x08]   /* WDT_DET = 0 */
    movi    $r1, 2
    swi     $r1, [$r0 + 0x04]   /* WDT_RST = 2 (~33ms reboot setting) */
    movi    $r1, 0
    swi     $r1, [$r0 + 0x00]   /* WDT_CTL = 0 (enable) */
6:
    j       6b

/* ============================================================================
 * Interrupt Service Wrappers (preserve caller-saved regs + 8-byte aligned SP)
 * ============================================================================ */
.macro IRQ_WRAPPER name, c_handler
    .align 2
\name:
    smw.adm $r0, [$sp], $r5, #0x0   /* Save r0..r5 */
    smw.adm $r15, [$sp], $r15, #0xe /* Save r15, fp, gp, lp */
    la      $gp, _SDA_BASE_
    mov55   $r2, $sp
    andi    $r1, $sp, 4
    subri   $r1, $r1, 4
    sub     $sp, $sp, $r1
    smw.adm $r2, [$sp], $r2, #0x0   /* Save original SP */
    bal     \c_handler
    lwi     $sp, [$sp + 0]
    lmw.bim $r15, [$sp], $r15, #0xe
    lmw.bim $r0, [$sp], $r5, #0x0
    iret
.endm

IRQ_WRAPPER _irq_hw0, hw0_irq_handler
IRQ_WRAPPER _irq_hw2, usb_bus_irq_handler
IRQ_WRAPPER _irq_hw3, usb_ep_irq_handler

    .align 2
_irq_unhandled:
    iret
