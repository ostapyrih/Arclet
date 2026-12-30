# PlatformIO pre-build hook: generate firmware assets, embed the self-test module and games that opt in.
import json
import os
import subprocess
import sys

Import("env")  # noqa: F821  (provided by PlatformIO)

root = env.subst("$PROJECT_DIR")  # noqa: F821
# Always verify before touching generated outputs or reading signing keys.
subprocess.run([sys.executable, "-IB", os.path.join(root, "os", "tools", "pinned_tools.py")],
               check=True, stdout=subprocess.DEVNULL)
games_dir = os.path.join(root, "games")
out_dir = os.path.join(root, "build", "generated")
os.makedirs(out_dir, exist_ok=True)

# System fonts: engine/fonts/*.txt -> engine/font_data.cpp
sys.path.insert(0, os.path.join(root, "os", "tools"))
from pinned_tools import released_module
released_module("sdk", "sdk/tools/arcfont.py").build_system_fonts(root, os.path.join(root, "engine", "font_data.cpp"))

# Developer or release build. A release (ARCLET_RELEASE=1) trusts no dev key and no unsigned
# module, so its embedded modules are signed with the store's key and certificate.
release = os.environ.get("ARCLET_RELEASE") == "1"
env.Append(CPPDEFINES=[("ARCLET_DEV_MODE", 0 if release else 1)])  # noqa: F821
if release:
    store_key = os.path.join(root, "keys", "publishers", "store.key")
    store_cert = os.path.join(root, "keys", "publishers", "store.cert")
    os.environ.setdefault("ARCLET_SIGN_KEY", store_key)
    if os.environ["ARCLET_SIGN_KEY"] == store_key:
        os.environ.setdefault("ARCLET_SIGN_CERT", store_cert)
    if not os.path.exists(os.environ["ARCLET_SIGN_KEY"]):
        sys.exit("release build: no signing key for the embedded modules (keys/publishers/store.key or ARCLET_SIGN_KEY)")

# Trusted module keys: keys/*.pub -> build/generated/arc_keys.h (dev key made on first developer build)
sys.path.insert(0, os.path.join(root, "os", "tools"))
import arckeys  # noqa: E402
if not release:
    arckeys.dev_key()
arckeys.header(os.path.join(out_dir, "arc_keys.h"), dev=not release)

# Dedicated Network private-test authority. Never put this in keys/*.pub:
# those keys also authorize permanent Store apps and firmware updates.
test_signer = os.path.join(root, "os", "test-signing.pub")
if os.path.isfile(test_signer):
    with open(test_signer, encoding="ascii") as f:
        pub = f.read().strip()
    if (len(pub) != 64 or any(c not in "0123456789abcdef" for c in pub)
            or len(set(bytes.fromhex(pub))) == 1 or pub == "01" + "00" * 31):
        sys.exit("os/test-signing.pub: expected a dedicated lowercase Ed25519 public key")
    if release and pub == "9109db55f79797a396462fb895c2adcea7e8683c2f3056c07a5475155537b73e":
        sys.exit("release build: refusing private-test fixture public key")
    env.Append(CPPDEFINES=[("ARCLET_TEST_SIGNER_HEX", env.StringifyMacro(pub))])  # noqa: F821

# Build id shown in About: the git commit (+ "-dirty" with local changes).
try:
    rev = subprocess.run(["git", "-C", root, "describe", "--always", "--dirty"], capture_output=True, text=True).stdout.strip()
except OSError:
    rev = ""
env.Append(CPPDEFINES=[("ARCLET_BUILD_ID", env.StringifyMacro(rev or "dev"))])  # noqa: F821

# System version and what an update must match (spec 8.1): the board (this env) and
# the flash layout (the partition table's file name).
version = open(os.path.join(root, "os", "version.txt")).read().strip()
parts = os.path.splitext(os.path.basename(env.GetProjectOption("board_build.partitions")))[0]  # noqa: F821
env.Append(CPPDEFINES=[("ARCLET_VERSION", env.StringifyMacro(version)),  # noqa: F821
                       ("ARCLET_BOARD_ID", env.StringifyMacro(env["PIOENV"])),  # noqa: F821
                       ("ARCLET_PARTITIONS", env.StringifyMacro(parts))])  # noqa: F821

# "embedded": true in game.json puts a module into the firmware image: a game from games/,
# or a system app from apps/ the console needs without a network. A newer app from the
# catalog replaces the built-in one (library::scan). Apps carry only this chip's code.
mcu = env.BoardConfig().get("build.mcu")  # noqa: F821
apps_dir = os.path.join(root, "apps")
entries = []
for gdir in [os.path.join(top, name) for top in (games_dir, apps_dir) for name in sorted(os.listdir(top))]:
    gid = os.path.basename(gdir)
    if not os.path.isdir(gdir):
        continue
    meta_path = os.path.join(gdir, "game.json")
    meta = json.load(open(meta_path, encoding="utf-8")) if os.path.exists(meta_path) else {}
    if meta.get("embedded") is not True:
        continue
    subprocess.run([sys.executable, os.path.join(root, "os", "tools", "build_game.py"), gdir], check=True)
    name = meta.get("name", {}).get("en", gid)
    if (meta.get("kind") == "system") != (os.path.dirname(gdir) == apps_dir):
        sys.exit(f"{meta_path}: system apps live in apps/, games in games/")
    file = f"{gid}.{mcu}.arc" if meta.get("kind") == "system" else f"{gid}.arc"
    with open(os.path.join(root, "build", "games", file), "rb") as f:
        blob = f.read()
    print(f"embedded {file}: {len(blob)} B")
    entries.append((gid, name, blob))

lines = ["// Generated by os/tools/pio_build_games.py. Do not edit.", "#pragma once", "#include <array>", "#include <stddef.h>",
         "#include <stdint.h>", "", "struct EmbeddedGame { const char *id; const char *name; const uint8_t *image; size_t size; };", ""]
for i, (gid, name, blob) in enumerate(entries):
    body = ",".join(str(b) for b in blob)
    lines.append(f"alignas(4) static const uint8_t kGame{i}[] = {{{body}}};")
lines.append("")
lines.append(f"static const std::array<EmbeddedGame, {len(entries)}> kEmbeddedGames = {{{{")
for i, (gid, name, blob) in enumerate(entries):
    lines.append(f'  {{"{gid}", "{name}", kGame{i}, sizeof(kGame{i})}},')
lines.append("}};")


def write_header(name, text):
    path = os.path.join(out_dir, name)
    if not os.path.exists(path) or open(path).read() != text:
        open(path, "w").write(text)


write_header("embedded_games.h", "\n".join(lines) + "\n")

# The update self-check loads and runs this module (kernel.cpp). It is signed like a Store
# game, so the check also covers signatures. Only this board's architecture is embedded.
subprocess.run([sys.executable, os.path.join(root, "os", "tools", "build_game.py"),
                os.path.join(root, "os", "selftest")], check=True)
with open(os.path.join(root, "build", "games", f"os-selftest.{mcu}.arc"), "rb") as f:
    probe = f.read()
write_header("self_test.h", "// Generated by os/tools/pio_build_games.py from os/selftest. Do not edit.\n#pragma once\n"
             "#include <stdint.h>\n\n"
             f"alignas(4) static const uint8_t kSelfTestModule[] = {{{','.join(map(str, probe))}}};\n")
