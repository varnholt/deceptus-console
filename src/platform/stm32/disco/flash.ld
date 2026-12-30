/* memory layout of the STM32F769I-DISCO build: the program in the internal flash, its variables and
 * stack in the internal RAM (DTCM, SRAM1 and SRAM2 in one 512 KiB block), the room image in the
 * memory-mapped QSPI flash. the frame buffers sit in the SDRAM, outside the linker's view
 * (disco/board.c). ST's startup file needs the _sidata, _sdata, _edata, _sbss, _ebss and _estack
 * symbols. */
ENTRY(Reset_Handler)

MEMORY
{
   FLASH (rx) : ORIGIN = 0x08000000, LENGTH = 2048K
   RAM (xrw)  : ORIGIN = 0x20000000, LENGTH = 512K
   QSPI (r)   : ORIGIN = 0x90000000, LENGTH = 64M
}

_estack = ORIGIN(RAM) + LENGTH(RAM);
/* the least room left for the stack and newlib's small heap. */
_minimum_stack = 0x4000;
_minimum_heap = 0x1000;

SECTIONS
{
   .isr_vector :
   {
      . = ALIGN(4);
      KEEP(*(.isr_vector))
   } > FLASH

   .text :
   {
      . = ALIGN(4);
      *(.text*)
      *(.rodata*)
      KEEP(*(.init))
      KEEP(*(.fini))
      . = ALIGN(4);
   } > FLASH

   .ARM.exidx :
   {
      *(.ARM.exidx* .gnu.linkonce.armexidx.*)
   } > FLASH

   .preinit_array :
   {
      PROVIDE_HIDDEN(__preinit_array_start = .);
      KEEP(*(.preinit_array*))
      PROVIDE_HIDDEN(__preinit_array_end = .);
   } > FLASH

   .init_array :
   {
      PROVIDE_HIDDEN(__init_array_start = .);
      KEEP(*(SORT(.init_array.*)))
      KEEP(*(.init_array*))
      PROVIDE_HIDDEN(__init_array_end = .);
   } > FLASH

   .fini_array :
   {
      PROVIDE_HIDDEN(__fini_array_start = .);
      KEEP(*(SORT(.fini_array.*)))
      KEEP(*(.fini_array*))
      PROVIDE_HIDDEN(__fini_array_end = .);
   } > FLASH

   _sidata = LOADADDR(.data);

   .data :
   {
      . = ALIGN(4);
      _sdata = .;
      *(.data*)
      . = ALIGN(4);
      _edata = .;
   } > RAM AT > FLASH

   .bss (NOLOAD) :
   {
      . = ALIGN(4);
      _sbss = .;
      __bss_start__ = _sbss;
      *(.bss*)
      *(COMMON)
      . = ALIGN(4);
      _ebss = .;
      __bss_end__ = _ebss;
   } > RAM

   .heap_and_stack (NOLOAD) :
   {
      . = ALIGN(8);
      PROVIDE(end = .);
      PROVIDE(_end = .);
      . = . + _minimum_heap;
      . = . + _minimum_stack;
      . = ALIGN(8);
   } > RAM

   .rooms :
   {
      KEEP(*(.rooms))
   } > QSPI

   .ARM.attributes 0 : { *(.ARM.attributes) }
}
