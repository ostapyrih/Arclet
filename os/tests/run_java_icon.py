#!/usr/bin/env python3
"""Exercise the actual Java installer and library against temporary storage."""
from pathlib import Path
import subprocess
import sys
import tempfile

root = Path(__file__).resolve().parents[2]
# Drop the kernel code this test does not link; Apple's linker has its own flag for it.
strip = "-Wl,-dead_strip" if sys.platform == "darwin" else "-Wl,--gc-sections"
with tempfile.TemporaryDirectory() as tmp:
    exe = Path(tmp) / "java_icon"
    (Path(tmp) / "embedded_games.h").write_text(
        "struct Image { const uint8_t *image; size_t size; };\n"
        "constexpr Image kEmbeddedGames[] = {{nullptr, 0}};\n")
    subprocess.run(["c++", "-I", tmp, "-std=c++17", "-Wall", "-O2",
                    "-ffunction-sections", "-fdata-sections", strip,
                    "-I.", "-Ios", "-Iapps/j2me", "-Ibuild/toolchain/sdk/engine/include", "-Ibuild/toolchain/sdk/sdk/include",
                    "os/tests/java_icon_test.cpp", "os/kernel/import_registry.cpp", "os/kernel/j2me.cpp", "apps/j2me/vm/inflate.cpp",
                    "os/kernel/settings.cpp", "os/kernel/saves.cpp", "os/kernel/library.cpp", "os/kernel/devmode.cpp", "os/kernel/volumes.cpp",
                    "-o", exe], cwd=root, check=True)
    subprocess.run([exe], check=True)
