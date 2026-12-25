#include "stm32_board.h"

/* STM32F769I-DISCO (32F769IDISCOVERY) board port.
 *
 * This file is the only part of the STM32 backend that touches ST hardware.
 * It needs STM32CubeF7 with the 32F769IDISCOVERY BSP enabled (LCD, SDRAM, TS,
 * push button).  Everything else in src/platform/stm32 is portable C compiled
 * without Cube headers.
 *
 * Display: the 4-inch 800x480 MIPI-DSI panel is scanned out from LTDC layer 0.
 * The BSP default is ARGB8888 with an RGB888 DSI stream and panel; this port
 * switches all three to RGB565 so the portable renderer writes directly into
 * the fitted view plus black border.  Two frame buffers in SDRAM are swapped
 * during vertical blanking so the display never shows a partly drawn frame. */
#include "stm32f769i_discovery.h"
#include "stm32f769i_discovery_lcd.h"
#include "stm32f769i_discovery_qspi.h"
#include "stm32f769i_discovery_sdram.h"
#include "stm32f769i_discovery_ts.h"

/* Second frame buffer, 1 MB past the first one used by the BSP. */
#define DECEPTUS_STM32_BACK_BUFFER (LCD_FB_START_ADDRESS + 0x00100000U)
/* Longest wait for one vertical blanking period before the swap is forced. */
#define DECEPTUS_STM32_RELOAD_TIMEOUT_MS 100U

extern LTDC_HandleTypeDef hltdc_discovery;
extern DSI_HandleTypeDef hdsi_discovery;

static DeceptusU16 display_width;
static DeceptusU16 display_height;
static DeceptusU16* front_buffer;
static DeceptusU16* back_buffer;
static DeceptusU8 first_present;
static DeceptusU8 touch_ready;
static volatile DeceptusU8 reload_done;

/* Set by the LTDC interrupt handler when the shadow registers have reloaded. */
void HAL_LTDC_ReloadEventCallback(LTDC_HandleTypeDef* hltdc)
{
   (void)hltdc;
   reload_done = 1;
}

static void boardInit(void)
{
   if (BSP_SDRAM_Init() != SDRAM_OK)
   {
      for (;;)
      {
      }
   }
   if (BSP_QSPI_Init() != QSPI_OK)
   {
      for (;;)
      {
      }
   }
   if (BSP_QSPI_EnableMemoryMappedMode() != QSPI_OK)
   {
      for (;;)
      {
      }
   }
   if (BSP_LCD_Init() != LCD_OK)
   {
      for (;;)
      {
      }
   }
   display_width = (DeceptusU16)BSP_LCD_GetXSize();
   display_height = (DeceptusU16)BSP_LCD_GetYSize();
   BSP_LCD_LayerDefaultInit(0, LCD_FB_START_ADDRESS);
   HAL_LTDC_SetPixelFormat(&hltdc_discovery, LTDC_PIXEL_FORMAT_RGB565, 0);
   /* the BSP configures the DSI video stream and the panel for RGB888; switch
    * both to RGB565 so they match the RGB565 LTDC layer. */
   HAL_DSI_Stop(&hdsi_discovery);
   DSI->LCOLCR &= ~DSI_LCOLCR_COLC;
   DSI->WCFGR &= ~DSI_WCFGR_COLMUX;
   HAL_DSI_Start(&hdsi_discovery);
   if (NT35510_ReadID() == NT35510_ID)
   {
      NT35510_Init(NT35510_FORMAT_RBG565, NT35510_ORIENTATION_LANDSCAPE);
   }
   else
   {
      OTM8009A_Init(OTM8009A_FORMAT_RBG565, OTM8009A_ORIENTATION_LANDSCAPE);
   }
   BSP_LCD_SelectLayer(0);
   BSP_LCD_SetLayerVisible(0, ENABLE);
   BSP_LCD_DisplayOn();
   BSP_PB_Init(BUTTON_USER, BUTTON_MODE_GPIO);
   touch_ready = (BSP_TS_Init(display_width, display_height) == TS_OK) ? 1U : 0U;
   __HAL_LTDC_CLEAR_FLAG(&hltdc_discovery, LTDC_FLAG_RR);
   front_buffer = (DeceptusU16*)LCD_FB_START_ADDRESS;
   back_buffer = (DeceptusU16*)DECEPTUS_STM32_BACK_BUFFER;
   first_present = 1;
}

static DeceptusU16 boardWidth(void)
{
   return display_width;
}

static DeceptusU16 boardHeight(void)
{
   return display_height;
}

static DeceptusU16* boardFramebuffer(void)
{
   return back_buffer;
}

/* Show the frame just drawn in the back buffer.  The BSP starts with the front
 * buffer on screen, so the first swap is immediate.  Later swaps wait for the
 * next vertical blanking.  The reload flag only fires while the reload
 * interrupt is enabled, so the swap uses HAL_LTDC_Reload (it enables the
 * interrupt before it requests the reload) and the interrupt callback above.
 * If the display stops, the swap falls back to an immediate reload so the game
 * loop never blocks. */
static void boardPresent(void)
{
   DeceptusU16* swap;
   DeceptusU32 start;

   if (first_present)
   {
      HAL_LTDC_SetAddress(&hltdc_discovery, (uint32_t)back_buffer, 0);
      first_present = 0;
   }
   else
   {
      reload_done = 0;
      HAL_LTDC_SetAddress_NoReload(&hltdc_discovery, (uint32_t)back_buffer, 0);
      __HAL_LTDC_CLEAR_FLAG(&hltdc_discovery, LTDC_FLAG_RR);
      if (HAL_LTDC_Reload(&hltdc_discovery, LTDC_RELOAD_VERTICAL_BLANKING) != HAL_OK)
      {
         __HAL_LTDC_RELOAD_IMMEDIATE_CONFIG(&hltdc_discovery);
      }
      else
      {
         start = HAL_GetTick();
         while (reload_done == 0)
         {
            if ((HAL_GetTick() - start) > DECEPTUS_STM32_RELOAD_TIMEOUT_MS)
            {
               __HAL_LTDC_DISABLE_IT(&hltdc_discovery, LTDC_IT_RR);
               __HAL_LTDC_CLEAR_FLAG(&hltdc_discovery, LTDC_FLAG_RR);
               __HAL_LTDC_RELOAD_IMMEDIATE_CONFIG(&hltdc_discovery);
               break;
            }
         }
      }
   }
   swap = front_buffer;
   front_buffer = back_buffer;
   back_buffer = swap;
}

/* Touch layout, in panel coordinates (invisible zones over the 800x480 panel):
 *   left third:  top    UP (left half) / DOWN (right half)
 *                bottom LEFT (left half) / RIGHT (right half)
 *   middle:      top 30% -> RESTART (inventory)
 *   right third: top    PAUSE (left half) / JUMP+BACK (right half)
 *                bottom ATTACK (left half) / JUMP+ACCEPT (right half)
 * The user button is JUMP+ACCEPT so one hardware button starts the game and
 * jumps. */
static DeceptusU16 touchButtons(DeceptusU16 x, DeceptusU16 y)
{
   DeceptusU16 width;
   DeceptusU16 height;

   width = display_width;
   height = display_height;
   if (x < width * 3 / 10)
   {
      if (y < height / 2)
      {
         return (x < width * 3 / 20) ? DECEPTUS_UP : DECEPTUS_DOWN;
      }
      return (x < width * 3 / 20) ? DECEPTUS_LEFT : DECEPTUS_RIGHT;
   }
   if (x >= width * 7 / 10)
   {
      if (y < height / 2)
      {
         return (x < width * 17 / 20) ? DECEPTUS_PAUSE : (DECEPTUS_JUMP | DECEPTUS_BACK);
      }
      return (x < width * 17 / 20) ? DECEPTUS_ATTACK : (DECEPTUS_JUMP | DECEPTUS_ACCEPT);
   }
   if (y < height * 3 / 10)
   {
      return DECEPTUS_RESTART;
   }
   return 0;
}

static DeceptusU16 boardButtons(void)
{
   DeceptusU16 buttons;
   TS_StateTypeDef touch;
   DeceptusU8 index;

   buttons = 0;
   if (BSP_PB_GetState(BUTTON_USER) != GPIO_PIN_RESET)
   {
      buttons |= DECEPTUS_JUMP | DECEPTUS_ACCEPT;
   }
   touch.touchDetected = 0;
   if (touch_ready != 0U && BSP_TS_GetState(&touch) == TS_OK)
   {
      for (index = 0; index < touch.touchDetected && index < TS_MAX_NB_TOUCH; ++index)
      {
         buttons |= touchButtons(touch.touchX[index], touch.touchY[index]);
      }
   }
   return buttons;
}

static DeceptusU32 boardMilliseconds(void)
{
   return HAL_GetTick();
}

const DeceptusStm32Board deceptusStm32BoardStm32f769iDisco =
   {"STM32F769I-DISCO", boardInit, boardWidth, boardHeight, boardFramebuffer, boardButtons, boardMilliseconds, boardPresent};
