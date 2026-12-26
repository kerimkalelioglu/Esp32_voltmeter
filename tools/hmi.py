#!/usr/bin/env python3
"""Drives the voltmeter over USB serial (see src/debug_serial.h).

  python tools/hmi.py "o#oo#v" --shot screen.png

Keys: u d o l = UP, DOWN, OK, OK long    S = toggle simulated signals
      R = reboot    v = print all readings    . = wait 500 ms
      # = screenshot (several are numbered: screen1.png, screen2.png ...)
Needs pyserial and Pillow. Opening the port can reset the board, so do
everything that belongs together in one call.
"""

import argparse
import re
import sys
import time

import serial
from serial.tools import list_ports
from PIL import Image

CRASH = re.compile(rb"Guru Meditation|task_wdt|abort\(\)|assert failed")


def find_port() -> str:
    ports = [p.device for p in list_ports.comports() if p.vid == 0x0403]
    if len(ports) != 1:
        sys.exit(f"{len(ports)} FTDI adapters found, use --port")
    return ports[0]


class Board:
    def __init__(self, port: str) -> None:
        self.port = serial.Serial(None, 115200, timeout=0.05)
        self.port.port = port
        self.port.dtr = False
        self.port.rts = False
        self.port.open()

    def read_until(self, pattern: bytes, seconds: float) -> tuple[re.Match, bytes]:
        data = b""
        end = time.monotonic() + seconds
        while time.monotonic() < end:
            data += self.port.read(4096)
            crash = CRASH.search(data)
            if crash:
                time.sleep(1)
                data += self.port.read(4096)
                sys.exit("BOARD CRASHED:\n" + data[crash.start():].decode("latin-1"))
            match = re.search(pattern, data)
            if match:
                return match, data
        raise TimeoutError(f"no {pattern!r} from the board, got {data[-200:]!r}")

    def values(self, seconds: float = 2) -> str:
        self.port.reset_input_buffer()
        self.port.write(b"v")
        _, data = self.read_until(rb"@@END[^\n]*\n", seconds)
        return data.decode("latin-1").replace("\r", "").strip()

    def wait(self) -> None:
        for _ in range(12):
            try:
                self.values(1)
                return
            except TimeoutError:
                pass
        sys.exit("the board does not answer")

    def screenshot(self, path: str) -> None:
        self.port.reset_input_buffer()
        self.port.write(b"p")
        match, data = self.read_until(rb"@@FRAME (\d+) (\d+) (\d+)\r?\n", 5)
        width, height, size = (int(v) for v in match.groups())
        if width == 0:
            sys.exit("no frame buffer (PSRAM missing)")
        data = data[match.end():]
        end = time.monotonic() + size / 11520 + 3
        while len(data) < size:
            if time.monotonic() > end:
                raise TimeoutError(f"screenshot: {len(data)} of {size} bytes")
            data += self.port.read(size - len(data))
        pixels = bytearray()
        for i in range(0, size, 3):
            c = data[i + 1] | data[i + 2] << 8
            rgb = ((c >> 11) * 255 // 31, (c >> 5 & 63) * 255 // 63, (c & 31) * 255 // 31)
            pixels += bytes(rgb) * data[i]
        Image.frombytes("RGB", (width, height), bytes(pixels)).save(path)
        print("saved", path)


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("keys", nargs="?", default="#")
    parser.add_argument("--port", help="default: the only FTDI adapter")
    parser.add_argument("--shot", default="screen.png")
    parser.add_argument("--cal", nargs=3, action="append", default=[],
                        metavar=("CH", "RATIO", "OFFSET_MV"), help="store a calibration first")
    parser.add_argument("--wifi", nargs=2, metavar=("SSID", "PASSWORD"),
                        help="store the network for the Wi-Fi update first")
    parser.add_argument("--delay", type=float, default=0.3, help="seconds after each key")
    args = parser.parse_args()

    board = Board(args.port or find_port())
    board.wait()
    for calibration in args.cal:
        board.port.reset_input_buffer()
        board.port.write(("C" + " ".join(calibration) + "\n").encode())
        match, _ = board.read_until(rb"@@(CAL|ERR)[^\r\n]*[\r\n]", 3)
        print(match.group().decode().strip())
    if args.wifi:
        board.port.reset_input_buffer()
        board.port.write(("W" + "\t".join(args.wifi) + "\n").encode())
        match, _ = board.read_until(rb"@@(WIFI|ERR)[^\r\n]*[\r\n]", 3)
        print(match.group().decode().strip())
    shots = 0
    for key in args.keys:
        if key == ".":
            time.sleep(0.5)
        elif key == "#":
            shots += 1
            name = args.shot
            if args.keys.count("#") > 1:
                name = re.sub(r"(\.\w+)?$", lambda m: f"{shots}{m.group(1) or '.png'}", name, count=1)
            board.screenshot(name)
        elif key == "v":
            print(board.values())
        elif key == "R":
            board.port.write(b"R")
            time.sleep(1)
            board.wait()
        else:
            board.port.write(key.encode())
            time.sleep(args.delay)
    board.port.close()


if __name__ == "__main__":
    main()
