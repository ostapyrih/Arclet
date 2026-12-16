"""Run opt-in NOR power-cut test against ESP LittleFS's pinned src/littlefs."""
from pathlib import Path
import subprocess
import sys
import tempfile

root = Path(__file__).resolve().parents[2]
src = Path(sys.argv[1]).resolve() if len(sys.argv) == 2 else None
if not src or not (src / "lfs.c").is_file() or not (src / "lfs_util.c").is_file():
    sys.exit("usage: python os/tests/run_playtime_littlefs.py <LittleFS src/littlefs dir>")

with tempfile.TemporaryDirectory() as work:
    target = Path(work)
    objects = []
    for c in ("lfs.c", "lfs_util.c"):
        obj = target / (c + ".o")
        subprocess.run(["cc", "-O2", "-DLFS_NO_DEBUG", "-DLFS_NO_WARN", "-DLFS_NO_ERROR",
                        "-c", src / c, "-o", obj], check=True)
        objects.append(obj)
    exe = target / "playtime-littlefs"
    subprocess.run(["c++", "-std=c++17", "-O2", "-Wall", "-Wextra", "-Werror",
                    "-Ios", "-Ibuild/toolchain/sdk/engine/include", "-I", src,
                    "os/tests/playtime_littlefs.cpp", *objects, "-o", exe], cwd=root, check=True)
    subprocess.run([exe], check=True)
