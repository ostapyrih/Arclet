#!/usr/bin/env python3
"""Build one game directory (games/<id>/) into build/games/<id>.arc.

Usage: build_game.py games/<id>

games/<id>/game.json:
  {"id": "...", "name": {"uk": "...", "en": "..."}, "type": "native" | "arduboy",
   "source": {"vendored": "third_party/..."}   # optional: sources live elsewhere in the repo
   "license": "..."}

native  - C/C++ sources with game_main(const SystemApi*), see engine/include/arclet/system_api.h
arduboy - an unmodified Arduboy sketch (.ino + .h/.cpp), built against the Arduboy2
          library from third_party/ with sdk/arduboy2 patches and overlays applied.
"""
import glob
import json
import os
import re
import shutil
import subprocess
import sys

from pinned_tools import released_module, verify

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
BUILD = os.path.join(ROOT, "build")

# Same compilers as the firmware (ESP-IDF 5+/6 toolchain). Every game is built once per
# architecture; arcpack puts all segments into one .arc (spec 3.5).
_PKGS = os.path.expanduser("~/.platformio/packages")
ARCH_TOOLCHAINS = {
    "esp32": os.path.join(_PKGS, "toolchain-xtensa-esp-elf/bin/xtensa-esp32-elf-"),
    "esp32s3": os.path.join(_PKGS, "toolchain-xtensa-esp-elf/bin/xtensa-esp32s3-elf-"),
}
TOOLCHAIN = ARCH_TOOLCHAINS["esp32"] if os.path.exists(ARCH_TOOLCHAINS["esp32"] + "gcc") else None

COMMON = [
    "-Os", "-g0", "-fno-common",
    "-fno-tree-loop-distribute-patterns",   # no hidden memset/memcpy calls inside mini libc
    "-mtext-section-literals",              # literals live next to code (in text)
    "-ffunction-sections", "-fdata-sections",
    "-Wall", "-Werror=dangling-pointer", "-Werror=return-local-addr", "-Wno-unused-variable", "-Wno-unused-function",
]
C = ["-std=gnu11", "-ffreestanding", "-fno-builtin", "-Werror=implicit-function-declaration"]
CXX = ["-std=gnu++17", "-fno-exceptions", "-fno-rtti", "-fno-threadsafe-statics", "-fno-use-cxa-atexit"]


def run(cmd, **kw):
    r = subprocess.run(cmd, **kw)
    if r.returncode:
        sys.exit(f"build_game: failed: {' '.join(cmd[:3])} ...")


def prepare_arduboy2():
    """Upstream Arduboy2 + our patches + our hardware overlay -> build/arduboy2/src."""
    dst = os.path.join(BUILD, "arduboy2")
    shutil.rmtree(dst, ignore_errors=True)
    shutil.copytree(os.path.join(ROOT, "build/toolchain/sdk/third_party", "arduboy2", "src"), os.path.join(dst, "src"))
    for patch in sorted(glob.glob(os.path.join(ROOT, "build", "toolchain", "sdk", "sdk", "arduboy2", "patches", "*.patch"))):
        run(["patch", "-s", "-p1", "-d", dst, "-i", patch])
    for f in glob.glob(os.path.join(ROOT, "build", "toolchain", "sdk", "sdk", "arduboy2", "overlay", "*")):
        shutil.copy(f, os.path.join(dst, "src"))
    return os.path.join(dst, "src")


PROTO_RE = re.compile(
    r"^(?!static\b|inline\b|template\b|if\b|else\b|for\b|while\b|switch\b|return\b)"
    r"([A-Za-z_][\w:<>,\s\*&]*?[\s\*&])([A-Za-z_]\w*)\s*\(([^;{}()]*)\)\s*(?:const\s*)?\{",
    re.M)


def ino_to_cpp(ino_files, out_dir):
    """What the Arduino IDE does: concatenate .ino files, add Arduino.h and prototypes."""
    body = "".join(open(f, encoding="utf-8", errors="replace").read() + "\n" for f in ino_files)
    protos = []
    for m in PROTO_RE.finditer(body):
        ret, name = m.group(1).strip(), m.group(2)
        if name in ("setup", "loop") or ret in ("else", "return", "new", "delete"):
            continue
        args = re.sub(r"\s*=\s*[^,]+", "", m.group(3))  # drop default arguments
        protos.append(f"{ret} {name}({args});")
    # Prototypes go after the last #include so user types are known.
    includes = list(re.finditer(r"^\s*#include.*$", body, re.M))
    at = includes[-1].end() if includes else 0
    src = "#include <Arduino.h>\n" + body[:at] + "\n" + "\n".join(protos) + "\n#line 1\n" + body[at:]
    out = os.path.join(out_dir, "sketch.ino.cpp")
    open(out, "w").write(src)
    return out


def load_meta(game_dir):
    path = os.path.join(game_dir, "game.json")
    return json.load(open(path)) if os.path.exists(path) else {}


def resource_path(game_dir, meta):
    if "resources" not in meta:
        return None
    name = meta["resources"]
    if not isinstance(name, str) or not name:
        raise ValueError("resources must name a file inside the game directory")
    path = os.path.realpath(os.path.join(game_dir, name))
    if not path.startswith(os.path.realpath(game_dir) + os.sep) or not os.path.isfile(path):
        raise ValueError("resources must name a file inside the game directory")
    return path


def achievement_header(meta, obj_dir):
    awards = meta.get("achievements", [])
    if not isinstance(awards, list):
        raise ValueError("achievements must be an array")
    seen = set()
    with open(os.path.join(obj_dir, "achievements.h"), "w", encoding="utf-8") as header:
        print("#pragma once\n#include <arclet/arclet.h>\nnamespace achievements {", file=header)
        for item in awards:
            if not isinstance(item, dict):
                raise ValueError("invalid achievement")
            code, title, goal = item.get("id"), item.get("title"), item.get("goal", 1)
            if (not isinstance(code, str) or not re.fullmatch("[a-z][a-z0-9_]{0,23}", code)
                    or code in seen or not isinstance(title, str) or not title.strip()
                    or not title.isprintable() or len(title.encode()) > 48
                    or type(goal) is not int or not 1 <= goal <= 2147483647):
                raise ValueError(f"invalid or duplicate achievement: {code}")
            seen.add(code)
            literal = json.dumps(title, ensure_ascii=False)
            print(f'constexpr arc::Achievement a_{code}{{"{code}", {literal}, {goal}}};', file=header)
        print("}", file=header)


SDK = os.path.join(ROOT, "build", "toolchain", "sdk")


def uses_3d(meta):
    """Games that list the "3d" feature draw through the console's render3d driver."""
    return any("3d" in meta.get(k, {}).get("features", []) for k in ("requires", "uses"))


def add_3d(meta, sources):
    if "jet" in meta:
        raise ValueError('"jet" is gone: Jet is the console\'s 3D driver now; list the "3d" feature instead')
    if uses_3d(meta):
        sources.append(os.path.join(SDK, "sdk", "r3d", "r3d.cpp"))


def driver_sources(incs):
    """soft3d, the software render3d driver from the pinned SDK (Jet underneath),
    for the firmware's driver package and for the simulator."""
    profile = os.path.join(SDK, "sdk", "drivers", "soft3d")
    incs.insert(0, "-I" + profile)
    jet = os.path.join(SDK, "third_party", "jet", "src")
    return [os.path.join(jet, n) for n in ("Material.cpp", "Renderer.cpp", "Texture.cpp", "TrigLUT.cpp")] + \
        [os.path.join(profile, "driver.cpp")]


def jet_notice(obj_dir):
    """Jet's MIT notice travels inside every package that carries its code."""
    notice = os.path.join(obj_dir, "jet_license.c")
    with open(os.path.join(SDK, "third_party", "jet", "LICENSE"), encoding="utf-8") as license_file:
        with open(notice, "w") as out:
            print("const char arclet_jet_license[] = " + json.dumps(license_file.read()) + ";", file=out)
    return notice


def main():
    verify()
    arches = {a: t for a, t in ARCH_TOOLCHAINS.items() if os.path.exists(t + "gcc")}
    if not arches:  # checked here: the simulator imports this module without it
        sys.exit("build_game: Xtensa toolchain not found; run `pio run` once to install it")
    game_dir = os.path.abspath(sys.argv[1])
    meta_path = os.path.join(game_dir, "game.json")
    meta = json.load(open(meta_path)) if os.path.exists(meta_path) else {}
    game_id = meta.get("id", os.path.basename(game_dir.rstrip("/")))
    kind = meta.get("type", "native")
    src_dir = os.path.join(ROOT, meta["source"]["vendored"]) if "source" in meta else game_dir

    obj_dir = os.path.join(BUILD, "games", game_id)
    shutil.rmtree(obj_dir, ignore_errors=True)
    os.makedirs(obj_dir)

    incs = ["-I" + os.path.join(ROOT, "build/toolchain/sdk/engine/include"), "-I" + os.path.join(ROOT, "build", "toolchain", "sdk", "sdk", "include"), "-I" + src_dir]
    released_module("sdk", "sdk/tools/services.py").header(meta, obj_dir)
    achievement_header(meta, obj_dir)
    incs.append("-I" + obj_dir)
    if os.path.exists(os.path.join(game_dir, "assets.json")):  # -> #include "assets.h"
        arcasset = released_module("sdk", "sdk/tools/arcasset.py")
        asset_dir = os.path.join(BUILD, "assets", game_id)
        arcasset.build(game_dir, os.path.join(asset_dir, "assets.h"))
        incs.append("-I" + asset_dir)
    sources = sorted(glob.glob(os.path.join(src_dir, "*.c")) + glob.glob(os.path.join(src_dir, "*.cpp")))
    driver = meta.get("kind") == "driver"
    if driver:  # a driver module has its own start-up code and no game_main
        if meta.get("driver") != "soft3d":
            sys.exit("build_game: the only driver built here is soft3d")
        sources += driver_sources(incs) + [os.path.join(SDK, "sdk", "drivers", "runtime", "entry.cpp"),
                                           os.path.join(SDK, "sdk", "runtime", "mini_libc.c"), jet_notice(obj_dir)]
    else:
        add_3d(meta, sources)
        sources += sorted(glob.glob(os.path.join(ROOT, "build", "toolchain", "sdk", "sdk", "runtime", "*.c*")))
    if meta.get("kind") == "system":  # the System API and arc::ui belong to this repository
        incs.append("-I" + os.path.join(ROOT, "os"))
    java_runtime = os.path.realpath(game_dir) == os.path.join(ROOT, "apps", "j2me")
    if meta.get("kind") == "system" and not java_runtime:  # arc::ui is the firmware's (system/ui_api.h)
        sources += [os.path.join(ROOT, "os", "system", "link", "ui_link.cpp")]
    # A resource file is a byte range; the game defines its block format and index.
    flash = meta.get("flash_xip", False) or "resources" in meta
    assembly = None
    if flash:
        if kind != "native" or java_runtime:
            sys.exit("build_game: flash_xip and resources are for native games")
        path = resource_path(game_dir, meta)
        binary = os.path.join(obj_dir, "resources.bin")
        if path:
            shutil.copyfile(path, binary)
        else:
            open(binary, "wb").close()
        assembly = os.path.join(obj_dir, "flash.S")
        with open(assembly, "w") as f:
            f.write('.section .arc.xip,"a"\n.long 0x32504958, __arc_writable_offset\n'
                    f'.long {os.path.getsize(binary)}, __arc_ram_offset\n'
                    f'.section .arc.resources,"a"\n.incbin {json.dumps(binary)}\n.balign 16\n')
        sources.append(assembly)
    libraries = ["-Wl,--undefined=arclet_jet_license", "-lm"] if driver else []
    if java_runtime:
        sources += [os.path.join(src_dir, name + ".cpp") for name in
                    ("vm/link", "vm/vm", "vm/natives", "vm/inflate", "midp/png", "midp/natives")]
        libraries = ["-Wl,--start-group", "-lstdc++", "-lm", "-lc", "-lgcc", "-lpthread_stubs", "-lnosys", "-Wl,--end-group"]

    if kind == "arduboy":
        lib = prepare_arduboy2()
        incs += ["-I" + os.path.join(ROOT, "build", "toolchain", "sdk", "sdk", "arduino"), "-I" + lib,
                 "-I" + os.path.join(ROOT, "build", "toolchain", "sdk", "sdk", "arduboytones")]
        inos = sorted(glob.glob(os.path.join(src_dir, "*.ino")))
        if inos:
            sources.append(ino_to_cpp(inos, obj_dir))
        sources += sorted(glob.glob(os.path.join(lib, "*.cpp")))
        sources += sorted(glob.glob(os.path.join(ROOT, "build", "toolchain", "sdk", "sdk", "arduino", "src", "*.c*")))
        sources += sorted(glob.glob(os.path.join(ROOT, "build", "toolchain", "sdk", "sdk", "arduboytones", "*.cpp")))
    elif kind != "native":
        sys.exit(f"build_game: unknown game type {kind!r}")

    elfs = []
    for arch, tc in arches.items():
        arch_dir = os.path.join(obj_dir, arch)
        os.makedirs(arch_dir, exist_ok=True)
        objs = []
        for i, src in enumerate(sources):
            obj = os.path.join(arch_dir, f"{i:02d}_{os.path.basename(src)}.o")
            if src == assembly:
                run([tc + "gcc", "-c", src, "-o", obj])
            else:
                is_c = src.endswith(".c")
                run([tc + ("gcc" if is_c else "g++"), *COMMON, *(C if is_c else CXX), *incs, "-c", src, "-o", obj])
            objs.append(obj)
        elf = os.path.join(BUILD, "games", f"{game_id}.{arch}.elf")
        run([tc + "gcc", "-nostdlib", "-T", os.path.join(ROOT, "build", "toolchain", "sdk", "sdk", "ld", "arc_module.ld"),
             "-Wl,--emit-relocs", "-Wl,--no-relax", "-Wl,--gc-sections", "-Wl,--no-undefined",
             *objs, *libraries, "-lgcc", "-o", elf])
        elfs += ["--elf", f"{arch}={elf}"]
    sys.path.insert(0, os.path.join(ROOT, "os", "tools"))
    import arckeys
    key = os.environ.get("ARCLET_SIGN_KEY") or arckeys.dev_key()  # release builds pass the project key
    pack = [sys.executable, os.path.join(ROOT, "os", "tools", "arcpack.py"),
            os.path.join(BUILD, "games", f"{game_id}.arc"), game_id, *elfs]
    if "--memory-report" in sys.argv[2:] and not java_runtime:
        pack += ["--memory-report"]
    pack += ["--key", key]
    if os.environ.get("ARCLET_SIGN_CERT"):
        pack += ["--cert", os.environ["ARCLET_SIGN_CERT"]]
    if os.path.exists(meta_path):
        pack += ["--meta", meta_path]
    if flash:
        pack += ["--flash"]
        if not meta.get("flash_xip", True):
            pack += ["--stream-resources"]
    if meta.get("server"):
        source = os.path.realpath(os.path.join(game_dir, meta["server"]))
        if not source.startswith(os.path.realpath(game_dir) + os.sep + "server" + os.sep) or not source.endswith(".cpp"):
            raise ValueError("server must be a C++ source inside the game server/ directory")
        wasm = os.path.join(obj_dir, "server.wasm")
        run(["clang++", "--target=wasm32", "-mbulk-memory", "-Oz", "-nostdlib", "-fno-exceptions", "-fno-rtti",
             "-I" + os.path.join(ROOT, "build/toolchain/sdk/sdk/include"), "-Wl,--no-entry,--strip-all,--max-memory=262144",
             *(["-Wl,--export=arc_world"] if "world" in meta or meta.get("sessions", {}).get("save") else []), source, "-o", wasm])
        pack += ["--server", wasm]
    run(pack)
    if meta.get("per_arch_download") or (meta.get("kind") == "system" and meta.get("embedded")):
        for arch in arches:
            out = os.path.join(BUILD, "games", f"{game_id}.{arch}.arc")
            elf = os.path.join(BUILD, "games", f"{game_id}.{arch}.elf")
            run([*pack[:2], out, game_id, "--elf", f"{arch}={elf}",
                 *pack[pack.index("--key"):]])


if __name__ == "__main__":
    main()
