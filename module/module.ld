ENTRY(ooos_module_main)

PHDRS
{
  text PT_LOAD FLAGS(5);
  data PT_LOAD FLAGS(6);
}

SECTIONS
{
  . = 0x0000008000000000;
  .text : ALIGN(0x1000) { *(.text .text.*) } :text
  .rodata : ALIGN(0x1000) { *(.rodata .rodata.*) } :text
  .data : ALIGN(0x1000) { *(.data .data.*) } :data
  .bss : ALIGN(0x1000) { *(COMMON) *(.bss .bss.*) } :data
  /DISCARD/ : { *(.comment) *(.note*) *(.eh_frame*) }
}
