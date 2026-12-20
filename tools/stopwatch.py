"""Read StopWatch diagnostics, set its local clock, or capture its display."""

import argparse
from datetime import datetime
from time import monotonic

import serial

SIZE = 466


def response(port, prefix):
    deadline = monotonic() + 5
    while monotonic() < deadline:
        line = port.readline().strip()
        if line.startswith(prefix):
            return line.decode("ascii")
    raise SystemExit("Keine Antwort von Balancing Ball")


def save_capture(port, destination):
    from PIL import Image, ImageDraw

    response(port, b"RGB565 466 466")
    data = port.read(SIZE * SIZE * 2)
    if len(data) != SIZE * SIZE * 2:
        raise SystemExit(f"Unvollständiges Bild ({len(data)} Bytes)")
    rgb = bytearray(SIZE * SIZE * 3)
    for i, (high, low) in enumerate(zip(data[::2], data[1::2])):
        word = (high << 8) | low
        r, g, b = word >> 11, (word >> 5) & 63, word & 31
        rgb[i * 3:i * 3 + 3] = bytes(((r << 3) | (r >> 2), (g << 2) | (g >> 4), (b << 3) | (b >> 2)))
    raw = Image.frombytes("RGB", (SIZE, SIZE), bytes(rgb))
    mask = Image.new("L", raw.size)
    ImageDraw.Draw(mask).ellipse((0, 0, SIZE - 1, SIZE - 1), fill=255)
    raw.putalpha(mask)
    raw.save(destination)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", default="COM5")
    actions = parser.add_subparsers(dest="action", required=True)
    actions.add_parser("status")
    actions.add_parser("time")
    capture = actions.add_parser("capture")
    capture.add_argument("destination")
    args = parser.parse_args()
    port = serial.Serial(baudrate=115200, timeout=1)
    port.port, port.dtr, port.rts = args.port, False, False
    with port:
        if args.action == "time":
            local = datetime.now().strftime("%Y-%m-%d %H:%M:%S")
            port.write(f"time {local}\n".encode("ascii"))
            reply = response(port, b"TIME ")
            if reply != "TIME OK":
                raise SystemExit(reply)
            print(f"StopWatch: {local}")
        elif args.action == "status":
            port.write(b"status\n")
            print(response(port, b"STATUS "))
        else:
            port.timeout = 9
            if hasattr(port, "set_buffer_size"):
                port.set_buffer_size(rx_size=1 << 20)
            port.write(b"capture\n")
            save_capture(port, args.destination)
