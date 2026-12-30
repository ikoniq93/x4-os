/* ESP32-C3 Dual-Bus Relocatable .x4app Linker Script
 *
 * ESP32-C3 maps physical internal SRAM simultaneously at:
 *   - DRAM: 0x3fc80000 .. 0x3fcdffff (byte / halfword / word RW)
 *   - IRAM: 0x40380000 .. 0x403dffff (DRAM + 0x700000, instruction fetch)
 *
 * Linking .text at 0x40380000 and .rodata/.data/.bss at 0x3fc80000 + text_sz
 * keeps (IRAM_VMA - DRAM_VMA) == 0x700000 constant regardless of which heap
 * address `mem` is allocated at runtime! Thus all PC-relative `auipc` loads
 * from .text into .rodata/.data/.bss automatically resolve to byte-readable
 * DRAM with zero .text patching.
 */

OUTPUT_ARCH("riscv")
ENTRY(x4app_main)

SECTIONS
{
  .text 0x40380000 : AT(0x00000000)
  {
    __x4_text_start = .;
    KEEP(*(.text.entry))
    *(.text .text.*)
    . = ALIGN(16);
    __x4_text_end = .;
  }

  __x4_text_size = __x4_text_end - __x4_text_start;

  .rodata (0x3fc80000 + __x4_text_size) : AT(__x4_text_size)
  {
    __x4_data_start = .;
    *(.rodata .rodata.* .srodata .srodata.*)
    . = ALIGN(4);
  }

  .data :
  {
    *(.data .data.* .sdata .sdata.* .got .got.*)
    . = ALIGN(16);
    __x4_data_end = .;
  }

  __x4_code_size = __x4_text_size + (__x4_data_end - __x4_data_start);

  .bss (NOLOAD) :
  {
    . = ALIGN(16);
    __x4_bss_start = .;
    *(.sbss .sbss.* .bss .bss.* COMMON)
    . = ALIGN(16);
    __x4_bss_end = .;
  }

  __x4_bss_size = __x4_bss_end - __x4_bss_start;

  .x4app.meta 0 (INFO) :
  {
    KEEP(*(.x4app.meta))
  }

  /DISCARD/ :
  {
    *(.comment)
    *(.eh_frame*)
    *(.riscv.attributes)
  }
}
