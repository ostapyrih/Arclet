#!/usr/bin/env python3
"""Builds rockrain.jar against Arclet's MIDP library: build.py <library classes dir> <out.jar>"""
import os, subprocess, sys, tempfile, zipfile

HERE = os.path.dirname(os.path.abspath(__file__))
lib, out = sys.argv[1], sys.argv[2]
with tempfile.TemporaryDirectory() as tmp:
    src = [os.path.join(r, f) for r, _, fs in os.walk(os.path.join(HERE, "src")) for f in fs if f.endswith(".java")]
    subprocess.run(["javac", "-Xlint:-options", "-nowarn", "-source", "8", "-target", "8", "-bootclasspath", lib,
                    "-d", tmp] + src, check=True)
    with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED) as z:
        z.write(os.path.join(HERE, "MANIFEST.MF"), "META-INF/MANIFEST.MF")
        for r, _, fs in os.walk(tmp):
            for f in fs:
                p = os.path.join(r, f)
                z.write(p, os.path.relpath(p, tmp))
        for f in os.listdir(os.path.join(HERE, "res")):
            z.write(os.path.join(HERE, "res", f), f)
