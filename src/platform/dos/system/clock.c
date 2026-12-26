#include "clock.h"
#include <time.h>
#include "vga.h"

static uclock_t start;

void clockOpen(void)
{
   start = uclock();
}

DeceptusU32 clockFrames(void)
{
   return (DeceptusU32)((unsigned long long)(uclock() - start) * VGA_REFRESH_MILLIHERTZ / ((unsigned long long)UCLOCKS_PER_SEC * 1000ULL));
}

DeceptusU32 clockMicroseconds(void)
{
   return (DeceptusU32)((unsigned long long)(uclock() - start) * 1000000ULL / UCLOCKS_PER_SEC);
}
