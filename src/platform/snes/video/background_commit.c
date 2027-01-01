/* the S-CPU half of the background: video registers at room load, and the VBlank commit of what
 * snesBackgroundPrepare staged in the work area. */
#include <snes.h>
#include "../system/ppu_timing.h"
#include "background.h"
#include "background_work.h"
#ifdef SNES_SA1
#include "../system/sa1.h"
#endif

void snesBackgroundLoadVideo(DeceptusU8 room)
{
   if (room >= SNES_STAGE_COUNT)
   {
      room = 0;
   }
#ifdef SNES_SA1
   /* before the room's resources are read: they live in the block the F0-FF window shows. */
   SNES_SA1_FXB = snes_stage_rom_blocks[room];
#endif
   bgSetGfxPtr(0, 0x2000);
   bgSetGfxPtr(1, 0x1000);
   bgSetMapPtr(0, 0x0000, SC_64x32);
   bgSetMapPtr(1, 0x0800, SC_64x32);
   dmaCopyCGram((u8*)snes_stages[room].palette + 32, 16, 224);
}

DeceptusU8 snesBackgroundError(void)
{
   return work->status.error;
}

/* the packets by index from a table: indexing the array itself multiplies by the packet size in a
 * library routine, several times in every commit vblank. */
static const SnesBackgroundPacket* const packet_table[SNES_BG_PACKETS] = {&snes_background_packets[0], &snes_background_packets[1]};
typedef char SnesPacketTableComplete[(SNES_BG_PACKETS == 2) ? 1 : -1];

static const SnesBackgroundPacket* packetAt(DeceptusU8 index)
{
   return packet_table[index];
}

DeceptusU8 snesBackgroundFull(DeceptusU8 packet)
{
   return packetAt(packet)->full;
}

DeceptusU8 snesBackgroundSerial(DeceptusU8 packet)
{
   return packetAt(packet)->serial;
}

DeceptusU16 snesBackgroundUploads(void)
{
   return work->status.uploads;
}

static void copyColumn(const DeceptusU16* source, DeceptusU16 address)
{
   dmaMemory memory;
   memory.mem.p = (void*)source;
   REG_VMAIN = 0x81;
   REG_VMADDLH = address;
   REG_DMAP0 = 1;
   REG_BBAD0 = 0x18;
   REG_A1T0LH = memory.mem.c.addr;
   REG_A1B0 = memory.mem.c.bank;
   REG_DAS0LH = 64;
   REG_MDMAEN = 1;
   REG_VMAIN = 0x80;
}

/* both planes' scroll registers, written directly: through the library this took about three
 * vblank lines. each register takes its low byte, then its high byte. */
static void setScroll(DeceptusU16 x, DeceptusU16 y)
{
   REG_BG1HOFS = (DeceptusU8)x;
   REG_BG1HOFS = (DeceptusU8)(x >> 8);
   REG_BG1VOFS = (DeceptusU8)y;
   REG_BG1VOFS = (DeceptusU8)(y >> 8);
   REG_BG2HOFS = (DeceptusU8)x;
   REG_BG2HOFS = (DeceptusU8)(x >> 8);
   REG_BG2VOFS = (DeceptusU8)y;
   REG_BG2VOFS = (DeceptusU8)(y >> 8);
}

void snesBackgroundCommit(DeceptusU8 packet_index)
{
   DeceptusU16 index, slot, pattern, plane, row, column, base, mask, first, batch, entry;
   const DeceptusU8* bytes;
   const SnesBackgroundPacket* packet;
   packet = packetAt(packet_index);
   if (work->status.error)
   {
      return;
   }
   if (packet->dma_count != SNES_BG_EMPTY)
   {
      if (packet->full || (packet->dma_batch_count <= 1))
      {
         snesVramRunDma(packet->commands, packet->dma_count);
      }
      else
      {
         /* the frame on screen stays until the last batch, then the scroll moves to the new one. */
         first = 0;
         for (batch = 0; batch < packet->dma_batch_count; ++batch)
         {
            if (batch)
            {
               snesWaitForVblank();
            }
            snesVramRunDma(&packet->commands[first], packet->dma_batch_ends[batch] - first);
            first = packet->dma_batch_ends[batch];
         }
      }
      setScroll(packet->scroll_x, packet->scroll_y);
      return;
   }
   /* the staged list overflowed: a serial packet, so the work area holds this frame still. */
   for (index = 0; index < work->upload_count; ++index)
   {
      slot = work->uploads[index];
      pattern = work->resident[slot];
      if (pattern != SNES_BG_EMPTY)
      {
         bytes = work->stage->patterns.chunks[pattern >> 10] + (pattern & 1023) * 32;
         dmaCopyVram((u8*)bytes, SNES_BG_SLOT_ADDRESS(slot), 32);
      }
      work->pending[slot] = 0;
   }
   work->upload_count = 0;
   for (plane = 0; plane < 2; ++plane)
   {
      base = plane ? 0x0800 : 0;
      mask = work->dirty_rows[plane][0];
      for (row = 0; row < 32; ++row)
      {
         if (row == 16)
         {
            mask = work->dirty_rows[plane][1];
         }
         if (mask & 1)
         {
            dmaCopyVram((u8*)&work->maps[plane][row * 32], base + row * 32, 64);
            dmaCopyVram((u8*)&work->maps[plane][1024 + row * 32], base + 1024 + row * 32, 64);
         }
         mask >>= 1;
      }
      work->dirty_rows[plane][0] = 0;
      work->dirty_rows[plane][1] = 0;
      for (entry = 0; entry < work->dirty_columns[plane][0]; ++entry)
      {
         column = work->dirty_columns[plane][entry + 1];
         for (row = 0; row < 32; ++row)
         {
            index = (column & 31) + row * 32 + (column >= 32 ? 1024 : 0);
            slot = work->maps[plane][index];
            work->column[row] = slot;
         }
         copyColumn(work->column, base + (column & 31) + (column >= 32 ? 1024 : 0));
      }
      work->dirty_columns[plane][0] = 0;
   }
   setScroll(packet->scroll_x, packet->scroll_y);
}
