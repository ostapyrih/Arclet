"""Convert a full Arclet split flash dump to a unified LittleFS data image."""
import argparse
from pathlib import Path, PurePosixPath
import struct

from littlefs import LittleFS, UserContext

LAYOUT = {4: (0x310000, 0xC0000), 8: (0x410000, 0x300000), 16: (0x610000, 0x800000)}


def volume(data, create=False):
    fs = LittleFS(context=UserContext(buffer=bytearray(data)), mount=False,
                  block_size=4096, block_count=len(data) // 4096, name_max=64 if create else 255,
                  read_size=128, prog_size=128, cache_size=512, lookahead_size=128)
    if create:
        fs.format()
    fs.mount()
    return fs


def destination(path, data):
    if path.parent == PurePosixPath("/"):
        if path.suffix == ".j2p":
            return "/games/" + path.name
        if path.suffix == ".arc":
            offset, = struct.unpack_from("<I", data, 8)
            kind, = struct.unpack_from("<I", data, offset + 252)
            if data[:4] != b"ACL0" or data[offset:offset+4] != b"ARCM" or kind not in (0, 1):
                raise ValueError(f"Unknown Arclet manifest in {path}")
            return ("/apps/" if kind else "/games/") + path.name
    return str(path)


def convert(raw):
    mb = len(raw) >> 20
    if len(raw) != mb << 20 or mb not in LAYOUT:
        raise ValueError("Expected a complete 4, 8 or 16 MiB flash dump")
    start, size = LAYOUT[mb]
    split = start + size
    parts = {}
    for pos in range(0x8000, 0x9000, 32):
        magic, typ, subtype, off, n, label, _ = struct.unpack_from("<HBBII16sI", raw, pos)
        if magic != 0x50AA:
            break
        if typ == 1 and subtype == 0x83:
            parts[label.rstrip(b"\0")] = (off, n)
    if parts.get(b"games") != (start, size) or parts.get(b"storage") != (split, len(raw)-split):
        raise ValueError("Expected legacy Arclet games and storage partitions")
    output = volume(b"\xff" * (len(raw)-start), create=True)
    files = {}
    for data in (raw[start:split], raw[split:]):
        if data == b"\xff" * len(data):
            continue
        old = volume(data)
        for folder, _, names in old.walk("/"):
            for name in names:
                path = PurePosixPath(folder) / name
                with old.open(str(path), "rb") as f:
                    content = f.read()
                dest = destination(path, content)
                if dest in files:
                    raise ValueError(f"Duplicate destination {dest}")
                files[dest] = content
                parent = str(PurePosixPath(dest).parent)
                if parent != "/":
                    output.makedirs(parent, exist_ok=True)
                with output.open(dest, "wb") as f:
                    f.write(content)
        old.unmount()
    output.unmount()
    image = bytes(output.context.buffer)
    check = volume(image)
    for path, content in files.items():
        with check.open(path, "rb") as f:
            if f.read() != content:
                raise ValueError(f"Verification failed for {path}")
    check.unmount()
    return start, image


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("backup", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    address, image = convert(args.backup.read_bytes())
    with args.output.open("xb") as f:
        f.write(image)
    print(f"Verified {args.output} ({len(image)} bytes), fs offset {address:#x}")
