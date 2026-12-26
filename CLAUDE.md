# CLAUDE.md

6-channel DC voltmeter. One board: `main_board_v1.12` (ESP32-WROVER, ILI9341 320×240, 3 buttons), no add-on modules. Wi-Fi and the SD card are used only for firmware updates. The gear hobbing controller (`esp32_gear_hobbing`) uses the same board. User documentation is in `README.md`.

- **Version:** `src/version.h` → `FW_VERSION_STRING`.
- **Language:** everything in the repository is English: code, comments, docs, on-screen text (labels in UPPER CASE).

## Build, flash, test

```powershell
powershell -ExecutionPolicy Bypass -File tools\build.ps1 -Port COM8   # without -Port: build only
python tools\hmi.py "o#oo#v" --shot screen.png   # keys, two screenshots, print readings
python tools\hmi.py "S..#" --shot sim.png         # the same with simulated signals
```

- Arduino ESP32 core 3.3.7, board "ESP32 Wrover Module". Build files go to `%TEMP%\voltmeter_build`.
- **SD card update** (`fwupdate.*`): the build also writes `build\voltmeter_v<a>_<b>_<c>.bin`. Copy it to the root of a FAT32 card, insert it, power up, OK = UPDATE. The newest version on the card is offered, also when it is older than the running one; after an update the file is renamed to `.bak`. The name differs from the gear hobbing `fw_v*.bin` on purpose. Needs the partition scheme "Default 4MB with spiffs" (the default). Tested with the files in a flash file system instead of the card (damaged file, version order, install, restart) and with a real card.
- **Wi-Fi update** (`netupdate.*`): menu row WI-FI UPDATE restarts the board into a mode of its own (ADC2 and Wi-Fi exclude each other), selected by a flag in RTC memory, before the sampling starts. The display shows the address and a four-digit code for `POST /update?code=&name=&size=`; the code, the name `voltmeter_v*.bin` and the size are checked before the flash is touched, `Update.end()` verifies the image. The network is chosen and the password typed on the device (three buttons: character set, then character; long OK goes back), or set with `hmi.py --wifi SSID PASSWORD`; it is stored in NVS, unencrypted, and from the device only after a successful connection. Never put a real network into the repository. The board does not answer the serial port during an upload. Tested from a browser (install) and with curl: wrong code, lock after five, wrong name, damaged and interrupted upload, install; network selection, wrong password and correction on the device. The first start without a saved network was not tried.
- The firmware fills 92 % of the 1.25 MB OTA slot because of Wi-Fi. If it gets too big: the spiffs partition is unused, but a new partition table needs one upload over USB.
- `hmi.py` finds an FTDI adapter (VID 0403) by itself; otherwise give `--port`.
- `hmi.py` presses buttons (u/d/o/l), saves screenshots and reports crashes over serial (needs pyserial, Pillow). Protocol: `src/debug_serial.h`. Do everything in one call: opening the port can reset the board, and right after closing and reopening it the FTDI driver can return stale data (.NET `SerialPort` hangs on this).
- **Remote control** (`remote.*`, `tools/probe.py`, `docs/AGENT_GUIDE.md`): `:<command>` lines let a program or AI agent set and read all channels; one line of JSON answers. This is what the instrument was built for: reverse engineering boards (ESCs) with six fixed probes. A session never writes to NVS and releases all channels on STOP, OK or timeout. After it outputs and pairs stay off. `probe.py` opens the port with DTR and RTS off, which does not reset the board (13 opens, one killed program); this matters because CH6 stays connected. `execute()` blocks the loop task, so the display pauses. Tested on the bare board: levels at the pins, refused lines, timeout, OK, killed program. OK during a WAIT was not tried.
- `O<ch> <signal> <Hz> <duty>` over serial drives a channel in the OUTPUT view.
- Calibration: `python tools\hmi.py "v" --cal <ch> <ratio> <offset mV>` (repeatable) stores RATIO and OFFSET.
- The ROM boot messages (`rst:`, `boot:`) are missing because the CH3 divider holds GPIO15 LOW; this is harmless.
- `S` replaces the ADC with test signals so the views can be checked without wiring; cards show SIM. Off after a reset.
- The sketch file must have the same name as the folder (`Esp32_voltmeter.ino`).

## Channels

The table is `Pins::INPUTS` in `src/pins.h`; the main screen has 6 cards (3 x 2).

| CH | GPIO | Connector | ADC | Note |
|---|---|---|---|---|
| 1 | 35 | IDC 10 | 1 | |
| 2 | 27 | IDC 7 | 2 | also CN1-CN3 pin 3 |
| 3 | 15 | IDC 9 | 2 | also CN1-CN3 pin 4 |
| 4 | 4 | IDC 11 | 2 | buzzer block (R6, Q1, BZ1) is not populated and must stay so |
| 5 | 2 | IDC 12 | 2 | strap: must be LOW or open while flashing over USB |
| 6 | 12 | IDC 8 | 2 | **strap: must be HIGH or open at every reset**, see below; has its own input circuit |

IDC power pins: 1, 2 GND; 3, 4 12V; 5, 6 3V3. GND is common to all channels.

**Input circuit** (external, drawing: `docs/images/input_circuit.svg`): 8.2k (R1) from the outside to the pin, two 1N4148 to GND and 3.3 V, and

- CH1-CH5: 1k (R2) from the pin to GND, 15k (R3) from the pin to 3.3 V, capacitor to GND: 2.2 nF on CH1, 22 nF on the others. R3 lifts 0 V outside into the ADC range. For at most 22 V. RATIO is 9.747 calculated, 9.63 to 9.86 calibrated on the first unit. OFFSET is -185 mV calculated, -199 (CH1) and about -220 mV measured; the rest is ADC error. The values of the first unit are the defaults in `pins.h`; on a second unit, uncalibrated, CH1 and CH4 on one wire at 1.2 V agreed within 0.06 V. An open input reads about 0.2 V. After calibration at 0 and 12 V all five read within 0.25 % at 20 V. Values stored in the NVS of a board override the defaults.
- CH6: no R2 and no R3, 22 nF to 3.3 V. With the module pull-up it measures about 0-2.9 V outside; the default RATIO 1.82 / OFFSET -1487 mV is calculated, not measured. An open input reads OVER.

The pin must stay within 0-3.3 V.

**Range:** 12 dB attenuation, about 0.14-3.1 V at the pin; best accuracy 0.15-2.45 V. Below or above, the main screen shows LOW / OVER and the channel screen `<` / `>`. For higher voltages fit a divider and set RATIO.

### GPIO12 (CH6)

The WROVER on this board has 1.8 V flash and pulls GPIO12 HIGH with about 10k (measured) to select 1.8 V at reset; the eFuse does not force the voltage. If it is LOW at reset, the flash and PSRAM get 3.3 V. So no pull-down, no capacitor to GND, and nothing connected to CH6 at power-up, reset or flashing. The board does boot with GPIO12 LOW (happened once with 1k to GND fitted, pin at 0.5 V), so booting proves nothing: check that `v` shows GPIO12 HIGH, or `esptool flash-id` says "1.8V".

### Pins that must not become channels

- GPIO25 (H1 pin 2): SD MISO.
- GPIO16/17: PSRAM.
- GPIO5, 18, 19, 21, 22, 23: no ADC.
- GPIO34, 36, 39: buttons, with 10k pull-ups on the board. ADC1 capable, so they are the way to more channels if the buttons and pull-ups are given up.
- GPIO13, 26, 32, 33: display.
- GPIO14: SD CS, output, held HIGH. Never pull it to GND.

## Behaviour

- **Main screen:** 6 cards, each drawn in the view chosen for that channel. UP/DOWN select, OK opens the channel menu, long OK is HOLD.
- **Channel menu:** FULL SCREEN, VIEW (DIGITAL, ANALOG, SCOPE, LOGIC PROBE, CONTINUITY, DIODE TEST, OUTPUT), COLOR (8 colours), NOW/MIN/MAX, RATIO, OFFSET, and for the scope TIME / DIV and SCOPE RANGE (FULL or AUTO).
- **Full screen:** UP/DOWN change the time base of a scope, otherwise the channel; OK goes to the menu.
- **Scale:** every view shows both ends: 0 and the full scale, which is the voltage for 3.0 V at the pin rounded **down** to a nice number (x1: 3 V, x9.34: 25 V), so it never promises more than can be measured (about 3.1 V × RATIO). Above it the tag OVER appears. With SCOPE RANGE = AUTO the scope shows the ends of its visible range instead.
- **Continuity / diode test** take two channels: the one where the view is chosen is +, then the menu asks for the - channel; both cards show the same. Leaving the view on one of them frees the other (back to DIGITAL). See below.
- **Output** (CH2-CH6; GPIO35 has no output driver): SIGNAL is OFF, LOW, HIGH, SQUARE (50 %) or PWM, 1 Hz - 20 kHz, 1-99 %, all channels independent (`output.*`, LEDC). FREQUENCY and DUTY act while they are edited, SIGNAL on SAVE. After a reset every signal is OFF; frequency and duty are stored. The output has 8.2k in series, so it drives logic inputs, not loads. HOLD does not stop it.
- **HOLD** also freezes the waveforms, so a held trace can still be zoomed in time.
- **Logic probe:** LOW < 0.8 V, HIGH > 2.0 V after RATIO; counts every rising edge.

## Continuity and diode test

3.3 V (+ pin as output) → 8.2k → part → 8.2k → divider of the - channel; at most about 180 uA. The - channel reads the voltage at its own terminal with its normal calibration, the current follows from its input resistance (9.14k to 0.206 V). Constants in `meter.cpp`.

- +: CH2-CH6 (GPIO35 has no output driver). -: CH1-CH5 with RATIO within 5 % of the default (CH6 has no divider).
- ZERO (probes shorted) stores the terminal voltage per - channel, nominal 1.78 V, measured 1.780 V on CH2+ / CH4-. It takes the real drive voltage into account. Without it the cards show NO ZERO.
- Limits: noise of roughly 0.02 V, so a few hundred ohms cannot be told from a short, hence CLOSED below 1 kOhm. Diode voltages are lower than on a multimeter (about 1 mA there).
- Pins are set up in `Meter::start()`, after `Adc::begin()`, which resets them.
- Checked on the board: shorted probes; a 1N4007 reads 0.484 V at 144 uA (0.56 V on the multimeter, which uses more current), reversed OL; 2.198 kOhm reads 2.2 kOhm (scatter about 2.1 - 2.2). Only the pair CH2+ / CH4- was tried.

## Sampling

| | CH1 | CH2-CH6 |
|---|---|---|
| How | ADC1, continuous DMA | ADC2, one conversion per 80 us timer interrupt |
| Rate | 100 kS/s | 2.5 kS/s each |
| Useful signals | up to about 10 kHz | up to about 500 Hz |
| Scope | 100 us - 10 ms/div | 5 - 50 ms/div |

- Five outputs at 20 kHz do not cost samples; frequency and duty were measured at the pins (without the capacitors). With the input circuits, CH2 driving CH1: 1, 5, 10 and 20 kHz read exactly, PWM 10 / 90 % gives 9.9 / 89.9 % (from the averages). One channel loads another to 0.09 V LOW and 1.77 V HIGH, which is below the 2.0 V HIGH level of the logic probe.
- The ADC gives single wrong samples (2-4 %, up to about 80 mV at the pin, 0.8 V outside). `wave.cpp` ignores them for the levels and takes the median period; before that, small signals on CH1 showed wrong frequencies. An edge during a conversion makes the ADC read 0 (`95 95 0 252`), which is repaired. No frequency is given when short pulses may have been missed. 0.9.1 measured on the second unit, CH2 driving CH1 at 1.2 V: 50 Hz - 10 kHz right within 2 %, but 16 kHz with short pulses or gaps sometimes read 4 kHz. 0.9.2 fixes most of that in tests on the PC with 384 waves recorded from the device (55 wrong before, 14 after); on the device 5 of 270 readings were wrong instead of 14, all with pulses or gaps of at most 10 %, and 16 kHz at 25-75 % was always right. `duty` is unreliable for such short pulses.
- Averages are over 40 ms (two 50 Hz periods).
- The ESP32 delivers DMA samples in swapped pairs (`s[i ^ 1]`).
- The display traffic couples into the channels, most into CH1 (2 Vpp after the divider, and it shifts the average). Hence the weakest drive strength on the display lines (`board.cpp`), and `captureQuiet()` in `app.cpp`: CH1 waveforms come from a 40 ms pause after drawing (not at 5 and 10 ms/div, where the window is longer). Any change to the display lines needs a new OFFSET.
- Measured with square waves made on the board: ADC1 DMA and ADC2 do not disturb each other; 250 Hz and 500 Hz read correctly.
- The input RC limits the bandwidth: 100 nF behind 10k cuts at 160 Hz. CH1 needs 1 nF or nothing.

## Architecture (`src/`)

Core 0 samples, core 1 (`App::run()`, the loop task) draws. The main screen takes about 170 ms to draw.

| Module | Role |
|---|---|
| `pins.h` | Pin map and channel table |
| `adc.*` | Sampling, ring buffers, block averages, pulse counters, eFuse Vref calibration, simulation |
| `wave.*` | Frequency, duty, trigger, scope trace (plain C++) |
| `meter.*` | Volts = (pin mV + offset) / 1000 × ratio, min/max, channel settings in NVS (namespace `voltmeter`, keys: a letter + GPIO number) |
| `fwupdate.*` | Firmware update from the SD card at power-up |
| `netupdate.*` | Firmware update from a browser over Wi-Fi, a mode of its own |
| `remote.*` | Remote control protocol: parser, session, measurements as JSON |
| `output.*` | Output signals; every channel has an LEDC timer of its own |
| `app.*` | Screens, menu, formatting |
| `gui.*`, `display.*`, `stencilgfx/` | Drawing. Font atlas generated by `tools/generate_a4_fonts.py` from the Google Fonts Inter variable TTF |
| `buttons.*` | UP 36 / OK 39 / DOWN 34, scanned in an own task because drawing blocks the loop |
| `debug_serial.*` | Serial test hooks |

## Pitfalls

- The SD card is mounted only in `FwUpdate::run()`, before the sampling starts. Without a card this delays the start by 1 s.
- LEDC: few duty bits (10) keep the clock divider large. With the maximum number of bits the frequency was 0.16 % off.
- All channels except CH1 are on ADC2, which does not work together with Wi-Fi.
- Core 0 must keep idle time, or the task watchdog resets the board after 5 s. Never busy-wait there, and do not wait for ADC2 conversions in a task: PSRAM traffic of the display stalls it for milliseconds.
- `onTick` and `push` in `adc.cpp` run in an interrupt: IRAM, no float.
- After `Adc::begin()` the interrupt owns ADC2; do not call `analogRead` or the oneshot driver.
- The loop task needs a 32 KiB stack for the rasterizer (`SET_LOOP_TASK_STACK_SIZE`).
- Open inputs float: they show meaningless values, follow their neighbours, and pick up noise from the display. This is normal.
- Say clearly when a change has not been tried on the board.
