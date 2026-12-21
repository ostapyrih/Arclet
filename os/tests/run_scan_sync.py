#!/usr/bin/env python3
"""Follow a simulated panel refresh: no pass may show two frames."""
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[2]
with tempfile.TemporaryDirectory() as directory:
    exe = Path(directory) / "scan_sync_test"
    subprocess.run(["c++", "-std=c++17", "-O1", "-g", "-fsanitize=address,undefined", "-Wall", "-Wextra",
                    "-Wno-unused-parameter", "-I", ROOT, "-I", ROOT / "os", "-I", ROOT / "engine",
                    "-I", ROOT / "build/toolchain/sdk/engine/include", ROOT / "os/tests/scan_sync_test.cpp",
                    ROOT / "os/drivers/mipi_dcs.cpp", ROOT / "engine/render_software.cpp", "-o", exe], check=True)
    subprocess.run([exe], check=True, env={"ASAN_OPTIONS": "detect_leaks=0"})
print("ok   picture follows the panel refresh")
