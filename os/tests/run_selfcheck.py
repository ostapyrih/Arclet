#!/usr/bin/env python3
"""Update self-check in QEMU: a fresh system in the second slot is confirmed when the
embedded probe module runs, and rolled back when that module is damaged.

Build the emulator firmware first, then: run_selfcheck.py [profile ...]
"""
import hashlib
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import threading
import zlib

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "os/tools"))
import run  # noqa: E402

OTADATA, SYSTEM_A = 0xe000, 0x10000
NEW, VALID, INVALID, ABORTED = 0, 2, 3, 4
SLOT_A = "system_a"


def app_length(image):
    """Offset of the checksum byte in an ESP application image."""
    at = 24
    for _ in range(image[1]):
        at += 8 + struct.unpack_from("<I", image, at + 4)[0]
    return at | 15


def damaged(app, arch):
    """Change one signed byte of the probe, then repair the ESP image checksum and hash."""
    probe = (ROOT / f"build/games/os-selftest.{arch}.arc").read_bytes()
    at = app.index(probe) + len(probe) - 80  # just before the signature
    app = bytearray(app)
    app[at] ^= 1
    end = app_length(app)
    app[end] ^= 1
    app[end + 1:end + 33] = hashlib.sha256(app[:end + 1]).digest()
    return bytes(app)


def entry(seq, state):
    raw = struct.pack("<I", seq)
    return raw + b"\xff" * 20 + struct.pack("<II", state, zlib.crc32(raw, 0xffffffff)) + b"\xff" * 4064


def boot(profile, board, second, until):
    binary = os.getenv("ARCLET_QEMU", "qemu-system-xtensa")
    factory = (board.build_dir / "firmware.factory.bin").read_bytes()
    system_b = 0x310000 if board.machine == "esp32s3" else 0x190000
    with tempfile.TemporaryDirectory(prefix="arclet-selfcheck-") as tmp:
        flash = bytearray(factory.ljust(board.flash_mb << 20, b"\xff"))
        flash[OTADATA:OTADATA + 8192] = entry(1, VALID) + entry(2, NEW)
        flash[system_b:system_b + len(second)] = second
        file = Path(tmp) / "flash.bin"
        file.write_bytes(flash)
        args = [binary, "-M", board.machine, "-monitor", "none", "-serial", "stdio", "-nic", "none", "-display", "none",
                "-drive", f"file={file},if=mtd,format=raw",
                "-global", f"driver=timer.{board.machine}.timg,property=wdt_disable,value=true"]
        if board.machine == "esp32s3":
            efuse = Path(tmp) / "efuse.bin"
            data = bytearray(1024)
            data[64] = 1
            efuse.write_bytes(data)
            args += ["-m", "8M", "-global", "ssi_psram.is_octal=true",
                     "-drive", f"file={efuse},if=none,format=raw,id=efuse",
                     "-global", "driver=nvram.esp32s3.efuse,property=drive,value=efuse"]
        proc = subprocess.Popen(args, stdin=subprocess.PIPE, stdout=subprocess.PIPE)
        timer = threading.Timer(240, proc.kill)
        timer.start()
        log = []
        try:
            for raw in proc.stdout:
                line = raw.decode(errors="replace").strip()
                if "[update]" in line or "Guru Meditation" in line or line.startswith("Arclet "):
                    print(f"{profile}: {line}", flush=True)
                log.append(line)
                if until in line:
                    break
            else:
                raise AssertionError(f"{profile}: no '{until}'\n" + "\n".join(log[-40:]))
        finally:
            timer.cancel()
            proc.kill()
            proc.wait()
        state = struct.unpack_from("<I", file.read_bytes(), OTADATA + 4096 + 24)[0]
    return "\n".join(log), state


def main():
    for profile in sys.argv[1:] or ["breadboard-mono", "h1"]:
        board = run.PROFILES[profile]
        app = (board.build_dir / "firmware.bin").read_bytes()
        log, state = boot(profile, board, app, "self-check passed")
        assert "module load ok, result 42" in log and state == VALID, (state, log[-2000:])
        log, state = boot(profile, board, damaged(app, board.machine), f", {SLOT_A}")
        assert "signature does not match" in log and "self-check passed" not in log, log[-2000:]
        assert state in (INVALID, ABORTED), state
        print(f"{profile}: confirmed with a working module, rolled back with a damaged one")


if __name__ == "__main__":
    main()
