ENTRY(Reset_Handler)
MEMORY
{
  FLASH (rx) : ORIGIN = 0x08000000, LENGTH = 256K
  RAM (rwx) : ORIGIN = 0x20000000, LENGTH = 56K
  DIAG (rw) : ORIGIN = 0x2000e000, LENGTH = 4K
}
SECTIONS
{
  .vectors : { KEEP(*(.vectors)) } > FLASH
  .text : { *(.text*) *(.rodata*) } > FLASH
  .ramtext : ALIGN(4)
  {
    __ram_start = .;
    *(.ramtext*)
    . = ALIGN(4);
    __ram_end = .;
  } > RAM AT> FLASH
  __ram_load = LOADADDR(.ramtext);
  .bss (NOLOAD) : ALIGN(512)
  {
    __bss_start = .;
    *(.bss*) *(COMMON)
    . = ALIGN(4);
    __bss_end = .;
  } > RAM
  .diag (NOLOAD) : { *(.diag) } > DIAG
  /DISCARD/ : { *(.ARM.exidx*) *(.ARM.extab*) *(.comment*) }
}
