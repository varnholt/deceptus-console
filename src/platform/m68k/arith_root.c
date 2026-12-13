/* the 68000's floor(sqrt(v)) for include/arith.h: the 16-bit range from a table and at most a few
   multiplies; larger values from the root of their upper 16 bits, one newton step and a few
   multiplies, where the portable digit-by-digit root takes sixteen rounds of 32-bit arithmetic. */
#include "arith.h"

/* floor(sqrt(high * 256 + 255)): the root of the largest value with this upper byte, an upper bound
   for every value that shares it, within one step from an upper byte of 64 on. */
static const DeceptusU8 root_upper_bounds[256] = {
   15, 22, 27, 31, 35, 39, 42, 45, 47, 50, 53, 55, 57, 59, 61, 63,
   65, 67, 69, 71, 73, 75, 76, 78, 79, 81, 83, 84, 86, 87, 89, 90,
   91, 93, 94, 95, 97, 98, 99, 101, 102, 103, 104, 106, 107, 108, 109, 110,
   111, 113, 114, 115, 116, 117, 118, 119, 120, 121, 122, 123, 124, 125, 126, 127,
   128, 129, 130, 131, 132, 133, 134, 135, 136, 137, 138, 139, 140, 141, 142, 143,
   143, 144, 145, 146, 147, 148, 149, 150, 150, 151, 152, 153, 154, 155, 155, 156,
   157, 158, 159, 159, 160, 161, 162, 163, 163, 164, 165, 166, 167, 167, 168, 169,
   170, 170, 171, 172, 173, 173, 174, 175, 175, 176, 177, 178, 178, 179, 180, 181,
   181, 182, 183, 183, 184, 185, 185, 186, 187, 187, 188, 189, 189, 190, 191, 191,
   192, 193, 193, 194, 195, 195, 196, 197, 197, 198, 199, 199, 200, 201, 201, 202,
   203, 203, 204, 204, 205, 206, 206, 207, 207, 208, 209, 209, 210, 211, 211, 212,
   212, 213, 214, 214, 215, 215, 216, 217, 217, 218, 218, 219, 219, 220, 221, 221,
   222, 222, 223, 223, 224, 225, 225, 226, 226, 227, 227, 228, 229, 229, 230, 230,
   231, 231, 232, 232, 233, 234, 234, 235, 235, 236, 236, 237, 237, 238, 238, 239,
   239, 240, 241, 241, 242, 242, 243, 243, 244, 244, 245, 245, 246, 246, 247, 247,
   248, 248, 249, 249, 250, 250, 251, 251, 252, 252, 253, 253, 254, 254, 255, 255,
};

/* floor(sqrt(value)) for value <= 65535, and its square in square. */
static DeceptusU16 rootU16(DeceptusU16 value, DeceptusU32* square)
{
   DeceptusU16 root;
   root = root_upper_bounds[value >> 8];
   while ((*square = arithSquareU16(root)) > value)
   {
      --root;
   }
   return root;
}

/* kept out of line: every caller inlining its own copy costs startup memory the A500 lacks. */
__attribute__((noinline)) DeceptusU16 m68kRootU32(DeceptusU32 value)
{
   DeceptusU32 square, rest;
   DeceptusU16 upper, guess, root;
   DeceptusU8 shift;
   if (value <= 65535UL)
   {
      return rootU16((DeceptusU16)value, &square);
   }
   /* an even shift that leaves 15 or 16 significant bits: their root has 8 bits, so the guess below
      is within 1/128 of the value's root. */
   shift = 16;
   while ((value >> shift) < 16384UL)
   {
      shift -= 2;
   }
   upper = rootU16((DeceptusU16)(value >> shift), &square);
   guess = (DeceptusU16)(upper << (shift / 2));
   /* one newton step never lands below the root, and from this guess at most a few above it: the
      quotient fits the 16-bit divide, since value lies below (upper + 1)^2 << shift. */
   rest = value - (square << shift);
   rest = (DeceptusU32)guess + (arithDivU32U16(rest, guess) >> 1);
   root = (rest > 65535UL) ? 65535U : (DeceptusU16)rest;
   while (arithSquareU16(root) > value)
   {
      --root;
   }
   return root;
}
