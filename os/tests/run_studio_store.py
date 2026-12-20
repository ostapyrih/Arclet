"""Run Studio Store worker priority and trace fixtures without real networking."""
from pathlib import Path
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[2]
link = "-Wl,-dead_strip" if sys.platform == "darwin" else "-Wl,--gc-sections"

with tempfile.TemporaryDirectory() as tmp:
    for case in ("monitor", "priority"):
        binary = Path(tmp) / case
        subprocess.run([
            "c++", "-std=c++17", "-O2", "-ffunction-sections", "-fdata-sections", link,
            "-DARCLET_STUDIO_S3", "-DARCLET_DEV_MODE=0", '-DARCLET_VERSION="0.2.8"',
            "-I.", "-Ios", "-Ibuild/toolchain/sdk/engine/include", "-Ibuild/toolchain/sdk/sdk/include",
            f"os/tests/studio_store_{case}_test.cpp", "os/kernel/store/catalog.cpp",
            "os/kernel/json.cpp", "os/kernel/update/manifest.cpp", "-o", binary,
        ], cwd=ROOT, check=True)
        subprocess.run([binary], check=True)
        print(f"PASS Studio Store {case}")
