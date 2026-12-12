#!/usr/bin/env python3
"""Smoke test: games, SDK examples and apps build for the simulator and run
120 frames headless on both display types without hanging; the Store app installs a
game; the launcher walks its menus (CI)."""
import os
import subprocess
import sys
import tempfile

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
fails = 0
tmp = tempfile.mkdtemp()
dirs = [os.path.join(ROOT, top, x) for top in ("games", "sdk/examples", "apps")
        for x in sorted(os.listdir(os.path.join(ROOT, top)))]
for gdir in dirs:
    gid = os.path.basename(gdir)
    if not os.path.isfile(os.path.join(gdir, "game.json")):
        continue
    if gdir == os.path.join(ROOT, "apps", "j2me"):
        # Requires a selected MIDlet. `arclet test` runs Rock Rain and RMS via run_j2me.py.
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
# The Store app: open the first game and install it into an empty library.
env = dict(os.environ, ARCLET_SIM_GAMES="")
script = os.path.join(tmp, "store_input.txt")
open(script, "w").write("70 A\n72 -\n100 A\n102 -\n")
r = subprocess.run([os.path.join(ROOT, "build", "sim", "store"), "--display", "color", "--frames", "200",
                     "--input", script], capture_output=True, text=True, timeout=60, cwd=ROOT, env=env)
ok = "store installed ardubreakout" in r.stdout
print(f"{'ok  ' if ok else 'FAIL'} store app installs a game")
fails += not ok
# Launcher: pick Ukrainian at first run, go to the Settings card, change the
# language back on a fresh library.
subprocess.run([sys.executable, os.path.join(ROOT, "studio", "sim_build.py"), "launcher"], check=True, stdout=subprocess.DEVNULL)
script = os.path.join(tmp, "launcher_input.txt")
open(script, "w").write("20 RIGHT\n22 -\n30 A\n32 -\n50 RIGHT\n52 -\n56 RIGHT\n58 -\n62 RIGHT\n64 -\n70 A\n72 -\n80 RIGHT\n82 -\n")
for display in ("color", "mono"):
    r = subprocess.run([os.path.join(ROOT, "build", "sim", "launcher"), "--display", display, "--frames", "100",
                         "--input", script], capture_output=True, text=True, timeout=60, cwd=ROOT, env=env)
    ok = all(x in r.stdout for x in ("setting lang = 1", "setting lang_set = 1", "setting lang = 0"))
    print(f"{'ok  ' if ok else 'FAIL'} launcher ({display})")
    fails += not ok
sys.exit(1 if fails else 0)
