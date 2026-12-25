#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>
#include "deceptus/engine.h"
#include "stm32_opening.h"

/* Windows simulation of the STM32 board port.
 *
 * Runs the same runtime, renderer and preview assets as the firmware, with a
 * fake board that reports the 800x480 DISCO panel.  Each frame goes to a
 * RGB565 frame buffer, which is shown in a window (or written to a BMP file
 * with --frames/--out) so scaling, aspect ratio and rendering can be checked
 * before flashing the real board.
 *
 * Keys: arrows = LEFT/RIGHT/UP/DOWN, Z or Space = JUMP, P = PAUSE,
 *       R = RESTART, Escape = quit. */

#define SIM_WIDTH 800
#define SIM_HEIGHT 480

static DeceptusU16 display[SIM_WIDTH * SIM_HEIGHT];
static DeceptusU32 sim_milliseconds;
static DWORD frame_pixels[SIM_WIDTH * SIM_HEIGHT];
static DeceptusU8* opening_data;
static DeceptusU8* opening_scratch;
static DeceptusU32 opening_size;

static void simInit(void)
{
}

static DeceptusU16 simWidth(void)
{
   return SIM_WIDTH;
}

static DeceptusU16 simHeight(void)
{
   return SIM_HEIGHT;
}

static DeceptusU16* simFramebuffer(void)
{
   return display;
}

static DeceptusU16 simReadButtons(void)
{
   DeceptusU16 buttons;

   buttons = 0;
   if (GetAsyncKeyState(VK_LEFT) & 0x8000)
   {
      buttons |= DECEPTUS_LEFT;
   }
   if (GetAsyncKeyState(VK_RIGHT) & 0x8000)
   {
      buttons |= DECEPTUS_RIGHT;
   }
   if ((GetAsyncKeyState(VK_UP) & 0x8000) != 0)
   {
      buttons |= DECEPTUS_UP;
   }
   if (GetAsyncKeyState(VK_DOWN) & 0x8000)
   {
      buttons |= DECEPTUS_DOWN;
   }
   if ((GetAsyncKeyState('Z') & 0x8000) || (GetAsyncKeyState(VK_SPACE) & 0x8000))
   {
      buttons |= DECEPTUS_JUMP;
   }
   if (GetAsyncKeyState('P') & 0x8000)
   {
      buttons |= DECEPTUS_PAUSE;
   }
   if (GetAsyncKeyState('R') & 0x8000)
   {
      buttons |= DECEPTUS_RESTART;
   }
   return buttons;
}

static DeceptusU32 simReadMilliseconds(void)
{
   return sim_milliseconds;
}

static const DeceptusStm32Board simBoard =
   {"simulation", simInit, simWidth, simHeight, simFramebuffer, simReadButtons, simReadMilliseconds, 0};

static void convertFrame(void)
{
   DeceptusU32 index;

   for (index = 0; index < SIM_WIDTH * SIM_HEIGHT; ++index)
   {
      DeceptusU16 pixel;
      DeceptusU32 red;
      DeceptusU32 green;
      DeceptusU32 blue;

      pixel = display[index];
      red = (pixel >> 11) & 0x1F;
      green = (pixel >> 5) & 0x3F;
      blue = pixel & 0x1F;
      red = (red << 3) | (red >> 2);
      green = (green << 2) | (green >> 4);
      blue = (blue << 3) | (blue >> 2);
      frame_pixels[index] = 0xFF000000U | (red << 16) | (green << 8) | blue;
   }
}

static LRESULT CALLBACK simWindowProc(HWND window, UINT message, WPARAM wparam, LPARAM lparam)
{
   (void)wparam;
   (void)lparam;
   switch (message)
   {
      case WM_PAINT:
      {
         PAINTSTRUCT paint;
         HDC context;
         RECT client;
         BITMAPINFO info;

         context = BeginPaint(window, &paint);
         GetClientRect(window, &client);
         memset(&info, 0, sizeof(info));
         info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
         info.bmiHeader.biWidth = SIM_WIDTH;
         info.bmiHeader.biHeight = -SIM_HEIGHT;
         info.bmiHeader.biPlanes = 1;
         info.bmiHeader.biBitCount = 32;
         info.bmiHeader.biCompression = BI_RGB;
         StretchDIBits(
            context,
            0,
            0,
            client.right - client.left,
            client.bottom - client.top,
            0,
            0,
            SIM_WIDTH,
            SIM_HEIGHT,
            frame_pixels,
            &info,
            DIB_RGB_COLORS,
            SRCCOPY
         );
         EndPaint(window, &paint);
         return 0;
      }
      case WM_DESTROY:
         PostQuitMessage(0);
         return 0;
      default:
         return DefWindowProcA(window, message, wparam, lparam);
   }
}

static void presentWindow(HWND window)
{
   HDC context;
   RECT client;
   BITMAPINFO info;

   context = GetDC(window);
   GetClientRect(window, &client);
   memset(&info, 0, sizeof(info));
   info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
   info.bmiHeader.biWidth = SIM_WIDTH;
   info.bmiHeader.biHeight = -SIM_HEIGHT;
   info.bmiHeader.biPlanes = 1;
   info.bmiHeader.biBitCount = 32;
   info.bmiHeader.biCompression = BI_RGB;
   StretchDIBits(
      context,
      0,
      0,
      client.right - client.left,
      client.bottom - client.top,
      0,
      0,
      SIM_WIDTH,
      SIM_HEIGHT,
      frame_pixels,
      &info,
      DIB_RGB_COLORS,
      SRCCOPY
   );
   ReleaseDC(window, context);
}

static int writeBitmap(const char* path)
{
   FILE* file;
   BITMAPFILEHEADER header;
   BITMAPINFOHEADER info;
   unsigned char row[SIM_WIDTH * 3];
   int y;

   file = fopen(path, "wb");
   if (file == 0)
   {
      return 0;
   }
   memset(&header, 0, sizeof(header));
   memset(&info, 0, sizeof(info));
   info.biSize = sizeof(BITMAPINFOHEADER);
   info.biWidth = SIM_WIDTH;
   info.biHeight = SIM_HEIGHT;
   info.biPlanes = 1;
   info.biBitCount = 24;
   info.biCompression = BI_RGB;
   info.biSizeImage = (DWORD)(((SIM_WIDTH * 3 + 3) & ~3) * SIM_HEIGHT);
   header.bfType = 0x4D42;
   header.bfOffBits = sizeof(header) + sizeof(info);
   header.bfSize = header.bfOffBits + info.biSizeImage;
   fwrite(&header, sizeof(header), 1, file);
   fwrite(&info, sizeof(info), 1, file);
   for (y = SIM_HEIGHT - 1; y >= 0; --y)
   {
      int x;
      for (x = 0; x < SIM_WIDTH; ++x)
      {
         DWORD pixel;

         pixel = frame_pixels[(size_t)y * SIM_WIDTH + (size_t)x];
         row[x * 3 + 0] = (unsigned char)(pixel & 0xFF);
         row[x * 3 + 1] = (unsigned char)((pixel >> 8) & 0xFF);
         row[x * 3 + 2] = (unsigned char)((pixel >> 16) & 0xFF);
      }
      fwrite(row, 1, SIM_WIDTH * 3, file);
   }
   fclose(file);
   return 1;
}

static int loadOpening(void)
{
   const char* path;
   FILE* file;
   long length;

   path = "assets/generated/stm32/opening.bin";
   file = fopen(path, "rb");
   if (file == 0)
   {
      fprintf(stderr, "cannot open %s\n", path);
      return 0;
   }
   fseek(file, 0, SEEK_END);
   length = ftell(file);
   fseek(file, 0, SEEK_SET);
   if (length <= 0)
   {
      fclose(file);
      fprintf(stderr, "empty %s\n", path);
      return 0;
   }
   opening_size = (DeceptusU32)length;
   opening_data = (DeceptusU8*)malloc(opening_size);
   opening_scratch = (DeceptusU8*)malloc(DECEPTUS_STM32_SCRATCH_BYTES);
   if (opening_data == 0 || opening_scratch == 0)
   {
      fclose(file);
      fprintf(stderr, "out of memory for the opening image\n");
      return 0;
   }
   if (fread(opening_data, 1, opening_size, file) != opening_size)
   {
      fclose(file);
      fprintf(stderr, "cannot read %s\n", path);
      return 0;
   }
   fclose(file);
   return 1;
}

int main(int argc, char** argv)
{
   int frames_to_dump;
   int start_room;
   const char* dump_path;
   const char* script_text;
   WNDCLASSA window_class;
   HWND window;
   DWORD previous;
   DWORD accumulated;
   int index;

   frames_to_dump = 0;
   start_room = -1;
   dump_path = 0;
   script_text = 0;
   for (index = 1; index < argc; ++index)
   {
      if (strcmp(argv[index], "--frames") == 0 && index + 1 < argc)
      {
         ++index;
         frames_to_dump = atoi(argv[index]);
      }
      else if (strcmp(argv[index], "--out") == 0 && index + 1 < argc)
      {
         ++index;
         dump_path = argv[index];
      }
      else if (strcmp(argv[index], "--room") == 0 && index + 1 < argc)
      {
         ++index;
         start_room = atoi(argv[index]);
      }
      else if (strcmp(argv[index], "--script") == 0 && index + 1 < argc)
      {
         ++index;
         script_text = argv[index];
      }
   }

   if (!loadOpening())
   {
      return 1;
   }
   sim_milliseconds = 0;
   deceptusStm32OpeningInit(&simBoard, opening_data, opening_scratch);
   if (start_room >= 0 && start_room < DECEPTUS_ADVENTURE_ROOMS)
   {
      deceptusStm32OpeningSimRoom((DeceptusU8)start_room);
   }

   if (frames_to_dump > 0 && dump_path != 0)
   {
      int entry;
      int remaining;
      int mask;
      const char* cursor;

      cursor = script_text;
      entry = 0;
      remaining = 0;
      mask = 0;
      for (index = 0; index < frames_to_dump; ++index)
      {
         if (remaining == 0 && cursor != 0 && *cursor)
         {
            char* end;
            long count;
            long value;

            count = strtol(cursor, &end, 10);
            if (*end == ':')
            {
               value = strtol(end + 1, &end, 0);
               mask = (int)value;
               remaining = (int)count;
               cursor = end;
               if (*cursor == ',' || *cursor == ';')
               {
                  ++cursor;
               }
            }
            else
            {
               cursor = 0;
            }
         }
         if (remaining > 0)
         {
            --remaining;
         }
         sim_milliseconds += 16;
         deceptusStm32OpeningUpdate((DeceptusU16)mask, 16);
      }
      convertFrame();
      if (!writeBitmap(dump_path))
      {
         fprintf(stderr, "cannot write %s\n", dump_path);
         return 1;
      }
      printf("wrote %s after %d frames\n", dump_path, frames_to_dump);
      return 0;
   }

   memset(&window_class, 0, sizeof(window_class));
   window_class.lpfnWndProc = simWindowProc;
   window_class.hInstance = GetModuleHandleA(0);
   window_class.lpszClassName = "DeceptusStm32Sim";
   window_class.hCursor = LoadCursorA(0, IDC_ARROW);
   window_class.hbrBackground = (HBRUSH)GetStockObject(BLACK_BRUSH);
   RegisterClassA(&window_class);
   window = CreateWindowA(
      "DeceptusStm32Sim",
      "Deceptus STM32 simulation - 800x480 panel",
      WS_OVERLAPPEDWINDOW,
      CW_USEDEFAULT,
      CW_USEDEFAULT,
      SIM_WIDTH + 16,
      SIM_HEIGHT + 39,
      0,
      0,
      window_class.hInstance,
      0
   );
   if (window == 0)
   {
      fprintf(stderr, "cannot create window\n");
      return 1;
   }
   ShowWindow(window, SW_SHOW);
   UpdateWindow(window);
   previous = GetTickCount();
   accumulated = 0;
   for (;;)
   {
      MSG message;
      DWORD now;
      DWORD elapsed;

      while (PeekMessageA(&message, 0, 0, 0, PM_REMOVE))
      {
         if (message.message == WM_QUIT)
         {
            return 0;
         }
         TranslateMessage(&message);
         DispatchMessageA(&message);
      }
      if (GetAsyncKeyState(VK_ESCAPE) & 0x8000)
      {
         return 0;
      }
      now = GetTickCount();
      elapsed = now - previous;
      previous = now;
      sim_milliseconds = now;
      accumulated += elapsed;
      if (accumulated > 64)
      {
         accumulated = 64;
      }
      if (accumulated >= 16)
      {
         DWORD steps;

         steps = accumulated / 16;
         accumulated -= steps * 16;
         deceptusStm32OpeningUpdate(simReadButtons(), steps * 16);
         convertFrame();
         presentWindow(window);
      }
      Sleep(1);
   }
}
