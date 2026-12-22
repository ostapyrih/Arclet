#!/usr/bin/env python3
"""Games, Players, Arclet ID, Friends and Chat (apps/) in the simulator, by controller, on
colour and mono displays, over a library and an Arclet Network made up for the test."""
import json
import os
from pathlib import Path
import re
import struct
import subprocess
import sys
import tempfile

import sim_script
from sim_script import ROOT, Script, check, tmp

sys.path.insert(0, str(ROOT / "os/tools"))
import arcpack  # noqa: E402

out = Path(os.environ["ARCLET_TEST_PICTURES"]) if "ARCLET_TEST_PICTURES" in os.environ else None
for app in ("games", "players", "arclet-id", "friends", "chat"):
    sim_script.build(ROOT / "apps" / app)


def library(*titles):
    folder = Path(tempfile.mkdtemp(dir=tmp))
    for number, (title, needs) in enumerate(titles):
        meta = folder / "game.json"
        meta.write_text(json.dumps({"id": f"game-{number}", "name": {"en": title, "uk": title}, "version": "1.2.3",
                                    "author": "Somebody", "display": ["color", "mono"], "license": "MIT",
                                    "requires": {"buttons": needs}}))
        manifest = arcpack.pack_manifest(f"game-{number}", str(meta), 0)
        size = struct.calcsize(arcpack.HEADER_FMT)
        header = struct.pack(arcpack.HEADER_FMT, arcpack.ARC_MAGIC, arcpack.ARC_FORMAT, size, size, len(manifest), 0, 0, 0)
        (folder / f"game-{number:02}.arc").write_bytes(header + manifest)
    return str(folder)


def run(script, name, display, **env):
    said, pictures = script.run(display, **{"ARCLET_SIM_GAMES": "", **env})
    for i, picture in enumerate(pictures if out else ()):
        (out / f"{name}-{display}-{env.get('lang', 'en')}-{i}.png").write_bytes(picture)
    return said, pictures


def open_(app):
    return Script(app, "[launcher] ")


# The QR code of the sign-in page is kept as a table; here it is made again.
qr = tmp / "qr"
subprocess.run(["cc", "-c", "third_party/qrcodegen/qrcodegen.c", "-o", tmp / "qr.o"], cwd=ROOT, check=True)
subprocess.run(["c++", "-std=c++17", "-I.", "os/tests/qr_rows.cpp", tmp / "qr.o", "-o", qr], cwd=ROOT, check=True)
table = (ROOT / "apps/arclet-id/qr.h").read_text()
url = re.search(r'kSignInUrl\[\] = "(.*?)"', table)[1]
check("the QR code is the sign-in page's", re.findall("0x[0-9a-f]{7}", table),
      subprocess.run([qr, url], capture_output=True, text=True, check=True).stdout.split())

online = {"ARCLET_SIM_NETWORK": "online"}
signed = dict(online, ARCLET_SIM_ID="Andrii")
many = library(*[(f"Game {chr(65 + i)} of many", []) for i in range(30)])
few = library(("Short", []), ("A game with quite a long title", []), ("Tetris", ["start"]), ("Змійка", []))

for display in ("color", "mono"):
    columns = 3 if display == "color" else 4
    # ---------------- Games
    for lang in ("en", "uk"):
        s = open_("games").snap().press("RIGHT").wait(20).snap().press("A").snap().press("B RIGHT A").snap().press("A").snap()
        check(f"{display}: a game without its buttons does not start ({lang})",
              run(s, "games", display, lang=lang, ARCLET_SIM_GAMES=few)[0], [])
    check(f"{display}: Play starts the game",
          run(open_("games").press("RIGHT A A"), "play", display, ARCLET_SIM_GAMES=few)[0], ["next: game-1"])
    s = open_("games").press("A").snap().press("DOWN A").snap().press("RIGHT A").snap().press("DOWN A").snap().press("RIGHT A")
    said, pictures = run(s.wait(5).snap().press("A A"), "erase", display, ARCLET_SIM_GAMES=few, ARCLET_SIM_SAVED="game-0")
    check(f"{display}: erase saves, delete, play the next one", said,
          ["delete saves of game-0", "delete game game-0", "next: game-1"])
    s = open_("games").press("DOWN " * (29 // columns + 2)).wait(40).snap().press("A A")
    check(f"{display}: the end of a long library", run(s, "many", display, ARCLET_SIM_GAMES=many)[0], [f"next: game-{29 // columns * columns}"])
    s = open_("games").press("UP DOWN DOWN DOWN UP LEFT").wait(40).snap().press("A A")
    check(f"{display}: and its middle", run(s, "middle", display, ARCLET_SIM_GAMES=many)[0], [f"next: game-{2 * columns - 1}"])
    plain = run(open_("games").wait(20).snap(), "plain", display, ARCLET_SIM_GAMES=few)[1]
    icons = run(open_("games").wait(20).snap().press("A").snap(), "icons", display, ARCLET_SIM_GAMES=few, ARCLET_SIM_ICONS="1")[1]
    assert plain[0] != icons[0]
    badged = run(open_("games").wait(20).snap().press("A").snap(), "java-badge", display,
                 ARCLET_SIM_GAMES=few, ARCLET_SIM_ICONS="1", ARCLET_SIM_JAVA_GAME="game-0")[1]
    assert all(a != b for a, b in zip(badged, icons))
    unknown = run(open_("games").wait(20).snap(), "no-java-badge", display,
                  ARCLET_SIM_GAMES=few, ARCLET_SIM_ICONS="1", ARCLET_SIM_JAVA_GAME="nonexistent")[1]
    assert unknown[0] == icons[0]
    run(open_("games").snap().press("A B"), "none", display)

    # ---------------- Players: rows are the profiles, Add, Arclet ID, Rename, Achievements, Delete, Back
    saves = tempfile.mkdtemp(dir=tmp)
    s = open_("players").snap().press("DOWN A").type("w")
    check(f"{display}: a new player", run(s, "players", display, saves=saves)[0], ["player 2 w"])
    s = open_("players").press("DOWN " * 4 + "A").type("qq").wait(10).snap().press("UP UP UP A")
    check(f"{display}: rename, then choose the other", run(s, "rename", display, saves=saves)[0], ["player 2 w"])
    s = open_("players").press("DOWN " * 4 + "A").type("w").wait(10).snap().press("A")
    check(f"{display}: a name that is taken", run(s, "taken", display, saves=saves)[0], [])
    s = open_("players").press("UP UP A").wait(5).snap().press("RIGHT A")
    check(f"{display}: delete a profile", run(s, "delete", display, saves=saves)[0], ["player 1 erased"])
    s = open_("players").press("DOWN DOWN A")
    check(f"{display}: on to Arclet ID", run(s, "account", display)[0], ["next: arclet-id"])
    s = open_("players").press("UP UP UP A").wait(5).snap().press("A").snap().press("A B B")
    run(s, "awards", display, ARCLET_SIM_AWARDS="1")
    art = open_("players").press("UP UP UP A").wait(6).press("A").wait(10).snap()
    art.press("B DOWN A").wait(10).snap().press("B B B")
    said, pics = run(art, "award-art", display, ARCLET_SIM_AWARDS="1", **signed)
    check(f"{display}: ask for at most one native icon per selected award", said,
          [f"award-art snake apples {display}", f"award-art ardubreakout all_bricks {display}"])
    # The hidden placeholder and the visible badge render differently.
    assert pics[0] != pics[1]

    # A profile named by Arclet ID keeps that name until it signs out.
    s = open_("players").snap().press("DOWN DOWN DOWN A").wait(5).snap().press("A B")
    check(f"{display}: no renaming with Arclet ID", run(s, "linked", display, **signed)[0], [])
    s = open_("players").press("UP UP A").wait(30).snap().press("RIGHT A").wait(30)
    check(f"{display}: an account is detached first", run(s, "detach", display, **signed)[0],
          ["detach, new owner ''", "player 1 erased"])
    s = open_("players").press("UP UP A").wait(30).snap().press("A B")
    check(f"{display}: and nothing is erased when it cannot be",
          run(s, "detach-offline", display, ARCLET_SIM_ID="Andrii", ARCLET_SIM_WIFI="off")[0], [])

    # ---------------- Arclet ID
    for lang in ("en", "uk"):
        s = open_("arclet-id").snap().press("A").wait(12).snap().press("A").wait(12).snap().press("RIGHT A").wait(14).snap()
        check(f"{display}: sign in with the browser ({lang})", run(s.press("A"), "pair", display, lang=lang, **online)[0],
              ["Arclet ID Studio linked to player 1"])
    s = open_("arclet-id").press("DOWN A").type("olha_1").type("password12").snap().press("RIGHT A").wait(14).snap().press("A")
    check(f"{display}: sign in", run(s.wait(14).snap(), "login", display, **online)[0], ["Arclet ID olha_1 linked to player 1"])
    s = open_("arclet-id").press("DOWN A").type("olha_1").type("wrongwrong").press("RIGHT A").wait(14).snap()
    check(f"{display}: a wrong password", run(s, "wrong", display, **online)[0], [])
    s = open_("arclet-id").press("DOWN DOWN A").type("me").snap().press("A").press("A").type("olha").type("short").snap()
    s.press("A A").type("olha").type("password12").type("password21").snap().press("A")
    check(f"{display}: a form that will not do", run(s, "form", display, **online)[0], [])
    s = open_("arclet-id").press("DOWN DOWN A").type("olha").type("password12").type("password12").snap().press("A RIGHT A")
    s.wait(14).snap().press("A").snap().press("A").snap()
    check(f"{display}: register, with the recovery code", run(s, "register", display, **online)[0],
          ["Arclet ID olha linked to player 1"])
    s = open_("arclet-id").press("A").wait(5).snap()
    check(f"{display}: no network", run(s, "offline", display, ARCLET_SIM_WIFI="off")[0], [])
    s = open_("arclet-id").wait(12).snap().press("A").wait(14).snap().press("UP UP A").wait(14).press("A")
    s.press("DOWN A").snap().press("RIGHT A").wait(14).snap()
    check(f"{display}: the Store's requests, signing out", run(s, "owner", display, **signed)[0],
          ["store request 7 accepted", "signed out"])
    # A player keeps the account after signing out: another account gets its own player, and
    # the first one leads back to its player.
    leave = lambda s: s.wait(12).press("UP UP A").wait(3).press("RIGHT A").wait(14)
    for lang in ("en", "uk"):
        s = leave(open_("arclet-id")).press("DOWN A").type("olha").type("password12").press("RIGHT A").wait(14).snap()
        s = leave(s.press("A").wait(14).press("A")).snap()
        s.press("A").type("andrii").type("password12").press("RIGHT A").wait(14).snap().press("A").wait(14).snap()
        check(f"{display}: an account of another player ({lang})", run(s, "conflict", display, lang=lang, ARCLET_SIM_NETWORK="online", ARCLET_SIM_ID="andrii")[0],
              ["signed out", "Arclet ID refused: account", "player 2 olha", "Arclet ID olha linked to player 2",
               "signed out", "Arclet ID refused: slot:0", "player 1 Player 1", "Arclet ID andrii linked to player 1"])
    s = leave(open_("arclet-id")).press("A").wait(12).press("A").wait(12).press("RIGHT A").wait(14).snap().press("A").wait(14).snap()
    check(f"{display}: the browser finishes on a new player", run(s, "moved", display, **signed)[0],
          ["signed out", "Arclet ID refused: account", "player 2 Studio", "Arclet ID Studio linked to player 2"])
    s = open_("arclet-id").wait(12).snap()
    run(s, "guest", display, ARCLET_SIM_NETWORK="guest", ARCLET_SIM_ID="Andrii")

    # ---------------- Friends
    check(f"{display}: Friends without an account lead to Arclet ID",
          run(open_("friends").snap().press("A"), "friends-out", display, **online)[0], ["next: arclet-id"])
    s = open_("friends").wait(12).snap().press("DOWN DOWN A").wait(14).snap().press("A").snap().press("A")
    check(f"{display}: a friend, then Chat", run(s, "friends", display, **signed)[0],
          ["social contacts  ", "social profile Olena ", "next: chat"])
    s = open_("friends").wait(12).press("DOWN " * 4 + "A").wait(14).snap().press("A A").wait(5).press("RIGHT A").wait(14).snap()
    check(f"{display}: accept a request", run(s.press("A").wait(14), "accept", display, **signed)[0],
          ["social contacts  ", "social profile Marko ", "social accept Marko ", "social contacts  "])
    s = open_("friends").wait(12).press("A").wait(14).snap().press("A A").wait(5).snap().press("DOWN A").wait(14).press("A")
    s.wait(14).press("A").wait(14).press("A DOWN DOWN A").wait(14).snap().press("UP UP A").wait(14).snap()
    check(f"{display}: my status and games", run(s, "me", display, lang="uk", **signed)[0],
          ["social contacts  ", "social profile  ", "social status Andrii away", "social contacts  ", "social profile  ",
           "social activity Andrii ", "social activity Andrii "])
    s = open_("friends").wait(12).press("DOWN A").type("nobody").wait(14).snap().press("A").wait(14).press("DOWN " * 6 + "A").wait(14).snap()
    check(f"{display}: an unknown nick, the second page", run(s, "find", display, **signed)[0],
          ["social contacts  ", "social profile nobody ", "social contacts  ", "social contacts  "])

    # ---------------- Chat
    s = open_("chat").wait(12).snap().press("A").wait(25).snap().press("DOWN A").snap().press("A").press("B " * 4)
    said, _ = run(s, "chat", display, lang="uk", **signed)
    check(f"{display}: a conversation is marked as read", said[:3],
          ["social contacts  ", "social history Olena ", "social read Olena "])
    actions = "DOWN " * 5
    s = open_("chat").wait(12).press("A").wait(25).press(actions + "DOWN A").snap().press("DOWN A").wait(40).snap()
    s.press(actions + "A").type("yes").wait(40).snap()
    check(f"{display}: a quick reply and a typed message", [x for x in run(s, "send", display, **signed)[0] if "send" in x],
          ["social send Olena Play?", "social send Olena yes"])
    s = open_("chat").wait(12).press("A").wait(25).press("UP UP A").wait(14).snap()
    check(f"{display}: older messages", run(s, "older", display, **signed)[0].count("social history Olena "), 2)
    s = open_("chat").wait(25).snap().press("B")
    check(f"{display}: opened by Friends, B leads back there",
          run(s, "from-friends", display, ARCLET_SIM_ARGUMENT="Olena", **signed)[0],
          ["social history Olena ", "social read Olena ", "next: friends"])

    # Nothing is granted: the apps open and nothing reaches the kernel.
    for app in ("games", "players", "arclet-id", "friends", "chat"):
        s = open_(app).wait(12).press("A RIGHT A DOWN A A UP UP A A")
        check(f"{display}: {app} without permissions", run(s, "denied-" + app, display, ARCLET_SIM_GAMES=few,
                                                           ARCLET_SIM_PERMISSIONS="0", **signed)[0], [])
