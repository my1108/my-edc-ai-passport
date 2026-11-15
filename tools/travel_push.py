#!/usr/bin/env python3
"""Send a trip.json to an AI Passport over its USB serial console.

This is the development stand-in for the phone companion: it delivers the same
bytes the companion will later send over BLE, and the firmware then validates,
saves, and shows them (docs/travel.md). Needs pyserial, which every ESP-IDF
environment already has.

    python tools/travel_push.py COM5 main/travel_sample_trip.json
    python tools/travel_push.py /dev/ttyACM0 my_trip.json
"""

from __future__ import annotations

import argparse
import base64
import json
import sys
import time
from pathlib import Path

MAX_BYTES = 24 * 1024  # TRAVEL_JSON_MAX in main/travel_model.h
CHUNK_BYTES = 180      # 240 base64 characters; the console line limit is 400


def read_reply(port, timeout: float = 3.0) -> str:
    """Returns the next console reply line, skipping the firmware's log lines."""
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        line = port.readline().decode("utf-8", "replace").strip()
        if line.startswith(("OK", "Error", "Trip ", "Travel:")):
            return line
    raise TimeoutError("no reply from the device")


def push(port, data: bytes) -> str:
    def send(command: str) -> str:
        port.write(command.encode("ascii") + b"\n")
        port.flush()
        return read_reply(port)

    # Opening the port can reset the board (the USB-Serial/JTAG control lines),
    # so keep asking until the console is up again.
    reply = ""
    for _ in range(8):
        port.reset_input_buffer()
        try:
            reply = send(f"travel begin {len(data)}")
            break
        except TimeoutError:
            continue
    else:
        raise TimeoutError("no reply from the device")
    if not reply.startswith("OK"):
        return reply
    for start in range(0, len(data), CHUNK_BYTES):
        chunk = base64.b64encode(data[start:start + CHUNK_BYTES]).decode("ascii")
        reply = send(f"travel data {chunk}")
        if not reply.startswith("OK"):
            return reply
    return send("travel commit")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("port", help="serial port, e.g. COM5 or /dev/ttyACM0")
    parser.add_argument("trip", type=Path, help="path to trip.json")
    args = parser.parse_args()

    data = args.trip.read_bytes()
    try:
        json.loads(data)
    except ValueError as error:
        print(f"{args.trip} is not valid JSON: {error}", file=sys.stderr)
        return 1
    if len(data) > MAX_BYTES:
        print(f"{args.trip} is {len(data)} bytes; the device accepts at most {MAX_BYTES}", file=sys.stderr)
        return 1

    try:
        import serial  # pyserial
    except ImportError:
        print("pyserial is missing: run this inside the ESP-IDF environment or `pip install pyserial`",
              file=sys.stderr)
        return 1

    with serial.Serial(args.port, 115200, timeout=0.5) as port:
        try:
            reply = push(port, data)
        except TimeoutError as error:
            print(f"Failed: {error}", file=sys.stderr)
            return 1
    print(reply)
    return 0 if reply.startswith("Trip accepted") else 1


if __name__ == "__main__":
    sys.exit(main())
