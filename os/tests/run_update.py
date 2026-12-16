#!/usr/bin/env python3
"""Firmware manifest test on the host: releases made by arcrelease.py (and broken or
forged ones) must be accepted or refused by the console's C++ code."""
import json
import os
import subprocess
import sys
import tempfile

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
sys.path.insert(0, os.path.join(ROOT, "os", "tools"))
import arcrelease  # noqa: E402
import ed25519  # noqa: E402

# update::Check values
OK, UNSIGNED, UNTRUSTED, BAD_SIG, BAD_MANIFEST, NO_IMAGE, WRONG_PARTS, NOT_NEWER = range(8)

tmp = tempfile.mkdtemp()
seeds = {name: os.urandom(32) for name in ("project", "dev", "other", "ci")}
for name, seed in seeds.items():
    with open(os.path.join(tmp, name + ".key"), "w") as f:
        f.write(seed.hex() + "\n")
with open(os.path.join(tmp, "arc_keys.h"), "w") as f:
    f.write("#pragma once\n#include <stdint.h>\nstruct TrustedKey { const char *name; bool dev_only; uint8_t pub[32]; };\n"
            "static const TrustedKey kTrustedKeys[] = {\n")
    for name, dev_only in (("project", "false"), ("dev", "true")):
        key = ed25519.public_key(seeds[name])
        f.write(f'  {{"{name}", {dev_only}, {{{", ".join(hex(b) for b in key)}}}}},\n')
    f.write("};\nstatic const int kTrustedKeyCount = 2;\n")

image = os.path.join(tmp, "fw.bin")
open(image, "wb").write(os.urandom(70000))
cases = []


def release(name, key="project", version="0.2.0", parts="arclet_4mb", tamper=None, base_url="", cert=None):
    out = os.path.join(tmp, name)
    arcrelease.make(out, os.path.join(tmp, key + ".key"), version, "2026-12-12", {"en": "Fixes", "uk": "Виправлення"},
                    {"breadboard-mono": (image, parts)}, base_url, cert)
    if tamper:
        p = os.path.join(out, "firmware.json")
        data = tamper(open(p, "rb").read())
        open(p, "wb").write(data)
    return out


def case(name, rel, expect, board="breadboard-mono", parts="arclet_4mb", current="0.1.0", img="-"):
    cases.extend([name, os.path.join(rel, "firmware.json"), os.path.join(rel, "firmware.json.sig"), board, parts,
                  current, str(expect), img])


good = release("good")
case("newer_release", good, OK, img=os.path.join(good, "firmware-breadboard-mono.bin"))
case("same_version", good, NOT_NEWER, current="0.2.0")
case("older_release", good, NOT_NEWER, current="0.3.0")
case("other_board", good, NO_IMAGE, board="h1-s3-r1")
case("other_layout", good, WRONG_PARTS, parts="arclet_16mb")
case("dev_key_in_release", release("dev", key="dev"), UNTRUSTED)


def ci_cert(root, name):
    import arckeys
    pub = os.path.join(tmp, "ci.pub")
    open(pub, "w").write(ed25519.public_key(seeds["ci"]).hex() + "\n")
    out = os.path.join(tmp, f"ci-{name}-by-{root}.cert")
    arckeys.cert(os.path.join(tmp, root + ".key"), pub, name, out)
    return out


case("ci_key_with_system_cert", release("ci", key="ci", cert=ci_cert("project", "system")), OK)
case("ci_key_with_store_cert", release("cistore", key="ci", cert=ci_cert("project", "store")), UNTRUSTED)
case("ci_key_cert_by_unknown_root", release("cirogue", key="ci", cert=ci_cert("other", "system")), UNTRUSTED)
case("ci_key_without_cert", release("cinocert", key="ci"), UNTRUSTED)
case("unknown_key", release("other", key="other"), UNTRUSTED)
case("version_edited", release("edited", tamper=lambda b: b.replace(b'"0.2.0"', b'"9.9.9"')), BAD_SIG)
nosig = release("nosig")
os.remove(os.path.join(nosig, "firmware.json.sig"))
case("no_signature", nosig, UNSIGNED)


def resign(rel, mutate):
    p = os.path.join(rel, "firmware.json")
    data = mutate(open(p, "rb").read())
    open(p, "wb").write(data)
    open(p + ".sig", "wb").write(arcrelease.sign(data, os.path.join(tmp, "project.key")))
    return rel


case("not_json", resign(release("notjson"), lambda b: b[:-5]), BAD_MANIFEST)
case("bad_hash", resign(release("badhash"), lambda b: b.replace(b'"sha512": "', b'"sha512": "zz')), BAD_MANIFEST)
case("unknown_format", resign(release("fmt"), lambda b: b.replace(b'"format": 0', b'"format": 1')), BAD_MANIFEST)

boot = os.path.join(tmp, "ota_boot_test")
subprocess.run(["c++", "-std=c++17", "-O1", "-I", os.path.join(ROOT, "os"),
                os.path.join(ROOT, "os", "tests", "ota_boot_test.cpp"),
                os.path.join(ROOT, "os", "kernel", "update", "boot.cpp"), "-o", boot], check=True)
subprocess.run([boot], check=True)

exe = os.path.join(tmp, "update_test")
K = os.path.join(ROOT, "os", "kernel")
subprocess.run(["c++", "-std=c++17", "-O1", "-DARCLET_DEV_MODE=0", "-I", tmp, "-I", os.path.join(ROOT, "os"),
                "-I", os.path.join(ROOT, "build/toolchain/sdk/engine/include"), "-I", ROOT,
                os.path.join(ROOT, "os", "tests", "update_test.cpp"), os.path.join(K, "json.cpp"),
                os.path.join(K, "update", "manifest.cpp"), os.path.join(K, "loader", "loader.cpp"),
                os.path.join(K, "loader", "ed25519_verify.cpp"), os.path.join(K, "loader", "sha512.cpp"), "-o", exe],
               check=True)
sys.exit(subprocess.run([exe] + cases).returncode)
