#!/usr/bin/env python3
"""Boot one Studio S3 image as Kodeck or Mono and check its UART profile."""
import argparse
import os
from pathlib import Path
import selectors
import re
import subprocess
import tempfile
import time

FLASH_BYTES = 16 * 1024 * 1024
PROFILES = {"kodeck": (0x41430050, b"colour 320x240"),
            "mono": (0x41432050, b"mono 128x64")}


def check(qemu, factory, timeout, profile):
    config, expected = PROFILES[profile]
    if factory.name != "firmware.factory.bin" or factory.parent.name != "studio-s3":
        raise ValueError("use the factory image under the studio-s3 build directory")
    size = factory.stat().st_size
    if not 0 < size <= FLASH_BYTES:
        raise ValueError("invalid factory image length")
    with tempfile.TemporaryDirectory(prefix=f"{profile}-boot-") as work:
        root = Path(work)
        flash = root / "flash.bin"
        flash.write_bytes(factory.read_bytes() + b"\xff" * (FLASH_BYTES - size))
        efuse = root / "efuse.bin"
        fuse = bytearray(1024)
        fuse[64] = 1  # Studio's S3 factory ADC calibration setting.
        efuse.write_bytes(fuse)
        cmd = [qemu, "-M", "esp32s3", "-m", "8M", "-global", "ssi_psram.is_octal=true",
               "-nic", "none", "-display", "none", "-monitor", "none", "-serial", "stdio",
               "-drive", f"file={flash},if=mtd,format=raw",
               "-drive", f"file={efuse},if=none,format=raw,id=efuse",
               "-global", "driver=nvram.esp32s3.efuse,property=drive,value=efuse",
               "-global", "driver=timer.esp32s3.timg,property=wdt_disable,value=true",
               "-device", f"loader,addr=0x20030000,data=0x{config:x},data-len=4", "-no-reboot"]
        deadline = time.monotonic() + timeout
        with subprocess.Popen(cmd, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                              stderr=subprocess.STDOUT) as proc, selectors.DefaultSelector() as selector:
            selector.register(proc.stdout, selectors.EVENT_READ)
            data = bytearray()
            try:
                while (remaining := deadline - time.monotonic()) > 0:
                    if not selector.select(remaining):
                        break
                    chunk = os.read(proc.stdout.fileno(), 8192)
                    if not chunk:
                        break
                    data.extend(chunk)
                    if any(b"[studio] ready " in line for line in data.splitlines()) and any(
                            line.startswith(b"[caps] ") and expected in line
                            for line in data.splitlines()) and re.search(
                            rb"\[studio\] memory: flash=16777216 psram=[1-9][0-9]+", data):
                        print(f"Verified {profile}: {expected.decode()}.")
                        return
                    del data[:-65536]
            finally:
                if proc.poll() is None:
                    proc.terminate()
                    try:
                        proc.wait(3)
                    except subprocess.TimeoutExpired:
                        proc.kill()
            raise RuntimeError(data[-8192:].decode("utf-8", "replace") or "No Studio S3 UART output")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--qemu", required=True, help="Espressif qemu-system-xtensa executable")
    parser.add_argument("--factory", required=True, type=Path)
    parser.add_argument("--timeout", type=int, default=60, choices=range(5, 301), metavar="5–300")
    parser.add_argument("--profile", required=True, choices=PROFILES)
    args = parser.parse_args()
    check(args.qemu, args.factory, args.timeout, args.profile)
