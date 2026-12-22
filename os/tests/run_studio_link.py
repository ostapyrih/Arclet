#!/usr/bin/env python3
"""Local services over USB: the console's side of the wire."""
from pathlib import Path
import subprocess
import sys
import tempfile

root = Path(__file__).resolve().parents[2]
sdk = Path(sys.argv[1]).resolve() if len(sys.argv) > 1 else root / "build/toolchain/sdk"
with tempfile.TemporaryDirectory() as tmp:
    exe = Path(tmp) / "studio-link"
    subprocess.run(["c++", "-std=c++17", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined", "-pthread",
                    "-I", str(sdk / "engine/include"), "-I", str(sdk / "sdk/include"), "-Ios", "-I.",
                    "os/tests/studio_link_test.cpp", "os/kernel/studio_link.cpp", "os/kernel/cloud_database.cpp",
                    "-o", str(exe)], cwd=root, check=True)
    subprocess.run([exe], check=True, timeout=8)
