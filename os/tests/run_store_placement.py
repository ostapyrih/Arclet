#!/usr/bin/env python3
"""Press Install once in the actual Store on Mono and Color."""
import sim_script
from sim_script import ROOT, Script

sim_script.build(ROOT / "apps/store")


def open_game():
    return Script("store", "[launcher] ").wait(60).press("A").wait(24).press("A").wait(6)


def run(script, display, **env):
    return script.run(display, ARCLET_SIM_GAMES="", **env)


# User presses Install exactly once, with no second picker or policy prompt.
# The separate signed network-worker suite exercises the actual destination.
for display in ("color", "mono"):
    for policy in ("ask", "flash", "sd"):
        events, _ = run(open_game().wait(85), display, ARCLET_SIM_GAME_STORAGE=policy)
        assert events.count("store installed ardubreakout") == 1, events
    print(f"PASS {display}: selecting Install once queues and completes the Store request")
