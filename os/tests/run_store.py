#!/usr/bin/env python3
"""Store catalog test on the host: signed single-v1 fixtures (including broken and forged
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
import arcpack  # noqa: E402
import arccatalog  # noqa: E402
from arccatalog import arclet_compat  # noqa: E402
import arckeys  # noqa: E402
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
            "genre": "test", "license": "MIT"}
    if "sessions" in kw:
        meta["sessions"] = kw.pop("sessions")
    if kw.pop("icon", False):
        open(os.path.join(d, "icon.png"), "wb").write(base64.b64decode(
            "iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAIAAACQd1PeAAAADElEQVR42mP4z8AAAAMBAQD3A0FDAAAAAElFTkSuQmCC"))
        meta["icon"] = "icon.png"
    json.dump(meta, open(os.path.join(d, "game.json"), "w"))
    packages = {}
    for arch in kw.pop("archs", (1, 2)):
        name = arccatalog.ARCH_NAMES[arch]
        packages[name] = os.path.join(d, f"{gid}.{name}.arc")
        open(packages[name], "wb").write(fake_arc(gid, archs=(arch,), **kw))
    return d, packages


relay_policy = dict(max_players=4, player_create=True, relay=True, wasm=False)
GAMES = [game("bounce", icon=True),
         game("s3only", archs=(2,), policy=0x53010403, sessions=relay_policy),
         game("future", min_os=(9, 0, 0)), game("store", kind=1)]
DRIVER = game("soft3d", kind=2, panels=("color",))

good = os.path.join(tmp, "good")
entries = arccatalog.prepare_entries(good, GAMES)
bounce = next(g for g in entries if g["id"] == "bounce")
assert base64.b64decode(bounce["icon_base64"]) == bytes([0xE0]) * 256, "icon should be 16x16 RGB332"
sessions = next(g["sessions"] for g in entries if g["id"] == "s3only")
assert sessions == relay_policy, "the signed Store catalog contains only active Sessions policy"
relay_out = os.path.join(tmp, "sessions-only")
relay_dir, relay_packages = GAMES[1]
relay_meta = os.path.join(relay_dir, "game.json")
with open(relay_meta) as source:
    manifest = json.load(source)
with open(relay_meta, "w") as target:
    json.dump(dict(manifest, sessions=dict(relay_policy, save=True)), target)
assert arccatalog.prepare_entries(relay_out, [GAMES[1]])[0]["sessions"] == relay_policy
with open(relay_meta, "w") as target:
    json.dump(dict(manifest, sessions=dict(relay_policy, max_players=5)), target)
try:
    arccatalog.entry(relay_dir, relay_packages, "", relay_out)
except SystemExit as error:
    assert str(error) == "sessions policy differs from package"
else:
    raise AssertionError("unsigned metadata changed the signed Sessions capacity")
with open(relay_meta, "w") as target:
    json.dump(manifest, target)
exe = os.path.join(tmp, "store_test")
K = os.path.join(ROOT, "os", "kernel")
subprocess.run(["c++", "-std=c++17", "-O1", "-DARCLET_DEV_MODE=0", "-I", tmp, "-I", os.path.join(ROOT, "os"),
                "-I", os.path.join(ROOT, "build/toolchain/sdk/engine/include"), "-I", ROOT,
                os.path.join(ROOT, "os", "tests", "store_test.cpp"), os.path.join(K, "json.cpp"),
                os.path.join(K, "store", "catalog.cpp"), os.path.join(K, "update", "manifest.cpp"),
                os.path.join(K, "loader", "loader.cpp"), os.path.join(K, "loader", "ed25519_verify.cpp"),
                os.path.join(K, "loader", "sha512.cpp"), "-o", exe], check=True)

rev = "a" * 64
v1 = {"format": 1, "revision": rev}

def absolute(g):
    return dict(g, targets={name: dict(t, url="https://example.org/store/" + t["url"]) for name, t in g["targets"].items()})


def summarize(g):
    return dict(g, targets={name: {"size": t["size"]} for name, t in g["targets"].items()})


# One release cannot mix packages with different signed facts, nor carry a package for another chip.
other = dict(bounce_packages := GAMES[0][1], esp32s3=os.path.join(tmp, "other.arc"))
for wrong in (dict(archs=(2,), version=(0, 2, 0)), dict(archs=(1, 2))):
    open(other["esp32s3"], "wb").write(fake_arc("bounce", **wrong))
    try:
        arccatalog.entry(GAMES[0][0], other, "", os.path.join(tmp, "mixed"))
    except SystemExit:
        pass
    else:
        raise AssertionError("a release accepted a package that does not belong to it")

summary = summarize(bounce)
system = absolute(next(g for g in entries if g["id"] == "store"))
driver_out = os.path.join(tmp, "drivers")
driver = absolute(arccatalog.prepare_entries(driver_out, [DRIVER])[0])
fixtures = {"index": dict(v1, pages=1, total=3, date="2026-12-12", schema="arclet-store-v1"),
            "page": dict(v1, page=1, games=[summarize(g) for g in entries if g.get("kind") != "system"]),
            "wrong": dict(v1, revision="b"*64, page=1, games=[summary]),
            "oversized": dict(v1, page=1, games=[dict(summary, padding="x"*8192)]),
            "system": dict(v1, games=[system, driver]),
            "driverpage": dict(v1, page=1, games=[driver]),
            "detail": dict(v1, game=absolute(bounce)),
            "otherchip": dict(v1, game=absolute(next(g for g in entries if g["id"] == "s3only"))),
            # The one-package record of earlier catalogs has no targets.
            "untargeted": dict(v1, game=dict({k: v for k, v in bounce.items() if k != "targets"}, arch=["esp32", "esp32s3"],
                                             **absolute(bounce)["targets"]["esp32"]))}
for name, data in fixtures.items():
    path = os.path.join(tmp, name + ".json")
    raw = json.dumps(data).encode()
    with open(path, "wb") as target:
        target.write(raw)
    with open(path + ".sig", "wb") as target:
        target.write(arcrelease.sign(raw, os.path.join(tmp, "project.key")))
# Exercise the exact signed index reader with every former signing trust case.
index = open(os.path.join(tmp, "index.json"), "rb").read()
cases = []
for name, key, signer_cert, data, expected in (
        ("project", "project", None, index, OK),
        ("certified-store", "store", cert("project", "store"), index, OK),
        ("wrong-cert-name", "store", cert("project", "acme"), index, UNTRUSTED),
        ("unknown-root", "store", cert("other", "store"), index, UNTRUSTED),
        ("uncertified-store", "store", None, index, UNTRUSTED),
        ("dev-in-release", "dev", None, index, UNTRUSTED),
        ("missing-signature", None, None, index, UNSIGNED),
        ("duplicate-index-key", "project", None, index.replace(b'"pages": 1', b'"pages": 1, "pages": 1'), BAD_CATALOG),
        ("not-json", "project", None, index[:-9], BAD_CATALOG),
        ("unknown-format", "project", None, index.replace(b'"format": 1', b'"format": 99'), BAD_CATALOG),
        ("old-signed-monolith", "project", None, b'{"format":0,"games":[]}', BAD_CATALOG)):
    path = os.path.join(tmp, name+"-auth.json")
    open(path,"wb").write(data)
    if key:
        detached = arcrelease.sign(data, os.path.join(tmp, key+".key"))
        if signer_cert:
            detached = open(signer_cert,"rb").read() + detached
        open(path+".sig","wb").write(detached)
    cases.extend([path, str(expected)])
subprocess.run([exe, "--auth", *cases], check=True)
sys.exit(subprocess.run([exe, "--v1", tmp]).returncode)
