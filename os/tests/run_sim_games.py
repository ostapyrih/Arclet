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
dirs = [os.path.join(ROOT, top, x) for top in ("games", "build/toolchain/sdk/sdk/examples", "apps")
        for x in sorted(os.listdir(os.path.join(ROOT, top)))]
for gdir in dirs:
    gid = os.path.basename(gdir)
    if not os.path.isfile(os.path.join(gdir, "game.json")):
        continue
    if os.path.isfile(os.path.join(gdir, "studio.json")):
        # A game with scenes: its own SDK writes the entry point, and Studio builds and plays it.
        continue
    if gdir == os.path.join(ROOT, "apps", "j2me"):
        # Requires a selected MIDlet. `arclet test` runs Rock Rain and RMS via run_j2me.py.
        continue
    subprocess.run([sys.executable, os.path.join(ROOT, "os/tools", "sim_build.py"), gdir],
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
# Exercise the helpers with a stub API, then play two rounds in the real
# engine. The second completion requires the A-button restart.
d2_test = os.path.join(tmp, "d2_test")
subprocess.run(["c++", "-std=c++17", "-Wall", "-Wextra", "-I", "build/toolchain/sdk/sdk/include", "-I", "build/toolchain/sdk/engine/include",
                "os/tests/d2_test.cpp", "-o", d2_test], cwd=ROOT, check=True)
subprocess.run([d2_test], check=True)
print("ok   2D animation, timed movement, swept tile collision, camera and draw order")
hollow_test = os.path.join(tmp, "firefly_hollow_test")
subprocess.run(["c++", "-std=c++17", "-Wall", "-Wextra", "-I", "build/toolchain/sdk/sdk/include", "-I", "build/toolchain/sdk/engine/include",
                "os/tests/firefly_hollow_test.cpp", "-o", hollow_test], cwd=ROOT, check=True)
subprocess.run([hollow_test], check=True)
print("ok   Firefly Hollow: delayed-frame dash collects only along the actual path")
trail = os.path.join(tmp, "trail.txt")
with open(trail, "w") as script:
    for start in [0, 192]:
        for frame, button in [(0, "RIGHT"), (4, "DOWN"), (20, "RIGHT"), (52, "DOWN"), (72, "RIGHT"),
                              (92, "UP"), (128, "RIGHT"), (164, "UP"), (168, "-"), (180, "A"), (181, "-")]:
            script.write(f"{start + frame} {button}\n")
for display in ("color", "mono"):
    hollow = [os.path.join(ROOT, "build", "sim", "firefly-hollow"), "--display", display, "--buttons", "core",
              "--heap-kib", "96", "--psram-kib", "0", "--saves", tmp]
    r = subprocess.run(hollow + ["--frames", "384", "--input", trail], capture_output=True, text=True, timeout=60)
    ok = r.returncode == 0 and r.stdout.count("Firefly Hollow: all lights collected") == 2
    print(f"{'ok  ' if ok else 'FAIL'} Firefly Hollow: collect, restart and replay ({display})")
    fails += not ok
    # B crosses more than a tile per update at 30 FPS. Walking and dashing
    # from spawn should settle at the same wall, with a different view from spawn.
    frames = []
    for speed, button in (("walk", "RIGHT"), ("dash", "B+RIGHT")):
        route = os.path.join(tmp, "wall.txt")
        with open(route, "w") as script:
            script.write(f"5 {button}\n")
        shots = os.path.join(tmp, f"hollow-{display}-{speed}")
        r = subprocess.run(hollow + ["--frames", "48", "--input", route, "--snap", "1,24,48", "--out", shots],
                           capture_output=True, text=True, timeout=60)
        if r.returncode != 0:
            break
        try:
            pixels = []
            for frame in (1, 24, 48):
                with open(os.path.join(shots, f"frame_{frame:05}.png"), "rb") as png:
                    pixels.append(png.read())
            frames.append(pixels)
        except OSError:
            break
    ok = len(frames) == 2 and frames[0][0] != frames[0][2] and frames[0][2] == frames[1][2]
    # The wall and camera must also have stopped moving in both runs.
    ok = ok and all(pixels[1] == pixels[2] for pixels in frames)
    print(f"{'ok  ' if ok else 'FAIL'} Firefly Hollow: walking and dashing stop at the same wall ({display})")
    fails += not ok
# Check the platformer through the actual game entry point: jump into the
# ceiling, stop at the wall, jump onto the ledge, walk off and land, then win.
# B restarts and the same route must work a second time.
beacon_route = os.path.join(tmp, "beacon.txt")
with open(beacon_route, "w") as script:
    for start in (0, 160):
        for frame, button in ((2, "A"), (3, "-"), (26, "RIGHT"), (50, "RIGHT+A"), (51, "RIGHT"),
                              (150, "B"), (151, "-")):
            script.write(f"{start + frame} {button}\n")
beacon_events = ["ceiling", "landed", "wall", "landed", "walked off ledge", "landed", "reached beacon"]
for display in ("color", "mono"):
    r = subprocess.run([os.path.join(ROOT, "build", "sim", "beacon-step"), "--display", display,
                        "--buttons", "core", "--frames", "320", "--heap-kib", "96", "--psram-kib", "0",
                        "--input", beacon_route, "--saves", tmp], capture_output=True, text=True, timeout=60)
    prefix = "[game] Beacon Step: "
    events = [line[len(prefix):] for line in r.stdout.splitlines() if line.startswith(prefix)]
    ok = r.returncode == 0 and events == beacon_events * 2
    print(f"{'ok  ' if ok else 'FAIL'} Beacon Step: ceiling, wall, ledge, landing and restart ({display})")
    if not ok:
        print(r.stdout, r.stderr)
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
# Inspect the third game, which does not fit this console, then install the second.
open(script, "w").write("70 DOWN\n72 -\n80 DOWN\n82 -\n90 A\n92 -\n100 B\n102 -\n"
                        "110 UP\n112 -\n120 A\n122 -\n130 A\n132 -\n")
r = subprocess.run([os.path.join(ROOT, "build", "sim", "store"), "--display", "mono", "--lang", "uk",
                    "--frames", "210", "--input", script], capture_output=True, text=True, timeout=60, cwd=ROOT,
                   env=dict(env, ARCLET_SIM_LANG="1"))
ok = r.returncode == 0 and "store installed snake" in r.stdout and "store install racer-s3" not in r.stdout
print(f"{'ok  ' if ok else 'FAIL'} compact Store: a game that does not fit, then another")
fails += not ok
# Controller requests an actual second payload; closing releases the browser page.
open(script, "w").write("70 RIGHT\n72 -\n150 A\n152 -\n180 A\n182 -\n")
r = subprocess.run([os.path.join(ROOT, "build", "sim", "store"), "--display", "mono", "--frames", "280",
                    "--input", script], capture_output=True, text=True, timeout=60, cwd=ROOT,
                   env=dict(env, ARCLET_SIM_STORE_PAGED="1"))
ok = (r.returncode == 0 and "[launcher] requested Store page 2" in r.stdout and
      "store installed snake" in r.stdout and "[launcher] released Store page" in r.stdout)
print(f"{'ok  ' if ok else 'FAIL'} Store pages by controller and releases on close")
fails += not ok
# Offline launch gates on Wi-Fi rather than loading cached games.
open(script, "w").write("20 B\n22 -\n")
r = subprocess.run([os.path.join(ROOT, "build", "sim", "store"), "--display", "mono", "--frames", "100",
                    "--input", script], capture_output=True, text=True, timeout=60, cwd=ROOT,
                   env=dict(env, ARCLET_SIM_STORE_PAGED="1", ARCLET_SIM_WIFI="off", ARCLET_SIM_STORE="cached"))
ok = r.returncode == 0 and "requested Store page" not in r.stdout
print(f"{'ok  ' if ok else 'FAIL'} offline Store does not load a cached page")
fails += not ok
# Launcher: a stalled catalog must leave the loading screen.
subprocess.run([sys.executable, os.path.join(ROOT, "os/tools", "sim_build.py"), "launcher"], check=True, stdout=subprocess.DEVNULL)
script = os.path.join(tmp, "store_timeout_input.txt")
open(script, "w").write("20 RIGHT\n22 -\n30 A\n32 -\n")
result = subprocess.run([os.path.join(ROOT, "build", "sim", "launcher"), "--display", "color",
                         "--frames", "5500", "--input", script, "--saves", tmp], cwd=ROOT,
                        env=dict(env, ARCLET_SIM_LANG="0", ARCLET_SIM_STORE="stalled"),
                        capture_output=True, text=True, timeout=60)
ok = result.returncode == 0 and "[store] launcher timed out waiting for the catalog" in result.stdout
print(f"{'ok  ' if ok else 'FAIL'} launcher times out when the Store catalog stalls")
fails += not ok
# First run: Ukrainian, the network it has, the time zone, no account. Then open Settings; the launcher comes back to their card.
script = os.path.join(tmp, "launcher_input.txt")
first_run = "".join(f"{20 + 8*i} {key}\n{22 + 8*i} -\n" for i, key in enumerate(
    "DOWN A A A DOWN A RIGHT RIGHT RIGHT A - A".split()))
for display in ("color", "mono"):
    def launcher(keys, frames, saves=tmp, **more):
        open(script, "w").write(keys)
        return subprocess.run([os.path.join(ROOT, "build", "sim", "launcher"), "--display", display, "--frames", str(frames),
                               "--saves", saves, "--input", script], capture_output=True, text=True, timeout=60, cwd=ROOT,
                              env=dict(env, **more))

    r = launcher(first_run, 130)
    ok = (all(x in r.stdout for x in ("setting lang = 1", "setting tz = 328", "setting tz_set = 1", "setting lang_set = 1"))
          and r.stdout.count("[launcher] start settings") == 2)
    print(f"{'ok  ' if ok else 'FAIL'} launcher ({display})")
    fails += not ok

    # Settings do not start: Wi-Fi, the update and another try are still there.
    keys = "RIGHT RIGHT RIGHT A A".split() + ["-"] * 8 + ["B"]  # Wi-Fi: search, then back
    broken = "".join(f"{10 + 8*i} {key}\n{12 + 8*i} -\n" for i, key in enumerate(keys))
    r = launcher(broken, 110, ARCLET_SIM_LANG="0", ARCLET_SIM_BROKEN="settings")
    keys = "RIGHT RIGHT RIGHT A DOWN A".split() + ["-"] * 7 + ["A"]
    update = "".join(f"{10 + 8*i} {key}\n{12 + 8*i} -\n" for i, key in enumerate(keys))
    u = launcher(update, 320, ARCLET_SIM_LANG="0", ARCLET_SIM_BROKEN="settings")
    again = "".join(f"{10 + 8*i} {key}\n{12 + 8*i} -\n" for i, key in enumerate("RIGHT RIGHT RIGHT A DOWN DOWN A".split()))
    t = launcher(again, 80, ARCLET_SIM_LANG="0", ARCLET_SIM_BROKEN="settings")
    ok = ("wifi scan" in r.stdout and "start settings" not in r.stdout + u.stdout and "update install 0.2.0" in u.stdout
          and "restart into 0.2.0" in u.stdout and "start settings" in t.stdout)
    print(f"{'ok  ' if ok else 'FAIL'} launcher without Settings ({display})")
    fails += not ok

    def home(keys, saves="home", **more):
        r = launcher("".join(f"{10 + 7*i} {key}\n{12 + 7*i} -\n" for i, key in enumerate(keys.split())),
                     30 + 7 * len(keys.split()), os.path.join(tmp, saves + display), ARCLET_SIM_LANG="0", ARCLET_SIM_LAST="", **more)
        if r.returncode:
            return [r.stderr]
        return [x.split("] ", 1)[1] for x in r.stdout.splitlines() if x.startswith(("[launcher] start", "[launcher] player"))]

    # Every card opens its app and is there again afterwards. Friends and Chat come with Arclet ID.
    ok = (home("A A RIGHT RIGHT A A RIGHT A A RIGHT A A") ==
          [f"start {app}" for app in ("games", "games", "arclet-id", "arclet-id", "settings", "settings", "players", "players")]
          and home("RIGHT RIGHT RIGHT A RIGHT A A LEFT A", ARCLET_SIM_ID="Olena", ARCLET_SIM_NETWORK="online") ==
          ["start friends", "start chat", "start chat", "start friends"])
    print(f"{'ok  ' if ok else 'FAIL'} the home screen's cards ({display})")
    fails += not ok

    # An app that failed is started again only when the player says so.
    ok = home("A A A RIGHT A", ARCLET_SIM_BROKEN="games") == ["start games"]
    print(f"{'ok  ' if ok else 'FAIL'} another try for a failed app ({display})")
    fails += not ok

    # A second player, made by the Players app, can be chosen at boot.
    keys = "DOWN A A DOWN DOWN DOWN RIGHT RIGHT RIGHT RIGHT A".split()
    open(script, "w").write("".join(f"{10 + 6*i} {key}\n{12 + 6*i} -\n" for i, key in enumerate(keys)))
    subprocess.run([os.path.join(ROOT, "build", "sim", "players"), "--display", display, "--frames", "120", "--saves",
                    os.path.join(tmp, "two" + display), "--input", script], check=True, capture_output=True, timeout=60,
                   cwd=ROOT, env=dict(env, ARCLET_SIM_LANG="0"))
    ok = home("DOWN A", "two") == ["player 2 q"] and home("A A", "two") == ["player 1 Player 1", "start games"]
    print(f"{'ok  ' if ok else 'FAIL'} choosing the player at boot ({display})")
    fails += not ok

    # Refresh the Java runtime before launch. A accepts, B keeps the installed copy.
    for mode, button in (("update", "A"), ("update", "B"), ("missing", "A"), ("current", "A"),
                         ("incompatible", "A"), ("offline", "A"), ("failed", "A")):
        java_script = os.path.join(tmp, "java_input.txt")
        with open(java_script, "w") as f:
            f.write(f"70 {button}\n72 -\n150 A\n152 -\n")
        result = subprocess.run([os.path.join(ROOT, "build", "sim", "launcher"), "--display", display,
                                 "--frames", "200", "--input", java_script, "--saves", tmp],
                                capture_output=True, text=True, timeout=60, cwd=ROOT,
                                env=dict(env, ARCLET_SIM_JAVA=mode, ARCLET_SIM_WIFI="on",
                                         ARCLET_SIM_LANG="1" if display == "mono" else "0"))
        install = mode in ("update", "missing") and button == "A"
        ok = (result.returncode == 0 and "[launcher] java ready" in result.stdout
              and result.stdout.count("store refresh") == int(mode != "offline")
              and result.stdout.count("store install j2me") == int(install)
              and result.stdout.count("store installed j2me") == int(install))
        print(f"{'ok  ' if ok else 'FAIL'} Java runtime {mode} {button} ({display})")
        fails += not ok
sys.exit(1 if fails else 0)
