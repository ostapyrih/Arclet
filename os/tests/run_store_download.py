#!/usr/bin/env python3
"""Exercise the actual signed Store installer with a file-backed native game above the retired 128 MiB cut-off."""
from pathlib import Path
import argparse
import hashlib
import json
import os
import struct
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "os/tools"))
import arcpack
import ed25519

PAYLOAD = 128 * 1024 * 1024 + 1
MAX_FILE = (1 << 31) - 1
SMALL = 15_999_999


def key_id(pub):
    return struct.unpack_from("<I", pub)[0]


def run(tmp, runner=None):
    # These are ephemeral fixture keys. The release-mode verifier sees only
    # their public keys, and certifies the fixture leaf just like the Store.
    root, leaf = (os.urandom(32) for _ in range(2))
    root_pub, leaf_pub = ed25519.public_key(root), ed25519.public_key(leaf)
    cert = struct.pack("<II32s24s", arcpack.ARC_CERT_MAGIC, key_id(root_pub), leaf_pub, b"store")
    cert += ed25519.sign(root, cert)
    sighead = struct.pack("<II", arcpack.ARC_SIG_MAGIC, key_id(leaf_pub))
    (tmp / "arc_keys.h").write_text(
        '#pragma once\n#include <stdint.h>\nstruct TrustedKey { const char *name; bool dev_only; uint8_t pub[32]; };\n'
        'static const TrustedKey kTrustedKeys[] = {{"project",false,{'
        + ",".join(str(x) for x in root_pub)
        + '}}};\nstatic const int kTrustedKeyCount = 1;\n'
    )

    meta = tmp / "game.json"
    meta.write_text('{"id":"big","version":"0.1.0"}')
    manifest = arcpack.pack_manifest("big", meta, 0)
    hs, ss = map(struct.calcsize, (arcpack.HEADER_FMT, arcpack.SEGMENT_FMT))
    abi = arcpack.read_abi()

    def native(name, wanted, bad_resource=False, module=manifest):
        blob_at = hs + len(module) + ss
        # 8 bytes of text and 4 mutable data bytes. The rest is an actual
        # resource region, not trailing filler mistaken for usable resources.
        ram_at = (wanted - (blob_at + 8 + 4 + len(cert) + 72)) & ~15
        res_size = ram_at - 16
        seg = bytearray(struct.pack(arcpack.SEGMENT_FMT, 1, *abi, blob_at, 8, ram_at + 4, 4, 0, 0))
        seg[3] = 3  # ARC_SEGMENT_FLASH | ARC_SEGMENT_STREAM, as in SDK --stream-resources
        head = struct.pack(arcpack.HEADER_FMT, arcpack.ARC_MAGIC, arcpack.ARC_FORMAT, hs, hs, len(module), hs + len(module), 1, 0)
        # Xtensa windowed call: entry a1,32; movi.n a2,0; retw.n; pad.
        text = bytes.fromhex("3641000c021df000")
        prefix = head + module + seg + text
        prefix += struct.pack("<4sIII", b"XIP2", ram_at, ram_at + 1 if bad_resource else res_size, ram_at)
        # Standard pinned signer, unchanged. The test runner signs once on the
        # host; the separately measured firmware entrypoint never buffers it.
        buf = bytearray(wanted - 72)
        buf[:len(prefix)] = prefix
        buf[len(prefix):len(prefix) + 4] = b"head"
        tail = len(prefix) + res_size
        buf[tail - 4:tail] = b"tail"
        buf[-len(cert):] = cert
        body = bytes(buf)
        del buf
        signature = sighead + ed25519.sign(leaf, body)
        with (tmp / name).open("wb") as target:
            target.write(body)
            target.write(signature)
        hasher = hashlib.sha512(body)
        good = hasher.copy()
        good.update(signature)
        hasher.update(signature[:-1] + bytes([signature[-1] ^ 1]))
        assert (tmp / name).stat().st_size == wanted
        return good.hexdigest(), hasher.hexdigest()

    digest, invalid_signature_digest = native("native.arc", PAYLOAD)
    # Stage the same actual >128 MiB package through the writer's OS helper,
    # also too large to buffer in this independently constrained process.
    staged = subprocess.check_output([sys.executable, "-B", "-c", """
import json
from pathlib import Path
import sys
import arccatalog
if sys.platform == "linux":
    import resource
    cap = 32 * 1024 * 1024
    resource.setrlimit(resource.RLIMIT_AS, (cap, cap))
tmp = Path(sys.argv[1])
print(json.dumps(arccatalog.entry(tmp, tmp / "native.arc", "https://fixture.invalid", tmp / "publisher")))
""", tmp], cwd=ROOT, env=dict(os.environ, PYTHONPATH=str(ROOT/"os/tools")), text=True)
    staged = json.loads(staged)
    assert staged["size"] == PAYLOAD and staged["sha512"] == digest
    assert staged["url"] == "https://fixture.invalid/games/big-0.1.0.arc" and "blob" not in staged
    print(f"PASS publisher staged signed native game: {staged['size']} bytes", flush=True)
    bad_resource_digest, _ = native("bad-resource.arc", 4096, True)
    rev = "a" * 64
    def signed(name, data, fmt=1):
        raw = json.dumps({"format": fmt, "revision": rev, **data}, separators=(",", ":")).encode()
        (tmp / f"{name}.json").write_bytes(raw)
        (tmp / f"{name}.json.sig").write_bytes(cert + sighead + ed25519.sign(leaf, raw))

    entry = dict(id="big", abi=".".join(map(str, abi)), version="0.1.0",
                 arch=["esp32"], manifest=manifest.hex(), size=PAYLOAD)
    download = dict(url=staged["url"], sha512=digest)
    game = dict(entry, **download)
    index = dict(date="2026-12-20", total=1, pages=1)
    schema = {"schema": "arclet-store-v1"}
    signed("index", dict(index, **schema))
    signed("old-v1-index", index)
    signed("capped-v1-index", dict(index, max_game_package_bytes=128 * 1024 * 1024))
    signed("old-v2-index", dict(index, **schema), fmt=2)
    signed("wrong-schema", dict(index, schema="another-store-v1"))
    signed("non-text-schema", dict(index, schema=True))
    signed("page", dict(page=1, games=[entry]))
    signed("page-limit", dict(page=1, games=[dict(entry, size=MAX_FILE)]))
    signed("page-over", dict(page=1, games=[dict(entry, size=MAX_FILE+1)]))
    signed("old-v2-page", dict(page=1, games=[entry]), fmt=2)
    signed("old-v2-detail", dict(game=game), fmt=2)
    signed("detail", dict(game=game))
    for label, size in (("limit", MAX_FILE), ("over", MAX_FILE+1), ("overflow", 1 << 32),
                        ("fraction", 1024.5), ("negative", -1), ("zero", 0), ("string", "1024")):
        signed("detail-"+label, dict(game=dict(game, size=size)))
    signed("bad-sig", dict(game=dict(game, sha512=invalid_signature_digest)))
    signed("bad-resource", dict(game=dict(game, size=4096, sha512=bad_resource_digest)))
    signed("detail-kind", dict(game=dict(game, kind="driver")))
    for name, size in (("arch-ok", PAYLOAD), ("arch-limit", MAX_FILE), ("arch-over", MAX_FILE+1)):
        signed(name, dict(game=dict(game, size=1024, downloads={"esp32": dict(download, size=size)})))
    for kind in ("system", "driver"):
        extra = {"driver": dict(provides="render3d", priority=1, version=1)} if kind == "driver" else {}
        meta.write_text(json.dumps({"id": "big", "version": "0.1.0", "kind": kind, "permissions": [], "min_system": "0.2.0", **extra}))
        manifest = arcpack.pack_manifest("big", meta, 0)[:len(bytes.fromhex(entry["manifest"]))]
        module = dict(game, kind=kind, manifest=manifest.hex(), size=SMALL, **extra)
        signed(kind, dict(games=[module]))
        signed(kind+"-over", dict(games=[dict(module, size=SMALL+1)]))
        signed(kind+"-variant-over", dict(games=[
            dict(module, downloads={"esp32": dict(download, size=SMALL+1)})
        ]))

    # Two distinct, genuinely signed modules: a game requiring r3d and its driver.
    # Sign the catalog projections as well; the network worker resolves the dependency.
    dep_rows = {}
    for gid, size, fields in (
        ("game3d", 65536, {"requires": {"features": ["3d"]}}),
        ("renderer", 16_000_000, {"kind":"driver", "permissions":[], "min_system":"0.2.0",
                                  "driver":{"provides":"render3d", "priority":1, "version":1}})):
        meta.write_text(json.dumps(dict(id=gid, version="0.1.0", **fields)))
        module = arcpack.pack_manifest(gid, meta, 0)
        digest, _ = native(gid+".arc", size, module=module)
        dep_rows[gid] = dict(game, id=gid, manifest=module[:len(bytes.fromhex(entry["manifest"]))].hex(),
                             size=size, sha512=digest, url="https://fixture.invalid/games/"+gid+".arc")
        if gid=="renderer":
            dep_rows[gid].update(kind="driver", driver=fields["driver"])
    signed("dep-game", dict(game=dep_rows["game3d"]))
    signed("dep-system", dict(games=[dep_rows["renderer"]]))

    exe = tmp / "store-download"
    kernel = Path("os/kernel")
    link = "-Wl,-dead_strip" if sys.platform == "darwin" else "-Wl,--gc-sections"
    subprocess.run(["c++", f"-DTEST_PACKAGE_BYTES={PAYLOAD}", "-std=c++17", "-O2", "-Wall", "-Wextra", "-Werror",
                    "-ffunction-sections", "-fdata-sections", link, "-DARCLET_DEV_MODE=0",
                    '-DARCLET_VERSION="0.2.7"', "-I.", "-Ios", f"-I{tmp}",
                    "-Ibuild/toolchain/sdk/engine/include", "-Ibuild/toolchain/sdk/sdk/include",
                    "os/tests/store_download_test.cpp", *(str(kernel / p) for p in (
                        "json.cpp", "cloud_database.cpp", "cloud_database_wire.cpp", "volumes.cpp", "store/catalog.cpp", "update/manifest.cpp",
                        "loader/loader.cpp", "loader/flash_module.cpp", "loader/ed25519_verify.cpp", "loader/sha512.cpp")),
                    "-o", str(exe)], cwd=ROOT, check=True)
    subprocess.run(([runner] if runner else []) + [exe, tmp] + (["emulated"] if runner else []), cwd=ROOT, check=True)


if __name__ == "__main__":
    args = argparse.ArgumentParser()
    args.add_argument("--boundary", action="store_true", help="use exactly 16,000,000 bytes")
    args.add_argument("--runner", help="user-mode emulator for the compiled installer test")
    opts = args.parse_args()
    if opts.boundary:
        PAYLOAD = 16_000_000
    with tempfile.TemporaryDirectory() as tmp:
        run(Path(tmp), opts.runner)
