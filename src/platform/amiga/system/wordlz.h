#ifndef DECEPTUS_AMIGA_WORDLZ_H
#define DECEPTUS_AMIGA_WORDLZ_H

#include "deceptus/types.h"

/* unpacks a word LZ block (tools/amiga_word_lz.py) of whole words; both buffers start at even
   addresses. returns 0 for a block that does not fill destination_size bytes exactly. */
DeceptusU8 amigaWordLzDecode(const DeceptusU8* source, DeceptusU32 source_size, DeceptusU8* destination, DeceptusU32 destination_size);

#endif
