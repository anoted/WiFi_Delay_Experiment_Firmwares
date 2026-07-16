# Wireless Beacon Delay Experiments - Firmware

ESP-IDF firmware for a series of Wi-Fi beacon-frame timing experiments between
two roles - **Alice** (trigger/initiator) and **Bob** (responder) - used to
study reply-delay/RTT behavior, optionally under RF interference from a third
**Interferer** role. Each set below is a standalone group of ESP-IDF
projects, one project per role, meant to be flashed onto separate boards.

See the `README.md` inside each set's folder for details on that set's
individual firmwares.

## Firmware sets

- **[00-base-reference](00-base-reference/README.md)** - Baseline
  trigger/responder pair. Alice cycles her beacon interval (25-150 ms) and
  Bob replies after a fixed 100 ms delay. Channel 1.
- **[01-delay-on-reply](01-delay-on-reply/README.md)** - Same pair, moved to
  channel 9; Bob's reply delay now auto-ramps from 0-200 ms in 30 ms steps
  every 30 s instead of being fixed.
- **[02-interferer](02-interferer/README.md)** - Adds two standalone
  beacon-flood "Interferer" firmwares (fixed-interval and randomized-interval)
  for RF noise injection, alongside a simplified Alice/Bob pair with a fixed
  30 ms reply delay.
- **[03-interferer-automated](03-interferer-automated/README.md)** - Alice
  embeds a target reply delay for Bob directly in the beacon telemetry and
  sweeps it automatically (0-100 ms in 12.5 ms steps) alongside her own
  beacon-interval cycling, so the delay sweep no longer needs manual
  reflashing of Bob; interferer firmwares gain TX error-checking.

## Flashing with `idf.py`

Prerequisite: ESP-IDF must be installed. **Activate the environment yourself**
(e.g. `. $HOME/esp/esp-idf/export.sh`) before running any commands below -
these instructions assume it's already active in your shell.

Every firmware (e.g. `00-base-reference/Alice - Trigger and Receive`) is its
own standalone ESP-IDF project. For **each** firmware you want to flash:

1. Open a separate terminal.
2. `cd` into that specific project's folder (the one containing its own
   `CMakeLists.txt` and `main/`), individually - do not run `idf.py` from a
   parent or set folder.
3. Set the target chip once per project (defaults are provided for several
   ESP32 variants; `esp32c6` is the one configured out of the box):
   ```
   idf.py set-target esp32c6
   ```
4. Build, flash, and monitor, pointing at the board's serial port:
   ```
   idf.py -p <PORT> build flash monitor
   ```

Repeat this per role/board - e.g. flash `Alice - Trigger and Receive` to one
board and `Bob - Receive and Reply` (or its set-specific variant) to another,
plus any `Interferer - *` firmware to additional boards if the set includes
one.
