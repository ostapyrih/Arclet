#!/usr/bin/env python3
"""Puts a J2ME game on a console over USB: j2me.py <game.jar> [--port P] [--env E] [--no-flash]

Builds our class library and the converter, converts the jar (the game linked with the
library, apps/j2me/DESIGN.md), and writes it into the console's spare system slot (the
one it is not running from), where the firmware finds it and lists it as a game. Nothing
else on the console is touched. Replaces any previous J2ME game or firmware in that slot.
"""
import argparse
import csv
import os
import shutil
import struct
import subprocess
import sys
import tempfile
import zlib

TOOLS = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(TOOLS, "..", ".."))
J2ME = os.path.join(ROOT, "apps", "j2me")
OUT = os.path.join(ROOT, "build", "j2me")
PARTITIONS = {"h1-s3-r1": "arclet_16mb.csv", "heltec-v3": "arclet_8mb.csv"}  # others: 4 MB


def build_tools():
    os.makedirs(OUT, exist_ok=True)
    lib = os.path.join(OUT, "lib")
    shutil.rmtree(lib, ignore_errors=True)
    src = os.path.join(J2ME, "lib")
    files = [os.path.join(r, f) for r, _, fs in os.walk(src) for f in fs if f.endswith(".java")]
    subprocess.run(["javac", "-Xlint:-options", "-nowarn", "-source", "8", "-target", "8", "-bootclasspath", src,
                    "-sourcepath", src, "-d", lib] + files, check=True)
    conv = os.path.join(OUT, "j2me_convert")
    cpp = [os.path.join(J2ME, "tools", "j2me_convert.cpp"), os.path.join(J2ME, "tools", "convert.cpp")]
    cpp += [os.path.join(J2ME, "vm", f) for f in ("classfile.cpp", "zip.cpp", "inflate.cpp", "link.cpp")]
    subprocess.run(["c++", "-std=c++17", "-O2", "-I", J2ME] + cpp + ["-o", conv], check=True)
    return lib, conv


def esptool(port, *args, baud="460800"):
    exe = os.path.expanduser("~/.platformio/packages/tool-esptoolpy/esptool.py")
    py = os.path.expanduser("~/.platformio/penv/bin/python")  # PlatformIO's, which has esptool's packages
    cmd = [py if os.path.exists(py) else sys.executable, exe, "--chip", "auto", "--port", port, "--baud", baud]
    return subprocess.run(cmd + list(args), check=True)


def slots(env):
    table = os.path.join(ROOT, "os", "partitions", PARTITIONS.get(env, "arclet_4mb.csv"))
    names = ("otadata", "system_a", "system_b")
    with open(table) as f:
        return {row[0].strip(): (int(row[3], 0), int(row[4], 0))
                for row in csv.reader(f) if row and row[0].strip() in names}


def flash_slots(table):
    """Read the OTA data and app locations from the device's partition table."""
    names = {(1, 0): b"otadata", (0, 0x10): b"system_a", (0, 0x11): b"system_b"}
    slots = {}
    for magic, kind, subtype, offset, size, label, _ in struct.iter_unpack("<HBBII16sI", table):
        if magic != 0x50AA:
            break
        name = names.get((kind, subtype))
        if name and label.rstrip(b"\0") == name:
            slots[name.decode()] = (offset, size)
    return slots


def running_slot(otadata):
    """Which app slot the bootloader picks: the valid otadata entry with the highest sequence."""
    candidates = []
    for i in range(2):
        start = i * 0x1000
        seq, state, crc = struct.unpack_from("<I20xII", otadata, start)
        if seq in (0, 0xFFFFFFFF) or state in (3, 4):  # empty, INVALID, ABORTED
            continue
        if crc != zlib.crc32(otadata[start:start + 4], 0xFFFFFFFF):
            continue
        candidates.append((seq, state))
    if not candidates or max(candidates)[1] != 2:  # ESP_OTA_IMG_VALID
        raise ValueError("boot the console and let Arclet confirm its system slot before installing")
    return (max(candidates)[0] - 1) % 2


def main():
    parser = argparse.ArgumentParser(description="Convert a J2ME game and load it into the console's spare system slot.")
    parser.add_argument("jar")
    parser.add_argument("--port", default="/dev/cu.usbserial-0001")
    parser.add_argument("--env", default=os.environ.get("ARCLET_ENV", "breadboard-mono"))
    parser.add_argument("--no-flash", action="store_true")
    args = parser.parse_args()
    jar = os.path.abspath(args.jar)
    lib, conv = build_tools()
    blob = os.path.join(OUT, os.path.splitext(os.path.basename(jar))[0] + ".slot.bin")
    subprocess.run([conv, lib, jar, blob], check=True)
    if args.no_flash:
        print("j2me: " + os.path.relpath(blob, ROOT))
        return
    layout = slots(args.env)
    with tempfile.TemporaryDirectory() as tmp:
        readback = os.path.join(tmp, "readback.bin")
        esptool(args.port, "read-flash", "0x8000", "0x1000", readback, baud="115200")
        with open(readback, "rb") as f:
            if flash_slots(f.read()) != layout:
                sys.exit("j2me: the console's partition table does not match --env")
        od_off, od_size = layout["otadata"]
        esptool(args.port, "read-flash", hex(od_off), hex(od_size), readback, baud="115200")
        with open(readback, "rb") as f:
            try:
                run = running_slot(f.read())
            except ValueError as e:
                sys.exit("j2me: " + str(e))
    names = ("system_a", "system_b")
    off, size = layout[names[1 - run]]
    if os.path.getsize(blob) > size:
        sys.exit("j2me: the converted game does not fit the spare slot")
    print("j2me: the console runs from %s; writing the game into %s at %s" %
          (names[run], names[1 - run], hex(off)), flush=True)
    esptool(args.port, "write-flash", hex(off), blob)


if __name__ == "__main__":
    main()
