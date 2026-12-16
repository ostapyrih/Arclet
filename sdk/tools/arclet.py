#!/usr/bin/env python3
"""Arclet SDK command line.

  ./arclet new <games/my-game> ["My Game"]  new game from the template
  ./arclet new <dir> [name] --sessions     flexible sessions and WASM starter
  ./arclet new <dir> [name] --world        persistent server starter with a shared board
  ./arclet online <dir> --nick NAME        browse online servers or find a match
  ./arclet run                             open Arclet OS with clickable controls
  ./arclet run <game dir | .arc> [--port PORT]  run and profile in QEMU or on a USB console
  ./arclet run <private.arc> --test-build   run a downloaded game in fresh offline Studio flash
  ./arclet run --devices                   list connected serial ports
  ./arclet run --profiles                  list emulator boards; select with --profile NAME
  ./arclet sim <game dir> [sim options]     build for the desktop simulator and run it
                                            (options: --window --display mono --frames N --snap 1,60 ...)
  ./arclet build <game dir>                 build the signed .arc module (build/games/<id>.arc)
  ./arclet login / logout                   connect or disconnect the CLI from Arclet ID
  ./arclet services <game dir> [--watch]    sync SDK settings and Store draft
  ./arclet upload <game dir | .arc>
                                            upload a private build to your developer project
  ./arclet flash                            build the console firmware and flash
                                            it over USB (PlatformIO; env: ARCLET_ENV, default
                                            breadboard-mono)
  ./arclet j2me <game.jar> [options]        convert and install a J2ME game over USB
  ./arclet test                             host tests (signatures, simulator smoke run of every game)
  ./arclet release ["changes" ["зміни"]]     local release build of every board (no dev key; built-in
                                            games signed with the store key), firmware.json signed with
                                            keys/project.key, in dist/<version>/. Usually the Release
                                            workflow on GitHub does this with the CI's "system" key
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


def cmd_online(args):
    py(os.path.join(ROOT, "studio", "match.py"), *args)


def cmd_new(args):
    sessions = "--sessions" in args
    if sessions:
        args.remove("--sessions")
    world = "--world" in args
    if world and sessions:
        sys.exit("Choose one starter")
    if world:
        args.remove("--world")
    if not args:
        sys.exit("usage: arclet new <dir> [name]")
    dst = os.path.abspath(args[0])
    if os.path.exists(dst):
        sys.exit(f"arclet: {dst} already exists")
    gid = os.path.basename(dst)
    name = args[1] if len(args) > 1 else gid.replace("-", " ").title()
    if world or sessions:
        starter = "session-lab" if sessions else "pixel-yard"
        shutil.copytree(os.path.join(ROOT, "sdk", "examples", starter), dst)
        path = os.path.join(dst, "game.json")
        with open(path, encoding="utf-8") as src:
            config = json.load(src)
        config.update(id=gid, name={"en": name}, author="")
        if sessions:
            config["version"] = "0.1.0"
        else:
            config["world"]["player_servers"] = False
        with open(path, "w", encoding="utf-8") as dest:
            json.dump(config, dest, ensure_ascii=False, indent=2)
            dest.write("\n")
        print(f"Created {dst}. Edit game.json and {config['server']}, then run ./arclet build {args[0]}")
        return
    shutil.copytree(os.path.join(ROOT, "sdk", "template"), dst)
    meta = os.path.join(dst, "game.json")
    text = open(meta, encoding="utf-8").read().replace("__ID__", gid).replace("__NAME__", name)
    open(meta, "w", encoding="utf-8").write(text)
    print(f"arclet: new game in {dst}\n  run it:   ./arclet run {os.path.relpath(dst, os.getcwd())}")


def cmd_sim(args):
    if not args:
        sys.exit("usage: arclet sim <game dir> [options]")
    from service_sync import automatic
    automatic(args[0], watch=True)
    py(os.path.join("..", "..", "studio", "sim_build.py"), args[0])
    exe = os.path.join(ROOT, "build", "sim", game_id(args[0]))
    sys.exit(subprocess.run([exe, *args[1:]]).returncode)


def cmd_run(args):
    script = os.path.join(ROOT, "studio", "run.py")
    os.execv(sys.executable, [sys.executable, script, *args])


def cmd_build(args):
    if not args:
        sys.exit("usage: arclet build <game dir>")
    from service_sync import automatic
    automatic(args[0])
    py("build_game.py", args[0], "--memory-report")


def cmd_services(args):
    py("service_sync.py", *args)


def cmd_upload(args):
    py("developer_upload.py", *args)


def cmd_login(args):
    py("developer_cli.py", "login", *args)


def cmd_logout(args):
    py("developer_cli.py", "logout", *args)


def cmd_flash(args):
    env = os.environ.get("ARCLET_ENV", "breadboard-mono")
    pio = shutil.which("pio") or os.path.expanduser("~/.venvs/platformio-py312/bin/pio")
    sys.exit(subprocess.run([pio, "run", "-e", env, "-t", "upload", *args], cwd=ROOT).returncode)


def cmd_j2me(args):
    py("j2me.py", *args)


def cmd_test(args):
    py(os.path.join("..", "..", "os", "tests", "run_ed25519.py"))
    py(os.path.join("..", "..", "os", "tests", "run_loader.py"))
    py(os.path.join("..", "..", "os", "tests", "run_game_memory.py"))
    py(os.path.join("..", "..", "os", "tests", "run_frame_timing.py"))
    py(os.path.join("..", "..", "os", "tests", "run_hid.py"))
    py(os.path.join("..", "..", "os", "tests", "run_profiles.py"))
    py(os.path.join("..", "..", "os", "tests", "run_network.py"))
    py(os.path.join("..", "..", "apps", "j2me", "tests", "run_j2me.py"))
    py(os.path.join("..", "..", "os", "tests", "run_update.py"))
    py(os.path.join("..", "..", "os", "tests", "run_store.py"))
    py(os.path.join("..", "..", "os", "tests", "run_launcher.py"))
    py(os.path.join("..", "..", "os", "tests", "run_mipi_dma.py"))
    py(os.path.join("..", "..", "studio", "tests", "run_sim_games.py"))


def cmd_release(args):
    key = os.path.join(ROOT, "keys", "project.key")
    if not os.path.exists(key):
        sys.exit("arclet: keys/project.key is needed to sign a firmware release (keep it offline otherwise)")
    version = open(os.path.join(ROOT, "os", "version.txt")).read().strip()
    pio = shutil.which("pio") or os.path.expanduser("~/.venvs/platformio-py312/bin/pio")
    sys.path.insert(0, TOOLS)
    import arcrelease
    boards = sorted(arcrelease.envs())
    env = dict(os.environ, ARCLET_RELEASE="1")
    for b in boards:
        print(f"arclet: release build {b}", flush=True)
        if subprocess.run([pio, "run", "-e", b], cwd=ROOT, env=env).returncode:
            sys.exit(f"arclet: {b} did not build")
    out = os.path.join(ROOT, "dist", version)
    if os.path.isdir(out):
        shutil.rmtree(out)
    extra = []
    if args:
        extra += ["--changes-en", args[0]]
    if len(args) > 1:
        extra += ["--changes-uk", args[1]]
    py("arcrelease.py", "--out", out, "--key", key, *extra, *boards)
    print(f"arclet: upload it:\n  gh release create v{version} {os.path.relpath(out, ROOT)}/* --title \"Arclet {version}\"")


def main():
    cmds = {"services": cmd_services, "new": cmd_new, "online": cmd_online, "run": cmd_run, "sim": cmd_sim, "build": cmd_build, "upload": cmd_upload, "flash": cmd_flash, "j2me": cmd_j2me, "test": cmd_test,
            "release": cmd_release, "login": cmd_login, "logout": cmd_logout}
    if len(sys.argv) < 2 or sys.argv[1] not in cmds:
        sys.exit(__doc__)
    cmds[sys.argv[1]](sys.argv[2:])


if __name__ == "__main__":
    main()
