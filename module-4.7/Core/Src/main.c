/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file           : main.c
  * @brief          : Main program body
  ******************************************************************************
  * @attention
  *
  * Copyright (c) 2026 STMicroelectronics.
  * All rights reserved.
  *
  * This software is licensed under terms that can be found in the LICENSE file
  * in the root directory of this software component.
  * If no LICENSE file comes with this software, it is provided AS-IS.
  *
  ******************************************************************************
  */
/* USER CODE END Header */
/* Includes ------------------------------------------------------------------*/
#include "main.h"

/* Private includes ----------------------------------------------------------*/
/* USER CODE BEGIN Includes */

/* USER CODE END Includes */

/* Private typedef -----------------------------------------------------------*/
/* USER CODE BEGIN PTD */

/* USER CODE END PTD */

/* Private define ------------------------------------------------------------*/
/* USER CODE BEGIN PD */
/* Current CubeMX clock tree: HSI = HCLK = PCLK1 = TIM2 clock = 16 MHz. */
#define BLINK_TIM2_CLOCK_HZ       16000000U
#define BLINK_TIMER_TICK_HZ       1000000U
#define BLINK_INITIAL_HALF_MS    500U
#define BLINK_HALF_STEP_MS       100U
#define BLINK_HALF_PERIOD_COUNT  10U
#define BUTTON_DEBOUNCE_US       30000U
/* USER CODE END PD */

/* Private macro -------------------------------------------------------------*/
/* USER CODE BEGIN PM */

/* USER CODE END PM */

/* Private variables ---------------------------------------------------------*/

/* USER CODE BEGIN PV */
/* A full blink period is twice half_period_ms (equal ON and OFF time). */
static uint32_t half_period_ms;
static uint32_t pending_half_period_ms;
static uint32_t led_changed_at_us;
static uint32_t button_changed_at_us;
static uint32_t random_state;
static uint8_t led_is_on;
static uint8_t button_raw_pressed;
static uint8_t button_stable_pressed;
/* USER CODE END PV */

/* Private function prototypes -----------------------------------------------*/
void SystemClock_Config(void);
static void MX_GPIO_Init(void);
/* USER CODE BEGIN PFP */
static void Blink_Init(void);
static void Blink_Process(void);
/* USER CODE END PFP */

/* Private user code ---------------------------------------------------------*/
/* USER CODE BEGIN 0 */

/* USER CODE END 0 */

/**
  * @brief  The application entry point.
  * @retval int
  */
int main(void)
{

  /* USER CODE BEGIN 1 */

  /* USER CODE END 1 */

  /* MCU Configuration--------------------------------------------------------*/

  /* Reset of all peripherals, Initializes the Flash interface and the Systick. */
  HAL_Init();

  /* USER CODE BEGIN Init */

  /* USER CODE END Init */

  /* Configure the system clock */
  SystemClock_Config();

  /* USER CODE BEGIN SysInit */

  /* USER CODE END SysInit */

  /* Initialize all configured peripherals */
  MX_GPIO_Init();
  /* USER CODE BEGIN 2 */
  Blink_Init();
  /* USER CODE END 2 */

  /* Infinite loop */
  /* USER CODE BEGIN WHILE */
  while (1)
  {
    /* USER CODE END WHILE */

    /* USER CODE BEGIN 3 */
    Blink_Process();
  }
  /* USER CODE END 3 */
}

/**
  * @brief System Clock Configuration
  * @retval None
  */
void SystemClock_Config(void)
{
  RCC_OscInitTypeDef RCC_OscInitStruct = {0};
  RCC_ClkInitTypeDef RCC_ClkInitStruct = {0};

  /** Configure the main internal regulator output voltage
  */
  __HAL_RCC_PWR_CLK_ENABLE();
  __HAL_PWR_VOLTAGESCALING_CONFIG(PWR_REGULATOR_VOLTAGE_SCALE2);

  /** Initializes the RCC Oscillators according to the specified parameters
  * in the RCC_OscInitTypeDef structure.
  */
  RCC_OscInitStruct.OscillatorType = RCC_OSCILLATORTYPE_HSI;
  RCC_OscInitStruct.HSIState = RCC_HSI_ON;
  RCC_OscInitStruct.HSICalibrationValue = RCC_HSICALIBRATION_DEFAULT;
  RCC_OscInitStruct.PLL.PLLState = RCC_PLL_NONE;
  if (HAL_RCC_OscConfig(&RCC_OscInitStruct) != HAL_OK)
  {
    Error_Handler();
  }

  /** Initializes the CPU, AHB and APB buses clocks
  */
  RCC_ClkInitStruct.ClockType = RCC_CLOCKTYPE_HCLK|RCC_CLOCKTYPE_SYSCLK
                              |RCC_CLOCKTYPE_PCLK1|RCC_CLOCKTYPE_PCLK2;
  RCC_ClkInitStruct.SYSCLKSource = RCC_SYSCLKSOURCE_HSI;
  RCC_ClkInitStruct.AHBCLKDivider = RCC_SYSCLK_DIV1;
  RCC_ClkInitStruct.APB1CLKDivider = RCC_HCLK_DIV1;
  RCC_ClkInitStruct.APB2CLKDivider = RCC_HCLK_DIV1;

  if (HAL_RCC_ClockConfig(&RCC_ClkInitStruct, FLASH_LATENCY_0) != HAL_OK)
  {
    Error_Handler();
  }
}

/**
  * @brief GPIO Initialization Function
  * @param None
  * @retval None
  */
static void MX_GPIO_Init(void)
{
  GPIO_InitTypeDef GPIO_InitStruct = {0};
  /* USER CODE BEGIN MX_GPIO_Init_1 */

  /* USER CODE END MX_GPIO_Init_1 */

  /* GPIO Ports Clock Enable */
  __HAL_RCC_GPIOC_CLK_ENABLE();
  __HAL_RCC_GPIOA_CLK_ENABLE();

  /*Configure GPIO pin Output Level */
  HAL_GPIO_WritePin(LED_GPIO_Port, LED_Pin, GPIO_PIN_SET);

  /*Configure GPIO pin : LED_Pin */
  GPIO_InitStruct.Pin = LED_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_OUTPUT_PP;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_Init(LED_GPIO_Port, &GPIO_InitStruct);

  /*Configure GPIO pin : BUTTON_Pin */
  GPIO_InitStruct.Pin = BUTTON_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_INPUT;
  GPIO_InitStruct.Pull = GPIO_PULLUP;
  HAL_GPIO_Init(BUTTON_GPIO_Port, &GPIO_InitStruct);

  /* USER CODE BEGIN MX_GPIO_Init_2 */

  /* USER CODE END MX_GPIO_Init_2 */
}

/* USER CODE BEGIN 4 */
/**
  * @brief Start a free-running 32-bit microsecond counter without HAL timers.
  * GPIO configuration is supplied by CubeMX: PC13 output, PA0 input pull-up.
  */
static void Blink_Init(void)
{
  /* Keep the timer divider consistent with this project's 16 MHz clock tree. */
  if ((SystemCoreClock != BLINK_TIM2_CLOCK_HZ)
      || ((RCC->CFGR & RCC_CFGR_PPRE1) != 0U))
  {
    Error_Handler();
  }

  RCC->APB1ENR |= RCC_APB1ENR_TIM2EN;
  (void)RCC->APB1ENR; /* Read back after enabling the peripheral clock. */
  RCC->APB1RSTR |= RCC_APB1RSTR_TIM2RST;
  RCC->APB1RSTR &= ~RCC_APB1RSTR_TIM2RST;

  TIM2->CR1 = 0U;
  TIM2->PSC = (BLINK_TIM2_CLOCK_HZ / BLINK_TIMER_TICK_HZ) - 1U;
  TIM2->ARR = 0xFFFFFFFFU;
  TIM2->EGR = TIM_EGR_UG; /* Load the buffered prescaler before starting. */
  TIM2->SR = 0U;
  TIM2->CNT = 0U;

  /* Pause TIM2 while stopped at a breakpoint in the debugger. */
  DBGMCU->APB1FZ |= DBGMCU_APB1_FZ_DBG_TIM2_STOP;

  half_period_ms = BLINK_INITIAL_HALF_MS;
  pending_half_period_ms = BLINK_INITIAL_HALF_MS;
  random_state = 0xA5A55A5AU;
  button_raw_pressed = ((GPIOA->IDR & BUTTON_Pin) == 0U);
  button_stable_pressed = button_raw_pressed;
  button_changed_at_us = 0U;
  led_changed_at_us = 0U;
  led_is_on = 1U;

  /* PC13 LED is active-low: BSRR's upper half clears the output bit. */
  GPIOC->BSRR = (uint32_t)LED_Pin << 16U;
  TIM2->CR1 = TIM_CR1_CEN;
}

/**
  * @brief Poll the button and LED independently, without blocking delays.
  */
static void Blink_Process(void)
{
  const uint32_t now_us = TIM2->CNT;
  const uint8_t pressed = ((GPIOA->IDR & BUTTON_Pin) == 0U);

  if (pressed != button_raw_pressed)
  {
    button_raw_pressed = pressed;
    button_changed_at_us = now_us;
  }

  /* Accept a transition only after the input stays unchanged for 30 ms. */
  if ((pressed != button_stable_pressed)
      && ((uint32_t)(now_us - button_changed_at_us) >= BUTTON_DEBOUNCE_US))
  {
    button_stable_pressed = pressed;
    if (pressed != 0U)
    {
      /* Human press timing adds variation to a simple pseudorandom generator. */
      random_state ^= now_us;
      random_state = random_state * 1664525U + 1013904223U;

      /* Choose a different half-period: 100, 200, ... 1000 ms. */
      const uint32_t current_index =
          (pending_half_period_ms / BLINK_HALF_STEP_MS) - 1U;
      const uint32_t offset =
          1U + ((random_state >> 16U) % (BLINK_HALF_PERIOD_COUNT - 1U));
      pending_half_period_ms =
          (((current_index + offset) % BLINK_HALF_PERIOD_COUNT) + 1U)
          * BLINK_HALF_STEP_MS;
    }
  }

  /* Unsigned subtraction handles the 32-bit TIM2 counter wrapping around. */
  if ((uint32_t)(now_us - led_changed_at_us) >= half_period_ms * 1000U)
  {
    led_changed_at_us = now_us;
    if (led_is_on != 0U)
    {
      GPIOC->BSRR = LED_Pin; /* PC13 high: LED OFF. */
      led_is_on = 0U;
    }
    else
    {
      /* Apply a requested change at the start of the next complete cycle. */
      half_period_ms = pending_half_period_ms;
      GPIOC->BSRR = (uint32_t)LED_Pin << 16U; /* PC13 low: LED ON. */
      led_is_on = 1U;
    }
  }
}
/* USER CODE END 4 */

/**
  * @brief  This function is executed in case of error occurrence.
  * @retval None
  */
void Error_Handler(void)
{
  /* USER CODE BEGIN Error_Handler_Debug */
  /* User can add his own implementation to report the HAL error return state */
  __disable_irq();
  while (1)
  {
  }
  /* USER CODE END Error_Handler_Debug */
}
#ifdef USE_FULL_ASSERT
/**
  * @brief  Reports the name of the source file and the source line number
  *         where the assert_param error has occurred.
  * @param  file: pointer to the source file name
  * @param  line: assert_param error line source number
  * @retval None
  */
void assert_failed(uint8_t *file, uint32_t line)
{
  /* USER CODE BEGIN 6 */
  /* User can add his own implementation to report the file name and line number,
     ex: printf("Wrong parameters value: file %s on line %d\r\n", file, line) */
  /* USER CODE END 6 */
}
#endif /* USE_FULL_ASSERT */
