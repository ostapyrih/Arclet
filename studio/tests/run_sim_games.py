#!/usr/bin/env python3
"""Smoke test: every game in games/ and app in apps/ builds for the simulator and runs
120 frames headless on both display types without hanging; the Store app installs a
game; the launcher walks its menus (CI)."""
import os
import subprocess
import sys
import tempfile

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
fails = 0
tmp = tempfile.mkdtemp()
dirs = [os.path.join(ROOT, top, x) for top in ("games", "apps") for x in sorted(os.listdir(os.path.join(ROOT, top)))]
for gdir in dirs:
    gid = os.path.basename(gdir)
    if not os.path.isfile(os.path.join(gdir, "game.json")):  # e.g. apps/j2me before it is an app
        continue
    subprocess.run([sys.executable, os.path.join(ROOT, "studio", "sim_build.py"), gdir],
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
# The Store app: open the first game (an update), install it.
script = os.path.join(tmp, "store_input.txt")
open(script, "w").write("70 A\n72 -\n100 A\n102 -\n")
r = subprocess.run([os.path.join(ROOT, "build", "sim", "store"), "--display", "color", "--frames", "200",
                    "--input", script], capture_output=True, text=True, timeout=60, cwd=ROOT)
ok = "store installed engine-demo" in r.stdout
print(f"{'ok  ' if ok else 'FAIL'} store app installs a game")
fails += not ok
# Launcher: pick Ukrainian at first run, go to the Settings card, change the
# language back. Needs .arc files: build one game for the library.
subprocess.run([sys.executable, os.path.join(ROOT, "sdk", "tools", "build_game.py"), os.path.join(ROOT, "games", "engine-demo")],
               check=False, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
subprocess.run([sys.executable, os.path.join(ROOT, "studio", "sim_build.py"), "launcher"], check=True, stdout=subprocess.DEVNULL)
script = os.path.join(tmp, "launcher_input.txt")
open(script, "w").write("20 RIGHT\n22 -\n30 A\n32 -\n50 RIGHT\n52 -\n56 RIGHT\n58 -\n62 RIGHT\n64 -\n70 A\n72 -\n80 RIGHT\n82 -\n")
for display in ("color", "mono"):
    r = subprocess.run([os.path.join(ROOT, "build", "sim", "launcher"), "--display", display, "--frames", "100",
                        "--input", script], capture_output=True, text=True, timeout=60, cwd=ROOT)
    ok = all(x in r.stdout for x in ("setting lang = 1", "setting lang_set = 1", "setting lang = 0"))
    print(f"{'ok  ' if ok else 'FAIL'} launcher ({display})")
    fails += not ok
sys.exit(1 if fails else 0)
