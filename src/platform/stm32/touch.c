#include "touch.h"
#include "deceptus/engine.h"

DeceptusU16 touchButtons(DeceptusU16 x, DeceptusU16 y, DeceptusU16 width, DeceptusU16 height)
{
   DeceptusU32 across, down;
   /* in twentieths across and tenths down, so the zones keep their place on any panel size. */
   across = (DeceptusU32)x * 20 / width;
   down = (DeceptusU32)y * 10 / height;
   if (across < 6)
   {
      if (down < 5)
      {
         return across < 3 ? DECEPTUS_UP : DECEPTUS_DOWN;
      }
      return across < 3 ? DECEPTUS_LEFT : DECEPTUS_RIGHT;
   }
   if (across >= 14)
   {
      if (down < 5)
      {
         return across < 17 ? DECEPTUS_PAUSE : (DeceptusU16)(DECEPTUS_JUMP | DECEPTUS_BACK);
      }
      return across < 17 ? DECEPTUS_ATTACK : (DeceptusU16)(DECEPTUS_JUMP | DECEPTUS_ACCEPT);
   }
   return down < 3 ? DECEPTUS_RESTART : 0;
}
