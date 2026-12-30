/* the board in a window on Windows: the same main loop, rooms and picture as on the STM32F769I-DISCO,
 * shown at twice the size in an 800 x 480 window like the board's panel. keys as in the MS-DOS port;
 * the mouse touches the panel (touch.h). the room image is rooms.bin next to the program.
 *
 * built with DOS_ROUTE it is the route check's replay (tools/verify_stm32.py): no window, no waiting,
 * the inputs come from ROUTE.BIN (src/platform/dos/route.h). */
#define WIN32_LEAN_AND_MEAN
#include "../board.h"
#include <stdio.h>
#include <stdlib.h>
#include <windows.h>
#include "../touch.h"
#include "deceptus/engine.h"
#include "system/clock.h"
#include "video/renderer.h"

#define PANEL_WIDTH 800
#define PANEL_HEIGHT 480
#define SCALE 2
#define PICTURE_X ((PANEL_WIDTH - RENDERER_WIDTH * SCALE) / 2)
#define PICTURE_Y ((PANEL_HEIGHT - RENDERER_HEIGHT * SCALE) / 2)
#define DISPLAY_HZ 60

typedef struct PictureInfo
{
   BITMAPINFOHEADER header;
   RGBQUAD colours[256];
} PictureInfo;

static DeceptusU8* image;
static DeceptusU32 image_size;
static LARGE_INTEGER frequency, started;
static DeceptusU8 quit;

static LONGLONG counter(void)
{
   LARGE_INTEGER now;
   QueryPerformanceCounter(&now);
   return now.QuadPart - started.QuadPart;
}

DeceptusU32 clockMicroseconds(void)
{
   return (DeceptusU32)(counter() * 1000000 / frequency.QuadPart);
}

DeceptusU32 boardClock(void)
{
   return (DeceptusU32)(counter() * BOARD_CLOCK_HZ / frequency.QuadPart);
}

static DeceptusU8 loadImage(void)
{
   char path[MAX_PATH];
   char* slash;
   FILE* file;
   long size;
   DWORD length;
   length = GetModuleFileNameA(0, path, sizeof(path));
   if (!length || length >= sizeof(path) - 16)
   {
      return 0;
   }
   slash = strrchr(path, '\\');
   strcpy(slash ? slash + 1 : path, "rooms.bin");
   file = fopen(path, "rb");
   if (!file)
   {
      return 0;
   }
   fseek(file, 0, SEEK_END);
   size = ftell(file);
   fseek(file, 0, SEEK_SET);
   image = size > 0 ? (DeceptusU8*)malloc((size_t)size) : 0;
   if (!image || fread(image, 1, (size_t)size, file) != (size_t)size)
   {
      fclose(file);
      return 0;
   }
   fclose(file);
   image_size = (DeceptusU32)size;
   return 1;
}

const DeceptusU8* boardRoomImage(void)
{
   return image;
}

DeceptusU32 boardRoomImageSize(void)
{
   return image_size;
}

DeceptusU8 boardQuit(void)
{
   return quit;
}

#ifdef DOS_ROUTE

DeceptusU8 boardOpen(void)
{
   QueryPerformanceFrequency(&frequency);
   QueryPerformanceCounter(&started);
   return loadImage();
}

DeceptusU16 boardButtons(void)
{
   return 0;
}

void boardPresent(const DeceptusU8* picture, const DeceptusU8* palette)
{
   (void)picture;
   (void)palette;
}

#else

static HWND window;
static PictureInfo info;
static const DeceptusU8* shown_picture;
static DeceptusU16 keys_held, touch_held;
static LONGLONG next_frame;

static DeceptusU16 keyButtons(WPARAM key)
{
   switch (key)
   {
      case VK_LEFT:
      case 'A':
         return DECEPTUS_LEFT;
      case VK_RIGHT:
      case 'D':
         return DECEPTUS_RIGHT;
      case VK_UP:
      case 'W':
         return DECEPTUS_UP;
      case VK_DOWN:
      case 'S':
         return DECEPTUS_DOWN;
      case VK_CONTROL:
      case 'Z':
         return DECEPTUS_JUMP;
      case VK_SPACE:
         return DECEPTUS_ATTACK;
      case VK_RETURN:
         return DECEPTUS_ACCEPT;
      case VK_ESCAPE:
         return DECEPTUS_PAUSE | DECEPTUS_BACK;
      case VK_BACK:
         return DECEPTUS_BACK;
      case VK_TAB:
         return DECEPTUS_RESTART;
      default:
         return 0;
   }
}

static void drawPicture(HDC context)
{
   if (shown_picture)
   {
      StretchDIBits(
         context,
         PICTURE_X,
         PICTURE_Y,
         RENDERER_WIDTH * SCALE,
         RENDERER_HEIGHT * SCALE,
         0,
         0,
         RENDERER_WIDTH,
         RENDERER_HEIGHT,
         shown_picture,
         (const BITMAPINFO*)&info,
         DIB_RGB_COLORS,
         SRCCOPY
      );
   }
}

static void paint(HDC context)
{
   RECT client;
   GetClientRect(window, &client);
   FillRect(context, &client, (HBRUSH)GetStockObject(BLACK_BRUSH));
   drawPicture(context);
}

static LRESULT CALLBACK windowEvent(HWND handle, UINT message, WPARAM wparam, LPARAM lparam)
{
   PAINTSTRUCT paint_state;
   switch (message)
   {
      case WM_KEYDOWN:
         keys_held |= keyButtons(wparam);
         return 0;
      case WM_KEYUP:
         keys_held &= (DeceptusU16)~keyButtons(wparam);
         return 0;
      case WM_KILLFOCUS:
         keys_held = 0;
         touch_held = 0;
         return 0;
      case WM_LBUTTONDOWN:
      case WM_MOUSEMOVE:
         touch_held = (wparam & MK_LBUTTON) ? touchButtons(LOWORD(lparam), HIWORD(lparam), PANEL_WIDTH, PANEL_HEIGHT) : 0;
         return 0;
      case WM_LBUTTONUP:
         touch_held = 0;
         return 0;
      case WM_PAINT:
         paint(BeginPaint(handle, &paint_state));
         EndPaint(handle, &paint_state);
         return 0;
      case WM_CLOSE:
         quit = 1;
         DestroyWindow(handle);
         return 0;
      default:
         return DefWindowProcA(handle, message, wparam, lparam);
   }
}

DeceptusU8 boardOpen(void)
{
   WNDCLASSA type;
   RECT frame_rect;
   DWORD style;
   QueryPerformanceFrequency(&frequency);
   QueryPerformanceCounter(&started);
   if (!loadImage())
   {
      MessageBoxA(0, "rooms.bin is missing next to the program.", "Deceptus", MB_OK);
      return 0;
   }
   info.header.biSize = sizeof(info.header);
   info.header.biWidth = RENDERER_WIDTH;
   info.header.biHeight = -RENDERER_HEIGHT;
   info.header.biPlanes = 1;
   info.header.biBitCount = 8;
   info.header.biCompression = BI_RGB;
   info.header.biClrUsed = 256;
   ZeroMemory(&type, sizeof(type));
   type.lpfnWndProc = windowEvent;
   type.hInstance = GetModuleHandleA(0);
   type.hCursor = LoadCursor(0, IDC_ARROW);
   type.lpszClassName = "StmPanel";
   RegisterClassA(&type);
   style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
   frame_rect.left = 0;
   frame_rect.top = 0;
   frame_rect.right = PANEL_WIDTH;
   frame_rect.bottom = PANEL_HEIGHT;
   AdjustWindowRect(&frame_rect, style, FALSE);
   window = CreateWindowA(
      type.lpszClassName,
      "Deceptus - STM32F769I-DISCO simulator",
      style | WS_VISIBLE,
      CW_USEDEFAULT,
      CW_USEDEFAULT,
      frame_rect.right - frame_rect.left,
      frame_rect.bottom - frame_rect.top,
      0,
      0,
      type.hInstance,
      0
   );
   next_frame = counter();
   return window != 0;
}

DeceptusU16 boardButtons(void)
{
   return (DeceptusU16)(keys_held | touch_held);
}

/* stands in for the panel's vertical blank: a picture shows at the next 60 Hz frame. */
static void waitFrame(void)
{
   LONGLONG period, now;
   period = frequency.QuadPart / DISPLAY_HZ;
   next_frame += period;
   now = counter();
   if (next_frame < now)
   {
      next_frame = now;
   }
   while ((now = counter()) < next_frame)
   {
      if (next_frame - now > frequency.QuadPart / 500)
      {
         Sleep(1);
      }
   }
}

void boardPresent(const DeceptusU8* picture, const DeceptusU8* palette)
{
   MSG message;
   HDC context;
   DeceptusU16 index;
   if (palette)
   {
      for (index = 0; index < 256; ++index)
      {
         info.colours[index].rgbRed = (BYTE)(palette[index * 3] * 255 / 63);
         info.colours[index].rgbGreen = (BYTE)(palette[index * 3 + 1] * 255 / 63);
         info.colours[index].rgbBlue = (BYTE)(palette[index * 3 + 2] * 255 / 63);
      }
   }
   waitFrame();
   shown_picture = picture;
   if (window)
   {
      context = GetDC(window);
      drawPicture(context);
      ReleaseDC(window, context);
   }
   while (PeekMessageA(&message, 0, 0, 0, PM_REMOVE))
   {
      TranslateMessage(&message);
      DispatchMessageA(&message);
   }
}

#endif
