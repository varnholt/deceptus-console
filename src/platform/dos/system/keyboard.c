#include "keyboard.h"
#include <dpmi.h>
#include <go32.h>
#include <pc.h>
#include <string.h>
#include "deceptus/engine.h"

/* set 1 scan codes; an extended key (cursor keys, right ctrl) comes after a 0xe0 byte and is kept
   128 above its plain code. */
#define KEY_ESCAPE 0x01
#define KEY_BACKSPACE 0x0e
#define KEY_TAB 0x0f
#define KEY_RETURN 0x1c
#define KEY_CONTROL 0x1d
#define KEY_A 0x1e
#define KEY_S 0x1f
#define KEY_D 0x20
#define KEY_W 0x11
#define KEY_Z 0x2c
#define KEY_SPACE 0x39
#define KEY_F10 0x44
#define KEY_UP 0x48
#define KEY_LEFT 0x4b
#define KEY_RIGHT 0x4d
#define KEY_DOWN 0x50
#define EXTENDED 0x80

static volatile DeceptusU8 keys[256];
static volatile DeceptusU8 extended;
static volatile DeceptusU8 quit;
static _go32_dpmi_seginfo previous_handler, handler;
static DeceptusU8 installed;

static void keyboardInterrupt(void)
{
   DeceptusU8 code;
   code = inportb(0x60);
   if (code == 0xe0)
   {
      extended = EXTENDED;
   }
   else
   {
      keys[(code & 0x7f) | extended] = !(code & 0x80);
      if (code == KEY_F10)
      {
         quit = 1;
      }
      extended = 0;
   }
   outportb(0x20, 0x20);
}

DeceptusU8 keyboardOpen(void)
{
   keyboardReset();
   _go32_dpmi_get_protected_mode_interrupt_vector(9, &previous_handler);
   handler.pm_offset = (unsigned long)keyboardInterrupt;
   handler.pm_selector = _go32_my_cs();
   if (_go32_dpmi_allocate_iret_wrapper(&handler))
   {
      return 0;
   }
   if (_go32_dpmi_set_protected_mode_interrupt_vector(9, &handler))
   {
      _go32_dpmi_free_iret_wrapper(&handler);
      return 0;
   }
   installed = 1;
   return 1;
}

void keyboardClose(void)
{
   if (!installed)
   {
      return;
   }
   _go32_dpmi_set_protected_mode_interrupt_vector(9, &previous_handler);
   _go32_dpmi_free_iret_wrapper(&handler);
   installed = 0;
}

void keyboardReset(void)
{
   memset((void*)keys, 0, sizeof(keys));
}

DeceptusU8 keyboardQuit(void)
{
   DeceptusU8 pressed;
   pressed = quit;
   quit = 0;
   return pressed;
}

DeceptusU16 keyboardButtons(void)
{
   DeceptusU16 buttons;
   buttons = 0;
   if (keys[KEY_LEFT | EXTENDED] || keys[KEY_LEFT] || keys[KEY_A])
   {
      buttons |= DECEPTUS_LEFT;
   }
   if (keys[KEY_RIGHT | EXTENDED] || keys[KEY_RIGHT] || keys[KEY_D])
   {
      buttons |= DECEPTUS_RIGHT;
   }
   if (keys[KEY_UP | EXTENDED] || keys[KEY_UP] || keys[KEY_W])
   {
      buttons |= DECEPTUS_UP;
   }
   if (keys[KEY_DOWN | EXTENDED] || keys[KEY_DOWN] || keys[KEY_S])
   {
      buttons |= DECEPTUS_DOWN;
   }
   if (keys[KEY_CONTROL] || keys[KEY_CONTROL | EXTENDED] || keys[KEY_Z])
   {
      buttons |= DECEPTUS_JUMP;
   }
   if (keys[KEY_SPACE])
   {
      buttons |= DECEPTUS_ATTACK;
   }
   if (keys[KEY_RETURN] || keys[KEY_RETURN | EXTENDED])
   {
      buttons |= DECEPTUS_ACCEPT;
   }
   if (keys[KEY_ESCAPE])
   {
      buttons |= DECEPTUS_PAUSE | DECEPTUS_BACK;
   }
   if (keys[KEY_BACKSPACE])
   {
      buttons |= DECEPTUS_BACK;
   }
   if (keys[KEY_TAB])
   {
      buttons |= DECEPTUS_RESTART;
   }
   return buttons;
}
