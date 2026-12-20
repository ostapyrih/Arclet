#!/usr/bin/env python3
"""Exercise the actual SDK wrapper through the stock game ABI and OS Cloud Database state."""
from pathlib import Path
import subprocess
import tempfile
import sys

root=Path(__file__).resolve().parents[2]
sdk=Path(sys.argv[1]).resolve() if len(sys.argv)>1 else root/"build/toolchain/sdk"
with tempfile.TemporaryDirectory() as tmp:
    exe=Path(tmp)/"cloud-database"
    subprocess.run(["c++","-std=c++17","-Wall","-Wextra","-Werror","-I",str(sdk/"engine/include"),
                    "-I",str(sdk/"sdk/include"),"-Ios","-I.","os/tests/cloud_database_test.cpp",
                    "os/kernel/cloud_database.cpp","os/kernel/cloud_database_wire.cpp",
                    "os/kernel/json.cpp","-o",str(exe)],cwd=root,check=True)
    subprocess.run([exe],check=True,timeout=8)
