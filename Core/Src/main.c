/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file           : main.c
  * @brief          : Main program body
  ******************************************************************************
  * @attention
  *
  * Copyright (c) 2025 STMicroelectronics.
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
#include <stdbool.h>
/* USER CODE END Includes */

/* Private typedef -----------------------------------------------------------*/
/* USER CODE BEGIN PTD */

typedef enum
{
  STATE_STANDBY = 0,   /* sphere at top, all LEDs off, waiting for trigger     */
  STATE_DOWN,          /* LEDs on, sphere travelling down                      */
  STATE_BLINK,         /* sphere at bottom, LEDs blinking for 15 s             */
  STATE_UP,            /* LEDs on, sphere travelling up                        */
  STATE_FAULT          /* a move took too long: motor off, LEDs flash fast     */
} TowerState;

typedef enum
{
  MOTOR_STOP = 0,
  MOTOR_UP,
  MOTOR_DOWN
} MotorDir;

/* USER CODE END PTD */

/* Private define ------------------------------------------------------------*/
/* USER CODE BEGIN PD */

/* ---------------- Pin map ---------------------------------------------------
 * H-bridge:
 *   UP   : PA2 fully on + PA1 PWM (TIM2_CH2)
 *   DOWN : PA3 fully on + PA0 PWM (TIM2_CH1)
 * If the sphere moves the wrong way, swap the UP/DOWN pin pairs below.
 */
#define UP_FULL_PORT        GPIOA
#define UP_FULL_PIN         GPIO_PIN_2
#define UP_PWM_CCR          (TIM2->CCR2)      /* PA1 */

#define DOWN_FULL_PORT      GPIOA
#define DOWN_FULL_PIN       GPIO_PIN_3
#define DOWN_PWM_CCR        (TIM2->CCR1)      /* PA0 */

#define LED_PORT            GPIOA
#define LED_SPHERE_PIN      GPIO_PIN_10
#define LED_SIGN_PIN        GPIO_PIN_11

#define SW_PORT             GPIOB
#define SW_TOP_PIN          GPIO_PIN_4        /* active low, internal pull-up */
#define SW_BOTTOM_PIN       GPIO_PIN_5        /* active low, internal pull-up */
#define SW_TRIGGER_PIN      GPIO_PIN_3        /* EXTI3, falling edge          */

#define DEBUG_LED_PORT      GPIOA
#define DEBUG_LED_PIN       GPIO_PIN_9        /* toggles on every accepted trigger */

/* ---------------- Tuning ---------------------------------------------------- */
#define PWM_PERIOD          7199u             /* TIM2 ARR: 72 MHz / 7200 = 10 kHz */
#define MOTOR_DUTY_UP       PWM_PERIOD        /* 0..PWM_PERIOD (PWM_PERIOD = 100%) */
#define MOTOR_DUTY_DOWN     PWM_PERIOD        /* lower these to slow the sphere    */

#define MOTOR_DEADTIME_MS   50u      /* all switches off before reversing        */
#define MOTOR_TIMEOUT_MS    20000u   /* max time for one trip; set to ~1.5x the
                                        measured travel time of your tower       */

#define SW_DEBOUNCE_MS      20u      /* limit switch must be stable this long    */
#define TRIGGER_LOCKOUT_MS  200u     /* ignore trigger edges closer than this    */

#define BLINK_DURATION_MS   15000u   /* blink phase at the bottom                */
#define BLINK_TOGGLE_MS     500u     /* 500 ms on / 500 ms off = 1 s blink cycle */
#define FAULT_TOGGLE_MS     100u     /* fast flash in fault state                */

/* USER CODE END PD */

/* Private macro -------------------------------------------------------------*/
/* USER CODE BEGIN PM */

/* USER CODE END PM */

/* Private variables ---------------------------------------------------------*/
TIM_HandleTypeDef htim1;
TIM_HandleTypeDef htim2;

UART_HandleTypeDef huart1;

/* USER CODE BEGIN PV */

/* Shared with interrupts -> volatile */
static volatile bool sw_top_pressed    = false;  /* debounced, updated every 1 ms */
static volatile bool sw_bottom_pressed = false;  /* debounced, updated every 1 ms */
static volatile bool trigger_request   = false;  /* set by EXTI3, cleared by main */

/* Main loop only */
static TowerState state = STATE_STANDBY;
static MotorDir   motor_dir = MOTOR_STOP;
static uint32_t   state_start_ms;   /* when the current state was entered */
static uint32_t   last_toggle_ms;   /* last LED toggle in blink / fault   */

/* USER CODE END PV */

/* Private function prototypes -----------------------------------------------*/
void SystemClock_Config(void);
static void MX_GPIO_Init(void);
static void MX_TIM2_Init(void);
static void MX_USART1_UART_Init(void);
static void MX_TIM1_Init(void);
/* USER CODE BEGIN PFP */
static void Motor_Stop(void);
static void Motor_Set(MotorDir dir);
static void LEDs_Set(bool on);
static void LEDs_Toggle(void);
static void Enter_State(TowerState new_state);
static void Debounce_Switches_1ms(void);
/* USER CODE END PFP */

/* Private user code ---------------------------------------------------------*/
/* USER CODE BEGIN 0 */

/* TIM1 update interrupt: every 1 ms */
void HAL_TIM_PeriodElapsedCallback(TIM_HandleTypeDef *htim)
{
  if (htim->Instance == TIM1)
  {
    Debounce_Switches_1ms();
  }
}

/* Trigger button on PB3 (falling edge) */
void HAL_GPIO_EXTI_Callback(uint16_t GPIO_Pin)
{
  static uint32_t last_edge_ms = 0;

  if (GPIO_Pin == SW_TRIGGER_PIN)
  {
    uint32_t now = HAL_GetTick();

    /* Only the first edge of a press counts; bounces restart the lockout */
    if ((now - last_edge_ms) > TRIGGER_LOCKOUT_MS)
    {
      trigger_request = true;     /* main loop decides whether to act on it */
      HAL_GPIO_TogglePin(DEBUG_LED_PORT, DEBUG_LED_PIN);
    }
    last_edge_ms = now;
  }
}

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
  MX_TIM2_Init();
  MX_USART1_UART_Init();
  MX_TIM1_Init();
  /* USER CODE BEGIN 2 */

  /* Motor off before the PWM outputs are enabled */
  Motor_Stop();
  HAL_TIM_PWM_Start(&htim2, TIM_CHANNEL_1);
  HAL_TIM_PWM_Start(&htim2, TIM_CHANNEL_2);

  /* Seed the debounced switch states with the current readings,
     then let the 1 ms TIM1 interrupt keep them up to date */
  sw_top_pressed    = (HAL_GPIO_ReadPin(SW_PORT, SW_TOP_PIN)    == GPIO_PIN_RESET);
  sw_bottom_pressed = (HAL_GPIO_ReadPin(SW_PORT, SW_BOTTOM_PIN) == GPIO_PIN_RESET);
  HAL_TIM_Base_Start_IT(&htim1);

  /* Ignore anything the trigger did during power-up */
  trigger_request = false;

  /* Power-up: if the sphere isn't at the top, bring it home (lights on) */
  Enter_State(sw_top_pressed ? STATE_STANDBY : STATE_UP);

  /* USER CODE END 2 */

  /* Infinite loop */
  /* USER CODE BEGIN WHILE */
  while (1)
  {
    uint32_t now = HAL_GetTick();

    /* Take (and clear) any trigger press. Presses that arrive while a
       cycle is running are simply dropped. */
    __disable_irq();
    bool trigger = trigger_request;
    trigger_request = false;
    __enable_irq();

    switch (state)
    {
      case STATE_STANDBY:
        if (!sw_top_pressed)
        {
          /* Sphere has slipped off the top switch: bring it back */
          Enter_State(STATE_UP);
        }
        else if (trigger)
        {
          Enter_State(STATE_DOWN);
        }
        break;

      case STATE_DOWN:
        if (sw_bottom_pressed)
        {
          Enter_State(STATE_BLINK);
        }
        else if ((now - state_start_ms) > MOTOR_TIMEOUT_MS)
        {
          Enter_State(STATE_FAULT);   /* bottom switch never closed */
        }
        break;

      case STATE_BLINK:
        if ((now - state_start_ms) >= BLINK_DURATION_MS)
        {
          Enter_State(STATE_UP);
        }
        else if ((now - last_toggle_ms) >= BLINK_TOGGLE_MS)
        {
          last_toggle_ms += BLINK_TOGGLE_MS;
          LEDs_Toggle();
        }
        break;

      case STATE_UP:
        if (sw_top_pressed)
        {
          Enter_State(STATE_STANDBY);
        }
        else if ((now - state_start_ms) > MOTOR_TIMEOUT_MS)
        {
          Enter_State(STATE_FAULT);   /* top switch never closed */
        }
        break;

      case STATE_FAULT:
      default:
        /* Motor stays off. Flash the LEDs fast so the fault is visible.
           Pressing the trigger tries to bring the sphere home again. */
        if (trigger)
        {
          Enter_State(STATE_UP);
        }
        else if ((now - last_toggle_ms) >= FAULT_TOGGLE_MS)
        {
          last_toggle_ms += FAULT_TOGGLE_MS;
          LEDs_Toggle();
        }
        break;
    }

    /* USER CODE END WHILE */

    /* USER CODE BEGIN 3 */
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

  /** Initializes the RCC Oscillators according to the specified parameters
  * in the RCC_OscInitTypeDef structure.
  */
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

  /** Initializes the CPU, AHB and APB buses clocks
  */
  RCC_ClkInitStruct.ClockType = RCC_CLOCKTYPE_HCLK|RCC_CLOCKTYPE_SYSCLK
                              |RCC_CLOCKTYPE_PCLK1|RCC_CLOCKTYPE_PCLK2;
  RCC_ClkInitStruct.SYSCLKSource = RCC_SYSCLKSOURCE_PLLCLK;
  RCC_ClkInitStruct.AHBCLKDivider = RCC_SYSCLK_DIV1;
  RCC_ClkInitStruct.APB1CLKDivider = RCC_HCLK_DIV2;
  RCC_ClkInitStruct.APB2CLKDivider = RCC_HCLK_DIV1;

  if (HAL_RCC_ClockConfig(&RCC_ClkInitStruct, FLASH_LATENCY_2) != HAL_OK)
  {
    Error_Handler();
  }
}

/**
  * @brief TIM1 Initialization Function
  * @param None
  * @retval None
  */
static void MX_TIM1_Init(void)
{

  /* USER CODE BEGIN TIM1_Init 0 */

  /* USER CODE END TIM1_Init 0 */

  TIM_ClockConfigTypeDef sClockSourceConfig = {0};
  TIM_MasterConfigTypeDef sMasterConfig = {0};

  /* USER CODE BEGIN TIM1_Init 1 */

  /* USER CODE END TIM1_Init 1 */
  htim1.Instance = TIM1;
  htim1.Init.Prescaler = 71;
  htim1.Init.CounterMode = TIM_COUNTERMODE_UP;
  htim1.Init.Period = 999;
  htim1.Init.ClockDivision = TIM_CLOCKDIVISION_DIV1;
  htim1.Init.RepetitionCounter = 0;
  htim1.Init.AutoReloadPreload = TIM_AUTORELOAD_PRELOAD_ENABLE;
  if (HAL_TIM_Base_Init(&htim1) != HAL_OK)
  {
    Error_Handler();
  }
  sClockSourceConfig.ClockSource = TIM_CLOCKSOURCE_INTERNAL;
  if (HAL_TIM_ConfigClockSource(&htim1, &sClockSourceConfig) != HAL_OK)
  {
    Error_Handler();
  }
  sMasterConfig.MasterOutputTrigger = TIM_TRGO_RESET;
  sMasterConfig.MasterSlaveMode = TIM_MASTERSLAVEMODE_DISABLE;
  if (HAL_TIMEx_MasterConfigSynchronization(&htim1, &sMasterConfig) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN TIM1_Init 2 */

  /* USER CODE END TIM1_Init 2 */

}

/**
  * @brief TIM2 Initialization Function
  * @param None
  * @retval None
  */
static void MX_TIM2_Init(void)
{

  /* USER CODE BEGIN TIM2_Init 0 */

  /* USER CODE END TIM2_Init 0 */

  TIM_ClockConfigTypeDef sClockSourceConfig = {0};
  TIM_MasterConfigTypeDef sMasterConfig = {0};
  TIM_OC_InitTypeDef sConfigOC = {0};

  /* USER CODE BEGIN TIM2_Init 1 */

  /* USER CODE END TIM2_Init 1 */
  htim2.Instance = TIM2;
  htim2.Init.Prescaler = 0;
  htim2.Init.CounterMode = TIM_COUNTERMODE_UP;
  htim2.Init.Period = 7199;
  htim2.Init.ClockDivision = TIM_CLOCKDIVISION_DIV1;
  htim2.Init.AutoReloadPreload = TIM_AUTORELOAD_PRELOAD_DISABLE;
  if (HAL_TIM_Base_Init(&htim2) != HAL_OK)
  {
    Error_Handler();
  }
  sClockSourceConfig.ClockSource = TIM_CLOCKSOURCE_INTERNAL;
  if (HAL_TIM_ConfigClockSource(&htim2, &sClockSourceConfig) != HAL_OK)
  {
    Error_Handler();
  }
  if (HAL_TIM_PWM_Init(&htim2) != HAL_OK)
  {
    Error_Handler();
  }
  sMasterConfig.MasterOutputTrigger = TIM_TRGO_RESET;
  sMasterConfig.MasterSlaveMode = TIM_MASTERSLAVEMODE_DISABLE;
  if (HAL_TIMEx_MasterConfigSynchronization(&htim2, &sMasterConfig) != HAL_OK)
  {
    Error_Handler();
  }
  sConfigOC.OCMode = TIM_OCMODE_PWM1;
  sConfigOC.Pulse = 0;
  sConfigOC.OCPolarity = TIM_OCPOLARITY_HIGH;
  sConfigOC.OCFastMode = TIM_OCFAST_DISABLE;
  if (HAL_TIM_PWM_ConfigChannel(&htim2, &sConfigOC, TIM_CHANNEL_1) != HAL_OK)
  {
    Error_Handler();
  }
  if (HAL_TIM_PWM_ConfigChannel(&htim2, &sConfigOC, TIM_CHANNEL_2) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN TIM2_Init 2 */

  /* USER CODE END TIM2_Init 2 */
  HAL_TIM_MspPostInit(&htim2);

}

/**
  * @brief USART1 Initialization Function
  * @param None
  * @retval None
  */
static void MX_USART1_UART_Init(void)
{

  /* USER CODE BEGIN USART1_Init 0 */

  /* USER CODE END USART1_Init 0 */

  /* USER CODE BEGIN USART1_Init 1 */

  /* USER CODE END USART1_Init 1 */
  huart1.Instance = USART1;
  huart1.Init.BaudRate = 9600;
  huart1.Init.WordLength = UART_WORDLENGTH_8B;
  huart1.Init.StopBits = UART_STOPBITS_1;
  huart1.Init.Parity = UART_PARITY_NONE;
  huart1.Init.Mode = UART_MODE_TX_RX;
  huart1.Init.HwFlowCtl = UART_HWCONTROL_NONE;
  huart1.Init.OverSampling = UART_OVERSAMPLING_16;
  if (HAL_UART_Init(&huart1) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN USART1_Init 2 */

  /* USER CODE END USART1_Init 2 */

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
  __HAL_RCC_GPIOD_CLK_ENABLE();
  __HAL_RCC_GPIOA_CLK_ENABLE();
  __HAL_RCC_GPIOB_CLK_ENABLE();

  /*Configure GPIO pin Output Level */
  HAL_GPIO_WritePin(GPIOA, GPIO_PIN_2|GPIO_PIN_3|GPIO_PIN_9|GPIO_PIN_10
                          |GPIO_PIN_11|GPIO_PIN_12, GPIO_PIN_RESET);

  /*Configure GPIO pin Output Level */
  HAL_GPIO_WritePin(GPIOB, GPIO_PIN_13, GPIO_PIN_SET);

  /*Configure GPIO pins : PA2 PA3 PA9 PA10
                           PA11 PA12 */
  GPIO_InitStruct.Pin = GPIO_PIN_2|GPIO_PIN_3|GPIO_PIN_9|GPIO_PIN_10
                          |GPIO_PIN_11|GPIO_PIN_12;
  GPIO_InitStruct.Mode = GPIO_MODE_OUTPUT_PP;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_Init(GPIOA, &GPIO_InitStruct);

  /*Configure GPIO pin : PB12 */
  GPIO_InitStruct.Pin = GPIO_PIN_12;
  GPIO_InitStruct.Mode = GPIO_MODE_INPUT;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  HAL_GPIO_Init(GPIOB, &GPIO_InitStruct);

  /*Configure GPIO pin : PB13 */
  GPIO_InitStruct.Pin = GPIO_PIN_13;
  GPIO_InitStruct.Mode = GPIO_MODE_OUTPUT_PP;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_Init(GPIOB, &GPIO_InitStruct);

  /*Configure GPIO pin : PB3 */
  GPIO_InitStruct.Pin = GPIO_PIN_3;
  GPIO_InitStruct.Mode = GPIO_MODE_IT_FALLING;
  GPIO_InitStruct.Pull = GPIO_PULLUP;
  HAL_GPIO_Init(GPIOB, &GPIO_InitStruct);

  /*Configure GPIO pins : PB4 PB5 */
  GPIO_InitStruct.Pin = GPIO_PIN_4|GPIO_PIN_5;
  GPIO_InitStruct.Mode = GPIO_MODE_INPUT;
  GPIO_InitStruct.Pull = GPIO_PULLUP;
  HAL_GPIO_Init(GPIOB, &GPIO_InitStruct);

  /* EXTI interrupt init*/
  HAL_NVIC_SetPriority(EXTI3_IRQn, 1, 0);
  HAL_NVIC_EnableIRQ(EXTI3_IRQn);

/* USER CODE BEGIN MX_GPIO_Init_2 */
/* USER CODE END MX_GPIO_Init_2 */
}

/* USER CODE BEGIN 4 */

/* ---------------- Motor -----------------------------------------------------*/

static uint32_t motor_stop_ms;   /* when the bridge was last switched off */

/* Switch every H-bridge input off. */
static void Motor_Stop(void)
{
  /* PWM channels first. CCR is preloaded, so force an update event to
     make the new value (0) take effect now, not at the end of the period. */
  UP_PWM_CCR   = 0;
  DOWN_PWM_CCR = 0;
  TIM2->EGR = TIM_EGR_UG;

  HAL_GPIO_WritePin(UP_FULL_PORT,   UP_FULL_PIN,   GPIO_PIN_RESET);
  HAL_GPIO_WritePin(DOWN_FULL_PORT, DOWN_FULL_PIN, GPIO_PIN_RESET);

  motor_dir = MOTOR_STOP;
  motor_stop_ms = HAL_GetTick();
}

/* Drive the motor. Always goes through "all off" plus a dead time, so the
   up-pair and the down-pair can never be on at the same time. */
static void Motor_Set(MotorDir dir)
{
  if (dir == motor_dir)
  {
    return;
  }

  if (motor_dir != MOTOR_STOP)
  {
    Motor_Stop();
  }

  if (dir == MOTOR_STOP)
  {
    return;
  }

  /* Wait out whatever is left of the dead time */
  uint32_t off_for = HAL_GetTick() - motor_stop_ms;
  if (off_for < MOTOR_DEADTIME_MS)
  {
    HAL_Delay(MOTOR_DEADTIME_MS - off_for);
  }

  if (dir == MOTOR_UP)
  {
    HAL_GPIO_WritePin(UP_FULL_PORT, UP_FULL_PIN, GPIO_PIN_SET);
    UP_PWM_CCR = MOTOR_DUTY_UP;
  }
  else
  {
    HAL_GPIO_WritePin(DOWN_FULL_PORT, DOWN_FULL_PIN, GPIO_PIN_SET);
    DOWN_PWM_CCR = MOTOR_DUTY_DOWN;
  }
  motor_dir = dir;
}

/* ---------------- LEDs ------------------------------------------------------*/

static void LEDs_Set(bool on)
{
  HAL_GPIO_WritePin(LED_PORT, LED_SPHERE_PIN | LED_SIGN_PIN,
                    on ? GPIO_PIN_SET : GPIO_PIN_RESET);
}

static void LEDs_Toggle(void)
{
  HAL_GPIO_TogglePin(LED_PORT, LED_SPHERE_PIN | LED_SIGN_PIN);
}

/* ---------------- State machine ---------------------------------------------*/

/* Does everything that happens once when a state starts. */
static void Enter_State(TowerState new_state)
{
  state          = new_state;
  state_start_ms = HAL_GetTick();
  last_toggle_ms = state_start_ms;

  switch (new_state)
  {
    case STATE_STANDBY:
      Motor_Stop();
      LEDs_Set(false);
      break;

    case STATE_DOWN:
      LEDs_Set(true);
      Motor_Set(MOTOR_DOWN);
      break;

    case STATE_BLINK:
      Motor_Stop();
      LEDs_Set(true);          /* blink starts from "on" */
      break;

    case STATE_UP:
      LEDs_Set(true);
      Motor_Set(MOTOR_UP);
      break;

    case STATE_FAULT:
    default:
      Motor_Stop();
      LEDs_Set(true);
      break;
  }

  /* Motor_Set may have waited out the dead time: restart the clock so the
     timeout and blink timing begin when the motor actually starts */
  state_start_ms = HAL_GetTick();
  last_toggle_ms = state_start_ms;
}

/* ---------------- Limit switches --------------------------------------------*/

/* Called from the TIM1 interrupt every 1 ms. A switch's debounced state only
   changes after the raw reading has been different for SW_DEBOUNCE_MS in a row. */
static void Debounce_Switches_1ms(void)
{
  static uint8_t top_count = 0;
  static uint8_t bottom_count = 0;

  bool top_raw    = (HAL_GPIO_ReadPin(SW_PORT, SW_TOP_PIN)    == GPIO_PIN_RESET);
  bool bottom_raw = (HAL_GPIO_ReadPin(SW_PORT, SW_BOTTOM_PIN) == GPIO_PIN_RESET);

  if (top_raw != sw_top_pressed)
  {
    if (++top_count >= SW_DEBOUNCE_MS)
    {
      sw_top_pressed = top_raw;
      top_count = 0;
    }
  }
  else
  {
    top_count = 0;
  }

  if (bottom_raw != sw_bottom_pressed)
  {
    if (++bottom_count >= SW_DEBOUNCE_MS)
    {
      sw_bottom_pressed = bottom_raw;
      bottom_count = 0;
    }
  }
  else
  {
    bottom_count = 0;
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

#ifdef  USE_FULL_ASSERT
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
