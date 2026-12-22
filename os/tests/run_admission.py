#!/usr/bin/env python3
"""The ABI 1.0 admission rule (os/kernel/loader/fit.h) against the SDK's fixture matrix
(sdk/tests/admission): every package on every console profile must give the code that
the SDK's own rule, the Store and Studio Core give."""
import json
from pathlib import Path
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[2]
SDK = ROOT / "build/toolchain/sdk"
FIXTURES = SDK / "sdk/tests/admission"
CODES = ["fits", "truncated", "format", "abi", "isa", "abi_minor", "os", "interface", "interface_version",
         "panel", "canvas", "input", "hardware"]
ARCH = {"esp32": 1, "esp32s3": 2, "riscv32": 3}
IFACE = {"core": 1, "display": 2, "gfx": 3, "text": 4, "input": 5, "audio": 6, "saves": 7, "memory": 8,
         "resources": 9, "net": 10, "local": 11, "online": 12, "database": 13, "files": 14, "achievements": 15,
         "r3d": 16}
BUTTON = dict(zip(("up", "down", "left", "right", "a", "b", "x", "y", "l1", "r1", "l2", "r2", "start", "select",
                   "l3", "r3"), range(16)))
HW = {"color-display": 0, "mono-display": 1, "psram": 2, "sd": 3, "speaker": 4, "piezo": 5, "wifi": 6, "gamepad": 7,
      "stereo": 8}


def version(text):
    major, minor, patch = map(int, text.split("."))
    return major << 16 | minor << 8 | patch


def console(name, p):
    table = ", ".join(f"{{{IFACE[k]}, {int(v.split('.')[0]) << 8 | int(v.split('.')[1])}}}"
                      for k, v in p["interfaces"].items())
    buttons = sum(1 << BUTTON[b] for b in p["buttons"])
    hardware = sum(1 << HW[h] for h in p["hardware"])
    formats = sum({"index4": 1, "index8": 2}[f] for f in p["formats"])
    return (f'  {{"{name}", {{{table}}}, {ARCH[p["arch"]]}, {version(p["os"]):#x}, {p["abi"][0]}, {p["abi"][1]}, '
            f'{0 if p["panel"] == "mono" else 1}, {p["width"]}, {p["height"]}, {formats}, {buttons:#x}, {p["axes"]}, '
            f'{"true" if p["pointer"] else "false"}, {hardware:#x}}},')


with tempfile.TemporaryDirectory() as directory:
    work = Path(directory)
    subprocess.run([sys.executable, "-I", FIXTURES / "build.py", work / "packages"], check=True)
    consoles = json.loads((FIXTURES / "consoles.json").read_bytes())
    expected = json.loads((FIXTURES / "expected.json").read_bytes())
    (work / "consoles.inc").write_text("\n".join(console(n, p) for n, p in consoles.items()) + "\n")
    exe = work / "admission_test"
    subprocess.run(["c++", "-std=c++17", "-Wall", "-Wextra", "-I", ROOT, "-I", SDK / "engine/include", "-I", work,
                    ROOT / "os/tests/admission_test.cpp", "-o", exe], check=True)
    packages = sorted((work / "packages").glob("*.arc"))
    out = subprocess.run([exe, *packages], check=True, capture_output=True, text=True).stdout.split()
    got, failures = {}, []
    for package, name, code in zip(out[0::3], out[1::3], out[2::3]):
        got[(package, name)] = CODES[int(code)]
    for package, row in expected.items():
        for name, want in row.items():
            have = got.get((package, name))
            if have != want:
                failures.append(f"{package} on {name}: firmware says {have}, the matrix says {want}")
    if failures or len(got) != sum(len(r) for r in expected.values()):
        sys.exit("admission: " + "; ".join(failures or ["the firmware skipped cases"]))
    print(f"admission: the firmware gives the SDK matrix answer in all {len(got)} cases")
