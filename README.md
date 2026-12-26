# ESP32 Voltmeter

A six-channel bench instrument built on an ESP32 with a 320×240 display and three buttons. Every
channel can be a voltmeter, a small oscilloscope, a logic probe or a signal output, and two channels
together test continuity and diodes. No PC needed.

<p align="center">
  <img src="docs/images/device.jpg" height="330" alt="The instrument from above">
  <img src="docs/images/device_side.jpg" height="330" alt="Power switch and serial connector on the side">
  <img src="docs/images/device_output.jpg" height="330" alt="Channel 2 as a PWM output">
</p>

I built it to let an AI agent help with reverse engineering, for example of a motor controller: connect
the six probes once, and the agent decides over the serial port what to drive and what to measure. See
[Remote control](#remote-control).

![Main screen with six channels](docs/images/main.png)

## Features

| | |
|---|---|
| ![Digital voltmeter](docs/images/digital.png) | ![Analog voltmeter](docs/images/analog.png) |
| **Digital voltmeter** with minimum and maximum | **Analog voltmeter** |
| ![Oscilloscope](docs/images/scope.png) | ![Logic probe](docs/images/logic_probe.png) |
| **Oscilloscope** with trigger, frequency and Vpp | **Logic probe** with frequency, duty and pulse count |
| ![Signal output](docs/images/output.png) | ![Continuity](docs/images/continuity.png) |
| **Output:** LOW, HIGH, square wave or PWM | **Continuity and diode test** between two channels |

(Screenshots marked SIM show the built-in test signals.)

- View and colour are chosen per channel; all six are on one screen, each also full screen
- Range 0 to about 25 V with the input circuit below
- HOLD freezes readings and waveforms
- Remote control over the serial port for scripts and AI agents
- Firmware update from an SD card or from a browser over Wi-Fi

| | CH1 | CH2-CH6 |
|---|---|---|
| Sampling | 100 kS/s | 2.5 kS/s each |
| Useful signals | up to about 10 kHz | up to about 500 Hz |
| Time base | 100 us - 10 ms/div | 5 - 50 ms/div |
| Output | no (GPIO35 is input only) | 1 Hz - 20 kHz, duty 1-99 % |

**Accuracy** of the first unit, after calibration at 0 V and 12 V: within 0.25 % at 20 V
on CH1-CH5, readings scatter by about 0.03 V. This is a hobby instrument with the ADC of the ESP32,
not a calibrated one.

## Safety: read this first

- **Never connect mains voltage.** There is no isolation: all channels share GND with the board, the
  USB port and your PC.
- **GPIO12 (CH6, IDC pin 8) must be open or HIGH at every power-up, reset and firmware update.** On
  WROVER modules with 1.8 V flash this pin selects the flash voltage. If it is LOW at reset, the
  flash and the PSRAM get 3.3 V, which can damage them. The board may still start, so "it boots" does
  not mean it is right. Never fit R2 or a capacitor to GND on this channel.
- Switch the instrument on before you connect a voltage to an input.
- Do not apply a voltage to the probes of the continuity and diode test or to an output.

## Hardware

- **Board:** `main_board_v1.12`, an ESP32-WROVER board with 12 V supply. It was designed for my
  [gear hobbing controller](https://github.com/kerimkalelioglu/esp32_gear_hobbing); Gerber files are
  in [`hardware/pcb`](hardware/pcb). The buzzer (R6, Q1, BZ1) must stay unpopulated, its pin is CH4.
- **Display:** ILI9341 320×240 SPI module with SD card slot
- **USB:** a USB-serial adapter
- **Input circuit:** a small perforated board on the 20-pin IDC connector

Another ESP32 board works if it has the same pins free; the pin map is
[`src/pins.h`](src/pins.h). A module without PSRAM has not been tried.

> **TODO:** schematic and parts list of the main board, photos

### Connections

| Channel | GPIO | IDC pin |
|---|---|---|
| CH1 (fast) | 35 | 10 |
| CH2 | 27 | 7 |
| CH3 | 15 | 9 |
| CH4 | 4 | 11 |
| CH5 | 2 | 12 |
| CH6 | 12 | 8 |

Power on the same connector: pins 1 and 2 GND, **3 and 4 12 V**, 5 and 6 3.3 V.

### Input circuit

![Input circuit](docs/images/input_circuit.svg)

| Part | Per channel | Total |
|---|---|---|
| 8.2k, 1 % (R1) | 1 | 6 |
| 1k, 1 % (R2) | 1, not on CH6 | 5 |
| 15k, 1 % (R3) | 1, not on CH6 | 5 |
| 1N4148 | 2 | 12 |
| 2.2 nF | CH1 | 1 |
| 22 nF | CH2-CH6 | 5 |

R3 lifts 0 V at the input to about 0.2 V at the pin, because the ADC does not see anything below
0.14 V. The diodes protect the pin; the capacitor of CH6 goes to 3.3 V, not to GND.

CH6 has no divider and measures only about 0-2.9 V. It is best used as an output. An open CH6 shows
OVER, open CH1-CH5 show about 0.2 V; both are normal.

## Installation

**From a release:** copy `voltmeter_v<version>.bin` to the root of a FAT32 SD card, insert it and
power the board; it asks before installing. This needs a board that already runs this firmware. The
first time, build and upload over USB.

**Over Wi-Fi:** from firmware 0.8.0 on, 2.4 GHz only.

1. Choose WI-FI UPDATE in any channel menu. The board stops measuring and connects to the saved
   network. The first time, or after pressing WI-FI, it lists the networks in range.
2. To enter the password, choose a character set, then UP / DOWN for the character and OK to add it.
   Hold OK to go back to the list, then CONNECT. The network is saved once the connection works.
3. The display shows an address and a code. Open the address in a browser on the same network, select
   `voltmeter_v<version>.bin` and enter the code.

The password is stored unencrypted in the flash of the board, and the upload is not encrypted either,
so use this only on a network you trust. CH6 must be open, as at every restart. The network can also be
set over USB: `python tools\hmi.py "v" --wifi "network name" "password"`.

**From source:** you need [arduino-cli](https://arduino.github.io/arduino-cli/) and the ESP32 Arduino
core (tested with 3.3.7).

```powershell
powershell -ExecutionPolicy Bypass -File tools\build.ps1 -Port COM8   # your port; without -Port: build only
```

In the Arduino IDE: open `Esp32_voltmeter.ino`, board *ESP32 Wrover Module*, partition scheme
*Default 4MB with spiffs*. The folder must be called `Esp32_voltmeter`, so rename it if you
downloaded a ZIP file.

Disconnect the inputs while uploading: CH5 (GPIO2) must be LOW or open, CH6 open or HIGH.

## Usage

| Button | Main screen | Menu |
|---|---|---|
| UP / DOWN | select a channel | move, change a value (hold for bigger steps) |
| OK | channel menu | select, SAVE |
| OK long | HOLD | HOLD |

- **Continuity / diode test:** on the channel for the + probe choose VIEW → CONTINUITY or DIODE TEST,
  then select the channel for the - probe. + can be CH2-CH6, - can be CH1-CH5. Short the probes once
  and choose ZERO. Below 1 kOhm counts as CLOSED. The test current is at most 0.18 mA, so diodes read
  0.05-0.1 V lower than on most multimeters.
- **Output:** VIEW → OUTPUT, then SIGNAL, FREQUENCY and DUTY. The output is 3.3 V behind 8.2k: enough
  for logic inputs, not for LEDs, relays or motors. After a reset all outputs are off.

### Remote control

One line sets any number of channels, one line of JSON returns all measurements:

```powershell
python tools\probe.py "SET 2=HIGH 3=PWM,1000,25 4=IN; WAIT 20; READ"
```

Point your AI agent to the [agent guide](docs/AGENT_GUIDE.md): it has the commands, the limits and safety
rules, and methods to find connections. Nothing is stored in the device; all channels are released after
STOP, two minutes without a command, or OK on the device. Use only `probe.py` while CH6 is connected,
because many serial programs reset the board when they open the port. Needs pyserial.

### Calibration

The defaults are the values of the first unit, but resistors and ADCs differ. For each of CH1-CH5:

1. Connect the input to GND and change OFFSET AT PIN until it reads 0.
2. Connect a known voltage, 12 V for example, and change RATIO until the reading matches a multimeter.

Over USB the same in one step: `python tools\hmi.py "v" --cal 2 9.788 -218.8` (channel, ratio, offset).

## Development

[`tools/hmi.py`](tools/hmi.py) presses buttons, takes screenshots and prints readings over USB (needs
pyserial and Pillow). The internals, measurements and pitfalls are described in [CLAUDE.md](CLAUDE.md).
The project was developed with Claude Code.

## Project status and support

I built this for my own workshop and share it as it is, in the hope that it is useful to others.
**There is no support or warranty of any kind.** Issues and pull requests are welcome, but I may not
be able to answer or merge them.

## License

Copyright (C) 2026 kerimkalelioglu

- Software (everything outside `hardware/`): [GNU GPL v3.0](LICENSE)
- Hardware designs in `hardware/`: [CERN-OHL-S v2](hardware/LICENSE)

Both are reciprocal licences: you may use, modify and sell this work, but if you distribute a modified
version you must publish its source or design files under the same licence.

Third-party components (vector renderer, Inter font) are listed in
[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
