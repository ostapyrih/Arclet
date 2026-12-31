"""Arclet OS workspace

  ./arclet test                          host and simulator regression tests
  ./arclet bootstrap-toolchain           prepare the pinned SDK and Studio cache
  ./arclet verify-toolchain              verify SDK/Studio release inputs
  ./arclet flash [PIO options]           flash OS via USB (ARCLET_ENV=breadboard-mono)
  ./arclet release [changes-en [changes-uk]]  local signed release build
  ./arclet j2me <game.jar> [options]     convert or install Java ME games
  ./arclet run [--profiles | --profile NAME]  boot or inspect the OS emulator
  ./arclet build <bundled-dir>           signed package in build/games/
  ./arclet sim <bundled-dir | launcher> [options]  host simulator
  ./arclet online <bundled-dir> --nick NAME       online simulator

Game development: install Arclet-CLI and use arclet directly or ./arclet dev <args>.
new, sdk, login, logout, services, upload, usb, and external or SDK-pinned game
projects use the installed CLI. No implicit Network sync on build, sim or run.
"""
from importlib.util import find_spec
import os
from pathlib import Path
import shutil
import subprocess
import sys

ROOT = str(Path(__file__).resolve().parents[2])
TOOLS = os.path.join(ROOT, "os", "tools")
sys.path.insert(0, str(Path(__file__).parent))
from pinned_tools import verify  # noqa: E402
sys.path.insert(0, TOOLS)
from local_project import game_id, bundled  # noqa: E402


def developer(*args):
    # Never resolve the same-named checkout script on PATH. The shell entry
    # runs in isolated mode, using only the active interpreter's packages.
    if find_spec("arclet_cli") is None:
        sys.exit("Install Arclet-CLI in the active Python environment: "
                 "https://github.com/ostapyrih/Arclet-CLI (see README for SDK setup). "
                 "Bundled OS targets do not need the CLI.")
    os.execv(sys.executable, [sys.executable, "-I", "-m", "arclet_cli", *args])


def py(script, *args):
    result = subprocess.run([sys.executable, os.path.join(TOOLS, script), *args])
    if result.returncode:
        sys.exit(result.returncode)


def cmd_build(args):
    if not args or args[0].startswith("-") or not bundled(args[0]):
        developer("build", *args)
    if len(args) != 1:
        sys.exit("usage: ./arclet build <bundled-dir>")
    verify()
    py("build_game.py", args[0], "--memory-report")


def cmd_sim(args):
    if not args or (args[0] != "launcher" and not bundled(args[0])):
        developer("sim", *args)
    verify()
    py("sim_build.py", args[0])
    name = "launcher" if args[0] == "launcher" else game_id(args[0])
    exe = os.path.join(ROOT, "build", "sim", name)
    sys.exit(subprocess.run([exe, *args[1:]]).returncode)


def cmd_studio(command, args):
    # Use the actual parser: --profile, --port and other values may come
    # before the positional project. Do not mistake them for paths.
    if command == "run":
        import run as adapter
    else:
        import match as adapter
    _, opts = adapter.parse_args(args)
    if command != "run" or opts.local_firmware or not opts.headless and not opts.port and not opts.devices and not opts.profiles:
        verify()
    if opts.game is not None and not bundled(opts.game):
        developer(command, *args)
    os.execv(sys.executable, [sys.executable, adapter.__file__, *args])


def cmd_flash(args):
    env = os.environ.get("ARCLET_ENV", "breadboard-mono")
    pio = shutil.which("pio") or os.path.expanduser("~/.venvs/platformio-py312/bin/pio")
    sys.exit(subprocess.run([pio, "run", "-e", env, "-t", "upload", *args], cwd=ROOT).returncode)


def cmd_j2me(args):
    verify()
    py("j2me.py", *args)


def cmd_test(args):
    verify()
    py(os.path.join("..", "..", "os", "tests", "run_tools.py"))
    py(os.path.join("..", "..", "os", "tests", "run_ed25519.py"))
    py(os.path.join("..", "..", "os", "tests", "run_admission.py"))
    py(os.path.join("..", "..", "os", "tests", "run_loader.py"))
    py(os.path.join("..", "..", "os", "tests", "run_game_memory.py"))
    py(os.path.join("..", "..", "os", "tests", "run_frame_timing.py"))
    py(os.path.join("..", "..", "os", "tests", "run_frame_api.py"))
    py(os.path.join("..", "..", "os", "tests", "run_r3d.py"))
    py(os.path.join("..", "..", "os", "tests", "run_hid.py"))
    py(os.path.join("..", "..", "os", "tests", "run_profiles.py"))
    py(os.path.join("..", "..", "os", "tests", "run_java_icon.py"))
    py(os.path.join("..", "..", "os", "tests", "run_network.py"))
    py(os.path.join("..", "..", "os", "tests", "run_cloud_database.py"))
    py(os.path.join("..", "..", "os", "tests", "run_studio_link.py"))
    py(os.path.join("..", "..", "os", "tests", "run_background.py"))
    py(os.path.join("..", "..", "os", "tests", "run_app_bridge.py"))
    py(os.path.join("..", "..", "apps", "j2me", "tests", "run_j2me.py"))
    py(os.path.join("..", "..", "os", "tests", "run_update.py"))
    py(os.path.join("..", "..", "os", "tests", "run_store.py"))
    py(os.path.join("..", "..", "os", "tests", "run_store_download.py"))
    py(os.path.join("..", "..", "os", "tests", "run_studio_store.py"))
    py(os.path.join("..", "..", "os", "tests", "run_launcher.py"))
    py(os.path.join("..", "..", "os", "tests", "run_system_ui.py"))
    py(os.path.join("..", "..", "os", "tests", "run_touch.py"))
    py(os.path.join("..", "..", "os", "tests", "run_settings.py"))
    py(os.path.join("..", "..", "os", "tests", "run_store_placement.py"))
    py(os.path.join("..", "..", "os", "tests", "run_apps.py"))
    py(os.path.join("..", "..", "os", "tests", "run_mipi_dma.py"))
    py(os.path.join("..", "..", "os", "tests", "run_scan_sync.py"))
    py(os.path.join("..", "..", "os", "tests", "run_mixer.py"))
    py(os.path.join("..", "..", "os", "tests", "run_http_date.py"))
    py(os.path.join("..", "..", "os", "tests", "run_console.py"))
    py(os.path.join("..", "..", "os", "tests", "run_sim_games.py"))


def cmd_release(args):
    verify()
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
    if len(sys.argv) < 2 or sys.argv[1] in ("--help", "-h", "help"):
        print(__doc__)
        return
    command, *args = sys.argv[1:]
    if command in ("bootstrap-toolchain", "verify-toolchain"):
        opts = ["--bootstrap"] if command == "bootstrap-toolchain" else []
        return py(os.path.join(ROOT, "os", "tools", "pinned_tools.py"), *opts, *args)
    if command == "dev":
        developer(*args)
    if command in ("new", "sdk", "login", "logout", "upload", "services", "usb"):
        developer(command, *args)
    if command in ("run", "online"):
        return cmd_studio(command, args)
    commands = {"test": cmd_test, "flash": cmd_flash, "release": cmd_release,
                "j2me": cmd_j2me, "build": cmd_build, "sim": cmd_sim}
    if command not in commands:
        sys.exit(__doc__)
    commands[command](args)


if __name__ == "__main__":
    try:
        main()
    except (ValueError, OSError) as exc:
        sys.exit(f"arclet: {exc}")
