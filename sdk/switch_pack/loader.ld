/* Port 2257: the loader's image: three segments of whole pages, the bss inside the last one, nothing to relocate. */
ENTRY(_start)
SECTIONS
{
  . = 0;
  .text :
  {
    KEEP(*(.text.start))
    ASSERT(. == 0x18, "the NRO's header");
    LONG(__rex_end) LONG(0)
    LONG(0) LONG(__rex_ro)
    LONG(__rex_ro) LONG(__rex_data - __rex_ro)
    LONG(__rex_data) LONG(__rex_end - __rex_data)
    LONG(0) LONG(0)
    KEEP(*(.text.enter))
    *(.text .text.*)
    . = ALIGN(0x1000);
  }
  __rex_ro = .;
  .rodata : { *(.rodata .rodata.*) . = ALIGN(0x1000); }
  __rex_data = .;
  .data : { *(.data .data.*) *(.bss .bss.*) *(COMMON) . = ALIGN(0x1000); }
  __rex_end = .;
  .rela.dyn : { *(.rela .rela.*) *(.relr.*) }
  .got : { *(.got .got.plt .igot .igot.plt) }
  .dyn : { *(.dynamic) *(.dynsym) *(.dynstr) *(.hash) *(.gnu.hash) *(.interp) }
  /DISCARD/ : { *(.comment) *(.note .note.*) *(.eh_frame) *(.eh_frame_hdr) *(.ARM.attributes) *(.debug*) }
}
ASSERT(SIZEOF(.rela.dyn) == 0, "the loader must not hold an address: nobody relocates it")
ASSERT(SIZEOF(.got) <= 0x20, "the loader reads a table behind its image")
ASSERT(__rex_end <= 0x80000, "the loader got large")
