#!/usr/bin/env python3
"""Remote control of the voltmeter for scripts and AI agents (docs/AGENT_GUIDE.md).

  python tools/probe.py "SET 2=HIGH 3=IN; READ; SET 2=LOW; READ"

Prints one line of JSON per argument. Needs pyserial and firmware 0.9.0. The port is
opened without resetting the board; do not use other serial monitors, most of them
reset it.
"""

import argparse
import json
import random
import sys
import time

import serial
from serial.tools import list_ports


class ProbeError(RuntimeError):
    pass


class NoAnswer(ProbeError):
    pass


def find_port() -> str:
    ports = [p.device for p in list_ports.comports() if p.vid == 0x0403]
    if len(ports) != 1:
        raise ProbeError(f"{len(ports)} FTDI adapters found ({', '.join(ports)}), give the port")
    return ports[0]


class Probe:
    def __init__(self, port: str | None = None) -> None:
        self.port = serial.Serial(None, 115200, timeout=0.05)
        self.port.port = port or find_port()
        self.port.dtr = False  # DTR and RTS would reset the board
        self.port.rts = False
        self.port.open()
        self._id = random.randrange(1, 1_000_000)
        self._wait_until_ready()

    def _wait_until_ready(self) -> None:
        """A command sent while the board starts is lost, so ask until it answers."""
        for _ in range(16):
            try:
                self.command("ID", timeout=0.5)
                return
            except NoAnswer:
                pass
        self.close()
        raise NoAnswer("no answer; is the board on, and its firmware 0.9.0 or newer?")

    def command(self, line: str, timeout: float = 20) -> dict:
        """Sends one line and returns the answer; raises ProbeError when it is refused."""
        if not line.isascii() or "\n" in line or len(line) > 480:
            raise ProbeError("a command is one line of ASCII, at most 480 characters")
        self._id += 1
        self.port.write(f":#{self._id} {line}\n".encode())
        data = b""
        end = time.monotonic() + timeout
        while time.monotonic() < end:
            data += self.port.read(max(1, self.port.in_waiting))
            *lines, data = data.split(b"\n")
            for raw in lines:
                try:
                    answer = json.loads(raw)
                except ValueError:
                    continue  # log output
                # The driver may repeat old data after the port is reopened.
                if isinstance(answer, dict) and answer.get("id") == self._id:
                    if not answer["ok"]:
                        raise ProbeError(answer["error"])
                    return answer
        raise NoAnswer(f"no answer within {timeout} s; the command may have been executed")

    def close(self) -> None:
        self.port.close()

    def __enter__(self) -> "Probe":
        return self

    def __exit__(self, *_) -> None:
        self.close()


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("commands", nargs="+", help='for example "READ"')
    parser.add_argument("--port", help="default: the only FTDI adapter")
    args = parser.parse_args()
    try:
        with Probe(args.port) as probe:
            for line in args.commands:
                print(json.dumps(probe.command(line)), flush=True)
    except (ProbeError, serial.SerialException) as error:
        print(json.dumps({"ok": False, "error": str(error)}))
        sys.exit(1)


if __name__ == "__main__":
    main()
