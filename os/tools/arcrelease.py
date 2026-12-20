#!/usr/bin/env python3
"""Firmware release (spec 8.1): firmware-<board>.bin images + firmware.json + firmware.json.sig.

  arcrelease.py --out dist --key KEY [--cert CERT] [--version 0.2.0] [--date 2026-12-12]
                [--changes-en "..."] [--changes-uk "..."] [--base-url URL] [board[=path.bin] ...]

  board           a PlatformIO env (breadboard-mono, h1-s3-r1, ...); default: every env
  path.bin        default .pio/build/<board>/firmware.bin
  --version       default: os/version.txt
  --base-url      prefix for image urls; default none (relative: next to firmware.json)

The partition layout of each board comes from platformio.ini. The signature is an
ArcSignature (72 bytes) over the exact bytes of firmware.json, made with a root key (the
project key, or keys/dev.key for testing on developer builds) or with the release key of
the CI together with --cert, a certificate by a root for the name "system", put in front
of the signature. Then the project key itself can stay offline.
Upload firmware.json, firmware.json.sig and the images to one GitHub release.
"""
import argparse
import configparser
import datetime
import hashlib
import json
import os
import shutil
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import arckeys  # noqa: E402
import ed25519  # noqa: E402

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
ARC_SIG_MAGIC = 0x47535241


def envs():
    """{env: partitions name} from platformio.ini."""
    ini = configparser.RawConfigParser(inline_comment_prefixes=(";",))
    ini.read(os.path.join(ROOT, "platformio.ini"))
    default = ini.get("env", "board_build.partitions", fallback="")
    out = {}
    for sec in ini.sections():
        if sec.startswith("env:"):
            path = ini.get(sec, "board_build.partitions", fallback=default)
            out[sec[4:]] = os.path.splitext(os.path.basename(path))[0]
    return out


def read_version():
    return open(os.path.join(ROOT, "os", "version.txt")).read().strip()


def abi():
    import arcpack
    major, minor = arcpack.read_abi()
    return f"{major}.{minor}"


def sign(data, key_path):
    seed, pub = arckeys.load(key_path)
    return struct.pack("<II", ARC_SIG_MAGIC, struct.unpack_from("<I", pub)[0]) + ed25519.sign(seed, data)


def make(out, key, version, date, changes, images, base_url="", cert=None, *, factories=None):
    """images: {board: (path, partitions)}. Returns the manifest bytes."""
    os.makedirs(out, exist_ok=True)
    entries = {}
    for board, (path, parts) in sorted(images.items()):
        blob = open(path, "rb").read()
        name = f"firmware-{board}.bin"
        if os.path.abspath(path) != os.path.abspath(os.path.join(out, name)):
            shutil.copyfile(path, os.path.join(out, name))
        entries[board] = {"url": base_url + name, "size": len(blob), "sha512": hashlib.sha512(blob).hexdigest(),
                          "partitions": parts}
    manifest = {"format": 0, "version": version, "date": date, "abi": abi(), "changes": changes, "images": entries}
    if factories:
        factory_entries = {}
        for board, path in sorted(factories.items()):
            if board not in entries:
                raise ValueError(f"factory image without matching OTA board: {board}")
            with open(path, "rb") as image:
                blob = image.read()
            if not blob:
                raise ValueError(f"empty factory image: {path}")
            name = f"factory-{board}.bin"
            destination = os.path.join(out, name)
            if os.path.abspath(path) != os.path.abspath(destination):
                shutil.copyfile(path, destination)
            factory_entries[board] = {"url": base_url + name, "size": len(blob),
                                      "sha512": hashlib.sha512(blob).hexdigest(),
                                      "partitions": entries[board]["partitions"]}
        manifest["factory"] = factory_entries
    data = (json.dumps(manifest, ensure_ascii=False, indent=1) + "\n").encode()
    open(os.path.join(out, "firmware.json"), "wb").write(data)
    open(os.path.join(out, "firmware.json.sig"), "wb").write((open(cert, "rb").read() if cert else b"") + sign(data, key))
    return data


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("boards", nargs="*")
    ap.add_argument("--out", default=os.path.join(ROOT, "dist"))
    ap.add_argument("--key", required=True)
    ap.add_argument("--cert")
    ap.add_argument("--version", default=None)
    ap.add_argument("--date", default=datetime.date.today().isoformat())
    ap.add_argument("--changes-en", default="")
    ap.add_argument("--changes-uk", default="")
    ap.add_argument("--base-url", default="")
    args = ap.parse_args()
    known = envs()
    images = {}
    for item in args.boards or sorted(known):
        board, _, path = item.partition("=")
        if board not in known:
            sys.exit(f"arcrelease: unknown board {board} (platformio.ini has {', '.join(sorted(known))})")
        path = path or os.path.join(ROOT, ".pio", "build", board, "firmware.bin")
        if not os.path.exists(path):
            sys.exit(f"arcrelease: {path} missing: run `pio run -e {board}` first")
        images[board] = (path, known[board])
    version = args.version or read_version()
    changes = {"en": args.changes_en}
    if args.changes_uk:
        changes["uk"] = args.changes_uk
    make(args.out, args.key, version, args.date, changes, images, args.base_url, args.cert)
    print(f"arcrelease: {args.out}: firmware {version} for {', '.join(sorted(images))}, signed with "
          f"{os.path.basename(args.key)}")


if __name__ == "__main__":
    main()
