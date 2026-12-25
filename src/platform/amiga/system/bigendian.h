#ifndef AMIGA_BIG_ENDIAN_H
#define AMIGA_BIG_ENDIAN_H

#include "deceptus/types.h"

/* fields of the converted room, sprite, tile and message box files are big-endian. they are read a
   byte at a time because they are not always word-aligned. */
static __inline__ DeceptusU16 readBigEndianWord(const DeceptusU8* bytes)
{
   return (DeceptusU16)(((DeceptusU16)bytes[0] << 8) | bytes[1]);
}

static __inline__ DeceptusU32 readBigEndianLong(const DeceptusU8* bytes)
{
   return ((DeceptusU32)readBigEndianWord(bytes) << 16) | readBigEndianWord(bytes + 2);
}

#endif
