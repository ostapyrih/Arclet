"""Measure cooperative and forced HOME on an isolated Studio flash image."""
import argparse
import json
import math
import os
from pathlib import Path
import re
import sys
import time

from littlefs import LittleFS

root = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(root / "os/tools"))
import run


def percentiles(values):
    return [sorted(values)[math.ceil(len(values) * p / 100) - 1] for p in (95, 99)]


def volume(size):
    # Avoid the first-boot full partition blank scan. No user flash involved.
    return LittleFS(block_size=4096, block_count=size // 4096, name_max=63,
                    prog_size=128, read_size=128).context.buffer


def test(profile, package, cycles, pressure):
    frames, homes, forced, launches, stacks = [], [], [], [], []
    snapshots = {"before load": [], "HOME": [], "after unload": []}
    binary = os.getenv("ARCLET_QEMU", "qemu-system-xtensa")
    board = run.PROFILES[profile]
    slot = 0x300000 if board.machine == "esp32s3" else 0x180000
    filesystem = volume(slot) + volume((board.flash_mb << 20) - 2 * slot - 0x10000)
    with run.emulator(binary, True, profile, board, isolated=True, local_firmware=True,
                      filesystem=(0x10000 + slot, filesystem), icount=True) as (conn, proc):
        run.deploy(conn, proc, package.read_bytes(), pressure=pressure)
        for i in range(1, cycles * 2 + 1):
            if i > 1:
                conn.write(b"Iramprobe\n")
            deadline = time.monotonic() + 180
            home_us = count = 0
            killed = False
            while time.monotonic() < deadline:
                line = conn.readline().decode(errors="replace").strip()
                if not line:
                    continue
                print(line, flush=True)
                if "Guru Meditation" in line or "assert failed" in line:
                    raise RuntimeError(line)
                if m := re.search(r"loaded in (\d+) us", line):
                    launches.append(int(m[1]))
                if m := re.search(r"probe (\d+) (\d+) (\d+)", line):
                    assert int(m[1]) == i and int(m[2]) == count, line
                    count += 1
                    frames.append(int(m[3]))
                    if count == 10:
                        conn.write(b"q")
                if "game did not exit in time" in line:
                    killed = True
                if m := re.search(r"reclaimed=(\d+) stack_free=(\d+) failed_size=(\d+) failure=(\d+)", line):
                    assert int(m[1]) >= 1024 and int(m[2]) > 0 and m[3] == m[4] == "0", line
                    stacks.append(int(m[2]))
                if m := re.match(r"\[probe\] (before load|HOME|after unload) exec=", line):
                    snapshots[m[1]].append(list(map(int, re.findall(r"\d+", line))))
                if m := re.search(r"home_us=(\d+)", line):
                    home_us = int(m[1])
                if "[studio] exit " in line:
                    assert count == 10 and home_us and killed == (i % 2 == 0), line
                    assert int(line.split()[-1]) == (-1 if killed else 0), line
                    (forced if killed else homes).append(home_us)
                    break
            else:
                raise TimeoutError(profile)
    assert len(launches) == len(stacks) == 2 * cycles
    result = dict(profile=profile, pressure=pressure, cycles=cycles, stack_min=min(stacks),
                  frame_us=percentiles(frames), home_us=percentiles(homes),
                  forced_us=percentiles(forced), launch_us=percentiles(launches))
    for stage, rows in snapshots.items():
        assert len(rows) == 2 * cycles and all(len(row) == 9 for row in rows)
        result[stage] = dict(first=rows[0], minimum=list(map(min, zip(*rows))), last=rows[-1])
    print(json.dumps(result), flush=True)
    # Compare like phases after the first launch has initialized shared state.
    # An unreclaimed test allocation would lose at least 1024 bytes per run.
    after = snapshots["after unload"]
    for field in (0, 2, 4, 6):
        assert after[-1][field] + 1024 > after[1][field], result
    assert min(row[2] for row in snapshots["HOME"]) >= 8192, result


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("profile", choices=run.PROFILES)
    parser.add_argument("--cycles", type=int, default=30)
    parser.add_argument("--package", type=Path, default=root / "build/games/ramprobe.arc")
    parser.add_argument("--baseline", action="store_true")
    args = parser.parse_args()
    test(args.profile, args.package, args.cycles, not args.baseline)
