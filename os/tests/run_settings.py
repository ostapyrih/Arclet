#!/usr/bin/env python3
"""Settings (apps/settings) in the simulator, by controller, on colour and mono displays:
every screen, what reaches the kernel, and what an app without permissions cannot do."""
import os
from pathlib import Path
import struct
import sys

import sim_script
from sim_script import ROOT, check, tmp

sim_script.build(ROOT / "apps/settings")
out = Path(os.environ["ARCLET_TEST_PICTURES"]) if "ARCLET_TEST_PICTURES" in os.environ else None


def run(script, display, name=None, **env):
    said, pictures = script.run(display, ARCLET_SIM_GAMES="", **env)
    for i, picture in enumerate(pictures if out and name else ()):
        (out / f"{name}-{display}-{i}.png").write_bytes(picture)
    return said, pictures


def Script():
    return sim_script.Script("settings", "[launcher] ")


DOWN = "DOWN "
for display in ("color", "mono"):
    # The colour menu has one more row: the theme.
    rows = ["wifi", "volume", "brightness", "update", "storage", "language", "zone"] + ["theme"] * (display == "color") + [
        "gamepad", "about", "reset"]

    def go(row):
        i = rows.index(row)
        return Script().press(DOWN * i if i < 8 else "UP " * (len(rows) - i))

    s = Script().press("DOWN RIGHT LEFT LEFT DOWN A A LEFT" + " DOWN" * 3).snap().press("RIGHT").wait(6).snap().press("A")
    if display == "color":
        s.press("DOWN DOWN LEFT")
    said, pictures = run(s.press("B"), display, "menu")
    check(f"{display}: volume, brightness, language, theme", said,
          ["setting volume = 8", "setting volume = 7", "setting volume = 6", "setting bright = 4", "setting bright = 3",
           "setting lang = 1", "setting lang = 0"] + ["setting theme = 2"] * (display == "color"))
    assert pictures[0] != pictures[1]  # the menu itself switched to Ukrainian
    s = go("zone").press("A").snap().press("DOWN A").wait(6).snap().press("B")
    check(f"{display}: time zone", run(s, display, "zone")[0], ["setting tz = 320", "setting tz_set = 1"])

    # Wi-Fi: search, a password, success; a wrong password; an open network; B while joining.
    s = go("wifi").press("A").snap().wait(60).snap().press("A").wait(6).press("RIGHT A A").snap()
    s.press("UP UP LEFT A").wait(6).snap().wait(60).snap().press("A").wait(6).snap().press("B B")
    check(f"{display}: Wi-Fi with a password", run(s, display, "wifi", ARCLET_SIM_WIFI="off")[0],
          ["wifi scan", "wifi join 'Home' password 'ww'"])
    s = go("wifi").press("A").wait(60).press("A").wait(6).press("A UP UP LEFT A").wait(60).snap().press("A").wait(6).snap()
    s.press("B B")
    check(f"{display}: a refused password", run(s, display, "refused", ARCLET_SIM_WIFI="off", ARCLET_SIM_JOIN="refused")[0],
          ["wifi scan", "wifi join 'Home' password 'q'"])
    s = go("wifi").press("A").wait(60).press(DOWN * 2 + "A").wait(6).press("B").press("UP A").wait(4).press("B")
    s.press("UP A").wait(6).snap().press("RIGHT A").press("B")
    check(f"{display}: an open network, B while joining, forget", run(s, display, "forget")[0],
          ["wifi scan", "wifi join 'Cafe Lviv' password ''", "wifi forget"])

    s = go("gamepad").press("A").snap().press("A").wait(20).snap().press("A").press("A").wait(110).snap()
    s.press("DOWN A").wait(6).press("RIGHT A").press("B B")
    check(f"{display}: gamepad", run(s, display, "pad")[0],
          ["gamepad pairing", "gamepad pairing", "gamepad connected", "gamepad forget"])

    s = go("update").press("A").snap().wait(50).snap().press("A").wait(60).snap().wait(120)
    check(f"{display}: system update", run(s, display, "update")[0],
          ["update check", "update install 0.2.0", "restart into 0.2.0"])
    s = go("update").press("A").wait(50).snap().press("B B")
    check(f"{display}: no update", run(s, display, "no-update", ARCLET_SIM_UPDATE="none")[0], ["update check"])
    s = go("update").press("A").snap().press("A").wait(60).press("B").press("B B")
    check(f"{display}: update without Wi-Fi opens it", run(s, display, "update-offline", ARCLET_SIM_WIFI="off")[0], ["wifi scan"])

    # Storage: move a save to the card, delete it; new games go to the card; format.
    s = go("storage").press("A").snap().press(DOWN * 2 + "A").wait(4).snap().press("A").snap().press("A").wait(4)
    s.press("A DOWN A").wait(6).press("RIGHT A").wait(4).snap().press("B")
    s.press("DOWN A").snap().press("A").snap().press("A DOWN A").wait(4).snap().press("B").press("DOWN A").wait(6)
    s.press("RIGHT A").wait(6).snap().press("A B B B")
    check(f"{display}: storage", run(s, display, "storage")[0],
          ["moved ardubreakout.sav SD=1", "delete saves of ardubreakout", "game storage policy 1", "card formatted"])

    # Open Defaults twice; Ask is retained, B cancels, Apps and Saves still use
    # their existing Flash/SD toggles. Finally select Flash from saved Ask.
    s = go("storage").press("A").press(DOWN * 3 + "A A A DOWN DOWN A").snap()
    s.press("A B B").press("A").snap().press("A DOWN A").snap()
    s.press("DOWN A DOWN A B B B B")
    check(f"{display}: Games defaults persist, cancel is neutral and Apps/Saves are independent",
          run(s, display, "game-policy")[0], ["game storage policy 2", "game storage policy 0",
                                             "default 1 SD=1", "default 2 SD=1"])
    s = go("storage").press("A").press(DOWN * 3 + "A A A A").snap().press("B B B B")
    check(f"{display}: explicitly reselecting a conflicted Games default resolves it",
          run(s, display, "game-policy-conflict", ARCLET_SIM_GAME_STORAGE="conflict")[0], ["game storage policy 0"])

    s = go("about").press("A").wait(4).snap().press("A").wait(30).press("B " * 8 + "A " + "UP UP " + "LEFT A").wait(30).snap()
    s.press("A B B")
    check(f"{display}: about and the console's name", run(s, display, "about", ARCLET_SIM_NETWORK="online", ARCLET_SIM_ID="Olena")[0],
          ["console renamed to 'q'"])
    for account, name in (({}, "signed-out"), ({"ARCLET_SIM_NETWORK": "guest", "ARCLET_SIM_ID": "Olena"}, "guest")):
        s = go("about").press("A A").wait(30).snap().press("A B B")
        check(f"{display}: the name is the owner's ({name})", run(s, display, name, **account)[0], [])

    # Developer mode: five presses on the version, a warning, then the menu that takes it all back.
    s = go("about").press("A").wait(4).press("DOWN A A A").snap().press("A A").wait(6).snap().press("RIGHT A").wait(6).snap()
    s.press("A DOWN").snap().press("A").wait(4).snap().press("B B B")
    check(f"{display}: five presses turn developer mode on", run(s, display, "dev-on")[0], ["developer mode on"])
    s = go("about").press("A").wait(4).press("DOWN A A A A A").wait(6).press("B A B B")
    check(f"{display}: the warning can be refused", run(s, display, "dev-no")[0], [])
    s = go("about").press("A").wait(4).press("DOWN DOWN A").wait(4).snap().press("A").wait(6).snap().press("RIGHT A").wait(6).snap()
    s.press("A B B")
    check(f"{display}: turning it off says what goes", run(s, display, "dev-off", ARCLET_SIM_DEV="1")[0], ["developer mode off"])

    s = go("reset").press("A").wait(6).snap().press("A").press("A").wait(6).press("RIGHT A")
    check(f"{display}: factory reset asks first, then leaves", run(s, display, "reset")[0], ["factory reset"])

# Nothing is granted: every screen opens, nothing happens.
s = Script().press("A").wait(60).press("B DOWN RIGHT DOWN RIGHT DOWN A A B DOWN A A B B DOWN RIGHT DOWN A DOWN A B").press("B B B")
said, _ = run(s, "mono", ARCLET_SIM_PERMISSIONS="0")
check("no permissions: nothing reaches the kernel", said, [])
