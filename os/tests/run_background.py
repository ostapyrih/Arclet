#!/usr/bin/env python3
"""The kernel's background service (sync, Companion, app updates) on a scripted system."""
from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[2]
with tempfile.TemporaryDirectory() as tmp:
    exe = Path(tmp) / "background"
    subprocess.run(["c++", "-std=c++17", "-Wall", "-Wextra", "-Werror", "-I.", "-Ios", "-Ibuild/toolchain/sdk/engine/include",
                    "-Ibuild/toolchain/sdk/sdk/include", "os/tests/background_test.cpp", "os/kernel/background.cpp", "-o", str(exe)], cwd=root, check=True)
    subprocess.run([exe], check=True, timeout=15)
