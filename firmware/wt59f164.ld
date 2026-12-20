/* Linker script for SKYLOONG SK61 RGB (Weltrend WT59F164, Andes NDS32)
 *
 * Flash layout (64 KiB total):
 *   0x000000 - 0x0027FF : Factory CDBoot (10 KiB) - NEVER MODIFIED
 *   0x002800 - 0x0029FF : CDBoot App Header (32B), Finalization (56B), Model (8B)
 *   0x002A00 - 0x00FBFF : Custom Application Slot (53.5 KiB)
 *   0x00FC00 - 0x00FFFF : Boot-key record & Mask ROM marker 0xCC33AA55 - NEVER MODIFIED
 *
 * SRAM layout (8 KiB total, 0x00100000 - 0x00101FFF):
 *   0x00100000 - 0x0010003F : Relocated 64-byte NDS32 interrupt vector table ($ivb)
 *   0x00100040 - 0x00101FF7 : .data, .bss, and descending stack
 *   0x00101FFC - 0x00101FFF : CDBoot one-shot reboot mailbox (BMIA/BMIS/BMAP) - RESERVED
 */

ENTRY(_vectors)

MEMORY
{
    FLASH (rx)  : ORIGIN = 0x00002A00, LENGTH = 0x0000D200
    SRAM  (rwx) : ORIGIN = 0x00100040, LENGTH = 0x00001FB8
}

_vector_ram_start = 0x00100000;
_stack_top        = 0x00101FF8;
_boot_mailbox     = 0x00101FFC;

SECTIONS
{
    .vectors 0x00002A00 :
    {
        _vector_rom_start = .;
        KEEP(*(.vectors))
        . = 0x40;
    } > FLASH

    .text : ALIGN(4)
    {
        *(.text.startup*)
        *(.text*)
        *(.rodata*)
        . = ALIGN(4);
    } > FLASH

    _data_load = LOADADDR(.data);

    .data : ALIGN(4)
    {
        _data_start = .;
        *(.data*)
        *(.sdata*)
        . = ALIGN(4);
        _data_end = .;
    } > SRAM AT > FLASH

    .bss (NOLOAD) : ALIGN(4)
    {
        _bss_start = .;
        *(.bss*)
        *(.sbss*)
        *(COMMON)
        . = ALIGN(4);
        _bss_end = .;
    } > SRAM

    PROVIDE(_SDA_BASE_ = _data_start + 0x800);

    /DISCARD/ :
    {
        *(.comment)
        *(.note*)
        *(.eh_frame*)
    }
}
