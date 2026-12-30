"""Read a named Chain Captain USB Serial/JTAG port without a reset sequence."""

import argparse
import math
import re
import sys
import time
from contextlib import closing


def open_port(ser, port, comports):
    deadline = time.monotonic() + 8
    ser.port = port
    ser.baudrate = 115200
    ser.timeout = 0.2
    # Set both levels BEFORE open() and keep them stable afterwards.
    ser.dtr = True
    ser.rts = False
    while True:
        device = next((p for p in comports() if p.device.upper() == port), None)
        if device and (device.vid, device.pid) != (0x303A, 0x1001):
            raise OSError(f"{port} is not a USB 303A:1001 serial port")
        try:
            if not device:
                raise OSError(f"{port} not present")
            ser.open()
            break
        except OSError:
            if time.monotonic() >= deadline:
                raise
            time.sleep(0.15)
    ser.dtr = True
    ser.rts = False


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("port", help="verified Windows port, e.g. COM7")
    parser.add_argument("seconds", type=float, nargs="?", default=12.0,
                        help="capture duration after opening (default: 12)")
    args = parser.parse_args()
    port = args.port.upper()
    if not re.fullmatch(r"COM[1-9][0-9]*", port):
        parser.error("port must be COM followed by a positive number")
    if not math.isfinite(args.seconds) or args.seconds <= 0:
        parser.error("seconds must be finite and positive")

    try:
        from serial import Serial
        from serial.tools.list_ports import comports
    except ImportError:
        parser.error("pySerial is required: python -m pip install pyserial")

    stage = "OPEN"
    count = 0
    try:
        with closing(Serial()) as ser:
            open_port(ser, port, comports)
            print("OPEN_OK", port, file=sys.stderr, flush=True)
            stage = "READ"
            end = time.monotonic() + args.seconds
            while time.monotonic() < end:
                data = ser.read(4096)
                if data:
                    sys.stdout.buffer.write(data)
                    sys.stdout.buffer.flush()
                    count += len(data)
    except OSError as exc:
        print(f"{stage}_FAIL: {exc}", file=sys.stderr)
        return 1
    except KeyboardInterrupt:
        return 130
    print("BYTES", count, file=sys.stderr)
    return 0


if __name__ == "__main__":
    sys.exit(main())
