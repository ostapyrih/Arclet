#!/usr/bin/env python3
"""Collect a source-linked Studio S3 receipt from a firmware packaging workspace.
No signing keys are used; only JSON hashes, versions and normalized component IDs are emitted.
"""
import argparse
import hashlib
import json
from pathlib import Path, PurePosixPath
import re
import struct
import sys

HEX64 = re.compile(r"[0-9a-f]{64}")
HEX40 = re.compile(r"[0-9a-f]{40}")
ADDR_SIZE = re.compile(r"\b(0x[0-9a-fA-F]+)\s+(0x[0-9a-fA-F]+)\s+([^ ()\s]+\.a)\(([^()\s]+)\)")
ARCHIVE_ROW = re.compile(r"^([^ ()\s]+\.a)\(([^()\s]+)\)\s*$")
OUTPUT_ELF = re.compile(r"^OUTPUT\(([^ )]+) elf32-xtensa-le\)\s*$", re.MULTILINE)
COMPONENT = re.compile(r"[A-Za-z0-9_-]{1,65}")
AREAS = re.compile(r"\.(?:flash|iram|dram|rtc|ext_ram|sram|text|rodata|data|bss|tdata|vectors|init)(?:[._]|$)")
APP_FLASH = 0x10000
DESC = 0x20

def digest(data, algo="sha256"):
    return hashlib.new(algo, data).hexdigest()

def exact_version(raw):
    value = raw.split(b"\0", 1)[0].decode("ascii")
    if not re.fullmatch(r"[v0-9][A-Za-z0-9_.+\-]{1,30}", value):
        raise ValueError("unexpected IDF version metadata")
    return value

def app_description(image):
    if len(image) < DESC + 176 or image[0] != 0xe9 or struct.unpack_from("<I", image, DESC)[0] != 0xabcd5432:
        raise ValueError("no structurally valid ESP-IDF app descriptor")
    return {"idf_version": exact_version(image[DESC+112:DESC+144]),
            "app_elf_sha256": image[DESC+144:DESC+176].hex()}

def check_elf(elf):
    if elf[:6] != b"\x7fELF\x01\x01" or len(elf) < 52 or struct.unpack_from("<H",elf,18)[0] != 94:
        raise ValueError("expected a little-endian 32-bit Xtensa ELF")
    return digest(elf)

def identify(raw):
    p = PurePosixPath(raw)
    lib = p.name
    if not re.fullmatch(r"[A-Za-z0-9_.+-]{1,96}\.a",lib):
        raise ValueError("unexpected archive identifier")
    parts = p.parts
    if "esp-idf" in parts:
        pos = parts.index("esp-idf") + 1
        if pos < len(parts) - 1 and COMPONENT.fullmatch(parts[pos]):
            return "idf-built:" + parts[pos] + "/" + lib
    if "framework-espidf" in parts and "components" in parts:
        pos = parts.index("components") + 1
        if pos < len(parts) - 1 and COMPONENT.fullmatch(parts[pos]):
            return "idf-prebuilt:" + parts[pos] + "/" + lib
    return "external:" + lib

def parse_map(data, expected_elf):
    text = data.decode("utf-8", errors="strict")
    links = OUTPUT_ELF.findall(text)
    if len(links) != 1 or PurePosixPath(links[0]).name != expected_elf:
        raise ValueError("linker map does not name expected ELF target")
    cut = "\nLinker script and memory map\n"
    if cut not in text or not text.startswith("Archive member included to satisfy reference by file (symbol)"):
        raise ValueError("unexpected GNU linker map layout")
    top, tail = text.split(cut,1)
    included = set()
    for line in top.split("Discarded input sections",1)[0].splitlines():
        match = ARCHIVE_ROW.fullmatch(line)
        if match:
            included.add(identify(match[1]))
    live = set()
    alloc = False
    for line in tail.split("Cross Reference Table",1)[0].splitlines():
        if line.startswith("."):
            alloc = bool(AREAS.match(line.split()[0]))
        if alloc:
            match = ADDR_SIZE.search(line)
            if match and int(match[1],16) >= 0x10000000 and int(match[2],16)>0:
                live.add(identify(match[3]))
    if not included or not live:
        raise ValueError("linker map yielded no archive inclusion or allocated section evidence")
    return {"map_sha256": digest(data), "archive_members_selected": sorted(included),
            "observed_nonempty_allocated_section_contributions": sorted(live)}

def receipt(build, factory, manifest, expected, source_commit, run):
    factory_data = factory.read_bytes()
    if not HEX64.fullmatch(expected) or digest(factory_data) != expected:
        raise ValueError("factory bytes do not match exact expected SHA-256")
    if not HEX40.fullmatch(source_commit):
        raise ValueError("specify an exact source commit")
    app = (build/"firmware.bin").read_bytes()
    boot = (build/"bootloader.bin").read_bytes()
    if len(app) < 256 or len(boot) < 256 or factory_data[APP_FLASH:APP_FLASH+len(app)]!=app or not factory_data.startswith(boot):
        raise ValueError("factory does not contain the exact same-run app and bootloader")
    app_elf = check_elf((build/"firmware.elf").read_bytes())
    boot_elf = check_elf((build/"bootloader.elf").read_bytes())
    desc = app_description(app)
    if app_elf != desc["app_elf_sha256"]:
        raise ValueError("app binary embedded ELF digest differs from linked app ELF")
    raw_manifest = manifest.read_bytes()
    index = json.loads(raw_manifest)
    f = index["factory"]["studio-s3"]
    a = index["images"]["studio-s3"]
    for row,data in ((f,factory_data),(a,app)):
        if (row["size"]!=len(data) or row["sha512"]!=digest(data,"sha512")
                or row["partitions"]!="arclet_16mb_fs"):
            raise ValueError("packaged manifest does not describe the same app/factory bytes and layout")
    return {
        "type":"arclet-device-link-evidence-v1", "run":run,
        "source_commit":source_commit, "factory_sha256": expected,
        "manifest_sha256":digest(raw_manifest),
        "app":{"binary_sha256":digest(app),**desc,
               **parse_map((build/"firmware.map").read_bytes(),"firmware.elf")},
        "bootloader":{"binary_sha256":digest(boot),"elf_sha256":boot_elf,
                      **parse_map((build/"bootloader/bootloader.map").read_bytes(),"bootloader.elf")},
        "limits": [
            "The original producer verifies signatures; this receipt checks content identity, not signature authority.",
            "Receipt is authoritative for device linkage only if collected by the same trusted device package job.",
            "Archive selection and observed mapped contributions are distinct; confirm the receipt against final link closure.",
            "The app descriptor attests app ELF identity, not map authenticity. Bootloader association is the same-job record.",
        ],
    }

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build-dir",type=Path,required=True)
    parser.add_argument("--factory",type=Path,required=True)
    parser.add_argument("--expected-factory-sha256",required=True)
    parser.add_argument("--manifest",type=Path,required=True)
    parser.add_argument("--source-commit",required=True)
    parser.add_argument("--run",type=int)
    args = parser.parse_args()
    try:
        out = receipt(args.build_dir,args.factory,args.manifest,args.expected_factory_sha256,args.source_commit,args.run)
    except (OSError,ValueError,KeyError) as err:
        print(f"BLOCKED: {err}",file=sys.stderr)
        return 2
    print(json.dumps(out,indent=2,sort_keys=True))
    return 0

if __name__=="__main__":
    sys.exit(main())
