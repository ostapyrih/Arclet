#!/usr/bin/env python3
"""The system's screens by finger alone: arc::ui, the Games app, and nothing of it on a
console without a touch panel. The panel has 320x240 pixels, two per canvas pixel."""
import os
from pathlib import Path
import subprocess

import sim_script
from sim_library import library
from sim_script import ROOT, Script, check, tmp

out = Path(os.environ["ARCLET_TEST_PICTURES"]) if "ARCLET_TEST_PICTURES" in os.environ else None
subprocess.run(["c++", "-std=c++17", "-Wall", "-I", ROOT, "-I", ROOT / "os", "-I", ROOT / "build/toolchain/sdk/engine/include",
                ROOT / "os/tests/ft6336_test.cpp", ROOT / "os/drivers/ft6336.cpp", "-o", tmp / "ft6336"], check=True)
subprocess.run([tmp / "ft6336"], check=True)
print("ok   FT6336U: axes of Kodeck v0.5, short taps, a chip that stops answering")
sim_script.build(ROOT / "os/tests/ui-app")
sim_script.build(ROOT / "apps/games")


def run(script, name, touch=True, **env):
    said, pictures = script.run("color", touch=touch, **env)
    for i, picture in enumerate(pictures if out else ()):
        (out / f"touch-{name}-{i}.png").write_bytes(picture)
    return said, pictures


def ui():
    return Script("ui-app", "[ui] ")


BACK = (20, 8)
LIST, ROW = 36, 34  # the first row's top and the height of one


def row(i, x=80):
    return x, LIST + i * ROW + ROW // 2


# A tap chooses a row; a tap on the title goes back.
said, _ = run(ui().snap().tap(*row(2)).wait(6).snap().tap(240, 190).tap(*BACK), "confirm")
check("a row, Yes, back", said[2:], ["chose 2", "confirm 1", "done, closing 0"])
said, _ = run(ui().tap(*row(2)).wait(6).tap(80, 190).tap(*row(2)).wait(6).tap(80, 100).tap(*BACK).tap(*BACK), "confirm-no")
check("No, a tap beside the buttons, back", said[2:], ["chose 2", "confirm 0", "chose 2", "confirm 0", "done, closing 0"])

# A drag scrolls and chooses nothing; the value is changed by its arrows.
s = ui().drag(160, 200, 160, 200 - 3 * ROW).wait(4).snap().tap(*row(4)).snap().tap(280, row(4)[1]).tap(310, row(4)[1])
said, _ = run(s.drag(160, 60, 160, 60 + 4 * ROW).wait(4).tap(*row(2)).wait(6).tap(*BACK).tap(*BACK), "scroll")
check("a drag, a value by its arrows, back up", said[2:],
      ["volume 4", "volume 3", "volume 4", "chose 2", "confirm 0", "done, closing 0"])

# The keyboard: "q", "w", the wide keys, OK.
s = ui().tap(*row(4)).wait(6).snap().tap(20, 112).tap(50, 112).tap(230, 225).tap(290, 225)
check("password by finger", run(s.tap(*BACK), "keyboard")[0][2:], ["chose 4", "password 1 'q'", "done, closing 0"])

# Games: a tap on a cover opens it, then Play; drag the covers by one row.
many = library(*[(f"Game {chr(65 + i)} of many", []) for i in range(30)])
games = lambda: Script("games", "[launcher] ")  # noqa: E731
COVER = 76  # from one to the next


def cover(column, line):
    return 46 + column * COVER, 66 + line * COVER


check("a game, Play", run(games().snap().tap(*cover(1, 0)).wait(6).snap().tap(130, 184), "game", ARCLET_SIM_GAMES=many)[0],
      ["next: game-1"])
s = games().drag(240, 180, 240, 180 - COVER - 8).wait(30).snap().tap(*cover(2, 1)).wait(6).tap(130, 184)
check("the covers follow the finger", run(s, "games-drag", ARCLET_SIM_GAMES=many)[0], ["next: game-10"])

check("no touch panel: a finger does nothing", run(ui().tap(*row(2)).tap(*BACK).press("B"), "none", touch=False)[0][2:],
      ["done, closing 0"])
