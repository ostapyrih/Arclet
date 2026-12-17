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
# The compact catalog shows two cards. Page to the incompatible third game,
# inspect it, return to the first, then select and install the second.
open(script, "w").write("70 RIGHT\n72 -\n80 A\n82 -\n90 B\n92 -\n100 LEFT\n102 -\n"
                        "110 DOWN\n112 -\n120 A\n122 -\n130 A\n132 -\n")
r = subprocess.run([os.path.join(ROOT, "build", "sim", "store"), "--display", "mono", "--lang", "uk",
                    "--frames", "210", "--input", script], capture_output=True, text=True, timeout=60, cwd=ROOT,
                   env=dict(env, ARCLET_SIM_LANG="1"))
ok = r.returncode == 0 and "store installed snake" in r.stdout and "store install racer-s3" not in r.stdout
print(f"{'ok  ' if ok else 'FAIL'} compact Store paging and installation")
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
# Pick Ukrainian at first run, then open Settings; the launcher comes back to their card.
script = os.path.join(tmp, "launcher_input.txt")
first = "20 RIGHT\n22 -\n30 A\n32 -\n"
to_settings = "50 RIGHT\n52 -\n56 RIGHT\n58 -\n62 RIGHT\n64 -\n70 A\n72 -\n"
for display in ("color", "mono"):
    def launcher(keys, frames, **more):
        open(script, "w").write(keys)
        return subprocess.run([os.path.join(ROOT, "build", "sim", "launcher"), "--display", display, "--frames", str(frames),
                               "--saves", tmp, "--input", script], capture_output=True, text=True, timeout=60, cwd=ROOT,
                              env=dict(env, **more))

    r = launcher(first + to_settings + "90 A\n92 -\n", 110)
    ok = (all(x in r.stdout for x in ("setting lang = 1", "setting lang_set = 1"))
          and r.stdout.count("[launcher] start settings") == 2)
    print(f"{'ok  ' if ok else 'FAIL'} launcher ({display})")
    fails += not ok

    # Settings do not start: Wi-Fi, the update and another try are still there.
    keys = "RIGHT RIGHT RIGHT A A".split() + ["-"] * 8 + "UP A A".split()         # Wi-Fi: search, then Back
    broken = "".join(f"{10 + 8*i} {key}\n{12 + 8*i} -\n" for i, key in enumerate(keys))
    r = launcher(broken, 110, ARCLET_SIM_LANG="0", ARCLET_SIM_SETTINGS="broken")
    keys = "RIGHT RIGHT RIGHT A DOWN A".split() + ["-"] * 7 + ["A"]
    update = "".join(f"{10 + 8*i} {key}\n{12 + 8*i} -\n" for i, key in enumerate(keys))
    u = launcher(update, 320, ARCLET_SIM_LANG="0", ARCLET_SIM_SETTINGS="broken")
    again = "".join(f"{10 + 8*i} {key}\n{12 + 8*i} -\n" for i, key in enumerate("RIGHT RIGHT RIGHT A DOWN DOWN A".split()))
    t = launcher(again, 80, ARCLET_SIM_LANG="0", ARCLET_SIM_SETTINGS="broken")
    ok = ("wifi scan" in r.stdout and "start settings" not in r.stdout + u.stdout and "update install 0.2.0" in u.stdout
          and "restart into 0.2.0" in u.stdout and "start settings" in t.stdout)
    print(f"{'ok  ' if ok else 'FAIL'} launcher without Settings ({display})")
    fails += not ok

    # Create "q" from Players, switch back, then choose q at the next boot.
    def players(keys, expected):
        profile_script = os.path.join(tmp, "profile_input.txt")
        with open(profile_script, "w") as f:
            for i, key in enumerate(keys.split()):
                f.write(f"{10 + 5*i} {key}\n{12 + 5*i} -\n")
        result = subprocess.run([os.path.join(ROOT, "build", "sim", "launcher"), "--display", display,
                                 "--frames", "160", "--input", profile_script, "--saves", os.path.join(tmp, display)],
                                capture_output=True, text=True, timeout=60, cwd=ROOT,
                                env=dict(env, ARCLET_SIM_LANG="0", ARCLET_SIM_LAST=""))
        return result.returncode == 0 and all("[launcher] player " + line in result.stdout for line in expected)

    menu = "RIGHT RIGHT RIGHT RIGHT A "
    ok = (players(menu + "DOWN A A UP UP LEFT A " + menu + "UP A", ["2 q", "1 Player 1"])
          and players("DOWN A " + menu + "DOWN DOWN DOWN A RIGHT A UP UP LEFT A", ["2 q", "2 w"])
          and players("DOWN A", ["2 w"])
          # Delete the first profile and reboot. The second keeps its slot.
          and players("A " + menu + "UP A RIGHT A", ["1 Player 1"])
          and players(menu + "A", ["2 w"])
          and players(menu + "DOWN A A UP UP LEFT A", ["1 q"]))
    print(f"{'ok  ' if ok else 'FAIL'} launcher profile creation, switching and reboot ({display})")
    fails += not ok

    # Confirm a web pairing from the Network card's QR screen and check the nickname.
    id_script = os.path.join(tmp, "id_input.txt")
    with open(id_script, "w") as f:
        for i, key in enumerate("RIGHT RIGHT A A A LEFT A A".split()):
            f.write(f"{10 + 9*i} {key}\n{12 + 9*i} -\n")
    for mode in ("unavailable", "online"):
        result = subprocess.run([os.path.join(ROOT, "build", "sim", "launcher"), "--display", display,
                                 "--frames", "120", "--input", id_script, "--saves", os.path.join(tmp, "id-" + display)],
                                capture_output=True, text=True, timeout=60, cwd=ROOT,
                                env=dict(env, ARCLET_SIM_LANG="0", ARCLET_SIM_NETWORK=mode, ARCLET_SIM_LAST=""))
        ok = result.returncode == 0 and result.stdout.count("Arclet ID linked to player 1") == int(mode == "online")
        print(f"{'ok  ' if ok else 'FAIL'} Arclet ID {mode} ({display})")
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
