#!/usr/bin/env python3
"""Builds and runs the HID gamepad test (os/kernel/hid.cpp) on the host."""
import os
import subprocess
import sys
import tempfile

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
exe = os.path.join(tempfile.mkdtemp(), "hid_test")
subprocess.run(["c++", "-std=c++17", "-O2", "-Wall", "-I", os.path.join(ROOT, "os"), "-I", ROOT,
                "-I", os.path.join(ROOT, "build/toolchain/sdk/engine/include"), "-I", os.path.join(ROOT, "build", "toolchain", "sdk", "sdk", "include"),
                os.path.join(ROOT, "os/tests/hid_test.cpp"), os.path.join(ROOT, "os/kernel/hid.cpp"), "-o", exe],
               check=True)
sys.exit(subprocess.run([exe]).returncode)
