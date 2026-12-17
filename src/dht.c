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
    handle->htim = NULL;

    if ((type == DHT_TYPE_DHT11) || (type == DHT_TYPE_DHT22))
    {
        handle->port        = port;
        handle->pin         = pin;
        handle->type        = (uint8_t)type;
        handle->step        = (uint8_t)DHT_STEP_IDLE;
        handle->temperature = 0;
        handle->humidity    = 0U;
        handle->result      = DHT_ERR_NONE;

        /* The sensor's rest counts from power up, where HAL_GetTick() starts. */
        handle->last = 0U;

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

        handle->htim = htim;
        err          = DHT_ERR_NONE;
    }

    return err;
}

/*****************************************************************************************************/
/**
 * @brief Read the sensor into temperature and humidity. Not from an interrupt.
 *
 * The first read waits for the sensor's rest after power up, each one after the
 * rest after the read before: 1 s for a DHT11, 2 s for the others. A read itself
 * takes 6 to 25 ms.
 *
 * @param[in,out] handle  Handle from dht_init().
 * @return DHT_ERR_NONE, or the DHT_ERR_ value that says what went wrong.
 */
dht_err_t dht_read(dht_t *handle)
{
    dht_err_t err = dht_read_nb(handle);

    /* Only a job this call started is waited for. One refused with BUSY is
       someone else's, and its result is not this call's. */
    if (err == DHT_ERR_NONE)
    {
        err = dht_wait(handle);
    }

    return err;
}

/*****************************************************************************************************/
/**
 * @brief dht_read() as a job. Returns at once, and dht_process() does the rest.
 *
 * @param[in,out] handle  Handle from dht_init().
 * @return DHT_ERR_NONE once started, or the DHT_ERR_ value that says what went wrong.
 */
dht_err_t dht_read_nb(dht_t *handle)
{
    dht_err_t err = DHT_ERR_INVALID;

    assert_param(handle != NULL);

    /* Runs once. A check that fails breaks out to the one return at the end. */
    do
    {
        if (handle->htim == NULL)
        {
            /* dht_wait() reports it too. */
            handle->result = err;
            break;
        }

        if (handle->step != (uint8_t)DHT_STEP_IDLE)
        {
            err = DHT_ERR_BUSY;
            break;
        }

        handle->step = (uint8_t)DHT_STEP_REST;
        err          = DHT_ERR_NONE;

        /* Straight on, if the sensor has rested already. */
        (void)dht_process(handle);
    }
    while (false);

    return err;
}

/*****************************************************************************************************/
/**
 * @brief Move the job on and say whether it still runs. Returns at once. Not from an interrupt.
 *
 * Called late, the line is held low longer. A DHT11 takes that, the others up to
 * 20 ms, so a loop that calls it less often than every 15 ms wants dht_read().
 *
 * @param[in,out] handle  Handle from dht_init().
 * @return true while the job runs, false once it has ended or when none runs.
 */
bool dht_process(dht_t *handle)
{
    uint32_t now = HAL_GetTick();

    assert_param(handle != NULL);

    switch ((dht_step_t)handle->step)
    {
        case DHT_STEP_REST:
            /* A sensor read too soon answers with the reading before, or not at
               all. More ticks than the rest, since two ticks 2000 apart can be
               only 1999.001 ms apart. */
            if ((now - handle->last) > ((handle->type == (uint8_t)DHT_TYPE_DHT11) ?
                                            DHT_REST_DHT11_MS : DHT_REST_DHT22_MS))
            {
                /* The line low wakes the sensor, and it measures. */
                HAL_GPIO_WritePin(handle->port, handle->pin, GPIO_PIN_RESET);
                dht_pin(handle, GPIO_MODE_OUTPUT_OD);
                handle->last  = now;
                handle->start = now;
                handle->step  = (uint8_t)DHT_STEP_START;
            }
            break;

        case DHT_STEP_START:
            if ((now - handle->start) >= ((handle->type == (uint8_t)DHT_TYPE_DHT11) ?
                                              DHT_START_DHT11_MS : DHT_START_DHT22_MS))
            {
                /* Counted before the line goes, so dht_irq() takes every edge. */
                handle->falls = 0U;
                handle->start = now;
                handle->step  = (uint8_t)DHT_STEP_RECEIVE;

                /* Let go: the pull up takes the line high, and the sensor answers. */
                dht_pin(handle, GPIO_MODE_IT_RISING_FALLING);
            }
            break;

        case DHT_STEP_RECEIVE:
            if (handle->falls >= DHT_FALLS)
            {
                handle->result = dht_decode(handle);
                handle->step   = (uint8_t)DHT_STEP_IDLE;
            }
            else if ((now - handle->start) >= DHT_ANSWER_MS)
            {
                /* No edge at all is no sensor, a few are a damaged answer. */
                handle->result = (handle->falls == 0U) ? DHT_ERR_NO_DEVICE : DHT_ERR_DATA;
                handle->step   = (uint8_t)DHT_STEP_IDLE;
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

    return (handle->step != (uint8_t)DHT_STEP_IDLE);
}

/*****************************************************************************************************/
/**
 * @brief Wait until the job has ended, and say how it ended. Not from an interrupt.
 *
 * @param[in,out] handle  Handle from dht_init().
 * @return How the last job ended, as dht_read() would have returned it.
 */
dht_err_t dht_wait(dht_t *handle)
{
    assert_param(handle != NULL);

    while (dht_process(handle))
    {
        osal_pause();
    }

    return handle->result;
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
    if ((handle->step == (uint8_t)DHT_STEP_RECEIVE) && (handle->falls < DHT_FALLS))
    {
        uint16_t now = (uint16_t)handle->htim->Instance->CNT;

        if (HAL_GPIO_ReadPin(handle->port, handle->pin) == GPIO_PIN_SET)
        {
            handle->low  = (uint16_t)(now - handle->fall);
            handle->rise = now;
        }
        else
        {
            /* A bit is a low of 50 us, then a high of 26 for a 0 or 70 for a 1:
               a high longer than its low is a 1, whatever the timer's clock. */
            handle->bits  = (handle->bits << 1U) |
                            (((uint16_t)(now - handle->rise) > handle->low) ? 1U : 0U);
            handle->fall  = now;
            handle->falls = handle->falls + 1U;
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
 * @brief Set the sensor's pin up. The pull up is the board's.
 *
 * @param[in] handle  The sensor.
 * @param[in] mode    GPIO_MODE_OUTPUT_OD, or GPIO_MODE_IT_RISING_FALLING to listen.
 */
static void dht_pin(const dht_t *handle, uint32_t mode)
{
    GPIO_InitTypeDef init = {0};

    init.Pin   = handle->pin;
    init.Mode  = mode;
    /* The internal one stays off: a 5 V tolerant pin may go over VDD only
       without it, and the sensor on 5 V pulls up to 5 V. */
    init.Pull  = GPIO_NOPULL;
    init.Speed = GPIO_SPEED_FREQ_LOW;
    HAL_GPIO_Init(handle->port, &init);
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
    uint64_t  bits = handle->bits;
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
        if (handle->type == (uint8_t)DHT_TYPE_DHT11)
        {
            /* Whole and tenths in a byte each. Bit 7 of the tenths is the sign,
               on the parts that go below 0. */
            handle->humidity = (uint16_t)(((uint32_t)byte[0] * 100U) + ((uint32_t)byte[1] * 10U));
            temperature      = ((int32_t)byte[2] * 100) + ((int32_t)(byte[3] & 0x7FU) * 10);

            if ((byte[3] & 0x80U) != 0U)
            {
                temperature = -temperature;
            }
        }
        else
        {
            /* Tenths in 16 bits each. Bit 15 of the temperature is its sign. */
            handle->humidity = (uint16_t)((((uint32_t)byte[0] << 8) | byte[1]) * 10U);
            temperature      = ((((int32_t)byte[2] & 0x7F) << 8) | (int32_t)byte[3]) * 10;

            if ((byte[2] & 0x80U) != 0U)
            {
                temperature = -temperature;
            }
        }

        handle->temperature = (int16_t)temperature;
        err                 = DHT_ERR_NONE;
    }

    return err;
}
