#!/usr/bin/env python3
"""Build a game for the desktop simulator: build/sim/<id> (a host executable).

  sim_build.py games/<id>        -> build/sim/<id>
  sim_build.py launcher          -> build/sim/launcher (the system menu, os/launcher)
Window mode is compiled in when `sdl2-config` is on PATH; otherwise headless only.
"""
import glob
import json
import os
import shutil
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor

from pinned_tools import STUDIO, released_module, verify
import build_game as bg  # noqa: E402

ROOT, BUILD = bg.ROOT, bg.BUILD


def main():
    verify()
    if sys.argv[1] == "launcher":
        game_dir = os.path.join(ROOT, "os", "launcher")
        meta = {"id": "launcher", "type": "native"}
    else:
        game_dir = os.path.abspath(sys.argv[1])
        meta = bg.load_meta(game_dir)
    game_id = meta.get("id", os.path.basename(game_dir.rstrip("/")))
    kind = meta.get("type", "native")
    src_dir = os.path.join(ROOT, meta["source"]["vendored"]) if "source" in meta else game_dir
    obj_dir = os.path.join(BUILD, "sim", "obj", game_id)
    shutil.rmtree(obj_dir, ignore_errors=True)
    os.makedirs(obj_dir)

    incs = ["-I" + os.path.join(ROOT, p) for p in (".", "build/toolchain/sdk/engine/include", "build/toolchain/sdk/sdk/include", "os/sim")] + ["-I" + str(STUDIO / "studio/simulator"), "-I" + src_dir]
    released_module("sdk", "sdk/tools/services.py").header(meta, obj_dir)
    bg.achievement_header(meta, obj_dir)
    incs.append("-I" + obj_dir)
    if os.path.exists(os.path.join(game_dir, "assets.json")):  # -> #include "assets.h"
        arcasset = released_module("sdk", "sdk/tools/arcasset.py")
        asset_dir = os.path.join(BUILD, "assets", game_id)
        arcasset.build(game_dir, os.path.join(asset_dir, "assets.h"))
        incs.append("-I" + asset_dir)
    sources = sorted(glob.glob(os.path.join(src_dir, "*.c")) + glob.glob(os.path.join(src_dir, "*.cpp")))
    bg.add_3d(meta, sources)
    if bg.uses_3d(meta):  # the simulator links the software 3D driver in, as a board loads it
        sources += bg.driver_sources(incs)
    if game_id == "launcher":
        sources += [os.path.join(src_dir, "sim", "sim_launcher.cpp"), *sorted(glob.glob(os.path.join(ROOT, "os", "system", "*.cpp")))]
        incs.append("-I" + os.path.join(ROOT, "os"))
    if meta.get("kind") == "system":  # a system app: the launcher's widgets and the kernel's store calls
        launcher = os.path.join(ROOT, "os", "launcher")
        sources += [os.path.join(launcher, "launcher.cpp"), os.path.join(launcher, "ui_text.cpp"),
                    os.path.join(launcher, "sim", "sim_sysapp.cpp"), *sorted(glob.glob(os.path.join(ROOT, "os", "system", "*.cpp")))]
        sources += [os.path.join(ROOT, "os", "kernel", name) for name in ("sysapp.cpp", "app_bridge.cpp")]
        incs.append("-I" + os.path.join(ROOT, "os"))
    if kind == "arduboy":
        lib = bg.prepare_arduboy2()
        incs += ["-I" + os.path.join(ROOT, "build", "toolchain", "sdk", "sdk", "arduino"), "-I" + lib, "-I" + os.path.join(ROOT, "build", "toolchain", "sdk", "sdk", "arduboytones")]
        inos = sorted(glob.glob(os.path.join(src_dir, "*.ino")))
        if inos:
            sources.append(bg.ino_to_cpp(inos, obj_dir))
        sources += sorted(glob.glob(os.path.join(lib, "*.cpp")))
        sources += sorted(glob.glob(os.path.join(ROOT, "build", "toolchain", "sdk", "sdk", "arduino", "src", "*.cpp")))
        sources += sorted(glob.glob(os.path.join(ROOT, "build", "toolchain", "sdk", "sdk", "arduboytones", "*.cpp")))
    sources += sorted(glob.glob(os.path.join(ROOT, "engine", "*.cpp")))
    sources += [str(STUDIO / "studio/simulator/image_out.cpp")]
    sources += sorted(glob.glob(os.path.join(ROOT, "os", "sim", "*.cpp")))

    version = open(os.path.join(ROOT, "os", "version.txt"), encoding="utf-8").read().strip()
    flags = ["-O1", "-g", "-DARCLET_SIM=1", "-DARCLET_VERSION=" + json.dumps(version),
             "-Wall", "-Wno-unused-function"]
    if game_id == "launcher":
        flags.append("-DARCLET_SIM_LAUNCHER")
    if meta.get("kind") == "system":
        import arcpack
        flags.append(f"-DARCLET_SIM_APP_PERMISSIONS={arcpack.bits(meta['permissions'], arcpack.PERMISSIONS, 'permission')}")
    if resource := bg.resource_path(game_dir, meta):
        bundled = os.path.join(obj_dir, "resources.bin")
        shutil.copyfile(resource, bundled)
        flags.append("-DARCLET_SIM_RESOURCES=" + json.dumps(bundled))
    if "ram" in meta:
        flags.append(f"-DARCLET_SIM_RAM_MIN={int(meta['ram'])}")
    if bg.uses_3d(meta):
        flags.append("-DARCLET_SIM_R3D=1")
    if any("local" in meta.get(k, {}).get("features", []) for k in ("requires", "uses")):
        flags.append('-DARCLET_LOCAL_GAME="' + game_id + '"')
    if meta.get("sessions") or meta.get("server") or any("match" in meta.get(k, {}).get("features", []) for k in ("requires", "uses")):
        flags.append("-DARCLET_SIM_MATCH")
        incs.append("-I" + os.path.join(ROOT, "os"))
        sources.append(os.path.join(ROOT, "os/kernel/loader/sha512.cpp"))
    # Returning a local's address is a hard error; clang (macOS) and GCC (Linux) name it differently.
    is_clang = "clang" in subprocess.check_output(["c++", "--version"], text=True)
    flags.append("-Werror=return-stack-address" if is_clang else "-Werror=return-local-addr")
    if kind == "arduboy":  # upstream sketches: their style warnings are not ours to fix
        flags += ["-Wno-deprecated-declarations", "-Wno-unknown-warning-option", "-Wno-unary-op-written-as-compound-assignment"]
    libs = ["-lz"]
    sdl = shutil.which("sdl2-config") or next(
        (p for p in (os.path.expanduser("~/.local/bin/sdl2-config"), "/opt/homebrew/bin/sdl2-config",
                     "/usr/local/bin/sdl2-config") if os.path.exists(p)), None)
    if sdl:
        flags += ["-DARCLET_SIM_SDL=1"] + subprocess.check_output([sdl, "--cflags"], text=True).split()
        libs += subprocess.check_output([sdl, "--libs"], text=True).split()
    objs = [os.path.join(obj_dir, f"{i:02d}_{os.path.basename(src)}.o") for i, src in enumerate(sources)]

    def compile_one(src, obj):
        cmd = ["cc", "-std=gnu11"] if src.endswith(".c") else ["c++", "-std=gnu++17"]
        bg.run(cmd + flags + incs + ["-c", src, "-o", obj])

    with ThreadPoolExecutor(os.cpu_count()) as pool:
        list(pool.map(compile_one, sources, objs))
    out = os.path.join(BUILD, "sim", game_id)
    bg.run(["c++", *objs, *libs, "-o", out])
    print(f"sim_build: {out}{' (window + headless)' if '-DARCLET_SIM_SDL=1' in flags else ' (headless only: SDL2 not found)'}")


if __name__ == "__main__":
    main()
