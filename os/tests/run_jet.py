"""Regression checks for the optional Jet demo through the Arclet simulator."""
from pathlib import Path
import argparse
import re
import subprocess
import tempfile
import sys
import time

ROOT = Path(__file__).resolve().parents[2]


def run(*args, expected=0):
    proc = subprocess.run(args, cwd=ROOT, text=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    if proc.returncode != expected:
        raise RuntimeError(proc.stdout)
    return proc.stdout


def frames(log):
    assert "exit code 0 after 120 frames" in log, log
    hashes = re.findall(r"frame [0-9]+ hash ([a-f0-9]+)", log)
    assert len(set(hashes)) == 3, log
    return hashes


def native_qemu(profile_name):
    sys.path.insert(0, str(ROOT / "os/tools"))
    from run import PROFILES, build_emulator, deploy, emulator
    profile = PROFILES[profile_name]
    binary = build_emulator(profile)
    package = ROOT / "build/games/jet-contract.arc"
    with emulator(binary, True, profile_name, profile, isolated=True) as (conn, proc):
        deploy(conn, proc, package.read_bytes(), expected_board=profile.env)
        deadline = time.monotonic() + 45
        while time.monotonic() < deadline:
            line = conn.readline().decode(errors="replace").strip()
            if "Jet contract passed" in line:
                print(f"Jet: native contract ran in {profile_name} QEMU")
                return
            if any(word in line for word in ("failed:", "Guru Meditation", "abort()")):
                raise RuntimeError(line)
        raise TimeoutError("Native Jet did not report contract success")


def verify_import(out):
    demo = ROOT / "build/toolchain/sdk/sdk/examples/jet-lab"
    result = Path(out, "crystal.h")
    run(sys.executable, "build/toolchain/sdk/sdk/tools/jet_obj.py", demo / "assets/crystal.obj", result,
        "--materials", demo / "assets/crystal.json", "--namespace", "crystal", "--scale", "24")
    assert result.read_bytes() == (demo / "crystal.h").read_bytes()
    obj = Path(out, "negative.obj")
    obj.write_text("v 0 0 0\nv 0 1 0\nv 1 0 0\nf -3 -2 -1\n")
    run(sys.executable, "build/toolchain/sdk/sdk/tools/jet_obj.py", obj, result)
    assert "faces, 1, materials, 1" in result.read_text()
    obj.write_text("v 0 0 0\nf 0 1 1\n")
    assert "OBJ index zero" in run(sys.executable, "build/toolchain/sdk/sdk/tools/jet_obj.py", obj, result, expected=1)
    print("Jet: deterministic OBJ/PPM import, relative indices and invalid-input check passed")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--native", action="store_true", help="also build signed ESP32 and ESP32-S3 modules")
    parser.add_argument("--qemu", choices=("h1", "kodeck-v05", "esp32"),
                        help="also load and execute the compiled contract in Studio QEMU")
    args = parser.parse_args()
    checks = run("./arclet", "sim", "os/tests/jet-contract", "--display", "color", "--frames", "2")
    assert "Jet contract passed" in checks, checks
    print("Jet: scene, skinning, sorted glass, shadow map, effects and heap contracts passed")
    if args.native or args.qemu:
        for directory in ("os/tests/jet-contract", "build/toolchain/sdk/sdk/examples/jet-track", "build/toolchain/sdk/sdk/examples/jet-lab"):
            print(run("./arclet", "build", directory))
    with tempfile.TemporaryDirectory() as out:
        verify_import(out)
        controls = Path(out, "drive.txt")
        controls.write_text("1 A+RIGHT\n20 -\n50 B\n80 -\n")
        sim = ROOT / "build/sim/jet-track"
        options = ("--display", "color", "--frames", "120", "--snap", "1,20,120", "--out", out)
        internal = run("./arclet", "sim", "build/toolchain/sdk/sdk/examples/jet-track", *options)
        baseline = frames(internal)
        assert "0 external bytes" in internal
        external = run(sim, *options, "--heap-kib", "64", "--psram-kib", "8192")
        assert frames(external) == baseline and re.search(r" [1-9]\d* external bytes", external)
        driven = frames(run(sim, *options, "--input", controls))
        assert driven[1] != baseline[1] and driven[2] != baseline[2]
        assert "needs a color display" in run(sim, "--display", "mono", "--frames", "2")
        low = run(sim, "--display", "color", "--heap-kib", "80", "--frames", "2", expected=1)
        assert "not enough memory" in low, low
        print("Jet: animated, interactive, internal/PSRAM, color-only and low-memory checks passed")
        lab = ROOT / "build/sim/jet-lab"
        normal = frames(run("./arclet", "sim", "build/toolchain/sdk/sdk/examples/jet-lab", *options))
        assert "needs a color display" in run(lab, "--display", "mono", "--frames", "2")
        controls.write_text("4 A\n8 -\n12 B\n16 -\n")
        toggled = frames(run(lab, *options, "--input", controls))
        assert normal[0] == toggled[0] and normal[1:] != toggled[1:]
        print("Jet: Crystal Lab animation and interactive filtering/shadows passed")
    if args.qemu:
        native_qemu(args.qemu)


if __name__ == "__main__":
    main()
