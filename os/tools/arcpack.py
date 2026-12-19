#!/usr/bin/env python3
"""Pack linked Arclet module ELFs into a .arc file (see engine/include/arclet/arc_format.h).

    arcpack.py <out.arc> <id> --elf esp32=a.elf --elf esp32s3=b.elf [--meta game.json]
               [--key signing.key [--cert publisher.cert]] [--ram N]

One code segment per architecture; the console loads only its own.

The ELF must be linked with sdk/ld/arc_module.ld and -Wl,--emit-relocs,--no-relax.
Every R_XTENSA_32 word becomes a loader reloc; PC-relative relocs must stay inside text.
"""
import os
from pathlib import Path
import re
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

DATA_BASE = 0x20000000
IN_DATA = 1 << 31
TO_DATA = 1 << 30

R_XTENSA_NONE, R_XTENSA_32 = 0, 1
R_XTENSA_ASM_EXPAND = 11
R_XTENSA_DIFF = (18, 19, 20)       # DIFF8/16/32: differences inside one section
R_XTENSA_SLOT_OP = range(20, 35)   # SLOT0_OP..SLOT14_OP: PC-relative / immediates
SHT_SYMTAB, SHT_RELA, SHT_NOBITS = 2, 4, 8
SHF_ALLOC = 2


def die(msg):
    sys.exit(f"arcpack: error: {msg}")


class Elf:
    def __init__(self, blob):
        self.b = blob
        if blob[:4] != b"\x7fELF" or blob[4] != 1 or blob[5] != 1:
            die("not a 32-bit little-endian ELF")
        (shoff,) = struct.unpack_from("<I", blob, 0x20)
        shentsize, shnum, shstrndx = struct.unpack_from("<HHH", blob, 0x2E)
        self.sh = [struct.unpack_from("<IIIIIIIIII", blob, shoff + i * shentsize) for i in range(shnum)]
        strtab = self.sh[shstrndx]
        self.names = [self._str(strtab, s[0]) for s in self.sh]

    def _str(self, sec, off):
        start = sec[4] + off
        return self.b[start:self.b.index(b"\0", start)].decode()

    def section(self, name):
        for i, n in enumerate(self.names):
            if n == name:
                return i, self.sh[i]
        return None, None

    def data(self, sec):
        return self.b[sec[4]:sec[4] + sec[5]]

    def symbols(self):
        for s in self.sh:
            if s[1] == SHT_SYMTAB:
                strsec = self.sh[s[6]]
                for i in range(s[5] // 16):
                    name, value, size, info, other, shndx = struct.unpack_from("<IIIBBH", self.b, s[4] + i * 16)
                    yield self._str(strsec, name), value, shndx
                return

    def relas(self):
        for s in self.sh:
            if s[1] == SHT_RELA and self.sh[s[7]][2] & SHF_ALLOC:
                for i in range(s[5] // 12):
                    off, info, addend = struct.unpack_from("<IIi", self.b, s[4] + i * 12)
                    yield self.names[s[7]], off, info & 0xFF, info >> 8, s[6]


ARCHES = {"esp32": 1, "esp32s3": 2, "riscv32": 3}


def pack_segment(elf_path):
    """One code segment from a linked module ELF: (text, data, bss_size, entry, relocs)."""
    elf = Elf(open(elf_path, "rb").read())
    _, text = elf.section(".text")
    _, data = elf.section(".data")
    _, bss = elf.section(".bss")
    if text is None:
        die(f"{elf_path}: no .text section")
    text_bytes = bytearray(elf.data(text))
    data_bytes = bytearray(elf.data(data)) if data and data[5] else bytearray()
    bss_size = bss[5] if bss else 0
    # With an empty .data the SDK's linker script put .bss right behind the code: the module
    # would write over memory that is not its own.
    if bss_size and not DATA_BASE <= bss[3] < DATA_BASE + (1 << 28):
        die(f"{elf_path}: .bss is linked at {bss[3]:#x}, outside the data segment")
    text_end = len(text_bytes)
    data_end = DATA_BASE + len(data_bytes) + bss_size

    def segment_of(addr):
        if 0 <= addr <= text_end:
            return "text"
        if DATA_BASE <= addr <= data_end:
            return "data"
        return None

    entry = next((v for n, v, _ in elf.symbols() if n == "__arc_entry"), None)
    if entry is None or segment_of(entry) != "text":
        die("__arc_entry not found in text (link sdk/runtime/crt.cpp)")

    syms = list(elf.symbols())
    relocs = []
    for sec_name, off, rtype, sym_idx, _ in elf.relas():
        where = segment_of(off)
        if where is None:
            continue  # reloc in a section we do not load
        if rtype == R_XTENSA_32:
            if syms[sym_idx][0] in ("__arc_writable_offset", "__arc_ram_offset") and syms[sym_idx][2] == 0xfff1:
                continue  # absolute byte count, not a pointer
            buf, local = (text_bytes, off) if where == "text" else (data_bytes, off - DATA_BASE)
            if local + 4 > len(buf):
                die(f"R_XTENSA_32 at {off:#x} lies in bss")
            (value,) = struct.unpack_from("<I", buf, local)
            target = segment_of(value)
            if target is None:
                die(f"pointer {value:#x} at {off:#x} ({sec_name}) points outside the module "
                    "(a call into the system not going through SystemApi?)")
            struct.pack_into("<I", buf, local, value - (DATA_BASE if target == "data" else 0))
            relocs.append((off - (DATA_BASE if where == "data" else 0))
                          | (IN_DATA if where == "data" else 0) | (TO_DATA if target == "data" else 0))
        elif rtype in R_XTENSA_SLOT_OP or rtype == R_XTENSA_ASM_EXPAND:
            if where != "text":
                die(f"instruction reloc outside text at {off:#x}")
            if sym_idx and sym_idx < len(syms):
                sname, svalue, _ = syms[sym_idx]
                if svalue and segment_of(svalue) == "data":
                    die(f"PC-relative reference from text to data symbol {sname!r} at {off:#x}")
        elif rtype == R_XTENSA_NONE or rtype in R_XTENSA_DIFF:
            pass
        else:
            die(f"unsupported relocation type {rtype} at {off:#x} in {sec_name}")
    relocs.sort()
    while len(text_bytes) % 4:
        text_bytes.append(0)
    return bytes(text_bytes), bytes(data_bytes), bss_size, entry, relocs


HEADER_FMT = "<IHHIIIII"                 # ArcHeader
SEGMENT_FMT = "<B3xHHIIIIII"             # ArcSegment
ARC_MAGIC, ARC_FORMAT, ARC_CERT_MAGIC = 0x304C4341, 0, 0x43435241


def report_memory(segs, flash, stream, ram_min, ram_wanted, modes):
    print("Static module allocations (per target, before allocator overhead):")
    for arch, name, text, data, bss, _, _ in segs:
        if arch == 128:
            continue  # the server does not run on the console
        writable, resources, prefix = struct.unpack_from("<III", data, 4) if flash else (0, 0, 0)
        ram_data = len(data) - prefix + bss + 4  # loader's allocation includes a four-byte tail
        label = "RAM fallback" if flash and not stream else "RAM load"
        print(f"  {name} {label}: EXEC {len(text)} B; DRAM {ram_data} B (data + BSS + loader tail)")
        if flash and not stream:
            print(f"  {name} XIP: DRAM {len(data) - writable + bss + 4} B; "
                  f"code and read-only data mapped from flash ({resources} B of resources)")
        elif resources:
            print(f"  {name} resources: {resources} B read from the package")

    runner = Path(__file__).resolve().parents[2] / "os/kernel/runner.h"
    stack = int(re.search(r"kNativeGameStackBytes = (\d+);", runner.read_text()).group(1))
    print("Runtime budget (separate from the static module; excludes OS and allocator overhead):")
    print(f"  Game task stack: {stack} B reserved; actual usage depends on the game.")
    print(f"  Game heap: ram_min {ram_min} B required; ram_wanted {ram_wanted} B advisory.")
    print("  Standard canvas estimates (two buffers, within the game heap when used):")
    if modes & 1:
        print("    Mono 128x64, 4 bpp: 8192 B (2 x 4096 B)")
    if modes & 2:
        print("    Color16 160x120, 4 bpp: 19200 B (2 x 9600 B)")
        print("    Color256 160x120, 8 bpp: 38400 B (2 x 19200 B)")
    print("  The build cannot predict the chosen canvas or other runtime allocations.")


def main():
    import argparse
    ap = argparse.ArgumentParser(description="Pack module ELFs (one per architecture) into a .arc file.")
    ap.add_argument("out")
    ap.add_argument("name")
    ap.add_argument("--elf", action="append", required=True, metavar="ARCH=ELF",
                    help=f"code for one architecture ({', '.join(ARCHES)}); repeat for each")
    ap.add_argument("--server", help="WASM server module")
    ap.add_argument("--flash", action="store_true", help="native ELF uses the flash/resource layout")
    ap.add_argument("--stream-resources", action="store_true", help="use RAM code and file reads")
    ap.add_argument("--meta", help="game.json")
    ap.add_argument("--key", help="Ed25519 signing key (sdk/tools/arckeys.py)")
    ap.add_argument("--cert", help="publisher certificate (arckeys.py cert); --key is then the publisher key")
    ap.add_argument("--ram", type=int, default=0, help="extra DRAM the game needs at run time")
    ap.add_argument("--memory-report", action="store_true", help="show native module and runtime memory budgets")
    args = ap.parse_args()

    segs = []
    for spec in args.elf:
        arch, _, path = spec.partition("=")
        if arch not in ARCHES or not path:
            die(f"--elf {spec!r}: expected ARCH=path with ARCH one of {', '.join(ARCHES)}")
        segs.append((ARCHES[arch], arch) + pack_segment(path))

    if args.server:
        wasm = open(args.server, "rb").read()
        if not wasm.startswith(b"\0asm\1\0\0\0") or len(wasm) > 65536:
            die("expected a WASM v1 module up to 64 KiB")
        segs.append((128, "wasm", wasm, b"", 0, 0, []))
    manifest, policy, memory = manifest_with_policy(args.name, args.meta, args.ram)
    if policy and bool(policy & 4) != bool(args.server):
        die("session policy does not match server segment")
    hsize = struct.calcsize(HEADER_FMT)
    seg_off = hsize + len(manifest)
    body_off = seg_off + len(segs) * struct.calcsize(SEGMENT_FMT)
    table, bodies = b"", b""
    major, minor = read_abi()
    for arch_id, _, text, data, bss, entry, relocs in segs:
        segment = struct.pack(SEGMENT_FMT, arch_id, major, minor, body_off + len(bodies),
                              len(text), len(data), bss, entry, len(relocs))
        if args.flash and arch_id != 128:
            if len(data) < 16:
                die("missing native flash header")
            magic, writable, resources, ram = struct.unpack_from("<4sIII", data)
            if magic != b"XIP2" or not 16 + resources <= ram <= writable <= len(data) or ram % 16 or writable % 8:
                die("invalid native flash header")
            segment = segment[:3] + bytes([3 if args.stream_resources else 1]) + segment[4:]
        table += segment
        bodies += text + data + struct.pack(f"<{len(relocs)}I", *relocs)
        while len(bodies) % 4:
            bodies += b"\0"
    header = struct.pack(HEADER_FMT, ARC_MAGIC, ARC_FORMAT, hsize, hsize, len(manifest), seg_off, len(segs), policy)
    blob = header + manifest + table + bodies
    signed = ""
    if args.key:
        import arckeys
        import ed25519
        seed, pub = arckeys.load(args.key)
        if args.cert:
            cert = open(args.cert, "rb").read()
            if len(cert) != 128 or struct.unpack_from("<I", cert)[0] != ARC_CERT_MAGIC or cert[8:40] != pub:
                die(f"{args.cert}: not a certificate for {args.key}")
            blob += cert
        blob += struct.pack("<II", ARC_SIG_MAGIC, struct.unpack_from("<I", pub)[0]) + ed25519.sign(seed, blob)
        signed = f", signed with {os.path.basename(args.key)}" + (" + certificate" if args.cert else "")
    with open(args.out, "wb") as f:
        f.write(blob)
    parts = ", ".join(f"{name}: text {len(t)} B, data {len(d)} B, bss {b} B, {len(r)} relocs"
                      for _, name, t, d, b, _, r in segs)
    print(f"arcpack: {args.out}: {len(blob)} B ({parts}){signed}")
    if args.memory_report:
        report_memory(segs, args.flash, args.stream_resources, *memory)


ARC_MANIFEST_MAGIC, ARC_SIG_MAGIC = 0x4D435241, 0x47535241
API_TYPES = {"native": 1, "arduboy": 2}
BUTTONS = {"up": 1, "down": 2, "left": 4, "right": 8, "a": 16, "b": 32, "x": 64, "y": 128, "l1": 256, "r1": 512,
           "l2": 1024, "r2": 2048, "start": 4096, "select": 8192, "l3": 16384, "r3": 32768,
           "dpad": 15, "core": 63}
FEATURES = {"audio": 1, "net": 2, "sd": 4, "rumble": 8, "local": 16, "match": 32, "server": 64, "cloud-database": 512, "cloud-files": 1024, "3d": 2048}


def utf8_field(text, size):
    b = text.encode()
    if len(b) >= size:
        die(f"{text!r} is longer than {size - 1} bytes in UTF-8")
    return b


def bits(names, table, what):
    v = 0
    for n in names:
        if n not in table:
            die(f"unknown {what} {n!r} in game.json (one of {', '.join(table)})")
        v |= table[n]
    return v


# ArcManifest.kind: a game, a system app (the Store) that gets the privileged API,
# or a driver (render3d.h) that the OS loads next to the games that use it.
KINDS = {"game": 0, "system": 1, "driver": 2}


# System apps (os/system/system_app.h): what each may do, signed with the module.
PERMISSIONS = {"store": 1, "launch": 2, "wifi": 4, "java": 8, "settings": 16, "gamepad": 32, "update": 64,
               "storage": 128, "reset": 256, "games": 512, "players": 1024, "account": 2048, "social": 4096}
ARC_SYSTEM_MANIFEST_MAGIC, SYSTEM_FMT = 0x50535241, "<IHHII"


def system_block(meta):
    asked = meta.get("permissions")
    if not isinstance(asked, list) or len(set(asked)) != len(asked):
        die('a system app lists its "permissions" in game.json ([] = none)')
    version = str(meta.get("min_system", ""))
    if not re.fullmatch(r"\d{1,3}\.\d{1,3}\.\d{1,3}", version) or max(map(int, version.split("."))) > 255:
        die('a system app names the oldest OS it runs on: "min_system": "X.Y.Z"')
    major, minor, patch = map(int, version.split("."))
    return struct.pack(SYSTEM_FMT, ARC_SYSTEM_MANIFEST_MAGIC, struct.calcsize(SYSTEM_FMT), 0,
                       bits(asked, PERMISSIONS, "permission"), major << 16 | minor << 8 | patch)


# Drivers (arc_format.h ArcDriverManifest): what one provides and the hardware it needs.
# The kernel, the Store and the publisher pick the driver by these (driver_pick.h).
DRIVER_PROVIDES = {"render3d": 1}
HARDWARE = {"color-display": 1, "mono-display": 2, "psram": 4, "sd": 8, "speaker": 16, "piezo": 32,
            "wifi": 64, "gamepad": 128}
ARC_DRIVER_MANIFEST_MAGIC, DRIVER_FMT = 0x56524441, "<IHBBIHH"


def driver_block(meta):
    d = meta.get("driver")
    if not isinstance(d, dict) or set(d) - {"provides", "version", "priority", "hardware"}:
        die('a driver says what it provides: "driver": {"provides": "render3d", "version": 1, '
            '"priority": 0, "hardware": [...]}')
    if d.get("provides") not in DRIVER_PROVIDES:
        die(f'unknown driver interface {d.get("provides")!r} (one of {", ".join(DRIVER_PROVIDES)})')
    version, priority = d.get("version"), d.get("priority", 0)
    if type(version) is not int or not 1 <= version <= 255 or type(priority) is not int or not 0 <= priority <= 65535:
        die('a driver names its interface "version" (1-255) and a "priority" (0-65535, 0 = the portable fallback)')
    hardware = d.get("hardware", [])
    if not isinstance(hardware, list) or len(set(hardware)) != len(hardware):
        die('a driver lists the "hardware" it needs ([] = none)')
    return struct.pack(DRIVER_FMT, ARC_DRIVER_MANIFEST_MAGIC, struct.calcsize(DRIVER_FMT), DRIVER_PROVIDES[d["provides"]],
                       version, bits(hardware, HARDWARE, "hardware"), priority, 0)


def pack_manifest(name, meta_path, ram):
    return manifest_with_policy(name, meta_path, ram)[0]


def manifest_with_policy(name, meta_path, ram):
    import json
    meta = json.load(open(meta_path)) if meta_path else {}
    kind = meta.get("type", "native")
    ver = [int(x) for x in str(meta.get("version", "0.0.0")).split(".")] + [0, 0]
    modes = meta.get("display", ["mono"] if kind == "arduboy" else ["mono", "color"])
    mode_bits = (1 if "mono" in modes else 0) | (2 if "color" in modes else 0)
    # Arduboy sketches assume the six Arduboy buttons; native games say what they need.
    req = meta.get("requires", {"buttons": ["core"]})
    uses = meta.get("uses", {})
    b_req = bits(req.get("buttons", []), BUTTONS, "button")
    b_use = bits(uses.get("buttons", []), BUTTONS, "button") | b_req
    f_req = bits(req.get("features", []), FEATURES, "feature")
    f_use = bits(uses.get("features", []), FEATURES, "feature") | f_req
    if meta.get("server"):
        f_use |= FEATURES["match"] | FEATURES["server"]
    if "world" in meta:
        die("Worlds is retired; use sessions and Cloud Database")
    if "sessions" in meta:
        policy = meta["sessions"]
        flags = {"player_create", "relay", "wasm", "save"}
        if (not isinstance(policy, dict)
                or set(policy) != flags | {"max_players"}
                or any(type(policy[k]) is not bool for k in flags)
                or type(policy["max_players"]) is not int or not 1 <= policy["max_players"] <= 32
                or not (policy["relay"] or policy["wasm"]) or policy["wasm"] != bool(meta.get("server"))
                or policy["save"] and not policy["wasm"]):
            die("invalid sessions policy or incompatible server")
        f_req |= 256
        f_use |= 256 | FEATURES["match"]
    a_req = int(req.get("axes", 0))
    a_use = max(int(uses.get("axes", 0)), a_req)
    titles = meta.get("name", {})
    hosts = ",".join(meta.get("net", {}).get("hosts", []))
    if hosts and not f_use & FEATURES["net"]:
        die('game.json lists "net" hosts but not the "net" feature (requires or uses)')
    app_kind = meta.get("kind", "game")
    if app_kind not in KINDS:
        die(f'unknown "kind" {app_kind!r} in game.json (one of {", ".join(KINDS)})')
    fmt = "<IHHIBBBBIIIIIIHHI28s32s48s32s64sI"
    size = struct.calcsize(fmt)
    ram_min = int(meta.get("ram", ram))
    ram_wanted = int(meta.get("ram_wanted", ram_min))
    encoded = 0
    if "world" in meta:
        die("Worlds is retired; use sessions and Cloud Database")
    if "sessions" in meta:
        encoded = 0x53010000 | (policy["max_players"] << 8)
        for i, key in enumerate(("player_create", "relay", "wasm", "save")):
            encoded |= policy[key] << i
    block = system_block(meta) if app_kind in ("system", "driver") else b""
    if app_kind == "driver":
        block += driver_block(meta)
    elif "driver" in meta:
        die('only a driver ("kind": "driver") has a "driver" block')
    return struct.pack(fmt, ARC_MANIFEST_MAGIC, ARC_FORMAT, size, ver[0] << 16 | ver[1] << 8 | ver[2], API_TYPES[kind],
                       mode_bits, a_req, a_use, b_req, b_use, f_req, f_use, ram_min,
                       ram_wanted, 0, 0, 0, utf8_field(name, 28),
                       utf8_field(titles.get("en", name), 32), utf8_field(titles.get("uk", titles.get("en", name)), 48),
                       utf8_field(meta.get("author", ""), 32), utf8_field(hosts, 64), KINDS[app_kind]) + block, encoded, (
                           ram_min, ram_wanted, mode_bits)


def read_abi():
    import os
    import re
    hdr = os.path.join(os.path.dirname(__file__), "..", "..", "build/toolchain/sdk/engine/include/arclet/system_api.h")
    text = open(hdr).read()
    major = int(re.search(r"#define ARCLET_ABI_MAJOR (\d+)", text).group(1))
    minor = int(re.search(r"#define ARCLET_ABI_MINOR (\d+)", text).group(1))
    return major, minor


if __name__ == "__main__":
    main()
