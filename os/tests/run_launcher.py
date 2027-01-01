#!/usr/bin/env python3
"""Launcher regressions independent of ESP-IDF, SDL and the live network."""
from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[2]
with tempfile.TemporaryDirectory() as tmp:
    exe = Path(tmp) / "launcher"
    subprocess.run(["c++", "-std=c++17", "-O2", "-Wall", "-I.", "-Ios", "-Ibuild/toolchain/sdk/engine/include", "-Ibuild/toolchain/sdk/sdk/include",
                    "os/tests/launcher_test.cpp", "os/launcher/launcher.cpp", "os/launcher/ui_text.cpp",
                    *map(str, sorted((root / "os/system").glob("*.cpp"))),
                    *map(str, sorted((root / "engine").glob("*.cpp"))),
                    "-o", str(exe)], cwd=root, check=True)
    subprocess.run([exe], check=True, timeout=15)
