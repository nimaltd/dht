# 💧 dht

[![CI](https://github.com/nimaltd/dht/actions/workflows/ci.yml/badge.svg)](https://github.com/nimaltd/dht/actions/workflows/ci.yml)
[![Stars](https://img.shields.io/github/stars/nimaltd/dht?style=social)](https://github.com/nimaltd/dht)
[![License](https://img.shields.io/badge/license-Apache--2.0-blue)](LICENSE.md)

A driver for DHT11 and DHT22 humidity and temperature sensors, and the ones that talk like them, written in C for the STM32 HAL.

One pin and one timer, read with one call, and every answer checked before you get it. It works on any STM32 family, bare metal or with FreeRTOS or ThreadX.

---

## ✨ What you get

- `dht_read()` wakes the sensor, takes its answer and checks it. `dht_read_nb()` does
  it in the background of your main loop
- DHT11, DHT22, DHT21, AM2301, AM2302 and AM2305
- The rest a sensor needs between two reads, 1 second for a DHT11 and 2 for the
  others, is kept for you, and so is the one after power up. A read that comes too
  soon waits for it, and never gets the reading before
- Any pin with its EXTI, and any timer at any clock. A bit is read by comparing its
  high with the low before it, so there is no prescaler to work out, and sensors on
  other pins can share the timer
- Values are whole numbers, 2437 for 24.37 degrees and 4510 for 45.10 %, so nothing
  needs floating point
- No configuration file. There is nothing to set
- Small: 750 bytes of flash and 48 bytes of RAM for each sensor
- Unit tested on every commit, against a sensor of the tests' own that keeps every
  time of the datasheets

---

## 📁 Layout

```
src/    dht.h, dht.c, dht_version.h
test/   host unit tests, run on a PC
```

Installed into a project, the code keeps its `src/` folder, with the README, changelog and licence files around it. There is no `test/`: the section below about the tests refers to this repository, not to an installed copy.

`dht_version.h` is for code that needs to know the version: `#if DHT_VERSION >= DHT_VERSION_OF(3, 0, 0)`, or `DHT_VERSION_STRING` to print it.

---

## ⚙️ Installing it

[libNIMA](https://github.com/nimaltd/libNIMA) copies the library into your project and adds it to your CMake, STM32CubeIDE, Keil, IAR or Makefile project for you. Your project file is backed up first.

Get it once per machine from [its releases page](https://github.com/nimaltd/libNIMA/releases/latest): the installer for Windows, macOS or Linux, which puts the `libnima` command on your PATH as well.

Then, from the root of your STM32 project:

```bash
libnima nimaltd/dht
```

dht waits through [osal](https://github.com/nimaltd/osal), so libNIMA puts that in first, and asks for its folder like any library. If it is in your project already, it is kept, and nothing is asked.

### From a downloaded zip

Downloaded this repository with **Code**, **Download ZIP**? Give libNIMA the zip in place of `nimaltd/dht`, with no need to unpack it:

```bash
libnima D:/Downloads/dht-main.zip
```

Only the files the library needs are copied into your project, and the zip is left alone. An unpacked folder works the same way. On a machine with no internet, give it osal's as well, so it does not try to fetch it: `libnima D:/Downloads/dht-main.zip D:/Downloads/osal-main.zip`. [libNIMA's README](https://github.com/nimaltd/libNIMA#using-it) has every option, and how to install on a machine with no internet at all.

### Updating, and pinning a version

Run the same command again, and the code is replaced. osal is updated only when dht needs a newer one, and your setting in `osal_config.h` is kept.

By default you get the newest code on `main`. To hold a project on one version, add `--ref` with a commit:

```bash
libnima nimaltd/dht --ref 5bd530f
```

### Or copy the files in by hand

1. Copy `src/dht.h` and `src/dht_version.h` into your project's `Core/Inc`
2. Copy `src/dht.c` into your project's `Core/Src`
3. Copy every header in the `src` folder of [osal](https://github.com/nimaltd/osal) into `Core/Inc`

### Or add the whole repository to a CMake build

If you keep this repository as a submodule rather than installing it:

```cmake
add_subdirectory(osal)     # dht needs it, and links it for you
add_subdirectory(dht)
target_link_libraries(${CMAKE_PROJECT_NAME} nimaltd::dht)
```

`target_link_libraries` has no `PRIVATE` on purpose. CubeMX links your application without one, and CMake refuses to mix the two forms on one target. The RTOS setting comes from `osal/src/osal_config.h`, beside `osal.h`.

The target is INTERFACE, the same kind `libnima` writes: the sources compile as part of your own target, so they find `main.h` and the HAL with your include paths and defines.

---

## 🔌 Wiring and CubeMX

| Sensor pin | Goes to |
|---|---|
| VCC | 3.3 V, or 5 V for a long wire |
| DATA | Any GPIO pin, with a resistor of 4.7k to 10k up to VCC |
| GND | Ground |

A module, the sensor on a small board with three pins, has the resistor on it already. dht keeps the pin's own pull up off, because a 5 V tolerant pin may go over its supply only with it off. So with the sensor on 5 V, use a pin that is 5 V tolerant, FT in your STM32's datasheet. On 3.3 V any pin will do.

In CubeMX the sensor takes one pin and one timer:

1. The pin: **GPIO_EXTIx**, mode **External Interrupt Mode with Rising/Falling edge trigger detection**, **No pull-up and no pull-down**. Then in **NVIC**, enable its **EXTI line interrupt**, at a high priority (see below)
2. A timer: clock source **Internal Clock**. Leave the Prescaler and Counter Period as they are, and its interrupt off: `dht_init()` sets it running freely, as fast as its clock goes. Any timer will do, and sensors on other pins can share it
3. In your code, hand the pin's interrupt on to dht, as in the example below

`dht_irq()` reads the pin to tell a rising edge from a falling one, so it has to run within about 20 us of the edge. Give the EXTI a priority no long interrupt can hold it off from. A late one costs that read, which ends with `DHT_ERR_DATA`, and nothing else.

---

## 🚀 Getting started

One sensor on one pin. This is the whole program:

```c
#include "dht.h"

dht_t room;

void HAL_GPIO_EXTI_Callback(uint16_t GPIO_Pin)
{
    if (GPIO_Pin == DHT_Pin)
    {
        dht_irq(&room);
    }
}

int main(void)
{
    /* ... HAL init, MX_GPIO_Init(), MX_TIM3_Init() ... */

    dht_init(&room, &htim3, DHT_GPIO_Port, DHT_Pin, DHT_TYPE_DHT22);

    while (1)
    {
        /* Waits for the sensor's rest, so this reads every 2 seconds. */
        if (dht_read(&room) == DHT_ERR_NONE)
        {
            show(room.temperature, room.humidity);   /* 2437 is 24.37 C, 4510 is 45.10 % */
        }
    }
}
```

`DHT_Pin` and `DHT_GPIO_Port` are the names CubeMX writes into `main.h` for a pin labelled DHT. Some families, G0, C0, H5, U5 and L5 among them, have no `HAL_GPIO_EXTI_Callback()` but one for each edge, `HAL_GPIO_EXTI_Rising_Callback()` and `HAL_GPIO_EXTI_Falling_Callback()`. Call `dht_irq()` from both.

Every call returns `DHT_ERR_NONE` when it worked, which is 0. So check for it by name: `if (dht_read(...))` would mean "if it failed".

Pick the type by how the sensor talks:

| Type | For |
|---|---|
| `DHT_TYPE_DHT11` | DHT11. A whole degree and a whole percent on most of them, a read every 1 second |
| `DHT_TYPE_DHT22` | DHT22, DHT21, AM2301, AM2302 and AM2305. Tenths of both, a read every 2 seconds |

The values are in hundredths. To print them without floating point:

```c
int t = room.temperature;
int h = room.humidity;

printf("%s%d.%02d C  %d.%02d %%\n", (t < 0) ? "-" : "", abs(t) / 100, abs(t) % 100, h / 100, h % 100);
```

The first read after power up waits until the sensor is ready, 1 or 2 seconds from the start. Each read itself takes 6 ms on a DHT22 and 25 ms on a DHT11.

### Several sensors

One handle for each, each on its own pin, and they can all share the timer:

```c
dht_t inside, outside;

void HAL_GPIO_EXTI_Callback(uint16_t GPIO_Pin)
{
    if (GPIO_Pin == GPIO_PIN_0)
    {
        dht_irq(&inside);
    }
    else if (GPIO_Pin == GPIO_PIN_1)
    {
        dht_irq(&outside);
    }
}

/* In main(), after MX_TIM3_Init(): */
dht_init(&inside, &htim3, GPIOA, GPIO_PIN_0, DHT_TYPE_DHT22);
dht_init(&outside, &htim3, GPIOA, GPIO_PIN_1, DHT_TYPE_DHT11);
```

Pins of the same number on two ports, PA0 and PB0, share one EXTI line, and the STM32 can listen on only one of them. Give each sensor a pin number of its own.

### Without waiting

`dht_read()` waits up to 2 seconds for the sensor's rest. `dht_read_nb()` starts the same thing and returns at once, and `dht_process()` moves it on from your main loop:

```c
dht_read_nb(&room);

while (1)
{
    if (!dht_process(&room))
    {
        if (dht_wait(&room) == DHT_ERR_NONE)
        {
            show(room.temperature, room.humidity);
        }

        dht_read_nb(&room);
    }

    /* The rest of your program. */
}
```

- `dht_process()` returns at once: `true` while the job runs, `false` once it has ended
- `dht_wait()` waits until it has ended, and returns how it ended. Called once `dht_process()` has said `false`, it returns at once

While the sensor rests and while its answer comes in, a late `dht_process()` only makes the job end later: the answer comes by interrupt. Once, though, the job holds the line low to wake the sensor, and lets it go on the next call after 1 ms, or 20 ms for a DHT11. A DHT22 that is held more than 20 ms does not answer, so call `dht_process()` at least every 15 ms. Until the job has ended, every other call on that handle gets `DHT_ERR_BUSY`.

### With an RTOS

Set `OSAL_RTOS` in your `osal_config.h`:

| Value | For |
|---|---|
| `OSAL_RTOS_NONE` | Bare metal, no RTOS |
| `OSAL_RTOS_CMSIS_V1` | FreeRTOS through CMSIS-RTOS v1, `cmsis_os.h` |
| `OSAL_RTOS_CMSIS_V2` | FreeRTOS through CMSIS-RTOS v2, `cmsis_os2.h` |
| `OSAL_RTOS_THREADX` | ThreadX, `tx_api.h` |

`dht_read()` then sleeps a tick at a time while the sensor rests and answers, and your other threads run. That also takes care of the 15 ms above, as long as a tick is shorter.

Start the RTOS first. With one set, call every function from a thread, `dht_init()` included, and never from `main()` before the kernel starts. Use a handle from one thread only. Two sensors can be read from two threads, a handle each.

---

## 🧰 API

| Function | What it does |
|---|---|
| `dht_err_t dht_init(dht_t *handle, TIM_HandleTypeDef *htim, GPIO_TypeDef *port, uint16_t pin, dht_type_t type)` | Set up one sensor, and start the timer |
| `dht_err_t dht_read(dht_t *handle)` | Read the sensor, after its rest, into `temperature` and `humidity` |
| `dht_err_t dht_read_nb(dht_t *handle)` | The same as a job: start it and return at once |
| `bool dht_process(dht_t *handle)` | Move the job on. `true` while it runs. Returns at once |
| `dht_err_t dht_wait(dht_t *handle)` | Wait until the job has ended, and return how it ended |
| `void dht_irq(dht_t *handle)` | Hand on the pin's EXTI interrupt |

What a `dht_t` holds for you to read:

| Member | Is |
|---|---|
| `temperature` | Hundredths of a degree Celsius, from the last read that worked, 0 before |
| `humidity` | Hundredths of a percent, from the last read that worked, 0 before |
| `result` | How the last read ended |

| Error | Means |
|---|---|
| `DHT_ERR_NONE` | Done, or from `dht_read_nb()`, started |
| `DHT_ERR_INVALID` | A handle that is not set up, or a type that is not one |
| `DHT_ERR_BUSY` | A `dht_read_nb()` job still runs on this handle |
| `DHT_ERR_NO_DEVICE` | Not one edge came back: no sensor, no pull up, or `dht_irq()` is not called |
| `DHT_ERR_DATA` | An answer came, damaged: edges missing, or a wrong checksum |

Only `dht_irq()` may be called from an interrupt.

A `NULL` pointer is a bug in the calling code, so it is not returned as an error: `assert_param()` stops at it, the way the HAL does. That needs **Enable Full Assert** in CubeMX (Project Manager, Code Generator), which defines `USE_FULL_ASSERT`. Turn it on while developing, and a `NULL` lands in `assert_failed()` with the file and line. Without it, nothing checks.

---

## 🧪 Running the tests

The tests run on your PC, not on hardware. The HAL and osal are replaced by fakes, and the sensor is made up: it answers edge by edge as a real one does, checks that the line was held low as long as its datasheet asks and no longer, and that it rested between reads, and stays quiet when either is wrong. It is read at timer clocks from 1 to 550 MHz, from every place the counter can be. You need cmake and any C compiler, nothing else: [Unity](https://github.com/ThrowTheSwitch/Unity) is vendored into `test/unity/`, so there is nothing to install.

One command does everything:

```bash
python test/run_tests.py
```

It configures, builds and runs the suite, then tells you plainly whether it passed. The RTOS is osal's, with its own tests. Add `--clean` to start from an empty build folder.

If you prefer doing it by hand:

```bash
cmake -S test -B test/build
cmake --build test/build
ctest --test-dir test/build --output-on-failure
```

---

## ⬆️ Coming from version 2

Version 2 is kept as the release [v2.0.1](https://github.com/nimaltd/dht/releases/tag/v2.0.1), for a project that stays on it.

| Was | Is now |
|---|---|
| `DHT_t` | `dht_t` |
| `DHT_init(&dht, DHT_Type_AM2301, &htim, 72, port, pin)` | `dht_init(&dht, &htim, port, pin, DHT_TYPE_DHT22)`. The timer's clock is not needed |
| `DHT_Type_DHT21`, `DHT_Type_DHT22`, `DHT_Type_AM2301`, `DHT_Type_AM2305` | `DHT_TYPE_DHT22` |
| `DHT_Type_DHT11` | `DHT_TYPE_DHT11` |
| `DHT_Type_DHT12` | Not supported. Version 2 had the name and refused to read one |
| `DHT_pinChangeCallBack(&dht)` | `dht_irq(&dht)` |
| `DHT_readData(&dht, &t, &h)`, a `bool` and `float` values | `dht_read(&dht)`, a `dht_err_t`, then `dht.temperature` and `dht.humidity` in hundredths |
| `dht.dataValid` | `dht.result == DHT_ERR_NONE` |
| `dhtConf.h`, `_DHT_USE_FREERTOS` | `OSAL_RTOS` in `osal_config.h` |

Three faults of version 2 may have shaped your code: a DHT22 set up as `DHT_Type_DHT22` never read, every read set the timer's counter to 0, so two sensors could not share it, and `DHT_init()` waited 2 seconds from power up even for a DHT11. The [changelog](CHANGELOG.md) lists all that is fixed.

---

## 🛠️ Troubleshooting

**`DHT_ERR_NO_DEVICE`.** No edge came back. Check the pull up on DATA, then that `HAL_GPIO_EXTI_Callback()` hands the pin on to `dht_irq()`, and that the EXTI line's interrupt is enabled in NVIC. On a family with a callback for each edge, both must call it. With `dht_read_nb()`, a DHT22 held low more than 20 ms does not answer either: call `dht_process()` more often.

**`DHT_ERR_DATA` now and then.** Another interrupt held off `dht_irq()` for more than 20 us, so give the EXTI a higher priority. Or the wire is long for the pull up: try 4.7k, and 5 V for the sensor.

**`DHT_ERR_DATA` every time.** The type is the wrong one, or two sensors share an EXTI line, PA0 and PB0.

**The temperature is a little high.** A sensor next to the MCU or a regulator is warmed by them. Give it some distance, and air.

**A DHT11 reads whole numbers only.** Most of them measure no finer. Those that have tenths send them, and you get them.

---

## 🤝 Contributing

Bug reports and pull requests are welcome. See [CONTRIBUTING.md](CONTRIBUTING.md) for the style rules and how to run the tests. Nothing to sign, just open a pull request.

---

## 💖 Support

I write these libraries in my own time and give them away, because good tools should be easy to get. If this one saved you an afternoon, there are two things that genuinely help:

**⭐ Star the repo.** It costs you one click, it helps other engineers find the library, and it is the main reason I keep going.

**☕ [Buy me a coffee on Ko-fi](https://ko-fi.com/nimaltd).** Any amount is a real motivation to keep writing, documenting and maintaining this work.

[![GitHub](https://img.shields.io/badge/GitHub-Follow-black?style=for-the-badge&logo=github)](https://github.com/NimaLTD)
[![YouTube](https://img.shields.io/badge/YouTube-Subscribe-red?style=for-the-badge&logo=youtube)](https://youtube.com/@nimaltd)
[![Instagram](https://img.shields.io/badge/Instagram-Follow-purple?style=for-the-badge&logo=instagram)](https://instagram.com/github.nimaltd)
[![LinkedIn](https://img.shields.io/badge/LinkedIn-Connect-blue?style=for-the-badge&logo=linkedin)](https://linkedin.com/in/nimaltd)
[![Email](https://img.shields.io/badge/Email-Contact-red?style=for-the-badge&logo=gmail)](mailto:nima.askari@gmail.com)
[![Ko-fi](https://img.shields.io/badge/Ko--fi-Support-orange?style=for-the-badge&logo=ko-fi)](https://ko-fi.com/nimaltd)

---

## 📜 License

Apache License 2.0. See [LICENSE.md](LICENSE.md).

You are free to use this in commercial and closed source products. What the license asks in return is that you keep the copyright notice and pass along the [NOTICE](NOTICE) file, so the credit travels with the code.

The test folder vendors [Unity](https://github.com/ThrowTheSwitch/Unity) under its own MIT license, kept in [test/unity/LICENSE.txt](test/unity/LICENSE.txt). It is only used for testing and is not part of what you flash to a device.
