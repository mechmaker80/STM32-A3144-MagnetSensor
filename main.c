/**
  ******************************************************************************
  * @file           : main.c
  * @brief          : STM32F103C8T6 + A3144 Hall switch with native USB CDC
  *
  * Wiring assumed:
  * - A3144 VCC  -> 5V (or the sensor/module's required supply voltage)
  * - A3144 GND  -> GND
  * - A3144 OUT  -> STM32 PA0
  * - 10 kOhm pull-up resistor from A3144 OUT to 3.3V
  * - USB-C connector on the STM32 board -> computer USB port
  *
  * Important note about the pull-up:
  * The A3144 output is open-collector, so it does not drive HIGH by itself.
  * The pull-up sets the HIGH level seen by the STM32 input. That pull-up must
  * go to 3.3V, not 5V, because STM32F103 GPIO pins are 3.3V logic and must
  * not be driven above their allowed input voltage.
  *
  * Hall sensor logic:
  * - No magnet: A3144 releases the line, external pull-up makes PA0 HIGH
  * - Magnet detected: A3144 pulls the line LOW
  * - Therefore:
  *     PA0 = LOW  -> magnet detected
  *     PA0 = HIGH -> magnet removed / not detected
  *
  * Firmware behavior:
  * - PA0 uses EXTI on both edges to catch arrival/removal
  * - Main loop debounces each edge for 30 ms
  * - Messages are sent only when the stable state changes
  * - USB CDC exposes a virtual serial port over the board's native USB port
  ******************************************************************************
  */

#include "stm32f1xx_hal.h"
#include "usbd_core.h"
#include "usbd_cdc.h"
#include "usbd_desc.h"
#include "usbd_cdc_interface.h"
#include <stdio.h>
#include <string.h>

/* Application configuration -------------------------------------------------*/
#define HALL_GPIO_PORT               GPIOA
#define HALL_GPIO_PIN                GPIO_PIN_0
#define HALL_ACTIVE_LEVEL            GPIO_PIN_RESET
#define HALL_DEBOUNCE_MS             30U
#define SEND_REMOVED_MESSAGE         1U
#define SEND_STARTUP_BANNER          1U

/* Board LED configuration.
 * Many STM32F103C8T6 boards use PC13 for the onboard LED and drive it active LOW.
 */
#define STATUS_LED_GPIO_PORT         GPIOC
#define STATUS_LED_GPIO_PIN          GPIO_PIN_13
#define STATUS_LED_ACTIVE_LEVEL      GPIO_PIN_RESET
#define STATUS_LED_IDLE_LEVEL        GPIO_PIN_SET

USBD_HandleTypeDef hUsbDeviceFS;

static volatile uint8_t hall_event_pending = 0U;
static volatile uint32_t hall_event_tick = 0U;
static GPIO_PinState hall_stable_state = GPIO_PIN_SET;
static char pending_usb_message[96];
static uint8_t usb_message_pending = 0U;

void SystemClock_Config(void);
static void MX_GPIO_Init(void);
static void MX_USB_DEVICE_Init(void);
static void USB_Reenumerate(void);
static GPIO_PinState Hall_ReadRawState(void);
static void Hall_ProcessStateChange(void);
static void StatusLed_Set(uint8_t magnet_present);
static void QueueUsbMessage(const char *event_text);
static void USB_ServicePendingMessage(void);
void Error_Handler(void);

int main(void)
{
  HAL_Init();
  SystemClock_Config();
  MX_GPIO_Init();
  USB_Reenumerate();
  MX_USB_DEVICE_Init();

  hall_stable_state = Hall_ReadRawState();
  StatusLed_Set((hall_stable_state == HALL_ACTIVE_LEVEL) ? 1U : 0U);

#if SEND_STARTUP_BANNER
  QueueUsbMessage("Hall sensor ready");
#endif

  while (1)
  {
    Hall_ProcessStateChange();
    USB_ServicePendingMessage();
  }
}

void SystemClock_Config(void)
{
  RCC_OscInitTypeDef RCC_OscInitStruct = {0};
  RCC_ClkInitTypeDef RCC_ClkInitStruct = {0};
  RCC_PeriphCLKInitTypeDef PeriphClkInit = {0};

  RCC_OscInitStruct.OscillatorType = RCC_OSCILLATORTYPE_HSE;
  RCC_OscInitStruct.HSEState = RCC_HSE_ON;
  RCC_OscInitStruct.HSEPredivValue = RCC_HSE_PREDIV_DIV1;
  RCC_OscInitStruct.HSIState = RCC_HSI_ON;
  RCC_OscInitStruct.PLL.PLLState = RCC_PLL_ON;
  RCC_OscInitStruct.PLL.PLLSource = RCC_PLLSOURCE_HSE;
  RCC_OscInitStruct.PLL.PLLMUL = RCC_PLL_MUL9;
  if (HAL_RCC_OscConfig(&RCC_OscInitStruct) != HAL_OK)
  {
    Error_Handler();
  }

  PeriphClkInit.PeriphClockSelection = RCC_PERIPHCLK_USB;
  PeriphClkInit.UsbClockSelection = RCC_USBCLKSOURCE_PLL_DIV1_5;
  if (HAL_RCCEx_PeriphCLKConfig(&PeriphClkInit) != HAL_OK)
  {
    Error_Handler();
  }

  RCC_ClkInitStruct.ClockType = RCC_CLOCKTYPE_HCLK
                              | RCC_CLOCKTYPE_SYSCLK
                              | RCC_CLOCKTYPE_PCLK1
                              | RCC_CLOCKTYPE_PCLK2;
  RCC_ClkInitStruct.SYSCLKSource = RCC_SYSCLKSOURCE_PLLCLK;
  RCC_ClkInitStruct.AHBCLKDivider = RCC_SYSCLK_DIV1;
  RCC_ClkInitStruct.APB1CLKDivider = RCC_HCLK_DIV2;
  RCC_ClkInitStruct.APB2CLKDivider = RCC_HCLK_DIV1;
  if (HAL_RCC_ClockConfig(&RCC_ClkInitStruct, FLASH_LATENCY_2) != HAL_OK)
  {
    Error_Handler();
  }

  __HAL_AFIO_REMAP_SWJ_NOJTAG();
}

static void MX_GPIO_Init(void)
{
  GPIO_InitTypeDef GPIO_InitStruct = {0};

  __HAL_RCC_GPIOA_CLK_ENABLE();
  __HAL_RCC_GPIOC_CLK_ENABLE();
  __HAL_RCC_AFIO_CLK_ENABLE();

  /* Hall input on PA0.
   * The external pull-up keeps the line HIGH normally.
   * The A3144 pulls it LOW when a magnet is detected.
   */
  GPIO_InitStruct.Pin = HALL_GPIO_PIN;
  GPIO_InitStruct.Mode = GPIO_MODE_IT_RISING_FALLING;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  HAL_GPIO_Init(HALL_GPIO_PORT, &GPIO_InitStruct);

  GPIO_InitStruct.Pin = STATUS_LED_GPIO_PIN;
  GPIO_InitStruct.Mode = GPIO_MODE_OUTPUT_PP;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_Init(STATUS_LED_GPIO_PORT, &GPIO_InitStruct);
  HAL_GPIO_WritePin(STATUS_LED_GPIO_PORT, STATUS_LED_GPIO_PIN, STATUS_LED_IDLE_LEVEL);

  HAL_NVIC_SetPriority(EXTI0_IRQn, 2, 0);
  HAL_NVIC_EnableIRQ(EXTI0_IRQn);
}

static void MX_USB_DEVICE_Init(void)
{
  if (USBD_Init(&hUsbDeviceFS, &VCP_Desc, 0U) != USBD_OK)
  {
    Error_Handler();
  }

  if (USBD_RegisterClass(&hUsbDeviceFS, USBD_CDC_CLASS) != USBD_OK)
  {
    Error_Handler();
  }

  if (USBD_CDC_RegisterInterface(&hUsbDeviceFS, &USBD_CDC_fops) != USBD_OK)
  {
    Error_Handler();
  }

  if (USBD_Start(&hUsbDeviceFS) != USBD_OK)
  {
    Error_Handler();
  }
}

static void USB_Reenumerate(void)
{
  GPIO_InitTypeDef GPIO_InitStruct = {0};

  __HAL_RCC_GPIOA_CLK_ENABLE();

  /* Many STM32F103 breakout boards keep the USB D+ pull-up hard-wired.
   * Pulling PA12 low briefly makes the host see a disconnect before the USB
   * device stack starts, which improves re-enumeration after flashing/reset.
   */
  GPIO_InitStruct.Pin = GPIO_PIN_12;
  GPIO_InitStruct.Mode = GPIO_MODE_OUTPUT_PP;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_HIGH;
  HAL_GPIO_Init(GPIOA, &GPIO_InitStruct);

  HAL_GPIO_WritePin(GPIOA, GPIO_PIN_12, GPIO_PIN_RESET);
  HAL_Delay(100U);

  GPIO_InitStruct.Mode = GPIO_MODE_AF_INPUT;
  GPIO_InitStruct.Pull = GPIO_PULLUP;
  HAL_GPIO_Init(GPIOA, &GPIO_InitStruct);
  HAL_Delay(100U);
}

static GPIO_PinState Hall_ReadRawState(void)
{
  return HAL_GPIO_ReadPin(HALL_GPIO_PORT, HALL_GPIO_PIN);
}

static void StatusLed_Set(uint8_t magnet_present)
{
  HAL_GPIO_WritePin(STATUS_LED_GPIO_PORT,
                    STATUS_LED_GPIO_PIN,
                    magnet_present ? STATUS_LED_ACTIVE_LEVEL : STATUS_LED_IDLE_LEVEL);
}

static void QueueUsbMessage(const char *event_text)
{
  uint32_t timestamp_ms = HAL_GetTick();
  unsigned long seconds = (unsigned long)(timestamp_ms / 1000U);
  unsigned long milliseconds = (unsigned long)(timestamp_ms % 1000U);

  (void)snprintf(pending_usb_message,
                 sizeof(pending_usb_message),
                 "[%lu.%03lu] %s\r\n",
                 seconds,
                 milliseconds,
                 event_text);
  usb_message_pending = 1U;
}

static void Hall_ProcessStateChange(void)
{
  GPIO_PinState current_state;

  if (hall_event_pending == 0U)
  {
    return;
  }

  if ((HAL_GetTick() - hall_event_tick) < HALL_DEBOUNCE_MS)
  {
    return;
  }

  current_state = Hall_ReadRawState();

  if (current_state == hall_stable_state)
  {
    hall_event_pending = 0U;
    return;
  }

  hall_stable_state = current_state;
  hall_event_pending = 0U;
  StatusLed_Set((hall_stable_state == HALL_ACTIVE_LEVEL) ? 1U : 0U);

  if (hall_stable_state == HALL_ACTIVE_LEVEL)
  {
    QueueUsbMessage("Magnet detected");
  }
#if SEND_REMOVED_MESSAGE
  else
  {
    QueueUsbMessage("Magnet removed");
  }
#endif
}

static void USB_ServicePendingMessage(void)
{
  if (usb_message_pending == 0U)
  {
    return;
  }

  if (CDC_Transmit_FS((uint8_t *)pending_usb_message,
                      (uint16_t)strlen(pending_usb_message)) == USBD_OK)
  {
    usb_message_pending = 0U;
  }
}

void HAL_MspInit(void)
{
  __HAL_RCC_AFIO_CLK_ENABLE();
  __HAL_RCC_PWR_CLK_ENABLE();
  HAL_NVIC_SetPriorityGrouping(NVIC_PRIORITYGROUP_4);
}

void HAL_GPIO_EXTI_Callback(uint16_t GPIO_Pin)
{
  if (GPIO_Pin == HALL_GPIO_PIN)
  {
    hall_event_tick = HAL_GetTick();
    hall_event_pending = 1U;
  }
}

void Error_Handler(void)
{
  __disable_irq();
  while (1)
  {
  }
}

#ifdef USE_FULL_ASSERT
void assert_failed(uint8_t *file, uint32_t line)
{
  (void)file;
  (void)line;
}
#endif
