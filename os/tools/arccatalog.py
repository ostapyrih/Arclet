#!/usr/bin/env python3
"""Read manifests and prepare signed-package metadata/assets for Arclet-Store.
The Store owns the sole public catalog writer; this module never emits an index.
"""
import base64
import hashlib
import json
import os
import shutil
import struct
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "build/toolchain/sdk/sdk/tools"))
import arclet_compat  # noqa: E402

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
ARCH_NAMES = {1: "esp32", 2: "esp32s3", 3: "riscv32"}
BUTTONS = ["up", "down", "left", "right", "a", "b", "x", "y", "l1", "r1", "l2", "r2", "start", "select", "l3", "r3"]
HEADER_FMT, SEGMENT_FMT = "<IHHIIIII", "<B3xHHIIIIII"
MANIFEST_SIZE = 356


def names(mask, table):
    return [n for i, n in enumerate(table) if mask & (1 << i)]


def read_at(stream, offset, size):
    stream.seek(offset)
    data = stream.read(size)
    if len(data) != size:
        sys.exit(f"arccatalog: {stream.name}: truncated .arc metadata")
    return data


def read_arc(path):
    """Read small manifest fields and hash the exact package with bounded memory."""
    with Path(path).open("rb") as stream:
        return arc_facts(path, stream)


def arc_facts(path, stream):
    file_size = os.fstat(stream.fileno()).st_size
    magic, fmt, _, m_off, m_size, s_off, s_count, policy = struct.unpack(
        HEADER_FMT, read_at(stream, 0, struct.calcsize(HEADER_FMT)))
    if magic != 0x304C4341:
        sys.exit(f"arccatalog: {path}: not an .arc module")
    if fmt != 1 or m_size < MANIFEST_SIZE:
        sys.exit(f"arccatalog: {path}: not an ABI 1.0 package; rebuild it")
    seg_size = struct.calcsize(SEGMENT_FMT)
    if m_off + m_size > file_size or not 1 <= s_count <= 4 or s_off + s_count * seg_size > file_size:
        sys.exit(f"arccatalog: {path}: invalid .arc manifest or segment bounds")
    raw = read_at(stream, m_off, MANIFEST_SIZE)
    try:
        m = arclet_compat.parse_manifest(raw)
    except ValueError as e:
        sys.exit(f"arccatalog: {path}: {e}")
    version = m["version"][0] << 16 | m["version"][1] << 8 | m["version"][2]
    archs, abis = [], set()
    server = False
    for i in range(s_count):
        arch, major, minor = struct.unpack(SEGMENT_FMT, read_at(stream, s_off + i * seg_size, seg_size))[:3]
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
    stream.seek(0)
    digest = hashlib.sha512()
    for chunk in iter(lambda: stream.read(256 * 1024), b""):
        digest.update(chunk)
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
        "sdk_version": ".".join(map(str, m["sdk"])), "permissions": m["permissions"], "ram": m["ram"], "net_hosts": m["net_hosts"],
        "size": file_size, "sha512": digest.hexdigest(),
        **({"kind": "system"} if m["kind"] == "system" else {}),
        **({"kind": "driver", "driver": driver_facts(path, stream, m_off, m_size)} if m["kind"] == "driver" else {}),
    }


DRIVER_PROVIDES = {1: "render3d"}
HARDWARE = ["color-display", "mono-display", "psram", "sd", "speaker", "piezo", "wifi", "gamepad"]


def driver_facts(path, stream, m_off, m_size):
    """A driver's ArcDriverManifest, after its ArcSystemManifest: what the Store picks it by."""
    at = m_off + MANIFEST_SIZE
    end = m_off + m_size
    system_size = struct.unpack("<H", read_at(stream, at + 4, 2))[0] if at + 8 <= end else 0
    at += system_size
    if not system_size or at + 16 > end:
        sys.exit(f"arccatalog: {path}: a driver without its driver block")
    magic, size, provides, version, hardware, priority, _ = struct.unpack("<IHBBIHH", read_at(stream, at, 16))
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


def stage_arc(source, games, expected_id, target):
    """Stage a stable snapshot before reading the metadata or calculating the hash."""
    with tempfile.TemporaryDirectory(dir=games) as work:
        snapshot = Path(work) / "package.arc"
        shutil.copyfile(source, snapshot)
        arc = read_arc(snapshot)
        if arc["version"] == "0.0.0":
            sys.exit(f'arccatalog: {source}: set "version" in game.json (the store needs one to offer updates)')
        if arc["id"] != expected_id:
            sys.exit(f"arccatalog: {source}: game.json says {expected_id}, the module says {arc['id']}")
        if arc.pop("arch") != [target]:
            sys.exit(f"arccatalog: {source}: not a package for {target} alone")
        name = f"{arc['id']}-{arc['version']}.{target}.arc"
        snapshot.replace(games / name)
        return arc, {"url": "games/" + name, "size": arc.pop("size"), "sha512": arc.pop("sha512")}


def stage_targets(packages, games, expected_id, prefix=""):
    """One release: equal signed facts everywhere, one exact package for each target."""
    if not packages:
        sys.exit(f"arccatalog: {expected_id}: no target was built")
    release, targets = None, {}
    for target, source in sorted(packages.items()):
        arc, targets[target] = stage_arc(source, games, expected_id, target)
        if arc != (release or arc):
            sys.exit(f"arccatalog: {expected_id}: the {target} package describes another release")
        release = arc
        targets[target]["url"] = prefix + targets[target]["url"]
    return dict(release, targets=targets)


def entry(game_dir, packages, base_url, out):
    """The catalog record of one release; packages is {target: path of its .arc}."""
    meta = json.loads((Path(game_dir)/"game.json").read_text(encoding="utf-8"))
    games = Path(out) / "games"
    games.mkdir(parents=True, exist_ok=True)
    prefix = base_url.rstrip("/") + "/" if base_url else ""
    arc = stage_targets(packages, games, meta["id"], prefix)
    name = meta.get("name", {})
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
    return e


def prepare_entries(out, games, base_url=""):
    """Build entry records and stage package assets; out is a fresh staging directory."""
    if os.path.isdir(os.path.join(out, "games")):
        shutil.rmtree(os.path.join(out, "games"))
    os.makedirs(out, exist_ok=True)
    entries = [entry(d, packages, base_url, out) for d, packages in games]
    ids = [e["id"] for e in entries]
    if len(set(ids)) != len(ids):
        sys.exit("arccatalog: a game id is listed twice")
    return entries
