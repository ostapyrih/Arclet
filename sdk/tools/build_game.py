#!/usr/bin/env python3
"""Build one game directory (games/<id>/) into build/<id>.arc.

Usage: build_game.py games/<id>
Uses the Xtensa toolchain that PlatformIO installs.
"""
import glob
import os
import subprocess
import sys

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
# Same compiler as the firmware: ESP-IDF 5+/6 toolchain first, the old IDF 4.4 one as fallback.
_PKGS = os.path.expanduser("~/.platformio/packages")
TOOLCHAIN = next(
    (p for p in (os.path.join(_PKGS, "toolchain-xtensa-esp-elf/bin/xtensa-esp32-elf-"),
                 os.path.join(_PKGS, "toolchain-xtensa-esp32/bin/xtensa-esp32-elf-"))
     if os.path.exists(p + "gcc")),
    None)
if TOOLCHAIN is None:
    sys.exit("build_game: Xtensa toolchain not found; run `pio run` once to install it")

COMMON = [
    "-Os", "-g0", "-ffreestanding", "-fno-common", "-fno-builtin",
    "-fno-tree-loop-distribute-patterns",   # no hidden memset/memcpy calls
    "-mtext-section-literals",              # literals live next to code (in text)
    "-Wall",
    "-I" + os.path.join(ROOT, "sdk", "include"),
]
C = ["-std=gnu11", "-Werror=implicit-function-declaration"]
CXX = ["-std=gnu++17", "-fno-exceptions", "-fno-rtti", "-fno-threadsafe-statics", "-fno-use-cxa-atexit"]


def run(cmd):
    subprocess.run(cmd, check=True)


def main():
    game_dir = os.path.abspath(sys.argv[1])
    game_id = os.path.basename(game_dir.rstrip("/"))
    out_dir = os.path.join(ROOT, "build", "games")
    os.makedirs(out_dir, exist_ok=True)

    objs = []
    for src in sorted(glob.glob(os.path.join(game_dir, "*.c")) + glob.glob(os.path.join(game_dir, "*.cpp"))):
        obj = os.path.join(out_dir, f"{game_id}_{os.path.basename(src)}.o")
        cc = TOOLCHAIN + ("g++" if src.endswith(".cpp") else "gcc")
        run([cc, *COMMON, *(CXX if src.endswith(".cpp") else C), "-c", src, "-o", obj])
        objs.append(obj)
    if not objs:
        sys.exit(f"no sources in {game_dir}")

    elf = os.path.join(out_dir, f"{game_id}.elf")
    run([TOOLCHAIN + "gcc", "-nostdlib", "-T", os.path.join(ROOT, "sdk", "ld", "arc_module.ld"),
         "-Wl,--emit-relocs", "-Wl,--no-relax", "-Wl,--gc-sections", "-Wl,--no-undefined",
         *objs, "-lgcc", "-o", elf])
    run([sys.executable, os.path.join(ROOT, "sdk", "tools", "arcpack.py"), elf,
         os.path.join(out_dir, f"{game_id}.arc"), game_id])


if __name__ == "__main__":
    main()
