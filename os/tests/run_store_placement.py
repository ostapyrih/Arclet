#!/usr/bin/env python3
"""Drive the real Store's game storage picker with controller input."""
import sim_script
from sim_script import ROOT, Script

sim_script.build(ROOT / "apps/store")


def open_game():
    return Script("store", "[launcher] ").wait(60).press("A").wait(24).press("A").wait(6)


def run(script, display, **env):
    return script.run(display, ARCLET_SIM_GAMES="", **env)


for display in ("color", "mono"):
    flash, plain = run(open_game().snap().press("A").wait(80), display, ARCLET_SIM_GAME_STORAGE="ask")
    sd, sd_image = run(open_game().press("DOWN").snap().press("A").wait(80), display, ARCLET_SIM_GAME_STORAGE="ask")
    assert plain[0] != sd_image[0]
    for events, destination in ((flash, "Flash"), (sd, "SD")):
        assert f"store destination ardubreakout {destination} (policy 2)" in events, events
        assert events.count("store installed ardubreakout") == 1, events
        assert not any("game storage policy" in item for item in events), events
    cancelled, _ = run(open_game().press("B").wait(80), display, ARCLET_SIM_GAME_STORAGE="ask")
    assert not any("store install" in item or "store destination" in item for item in cancelled), cancelled
    full, full_image = run(open_game().snap().press("A").wait(80), display,
                           ARCLET_SIM_GAME_STORAGE="ask", ARCLET_SIM_GAME_FLASH_FULL="1")
    assert plain[0] != full_image[0]
    assert "store destination ardubreakout SD (policy 2)" in full, full
    missing, _ = run(open_game().press("DOWN A").snap().press("B B B"), display,
                     ARCLET_SIM_GAME_STORAGE="ask", ARCLET_SIM_GAME_SD_MISSING="1")
    assert not any("store install" in item or "store destination" in item for item in missing), missing
    policy_sd, _ = run(open_game().wait(80), display, ARCLET_SIM_GAME_STORAGE="sd")
    assert "store destination ardubreakout SD (policy 1)" in policy_sd, policy_sd
    absent_sd, _ = run(open_game().snap().wait(80), display,
                       ARCLET_SIM_GAME_STORAGE="sd", ARCLET_SIM_GAME_SD_MISSING="1")
    assert not any("store install" in item or "store destination" in item for item in absent_sd), absent_sd
    upgrade, _ = run(open_game().wait(80), display,
                     ARCLET_SIM_GAME_STORAGE="ask", ARCLET_SIM_UPDATE_GAME="ardubreakout")
    assert "store installed ardubreakout" in upgrade, upgrade
    assert not any("store destination" in item for item in upgrade), upgrade
    print(f"ok   {display}: Ask Flash/SD, cancel, full/no SD, saved SD, unchanged Ask and update location")
