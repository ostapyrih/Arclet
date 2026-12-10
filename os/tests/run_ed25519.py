#!/usr/bin/env python3
"""Cross-check: signatures from sdk/tools/ed25519.py must verify in the firmware's C code."""
import os
import hashlib
import subprocess
import sys
import tempfile

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
sys.path.insert(0, os.path.join(ROOT, "sdk", "tools"))
import ed25519  # noqa: E402

exe = os.path.join(tempfile.mkdtemp(), "ed25519_test")
subprocess.run(["c++", "-std=c++17", "-O2", "-Wno-deprecated-declarations", "-I", os.path.join(ROOT, "os", "core"),
                os.path.join(ROOT, "os/tests/ed25519_test.cpp"), os.path.join(ROOT, "os/core/loader/ed25519_verify.cpp"),
                os.path.join(ROOT, "os/core/loader/sha512.cpp"), "-o", exe], check=True)
# Reference SHA-512 of the same messages the C test builds (lengths 0, 37, ... < 700).
m = bytes((i * 131 + 7) & 0xFF for i in range(700))
args = ["".join(hashlib.sha512(m[:n]).hexdigest() for n in range(0, 700, 37))]
seed = bytes.fromhex("9d61b19deffd5a60ba844af492ec2cc44449c5697b326919703bac031cae7f60")
args += [ed25519.public_key(seed).hex(), "", ed25519.sign(seed, b"").hex(), "1"]
for n in range(12):
    s, m = os.urandom(32), os.urandom(n * 37 + 1)
    pk, sg = ed25519.public_key(s), ed25519.sign(s, m)
    bad = bytearray(sg)
    bad[n % 64] ^= 1
    args += [pk.hex(), m.hex(), sg.hex(), "1", pk.hex(), m.hex(), bytes(bad).hex(), "0", pk.hex(), (m + b"!").hex(), sg.hex(), "0"]
sys.exit(subprocess.run([exe] + args).returncode)
