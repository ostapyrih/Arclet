#!/usr/bin/env python3
"""Pack a linked Arclet module ELF into a .arc file (format v1, see engine/include/arclet/arc_format.h).

    arcpack.py <module.elf> <out.arc> <id> [--meta game.json] [--key signing.key] [--ram N]


The ELF must be linked with sdk/ld/arc_module.ld and -Wl,--emit-relocs,--no-relax.
Every R_XTENSA_32 word becomes a loader reloc; PC-relative relocs must stay inside text.
"""
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

ARC_MAGIC = 0x30435241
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


def main():
    import argparse
    ap = argparse.ArgumentParser()
    ap.add_argument("elf")
    ap.add_argument("out")
    ap.add_argument("name")
    ap.add_argument("--meta", help="game.json")
    ap.add_argument("--key", help="Ed25519 signing key (sdk/tools/arckeys.py)")
    ap.add_argument("--ram", type=int, default=0, help="extra DRAM the game needs at run time")
    args = ap.parse_args()
    elf_path, out_path, name = args.elf, args.out, args.name
    elf = Elf(open(elf_path, "rb").read())

    _, text = elf.section(".text")
    _, data = elf.section(".data")
    _, bss = elf.section(".bss")
    if text is None:
        die("no .text section")
    text_bytes = bytearray(elf.data(text))
    data_bytes = bytearray(elf.data(data)) if data and data[5] else bytearray()
    bss_size = bss[5] if bss else 0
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
    hdr = struct.pack("<IHHIIIII28s", ARC_MAGIC, *read_abi(), len(text_bytes), len(data_bytes),
                      bss_size, entry, len(relocs), name.encode()[:27])
    blob = hdr + bytes(text_bytes) + bytes(data_bytes) + struct.pack(f"<{len(relocs)}I", *relocs)
    blob += pack_meta(name, args.meta, args.ram)
    signed = ""
    if args.key:
        import arckeys
        import ed25519
        seed, pub = arckeys.load(args.key)
        blob += struct.pack("<II", ARC_SIG_MAGIC, struct.unpack_from("<I", pub)[0]) + ed25519.sign(seed, blob)
        signed = f", signed with {os.path.basename(args.key)}"
    with open(out_path, "wb") as f:
        f.write(blob)
    print(f"arcpack: {out_path}: text {len(text_bytes)} B, data {len(data_bytes)} B, "
          f"bss {bss_size} B, {len(relocs)} relocs, entry {entry:#x}{signed}")


ARC_META_MAGIC, ARC_SIG_MAGIC, ARC_FORMAT_VERSION = 0x4D435241, 0x47535241, 1
API_TYPES = {"native": 1, "arduboy": 2}


def utf8_field(text, size):
    b = text.encode()
    if len(b) >= size:
        die(f"{text!r} is longer than {size - 1} bytes in UTF-8")
    return b


def pack_meta(name, meta_path, ram):
    import json
    meta = json.load(open(meta_path)) if meta_path else {}
    kind = meta.get("type", "native")
    ver = [int(x) for x in str(meta.get("version", "0.0.0")).split(".")] + [0, 0]
    modes = meta.get("display", ["mono"] if kind == "arduboy" else ["mono", "color"])
    mode_bits = (1 if "mono" in modes else 0) | (2 if "color" in modes else 0)
    titles = meta.get("name", {})
    fmt = "<IHHIBBHIHH28s32s48s32s"
    size = struct.calcsize(fmt)
    return struct.pack(fmt, ARC_META_MAGIC, ARC_FORMAT_VERSION, size,
                       ver[0] << 16 | ver[1] << 8 | ver[2], API_TYPES[kind], mode_bits, 0,
                       int(meta.get("ram", ram)), 0, 0, utf8_field(name, 28),
                       utf8_field(titles.get("en", name), 32), utf8_field(titles.get("uk", titles.get("en", name)), 48),
                       utf8_field(meta.get("author", ""), 32))


def read_abi():
    import os
    import re
    hdr = os.path.join(os.path.dirname(__file__), "..", "..", "engine", "include", "arclet", "system_api.h")
    text = open(hdr).read()
    major = int(re.search(r"#define ARCLET_ABI_MAJOR (\d+)", text).group(1))
    minor = int(re.search(r"#define ARCLET_ABI_MINOR (\d+)", text).group(1))
    return major, minor


if __name__ == "__main__":
    main()
