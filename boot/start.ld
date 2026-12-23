/* The parts of boot/start.efi, each beginning a page. See head.s. */
OUTPUT_FORMAT("binary")
OUTPUT_ARCH(i386:x86-64)
SECTIONS
{
  . = 0;
  .head : { *(.head) }
  . = ALIGN(4096);
  .text : { *(.text.entry) *(.text .text.*) *(.rodata .rodata.*) . = ALIGN(4096); }
  text_size = SIZEOF(.text);
  data_start = .;
  .data : { *(.data .data.*) *(.bss .bss.* COMMON) LONG(0) . = ALIGN(4096); }
  data_size = SIZEOF(.data);
  moves_start = .;
  .moves : { *(.moves) . = ALIGN(4096); }
  whole_size = .;
  /DISCARD/ : { *(.comment) *(.note*) *(.eh_frame*) }
  ASSERT(SIZEOF(.head) <= 4096, "The head is too long")
}
