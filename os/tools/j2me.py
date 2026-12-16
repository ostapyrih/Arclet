#!/usr/bin/env python3
"""Prepare a JAR and install it on the console's games volume over USB."""
import argparse
import os
import re
import shutil
import struct
import subprocess
import sys
import time
import zlib

TOOLS = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(TOOLS, "..", ".."))
J2ME = os.path.join(ROOT, "apps", "j2me")
OUT = os.path.join(ROOT, "build", "j2me")
IMAGE_OFFSET = 0x10000
CACHE_HEADER = 112
BLOCK = 8192
PACKAGE_HEADER = 128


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
    cpp.append(os.path.join(J2ME, "midp", "png.cpp"))
    cpp.append(os.path.join(ROOT, "os", "kernel", "loader", "sha512.cpp"))
    subprocess.run(["c++", "-std=c++17", "-O2", "-I", J2ME, "-I", os.path.join(ROOT, "build/toolchain/sdk/engine/include")]
                   + ["-I", os.path.join(ROOT, "os")] + cpp + ["-o", conv], check=True)
    return lib, conv


def make_package(blob):
    cache = blob[:CACHE_HEADER]
    magic, version, size, crc = struct.unpack_from("<4sIII", cache)
    image = memoryview(blob)[IMAGE_OFFSET:]
    if magic != b"AJSL" or version != 1 or size != len(image) or zlib.crc32(image) != crc:
        raise ValueError("the converter returned an invalid image")
    magic, image_version = struct.unpack_from("<4sI", image)
    if magic != b"AJ2I":
        raise ValueError("the converter returned an unknown VM image")
    blocks = bytearray()
    for offset in range(0, size, BLOCK):
        raw = image[offset:offset + BLOCK]
        encoder = zlib.compressobj(9, zlib.DEFLATED, -15)
        compressed = encoder.compress(raw) + encoder.flush()
        payload = compressed if len(compressed) < len(raw) else raw
        blocks.extend(struct.pack("<I", len(payload)))
        blocks.extend(payload)
    size = 16 + len(cache) + len(blocks)
    return struct.pack("<4sIII", b"J2PK", 1, size, image_version) + cache + blocks


def send_package(port, env, package, serial, dev_boot=False):
    with serial.Serial(port=None, baudrate=115200, timeout=0.2, write_timeout=5) as conn:
        conn.port = port
        conn.dtr = conn.rts = False
        conn.open()
        if dev_boot:
            from devconsole import boot
            boot(conn)

        def wait_for(expected, timeout, prefix_match=False):
            deadline = time.monotonic() + timeout
            prefix = b"[j2me-usb] "
            pending = b""
            while time.monotonic() < deadline:
                fragment = conn.read_until(b"\n", size=256)
                # A serial timeout can split a reply, including its prefix.
                pending = (pending + fragment)[-256:]
                if not fragment.endswith(b"\n"):
                    continue
                line, pending = pending, b""
                if prefix not in line:
                    continue
                status = line.rsplit(prefix, 1)[1].strip()
                if status == b"failed":
                    raise ValueError("console rejected the package (check free space in Games)")
                if status == expected or (prefix_match and status.startswith(expected)):
                    return status
            raise ValueError("no response from the console; enable the developer boot flag and open the launcher")

        conn.reset_input_buffer()
        conn.write(b"arc:J" if env == "heltec-v3" else b"J")
        _, board, packet = wait_for(b"ready ", 6, prefix_match=True).decode("ascii").split()
        if board != env:
            raise ValueError(f"console runs {board}; use --env {board}")
        packet = int(packet)
        if not PACKAGE_HEADER < packet <= 512:
            raise ValueError("unsupported USB packet size")
        conn.write(package[:PACKAGE_HEADER])
        offset = PACKAGE_HEADER
        for end in range(packet, len(package) + packet, packet):
            wait_for(f"send {offset}".encode("ascii"), 7)
            conn.write(package[offset:end])
            offset = end
        wait_for(b"installed", 20)


def main():
    parser = argparse.ArgumentParser(description="Convert a J2ME game and install it on the console's games volume.")
    parser.add_argument("jar")
    parser.add_argument("--port", default="/dev/cu.usbserial-0001")
    parser.add_argument("--env", default=os.environ.get("ARCLET_ENV", "breadboard-mono"))
    parser.add_argument("--no-flash", action="store_true")
    parser.add_argument("--screen", metavar="WIDTHxHEIGHT", help="Virtual phone screen when the JAR declares no size")
    parser.add_argument("--dev-boot", action="store_true", help="Reset and enable the developer console before USB install")
    args = parser.parse_args()
    if args.screen:
        dims = re.fullmatch(r"([1-9][0-9]{0,3})x([1-9][0-9]{0,3})", args.screen)
        if not dims or max(map(int, dims.groups())) > 1024:
            parser.error("--screen expects WIDTHxHEIGHT, each from 1 to 1024")
    if not args.no_flash:
        try:
            import serial
        except ImportError:
            pio_python = os.path.expanduser("~/.platformio/penv/bin/python")
            if sys.executable == pio_python or not os.path.exists(pio_python):
                sys.exit("j2me: running the USB installer requires pyserial")
            os.execv(pio_python, [pio_python, __file__, *sys.argv[1:]])
    jar = os.path.abspath(args.jar)
    lib, conv = build_tools()
    blob = os.path.join(OUT, os.path.splitext(os.path.basename(jar))[0] + ".slot.bin")
    subprocess.run([conv, lib, jar, blob] + ([args.screen] if args.screen else []), check=True)
    with open(blob, "rb") as f:
        package = make_package(f.read())
    path = blob[:-len(".slot.bin")] + ".j2p"
    with open(path, "wb") as f:
        f.write(package)
    print(f"j2me: {os.path.relpath(path, ROOT)} ({len(package)} bytes)", flush=True)
    if not args.no_flash:
        try:
            send_package(args.port, args.env, package, serial, args.dev_boot)
        except (ValueError, OSError) as e:
            sys.exit(f"j2me: {e}")
        print("j2me: installed; open the game library")


if __name__ == "__main__":
    main()
