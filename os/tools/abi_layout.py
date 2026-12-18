#!/usr/bin/env python3
"""Rewrite the SystemApi slot list in engine/native_abi_layout.h from the pinned
SDK header (build/toolchain/sdk). Run it when a new ABI minor is pinned, then
review the diff: the payload size checks below the slots are kept by hand.

    python3 os/tools/abi_layout.py           # rewrite
    python3 os/tools/abi_layout.py --check   # fail if the file is out of date
"""
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
HEADER = ROOT / "build/toolchain/sdk/engine/include/arclet/system_api.h"
LAYOUT = ROOT / "engine/native_abi_layout.h"


def slots(src):
    body = src[src.index("typedef struct SystemApi {"):src.index("} SystemApi;")]
    body = re.sub(r"/\*.*?\*/", "", body, flags=re.S)
    body = re.sub(r"//[^\n]*", "", body)
    found = re.finditer(r"([A-Za-z_][\w\s*]*?)\(\s*\*\s*(\w+)\s*\)\s*(\([^;]*\))\s*;", body, re.S)
    return [(m[2], " ".join(m[1].split()), " ".join(m[3].split())) for m in found]


def render(src, old):
    table = slots(src)
    minor = re.search(r"#define ARCLET_ABI_MINOR (\d+)", src)[1]
    lines = "".join(f"ARCLET_ABI_SLOT({n}, {i}, {r}, {a})\n" for i, (n, r, a) in enumerate(table))
    new = re.sub(r"(ARCLET_ABI_SLOT\(millis, .*?\n)(?:ARCLET_ABI_SLOT\(.*\n)*", lambda _: lines, old, count=1)
    new = re.sub(r"Native ABI 0\.\d+ layout", f"Native ABI 0.{minor} layout", new, count=1)
    return re.sub(r"sizeof\(SystemApi\) == \d+ \* kPtr", f"sizeof(SystemApi) == {len(table) + 1} * kPtr", new, count=1)


def main():
    old = LAYOUT.read_text(encoding="utf-8")
    new = render(HEADER.read_text(encoding="utf-8"), old)
    if "--check" in sys.argv:
        if new != old:
            sys.exit("engine/native_abi_layout.h does not match the pinned SDK: run os/tools/abi_layout.py")
        return
    LAYOUT.write_text(new, encoding="utf-8")


if __name__ == "__main__":
    main()
