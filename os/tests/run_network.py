from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[2]
with tempfile.TemporaryDirectory() as tmp:
    exe = Path(tmp) / "network"
    subprocess.run(["c++", "-std=c++17", "-Wall", "-Ios", "-Iengine/include", "-Isdk/include",
                    "os/tests/network_test.cpp", "-o", exe], cwd=root, check=True)
    subprocess.run([exe], check=True)
    subprocess.run(["c++", "-std=c++17", "-Wall", "-Ios", "-Iengine/include", "-Isdk/include",
                    "os/tests/identity_test.cpp", "os/kernel/identity.cpp", "os/kernel/json.cpp",
                    "-o", exe], cwd=root, check=True)
    subprocess.run([exe], check=True)
