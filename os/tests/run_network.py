from pathlib import Path
import subprocess
import tempfile
import sys

root = Path(__file__).resolve().parents[2]
with tempfile.TemporaryDirectory() as tmp:
    exe = Path(tmp) / "network"
    # Compile the real worker; dead-strip hardware/network functions outside the fixture.
    link = "-Wl,-dead_strip" if sys.platform == "darwin" else "-Wl,--gc-sections"
    subprocess.run(["c++", "-std=c++17", "-O1", "-ffunction-sections", "-fdata-sections", link,
                    "-I.", "-Ios", "-Ibuild/toolchain/sdk/engine/include",
                    "os/tests/game_service_lane_test.cpp", "os/kernel/json.cpp", "-o", exe], cwd=root, check=True)
    subprocess.run([exe], check=True)
    for defines in ([], ["-DARCLET_STUDIO_S3"]):
        subprocess.run(["c++", "-std=c++17", "-O1", "-ffunction-sections", "-fdata-sections", link,
                        "-I.", "-Ios", "-Ibuild/toolchain/sdk/engine/include",
                        "-Ibuild/toolchain/sdk/sdk/include", *defines,
                        "os/tests/studio_store_boot_priority_test.cpp", "-o", exe], cwd=root, check=True)
        subprocess.run([exe], check=True)
    subprocess.run(["c++", "-std=c++17", "-O1", "-pthread", "-ffunction-sections",
                    "-fdata-sections", link, "-DARCLET_STUDIO_S3", "-I.", "-Ios",
                    "-Ibuild/toolchain/sdk/engine/include", "-Ibuild/toolchain/sdk/sdk/include",
                    "os/tests/studio_store_probe_test.cpp", "-o", exe], cwd=root, check=True)
    subprocess.run([exe], check=True, timeout=5)
    subprocess.run(["c++", "-std=c++17", "-Wall", "-Wextra", "-Werror", "-I.", "-Ios", "-Ibuild/toolchain/sdk/engine/include",
                    "os/tests/playtime_test.cpp", "-o", exe], cwd=root, check=True)
    subprocess.run([exe], check=True)
    subprocess.run(["c++", "-std=c++17", "-Wall", "-I.", "-Ios", "-Ibuild/toolchain/sdk/engine/include", "-Ibuild/toolchain/sdk/sdk/include",
                    "os/tests/network_test.cpp", "-o", exe], cwd=root, check=True)
    subprocess.run([exe], check=True)
    subprocess.run(["c++", "-std=c++17", "-Wall", "-I.", "-Ios", "-Ibuild/toolchain/sdk/engine/include", "-Ibuild/toolchain/sdk/sdk/include",
                    "os/tests/identity_test.cpp", "os/kernel/identity.cpp", "os/kernel/json.cpp",
                    "-o", exe], cwd=root, check=True)
    subprocess.run([exe], check=True)
    for target, extra in [("ESP32", []), ("ESP32S3", []), ("ESP32", ["-DARCLET_STUDIO_QEMU"])]:
        subprocess.run(["c++", "-std=c++17", "-Wall", "-I.", "-Ios", "-Ios/tests/factory_serial",
                        "-Ibuild/toolchain/sdk/engine/include", "-Ibuild/toolchain/sdk/sdk/include",
                        "-DARCLET_TEST_EFUSE", "-DESP_PLATFORM", f"-DCONFIG_IDF_TARGET_{target}=1",
                        '-DARCLET_TEST_SIGNER_HEX="test-transport-flag"',
                        *extra, "os/tests/identity_test.cpp", "os/kernel/identity.cpp", "os/kernel/json.cpp",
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
