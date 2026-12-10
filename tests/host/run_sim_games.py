#!/usr/bin/env python3
"""Smoke test: every game in games/ builds for the simulator and runs 120 frames
headless on both display types without hanging (CI)."""
import os
import subprocess
import sys
import tempfile

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
fails = 0
tmp = tempfile.mkdtemp()
for gid in sorted(os.listdir(os.path.join(ROOT, "games"))):
    gdir = os.path.join(ROOT, "games", gid)
    if not os.path.isdir(gdir):
        continue
    subprocess.run([sys.executable, os.path.join(ROOT, "sdk", "tools", "sim_build.py"), gdir],
                   check=True, stdout=subprocess.DEVNULL)
    for display in ("color", "mono"):
        try:
            r = subprocess.run([os.path.join(ROOT, "build", "sim", gid), "--display", display, "--frames", "120",
                                "--saves", os.path.join(tmp, gid)], capture_output=True, text=True, timeout=60)
            ok = "[sim] exit code" in r.stdout and r.returncode == 0
        except subprocess.TimeoutExpired:
            ok = False
        print(f"{'ok  ' if ok else 'FAIL'} {gid} ({display})")
        fails += not ok
sys.exit(1 if fails else 0)
