ENTRY(ooos_module_main)

PHDRS
{
  text PT_LOAD FLAGS(5);
  data PT_LOAD FLAGS(6);
}

SECTIONS
{
  . = 0x0000008000000000;
  .text : ALIGN(0x1000) { *(.text .text.* .ltext .ltext.*) } :text
  .rodata : ALIGN(0x1000) { *(.rodata .rodata.* .lrodata .lrodata.*) } :text
  .data : ALIGN(0x1000) { *(.data .data.* .ldata .ldata.*) } :data
  .bss : ALIGN(0x1000) { *(COMMON) *(.bss .bss.* .lbss .lbss.*) } :data
  /DISCARD/ : { *(.comment) *(.note*) *(.eh_frame*) }
}
