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
    subprocess.run(["c++", "-std=c++17", "-Wall", "-I.", "-Iengine/include",
                    "os/tests/local_test.cpp", "-o", exe], cwd=root, check=True)
    subprocess.run([exe], check=True)
    subprocess.run(["c++", "-std=c++17", "-Wall", "-I.", "-Iengine/include",
                    '-DARCLET_LOCAL_GAME="test-room"', "studio/tests/local_udp.cpp",
                    "studio/simulator/local.cpp", "-o", exe], cwd=root, check=True)
    with subprocess.Popen([exe, "host"]) as host:
        subprocess.run([exe], check=True, timeout=10)
        if host.wait(timeout=10):
            raise RuntimeError("local host missed reply")
    print("ok   Studio multiplayer over loopback UDP between two processes")
    subprocess.run(["c++", "-std=c++17", "-Wall", "-Isdk/include",
                    "studio/tests/netcode.cpp", "-o", exe], cwd=root, check=True)
    subprocess.run([exe], check=True)
