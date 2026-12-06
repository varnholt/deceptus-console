#ifndef AMIGA_ROPE_CACHE_H
#define AMIGA_ROPE_CACHE_H
#include "deceptus/appearance.h"

/* the grab ropes' pieces, as the shared drawing emits them, kept while a rope's points stay where
   they were: a rope's 30 or so pieces cost about 120 lines a picture to work out on the 68000. */
DeceptusU8 amigaRopeSprites(const struct DeceptusEngine* engine, DeceptusSpriteEmitter emit, void* context);
#endif
