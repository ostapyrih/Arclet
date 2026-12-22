#!/usr/bin/env python3
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[2]
with tempfile.TemporaryDirectory() as directory:
    exe = Path(directory) / "mixer_stream_test"
    subprocess.run(["c++", "-std=c++17", "-Wall", "-Wextra", "-I", ROOT, "-I", ROOT / "build/toolchain/sdk/engine/include",
                    ROOT / "os/tests/mixer_stream_test.cpp", ROOT / "engine/mixer.cpp", "-o", exe], check=True)
    subprocess.run([exe], check=True)
