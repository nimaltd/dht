/**
 * @file        main.h
 * @brief       Host stub standing in for the CubeMX generated main.h and the HAL.
 *
 * @author      Nima Askari (NimaLTD)
 * @website     https://nimaltd.com
 * @email       nima.askari@gmail.com
 * @github      https://www.github.com/nimaltd
 *
 * @copyright   (c) 2026 Nima Askari (NimaLTD)
 *              SPDX-License-Identifier: Apache-2.0
 *              See LICENSE.md in the project root for the full license text.
 *
 * @note        This file exists only so the library can be compiled and tested
 *              on a PC. It is not part of the shipped library, and it is never
 *              on the include path of a real STM32 build.
 */

#ifndef MAIN_H
#define MAIN_H

/*
 * ****************************************************************************************************
 * Includes
 * ****************************************************************************************************
*/

#include <stdint.h>

/*
 * ****************************************************************************************************
 * Macros
 * ****************************************************************************************************
*/

#define __IO                        volatile

/* As the HAL defines it with USE_FULL_ASSERT set, so the tests see a NULL
   argument stopped. The tests define assert_failed(). */
#define assert_param(expr)          ((expr) ? (void)0U : assert_failed((uint8_t *)__FILE__, __LINE__))

/* The values the HAL has, from the STM32F4 one. */
#define HAL_MAX_DELAY               0xFFFFFFFFU

#define TIM_CR1_CEN                 (0x1UL << 0U)
#define TIM_EGR_UG                  (0x1UL << 0U)

#define GPIO_PIN_5                  ((uint16_t)0x0020)
#define GPIO_MODE_OUTPUT_OD         0x00000011U
#define GPIO_MODE_IT_RISING_FALLING 0x10310000U
#define GPIO_NOPULL                 0x00000000U
#define GPIO_PULLUP                 0x00000001U
#define GPIO_SPEED_FREQ_LOW         0x00000000U

/*
 * ****************************************************************************************************
 * Types
 * ****************************************************************************************************
*/

/*****************************************************************************************************/
/**
 * @brief What HAL functions return.
 */
typedef enum
{
    HAL_OK      = 0, /**< Done.    */
    HAL_ERROR   = 1, /**< Refused. */
    HAL_BUSY    = 2, /**< Busy.    */
    HAL_TIMEOUT = 3, /**< Late.    */

} HAL_StatusTypeDef;

/*****************************************************************************************************/
/**
 * @brief The level of a pin.
 */
typedef enum
{
    GPIO_PIN_RESET = 0, /**< Low.  */
    GPIO_PIN_SET   = 1, /**< High. */

} GPIO_PinState;

/*****************************************************************************************************/
/**
 * @brief A port. The tests know it by its address, and its pins are in their model.
 */
typedef struct
{
    __IO uint32_t ODR; /**< C wants a member. */

} GPIO_TypeDef;

/*****************************************************************************************************/
/**
 * @brief How HAL_GPIO_Init() sets a pin up.
 */
typedef struct
{
    uint32_t Pin;       /**< The pins, GPIO_PIN_ values.      */
    uint32_t Mode;      /**< Input, output, or an interrupt.  */
    uint32_t Pull;      /**< The pull up or down.             */
    uint32_t Speed;     /**< How fast the output switches.    */
    uint32_t Alternate; /**< The alternate function, if any.  */

} GPIO_InitTypeDef;

/*****************************************************************************************************/
/**
 * @brief The registers of a timer the library touches.
 */
typedef struct
{
    __IO uint32_t CR1; /**< Control, with the counter's enable.       */
    __IO uint32_t EGR; /**< Events: UG loads the prescaler and period. */
    __IO uint32_t CNT; /**< The counter.                              */
    __IO uint32_t PSC; /**< The prescaler, the clock's divider less 1. */
    __IO uint32_t ARR; /**< The period, less one.                     */

} TIM_TypeDef;

/*****************************************************************************************************/
/**
 * @brief A timer, as CubeMX sets it up.
 */
typedef struct
{
    TIM_TypeDef *Instance; /**< Its registers. */

} TIM_HandleTypeDef;

/*
 * ****************************************************************************************************
 * Public function prototypes
 * ****************************************************************************************************
*/

/*****************************************************************************************************/
/**
 * @brief Where a failed assert_param lands. The tests define it.
 */
void assert_failed(uint8_t *file, uint32_t line);

/*****************************************************************************************************/
/**
 * @brief The ms since start up. In the model, every call takes a little time.
 */
uint32_t HAL_GetTick(void);

/*****************************************************************************************************/
/**
 * @brief Wait. osal calls it bare metal; dht and its tests do not.
 */
void HAL_Delay(uint32_t Delay);

/*****************************************************************************************************/
/**
 * @brief Set pins up as an input, an output or an interrupt.
 */
void HAL_GPIO_Init(GPIO_TypeDef *GPIOx, GPIO_InitTypeDef *GPIO_Init);

/*****************************************************************************************************/
/**
 * @brief Drive pins high or low.
 */
void HAL_GPIO_WritePin(GPIO_TypeDef *GPIOx, uint16_t GPIO_Pin, GPIO_PinState PinState);

/*****************************************************************************************************/
/**
 * @brief The level a pin is at.
 */
GPIO_PinState HAL_GPIO_ReadPin(GPIO_TypeDef *GPIOx, uint16_t GPIO_Pin);

/*****************************************************************************************************/
/**
 * @brief The exception running, 0 in thread mode. CMSIS core gives the real one; osal asks it.
 */
uint32_t __get_IPSR(void);

/*****************************************************************************************************/
/**
 * @brief PRIMASK, 1 while every interrupt is masked. osal's critical section reads it.
 */
uint32_t __get_PRIMASK(void);

/*****************************************************************************************************/
/**
 * @brief Set PRIMASK, as osal's critical section does on its way out.
 */
void __set_PRIMASK(uint32_t priMask);

/*****************************************************************************************************/
/**
 * @brief Mask every interrupt, as osal's critical section does on its way in.
 */
void __disable_irq(void);

#endif /* MAIN_H */
