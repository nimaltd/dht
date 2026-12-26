/**
 * @file        test_dht.c
 * @brief       Host unit tests for dht, over a sensor, a timer and a pin the tests make up.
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
 * @note        Time is kept in us, and every HAL_GetTick() takes 1 us of it. The
 *              line is low while the library or the sensor pulls it, and each
 *              change calls dht_irq() as the EXTI would, once the pin was set up
 *              for it: the HAL leaves the EXTI on when the pin turns output, so
 *              the library's own edges come too. The timer counts at the clock a
 *              test gives, from wherever a test puts it. When the library lets
 *              the line go, the sensor checks how long it was held and how long
 *              it rested, as the datasheets ask, and answers only if both were
 *              right. tearDown() fails a test that broke a rule it did not
 *              expect to. osal_pause() sleeps to the next ms, as an RTOS wakes
 *              at its next tick, or does nothing where a test says bare metal.
 */

/*
 * ****************************************************************************************************
 * Includes
 * ****************************************************************************************************
*/

#include <setjmp.h>
#include <stdbool.h>
#include <string.h>

#include "dht.h"
#include "osal.h"
#include "unity.h"

/*
 * ****************************************************************************************************
 * Macros
 * ****************************************************************************************************
*/

#define MS                  1000ULL
#define SECOND              1000000ULL

/* More HAL_GetTick() than this is a hang: 100 s of time bare metal. */
#define TICK_CALLS_MAX      100000000UL

/* Every argument that is a pointer, each tried with a NULL. */
#define NULL_CALLS          6

/*
 * ****************************************************************************************************
 * Types
 * ****************************************************************************************************
*/

/*****************************************************************************************************/
/**
 * @brief A change the sensor makes on the line.
 */
typedef struct
{
    uint64_t at;  /**< When, in us.               */
    bool     low; /**< Pulls it low, or lets go.  */

} edge_t;

/*
 * ****************************************************************************************************
 * Variables
 * ****************************************************************************************************
*/

static dht_t             sensor;
static TIM_TypeDef       tim;
static TIM_HandleTypeDef htim = {&tim};
static GPIO_TypeDef      port;

/* Time and the RTOS. */
static uint64_t now;
static uint32_t tick_calls;
static bool     rtos;
static uint32_t pauses;

/* The timer: its clock, what it counted before time 0, and how late an
   interrupt reads it. */
static uint32_t clock_mhz;
static uint32_t count_offset;
static uint32_t latency;

/* The pin and the line. */
static uint32_t pin_mode;
static uint32_t pin_pull;
static bool     exti;
static bool     odr_low;
static bool     host_low;
static bool     sensor_low;
static uint64_t low_since;
static uint64_t held;
static uint32_t irqs;

/* The sensor. */
static dht_type_t kind;
static bool       present;
static uint8_t    answer[5];
static uint32_t   answer_bits;
static bool       glitch;
static uint64_t   last_wake;
static bool       woken;
static uint32_t   wakes;
static edge_t     edges[128];
static uint32_t   edge_count;
static uint32_t   edge_next;

/* Rules broken. */
static uint32_t short_holds;
static uint32_t long_holds;
static uint32_t early_wakes;

/* assert_param() */
static jmp_buf  assert_jump;
static bool     assert_expected;
static uint32_t asserts;

/*
 * ****************************************************************************************************
 * The model
 * ****************************************************************************************************
*/

/*****************************************************************************************************/
/**
 * @brief The timer's count at a time, as the prescaler and period make it.
 */
static uint32_t count_at(uint64_t at)
{
    uint64_t counts = (at * clock_mhz) / ((uint64_t)tim.PSC + 1U);

    return (uint32_t)((counts + count_offset) % ((uint64_t)tim.ARR + 1U));
}

/*****************************************************************************************************/
/**
 * @brief Set who pulls the line, and give the EXTI each change.
 */
static void set_line(bool host, bool chip)
{
    bool was = host_low || sensor_low;

    host_low   = host;
    sensor_low = chip;

    if (((host_low || sensor_low) != was) && exti)
    {
        tim.CNT = count_at(now + latency);
        irqs++;
        dht_irq(&sensor);
    }
}

/*****************************************************************************************************/
/**
 * @brief Make the changes of an answer, from the time the line was let go.
 */
static void answer_from(uint64_t at)
{
    uint64_t t = at + 30U;
    uint32_t i;

    edge_count = 0U;
    edge_next  = 0U;

    /* 80 us low and 80 us high say it is there. */
    edges[edge_count++] = (edge_t){t, true};
    t += 80U;
    edges[edge_count++] = (edge_t){t, false};
    t += 80U;
    edges[edge_count++] = (edge_t){t, true};

    /* Each bit: 50 us low, then 26 us high for a 0 or 70 for a 1. */
    for (i = 0U; i < answer_bits; i++)
    {
        bool one = ((answer[i / 8U] >> (7U - (i % 8U))) & 1U) != 0U;

        t += 50U;
        edges[edge_count++] = (edge_t){t, false};
        t += one ? 70U : 26U;
        edges[edge_count++] = (edge_t){t, true};
    }

    /* 50 us low, and it lets go. */
    t += 50U;
    edges[edge_count++] = (edge_t){t, false};

    if (glitch)
    {
        edges[edge_count++] = (edge_t){t + 20U, true};
        edges[edge_count++] = (edge_t){t + 25U, false};
    }
}

/*****************************************************************************************************/
/**
 * @brief Make every change of the sensor that is due by now.
 */
static void fire_due(void)
{
    while ((edge_next < edge_count) && (edges[edge_next].at <= now))
    {
        uint64_t keep = now;

        now = edges[edge_next].at;
        set_line(host_low, edges[edge_next].low);
        edge_next++;
        now = keep;
    }
}

/*****************************************************************************************************/
/**
 * @brief The library drives the line low, or lets it go. Letting go after a hold wakes the sensor.
 */
static void drive(bool low)
{
    if (low && !host_low)
    {
        low_since = now;
    }

    if (!low && host_low)
    {
        uint64_t rest = (kind == DHT_TYPE_DHT11) ? SECOND : (2U * SECOND);
        bool     good = true;

        held = now - low_since;

        if (held < ((kind == DHT_TYPE_DHT11) ? (18U * MS) : 800U))
        {
            short_holds++;
            good = false;
        }

        if ((kind != DHT_TYPE_DHT11) && (held > (20U * MS)))
        {
            long_holds++;
            good = false;
        }

        /* Rested since power up, at time 0, and since the read before. */
        if ((low_since < rest) || (woken && ((low_since - last_wake) < rest)))
        {
            early_wakes++;
            good = false;
        }

        woken     = true;
        last_wake = low_since;
        wakes++;

        if (good && present)
        {
            answer_from(now);
        }
    }

    set_line(low, sensor_low);
}

/*****************************************************************************************************/
/**
 * @brief The answer a DHT22 gives for tenths of a percent and of a degree.
 */
static void dht22_says(uint16_t humidity, int16_t temperature)
{
    uint16_t t = (temperature < 0) ? (uint16_t)(0x8000U | (uint16_t)(-temperature)) : (uint16_t)temperature;

    answer[0] = (uint8_t)(humidity >> 8);
    answer[1] = (uint8_t)humidity;
    answer[2] = (uint8_t)(t >> 8);
    answer[3] = (uint8_t)t;
    answer[4] = (uint8_t)(answer[0] + answer[1] + answer[2] + answer[3]);
}

/*****************************************************************************************************/
/**
 * @brief The answer a DHT11 gives, its four bytes as they are.
 */
static void dht11_says(uint8_t humidity, uint8_t humidity_tenths, uint8_t temperature, uint8_t tenths)
{
    answer[0] = humidity;
    answer[1] = humidity_tenths;
    answer[2] = temperature;
    answer[3] = tenths;
    answer[4] = (uint8_t)(answer[0] + answer[1] + answer[2] + answer[3]);
}

/*
 * ****************************************************************************************************
 * The HAL, osal and the asserts, as the library sees them
 * ****************************************************************************************************
*/

void assert_failed(uint8_t *file, uint32_t line)
{
    (void)file;
    (void)line;

    asserts++;

    if (!assert_expected)
    {
        TEST_FAIL_MESSAGE("assert_param failed");
    }

    longjmp(assert_jump, 1);
}

uint32_t HAL_GetTick(void)
{
    tick_calls++;

    if (tick_calls > TICK_CALLS_MAX)
    {
        TEST_FAIL_MESSAGE("the library never stops asking the time");
    }

    now++;
    fire_due();

    return (uint32_t)(now / MS);
}

void HAL_Delay(uint32_t Delay)
{
    (void)Delay;
    TEST_FAIL_MESSAGE("dht must never call HAL_Delay()");
}

void HAL_GPIO_Init(GPIO_TypeDef *GPIOx, GPIO_InitTypeDef *GPIO_Init)
{
    TEST_ASSERT_EQUAL_PTR(&port, GPIOx);
    TEST_ASSERT_EQUAL_UINT32(GPIO_PIN_5, GPIO_Init->Pin);

    pin_mode = GPIO_Init->Mode;
    pin_pull = GPIO_Init->Pull;

    if (pin_mode == GPIO_MODE_OUTPUT_OD)
    {
        drive(odr_low);
    }
    else if (pin_mode == GPIO_MODE_IT_RISING_FALLING)
    {
        exti = true;
        drive(false);
    }
    else
    {
        TEST_FAIL_MESSAGE("a pin mode dht has no use for");
    }
}

void HAL_GPIO_WritePin(GPIO_TypeDef *GPIOx, uint16_t GPIO_Pin, GPIO_PinState PinState)
{
    TEST_ASSERT_EQUAL_PTR(&port, GPIOx);
    TEST_ASSERT_EQUAL_UINT16(GPIO_PIN_5, GPIO_Pin);

    odr_low = (PinState == GPIO_PIN_RESET);

    if (pin_mode == GPIO_MODE_OUTPUT_OD)
    {
        drive(odr_low);
    }
}

GPIO_PinState HAL_GPIO_ReadPin(GPIO_TypeDef *GPIOx, uint16_t GPIO_Pin)
{
    TEST_ASSERT_EQUAL_PTR(&port, GPIOx);
    TEST_ASSERT_EQUAL_UINT16(GPIO_PIN_5, GPIO_Pin);

    return (host_low || sensor_low) ? GPIO_PIN_RESET : GPIO_PIN_SET;
}

uint32_t __get_IPSR(void)
{
    return 0U;
}

uint32_t __get_PRIMASK(void)
{
    return 0U;
}

void __set_PRIMASK(uint32_t priMask)
{
    (void)priMask;
}

void __disable_irq(void)
{
}

void osal_pause(void)
{
    pauses++;

    if (rtos)
    {
        now = ((now / MS) + 1U) * MS;
        fire_due();
    }
}

/*
 * ****************************************************************************************************
 * Helpers
 * ****************************************************************************************************
*/

/*****************************************************************************************************/
/**
 * @brief Set the sensor up as type, rested, and check it worked.
 */
static void init_rested(dht_type_t type)
{
    kind = type;
    now  = 5U * SECOND;

    /* What a handle on the stack holds before init. */
    memset(&sensor, 0xA5, sizeof(sensor));
    TEST_ASSERT_EQUAL(DHT_ERR_NONE, dht_init(&sensor, &htim, &port, GPIO_PIN_5, type));
}

/*****************************************************************************************************/
/**
 * @brief Run a test body once with an RTOS and once bare metal, from a fresh model each time.
 */
static void both(void (*body)(void))
{
    rtos = true;
    body();
    tearDown();

    setUp();
    rtos = false;
    body();
}

/*
 * ****************************************************************************************************
 * Unity
 * ****************************************************************************************************
*/

void setUp(void)
{
    memset(&sensor, 0, sizeof(sensor));
    memset(&tim, 0, sizeof(tim));
    memset(answer, 0, sizeof(answer));
    memset(edges, 0, sizeof(edges));

    now             = 0U;
    tick_calls      = 0U;
    rtos            = true;
    pauses          = 0U;
    clock_mhz       = 48U;
    count_offset    = 0U;
    latency         = 2U;
    pin_mode        = 0U;
    pin_pull        = 0xFFU;
    exti            = false;
    odr_low         = false;
    host_low        = false;
    sensor_low      = false;
    low_since       = 0U;
    held            = 0U;
    irqs            = 0U;
    kind            = DHT_TYPE_DHT22;
    present         = true;
    answer_bits     = 40U;
    glitch          = false;
    last_wake       = 0U;
    woken           = false;
    wakes           = 0U;
    edge_count      = 0U;
    edge_next       = 0U;
    short_holds     = 0U;
    long_holds      = 0U;
    early_wakes     = 0U;
    assert_expected = false;
    asserts         = 0U;

    /* Values CubeMX could have left, which init must replace. */
    tim.PSC = 47U;
    tim.ARR = 999U;

    dht22_says(652U, 351);
}

void tearDown(void)
{
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(0U, short_holds, "the line was held low too short");
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(0U, long_holds, "the line was held low too long");
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(0U, early_wakes, "the sensor was read before it rested");
}

/*
 * ****************************************************************************************************
 * Tests
 * ****************************************************************************************************
*/

/*****************************************************************************************************/
/**
 * @brief init starts the timer free running, keeps its other bits, and listens on the pin.
 */
static void test_init_starts_the_timer_and_listens(void)
{
    tim.CR1 = 0x80U;
    init_rested(DHT_TYPE_DHT22);

    TEST_ASSERT_EQUAL_UINT32(0U, tim.PSC);
    TEST_ASSERT_EQUAL_UINT32(0xFFFFU, tim.ARR);
    TEST_ASSERT_EQUAL_UINT32(TIM_EGR_UG, tim.EGR);
    TEST_ASSERT_EQUAL_UINT32(0x80U | TIM_CR1_CEN, tim.CR1);
    TEST_ASSERT_EQUAL_UINT32(GPIO_MODE_IT_RISING_FALLING, pin_mode);
    TEST_ASSERT_EQUAL_UINT32(GPIO_NOPULL, pin_pull);
    TEST_ASSERT_FALSE(host_low);
    TEST_ASSERT_EQUAL_UINT32(0U, wakes);
    TEST_ASSERT_EQUAL(DHT_ERR_NONE, sensor.data.result);
}

/*****************************************************************************************************/
/**
 * @brief A type that is not one is refused, touches nothing, and leaves the handle unusable.
 */
static void test_init_refuses_a_type_that_is_not_one(void)
{
    static const int bad[] = {0, 3, 22};
    size_t           i;

    init_rested(DHT_TYPE_DHT22);
    tim.PSC  = 47U;
    pin_mode = 0U;

    for (i = 0U; i < (sizeof(bad) / sizeof(bad[0])); i++)
    {
        TEST_ASSERT_EQUAL(DHT_ERR_INVALID,
                          dht_init(&sensor, &htim, &port, GPIO_PIN_5, (dht_type_t)bad[i]));
        TEST_ASSERT_NULL(sensor.priv.htim);
    }

    TEST_ASSERT_EQUAL_UINT32(47U, tim.PSC);
    TEST_ASSERT_EQUAL_UINT32(0U, pin_mode);

    TEST_ASSERT_EQUAL(DHT_ERR_INVALID, dht_read(&sensor));
    TEST_ASSERT_EQUAL(DHT_ERR_INVALID, dht_read_nb(&sensor));
    TEST_ASSERT_EQUAL_UINT32(0U, wakes);
}

/*****************************************************************************************************/
/**
 * @brief A DHT22 gives tenths, here as hundredths.
 */
static void dht22_reads(void)
{
    init_rested(DHT_TYPE_DHT22);

    TEST_ASSERT_EQUAL(DHT_ERR_NONE, dht_read(&sensor));
    TEST_ASSERT_EQUAL_UINT16(6520U, sensor.data.humidity);
    TEST_ASSERT_EQUAL_INT16(3510, sensor.data.temperature);
    TEST_ASSERT_EQUAL(DHT_ERR_NONE, sensor.data.result);
    TEST_ASSERT_EQUAL_UINT32(1U, wakes);

    /* Held 1 to 2 ms, and let go as the line idles, with the board's pull up. */
    TEST_ASSERT_TRUE((held >= MS) && (held <= (2U * MS) + 100U));
    TEST_ASSERT_EQUAL_UINT32(GPIO_MODE_IT_RISING_FALLING, pin_mode);
    TEST_ASSERT_EQUAL_UINT32(GPIO_NOPULL, pin_pull);

    /* With an RTOS the wait sleeps, bare metal osal makes the same call nothing. */
    TEST_ASSERT_TRUE(pauses > 0U);
}

static void test_dht22_reads(void)
{
    both(dht22_reads);
}

/*****************************************************************************************************/
/**
 * @brief Below 0 the sign is the top bit, and the rest is still the size.
 */
static void test_dht22_reads_below_zero(void)
{
    dht22_says(1000U, -101);
    init_rested(DHT_TYPE_DHT22);

    TEST_ASSERT_EQUAL(DHT_ERR_NONE, dht_read(&sensor));
    TEST_ASSERT_EQUAL_UINT16(10000U, sensor.data.humidity);
    TEST_ASSERT_EQUAL_INT16(-1010, sensor.data.temperature);

    /* Every bit that can be set in the size. */
    dht22_says(0x3FFU, -0x7FF);
    TEST_ASSERT_EQUAL(DHT_ERR_NONE, dht_read(&sensor));
    TEST_ASSERT_EQUAL_UINT16(10230U, sensor.data.humidity);
    TEST_ASSERT_EQUAL_INT16(-20470, sensor.data.temperature);
}

/*****************************************************************************************************/
/**
 * @brief A DHT11 gives whole and tenths a byte each, and a sign on the tenths.
 */
static void dht11_reads(void)
{
    init_rested(DHT_TYPE_DHT11);

    dht11_says(45U, 7U, 23U, 4U);
    TEST_ASSERT_EQUAL(DHT_ERR_NONE, dht_read(&sensor));
    TEST_ASSERT_EQUAL_UINT16(4570U, sensor.data.humidity);
    TEST_ASSERT_EQUAL_INT16(2340, sensor.data.temperature);

    /* Held 19 to 20 ms. */
    TEST_ASSERT_TRUE((held >= (19U * MS)) && (held <= (20U * MS) + 100U));

    dht11_says(30U, 0U, 2U, 0x85U);
    TEST_ASSERT_EQUAL(DHT_ERR_NONE, dht_read(&sensor));
    TEST_ASSERT_EQUAL_UINT16(3000U, sensor.data.humidity);
    TEST_ASSERT_EQUAL_INT16(-250, sensor.data.temperature);
}

static void test_dht11_reads(void)
{
    both(dht11_reads);
}

/*****************************************************************************************************/
/**
 * @brief A wrong checksum is DHT_ERR_DATA, and the values stay the ones before.
 */
static void test_a_wrong_checksum_keeps_the_values(void)
{
    init_rested(DHT_TYPE_DHT22);
    TEST_ASSERT_EQUAL(DHT_ERR_NONE, dht_read(&sensor));

    dht22_says(400U, 200);
    answer[4]++;
    TEST_ASSERT_EQUAL(DHT_ERR_DATA, dht_read(&sensor));
    TEST_ASSERT_EQUAL(DHT_ERR_DATA, sensor.data.result);
    TEST_ASSERT_EQUAL_UINT16(6520U, sensor.data.humidity);
    TEST_ASSERT_EQUAL_INT16(3510, sensor.data.temperature);

    /* And the next good answer is read. */
    answer[4]--;
    TEST_ASSERT_EQUAL(DHT_ERR_NONE, dht_read(&sensor));
    TEST_ASSERT_EQUAL_UINT16(4000U, sensor.data.humidity);
    TEST_ASSERT_EQUAL_INT16(2000, sensor.data.temperature);
}

/*****************************************************************************************************/
/**
 * @brief No edge at all after the line goes is no sensor, said 10 ms on.
 */
static void no_sensor(void)
{
    present = false;
    init_rested(DHT_TYPE_DHT22);

    TEST_ASSERT_EQUAL(DHT_ERR_NO_DEVICE, dht_read(&sensor));
    TEST_ASSERT_EQUAL_UINT16(0U, sensor.data.humidity);
    TEST_ASSERT_EQUAL_INT16(0, sensor.data.temperature);

    /* Let go at low_since + held, and given up 9 to 10 ms later: ticks are
       whole ms. */
    TEST_ASSERT_TRUE((now - (low_since + held)) >= (9U * MS));
    TEST_ASSERT_TRUE((now - (low_since + held)) <= ((10U * MS) + 100U));
}

static void test_no_sensor(void)
{
    both(no_sensor);
}

/*****************************************************************************************************/
/**
 * @brief init again, in the middle of a job, starts afresh.
 */
static void test_init_again_mid_job(void)
{
    init_rested(DHT_TYPE_DHT22);
    TEST_ASSERT_EQUAL(DHT_ERR_BUSY, dht_read_nb(&sensor));
    TEST_ASSERT_TRUE(host_low);

    TEST_ASSERT_EQUAL(DHT_ERR_NONE, dht_init(&sensor, &htim, &port, GPIO_PIN_5, DHT_TYPE_DHT22));
    TEST_ASSERT_FALSE(host_low);
    TEST_ASSERT_EQUAL_UINT8(0U, sensor.priv.step);

    /* The hold it cut short was too short, and the sensor did not answer it. */
    TEST_ASSERT_EQUAL_UINT32(1U, short_holds);
    short_holds = 0U;
    now += 3U * SECOND;
    TEST_ASSERT_EQUAL(DHT_ERR_NONE, dht_read(&sensor));
    TEST_ASSERT_EQUAL_UINT16(6520U, sensor.data.humidity);
}

/*****************************************************************************************************/
/**
 * @brief An answer that stops part way is DHT_ERR_DATA.
 */
static void test_an_answer_cut_short(void)
{
    answer_bits = 20U;
    init_rested(DHT_TYPE_DHT22);

    TEST_ASSERT_EQUAL(DHT_ERR_DATA, dht_read(&sensor));
    TEST_ASSERT_EQUAL_UINT16(0U, sensor.data.humidity);
}

/*****************************************************************************************************/
/**
 * @brief The first read waits for the rest after power up: 2 s, or 1 s for a DHT11.
 */
static void power_up(void)
{
    kind = DHT_TYPE_DHT22;
    now  = 100U * MS;
    TEST_ASSERT_EQUAL(DHT_ERR_NONE, dht_init(&sensor, &htim, &port, GPIO_PIN_5, DHT_TYPE_DHT22));
    TEST_ASSERT_EQUAL(DHT_ERR_NONE, dht_read(&sensor));
    TEST_ASSERT_TRUE((low_since >= (2U * SECOND)) && (low_since <= ((2U * SECOND) + (2U * MS))));

    tearDown();
    setUp();
    kind = DHT_TYPE_DHT11;
    now  = 100U * MS;
    dht11_says(45U, 0U, 23U, 0U);
    TEST_ASSERT_EQUAL(DHT_ERR_NONE, dht_init(&sensor, &htim, &port, GPIO_PIN_5, DHT_TYPE_DHT11));
    TEST_ASSERT_EQUAL(DHT_ERR_NONE, dht_read(&sensor));
    TEST_ASSERT_TRUE((low_since >= SECOND) && (low_since <= (SECOND + (2U * MS))));
}

static void test_power_up(void)
{
    both(power_up);
}

/*****************************************************************************************************/
/**
 * @brief Reads one after another rest between, and not much longer.
 */
static void back_to_back(void)
{
    uint64_t first;

    init_rested(DHT_TYPE_DHT22);
    TEST_ASSERT_EQUAL(DHT_ERR_NONE, dht_read(&sensor));
    first = low_since;
    TEST_ASSERT_EQUAL(DHT_ERR_NONE, dht_read(&sensor));
    TEST_ASSERT_TRUE((low_since - first) <= ((2U * SECOND) + (2U * MS)));

    tearDown();
    setUp();
    dht11_says(45U, 0U, 23U, 0U);
    init_rested(DHT_TYPE_DHT11);
    TEST_ASSERT_EQUAL(DHT_ERR_NONE, dht_read(&sensor));
    first = low_since;
    TEST_ASSERT_EQUAL(DHT_ERR_NONE, dht_read(&sensor));
    TEST_ASSERT_TRUE((low_since - first) <= (SECOND + (2U * MS)));
    TEST_ASSERT_EQUAL_UINT32(2U, wakes);
}

static void test_back_to_back(void)
{
    both(back_to_back);
}

/*****************************************************************************************************/
/**
 * @brief read_nb returns at once, BUSY until the read is done, and the call after starts the next.
 */
static void test_read_nb_moves_the_read_on(void)
{
    uint64_t  at;
    dht_err_t err;
    uint32_t  calls = 0U;

    init_rested(DHT_TYPE_DHT22);

    at = now;
    TEST_ASSERT_EQUAL(DHT_ERR_BUSY, dht_read_nb(&sensor));
    TEST_ASSERT_TRUE((now - at) < 100U);
    TEST_ASSERT_TRUE(host_low);
    TEST_ASSERT_EQUAL_UINT32(0U, wakes);

    do
    {
        osal_pause();
        calls++;
        err = dht_read_nb(&sensor);
    }
    while (err == DHT_ERR_BUSY);

    /* One read, ended once, and the values with it. */
    TEST_ASSERT_EQUAL(DHT_ERR_NONE, err);
    TEST_ASSERT_TRUE(calls > 1U);
    TEST_ASSERT_EQUAL_UINT16(6520U, sensor.data.humidity);
    TEST_ASSERT_EQUAL_UINT32(1U, wakes);

    /* The call after starts the next read, which waits for the sensor's rest. */
    TEST_ASSERT_EQUAL(DHT_ERR_BUSY, dht_read_nb(&sensor));
    TEST_ASSERT_FALSE(host_low);
}

/*****************************************************************************************************/
/**
 * @brief dht_read() during a read started by dht_read_nb() ends that read, and says how.
 */
static void test_read_ends_a_read_nb_under_way(void)
{
    init_rested(DHT_TYPE_DHT22);

    TEST_ASSERT_EQUAL(DHT_ERR_BUSY, dht_read_nb(&sensor));
    TEST_ASSERT_EQUAL(DHT_ERR_NONE, dht_read(&sensor));
    TEST_ASSERT_EQUAL_UINT16(6520U, sensor.data.humidity);
    TEST_ASSERT_EQUAL_UINT32(1U, wakes);
}

/*****************************************************************************************************/
/**
 * @brief A read started before the rest is over waits for it within the read.
 */
static void test_read_nb_waits_for_the_rest(void)
{
    dht_err_t err;

    init_rested(DHT_TYPE_DHT22);
    TEST_ASSERT_EQUAL(DHT_ERR_NONE, dht_read(&sensor));

    TEST_ASSERT_EQUAL(DHT_ERR_BUSY, dht_read_nb(&sensor));
    TEST_ASSERT_FALSE(host_low);

    do
    {
        osal_pause();
        err = dht_read_nb(&sensor);
    }
    while (err == DHT_ERR_BUSY);

    TEST_ASSERT_EQUAL(DHT_ERR_NONE, err);
    TEST_ASSERT_EQUAL_UINT32(2U, wakes);
}

/*****************************************************************************************************/
/**
 * @brief A loop that comes back every 30 ms holds a DHT22 too long, and it does not answer.
 */
static void test_a_slow_loop_holds_a_dht22_too_long(void)
{
    dht_err_t err;

    init_rested(DHT_TYPE_DHT22);

    while ((err = dht_read_nb(&sensor)) == DHT_ERR_BUSY)
    {
        now += 30U * MS;
    }

    TEST_ASSERT_EQUAL(DHT_ERR_NO_DEVICE, err);
    TEST_ASSERT_EQUAL_UINT32(1U, long_holds);
    long_holds = 0U;
}

/*****************************************************************************************************/
/**
 * @brief Any timer clock does, wherever its counter is, and across its wrap.
 */
static void any_clock(void)
{
    static const uint32_t clocks[] = {1U, 8U, 16U, 48U, 72U, 170U, 275U, 550U};
    size_t                i;
    uint32_t              offset;

    for (i = 0U; i < (sizeof(clocks) / sizeof(clocks[0])); i++)
    {
        for (offset = 0U; offset < 0x10000U; offset += 0x1111U)
        {
            setUp();
            rtos         = (offset & 1U) != 0U;
            clock_mhz    = clocks[i];
            count_offset = offset;
            dht22_says(999U, -399);
            init_rested(DHT_TYPE_DHT22);

            TEST_ASSERT_EQUAL(DHT_ERR_NONE, dht_read(&sensor));
            TEST_ASSERT_EQUAL_UINT16(9990U, sensor.data.humidity);
            TEST_ASSERT_EQUAL_INT16(-3990, sensor.data.temperature);
            tearDown();
        }
    }
}

static void test_any_clock(void)
{
    any_clock();
}

/*****************************************************************************************************/
/**
 * @brief A noise edge after the answer, before the library looks, changes nothing.
 */
static void test_a_glitch_after_the_answer(void)
{
    glitch = true;
    init_rested(DHT_TYPE_DHT22);

    TEST_ASSERT_EQUAL(DHT_ERR_BUSY, dht_read_nb(&sensor));
    now += 3U * MS;
    TEST_ASSERT_EQUAL(DHT_ERR_BUSY, dht_read_nb(&sensor));
    TEST_ASSERT_FALSE(host_low);

    /* The whole answer, 5 ms at most, and the noise after it, all before the
       library looks again. */
    now += 6U * MS;
    fire_due();
    TEST_ASSERT_EQUAL_UINT32(2U + 84U + 2U, irqs);

    TEST_ASSERT_EQUAL(DHT_ERR_NONE, dht_read_nb(&sensor));
    TEST_ASSERT_EQUAL_UINT16(6520U, sensor.data.humidity);
    TEST_ASSERT_EQUAL_INT16(3510, sensor.data.temperature);
}

/*****************************************************************************************************/
/**
 * @brief An edge before init, with the EXTI already on, touches nothing.
 */
static void test_an_edge_before_init(void)
{
    exti = true;
    set_line(false, true);
    set_line(false, false);

    TEST_ASSERT_EQUAL_UINT32(2U, irqs);
    TEST_ASSERT_EQUAL_UINT8(0U, sensor.priv.falls);
    TEST_ASSERT_EQUAL_UINT16(0U, sensor.priv.rise);
    TEST_ASSERT_EQUAL_UINT16(0U, sensor.priv.fall);
}

/*****************************************************************************************************/
/**
 * @brief The library's own edges, the hold and the letting go, count for nothing.
 */
static void test_its_own_edges(void)
{
    init_rested(DHT_TYPE_DHT22);

    TEST_ASSERT_EQUAL(DHT_ERR_NONE, dht_read(&sensor));
    TEST_ASSERT_EQUAL(DHT_ERR_NONE, dht_read(&sensor));

    /* Two of its own and the sensor's 84, each read. The sensor lets go 50 us
       after the edge the library waits for. */
    now += MS;
    fire_due();
    TEST_ASSERT_EQUAL_UINT32(2U * (2U + 84U), irqs);
}

/*****************************************************************************************************/
/**
 * @brief Every pointer argument is checked by assert_param, before anything is touched.
 */
static void test_null_pointers_are_caught_by_assert(void)
{
    volatile int call;

    init_rested(DHT_TYPE_DHT22);
    tim.PSC         = 7U;
    assert_expected = true;

    for (call = 0; call < NULL_CALLS; call++)
    {
        if (setjmp(assert_jump) == 0)
        {
            switch (call)
            {
                case 0: (void)dht_init(NULL, &htim, &port, GPIO_PIN_5, DHT_TYPE_DHT22); break;
                case 1: (void)dht_init(&sensor, NULL, &port, GPIO_PIN_5, DHT_TYPE_DHT22); break;
                case 2: (void)dht_init(&sensor, &htim, NULL, GPIO_PIN_5, DHT_TYPE_DHT22); break;
                case 3: (void)dht_read(NULL); break;
                case 4: (void)dht_read_nb(NULL); break;
                default: dht_irq(NULL); break;
            }

            TEST_FAIL_MESSAGE("a NULL went through");
        }
    }

    TEST_ASSERT_EQUAL_UINT32(NULL_CALLS, asserts);
    TEST_ASSERT_EQUAL_UINT32(7U, tim.PSC);
    TEST_ASSERT_EQUAL_PTR(&htim, sensor.priv.htim);
    TEST_ASSERT_EQUAL_UINT32(0U, wakes);
}

/*
 * ****************************************************************************************************
 * Main
 * ****************************************************************************************************
*/

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_init_starts_the_timer_and_listens);
    RUN_TEST(test_init_refuses_a_type_that_is_not_one);
    RUN_TEST(test_dht22_reads);
    RUN_TEST(test_dht22_reads_below_zero);
    RUN_TEST(test_dht11_reads);
    RUN_TEST(test_a_wrong_checksum_keeps_the_values);
    RUN_TEST(test_no_sensor);
    RUN_TEST(test_init_again_mid_job);
    RUN_TEST(test_an_answer_cut_short);
    RUN_TEST(test_power_up);
    RUN_TEST(test_back_to_back);
    RUN_TEST(test_read_nb_moves_the_read_on);
    RUN_TEST(test_read_ends_a_read_nb_under_way);
    RUN_TEST(test_read_nb_waits_for_the_rest);
    RUN_TEST(test_a_slow_loop_holds_a_dht22_too_long);
    RUN_TEST(test_any_clock);
    RUN_TEST(test_a_glitch_after_the_answer);
    RUN_TEST(test_an_edge_before_init);
    RUN_TEST(test_its_own_edges);
    RUN_TEST(test_null_pointers_are_caught_by_assert);
    return UNITY_END();
}
