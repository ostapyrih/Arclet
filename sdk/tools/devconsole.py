"""Boot a board into its temporary developer console, profile frames or save a PNG."""
import argparse
import struct
import sys
import time
import zlib
from pathlib import Path

import serial


def boot(conn):
    conn.rts = True
    time.sleep(0.12)
    conn.reset_input_buffer()
    conn.rts = False
    deadline = time.monotonic() + 5
    while time.monotonic() < deadline:
        conn.write(b"--arclet-dev\n")
        if b"[dev] ready" in conn.read_until(b"[dev] ready\n", 2048):
            return
    raise ValueError("No developer handshake. Check the port, reset wiring and developer firmware.")


def message(conn, prefix, deadline):
    while time.monotonic() < deadline:
        line = conn.readline()
        if prefix in line:
            return line.split(prefix, 1)[1].strip()
    raise ValueError("Console timed out. Enable the boot flag and keep the launcher or game running.")


def png(width, height, fmt, data):
    mono = fmt == b"mono-pages"
    if len(data) != (width * ((height + 7) // 8) if mono else width * height * 2):
        raise ValueError("Incomplete screenshot")
    rows = bytearray()
    for y in range(height):
        rows.append(0)  # no PNG row filter
        for x in range(width):
            if mono:
                rows.append(255 if data[(y // 8) * width + x] & (1 << (y % 8)) else 0)
            else:
                i = 2 * (y * width + x)
                rgb = data[i] << 8 | data[i + 1]
                rows.extend(((rgb >> 11) * 255 // 31, (rgb >> 5 & 63) * 255 // 63, (rgb & 31) * 255 // 31))

    def chunk(tag, body):
        return struct.pack(">I", len(body)) + tag + body + struct.pack(">I", zlib.crc32(tag + body))

    header = struct.pack(">IIBBBBB", width, height, 8, 0 if mono else 2, 0, 0, 0)
    return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", header) + chunk(b"IDAT", zlib.compress(rows)) + chunk(b"IEND", b"")


def screenshot(conn, cmd, path):
    conn.write(cmd + b"S")
    deadline = time.monotonic() + 90
    w, h, fmt = message(conn, b"[shot] begin ", deadline).split()
    if fmt not in (b"mono-pages", b"rgb565-be"):
        raise ValueError("Unknown screenshot format")
    w, h = int(w), int(h)
    if not (0 < w <= 1024 and 0 < h <= 1024):
        raise ValueError("Invalid screenshot dimensions")
    data = bytearray()
    while len(data) <= w * h * 2:
        line = message(conn, b"[shot] ", deadline)
        if line == b"end":
            path.write_bytes(png(w, h, fmt, data))
            return
        data.extend(bytes.fromhex(line.decode("ascii")))
    raise ValueError("Screenshot larger than announced")


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--port", required=True)
    p.add_argument("--env", required=True, help="PlatformIO board name, e.g. heltec-v3")
    p.add_argument("--boot", action="store_true", help="Reset the board and send the developer boot flag")
    actions = p.add_mutually_exclusive_group()
    actions.add_argument("--screenshot", type=Path, metavar="FILE.png")
    actions.add_argument("--profile", type=float, metavar="SECONDS")
    args = p.parse_args()
    if args.profile is not None and not (0 < args.profile <= 3600):
        p.error("--profile must be between 0 (exclusive) and 3600 seconds")
    if not args.boot and args.profile is None and not args.screenshot:
        p.error("Specify --boot, --profile or --screenshot")
    cmd = b"arc:" if args.env == "heltec-v3" else b""
    with serial.Serial(port=None, baudrate=115200, timeout=0.15, write_timeout=2) as conn:
        conn.port = args.port
        conn.dtr = conn.rts = False
        conn.open()
        if args.boot:
            boot(conn)
            print("Developer console enabled until reset.")
        if args.screenshot:
            screenshot(conn, cmd, args.screenshot)
            print(args.screenshot)
        if args.profile is not None:
            conn.write(cmd + b"P")
            if message(conn, b"[profile] ", time.monotonic() + 15) != b"started":
                raise ValueError("Previous profile ended; repeat the command for a fresh measurement.")
            time.sleep(args.profile)
            conn.write(cmd + b"P")
            print(message(conn, b"[profile] ", time.monotonic() + 10).decode("ascii"))


if __name__ == "__main__":
    try:
        main()
    except (ValueError, OSError) as e:
        sys.exit(str(e))
