#!/usr/bin/env python3
"""Builds and runs the J2ME host test (apps/j2me/vm): javac + jar make the inputs."""
import os
import random
import shutil
import subprocess
import sys
import tempfile
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
VM = os.path.join(HERE, "..")
tmp = tempfile.mkdtemp()

if not shutil.which("javac"):
    print("skip: no javac")
    sys.exit(0)

classes = os.path.join(tmp, "classes")
src = os.path.join(HERE, "java")
sources = [os.path.join(r, f) for r, _, fs in os.walk(src) for f in fs if f.endswith(".java")]
subprocess.run(["javac", "--release", "8", "-nowarn", "-d", classes] + sources, check=True)
deflated, stored = os.path.join(tmp, "deflated.jar"), os.path.join(tmp, "stored.jar")
subprocess.run(["jar", "cf", deflated, "-C", classes, "."], check=True)
subprocess.run(["jar", "cf0", stored, "-C", classes, "."], check=True)

vec = os.path.join(tmp, "vectors")
os.makedirs(vec)
rng = random.Random(7)
text = open(os.path.join(src, "demo", "Hello.java"), "rb").read() * 20
samples = {
    "empty": (b"", 6), "short": (b"Arclet", 9), "text": (text, 9),
    "random": (bytes(rng.getrandbits(8) for _ in range(70000)), 6),
    "repeat": (b"ab" * 40000 + b"x", 1), "stored": (bytes(rng.getrandbits(8) for _ in range(1000)), 0),
}
for name, (raw, level) in samples.items():
    c = zlib.compressobj(level, zlib.DEFLATED, -15)
    open(os.path.join(vec, name + ".deflate"), "wb").write(c.compress(raw) + c.flush())
    open(os.path.join(vec, name + ".raw"), "wb").write(raw)

exe = os.path.join(tmp, "j2me_test")
cpp = [os.path.join(VM, "vm", f) for f in ("inflate.cpp", "zip.cpp", "classfile.cpp")]
subprocess.run(["c++", "-std=c++17", "-O2", "-Wall", "-Wextra", "-fsanitize=address,undefined", "-I", VM,
                os.path.join(HERE, "j2me_test.cpp")] + cpp + ["-o", exe], check=True)
sys.exit(subprocess.run([exe, deflated, stored, vec]).returncode)
