OUTPUT_ARCH(riscv)
ENTRY(_start)
SECTIONS {
  . = 0x80000000;
  .text : {
    *(.text)
    *(.text.*)
  }
  .data : {
    *(.data)
    *(.data.*)
    *(.rodata*)
    *(.bss*)
  }
}
