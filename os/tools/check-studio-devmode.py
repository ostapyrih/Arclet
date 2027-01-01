#!/usr/bin/env python3
"""Acceptance of developer mode (PLAN Phase 15) on an emulated console that starts without it.

Uses the studio-devmode image of emulator.ini, a developer-signed game and a system app that is
not signed by the project. The buttons do what a person does; the rest goes over the console."""
import argparse
import importlib.util
import os
from pathlib import Path
import re
import tempfile
import time

spec = importlib.util.spec_from_file_location("store", Path(__file__).with_name("check-studio-store.py"))
store = importlib.util.module_from_spec(spec)
spec.loader.exec_module(store)


class Console(store.Console):
    def restart(self):
        """A power cut and a new start with the same flash."""
        self.process.kill()
        self.process.wait()
        self.reader.join()
        self.start()

    def upload(self, command, package, key):
        self.send(f"{command}{len(package)}{key}\n")
        sent = 0
        while sent < len(package):
            if self.wait("[studio] send ", "[studio] rejected", timeout=20).endswith("rejected"):
                return False
            size = int(self.line().split()[1])
            os.write(self.process.stdin.fileno(), package[sent:sent + size])
            sent += size
        return True

    def line(self):
        while (end := self.log.find(b"\n", self.seen)) < 0:
            time.sleep(.05)
        return self.log[self.seen:end].decode("utf-8", "replace").strip()

    def games(self):
        self.send("y")
        start = self.seen
        self.wait("[studio] dev end", timeout=15)
        return re.findall(r"\[studio\] dev (dev\.\S+) \S+ \d+ (\d+) (?:game|driver)", self.log[start:self.seen].decode("utf-8", "replace"))


def expect(what, ok):
    print(("ok   " if ok else "FAIL ") + what, flush=True)
    if not ok:
        raise RuntimeError(what)


def switch(console, out, on, cards):
    """Settings, About, and there the version (five presses) or the Developer row."""
    console.press("R" * cards + "A", .8)
    console.wait("[launcher] start settings", timeout=30)
    console.wait("loaded in", timeout=60)
    time.sleep(3)
    console.press("LA", .5)  # the last of six places
    time.sleep(1)
    console.shot(out, f"about-{'off' if on else 'on'}")
    console.press("DAAAAA" if on else "DDAA", .5)
    console.shot(out, f"ask-{'on' if on else 'off'}")
    console.press("RA", 1.5)  # No is chosen at first
    console.shot(out, f"done-{'on' if on else 'off'}")
    console.press("Aq", 2)


def check(console, out, game, system, key):
    ident = "dev.online-clock"
    console.wait("[dev] off")
    console.wait("[net] connected to")
    time.sleep(3)
    console.press("AAADA", 3)  # a new console: language, Wi-Fi, time zone, no Arclet ID
    console.shot(out, "home")
    console.send("T100\n")
    time.sleep(3)
    expect("without the mode an upload has no answer", b"[studio] send" not in console.log)
    switch(console, out, True, 3)
    expect("the list of the developer's games is empty", console.games() == [])

    expect("a system app without the project's signature is refused",
           console.upload("N", system, "") and "rejected" in console.wait("[studio] rejected", "[studio] installed"))
    expect("the game is taken", console.upload("N", game, key))
    console.wait(f"[studio] installed {ident}")
    console.send(f"I{ident}\n")
    console.wait(f"[launcher] start {ident}")
    time.sleep(2)
    console.press("A", .1)  # it may go online
    console.wait("loaded in")
    time.sleep(4)
    console.press("RR", 1)  # both are saved
    console.press("q", 3)
    console.wait("after unload")
    expect("it is in the library with its saves", [i for i, saves in console.games() if int(saves)] == [ident])

    console.restart()
    console.wait("[dev] ready")
    console.wait("[studio] ready ")
    time.sleep(4)
    expect("both are there after a restart", [i for i, saves in console.games() if int(saves)] == [ident])
    console.shot(out, "library")

    switch(console, out, False, 4)  # after the card that continues the last game
    console.restart()
    console.wait("[dev] off")
    time.sleep(12)
    console.shot(out, "after")
    switch(console, out, True, 3)
    start = len(console.log)
    console.send("l")  # every save
    expect("after the mode was off no game is left", console.games() == [])
    expect("and no save of one", b"dev." not in console.log[start:])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--qemu", required=True)
    parser.add_argument("--factory", type=Path, required=True)
    parser.add_argument("--game", type=Path, required=True, help="online-clock of the SDK, signed by a developer")
    parser.add_argument("--key", type=Path, required=True, help="that developer's public key (dev.pub)")
    parser.add_argument("--system", type=Path, required=True, help="a system app the project did not sign")
    parser.add_argument("--out", type=Path, required=True)
    args = parser.parse_args()
    args.out.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="devmode-") as work:
        console = Console(args.qemu, args.factory, "mono", Path(work), ",restrict=on")
        try:
            check(console, args.out, args.game.read_bytes(), args.system.read_bytes(),
                  " " + args.key.read_text("ascii").strip())
            print("Verified developer mode.")
        except RuntimeError as error:
            console.shot(args.out, "failure")
            raise SystemExit(f"{error}\n" + console.log[-3000:].decode("utf-8", "replace"))
        finally:
            console.process.kill()
            console.process.wait()
            (args.out / "console.log").write_bytes(console.log)


if __name__ == "__main__":
    main()
