#!/usr/bin/env python3
"""Check published v1 output on both firmware targets with a trusted hex root public key."""
from pathlib import Path
import argparse
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[2]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("v1", type=Path, help="directory containing index.json")
    parser.add_argument("public_key", type=Path, help="trusted root public key (32 bytes, hex)")
    args = parser.parse_args()
    root = bytes.fromhex(args.public_key.read_text().strip())
    if len(root) != 32:
        parser.error("expected a 32-byte root public key")
    with tempfile.TemporaryDirectory() as work:
        tmp = Path(work)
        (tmp/"arc_keys.h").write_text(
            '#pragma once\n#include <stdint.h>\nstruct TrustedKey { const char *name; bool dev_only; uint8_t pub[32]; };\n'
            'static const TrustedKey kTrustedKeys[] = {{"fixture-root",false,{'
            + ','.join(map(str, root)) + '}}};\nstatic const int kTrustedKeyCount = 1;\n')
        exe = tmp/"site-reader"
        subprocess.run(["c++","-std=c++17","-O1","-DARCLET_DEV_MODE=0",f"-I{tmp}","-Ios","-I.",
                        "-Ibuild/toolchain/sdk/engine/include","os/tests/store_test.cpp",
                        *["os/kernel/"+name for name in ("json.cpp","store/catalog.cpp","update/manifest.cpp",
                          "loader/loader.cpp","loader/ed25519_verify.cpp","loader/sha512.cpp")],
                        "-o", str(exe)],cwd=ROOT,check=True)
        subprocess.run([exe,"--site",args.v1.resolve()],check=True)


if __name__ == "__main__":
    main()
