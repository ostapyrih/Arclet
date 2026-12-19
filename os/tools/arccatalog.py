#!/usr/bin/env python3
"""Store catalog (spec 7.1): catalog.json + catalog.json.sig + the games, as static files
for GitHub Pages.

  arccatalog.py --out site --key KEY [--cert CERT] [--date 2026-12-12] [--base-url URL]
                game_dir[=path.arc] ...

  game_dir    a game with its game.json (name, description, genre, license, source_url,
               min_system, optional cover and icon); the .arc defaults to build/games/<id>.arc
  --key       signs catalog.json: a root key (project, or keys/dev.key for testing), or the
              store's own key together with --cert, a certificate by a root for the name "store"
              (arckeys.py cert <root.key> <store.pub> store store.cert). The CI then holds only
              the store key; the root stays offline.
  --base-url  prefix for game urls; default none (relative: next to catalog.json)

Compatibility (architectures, ABI, display, required buttons, axes and features, RAM)
is read from each .arc, so the catalog cannot disagree with the module. Games are copied
to site/games/<id>-<version>.arc; old versions are not kept.
"""
import argparse
import base64
import datetime
import hashlib
import json
import os
import shutil
import struct
import sys
from pathlib import Path

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "build/toolchain/sdk/sdk/tools"))
import arcrelease  # noqa: E402
import arclet_compat  # noqa: E402

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
ARCH_NAMES = {1: "esp32", 2: "esp32s3", 3: "riscv32"}
BUTTONS = ["up", "down", "left", "right", "a", "b", "x", "y", "l1", "r1", "l2", "r2", "start", "select", "l3", "r3"]
HEADER_FMT, SEGMENT_FMT = "<IHHIIIII", "<B3xHHIIIIII"
MANIFEST_SIZE = 356


def names(mask, table):
    return [n for i, n in enumerate(table) if mask & (1 << i)]


def read_arc(path):
    """The manifest and segment fields the catalog repeats."""
    blob = Path(path).read_bytes()
    magic, fmt, _, m_off, m_size, s_off, s_count, policy = struct.unpack_from(HEADER_FMT, blob)
    if magic != 0x304C4341:
        sys.exit(f"arccatalog: {path}: not an .arc module")
    if fmt != 1 or m_size < MANIFEST_SIZE:
        sys.exit(f"arccatalog: {path}: not an ABI 1.0 package; rebuild it")
    raw = blob[m_off:m_off + MANIFEST_SIZE]
    try:
        m = arclet_compat.parse_manifest(raw)
    except ValueError as e:
        sys.exit(f"arccatalog: {path}: {e}")
    version = m["version"][0] << 16 | m["version"][1] << 8 | m["version"][2]
    archs, abis = [], set()
    server = False
    for i in range(s_count):
        arch, major, minor = struct.unpack_from(SEGMENT_FMT, blob, s_off + i * struct.calcsize(SEGMENT_FMT))[:3]
        if arch == 128:
            server = True
            continue
        archs.append(ARCH_NAMES[arch])
        abis.add(f"{major}.{minor}")
    if len(abis) != 1:
        sys.exit(f"arccatalog: {path}: segments built for different ABIs")
    extra = {}
    if policy:
        capacity = policy >> 8 & 255
        if (policy & 0xffff00f0 != 0x53010000 or not 1 <= capacity <= 32 or
                "online" not in m["interfaces"] or not policy & 6 or bool(policy & 4) != server or policy & 8 and not server):
            sys.exit(f"invalid sessions header in {path}")
        extra["sessions"] = dict(max_players=capacity, player_create=bool(policy & 1),
                                 relay=bool(policy & 2), wasm=server)
    return {
        **extra,
        "id": m["id"], "version": ".".join(map(str, m["version"])),
        **({"server": 1} if server else {}),
        "author": m["author"], "abi": abis.pop(), "arch": archs,
        # The signed manifest itself: the console admits the entry by the same rule as the
        # package (os/kernel/loader/fit.h); the rest is for people and the web Store.
        "manifest": raw.hex(), "min_system": ".".join(map(str, m["min_os"])), "display": m["panels"],
        "requires": {k: v for k, v in m["requires"].items() if v},
        "interfaces": sorted(name for name, (_, req) in m["interfaces"].items() if req),
        "permissions": m["permissions"], "ram": m["ram"], "net_hosts": m["net_hosts"],
        "size": len(blob), "sha512": hashlib.sha512(blob).hexdigest(), "blob": blob,
        **({"kind": "system"} if m["kind"] == "system" else {}),
        **({"kind": "driver", "driver": driver_facts(path, blob, m_off, m_size)} if m["kind"] == "driver" else {}),
    }


DRIVER_PROVIDES = {1: "render3d"}
HARDWARE = ["color-display", "mono-display", "psram", "sd", "speaker", "piezo", "wifi", "gamepad"]


def driver_facts(path, blob, m_off, m_size):
    """A driver's ArcDriverManifest, after its ArcSystemManifest: what the Store picks it by."""
    at = m_off + MANIFEST_SIZE
    end = m_off + m_size
    system_size = struct.unpack_from("<H", blob, at + 4)[0] if at + 8 <= end else 0
    at += system_size
    if not system_size or at + 16 > end:
        sys.exit(f"arccatalog: {path}: a driver without its driver block")
    magic, size, provides, version, hardware, priority, _ = struct.unpack_from("<IHBBIHH", blob, at)
    if magic != 0x56524441 or size < 16 or provides not in DRIVER_PROVIDES or not version:
        sys.exit(f"arccatalog: {path}: invalid driver block")
    if hardware & ~((1 << len(HARDWARE)) - 1):
        sys.exit(f"arccatalog: {path}: the driver needs hardware this catalog cannot name")
    return {"provides": DRIVER_PROVIDES[provides], "version": version, "priority": priority,
            "hardware": names(hardware, HARDWARE)}


def encode_icon(source):
    """Read an image and return the 256-byte 16x16 RGB332 icon stored in the catalog."""
    try:
        from PIL import Image
    except ImportError:
        sys.exit("arccatalog: reading icons requires Pillow (pip install pillow)")
    try:
        with Image.open(source) as image:
            image.load()
            if image.width < 1 or image.height < 1:
                sys.exit(f"arccatalog: {source}: empty icon image")
            rgba = image.convert("RGBA")
            background = Image.new("RGBA", rgba.size, (0, 0, 0, 255))
            pixels = Image.alpha_composite(background, rgba).convert("RGB").resize(
                (16, 16), getattr(Image, "Resampling", Image).LANCZOS)
            raw = pixels.tobytes()
    except OSError as exc:
        sys.exit(f"arccatalog: {source}: cannot read icon ({exc})")
    return bytes((r & 0xE0) | ((g & 0xE0) >> 3) | (b >> 6)
                 for r, g, b in zip(raw[0::3], raw[1::3], raw[2::3]))


def entry(game_dir, arc_path, base_url, out):
    meta = json.loads((Path(game_dir)/"game.json").read_text(encoding="utf-8"))
    arc_path = arc_path or os.path.join(ROOT, "build", "games", meta["id"] + ".arc")
    arc = read_arc(arc_path)
    if arc["version"] == "0.0.0":
        sys.exit(f"arccatalog: {game_dir}: set \"version\" in game.json (the store needs one to offer updates)")
    if arc["id"] != meta["id"]:
        sys.exit(f"arccatalog: {game_dir}: game.json says {meta['id']}, the module says {arc['id']}")
    name = meta.get("name", {})
    fname = f"{arc['id']}-{arc['version']}.arc"
    os.makedirs(os.path.join(out, "games"), exist_ok=True)
    (Path(out)/"games"/fname).write_bytes(arc.pop("blob"))
    e = {"id": arc["id"], "version": arc["version"],
         "name": {"en": name.get("en", arc["id"]), "uk": name.get("uk", name.get("en", arc["id"]))},
         "description": meta.get("description", {}), "author": arc["author"] or meta.get("author", ""),
         "genre": meta.get("genre", ""), "license": meta.get("license", ""),
         "source_url": meta.get("source_url", "")}
    e.update(arc)
    if "sessions" in meta:
        if not isinstance(meta["sessions"], dict):
            sys.exit("invalid sessions policy metadata")
        # Strip retired metadata before comparing or emitting the active policy.
        sessions = {k: v for k, v in meta["sessions"].items() if k != "save"}
        if "sessions" in arc and arc["sessions"] != sessions:
            sys.exit("sessions policy differs from package")
        e["sessions"] = sessions
    if "world" in meta:
        sys.exit("Worlds is retired; use sessions and Cloud Database")
    prefix = base_url.rstrip("/") + "/" if base_url else ""
    e["url"] = prefix + "games/" + fname
    if "cover" in meta:
        cover = meta["cover"]
        root = Path(game_dir).resolve()
        if not isinstance(cover, str) or not cover or Path(cover).is_absolute():
            sys.exit(f"arccatalog: {game_dir}: cover must be a relative image path")
        source = (root / cover).resolve()
        suffix = source.suffix.lower()
        if root not in source.parents or not source.is_file() or suffix not in {".svg", ".png", ".jpg", ".jpeg", ".webp"}:
            sys.exit(f"arccatalog: {game_dir}: cover must be an existing SVG, PNG, JPEG or WebP inside the game folder")
        path = f"games/{arc['id']}/cover{suffix}"
        dest = Path(out) / path
        dest.parent.mkdir(exist_ok=True)
        shutil.copyfile(source, dest)
        e["cover"] = prefix + path
    if "icon" in meta:
        icon = meta["icon"]
        root = Path(game_dir).resolve()
        if not isinstance(icon, str) or not icon or Path(icon).is_absolute():
            sys.exit(f"arccatalog: {game_dir}: icon must be a relative image path")
        source = (root / icon).resolve()
        suffix = source.suffix.lower()
        if root not in source.parents or not source.is_file() or suffix not in {".png", ".jpg", ".jpeg"}:
            sys.exit(f"arccatalog: {game_dir}: icon must be an existing PNG or JPEG inside the game folder")
        e["icon_base64"] = base64.b64encode(encode_icon(source)).decode("ascii")
    if meta.get("per_arch_download"):
        e["downloads"] = {}
        for arch_name in arc["arch"]:
            suffix = "." + arch_name + ".arc"
            part = read_arc(os.path.splitext(arc_path)[0] + suffix)
            if part["arch"] != [arch_name] or any(part[k] != arc[k] for k in ("id", "version", "abi")):
                sys.exit(f"arccatalog: inconsistent {arch_name} module for {arc['id']}")
            name = fname[:-4] + suffix
            open(os.path.join(out, "games", name), "wb").write(part["blob"])
            e["downloads"][arch_name] = {"url": e["url"][:-4] + suffix, "size": part["size"], "sha512": part["sha512"]}
    return e


def make(out, key, cert, date, games, base_url=""):
    """games: [(game_dir, arc path or None)]. Writes catalog.json(.sig) and games/ under out."""
    if os.path.isdir(os.path.join(out, "games")):
        shutil.rmtree(os.path.join(out, "games"))
    os.makedirs(out, exist_ok=True)
    entries = [entry(d, a, base_url, out) for d, a in games]
    ids = [e["id"] for e in entries]
    if len(set(ids)) != len(ids):
        sys.exit("arccatalog: a game id is listed twice")
    data = json.dumps({"format": 0, "date": date, "games": entries}, ensure_ascii=False, indent=1).encode() + b"\n"
    open(os.path.join(out, "catalog.json"), "wb").write(data)
    sig = (open(cert, "rb").read() if cert else b"") + arcrelease.sign(data, key)
    open(os.path.join(out, "catalog.json.sig"), "wb").write(sig)
    return entries


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--out", required=True)
    ap.add_argument("--key", required=True)
    ap.add_argument("--cert")
    ap.add_argument("--date", default=datetime.date.today().isoformat())
    ap.add_argument("--base-url", default="")
    ap.add_argument("games", nargs="+")
    a = ap.parse_args()
    games = [(g.split("=", 1)[0], g.split("=", 1)[1] if "=" in g else None) for g in a.games]
    entries = make(a.out, a.key, a.cert, a.date, games, a.base_url)
    signer = "the store key (" + os.path.basename(a.cert) + ")" if a.cert else os.path.basename(a.key)
    print(f"arccatalog: {a.out}: {len(entries)} games, signed with {signer}")


if __name__ == "__main__":
    main()
