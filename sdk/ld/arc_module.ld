/* Linker script for Arclet game modules (.arc), Phase 0 prototype.
 * Two segments with separate link bases so the packer can tell, for every pointer,
 * which segment it points into. Text (code + literals) goes to IRAM, everything
 * byte-addressed (rodata, data, bss) to DRAM: IRAM on ESP32 allows only 32-bit access. */
ENTRY(__arc_entry)

SECTIONS
{
  .text 0x00000000 : ALIGN(4)
  {
    *(.entry.text)
    *(.literal .text .literal.* .text.* .iram1 .iram1.*)
    . = ALIGN(4);
  }

  .data 0x20000000 : ALIGN(4)
  {
    KEEP(*(.arc.xip))
    KEEP(*(.arc.resources))
    __arc_ram_offset = ABSOLUTE(. - 0x20000000);
    *(.rodata .rodata.*)
    . = ALIGN(8);
    __arc_writable_offset = ABSOLUTE(. - 0x20000000);
    *(.data .data.* .sdata .sdata.* .dram1 .dram1.*)
    . = ALIGN(4);
    /* C++ global constructors, run by __arc_entry (sdk/runtime/crt.cpp). */
    __init_array_start = .;
    KEEP(*(SORT_BY_INIT_PRIORITY(.init_array.*) SORT_BY_INIT_PRIORITY(.ctors.*)))
    KEEP(*(.init_array .ctors))
    __init_array_end = .;
  }

  .bss (NOLOAD) : ALIGN(4)
  {
    *(.bss .bss.* .sbss .sbss.* COMMON)
    . = ALIGN(4);
  }

  /* No constructors, exceptions or unwinding in modules (yet). */
  /DISCARD/ :
  {
    *(.comment) *(.note.*) *(.xtensa.info) *(.eh_frame) *(.fini_array*) *(.dtors*)
  }
}
