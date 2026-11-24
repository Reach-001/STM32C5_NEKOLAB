/**
  ******************************************************************************
  * @file           : mx_gpio_default.h
  * @brief          : Header for mx_gpio_default.c file.
  ******************************************************************************
  * @attention
  *
  * Copyright (c) 2026 STMicroelectronics.
  * All rights reserved.
  *
  * This software is licensed under terms that can be found in the mx_stm32c5xx_hal_drivers_license.md file
  * in the same directory as the generated code.
  * If no mx_stm32c5xx_hal_drivers_license.md file comes with this software, it is provided AS-IS.
  *
  ******************************************************************************
  */

/* Define to prevent recursive inclusion -------------------------------------*/
#ifndef MX_GPIO_DEFAULT_H
#define MX_GPIO_DEFAULT_H

#ifdef __cplusplus
extern "C" {
#endif /* __cplusplus */

/* Includes ------------------------------------------------------------------*/
#include "stm32_hal.h"
#include "mx_def.h"

/* Exported types ------------------------------------------------------------*/
/* Exported constants --------------------------------------------------------*/
/******************************************************************************/
/* Exported defines for gpio_default in HAL layer                             */
/******************************************************************************/

/* Primary aliases for GPIO PA3 pin */
#define TFT_RST_PORT                                    HAL_GPIOA
#define TFT_RST_PIN                                     HAL_GPIO_PIN_3
#define TFT_RST_INIT_STATE                              HAL_GPIO_PIN_RESET
#define TFT_RST_ACTIVE_STATE                            HAL_GPIO_PIN_SET
#define TFT_RST_INACTIVE_STATE                          HAL_GPIO_PIN_RESET

/* Primary aliases for GPIO PA6 pin */
#define TFT_DC_PORT                                     HAL_GPIOA
#define TFT_DC_PIN                                      HAL_GPIO_PIN_6
#define TFT_DC_INIT_STATE                               HAL_GPIO_PIN_RESET
#define TFT_DC_ACTIVE_STATE                             HAL_GPIO_PIN_SET
#define TFT_DC_INACTIVE_STATE                           HAL_GPIO_PIN_RESET

/* Primary aliases for GPIO PA8 pin */
#define B_PORT                                          HAL_GPIOA
#define B_PIN                                           HAL_GPIO_PIN_8

/* Primary aliases for GPIO PA15 pin */
#define MOSFET_PORT                                     HAL_GPIOA
#define MOSFET_PIN                                      HAL_GPIO_PIN_15

/* Primary aliases for GPIO PB0 pin */
#define SPI2_CS2_PORT                                   HAL_GPIOB
#define SPI2_CS2_PIN                                    HAL_GPIO_PIN_0
#define SPI2_CS2_INIT_STATE                             HAL_GPIO_PIN_SET
#define SPI2_CS2_ACTIVE_STATE                           HAL_GPIO_PIN_RESET
#define SPI2_CS2_INACTIVE_STATE                         HAL_GPIO_PIN_SET

/* Primary aliases for GPIO PB1 pin */
#define SPI2_CS_PORT                                    HAL_GPIOB
#define SPI2_CS_PIN                                     HAL_GPIO_PIN_1
#define SPI2_CS_INIT_STATE                              HAL_GPIO_PIN_SET
#define SPI2_CS_ACTIVE_STATE                            HAL_GPIO_PIN_RESET
#define SPI2_CS_INACTIVE_STATE                          HAL_GPIO_PIN_SET

/* Primary aliases for GPIO PB3 pin */
#define BUZZER_PORT                                     HAL_GPIOB
#define BUZZER_PIN                                      HAL_GPIO_PIN_3
#define BUZZER_INIT_STATE                               HAL_GPIO_PIN_RESET
#define BUZZER_ACTIVE_STATE                             HAL_GPIO_PIN_SET
#define BUZZER_INACTIVE_STATE                           HAL_GPIO_PIN_RESET

/* Primary aliases for GPIO PB14 pin */
#define A_PORT                                          HAL_GPIOB
#define A_PIN                                           HAL_GPIO_PIN_14

/* Primary aliases for GPIO PB15 pin */
#define S_PORT                                          HAL_GPIOB
#define S_PIN                                           HAL_GPIO_PIN_15

/* Primary aliases for GPIO PC13 pin */
#define LED_PORT                                        HAL_GPIOC
#define LED_PIN                                         HAL_GPIO_PIN_13
#define LED_INIT_STATE                                  HAL_GPIO_PIN_RESET
#define LED_ACTIVE_STATE                                HAL_GPIO_PIN_SET
#define LED_INACTIVE_STATE                              HAL_GPIO_PIN_RESET

/* Primary aliases for GPIO PC14-OSC32_IN(OSC32_IN) pin */
#define USER_KEY_PORT                                   HAL_GPIOC
#define USER_KEY_PIN                                    HAL_GPIO_PIN_14

/* Primary aliases for GPIO PC15-OSC32_OUT(OSC32_OUT) pin */
#define PWM_PORT                                        HAL_GPIOC
#define PWM_PIN                                         HAL_GPIO_PIN_15
#define PWM_INIT_STATE                                  HAL_GPIO_PIN_RESET
#define PWM_ACTIVE_STATE                                HAL_GPIO_PIN_SET
#define PWM_INACTIVE_STATE                              HAL_GPIO_PIN_RESET

/* Primary aliases for GPIO PE2 pin */
#define LED_RGB_PORT                                    HAL_GPIOE
#define LED_RGB_PIN                                     HAL_GPIO_PIN_2
#define LED_RGB_INIT_STATE                              HAL_GPIO_PIN_RESET
#define LED_RGB_ACTIVE_STATE                            HAL_GPIO_PIN_SET
#define LED_RGB_INACTIVE_STATE                          HAL_GPIO_PIN_RESET

/* Exported macros -----------------------------------------------------------*/
/* Exported variables --------------------------------------------------------*/
/* Exported functions ------------------------------------------------------- */
/******************************************************************************/
/* Exported functions for gpio_default in HAL layer                           */
/******************************************************************************/
/**
  * @brief mx_gpio_default init function
  * This function configures the hardware resources used in this example
  * @retval 0  GPIO group correctly initialized
  * @retval -1 Issue detected during GPIO group initialization
  */
system_status_t mx_gpio_default_init(void);

/**
  * @brief  De-initialize gpio_default instance.
  */
system_status_t mx_gpio_default_deinit(void);

#ifdef __cplusplus
}
#endif /* __cplusplus */

#endif /* MX_GPIO_DEFAULT_H */
