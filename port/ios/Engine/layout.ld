/* Combine the native compiler output into ranges the Apple static linker can place independently. */
SECTIONS {
  .text 0 : { *(.text .text.*) }
  .rodata 0 : SUBALIGN(32) { *(.rodata .rodata.*) }
  .data 0 : SUBALIGN(32) {
    __data_start__ = .;
    *(.data .data.*) *(.sdata .sdata.*)
    __data_end__ = .;
  }
  .init_array 0 : {
    mu_ios_init_begin = .;
    *(SORT_BY_INIT_PRIORITY(.init_array.*)) *(.init_array)
    mu_ios_init_end = .;
  }
  .bss 0 : SUBALIGN(32) {
    __bss_start__ = .;
    *(.bss .bss.* COMMON)
    __bss_end__ = .;
  }
  /DISCARD/ : { *(.eh_frame* .debug* .comment .note* .gnu.attributes) }
}
