/* the Sound Blaster driver (audio.h). the card plays a buffer of two mixer blocks in DOS memory over
 * and over (auto-init DMA) and interrupts after each block; the handler then mixes the block it has
 * just played, so the card always has the other one to play. the handler acknowledges the card and
 * the interrupt controller first and mixes with interrupts enabled, so the game's timer and keyboard
 * interrupts are never held up by the mixing.
 *
 * cards: a DSP of version 4 or later (SB16) with a 16-bit DMA channel plays 16-bit samples; versions
 * 2 and 3 (SB 2.0, SB Pro) play 8-bit ones. version 1 has no auto-init DMA and runs silent. */
#include "audio.h"
#include "mixer.h"
#include "dos_sounds.h"
#include <dos.h>
#include <dpmi.h>
#include <go32.h>
#include <pc.h>
#include <stdlib.h>
#include <sys/movedata.h>

/* DSP ports, from the base port. */
#define DSP_RESET 0x6
#define DSP_READ 0xa
#define DSP_WRITE 0xc
#define DSP_READ_STATUS 0xe
#define DSP_ACK_16 0xf
/* DSP commands. */
#define DSP_TIME_CONSTANT 0x40
#define DSP_OUTPUT_RATE 0x41
#define DSP_BLOCK_SIZE 0x48
#define DSP_AUTO_8 0x1c
#define DSP_AUTO_16 0xb6
#define DSP_MODE_16_MONO_SIGNED 0x10
#define DSP_PAUSE_8 0xd0
#define DSP_PAUSE_16 0xd5
#define DSP_EXIT_AUTO_8 0xda
#define DSP_EXIT_AUTO_16 0xd9
#define DSP_SPEAKER_ON 0xd1
#define DSP_SPEAKER_OFF 0xd3
#define DSP_VERSION 0xe1
#define DSP_READY 0xaa
/* polls of a DSP port before the card counts as absent: an ISA read takes about a microsecond. */
#define DSP_POLLS 65536U
/* 8237 DMA controllers: single, auto-init, memory to card. */
#define DMA_MODE_PLAY 0x58
/* interrupt controllers. */
#define PIC_MASTER 0x20
#define PIC_SLAVE 0xa0
#define PIC_EOI 0x20
#define PIC_CASCADE_IRQ 2
#define BUFFER_BYTES_MAX (2 * MIXER_BLOCK_SAMPLES * 2)

static const DeceptusU8 dma8_page_ports[4] = {0x87, 0x83, 0x81, 0x82};
static const DeceptusU8 dma16_page_ports[4] = {0, 0x8b, 0x89, 0x8a};

typedef struct Card
{
   DeceptusU16 base;
   DeceptusU8 irq, dma8, dma16, sixteen;
} Card;

static Card card;
static volatile DeceptusU8 playing;
static volatile DeceptusU8 mixing;
/* the block the card plays after the current one: the handler refills it. */
static volatile DeceptusU8 next_block;
static DeceptusU32 buffer_linear;
static int buffer_selector;
static DeceptusU8 block_bytes_shift;
static _go32_dpmi_seginfo old_handler, new_handler;
static DeceptusU8 old_pic_mask_bit;
static DeceptusU8 exit_registered;
/* a mixed block before it is copied into DOS memory. */
static DeceptusI16 block[MIXER_BLOCK_SAMPLES];

/* the first and last addresses of the program image (crt0's entry and the linker's end). */
extern char image_start[] __asm__("start");
extern char end[];

static DeceptusU8 dspWrite(DeceptusU8 value)
{
   DeceptusU32 polls;
   for (polls = 0; polls < DSP_POLLS; ++polls)
   {
      if ((inportb(card.base + DSP_WRITE) & 0x80) == 0)
      {
         outportb(card.base + DSP_WRITE, value);
         return 1;
      }
   }
   return 0;
}

/* a DSP byte, or -1 when none comes. */
static int dspRead(void)
{
   DeceptusU32 polls;
   for (polls = 0; polls < DSP_POLLS; ++polls)
   {
      if (inportb(card.base + DSP_READ_STATUS) & 0x80)
      {
         return inportb(card.base + DSP_READ);
      }
   }
   return -1;
}

static DeceptusU8 dspReset(void)
{
   DeceptusU8 wait;
   outportb(card.base + DSP_RESET, 1);
   /* the reset line must stay high for 3 microseconds. */
   for (wait = 0; wait < 8; ++wait)
   {
      (void)inportb(card.base + DSP_RESET);
   }
   outportb(card.base + DSP_RESET, 0);
   return dspRead() == DSP_READY;
}

static unsigned parseNumber(const char* text, unsigned base)
{
   unsigned value, digit;
   value = 0;
   for (;; ++text)
   {
      if ((*text >= '0') && (*text <= '9'))
      {
         digit = (unsigned)(*text - '0');
      }
      else if ((base == 16) && (*text >= 'a') && (*text <= 'f'))
      {
         digit = (unsigned)(*text - 'a' + 10);
      }
      else if ((base == 16) && (*text >= 'A') && (*text <= 'F'))
      {
         digit = (unsigned)(*text - 'A' + 10);
      }
      else
      {
         return value;
      }
      value = value * base + digit;
   }
}

/* BLASTER=A220 I7 D1 H5 T6: base port (hex), interrupt, 8-bit and 16-bit DMA channels. */
static DeceptusU8 parseBlaster(void)
{
   const char* text;
   text = getenv("BLASTER");
   if (text == 0)
   {
      return 0;
   }
   card.base = 0;
   card.irq = 0xff;
   card.dma8 = 0xff;
   card.dma16 = 0xff;
   for (; *text; ++text)
   {
      switch (*text)
      {
         case 'A':
         case 'a':
            card.base = (DeceptusU16)parseNumber(text + 1, 16);
            break;
         case 'I':
         case 'i':
            card.irq = (DeceptusU8)parseNumber(text + 1, 10);
            break;
         case 'D':
         case 'd':
            card.dma8 = (DeceptusU8)parseNumber(text + 1, 10);
            break;
         case 'H':
         case 'h':
            card.dma16 = (DeceptusU8)parseNumber(text + 1, 10);
            break;
         default:
            break;
      }
   }
   /* IRQ 2 is cascaded to the second controller: the card's interrupt arrives as IRQ 9. */
   if (card.irq == PIC_CASCADE_IRQ)
   {
      card.irq = 9;
   }
   return (card.base != 0) && (card.irq < 16) && (card.dma8 < 4);
}

static int irqVector(void)
{
   return card.irq < 8 ? 0x08 + card.irq : 0x70 + (card.irq - 8);
}

static void picEndOfInterrupt(void)
{
   if (card.irq >= 8)
   {
      outportb(PIC_SLAVE, PIC_EOI);
   }
   outportb(PIC_MASTER, PIC_EOI);
}

static void copyBlock(DeceptusU8 index)
{
   DeceptusU32 bytes;
   bytes = (DeceptusU32)MIXER_BLOCK_SAMPLES << block_bytes_shift;
   if (card.sixteen)
   {
      mixerBlock16(block);
   }
   else
   {
      mixerBlock8((DeceptusU8*)block);
   }
   dosmemput(block, bytes, buffer_linear + index * bytes);
}

static void interruptHandler(void)
{
   (void)inportb(card.base + (card.sixteen ? DSP_ACK_16 : DSP_READ_STATUS));
   picEndOfInterrupt();
   if (mixing || !playing)
   {
      return;
   }
   mixing = 1;
   enable();
   copyBlock(next_block);
   next_block ^= 1;
   disable();
   mixing = 0;
}

/* two blocks in DOS memory that no 64 KB boundary splits: DMA addresses do not carry into the page. */
static DeceptusU8 allocateBuffer(void)
{
   int segment;
   DeceptusU32 linear, boundary;
   segment = __dpmi_allocate_dos_memory((2 * BUFFER_BYTES_MAX + 15) / 16, &buffer_selector);
   if (segment == -1)
   {
      return 0;
   }
   linear = (DeceptusU32)segment << 4;
   boundary = (linear | 0xffffUL) + 1;
   buffer_linear = (boundary < linear + BUFFER_BYTES_MAX) ? boundary : linear;
   return 1;
}

static void programDma(void)
{
   DeceptusU32 bytes, count;
   DeceptusU8 channel;
   bytes = (DeceptusU32)(2 * MIXER_BLOCK_SAMPLES) << block_bytes_shift;
   if (card.sixteen)
   {
      channel = (DeceptusU8)(card.dma16 - 4);
      count = (bytes >> 1) - 1;
      outportb(0xd4, (DeceptusU8)(4 | channel));
      outportb(0xd8, 0);
      outportb(0xd6, (DeceptusU8)(DMA_MODE_PLAY | channel));
      outportb((unsigned short)(0xc0 + channel * 4), (DeceptusU8)(buffer_linear >> 1));
      outportb((unsigned short)(0xc0 + channel * 4), (DeceptusU8)(buffer_linear >> 9));
      outportb(dma16_page_ports[channel], (DeceptusU8)((buffer_linear >> 16) & 0xfe));
      outportb((unsigned short)(0xc2 + channel * 4), (DeceptusU8)count);
      outportb((unsigned short)(0xc2 + channel * 4), (DeceptusU8)(count >> 8));
      outportb(0xd4, channel);
      return;
   }
   channel = card.dma8;
   count = bytes - 1;
   outportb(0x0a, (DeceptusU8)(4 | channel));
   outportb(0x0c, 0);
   outportb(0x0b, (DeceptusU8)(DMA_MODE_PLAY | channel));
   outportb((unsigned short)(channel << 1), (DeceptusU8)buffer_linear);
   outportb((unsigned short)(channel << 1), (DeceptusU8)(buffer_linear >> 8));
   outportb(dma8_page_ports[channel], (DeceptusU8)(buffer_linear >> 16));
   outportb((unsigned short)((channel << 1) + 1), (DeceptusU8)count);
   outportb((unsigned short)((channel << 1) + 1), (DeceptusU8)(count >> 8));
   outportb(0x0a, channel);
}

static void maskDma(void)
{
   if (card.sixteen)
   {
      outportb(0xd4, (DeceptusU8)(4 | (card.dma16 - 4)));
   }
   else
   {
      outportb(0x0a, (DeceptusU8)(4 | card.dma8));
   }
}

/* unmasks the card's interrupt, and remembers whether it was masked. */
static void unmaskIrq(void)
{
   DeceptusU8 mask;
   if (card.irq < 8)
   {
      mask = inportb(PIC_MASTER + 1);
      old_pic_mask_bit = (DeceptusU8)(mask & (1 << card.irq));
      outportb(PIC_MASTER + 1, (DeceptusU8)(mask & ~(1 << card.irq)));
      return;
   }
   mask = inportb(PIC_SLAVE + 1);
   old_pic_mask_bit = (DeceptusU8)(mask & (1 << (card.irq - 8)));
   outportb(PIC_SLAVE + 1, (DeceptusU8)(mask & ~(1 << (card.irq - 8))));
   outportb(PIC_MASTER + 1, (DeceptusU8)(inportb(PIC_MASTER + 1) & ~(1 << PIC_CASCADE_IRQ)));
}

static void restoreIrqMask(void)
{
   if (card.irq < 8)
   {
      outportb(PIC_MASTER + 1, (DeceptusU8)(inportb(PIC_MASTER + 1) | old_pic_mask_bit));
   }
   else
   {
      outportb(PIC_SLAVE + 1, (DeceptusU8)(inportb(PIC_SLAVE + 1) | old_pic_mask_bit));
   }
}

static DeceptusU8 startPlayback(void)
{
   DeceptusU16 length;
   length = MIXER_BLOCK_SAMPLES - 1;
   if (!dspWrite(DSP_SPEAKER_ON))
   {
      return 0;
   }
   if (card.sixteen)
   {
      return dspWrite(DSP_OUTPUT_RATE) && dspWrite((DeceptusU8)(MIXER_RATE >> 8)) && dspWrite((DeceptusU8)MIXER_RATE) &&
             dspWrite(DSP_AUTO_16) && dspWrite(DSP_MODE_16_MONO_SIGNED) && dspWrite((DeceptusU8)length) &&
             dspWrite((DeceptusU8)(length >> 8));
   }
   return dspWrite(DSP_TIME_CONSTANT) && dspWrite(MIXER_TIME_CONSTANT) && dspWrite(DSP_BLOCK_SIZE) &&
          dspWrite((DeceptusU8)length) && dspWrite((DeceptusU8)(length >> 8)) && dspWrite(DSP_AUTO_8);
}

/* the handler and everything it reaches (mixer, song player, song and cue data, libc) must stay in
 * memory while it runs: the whole program image is locked. */
static void lockProgram(void)
{
   _go32_dpmi_lock_code(image_start, (unsigned long)(end - image_start));
   _go32_dpmi_lock_data(image_start, (unsigned long)(end - image_start));
}

DeceptusU8 audioInit(const Song* song)
{
   int major;
   if (playing || !parseBlaster() || !dspReset())
   {
      return playing;
   }
   if (!dspWrite(DSP_VERSION))
   {
      return 0;
   }
   major = dspRead();
   (void)dspRead();
   if (major < 2)
   {
      return 0;
   }
   card.sixteen = (DeceptusU8)((major >= 4) && (card.dma16 >= 5) && (card.dma16 <= 7));
   block_bytes_shift = card.sixteen;
   if (!allocateBuffer())
   {
      return 0;
   }
   lockProgram();
   mixerStart(song);
   copyBlock(0);
   copyBlock(1);
   next_block = 0;
   mixing = 0;
   _go32_dpmi_get_protected_mode_interrupt_vector(irqVector(), &old_handler);
   new_handler.pm_offset = (unsigned long)interruptHandler;
   new_handler.pm_selector = (unsigned short)_go32_my_cs();
   if (_go32_dpmi_allocate_iret_wrapper(&new_handler) != 0)
   {
      __dpmi_free_dos_memory(buffer_selector);
      return 0;
   }
   _go32_dpmi_set_protected_mode_interrupt_vector(irqVector(), &new_handler);
   if (!exit_registered)
   {
      atexit(audioShutdown);
      exit_registered = 1;
   }
   disable();
   playing = 1;
   programDma();
   unmaskIrq();
   enable();
   if (!startPlayback())
   {
      audioShutdown();
      return 0;
   }
   return 1;
}

void audioPlaySong(const Song* song)
{
   if (!playing)
   {
      return;
   }
   /* the handler steps the player and mixes the voices: it must not see the change half done. */
   disable();
   mixerPlaySong(song);
   enable();
}

void audioPlayCues(SoundQueue* queue)
{
   DeceptusU8 index;
   if (playing)
   {
      disable();
      for (index = 0; index < queue->count; ++index)
      {
         mixerPlayEffect(&dos_sounds[queue->cues[index]]);
      }
      enable();
   }
   soundQueueClear(queue);
}

void audioShutdown(void)
{
   if (!playing)
   {
      return;
   }
   dspWrite(card.sixteen ? DSP_PAUSE_16 : DSP_PAUSE_8);
   dspWrite(card.sixteen ? DSP_EXIT_AUTO_16 : DSP_EXIT_AUTO_8);
   dspWrite(DSP_SPEAKER_OFF);
   disable();
   playing = 0;
   maskDma();
   restoreIrqMask();
   enable();
   _go32_dpmi_set_protected_mode_interrupt_vector(irqVector(), &old_handler);
   _go32_dpmi_free_iret_wrapper(&new_handler);
   dspReset();
   __dpmi_free_dos_memory(buffer_selector);
}
