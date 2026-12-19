#!/usr/bin/env python3
"""Store catalog test on the host: catalogs made by arccatalog.py (and broken or forged
ones) must be accepted or refused by the console's C++ code."""
import base64
import json
import os
import struct
import subprocess
import sys
import tempfile

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
sys.path.insert(0, os.path.join(ROOT, "os", "tools"))
import arccatalog  # noqa: E402
from arccatalog import arclet_compat  # noqa: E402
import arckeys  # noqa: E402
import arcpack  # noqa: E402
import arcrelease  # noqa: E402
import ed25519  # noqa: E402

OK, UNSIGNED, UNTRUSTED, BAD_SIG, BAD_CATALOG = range(5)

tmp = tempfile.mkdtemp()
seeds = {name: os.urandom(32) for name in ("project", "dev", "other", "store")}
for name, seed in seeds.items():
    open(os.path.join(tmp, name + ".key"), "w").write(seed.hex() + "\n")
    open(os.path.join(tmp, name + ".pub"), "w").write(ed25519.public_key(seed).hex() + "\n")
with open(os.path.join(tmp, "arc_keys.h"), "w") as f:
    f.write("#pragma once\n#include <stdint.h>\nstruct TrustedKey { const char *name; bool dev_only; uint8_t pub[32]; };\n"
            "static const TrustedKey kTrustedKeys[] = {\n")
    for name, dev_only in (("project", "false"), ("dev", "true")):
        key = ed25519.public_key(seeds[name])
        f.write(f'  {{"{name}", {dev_only}, {{{", ".join(hex(b) for b in key)}}}}},\n')
    f.write("};\nstatic const int kTrustedKeyCount = 2;\n")


def cert(root, name):
    out = os.path.join(tmp, f"{name}-by-{root}.cert")
    arckeys.cert(os.path.join(tmp, root + ".key"), os.path.join(tmp, "store.pub"), name, out)
    return out


def fake_arc(gid, archs=(1, 2), panels=("mono", "color"), version=(0, 1, 0), kind=0, policy=0, min_os=(0, 2, 0)):
    """Header, manifest and segment table: all the catalog reads from a module."""
    kinds = {0: "game", 1: "system", 2: "driver"}
    interfaces = {"core": ((1, 0), True), "gfx": ((1, 0), True)}
    if policy:
        interfaces["online"] = ((1, 0), True)
    if kind == 1:
        interfaces["system"] = ((1, 0), True)
    m = arclet_compat.pack_manifest({
        "kind": kinds[kind], "version": version, "sdk": (0, 2, 0), "min_os": min_os, "os_floor": (0, 2, 0),
        "panels": list(panels), "canvas": {"min": (128, 64), "formats": ["index4"]},
        "requires": {"actions": [], "buttons": ["up"], "axes": 0, "hardware": []},
        "uses": {"actions": [], "buttons": ["up", "a", "b"], "axes": 0, "hardware": []},
        "pointer": "none", "interfaces": interfaces, "permissions": ["net"] if policy else [],
        "ram": 9000, "ram_wanted": 9000, "preview": (0, 0, 0),
        "id": gid, "title_en": gid, "title_uk": gid, "author": "Tester", "net_hosts": ["example.org"]})
    hs, ss = struct.calcsize(arccatalog.HEADER_FMT), struct.calcsize(arccatalog.SEGMENT_FMT)
    major, minor = arcpack.read_abi()
    segs = b"".join(struct.pack(arccatalog.SEGMENT_FMT, a, major, minor, 0, 4, 0, 0, 0, 0) for a in archs)
    if kind:  # system apps and drivers: ArcSystemManifest, then a driver's ArcDriverManifest
        m += struct.pack(arcpack.SYSTEM_FMT, arcpack.ARC_SYSTEM_MANIFEST_MAGIC, struct.calcsize(arcpack.SYSTEM_FMT), 0,
                         0, 0x000200)
    if kind == 2:
        m += struct.pack(arcpack.DRIVER_FMT, arcpack.ARC_DRIVER_MANIFEST_MAGIC, struct.calcsize(arcpack.DRIVER_FMT),
                         1, 1, 1, 0, 0)
    h = struct.pack(arccatalog.HEADER_FMT, 0x304C4341, 1, hs, hs, len(m), hs + len(m), len(archs), policy)
    return h + m + segs + os.urandom(500)


def game(gid, **kw):
    d = os.path.join(tmp, "src", gid)
    os.makedirs(d, exist_ok=True)
    meta = {"id": gid, "name": {"en": gid.title(), "uk": "Гра " + gid}, "description": {"en": "A test"},
            "genre": "test", "license": "MIT",
            "per_arch_download": gid == "store"}
    if "sessions" in kw:
        meta["sessions"] = kw.pop("sessions")
    if kw.pop("icon", False):
        open(os.path.join(d, "icon.png"), "wb").write(base64.b64decode(
            "iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAIAAACQd1PeAAAADElEQVR42mP4z8AAAAMBAQD3A0FDAAAAAElFTkSuQmCC"))
        meta["icon"] = "icon.png"
    json.dump(meta, open(os.path.join(d, "game.json"), "w"))
    open(os.path.join(d, gid + ".arc"), "wb").write(fake_arc(gid, **kw))
    if gid == "store":
        for arch in (1, 2):
            name = f"{gid}.{arccatalog.ARCH_NAMES[arch]}.arc"
            open(os.path.join(d, name), "wb").write(fake_arc(gid, archs=(arch,), **kw))
    return d, os.path.join(d, gid + ".arc")


relay_policy = dict(max_players=4, player_create=True, relay=True, wasm=False)
GAMES = [game("bounce", icon=True),
         game("s3only", archs=(2,), policy=0x53010403, sessions=relay_policy),
         game("future", min_os=(9, 0, 0)), game("store", kind=1)]
DRIVER = game("soft3d", kind=2, panels=("color",))

cases = []


def catalog(name, key="project", cert_path=None, tamper=None, resign=False):
    out = os.path.join(tmp, name)
    arccatalog.make(out, os.path.join(tmp, key + ".key"), cert_path, "2026-12-12", GAMES)
    p = os.path.join(out, "catalog.json")
    if tamper:
        data = tamper(open(p, "rb").read())
        open(p, "wb").write(data)
    if resign:
        open(p + ".sig", "wb").write(arcrelease.sign(open(p, "rb").read(), os.path.join(tmp, key + ".key")))
    return out


def case(name, cat, expect, games=0, mode="-"):
    cases.extend([name, os.path.join(cat, "catalog.json"), os.path.join(cat, "catalog.json.sig"), str(expect),
                  str(games), mode])


good = catalog("good")
bounce = next(g for g in json.load(open(os.path.join(good, "catalog.json")))["games"] if g["id"] == "bounce")
assert base64.b64decode(bounce["icon_base64"]) == bytes([0xE0]) * 256, "icon should be 16x16 RGB332"
sessions = next(g["sessions"] for g in json.load(open(os.path.join(good, "catalog.json")))["games"] if g["id"] == "s3only")
assert sessions == relay_policy, "the signed Store catalog contains only active Sessions policy"
relay_out = os.path.join(tmp, "sessions-only")
relay_dir, relay_arc = GAMES[1]
relay_meta = os.path.join(relay_dir, "game.json")
with open(relay_meta) as source:
    manifest = json.load(source)
with open(relay_meta, "w") as target:
    json.dump(dict(manifest, sessions=dict(relay_policy, save=True)), target)
assert arccatalog.make(relay_out, os.path.join(tmp, "project.key"), None, "2026-12-12", [GAMES[1]])[0]["sessions"] == relay_policy
with open(relay_meta, "w") as target:
    json.dump(dict(manifest, sessions=dict(relay_policy, max_players=5)), target)
try:
    arccatalog.entry(relay_dir, relay_arc, "", relay_out)
except SystemExit as error:
    assert str(error) == "sessions policy differs from package"
else:
    raise AssertionError("unsigned metadata changed the signed Sessions capacity")
with open(relay_meta, "w") as target:
    json.dump(manifest, target)
case("signed_by_project", good, OK, 4, os.path.join(good, "games", "bounce-0.1.0.arc"))
case("store_key_with_cert", catalog("store", key="store", cert_path=cert("project", "store")), OK, 4)
case("cert_for_other_name", catalog("acme", key="store", cert_path=cert("project", "acme")), UNTRUSTED)
case("cert_by_unknown_root", catalog("rogue", key="store", cert_path=cert("other", "store")), UNTRUSTED)
case("store_key_without_cert", catalog("nocert", key="store"), UNTRUSTED)
case("dev_key_in_release", catalog("dev", key="dev"), UNTRUSTED)
case("game_edited", catalog("edited", tamper=lambda b: b.replace(b'"version": "0.1.0"', b'"version": "0.1.1"', 1)),
     BAD_SIG)
nosig = catalog("nosig")
os.remove(os.path.join(nosig, "catalog.json.sig"))
case("no_signature", nosig, UNSIGNED)
case("not_json", catalog("notjson", tamper=lambda b: b[:-9], resign=True), BAD_CATALOG)
case("unknown_format", catalog("fmt", tamper=lambda b: b.replace(b'"format": 0', b'"format": 1'), resign=True),
     BAD_CATALOG)
case("bad_manifest_skips_game",
     catalog("btn", tamper=lambda b: b.replace(b'"manifest": "', b'"manifest": "zz', 1), resign=True), OK, 3)
case("bad_hash_skips_game", catalog("hash", tamper=lambda b: b.replace(b'"sha512": "', b'"sha512": "zz', 1),
                                    resign=True), OK, 3)

exe = os.path.join(tmp, "store_test")
K = os.path.join(ROOT, "os", "kernel")
subprocess.run(["c++", "-std=c++17", "-O1", "-DARCLET_DEV_MODE=0", "-I", tmp, "-I", os.path.join(ROOT, "os"),
                "-I", os.path.join(ROOT, "build/toolchain/sdk/engine/include"), "-I", ROOT,
                os.path.join(ROOT, "os", "tests", "store_test.cpp"), os.path.join(K, "json.cpp"),
                os.path.join(K, "store", "catalog.cpp"), os.path.join(K, "update", "manifest.cpp"),
                os.path.join(K, "loader", "loader.cpp"), os.path.join(K, "loader", "ed25519_verify.cpp"),
                os.path.join(K, "loader", "sha512.cpp"), "-o", exe], check=True)
subprocess.run([exe] + cases, check=True)

rev = "a" * 64
v1 = {"format": 1, "revision": rev}
original = json.load(open(os.path.join(good, "catalog.json")))

def absolute(g):
    g = dict(g)
    g["url"] = "https://example.org/store/" + g["url"]
    if "downloads" in g:
        g["downloads"] = {arch: dict(dl, url="https://example.org/store/" + dl["url"])
                          for arch, dl in g["downloads"].items()}
    return g

summary = {k:v for k,v in bounce.items() if k not in ("url", "sha512", "downloads")}
system = absolute(next(g for g in original["games"] if g["id"] == "store"))
driver_out = os.path.join(tmp, "drivers")
arccatalog.make(driver_out, os.path.join(tmp, "project.key"), None, "2026-12-12", [DRIVER])
driver = absolute(json.load(open(os.path.join(driver_out, "catalog.json")))["games"][0])
fixtures = {"index": dict(v1, pages=1, total=1, date="2026-12-12"),
            "page": dict(v1, page=1, games=[summary]),
            "wrong": dict(v1, revision="b"*64, page=1, games=[summary]),
            "oversized": dict(v1, page=1, games=[dict(summary, padding="x"*8192)]),
            "system": dict(v1, games=[system, driver]),
            "driverpage": dict(v1, page=1, games=[driver]),
            "detail": dict(v1, game=absolute(bounce))}
for name, data in fixtures.items():
    path = os.path.join(tmp, name + ".json")
    raw = json.dumps(data).encode()
    with open(path, "wb") as target:
        target.write(raw)
    with open(path + ".sig", "wb") as target:
        target.write(arcrelease.sign(raw, os.path.join(tmp, "project.key")))
sys.exit(subprocess.run([exe, "--v1", tmp]).returncode)
