#!/usr/bin/env python3
"""Run the Phase 2 sprite-cache experiment using current Studio firmware (QEMU)."""
import argparse
import csv
import json
from math import ceil
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
import time

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "os/tools"))
from run import PROFILES, emulator, studio_reply  # noqa: E402

MODES = ("raw", "packed", "evict", "mapped")
PROFILES_TO_TEST = ("breadboard-mono", "h1")
SPRITE_BYTES = 32


def tiles():
    header = (ROOT / "games/arduventure/bitmaps.h").read_text()
    sheet = header.split("tileSheet[]", 1)[1].split("};", 1)[0]
    sheet = re.sub(r"//[^\n]*", "", sheet)
    pixels = bytes(int(n, 0) for n in re.findall(r"0x[0-9a-fA-F]+|\b\d+\b", sheet))
    assert pixels[:2] == b"\x10\x10" and len(pixels[2:]) % SPRITE_BYTES == 0
    return pixels[2:]


def checksum(data):
    count = len(data) // SPRITE_BYTES
    digest = 2166136261
    for step in range(count):
        for neighbor, offset in ((0, 0), (1, 0), (0, 8), (1, 8)):
            start = ((step + neighbor) % count) * SPRITE_BYTES
            for byte in data[start + offset:start + SPRITE_BYTES]:
                digest = ((digest ^ byte) * 16777619) & 0xffffffff
    return digest


def build_packages(data, modes):
    packages = {}
    with tempfile.TemporaryDirectory(prefix="arclet-heapbench-") as folder:
        source = Path(folder)
        shutil.copyfile(Path(__file__).with_suffix(".cpp"), source / "main.cpp")
        (source / "tiles.bin").write_bytes(data)
        for mode in modes:
            game = f"heapbench-{mode}"
            metadata = dict(id=game, type="native", version="0.0.1", display=["mono", "color"],
                            resources="tiles.bin", flash_xip=mode == "mapped")
            (source / "game.json").write_text(json.dumps(metadata))
            (source / "fixture.h").write_text(
                "enum class Mode { Raw, Packed, Evict, Mapped };\n"
                f"constexpr Mode kMode = Mode::{mode.title()};\n"
                f"constexpr unsigned kSprites = {len(data) // SPRITE_BYTES};\n")
            subprocess.run([sys.executable, ROOT / "os/tools/build_game.py", source], cwd=ROOT, check=True)
            packages[mode] = (ROOT / f"build/games/{game}.arc").read_bytes()
    return packages


def percentiles(samples):
    if not samples:
        return None
    ordered = sorted(samples)
    return [ordered[ceil(len(ordered) * fraction) - 1] for fraction in (0.95, 0.99)]


def filesystem(profile, packages, tool):
    partition = ROOT / f"os/partitions/arclet_{profile.flash_mb}mb_fs.csv"
    with partition.open() as f:
        row = next(row for row in csv.reader(f, skipinitialspace=True) if row and row[0] == "fs")
    offset, size = (int(value, 0) for value in row[3:5])
    with tempfile.TemporaryDirectory(prefix="arclet-heapbench-fs-") as folder:
        folder = Path(folder)
        games = folder / "files/games"
        games.mkdir(parents=True)
        for mode, package in packages.items():
            (games / f"heapbench-{mode}.arc").write_bytes(package)
        image = folder / "fs.bin"
        subprocess.run([tool, "-c", games.parent, "-s", str(size), "-b", "4096",
                        "-p", "256", image], check=True)
        contents = image.read_bytes()
    assert len(contents) == size
    return offset, contents


def measure(conn, proc, profile, mode, expected, frames):
    game = f"heapbench-{mode}".encode()
    conn.write(b"I" + game + b"\n")
    assert studio_reply(conn, proc, 60) == b"launch " + game
    samples = []
    result = None
    before = after = None
    xip = False
    log = []
    deadline = time.monotonic() + 120
    while time.monotonic() < deadline:
        line = conn.readline().decode(errors="replace").strip()
        if line and not line.startswith("[profile]"):
            log.append(line)
        if "Guru Meditation" in line or "assert failed:" in line:
            raise RuntimeError("\n".join(log[-25:]))
        xip |= "[loader] flash XIP" in line
        memory = re.search(r"DRAM free (\d+), largest DRAM block (\d+)", line)
        if memory and "before load" in line:
            before = tuple(map(int, memory.groups()))
        if memory and "after unload" in line:
            after = tuple(map(int, memory.groups()))
        if "heapbench result " in line:
            result = list(map(int, line.split("heapbench result ", 1)[1].split()))
        if "heapbench sample " in line:
            samples.append(tuple(map(int, line.split("heapbench sample ", 1)[1].split())))
        if "heapbench HOME" in line:
            conn.write(b"q")
        if line.startswith("[studio] exit "):
            if line == "[studio] exit 0" and result and len(samples) == frames:
                break
            raise RuntimeError("\n".join(log[-25:]))
    else:
        raise TimeoutError("\n".join(log[-25:]))
    assert xip == (mode == "mapped") and before and after, log[-25:]
    digest, retained, peak, baseline, init, packed, restores = result
    recovered = [access for access, _, restored in samples if restored]
    assert digest == expected and restores == len(recovered), result
    if mode == "packed":
        assert 0 < packed < frames // 4, result  # Exercise both compressed and raw blocks.
        assert peak - baseline == retained, result  # The streaming build allocates the final arena once.
    else:
        assert packed == 0, result
    if mode in ("packed", "evict"):
        assert 0 < restores < frames, result
    else:
        assert restores == 0, result
    summary = {
        "profile": profile.env, "mode": mode, "checksum": digest,
        "cache_dram_B": retained, "cache_peak_B": peak - baseline, "session_peak_dram_B": peak,
        "init_us": init, "packed_blocks": packed, "restores": restores,
        "access_p95_p99_us": percentiles([access for access, _, _ in samples]),
        "restore_p95_p99_us": percentiles(recovered),
        "frame_work_p95_p99_us": percentiles([access + draw for access, draw, _ in samples]),
        "free_dram_largest_before_B": before, "free_dram_largest_after_B": after,
    }
    print(json.dumps(summary), flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--profile", choices=PROFILES_TO_TEST, action="append")
    parser.add_argument("--mode", choices=MODES, action="append")
    parser.add_argument("--qemu", type=Path, default=ROOT / "build/studio/bin/qemu-system-xtensa")
    parser.add_argument("--mklittlefs", type=Path,
                        default=Path.home() / ".platformio/packages/tool-mklittlefs/mklittlefs")
    args = parser.parse_args()
    data = tiles()
    packages = build_packages(data, args.mode or MODES)
    expected = checksum(data)

    # Serialize the four modes on each profile. Run profiles serially too so
    # they do not compete for host CPU while sampling emulator timings.
    for name in args.profile or PROFILES_TO_TEST:
        profile = PROFILES[name]
        with emulator(str(args.qemu.resolve()), True, "compressed-heap", profile,
                      isolated=True, local_firmware=True, filesystem=filesystem(profile, packages, args.mklittlefs)) as (conn, proc):
            assert studio_reply(conn, proc, 120) == f"ready {profile.env}".encode()
            for mode in packages:
                measure(conn, proc, profile, mode, expected, len(data) // SPRITE_BYTES * 4)


if __name__ == "__main__":
    main()
