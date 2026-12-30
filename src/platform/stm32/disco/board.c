/* the STM32F769I-DISCO (board.h): a Cortex-M7 at 200 MHz with 16 MB of SDRAM, 64 MB of QSPI flash and
 * an 800 x 480 panel on the DSI link. ST's board support package (fetched by tools/bootstrap_stm32.py)
 * starts the memories, the panel and the touch controller.
 *
 * the panel shows an 8-bit layer whose palette is the LCD controller's colour table, so the picture
 * keeps the MS-DOS port's palette indices and a thunderstorm flash only rewrites the table. each
 * picture is doubled into the hidden one of two frame buffers in the SDRAM, which the controller
 * takes over at its next vertical blank. the room image is linked into the QSPI flash, which is
 * read where it is. */
#include "../board.h"
#include <string.h>
#include "../touch.h"
#include "deceptus/engine.h"
#include "stm32f769i_discovery.h"
#include "stm32f769i_discovery_lcd.h"
#include "stm32f769i_discovery_qspi.h"
#include "stm32f769i_discovery_sdram.h"
#include "stm32f769i_discovery_ts.h"
#include "video/renderer.h"

#define PANEL_WIDTH 800
#define PANEL_HEIGHT 480
#define PICTURE_X ((PANEL_WIDTH - RENDERER_WIDTH * 2) / 2)
#define PICTURE_Y ((PANEL_HEIGHT - RENDERER_HEIGHT * 2) / 2)
#define FRAME_BYTES (PANEL_WIDTH * PANEL_HEIGHT)
/* the second frame buffer, 1 MB past the first. */
#define BACK_BUFFER_OFFSET 0x00100000UL
/* the longest wait for a vertical blank before the frame buffers swap regardless. */
#define RELOAD_TIMEOUT_MS 100U
/* palette index 0 is black in every room (src/platform/dos/video/ui.c draws its boxes with it). */
#define BORDER 0

extern LTDC_HandleTypeDef hltdc_discovery;
extern DSI_HandleTypeDef hdsi_discovery;
/* the room image (tools/build_stm32.py), linked into the QSPI flash (flash.ld). */
extern const DeceptusU8 room_image[];
extern const DeceptusU8 room_image_end[];

static DeceptusU8* front_buffer;
static DeceptusU8* back_buffer;
static DeceptusU32 colour_table[256];
static DeceptusU8 touch_ready;
static volatile DeceptusU8 reload_done;

void SysTick_Handler(void)
{
   HAL_IncTick();
}

void LTDC_IRQHandler(void)
{
   HAL_LTDC_IRQHandler(&hltdc_discovery);
}

void DSI_IRQHandler(void)
{
   HAL_DSI_IRQHandler(&hdsi_discovery);
}

/* the LCD controller took over the new frame buffer address at the vertical blank. */
void HAL_LTDC_ReloadEventCallback(LTDC_HandleTypeDef* handle)
{
   (void)handle;
   reload_done = 1;
}

static void configureRegion(
   DeceptusU8 number,
   DeceptusU32 base,
   DeceptusU8 size,
   DeceptusU8 access,
   DeceptusU8 cacheable,
   DeceptusU8 executable
)
{
   MPU_Region_InitTypeDef region;
   region.Enable = MPU_REGION_ENABLE;
   region.Number = number;
   region.BaseAddress = base;
   region.Size = size;
   region.AccessPermission = access;
   region.IsBufferable = MPU_ACCESS_NOT_BUFFERABLE;
   region.IsCacheable = cacheable ? MPU_ACCESS_CACHEABLE : MPU_ACCESS_NOT_CACHEABLE;
   region.IsShareable = MPU_ACCESS_NOT_SHAREABLE;
   region.TypeExtField = MPU_TEX_LEVEL0;
   region.SubRegionDisable = 0;
   region.DisableExec = executable ? MPU_INSTRUCTION_ACCESS_ENABLE : MPU_INSTRUCTION_ACCESS_DISABLE;
   HAL_MPU_ConfigRegion(&region);
}

/* the SDRAM is write-through, so the LCD controller sees every finished picture without cache
   maintenance; the QSPI flash is cached for reading. */
static void configureMemory(void)
{
   HAL_MPU_Disable();
   configureRegion(MPU_REGION_NUMBER0, 0xC0000000UL, MPU_REGION_SIZE_32MB, MPU_REGION_FULL_ACCESS, 1, 0);
   configureRegion(MPU_REGION_NUMBER1, 0x90000000UL, MPU_REGION_SIZE_64MB, MPU_REGION_PRIV_RO_URO, 1, 0);
   HAL_MPU_Enable(MPU_PRIVILEGED_DEFAULT);
   SCB_EnableICache();
   SCB_EnableDCache();
}

/* 200 MHz from the 25 MHz crystal, as in ST's display examples for this board: the panel's pixel
   clock and the SDRAM timing in the board support package expect it. */
static DeceptusU8 configureClocks(void)
{
   RCC_OscInitTypeDef oscillator;
   RCC_ClkInitTypeDef clocks;
   memset(&oscillator, 0, sizeof(oscillator));
   memset(&clocks, 0, sizeof(clocks));
   oscillator.OscillatorType = RCC_OSCILLATORTYPE_HSE;
   oscillator.HSEState = RCC_HSE_ON;
   oscillator.PLL.PLLState = RCC_PLL_ON;
   oscillator.PLL.PLLSource = RCC_PLLSOURCE_HSE;
   oscillator.PLL.PLLM = 25;
   oscillator.PLL.PLLN = 400;
   oscillator.PLL.PLLP = RCC_PLLP_DIV2;
   oscillator.PLL.PLLQ = 9;
   oscillator.PLL.PLLR = 7;
   if (HAL_RCC_OscConfig(&oscillator) != HAL_OK || HAL_PWREx_EnableOverDrive() != HAL_OK)
   {
      return 0;
   }
   clocks.ClockType = RCC_CLOCKTYPE_SYSCLK | RCC_CLOCKTYPE_HCLK | RCC_CLOCKTYPE_PCLK1 | RCC_CLOCKTYPE_PCLK2;
   clocks.SYSCLKSource = RCC_SYSCLKSOURCE_PLLCLK;
   clocks.AHBCLKDivider = RCC_SYSCLK_DIV1;
   clocks.APB1CLKDivider = RCC_HCLK_DIV4;
   clocks.APB2CLKDivider = RCC_HCLK_DIV2;
   return HAL_RCC_ClockConfig(&clocks, FLASH_LATENCY_7) == HAL_OK;
}

static DeceptusU8 openDisplay(void)
{
   if (BSP_LCD_Init() != LCD_OK)
   {
      return 0;
   }
   front_buffer = (DeceptusU8*)LCD_FB_START_ADDRESS;
   back_buffer = front_buffer + BACK_BUFFER_OFFSET;
   memset(front_buffer, BORDER, FRAME_BYTES);
   memset(back_buffer, BORDER, FRAME_BYTES);
   BSP_LCD_LayerDefaultInit(0, (uint32_t)front_buffer);
   HAL_LTDC_SetPixelFormat(&hltdc_discovery, LTDC_PIXEL_FORMAT_L8, 0);
   HAL_LTDC_ConfigCLUT(&hltdc_discovery, (uint32_t*)colour_table, 256, 0);
   HAL_LTDC_EnableCLUT(&hltdc_discovery, 0);
   BSP_LCD_SelectLayer(0);
   BSP_LCD_SetLayerVisible(0, ENABLE);
   BSP_LCD_DisplayOn();
   return 1;
}

DeceptusU8 boardOpen(void)
{
   configureMemory();
   HAL_Init();
   if (!configureClocks() || BSP_SDRAM_Init() != SDRAM_OK || BSP_QSPI_Init() != QSPI_OK || BSP_QSPI_EnableMemoryMappedMode() != QSPI_OK ||
       !openDisplay())
   {
      return 0;
   }
   BSP_PB_Init(BUTTON_USER, BUTTON_MODE_GPIO);
   touch_ready = BSP_TS_Init(PANEL_WIDTH, PANEL_HEIGHT) == TS_OK;
   return 1;
}

const DeceptusU8* boardRoomImage(void)
{
   return room_image;
}

DeceptusU32 boardRoomImageSize(void)
{
   return (DeceptusU32)(room_image_end - room_image);
}

DeceptusU32 boardClock(void)
{
   /* HAL_GetTick counts milliseconds; the wrap after 49 days shows as one late picture. */
   return (DeceptusU32)(((unsigned long long)HAL_GetTick() * BOARD_CLOCK_HZ) / 1000U);
}

/* the user button jumps and confirms, so the game can start without touching the panel. */
DeceptusU16 boardButtons(void)
{
   TS_StateTypeDef touch;
   DeceptusU16 buttons;
   DeceptusU8 index;
   buttons = BSP_PB_GetState(BUTTON_USER) != GPIO_PIN_RESET ? (DeceptusU16)(DECEPTUS_JUMP | DECEPTUS_ACCEPT) : 0;
   if (touch_ready && BSP_TS_GetState(&touch) == TS_OK)
   {
      for (index = 0; index < touch.touchDetected && index < TS_MAX_NB_TOUCH; ++index)
      {
         buttons |= touchButtons(touch.touchX[index], touch.touchY[index], PANEL_WIDTH, PANEL_HEIGHT);
      }
   }
   return buttons;
}

static void doublePicture(const DeceptusU8* picture, DeceptusU8* frame)
{
   const DeceptusU8* source;
   DeceptusU32 *top, *bottom, pair;
   DeceptusU16 row, column;
   for (row = 0; row < RENDERER_HEIGHT; ++row)
   {
      source = picture + (DeceptusU32)row * RENDERER_WIDTH;
      top = (DeceptusU32*)(frame + (DeceptusU32)(PICTURE_Y + row * 2) * PANEL_WIDTH + PICTURE_X);
      bottom = top + PANEL_WIDTH / 4;
      for (column = 0; column < RENDERER_WIDTH; column += 2)
      {
         pair = source[column] * 0x0101UL | (DeceptusU32)source[column + 1] * 0x01010000UL;
         *top++ = pair;
         *bottom++ = pair;
      }
   }
}

/* the frame buffer address changes at the next vertical blank; when the panel stops, it changes at
   once rather than stalling the game. */
static void swapBuffers(void)
{
   DeceptusU8* shown;
   DeceptusU32 start;
   reload_done = 0;
   HAL_LTDC_SetAddress_NoReload(&hltdc_discovery, (uint32_t)back_buffer, 0);
   if (HAL_LTDC_Reload(&hltdc_discovery, LTDC_RELOAD_VERTICAL_BLANKING) != HAL_OK)
   {
      __HAL_LTDC_RELOAD_IMMEDIATE_CONFIG(&hltdc_discovery);
   }
   else
   {
      start = HAL_GetTick();
      while (!reload_done)
      {
         if (HAL_GetTick() - start > RELOAD_TIMEOUT_MS)
         {
            __HAL_LTDC_DISABLE_IT(&hltdc_discovery, LTDC_IT_RR);
            __HAL_LTDC_RELOAD_IMMEDIATE_CONFIG(&hltdc_discovery);
            break;
         }
      }
   }
   shown = back_buffer;
   back_buffer = front_buffer;
   front_buffer = shown;
}

void boardPresent(const DeceptusU8* picture, const DeceptusU8* palette)
{
   DeceptusU16 index;
   doublePicture(picture, back_buffer);
   if (palette)
   {
      for (index = 0; index < 256; ++index)
      {
         colour_table[index] = ((DeceptusU32)(palette[index * 3] * 255 / 63) << 16) |
                               ((DeceptusU32)(palette[index * 3 + 1] * 255 / 63) << 8) | (DeceptusU32)(palette[index * 3 + 2] * 255 / 63);
      }
   }
   swapBuffers();
   /* the colour table changes in the vertical blank that just began, with the picture it belongs to. */
   if (palette)
   {
      HAL_LTDC_ConfigCLUT(&hltdc_discovery, (uint32_t*)colour_table, 256, 0);
   }
}

DeceptusU8 boardQuit(void)
{
   return 0;
}
