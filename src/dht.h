/**
 * @file        dht.h
 * @brief       DHT11, DHT22, DHT21, AM2301, AM2302 and AM2305 humidity and temperature sensors.
 *
 * @author      Nima Askari (NimaLTD)
 * @website     https://nimaltd.com
 * @email       nima.askari@gmail.com
 * @github      https://www.github.com/nimaltd
 * @linkedin    https://www.linkedin.com/in/nimaltd
 * @youtube     https://www.youtube.com/@nimaltd
 * @instagram   https://instagram.com/github.nimaltd
 *
 * @copyright   (c) 2026 Nima Askari (NimaLTD)
 *              SPDX-License-Identifier: Apache-2.0
 *              See LICENSE.md in the project root for the full license text.
 */

#ifndef DHT_H
#define DHT_H

/*
 * ****************************************************************************************************
 * Includes
 * ****************************************************************************************************
*/

#include <stdbool.h>
#include <stdint.h>

#include "dht_version.h"
#include "main.h"

#ifdef __cplusplus
extern "C"
{
#endif

/*
 * ****************************************************************************************************
 * Types
 * ****************************************************************************************************
*/

/*****************************************************************************************************/
/**
 * @brief The sensor on the pin. Every other name speaks one of these two.
 */
typedef enum
{
    DHT_TYPE_DHT11 = 1, /**< DHT11: whole degrees and percent, a read every 1 s.          */
    DHT_TYPE_DHT22 = 2, /**< DHT22, DHT21, AM2301, AM2302, AM2305: tenths, every 2 s.      */

} dht_type_t;

/*****************************************************************************************************/
/**
 * @brief Error values returned by every function.
 */
typedef enum
{
    DHT_ERR_NONE      = 0, /**< Done, or from dht_read_nb(), started.                       */
    DHT_ERR_INVALID   = 1, /**< No init, or a type that is not a dht_type_t.                */
    DHT_ERR_BUSY      = 2, /**< A dht_read_nb() job still runs on this handle.              */
    DHT_ERR_NO_DEVICE = 3, /**< The sensor does not answer, or dht_irq() is never called.   */
    DHT_ERR_DATA      = 4, /**< An answer came, damaged: edges missing or a wrong checksum. */

} dht_err_t;

/*****************************************************************************************************/
/**
 * @brief One sensor. Declare one per sensor and hand it to dht_init().
 */
typedef struct
{
    TIM_HandleTypeDef *htim;        /**< The free running timer, NULL until dht_init() works. */
    GPIO_TypeDef      *port;        /**< The pin's port.                                      */
    uint16_t          pin;          /**< The pin, a GPIO_PIN_ value.                          */
    uint8_t           type;         /**< A dht_type_t.                                        */
    __IO uint8_t      step;         /**< What dht_process() does next.                        */
    uint32_t          start;        /**< The HAL_GetTick() the step began at.                 */
    uint32_t          last;         /**< The HAL_GetTick() the last read began at.            */
    __IO uint64_t     bits;         /**< The bits as they come, the last 40 are the answer.   */
    __IO uint16_t     rise;         /**< The timer count at the last rising edge.             */
    __IO uint16_t     fall;         /**< The timer count at the last falling edge.            */
    __IO uint16_t     low;          /**< How long the line was low before the last rise.      */
    __IO uint8_t      falls;        /**< Falling edges since the line was let go.             */
    int16_t           temperature;  /**< Hundredths of a degree Celsius: 2437 is 24.37.       */
    uint16_t          humidity;     /**< Hundredths of a percent: 4510 is 45.10 %.            */
    dht_err_t         result;       /**< How the last read ended. Not NONE, and the values
                                         are still the ones before.                           */

} dht_t;

/*
 * ****************************************************************************************************
 * Public function prototypes
 * ****************************************************************************************************
*/

/*****************************************************************************************************/
/**
 * @brief Set up one sensor, and start the timer every sensor may share.
 */
dht_err_t dht_init(dht_t *handle, TIM_HandleTypeDef *htim, GPIO_TypeDef *port, uint16_t pin,
                   dht_type_t type);

/*****************************************************************************************************/
/**
 * @brief Read the sensor into temperature and humidity. Waits up to 2 s for the sensor's rest.
 */
dht_err_t dht_read(dht_t *handle);

/*****************************************************************************************************/
/**
 * @brief dht_read() as a job. Returns at once, and dht_process() does the rest.
 */
dht_err_t dht_read_nb(dht_t *handle);

/*****************************************************************************************************/
/**
 * @brief Move the job on and say whether it still runs. Returns at once.
 */
bool dht_process(dht_t *handle);

/*****************************************************************************************************/
/**
 * @brief Wait until the job has ended, and say how it ended.
 */
dht_err_t dht_wait(dht_t *handle);

/*****************************************************************************************************/
/**
 * @brief Hand on the pin's EXTI interrupt. Call it for each edge, from HAL_GPIO_EXTI_Callback().
 */
void dht_irq(dht_t *handle);

#ifdef __cplusplus
}
#endif

#endif /* DHT_H */
