# Using the voltmeter from a program or an AI agent

The instrument has six probes. A person connects them once; the program then decides over the serial
port which probe is an input or an output, and measures all of them with one command. Typical use:
finding out which pin of a processor drives or measures what on an unknown board.

Needs firmware 0.9.0 and Python with `pyserial`.

```powershell
python tools/probe.py "SET 2=HIGH 3=IN; WAIT 20; READ" "STOP"
```

```python
import sys; sys.path.insert(0, "tools")
from probe import Probe
with Probe() as p:                       # the only FTDI adapter, or Probe("COM8")
    answer = p.command("SET 2=HIGH; READ 50; SET 2=LOW; READ 50")
    print(answer["reads"][0]["ch"][0]["v"])
```

## Rules for the agent

1. **Ask the user** what each probe is connected to, that the grounds are connected, and whether it is
   safe to drive the circuit. On motor controllers: motor removed or free to turn, no propeller, supply
   with a current limit.
2. **Measure before driving.** Start with `READ`. Drive only points that you know to be logic inputs,
   never a supply, a gate, a motor phase or a pin that something else drives.
3. **Never reset or flash the board** while probe 6 is connected: a LOW level on it at reset puts 3.3 V
   on the 1.8 V flash. Use `probe.py`, which opens the port without a reset; most serial monitors do reset
   the board. If a reset is needed, ask the user to disconnect probe 6 first.
4. Send `STOP` when finished. If the user presses OK on the device, everything is released and `SET` is
   refused: ask before you send `START`.

## Limits

| | Probe 1 | Probes 2-5 | Probe 6 |
|---|---|---|---|
| Range against GND | 0 to about 25 V | 0 to about 25 V | 0 to about 2.9 V |
| Output | no | yes | yes |
| Samples per second | 100 000 | 2 500 | 2 500 |
| Frequency | right up to about 20 kHz | right only up to about 1 kHz | as 2-5 |

- **Do not exceed 22 V.** A high-side gate is about 10-12 V above the battery voltage.
- `ID` tells the exact range (`max_v`) and connector pin of every probe.
- Faster signals show a wrong, lower frequency (alias). On probes 2-6 the field is therefore called
  `hz_maybe_alias`: use it only when the signal is known to be slow. `v` stays usable for fast signals,
  because it is the average of many samples, `duty` roughly; `min` and `max` too, but the input
  capacitors flatten fast signals: on probes 2-5 (22 nF) from some kHz, on probe 1 (2.2 nF) from some 10 kHz.
- To measure a PWM frequency, connect probe 1 to it. `hz` is missing when pulses or gaps may have
  been missed: shorter than 25 us and less than 15 % of the period on probe 1, 1 ms on the others. `duty` is
  then not reliable either (5 % at 16 kHz has read 92 %): compare `v` instead, and choose an operating point
  nearer to 50 %. At 10-20 kHz `duty` can be off by 10-20 points at small swings. Rarely `hz` is a fraction of
  the real value (a half or a quarter), mostly with short pulses, below 2 V of swing or above 25 kHz: read
  three times and use it only when it repeats.
- Not suitable for dead times, phase relations of fast signals or serial data: use a logic analyser.
- The probes are not sampled at the same instant; `t_ms` is the time of the whole reading.
- **Inputs load the circuit** with about 9 kOhm, and pull an unconnected point to about 0.2 V. A weakly
  driven point (an internal pull-up of 40 kOhm) reads much too low. Probe 6 is pulled up instead.
- **Outputs are weak:** 0 or 3.3 V through 8.2 kOhm. Another probe on the same wire loads it to about
  1.8 V at HIGH, less than some 3.3 V logic needs. Outputs cannot drive loads, and the pin of a circuit
  that is stronger wins. An output does not measure its own wire.

## Commands

One line is `:` + command + newline (115200 baud, ASCII, at most 500 characters); the answer is one line
of JSON. `probe.py` adds the `:` and a number (`:#17 READ`) that comes back as `id`. Several steps in one
line are separated by `;` and run in order. The whole line is checked first: if anything in it is wrong,
nothing is done. The display does not draw while a line runs.

| Command | Meaning |
|---|---|
| `ID` | Firmware version, and for each probe: connector pin, output possible, rate, range |
| `SET <n>=<mode> ...` | Any number of probes; the others keep their mode. Modes: `IN`, `LOW`, `HIGH`, `SQUARE,<hz>`, `PWM,<hz>,<duty>`; 1-20000 Hz, 1-99 %. `ALL=IN` releases all |
| `READ [ms]` | Measures all probes over 10-700 ms, default 50. Probe 1 uses at most the last 150 ms |
| `WAIT <ms>` | 0-5000 ms; `READ` and `WAIT` together at most 10 s per line |
| `WAVE <n,n..> <samples>` | The latest samples in volts, 2-1000 per probe, 2000 in total |
| `TIMEOUT <s>` | 5-3600 s, default 120. Valid until the session ends |
| `STOP` | Releases all probes and goes back to the settings of the user |
| `START` | Begins a session without `SET`; needed after the user has stopped one |

The first `SET` begins a session: all probes become inputs, then the new modes are applied. The display
shows REMOTE. Without a command for the `TIMEOUT` the session ends and all probes are released, also when
the program has crashed. Nothing is stored in the device.

## Answer

```json
{"id": 17, "ok": true, "up_ms": 51234, "session": true,
 "reads": [{"t_ms": 52, "ch": [
   {"n": 1, "mode": "IN", "v": 1.65, "min": 0.01, "max": 3.31, "duty": 50.0, "hz": 16000.0},
   {"n": 2, "mode": "PWM", "hz": 1000, "duty": 25},
   {"n": 3, "mode": "IN", "v": 0.21, "min": 0.18, "max": 0.24}]}]}
```

- `v` is the average, `min` / `max` the low and high level, in volts. The outermost 2 % of the samples are
  ignored when they are less than about 1.5 V off, because the ADC makes such errors; `WAVE` shows them.
- `duty` appears when the signal moves, as the share of the time above the middle in %, a frequency when
  it is regular. For an output `hz` and `duty` are the settings, not measurements.
- `below_range` / `above_range`: outside the measuring range, the voltage is not valid.
- `simulated`: test signals instead of the probes. Never use such values; the user must restart the device
  (probe 6 disconnected).
- `"ok": false` comes with `error`; the steps before the error may have been executed when the user
  pressed OK. `up_ms` going down means that the board was reset.
- `last_session` tells why the last session ended.

## Finding connections

**Which probe follows an output:** compare the inputs with the output HIGH and LOW, and repeat, so that a
coincidence is not taken for a connection.

```
SET ALL=IN 2=LOW; WAIT 20; READ; SET 2=HIGH; WAIT 20; READ; SET 2=LOW; WAIT 20; READ; SET 2=HIGH; WAIT 20; READ
```

A direct connection changes by about 1.6 V. An input that follows inverted or with another level has a
transistor or driver in between.

**Which line a running firmware uses:** all probes `IN`, `READ 200` in both states (for example motor
stopped and running, or one phase at a time) and compare `v`, `min`, `max` and `duty`.

**A divider or a sense line to an ADC pin:** compare `v` on both sides at two different voltages; a constant
ratio is a divider. Take the 9 kOhm load of the probe into account.

**A floating pin** reads about 0.2 V, exactly like a LOW one. To tell them apart ask the user to connect a
second probe as an output: HIGH moves a floating point to about 1.8 V, but not one that is driven LOW.
