#!/usr/bin/env python3
"""Exercise the actual MIPI task with delayed SPI completions."""
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[2]
with tempfile.TemporaryDirectory() as directory:
    exe = Path(directory) / "mipi_dma_test"
    subprocess.run(["c++", "-std=c++17", "-Wall", "-Wextra", "-Wno-unused-parameter", "-I", ROOT, "-I", ROOT / "os",
                    "-I", ROOT / "build/toolchain/sdk/engine/include", ROOT / "os/tests/mipi_dma_test.cpp",
                    ROOT / "os/drivers/mipi_dcs.cpp", "-o", exe], check=True)
    subprocess.run([exe], check=True)
print("ok   MIPI DMA ownership, rejected transfers, Kodeck geometry and startup")
