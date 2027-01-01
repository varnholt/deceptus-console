#include <genesis.h>
#include "opening_video.h"

DeceptusU8 smd_graphics_error;

DeceptusU16 smdGraphicsTile(DeceptusU16 logical)
{
   if (logical < 1408)
   {
      return logical;
   }
   if (logical < 1536)
   {
      return logical + 256;
   }
   return logical + 448;
}

const DeceptusU8* smdBlockStart(const SmdRomBlob* blob, DeceptusU16 block)
{
   return blob->data + blob->bases[block >> blob->group_shift] + blob->offsets[block];
}

/* the byte runs of one block (unit 1: tiles and sprite pieces), unpacked into exactly the bytes from
   out to out_end: a code below 128 copies code + 1 bytes, any other repeats the next byte code - 127
   times. returns 0 when a run would pass either end, or the runs do not end together with the output.
   this runs during vblank for every tile a scroll brings in and every sprite piece sent; gcc's loop
   cost about 128 cycles per byte in run bookkeeping, this one about 22, and long repeats (most of a
   sprite piece's transparent bytes) about 3. */
static DeceptusU8 unpackByteRuns(const DeceptusU8* source, const DeceptusU8* end, DeceptusU8* out, DeceptusU8* out_end)
{
   DeceptusU32 code, room, fill;
   DeceptusU8 result;
   __asm__ volatile(
      "1:  cmpa.l  %[end],%[source]\n"
      "    bcc.s   4f\n"
      "    cmpa.l  %[out_end],%[out]\n"
      "    bcc.s   4f\n"
      "    moveq   #0,%[code]\n"
      "    move.b  (%[source])+,%[code]\n"
      "    bmi.s   3f\n"
      /* literal: code + 1 bytes, which must fit the output and the source. */
      "    move.l  %[out_end],%[room]\n"
      "    sub.l   %[out],%[room]\n"
      "    cmp.l   %[code],%[room]\n"
      "    bls.s   5f\n"
      "    move.l  %[end],%[room]\n"
      "    sub.l   %[source],%[room]\n"
      "    cmp.l   %[code],%[room]\n"
      "    bls.s   5f\n"
      "2:  move.b  (%[source])+,(%[out])+\n"
      "    dbra    %[code],2b\n"
      "    bra.s   1b\n"
      /* repeat: code - 127 copies of the next byte. */
      "3:  sub.w   #128,%[code]\n"
      "    move.l  %[out_end],%[room]\n"
      "    sub.l   %[out],%[room]\n"
      "    cmp.l   %[code],%[room]\n"
      "    bls.s   5f\n"
      "    cmpa.l  %[end],%[source]\n"
      "    bcc.s   5f\n"
      "    move.b  (%[source])+,%[room]\n"
      /* a run of nine or more fills long words: the byte spread over all four bytes, after at most
         one byte to reach an even address, then the last zero to three bytes. */
      "    cmp.w   #8,%[code]\n"
      "    bcs.s   6f\n"
      "    and.w   #0xff,%[room]\n"
      "    move.w  %[room],%[fill]\n"
      "    lsl.w   #8,%[fill]\n"
      "    or.w    %[fill],%[room]\n"
      "    move.w  %[room],%[fill]\n"
      "    swap    %[room]\n"
      "    move.w  %[fill],%[room]\n"
      "    move.l  %[out],%[fill]\n"
      "    btst    #0,%[fill]\n"
      "    beq.s   8f\n"
      "    move.b  %[room],(%[out])+\n"
      "    subq.w  #1,%[code]\n"
      "8:  addq.w  #1,%[code]\n"
      "    move.w  %[code],%[fill]\n"
      "    lsr.w   #2,%[fill]\n"
      "    subq.w  #1,%[fill]\n"
      "9:  move.l  %[room],(%[out])+\n"
      "    dbra    %[fill],9b\n"
      "    and.w   #3,%[code]\n"
      "    subq.w  #1,%[code]\n"
      "    bmi.s   1b\n"
      "6:  move.b  %[room],(%[out])+\n"
      "    dbra    %[code],6b\n"
      "    bra.s   1b\n"
      "4:  cmpa.l  %[out_end],%[out]\n"
      "    sne     %[result]\n"
      "    bne.s   7f\n"
      "    cmpa.l  %[end],%[source]\n"
      "    sne     %[result]\n"
      "    bra.s   7f\n"
      "5:  st      %[result]\n"
      "7:\n"
      : [source] "+a"(source), [out] "+a"(out), [code] "=&d"(code), [room] "=&d"(room), [fill] "=&d"(fill), [result] "=&d"(result)
      : [end] "a"(end), [out_end] "a"(out_end)
      : "cc", "memory"
   );
   /* result holds 0 for success and 0xff for failure. */
   return (DeceptusU8)!result;
}

DeceptusU8 smdDecodeBlock(const SmdRomBlob* blob, DeceptusU16 block, DeceptusU8* destination)
{
   const DeceptusU8 *source, *end, *unit_source;
   DeceptusU8 *out, *out_end;
   DeceptusU16 count, bytes, unit, index;
   DeceptusU8 code;
   if (block >= blob->blocks)
   {
      smd_graphics_error = 1;
      return 0;
   }
   source = smdBlockStart(blob, block);
   end = smdBlockStart(blob, block + 1);
   out = destination;
   out_end = destination + blob->block_bytes;
   unit = blob->unit_bytes;
   if (unit == 1)
   {
      if (!unpackByteRuns(source, end, out, out_end))
      {
         smd_graphics_error = 1;
         return 0;
      }
      return 1;
   }
   while ((source < end) && (out < out_end))
   {
      code = *source++;
      count = (code < 128) ? code + 1 : code - 127;
      bytes = count * unit;
      if ((bytes > (DeceptusU16)(out_end - out)) || (source + ((code < 128) ? bytes : unit) > end))
      {
         smd_graphics_error = 1;
         return 0;
      }
      if (code < 128)
      {
         do
         {
            *out++ = *source++;
         } while (--bytes);
      }
      else
      {
         unit_source = source;
         do
         {
            for (index = 0; index < unit; ++index)
            {
               *out++ = unit_source[index];
            }
         } while (--count);
         source += unit;
      }
   }
   if ((out != out_end) || (source != end))
   {
      smd_graphics_error = 1;
      return 0;
   }
   return 1;
}

const DeceptusU8* smdCell(const SmdRomBlob* blob, DeceptusU16 row, DeceptusU16 column)
{
   const DeceptusU8 *source, *end;
   DeceptusU16 count, bytes;
   DeceptusU8 code;
   if (row >= blob->blocks || column >= blob->block_bytes / 4 || blob->unit_bytes != 4)
   {
      smd_graphics_error = 1;
      return 0;
   }
   source = smdBlockStart(blob, row);
   end = smdBlockStart(blob, row + 1);
   while (source < end)
   {
      code = *source++;
      count = code < 128 ? code + 1 : code - 127;
      bytes = code < 128 ? count * 4 : 4;
      if (source + bytes > end)
      {
         break;
      }
      if (column < count)
      {
         return source + (code < 128 ? column * 4 : 0);
      }
      column -= count;
      source += bytes;
   }
   smd_graphics_error = 1;
   return 0;
}

/* unpackByteRuns for bytes bytes (an even count), written as words to the video data port instead of
   into memory: a literal run two bytes at a time, a repeat run as the repeated byte doubled into a
   word; a byte left over at the end of a run waits in the word's high half for the next run. returns
   0 when a run would pass either end, or the runs do not end together with the output. */
static DeceptusU8 unpackByteRunsToPort(const DeceptusU8* source, const DeceptusU8* end, DeceptusU16 bytes, volatile DeceptusU16* port)
{
   DeceptusU32 code, word, room, half;
   DeceptusU8 result;
   __asm__ volatile(
      "    moveq   #0,%[half]\n"
      "1:  cmpa.l  %[end],%[source]\n"
      "    bcc.s   4f\n"
      "    tst.w   %[bytes]\n"
      "    beq.s   4f\n"
      "    moveq   #0,%[code]\n"
      "    move.b  (%[source])+,%[code]\n"
      "    bmi.s   3f\n"
      /* literal: code + 1 bytes, which must fit the output and the source. */
      "    addq.w  #1,%[code]\n"
      "    cmp.w   %[bytes],%[code]\n"
      "    bhi.s   5f\n"
      "    move.l  %[end],%[room]\n"
      "    sub.l   %[source],%[room]\n"
      "    cmp.l   %[code],%[room]\n"
      "    bcs.s   5f\n"
      "    sub.w   %[code],%[bytes]\n"
      "    tst.b   %[half]\n"
      "    beq.s   2f\n"
      "    move.b  (%[source])+,%[word]\n"
      "    move.w  %[word],(%[port])\n"
      "    moveq   #0,%[half]\n"
      "    subq.w  #1,%[code]\n"
      "2:  lsr.w   #1,%[code]\n"
      "    bcc.s   6f\n"
      /* an odd count: the last byte waits for the next run. */
      "    st      %[half]\n"
      "6:  subq.w  #1,%[code]\n"
      "    bmi.s   7f\n"
      "8:  move.b  (%[source])+,%[word]\n"
      "    lsl.w   #8,%[word]\n"
      "    move.b  (%[source])+,%[word]\n"
      "    move.w  %[word],(%[port])\n"
      "    dbra    %[code],8b\n"
      "7:  tst.b   %[half]\n"
      "    beq.s   1b\n"
      "    move.b  (%[source])+,%[word]\n"
      "    lsl.w   #8,%[word]\n"
      "    bra.s   1b\n"
      /* repeat: code - 127 copies of the next byte. */
      "3:  sub.w   #127,%[code]\n"
      "    cmp.w   %[bytes],%[code]\n"
      "    bhi.s   5f\n"
      "    cmpa.l  %[end],%[source]\n"
      "    bcc.s   5f\n"
      "    sub.w   %[code],%[bytes]\n"
      "    tst.b   %[half]\n"
      "    beq.s   9f\n"
      "    move.b  (%[source]),%[word]\n"
      "    move.w  %[word],(%[port])\n"
      "    moveq   #0,%[half]\n"
      "    subq.w  #1,%[code]\n"
      "9:  move.b  (%[source])+,%[word]\n"
      "    move.b  %[word],%[room]\n"
      "    lsl.w   #8,%[word]\n"
      "    move.b  %[room],%[word]\n"
      "    lsr.w   #1,%[code]\n"
      "    bcc.s   10f\n"
      "    st      %[half]\n"
      "10: subq.w  #1,%[code]\n"
      "    bmi.s   1b\n"
      "11: move.w  %[word],(%[port])\n"
      "    dbra    %[code],11b\n"
      "    bra.s   1b\n"
      "4:  tst.w   %[bytes]\n"
      "    sne     %[result]\n"
      "    bne.s   12f\n"
      "    tst.b   %[half]\n"
      "    sne     %[result]\n"
      "    bne.s   12f\n"
      "    cmpa.l  %[end],%[source]\n"
      "    sne     %[result]\n"
      "    bra.s   12f\n"
      "5:  st      %[result]\n"
      "12:\n"
      : [source] "+a"(source),
        [bytes] "+d"(bytes),
        [code] "=&d"(code),
        [word] "=&d"(word),
        [room] "=&d"(room),
        [half] "=&d"(half),
        [result] "=&d"(result)
      : [end] "a"(end), [port] "a"(port)
      : "cc", "memory"
   );
   /* result holds 0 for success and 0xff for failure. */
   return (DeceptusU8)!result;
}

/* tiles packed as row codes (the converter's Writer.tile_rows) to the data port, one after the
   other until end: per tile a word of 2-bit codes, row 0 first, then the long words of the new rows.
   00 repeats the row above, 01 is a zero row, 10 reads a new row. about 50 cycles a row, where the
   byte runs took about 60 a word. returns 0 when the rows read do not end exactly at end. */
static DeceptusU8 unpackTileRowsToPort(const DeceptusU16* source, const DeceptusU8* end, volatile DeceptusU32* port)
{
   DeceptusU32 codes, row, count;
   __asm__ volatile(
      "0:  move.w  (%[source])+,%[codes]\n"
      "    moveq   #0,%[row]\n"
      "    moveq   #7,%[count]\n"
      "1:  add.w   %[codes],%[codes]\n"
      "    bcc.s   2f\n"
      "    add.w   %[codes],%[codes]\n"
      "    move.l  (%[source])+,%[row]\n"
      "    move.l  %[row],(%[port])\n"
      "    dbra    %[count],1b\n"
      "    bra.s   4f\n"
      "2:  add.w   %[codes],%[codes]\n"
      "    bcc.s   3f\n"
      "    moveq   #0,%[row]\n"
      "3:  move.l  %[row],(%[port])\n"
      "    dbra    %[count],1b\n"
      "4:  cmpa.l  %[end],%[source]\n"
      "    bcs.s   0b\n"
      : [source] "+a"(source), [codes] "=&d"(codes), [row] "=&d"(row), [count] "=&d"(count)
      : [port] "a"(port), [end] "a"(end)
      : "cc", "memory"
   );
   return (const DeceptusU8*)source == end;
}

DeceptusU8 smdUnpackTiles(const SmdRomBlob* blob, DeceptusU16 block, DeceptusU16 tile)
{
   DeceptusU32 address;
   if ((block >= blob->blocks) || ((blob->unit_bytes != 1) && (blob->unit_bytes != SMD_TILE_ROW_CODES)) || (blob->block_bytes & 1))
   {
      smd_graphics_error = 1;
      return 0;
   }
   address = (DeceptusU32)tile * 32;
   VDP_setAutoInc(2);
   *(volatile DeceptusU32*)VDP_CTRL_PORT = 0x40000000UL | ((address & 0x3fff) << 16) | (address >> 14);
   if (blob->unit_bytes == SMD_TILE_ROW_CODES)
   {
      if (!unpackTileRowsToPort(
             (const DeceptusU16*)smdBlockStart(blob, block), smdBlockStart(blob, block + 1), (volatile DeceptusU32*)VDP_DATA_PORT
          ))
      {
         smd_graphics_error = 1;
         return 0;
      }
      return 1;
   }
   if (!unpackByteRunsToPort(
          smdBlockStart(blob, block), smdBlockStart(blob, block + 1), blob->block_bytes, (volatile DeceptusU16*)VDP_DATA_PORT
       ))
   {
      smd_graphics_error = 1;
      return 0;
   }
   return 1;
}

/* a map row's cells, written by the 68000: a DMA's register set-up and the sound CPU's bus hand-over
   around it cost about as much as writing a whole window row. the caller has set the auto-increment
   to 2. */
void smdWriteWords(const DeceptusU16* data, DeceptusU16 address, DeceptusU16 count)
{
   volatile DeceptusU32* port;
   const DeceptusU32* pairs;
   DeceptusU16 left;
   port = (volatile DeceptusU32*)VDP_DATA_PORT;
   *(volatile DeceptusU32*)VDP_CTRL_PORT = 0x40000000UL | ((DeceptusU32)(address & 0x3fff) << 16) | (address >> 14);
   /* two cells to a long write; the 68000 reads a long from any even address. */
   pairs = (const DeceptusU32*)data;
   for (left = count >> 1; left; --left)
   {
      *port = *pairs++;
   }
   if (count & 1)
   {
      *(volatile DeceptusU16*)port = *(const DeceptusU16*)pairs;
   }
}

/* a DMA of one tile cost about 800 cycles in register set-up and checks, more than the 68000 takes
   to write the tile's eight long words to the data port itself. */
void smdWriteTiles(const DeceptusU32* data, DeceptusU16 tile, DeceptusU16 count)
{
   volatile DeceptusU32* port;
   DeceptusU32 address;
   port = (volatile DeceptusU32*)VDP_DATA_PORT;
   address = (DeceptusU32)tile * 32;
   VDP_setAutoInc(2);
   *(volatile DeceptusU32*)VDP_CTRL_PORT = 0x40000000UL | ((address & 0x3fff) << 16) | (address >> 14);
   for (; count; --count)
   {
      port[0] = data[0];
      port[0] = data[1];
      port[0] = data[2];
      port[0] = data[3];
      port[0] = data[4];
      port[0] = data[5];
      port[0] = data[6];
      port[0] = data[7];
      data += 8;
   }
}
