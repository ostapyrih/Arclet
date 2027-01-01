#!/usr/bin/env python3
"""The queue and snapshots between a system app and the kernel, under ThreadSanitizer."""
from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[2]
with tempfile.TemporaryDirectory() as tmp:
    exe = Path(tmp) / "app_bridge"
    subprocess.run(["c++", "-std=c++17", "-g", "-fsanitize=thread", "-Wall", "-Wextra", "-Werror", "-I.", "-Ios",
                    "-Ibuild/toolchain/sdk/engine/include", "-Ibuild/toolchain/sdk/sdk/include", "os/tests/app_bridge_test.cpp",
                    "os/kernel/app_bridge.cpp", "os/system/zones.cpp", "-o", str(exe), "-pthread"], cwd=root, check=True)
    subprocess.run([exe], check=True, timeout=30)
