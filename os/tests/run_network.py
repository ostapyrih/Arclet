from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[2]
with tempfile.TemporaryDirectory() as tmp:
    exe = Path(tmp) / "network"
    subprocess.run(["c++", "-std=c++17", "-Wall", "-Ios", "-Ibuild/toolchain/sdk/engine/include", "-Ibuild/toolchain/sdk/sdk/include",
                    "os/tests/network_test.cpp", "-o", exe], cwd=root, check=True)
    subprocess.run([exe], check=True)
    subprocess.run(["c++", "-std=c++17", "-Wall", "-Ios", "-Ibuild/toolchain/sdk/engine/include", "-Ibuild/toolchain/sdk/sdk/include",
                    "os/tests/identity_test.cpp", "os/kernel/identity.cpp", "os/kernel/json.cpp",
                    "-o", exe], cwd=root, check=True)
    subprocess.run([exe], check=True)
    subprocess.run(["c++", "-std=c++17", "-Wall", "-I.", "-Ibuild/toolchain/sdk/engine/include",
                    "os/tests/local_test.cpp", "-o", exe], cwd=root, check=True)
    subprocess.run([exe], check=True)
    subprocess.run(["c++", "-std=c++17", "-Wall", "-I.", "-Ibuild/toolchain/sdk/engine/include",
                    '-DARCLET_LOCAL_GAME="test-room"', "os/tests/local_udp.cpp",
                    "os/sim/local.cpp", "-o", exe], cwd=root, check=True)
    with subprocess.Popen([exe, "host"]) as host:
        subprocess.run([exe], check=True, timeout=10)
        if host.wait(timeout=10):
            raise RuntimeError("local host missed reply")
    print("ok   Studio multiplayer over loopback UDP between two processes")
    subprocess.run(["c++", "-std=c++17", "-Wall", "-Ibuild/toolchain/sdk/sdk/include",
                    "os/tests/netcode.cpp", "-o", exe], cwd=root, check=True)
    subprocess.run([exe], check=True)
