#!/usr/bin/env python3
"""arc::ui (os/system/ui.h) in the simulator: every screen on colour and mono displays, by
controller; its list and dialog must match the launcher's own widgets pixel for pixel."""
import sys

import sim_script
from sim_script import ROOT, check, tmp

sim_script.build(ROOT / "os/tests/ui-app")


def Script():
    return sim_script.Script("ui-app", "[ui] ")


DOWN = "DOWN "
for display in ("color", "mono"):
    # Twin lists and dialogs: the same presses, the same pictures.
    s = Script().snap().press("A").wait(6)
    for twin in range(2):
        s.snap().press(DOWN * 3).snap().press("UP " * 5).snap().press("A").wait(40).snap().press("RIGHT").snap().press("A")
        if not twin:
            s.press("DOWN A").wait(6)
    said, pictures = s.press("B").run(display)
    check(f"{display}: both lists and dialogs answer alike", said[1:],
          ["fit 'Прив..'", "chose 0", "own 28", "own dialog 1", "chose 1", "launcher 28",
           "launcher dialog 1", "done, closing 0"])
    own, theirs = pictures[1:6], pictures[6:11]
    for name, a, b in zip(("top", "moved", "bottom", "dialog", "second button"), own, theirs):
        if a != b:
            (tmp / "own.png").write_bytes(a), (tmp / "launcher.png").write_bytes(b)
            sys.exit(f"FAIL {display}: {name} differs from the launcher: {tmp}/own.png {tmp}/launcher.png")
    if len(set(own)) != 5:
        sys.exit(f"FAIL {display}: the screens did not change")
    print(f"ok   {display}: list and dialog match the launcher's pixel for pixel")

    # Confirm starts on "No"; the disabled row does nothing; the read-only one is skipped;
    # LEFT/RIGHT and A change a value in place.
    s = Script().press(DOWN * 2 + "A").wait(6).press("A").press("A").wait(6).press("RIGHT A")
    s.press(DOWN * 5 + "RIGHT RIGHT LEFT A").press("DOWN A").press("DOWN A").wait(6).press("B B").press("B")
    check(f"{display}: confirm, values, disabled and read-only rows", s.run(display)[0][2:],
          ["chose 2", "confirm 0", "chose 2", "confirm 1", "volume 4", "volume 5", "volume 4", "volume 5", "chose 0",
           "own -1", "own dialog -1", "done, closing 0"])

    # Keyboard: keep the Cyrillic name, delete a letter, type in two alphabets; a full field
    # takes no half letter; cancel leaves the text alone.
    ukrainian = DOWN * 3 + "RIGHT A A "                     # "#+=" twice; the cursor stays on it
    s = Script().press(DOWN * 3 + "A").wait(6).press("B A " + ukrainian + "UP A").snap()
    s.press("DOWN " + "RIGHT " * 3 + "A").press("B")        # OK
    check(f"{display}: keyboard, two alphabets", s.run(display)[0][2:],
          ["chose 3", "name 1 'Оленqґ'", "done, closing 0"])
    s = Script().press(DOWN * 3 + "A").wait(6).press(ukrainian + "UP " + "A " * 9 + "DOWN " + "RIGHT " * 3 + "A").press("B")
    check(f"{display}: a full field takes no half letter", s.run(display)[0][2:],
          ["chose 3", "name 1 'Оленаґґґґґґ'", "done, closing 0"])

    s = Script().press(DOWN * 4 + "A").wait(6).press("A RIGHT A").snap().press("B B B").press("B")
    said, _ = s.run(display)
    check(f"{display}: cancelled password", said[2:], ["chose 4", "password 0 'unchanged'", "done, closing 0"])
    s = Script().press(DOWN * 4 + "A").wait(6).press("A RIGHT A " + "UP UP LEFT A").press("B")
    check(f"{display}: password", s.run(display)[0][2:], ["chose 4", "password 1 'qw'", "done, closing 0"])

    # Progress, the system's Wi-Fi screen, Ukrainian.
    s = Script().press(DOWN * 5 + "A").snap().wait(30).press("DOWN A").wait(6).snap().press("B").press("B")
    check(f"{display}: progress and Wi-Fi", s.run(display, "uk")[0][2:], ["chose 5", "chose 6", "done, closing 0"])

# Without the permission the Wi-Fi screen opens, but shows and does nothing.
said, _ = Script().press(DOWN * 6 + "A").wait(6).press("B B").run("mono", ARCLET_SIM_PERMISSIONS="0")
check("no permission: no network data", said, ["permissions 0 wifi 2 language 0", said[1], "chose 6", "done, closing 0"])
