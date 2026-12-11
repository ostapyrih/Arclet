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
VM = os.path.abspath(os.path.join(HERE, ".."))
tmp = tempfile.mkdtemp()

if not shutil.which("javac"):
    print("skip: no javac")
    sys.exit(0)

classes = os.path.join(tmp, "classes")
src = os.path.join(HERE, "java")
sources = [os.path.join(src, "demo", f) for f in os.listdir(os.path.join(src, "demo")) if f.endswith(".java")]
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

FLAGS = ["c++", "-std=c++17", "-O1", "-g", "-Wall", "-Wextra", "-ffp-contract=off", "-fsanitize=address,undefined",
         "-I", VM]
exe = os.path.join(tmp, "j2me_test")
cpp = [os.path.join(VM, "vm", f) for f in ("inflate.cpp", "zip.cpp", "classfile.cpp")]
subprocess.run(FLAGS + [os.path.join(HERE, "j2me_test.cpp")] + cpp + ["-o", exe], check=True)
failed = subprocess.run([exe, deflated, stored, vec]).returncode != 0

# The VM: our class library, programs built against it, output compared with real Java.
lib_src = os.path.join(VM, "lib")
lib = os.path.join(tmp, "lib")
lib_files = [os.path.join(r, f) for r, _, fs in os.walk(lib_src) for f in fs if f.endswith(".java")]
subprocess.run(["javac", "-Xlint:-options", "-nowarn", "-source", "8", "-target", "8", "-bootclasspath", lib_src,
                "-sourcepath", lib_src, "-d", lib] + lib_files, check=True)
progs_src = os.path.join(HERE, "java", "vmtest")
progs = [os.path.join(progs_src, f) for f in sorted(os.listdir(progs_src)) if f.endswith(".java")]
ours, jdk = os.path.join(tmp, "ours"), os.path.join(tmp, "jdk")
subprocess.run(["javac", "-Xlint:-options", "-nowarn", "-source", "8", "-target", "8", "-bootclasspath", lib, "-d", ours] + progs,
               check=True)
subprocess.run(["javac", "--release", "8", "-nowarn", "-d", jdk] + progs, check=True)
runner = os.path.join(tmp, "j2me_run")
vm_cpp = [os.path.join(VM, "vm", f) for f in ("classfile.cpp", "link.cpp", "vm.cpp", "natives.cpp")]
subprocess.run(FLAGS + [os.path.join(HERE, "j2me_run.cpp")] + vm_cpp + ["-o", runner], check=True)
for f in progs:
    name = "vmtest." + os.path.basename(f)[:-5]
    heap = ["64"] if name == "vmtest.Gc" else []  # small heap: must collect to finish
    want = subprocess.run(["java", "-cp", jdk, name], capture_output=True, text=True, timeout=120)
    try:
        got = subprocess.run([runner, lib, ours, name] + heap, capture_output=True, text=True, timeout=120)
    except subprocess.TimeoutExpired:
        print("FAIL %s: timed out" % name)
        failed = True
        continue
    if got.returncode != 0 or got.stdout != want.stdout:
        failed = True
        print("FAIL %s (exit %d)" % (name, got.returncode))
        print(got.stderr[-2000:])
        a, b = want.stdout.splitlines(), got.stdout.splitlines()
        for i in range(max(len(a), len(b))):
            x = a[i] if i < len(a) else "<none>"
            y = b[i] if i < len(b) else "<none>"
            if x != y:
                print("  line %d\n    java: %s\n    ours: %s" % (i + 1, x, y))
                break
    else:
        print("ok   %s (%d lines)" % (name, len(want.stdout.splitlines())))
print("j2me: FAILED" if failed else "j2me: all ok")
sys.exit(1 if failed else 0)
