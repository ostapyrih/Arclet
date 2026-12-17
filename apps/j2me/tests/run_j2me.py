#!/usr/bin/env python3
"""Builds and runs the J2ME host test (apps/j2me/vm): javac + jar make the inputs."""
import os
import random
import re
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
root = os.path.join(VM, "..", "..")
vm_flags = FLAGS + ["-I", root, "-I", os.path.join(root, "os"), "-I", os.path.join(root, "build/toolchain/sdk/engine/include")]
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
vm_cpp = [os.path.join(VM, folder, f) for folder, files in (
    ("vm", ("classfile.cpp", "zip.cpp", "inflate.cpp", "link.cpp", "vm.cpp", "natives.cpp")),
    ("midp", ("natives.cpp", "png.cpp")),
) for f in files]
subprocess.run(vm_flags + [os.path.join(HERE, "j2me_run.cpp")] + vm_cpp + ["-o", runner], check=True)
for f in progs:
    name = "vmtest." + os.path.basename(f)[:-5]
    want = subprocess.run(["java", "-Duser.timezone=UTC", "-cp", jdk, name], capture_output=True, text=True, timeout=120)
    # Gc: a small heap that must be collected, whole and in three pieces (split RAM)
    for heap in ([["64"], ["64", "3"]] if name == "vmtest.Gc" else [[]]):
        try:
            got = subprocess.run([runner, lib, ours, name] + heap, capture_output=True, text=True, timeout=120)
        except subprocess.TimeoutExpired:
            got = subprocess.CompletedProcess([], 1, "", "timed out")
        if got.returncode != 0 or got.stdout != want.stdout:
            break
    if want.returncode != 0 or got.returncode != 0 or got.stdout != want.stdout:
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
# MIDP: the sample game runs headless on our VM, from a jar, with a scripted key press.
midp = os.path.join(tmp, "j2me_midp")
subprocess.run(vm_flags + ["-I", os.path.join(root, "os"), os.path.join(root, "os", "kernel", "loader", "sha512.cpp"),
                           os.path.join(HERE, "j2me_midp.cpp"), os.path.join(VM, "tools", "convert.cpp"),
                           os.path.join(root, "engine", "font_data.cpp")] + vm_cpp + ["-o", midp], check=True)
jar = os.path.join(tmp, "rockrain.jar")
subprocess.run([sys.executable, os.path.join(VM, "samples", "rockrain", "build.py"), lib, jar], check=True)
got = subprocess.run([midp, lib, jar, "--ms", "2500", "--keys", "600:+A,700:-A,900:+L,1400:-L",
                      "--shot", os.path.join(tmp, "rockrain.png")], capture_output=True, text=True, timeout=120)
frames = re.search(r"(\d+) frames", got.stderr)
if got.returncode != 0 or not frames or int(frames.group(1)) < 20 or got.stdout:
    failed = True
    print("FAIL midp rockrain (exit %d)\n%s%s" % (got.returncode, got.stdout, got.stderr[-2000:]))
else:
    print("ok   midp rockrain (%s frames)" % frames.group(1))

serial = os.path.join(tmp, "serial")
serial_jar = serial + ".jar"
with open(serial + ".mf", "w") as f:
    f.write("MIDlet-1: Serial Repaint, , serial.SerialRepaint\n")
subprocess.run(["javac", "-Xlint:-options", "-source", "8", "-target", "8", "-bootclasspath", lib,
                "-d", serial, os.path.join(src, "serial", "SerialRepaint.java")], check=True)
subprocess.run(["jar", "cfm", serial_jar, serial + ".mf", "-C", serial, "."], check=True)
try:
    got = subprocess.run([midp, lib, serial_jar, "--ms", "750", "--keys", "250:+A,350:-A"],
                         capture_output=True, text=True, timeout=5)
except subprocess.TimeoutExpired:
    got = subprocess.CompletedProcess([], 1, "", "timed out")
frames = re.search(r"(\d+) frames", got.stderr)
if got.returncode or not frames or int(frames.group(1)) < 2 or got.stdout.strip() != "key delivered":
    failed = True
    print("FAIL MIDP callSerially, paint and input\n" + got.stdout + got.stderr)
else:
    print("ok   MIDP callSerially, paint, input and exit")

# Check that profiling works for an ordinary linked game, including its
# terminal partial interval, and that reported heap figures are byte counts.
profiled = subprocess.run([midp, lib, jar, "--ms", "1250", "--profile"], capture_output=True, text=True, timeout=30)
samples = re.findall(r"\[profile\] java used=(\d+) free=(\d+) largest=(\d+) capacity=(\d+)", profiled.stderr)
if (profiled.returncode or len(samples) < 2 or
        not all(int(u) + int(f) == int(c) and int(l) <= int(f) for u, f, l, c in samples) or
        "[profile] method=" not in profiled.stderr or "[profile] java_type=byte[]" not in profiled.stderr or
        "[profile]" in got.stderr):
    failed = True
    print("FAIL MIDP profiler\n" + profiled.stderr[-2000:])
else:
    print("ok   MIDP live and final profiler samples")

# A new VM must see the records, next ID and updates written by the first VM.
rms_classes = os.path.join(tmp, "rms")
rms_jar = os.path.join(tmp, "rms.jar")
rms_save = os.path.join(tmp, "rms.save")
rms_manifest = os.path.join(tmp, "rms.mf")
with open(rms_manifest, "w") as f:
    f.write("MIDlet-1: RMS Test, , rms.RmsTest\n")
subprocess.run(["javac", "-Xlint:-options", "-source", "8", "-target", "8", "-bootclasspath", lib,
                "-d", rms_classes, os.path.join(src, "rms", "RmsTest.java")], check=True)
subprocess.run(["jar", "cfm", rms_jar, rms_manifest, "-C", rms_classes, "."], check=True)
for action in ("wrote", "read"):
    got = subprocess.run([midp, lib, rms_jar, "--save", rms_save], capture_output=True, text=True, timeout=30)
    if got.returncode != 0 or got.stdout.strip() != "RMS %s records" % action:
        failed = True
        print("FAIL RMS %s (exit %d)\n%s%s" % (action, got.returncode, got.stdout, got.stderr[-2000:]))
    else:
        print("ok   RMS %s records" % action)
probe = os.path.join(tmp, "probe")
probe_jar = probe + ".jar"
with open(probe + ".mf", "w") as f:
    f.write("MIDlet-1: Memory Probe, , memory.MemoryProbe\n")
subprocess.run(["javac", "-Xlint:-options", "-source", "8", "-target", "8", "-bootclasspath", lib,
                "-d", probe, os.path.join(src, "memory", "MemoryProbe.java")], check=True)
subprocess.run(["jar", "cfm", probe_jar, probe + ".mf", "-C", probe, "."], check=True)
for kb, status in [(96, 253), (1024, 0)]:  # POSIX exit byte for ARC_JAVA_NO_MEMORY (-3)
    got = subprocess.run([midp, lib, probe_jar, "--heap", str(kb)], capture_output=True, text=True, timeout=30)
    if got.returncode != status or "caught OOM" not in got.stdout or ("512 KiB OK" in got.stdout) != (status == 0):
        failed = True
        print("FAIL %d KiB memory probe: %d\n%s%s" % (kb, got.returncode, got.stdout, got.stderr))
    else:
        print("ok   %d KiB memory probe" % kb)
images = os.path.join(tmp, "images")
images_jar = images + ".jar"
with open(images + ".mf", "w") as f:
    f.write("MIDlet-Name: Packed Images\nMIDlet-Vendor: Arclet\nMIDlet-Version: 1.0\n"
            "MIDlet-1: Packed Images, , images.PackedImages\n")
subprocess.run(["javac", "-Xlint:-options", "-source", "8", "-target", "8", "-bootclasspath", lib,
                "-d", images, os.path.join(src, "images", "PackedImages.java")], check=True)
subprocess.run(["jar", "cfm", images_jar, images + ".mf", "-C", images, "."], check=True)
got = subprocess.run([midp, lib, images_jar], capture_output=True, text=True, timeout=30)
if got.returncode != 0 or got.stdout.strip() != "packed images OK":
    failed = True
    print("FAIL packed images (exit %d)\n%s%s" % (got.returncode, got.stdout, got.stderr[-2000:]))
else:
    print("ok   packed images")

print("j2me: FAILED" if failed else "j2me: all ok")
sys.exit(1 if failed else 0)
