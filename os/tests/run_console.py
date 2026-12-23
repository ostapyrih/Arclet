#!/usr/bin/env python3
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[2]
with tempfile.TemporaryDirectory() as directory:
    exe = Path(directory) / "console_test"
    subprocess.run(["c++", "-std=c++17", "-Wall", "-Wextra", "-I", ROOT / "os", ROOT / "os/tests/console_test.cpp",
                    "-o", exe], check=True)
    subprocess.run([exe], check=True)
print("ok   a late handshake line runs no console commands")
