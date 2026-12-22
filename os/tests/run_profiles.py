"""Run firmware profile and save regression tests against an in-memory HAL."""
from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[2]
with tempfile.TemporaryDirectory() as tmp:
    exe = Path(tmp) / "profiles"
    # Stand in for the firmware's generated list of built-in games.
    (Path(tmp) / "embedded_games.h").write_text(
        "struct Image { const uint8_t *image; size_t size; };\n"
        "constexpr Image kEmbeddedGames[] = {{nullptr, 0}, {nullptr, 1}};  // a game and a system app\n")
    subprocess.run(["c++", "-I", tmp, "-std=c++17", "-Wall", "-I.", "-Ios", "-Ibuild/toolchain/sdk/engine/include", "-Ibuild/toolchain/sdk/sdk/include",
                    "os/tests/profiles_test.cpp", "os/kernel/loader/sha512.cpp", "os/kernel/settings.cpp", "os/kernel/saves.cpp", "os/kernel/library.cpp", "os/kernel/devmode.cpp", "os/kernel/volumes.cpp",
                    "-o", exe], cwd=root, check=True)
    subprocess.run([exe], check=True)
