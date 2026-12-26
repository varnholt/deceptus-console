#include "vga.h"
#include <dpmi.h>
#include <pc.h>
#include <string.h>
#include <sys/nearptr.h>

#define INPUT_STATUS 0x3da
#define VERTICAL_RETRACE 0x08
#define DAC_WRITE_INDEX 0x3c8
#define DAC_DATA 0x3c9

static DeceptusU8* screen;
static DeceptusU8 previous_mode;

static void setMode(DeceptusU8 mode)
{
   __dpmi_regs registers;
   memset(&registers, 0, sizeof(registers));
   registers.x.ax = mode;
   __dpmi_int(0x10, &registers);
}

static DeceptusU8 currentMode(void)
{
   __dpmi_regs registers;
   memset(&registers, 0, sizeof(registers));
   registers.h.ah = 0x0f;
   __dpmi_int(0x10, &registers);
   return registers.h.al;
}

/* the VGA BIOS answers "display combination" (int 10h, ax 1a00h) with al 1ah; older cards do not. */
static DeceptusU8 hasVga(void)
{
   __dpmi_regs registers;
   memset(&registers, 0, sizeof(registers));
   registers.x.ax = 0x1a00;
   __dpmi_int(0x10, &registers);
   return registers.h.al == 0x1a;
}

DeceptusU8 vgaOpen(void)
{
   if (!hasVga() || !__djgpp_nearptr_enable())
   {
      return 0;
   }
   screen = (DeceptusU8*)(0xa0000 + __djgpp_conventional_base);
   previous_mode = currentMode();
   setMode(0x13);
   return 1;
}

void vgaClose(void)
{
   setMode(previous_mode ? previous_mode : 3);
   __djgpp_nearptr_disable();
}

void vgaSetColours(DeceptusU8 first, DeceptusU16 count, const DeceptusU8* colours)
{
   DeceptusU16 index;
   outportb(DAC_WRITE_INDEX, first);
   for (index = 0; index < count * 3; ++index)
   {
      outportb(DAC_DATA, colours[index]);
   }
}

void vgaSetPalette(const DeceptusU8* colours)
{
   vgaSetColours(0, 256, colours);
}

void vgaWaitBlank(void)
{
   /* a blank in progress has started too early to copy a whole picture: wait for the next one. */
   while (inportb(INPUT_STATUS) & VERTICAL_RETRACE)
   {
   }
   while (!(inportb(INPUT_STATUS) & VERTICAL_RETRACE))
   {
   }
}

void vgaPresent(const DeceptusU8* picture)
{
   const DeceptusU8* source;
   DeceptusU8* destination;
   unsigned long count;
   /* 16,000 double words; the bus takes them in one string move. */
   source = picture;
   destination = screen;
   count = VGA_WIDTH * VGA_HEIGHT / 4;
   __asm__ volatile("cld\n\trep movsl" : "+S"(source), "+D"(destination), "+c"(count) : : "memory");
}
