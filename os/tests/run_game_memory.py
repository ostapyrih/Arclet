#!/usr/bin/env python3
"""Run the session heap against a host backend with injected resource limits."""
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[2]
with tempfile.TemporaryDirectory() as directory:
    exe = Path(directory) / "game_memory_test"
    subprocess.run(["c++", "-std=c++17", "-Wall", "-Wextra", "-I", ROOT, "-I", ROOT / "build/toolchain/sdk/engine/include",
                    ROOT / "engine/game_memory.cpp", ROOT / "engine/gfx.cpp", "engine/render_software.cpp", ROOT / "engine/font_data.cpp",
                    ROOT / "os/tests/game_memory_test.cpp", "-o", exe], check=True)
    subprocess.run([exe], check=True)
print("ok   game heap budgets, fragmentation, PSRAM fallback, failed resize, canvas rollback and relaunch")
