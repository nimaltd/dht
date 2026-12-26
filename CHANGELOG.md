# Changelog

The format follows [Keep a Changelog](https://keepachangelog.com/en/1.1.0/),
and this project follows [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## [3.0.0] - 2026-12-17

Written anew. The [README](README.md) lists every old call with its new one, under
"Coming from version 2".

### Changed

- **The timer's clock is not needed.** A bit is read by comparing its high with the
  low before it, so `dht_init()` sets the timer running as fast as its clock goes,
  and works at any clock from 1 to 550 MHz. `DHT_init()` took the clock in MHz.
- **The sensor's rest is kept by the library**: 1 second between two reads of a
  DHT11, 2 of the others, and the same after power up. A read that comes too soon
  waits for it.
- **`dht_read_nb()` reads a step at a time**: called on every pass of the loop, it
  returns `DHT_ERR_BUSY` until the read is done, then the result, and the call after
  starts the next read. `dht_read()` waits through osal, so with an RTOS the other
  threads run. The RTOS is set in `osal_config.h`, and `dhtConf.h` is gone.
- **Two types, by how the sensor talks.** `DHT_TYPE_DHT22` is for the DHT22, DHT21,
  AM2301, AM2302 and AM2305, and `DHT_TYPE_DHT11` for the DHT11.
- The values are whole numbers in hundredths, `temperature` and `humidity`, and not
  `float`.
- Errors are a `dht_err_t`, not a `bool`: no sensor and a damaged answer are told
  apart.
- The bits are taken as they come, with no buffer of 84 bytes in every handle. A
  handle is 48 bytes.
- **What the handle holds is in groups**: the last reading in `data`, so
  `dht.data.temperature`, and what the library keeps for itself in `priv`.
- The licence is Apache 2.0. It was GPL 3.

### Fixed

- **A DHT22 set up as `DHT_Type_DHT22` never read.** Only the DHT21, AM2301 and
  AM2305 names were.
- **Two sensors could not share a timer**: every read set its counter to 0.
- **`DHT_init()` waited 2 seconds from power up**, also for a DHT11, and with no RTOS
  it held `main()` that long.
- **A read could start before the sensor's rest was over**, and get the old reading.
- A DHT11 below 0 degrees, on the parts that go there, read as a positive number.
- The tenths of a DHT11's humidity were dropped.

### Removed

- `DHT_Type_DHT12`. Version 2 had the name and refused to read one.

DHT11 support came first from [eaz-sudo](https://github.com/eaz-sudo) in pull
request #2, and is written anew here.
