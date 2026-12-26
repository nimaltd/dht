/**
 * @file        dht.c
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

/*
 * ****************************************************************************************************
 * Includes
 * ****************************************************************************************************
*/

#include "dht.h"
#include <stddef.h>
#include "osal.h"

/*
 * ****************************************************************************************************
 * Macros
 * ****************************************************************************************************
*/

/* Falling edges in an answer: the one that starts it, the one after its 80 us
   high, and one after each of the 40 bits. */
#define DHT_FALLS               42U

/* An answer takes 5 ms at most: 160 us, then 40 bits of up to 125 us. */
#define DHT_ANSWER_MS           10U

/* How long the line is held low to wake the sensor, in ticks of HAL_GetTick().
   A tick is a whole ms, so one more than the datasheets ask: 18 ms for the
   DHT11, 1 ms for the others, which take up to 20. */
#define DHT_START_DHT11_MS      20U
#define DHT_START_DHT22_MS      2U

/* The rest a sensor needs after a read, or after power up, before the next. */
#define DHT_REST_DHT11_MS       1000U
#define DHT_REST_DHT22_MS       2000U

/*
 * ****************************************************************************************************
 * Types
 * ****************************************************************************************************
*/

/*****************************************************************************************************/
/**
 * @brief Where a read is.
 */
typedef enum
{
    DHT_STEP_IDLE    = 0, /**< No job.                                          */
    DHT_STEP_REST    = 1, /**< Waiting until the sensor has rested.            */
    DHT_STEP_START   = 2, /**< The line is held low to wake the sensor.        */
    DHT_STEP_RECEIVE = 3, /**< The line is let go and the answer comes in.     */

} dht_step_t;

/*
 * ****************************************************************************************************
 * Private function prototypes
 * ****************************************************************************************************
*/

static void      dht_step(dht_t *handle);
static void      dht_pin(const dht_t *handle, uint32_t mode);
static dht_err_t dht_decode(dht_t *handle);

/*
 * ****************************************************************************************************
 * Public function implementations
 * ****************************************************************************************************
*/

/*****************************************************************************************************/
/**
 * @brief Set up one sensor, and start the timer every sensor may share.
 *
 * @param[out] handle  The sensor's handle.
 * @param[in]  htim    A timer CubeMX has set up, with its clock on. Any clock does.
 * @param[in]  port    The port of the sensor's pin, as GPIOA.
 * @param[in]  pin     The pin, as GPIO_PIN_5, set up in CubeMX as GPIO_EXTI.
 * @param[in]  type    DHT_TYPE_DHT11 or DHT_TYPE_DHT22.
 * @return DHT_ERR_NONE, or DHT_ERR_INVALID for a type that is not one.
 */
dht_err_t dht_init(dht_t *handle, TIM_HandleTypeDef *htim, GPIO_TypeDef *port, uint16_t pin,
                   dht_type_t type)
{
    dht_err_t err = DHT_ERR_INVALID;

    assert_param(handle != NULL);
    assert_param(htim != NULL);
    assert_param(port != NULL);

    /* Not set up until it has worked. */
    handle->priv.htim = NULL;

    if ((type == DHT_TYPE_DHT11) || (type == DHT_TYPE_DHT22))
    {
        handle->priv.port        = port;
        handle->priv.pin         = pin;
        handle->priv.type        = (uint8_t)type;
        handle->priv.step        = (uint8_t)DHT_STEP_IDLE;
        handle->data.temperature = 0;
        handle->data.humidity    = 0U;
        handle->data.result      = DHT_ERR_NONE;

        /* The sensor's rest counts from power up, where HAL_GetTick() starts. */
        handle->priv.last = 0U;

        /* Free running, as fast as the timer's clock goes. A bit is read by
           comparing its high with the low before it, so the clock's frequency
           does not matter, only that 65536 counts last longer than the 80 us
           of the longest step, which they do up to 819 MHz. Sensors on other
           pins may share the timer. */
        htim->Instance->PSC  = 0U;
        htim->Instance->ARR  = 0xFFFFU;
        htim->Instance->EGR  = TIM_EGR_UG;
        htim->Instance->CR1 |= TIM_CR1_CEN;

        /* The line idles high, through the board's pull up. */
        dht_pin(handle, GPIO_MODE_IT_RISING_FALLING);

        handle->priv.htim = htim;
        err               = DHT_ERR_NONE;
    }

    return err;
}

/*****************************************************************************************************/
/**
 * @brief Read the sensor into temperature and humidity. Not from an interrupt.
 *
 * @param[in,out] handle  Handle from dht_init().
 * @return DHT_ERR_NONE, or the DHT_ERR_ value that says what went wrong.
 */
dht_err_t dht_read(dht_t *handle)
{
    dht_err_t err = dht_read_nb(handle);

    /* The sensor's rest, up to 2 s from the read before or from power up, and
       the read itself, 6 to 25 ms, pass here. With an RTOS the other threads
       run meanwhile. */
    while (err == DHT_ERR_BUSY)
    {
        osal_pause();
        err = dht_read_nb(handle);
    }

    return err;
}

/*****************************************************************************************************/
/**
 * @brief Read the sensor a step at a time. Call it on every pass of the loop. Not from an interrupt.
 *
 * @param[in,out] handle  Handle from dht_init().
 * @return DHT_ERR_BUSY while the read goes on, then DHT_ERR_NONE with new values, or the
 *         DHT_ERR_ value that says what went wrong. The call after that starts the next read.
 */
dht_err_t dht_read_nb(dht_t *handle)
{
    dht_err_t err = DHT_ERR_INVALID;

    assert_param(handle != NULL);

    if (handle->priv.htim != NULL)
    {
        /* A call with no read under way starts one. */
        if (handle->priv.step == (uint8_t)DHT_STEP_IDLE)
        {
            handle->priv.step = (uint8_t)DHT_STEP_REST;
        }

        /* Called late, the line is held low longer. A DHT11 takes that, the
           others up to 20 ms, so a loop that comes back less often than every
           15 ms wants dht_read(). */
        dht_step(handle);

        err = (handle->priv.step == (uint8_t)DHT_STEP_IDLE) ? handle->data.result : DHT_ERR_BUSY;
    }

    return err;
}

/*****************************************************************************************************/
/**
 * @brief Hand on the pin's EXTI interrupt. Call it for each edge, from HAL_GPIO_EXTI_Callback().
 *
 * It reads the pin to know which edge it was, so it must run within 20 us of the
 * edge: give the EXTI a priority no long interrupt can hold off.
 *
 * @param[in,out] handle  Handle from dht_init().
 */
void dht_irq(dht_t *handle)
{
    assert_param(handle != NULL);

    /* Edges outside an answer are the library's own, or noise. */
    if ((handle->priv.step == (uint8_t)DHT_STEP_RECEIVE) && (handle->priv.falls < DHT_FALLS))
    {
        uint16_t now = (uint16_t)handle->priv.htim->Instance->CNT;

        if (HAL_GPIO_ReadPin(handle->priv.port, handle->priv.pin) == GPIO_PIN_SET)
        {
            handle->priv.low  = (uint16_t)(now - handle->priv.fall);
            handle->priv.rise = now;
        }
        else
        {
            /* A bit is a low of 50 us, then a high of 26 for a 0 or 70 for a 1:
               a high longer than its low is a 1, whatever the timer's clock. */
            handle->priv.bits  = (handle->priv.bits << 1U) |
                                 (((uint16_t)(now - handle->priv.rise) > handle->priv.low) ? 1U : 0U);
            handle->priv.fall  = now;
            handle->priv.falls = handle->priv.falls + 1U;
        }
    }
}

/*
 * ****************************************************************************************************
 * Private function implementations
 * ****************************************************************************************************
*/

/*****************************************************************************************************/
/**
 * @brief Move the read on as far as the time and the answer allow. Returns at once.
 *
 * @param[in,out] handle  The sensor, with a read under way.
 */
static void dht_step(dht_t *handle)
{
    uint32_t now = HAL_GetTick();

    switch ((dht_step_t)handle->priv.step)
    {
        case DHT_STEP_REST:
            /* A sensor read too soon answers with the reading before, or not at
               all. More ticks than the rest, since two ticks 2000 apart can be
               only 1999.001 ms apart. */
            if ((now - handle->priv.last) > ((handle->priv.type == (uint8_t)DHT_TYPE_DHT11) ?
                                            DHT_REST_DHT11_MS : DHT_REST_DHT22_MS))
            {
                /* The line low wakes the sensor, and it measures. */
                HAL_GPIO_WritePin(handle->priv.port, handle->priv.pin, GPIO_PIN_RESET);
                dht_pin(handle, GPIO_MODE_OUTPUT_OD);
                handle->priv.last  = now;
                handle->priv.start = now;
                handle->priv.step  = (uint8_t)DHT_STEP_START;
            }
            break;

        case DHT_STEP_START:
            if ((now - handle->priv.start) >= ((handle->priv.type == (uint8_t)DHT_TYPE_DHT11) ?
                                              DHT_START_DHT11_MS : DHT_START_DHT22_MS))
            {
                /* Counted before the line goes, so dht_irq() takes every edge. */
                handle->priv.falls = 0U;
                handle->priv.start = now;
                handle->priv.step  = (uint8_t)DHT_STEP_RECEIVE;

                /* Let go: the pull up takes the line high, and the sensor answers. */
                dht_pin(handle, GPIO_MODE_IT_RISING_FALLING);
            }
            break;

        case DHT_STEP_RECEIVE:
            if (handle->priv.falls >= DHT_FALLS)
            {
                handle->data.result = dht_decode(handle);
                handle->priv.step   = (uint8_t)DHT_STEP_IDLE;
            }
            else if ((now - handle->priv.start) >= DHT_ANSWER_MS)
            {
                /* No edge at all is no sensor, a few are a damaged answer. */
                handle->data.result = (handle->priv.falls == 0U) ? DHT_ERR_NO_DEVICE : DHT_ERR_DATA;
                handle->priv.step   = (uint8_t)DHT_STEP_IDLE;
            }
            else
            {
                /* The answer is still coming. */
            }
            break;

        case DHT_STEP_IDLE:
        default:
            /* No job. */
            break;
    }
}

/*****************************************************************************************************/
/**
 * @brief Set the sensor's pin up. The pull up is the board's.
 *
 * @param[in] handle  The sensor.
 * @param[in] mode    GPIO_MODE_OUTPUT_OD, or GPIO_MODE_IT_RISING_FALLING to listen.
 */
static void dht_pin(const dht_t *handle, uint32_t mode)
{
    GPIO_InitTypeDef init = {0};

    init.Pin   = handle->priv.pin;
    init.Mode  = mode;
    /* The internal one stays off: a 5 V tolerant pin may go over VDD only
       without it, and the sensor on 5 V pulls up to 5 V. */
    init.Pull  = GPIO_NOPULL;
    init.Speed = GPIO_SPEED_FREQ_LOW;
    HAL_GPIO_Init(handle->priv.port, &init);
}

/*****************************************************************************************************/
/**
 * @brief Check the 40 bits of an answer and take the values from them.
 *
 * @param[in,out] handle  The sensor, with a whole answer in bits.
 * @return DHT_ERR_NONE, or DHT_ERR_DATA for a wrong checksum.
 */
static dht_err_t dht_decode(dht_t *handle)
{
    dht_err_t err  = DHT_ERR_DATA;
    uint64_t  bits = handle->priv.bits;
    uint8_t   byte[5];
    int32_t   temperature;
    uint8_t   i;

    /* The first byte came first. Two bits before them were the answer's own start. */
    for (i = 0U; i < 5U; i++)
    {
        byte[i] = (uint8_t)(bits >> (32U - (8U * i)));
    }

    if ((uint8_t)(byte[0] + byte[1] + byte[2] + byte[3]) == byte[4])
    {
        if (handle->priv.type == (uint8_t)DHT_TYPE_DHT11)
        {
            /* Whole and tenths in a byte each. Bit 7 of the tenths is the sign,
               on the parts that go below 0. */
            handle->data.humidity = (uint16_t)(((uint32_t)byte[0] * 100U) + ((uint32_t)byte[1] * 10U));
            temperature           = ((int32_t)byte[2] * 100) + ((int32_t)(byte[3] & 0x7FU) * 10);

            if ((byte[3] & 0x80U) != 0U)
            {
                temperature = -temperature;
            }
        }
        else
        {
            /* Tenths in 16 bits each. Bit 15 of the temperature is its sign. */
            handle->data.humidity = (uint16_t)((((uint32_t)byte[0] << 8) | byte[1]) * 10U);
            temperature           = ((((int32_t)byte[2] & 0x7F) << 8) | (int32_t)byte[3]) * 10;

            if ((byte[2] & 0x80U) != 0U)
            {
                temperature = -temperature;
            }
        }

        handle->data.temperature = (int16_t)temperature;
        err                      = DHT_ERR_NONE;
    }

    return err;
}
