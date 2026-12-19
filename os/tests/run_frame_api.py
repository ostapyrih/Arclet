#!/usr/bin/env python3
"""The frame API (PLAN 2.7) through the real engine and the software backend."""
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[2]
with tempfile.TemporaryDirectory() as directory:
    exe = Path(directory) / "frame_api_test"
    sources = ["os/tests/frame_api_test.cpp", "engine/api.cpp", "engine/font_data.cpp",
               "engine/gfx.cpp", "engine/render_software.cpp", "engine/mixer.cpp", "engine/render3d.cpp"]
    subprocess.run(["c++", "-std=c++17", "-Wall", "-Wextra", "-I", ROOT, "-I", ROOT / "build/toolchain/sdk/engine/include",
                    *(ROOT / source for source in sources), "-o", exe], check=True)
    subprocess.run([exe], check=True)
