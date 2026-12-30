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
   cost about 128 cycles per byte in run bookkeeping, this one about 22. */
static DeceptusU8 unpackByteRuns(const DeceptusU8* source, const DeceptusU8* end, DeceptusU8* out, DeceptusU8* out_end)
{
   DeceptusU32 code, room;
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
      : [source] "+a"(source), [out] "+a"(out), [code] "=&d"(code), [room] "=&d"(room), [result] "=&d"(result)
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
