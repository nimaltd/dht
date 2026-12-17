# Contributing

Thanks for wanting to help. Bug reports, fixes and new features are all welcome.
There is no contributor agreement to sign: under section 5 of the Apache Licence
2.0, anything you submit for inclusion is covered by the project's own licence.

## Reporting a bug

Open an issue and include the STM32 you are using, the timer and its clock, the
pin and the priority of its EXTI interrupt, the sensor and its supply, the length
of the wire and the pull up on it, the error value you got back, and the smallest
piece of code that shows the problem. A picture from a logic analyser on the data
line says more than anything else.

## Making a change

1. Add or update a test in `test/test_dht.c` that fails before your change and
   passes after it. The tests have a sensor, a timer and a pin of their own. The
   sensor answers edge by edge, as a real one does, and checks how long the line
   was held low and how long it rested between reads, so the tests see a rule of
   the datasheet broken. If a change cannot be covered by a test, say why in the
   pull request.
2. Run the tests:

   ```bash
   python test/run_tests.py
   ```

   There is one build, since dht has no settings.

3. Match the existing code style. The short version: 4 spaces and no tabs, Allman
   braces, `snake_case`, every file scope name prefixed with `dht_`, a Doxygen
   block on every public function, section banners at 103 columns, and comments
   in plain 7-bit ASCII with no em dashes. A `.clang-format` in the project root
   handles the mechanical parts:

   ```bash
   clang-format -i src/dht.c src/dht.h
   ```

4. Keep the layers apart. `src/dht.h` includes only the standard headers and
   `main.h`, for the HAL's timer, GPIO and `HAL_GetTick()`, and `src/dht.c` adds
   `osal.h` for its one pause. That is what lets the tests replace all of them on
   a PC.

## What CI checks

Every pull request runs two jobs, and both must be green:

- the full test suite on Ubuntu, with `-Wall -Wextra -Wpedantic -Werror -Wundef`
- a cross compile of `src/dht.c` for Cortex-M0, M0+, M4, M7 and M33, and for
  every RTOS osal knows, with the same warning settings

Warnings are errors, so a build that warns will not merge.

## Questions

Open an issue, or reach me at nima.askari@gmail.com.
