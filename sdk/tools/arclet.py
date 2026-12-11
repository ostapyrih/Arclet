#!/usr/bin/env python3
"""Arclet SDK command line.

  ./arclet new <games/my-game> ["My Game"]  new game from the template
  ./arclet sim <game dir> [sim options]     build for the desktop simulator and run it
                                            (options: --window --display mono --frames N --snap 1,60 ...)
  ./arclet build <game dir>                 build the signed .arc module (build/games/<id>.arc)
  ./arclet flash                            build the firmware with every game in games/ and flash
                                            it over USB (PlatformIO; env: ARCLET_ENV, default
                                            breadboard-mono)
  ./arclet test                             host tests (signatures, simulator smoke run of every game)
"""
import json
import os
import shutil
import subprocess
import sys

TOOLS = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(TOOLS, "..", ".."))


def game_id(d):
    p = os.path.join(d, "game.json")
    return json.load(open(p)).get("id", os.path.basename(os.path.abspath(d))) if os.path.exists(p) else os.path.basename(os.path.abspath(d))


def py(script, *args):
    r = subprocess.run([sys.executable, os.path.join(TOOLS, script), *args])
    if r.returncode:
        sys.exit(r.returncode)


def cmd_new(args):
    if not args:
        sys.exit("usage: arclet new <dir> [name]")
    dst = os.path.abspath(args[0])
    if os.path.exists(dst):
        sys.exit(f"arclet: {dst} already exists")
    gid = os.path.basename(dst)
    name = args[1] if len(args) > 1 else gid.replace("-", " ").title()
    shutil.copytree(os.path.join(ROOT, "sdk", "template"), dst)
    meta = os.path.join(dst, "game.json")
    text = open(meta, encoding="utf-8").read().replace("__ID__", gid).replace("__NAME__", name)
    open(meta, "w", encoding="utf-8").write(text)
    print(f"arclet: new game in {dst}\n  run it:   ./arclet sim {os.path.relpath(dst, os.getcwd())} --window")


def cmd_sim(args):
    if not args:
        sys.exit("usage: arclet sim <game dir> [options]")
    py(os.path.join("..", "..", "studio", "sim_build.py"), args[0])
    exe = os.path.join(ROOT, "build", "sim", game_id(args[0]))
    os.execv(exe, [exe, *args[1:]])


def cmd_build(args):
    if not args:
        sys.exit("usage: arclet build <game dir>")
    py("build_game.py", args[0])


def cmd_flash(args):
    env = os.environ.get("ARCLET_ENV", "breadboard-mono")
    pio = shutil.which("pio") or os.path.expanduser("~/.venvs/platformio-py312/bin/pio")
    sys.exit(subprocess.run([pio, "run", "-e", env, "-t", "upload", *args], cwd=ROOT).returncode)


def cmd_test(args):
    py(os.path.join("..", "..", "os", "tests", "run_ed25519.py"))
    py(os.path.join("..", "..", "os", "tests", "run_loader.py"))
    py(os.path.join("..", "..", "os", "tests", "run_update.py"))
    py(os.path.join("..", "..", "os", "tests", "run_store.py"))
    py(os.path.join("..", "..", "studio", "tests", "run_sim_games.py"))


def main():
    cmds = {"new": cmd_new, "sim": cmd_sim, "build": cmd_build, "flash": cmd_flash, "test": cmd_test}
    if len(sys.argv) < 2 or sys.argv[1] not in cmds:
        sys.exit(__doc__)
    cmds[sys.argv[1]](sys.argv[2:])


if __name__ == "__main__":
    main()
