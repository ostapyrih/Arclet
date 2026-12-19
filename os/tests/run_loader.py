#!/usr/bin/env python3
"""Loader test on the host: .arc files signed in Python (root key, publisher + certificate,
forged and broken variants) must be accepted or refused by the firmware's C++ loader."""
import hashlib
import json
import os
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
sys.path.insert(0, os.path.join(ROOT, "os", "tools"))
import arcpack  # noqa: E402
import ed25519  # noqa: E402

# loader::Error values
OK, BAD_HEADER, BAD_ABI, UNSIGNED, BAD_SIG, UNTRUSTED, BAD_CERT, WRONG_ARCH, NEEDS_SYSTEM = 0, 1, 2, 7, 8, 9, 10, 12, 15

tmp = tempfile.mkdtemp()
root, dev, other, pub, pub2 = (os.urandom(32) for _ in range(5))
fixture = Path(ROOT) / "os/tests/fixtures/native-abi-0.1"
fixture_arc = fixture / "abi-frozen.arc"
assert hashlib.sha256(fixture_arc.read_bytes()).hexdigest() == ("c1ada3ccd50b0c5702eca8f59b28c61a6db84e05b4fc694673a82eb88d56d668")
fixture_pub = bytes.fromhex((fixture / "signer.pub").read_text())
pk = {k: ed25519.public_key(s) for k, s in (("root", root), ("dev", dev), ("other", other), ("pub", pub), ("pub2", pub2))}

# Trusted keys for this test build: "project" (release) and "dev" (developer builds only).
with open(os.path.join(tmp, "arc_keys.h"), "w") as f:
    f.write("#pragma once\n#include <stdint.h>\nstruct TrustedKey { const char *name; bool dev_only; uint8_t pub[32]; };\n"
            "static const TrustedKey kTrustedKeys[] = {\n")
    for name, key, dev_only in (("project", pk["root"], "false"), ("dev", pk["dev"], "true"), ("abi fixture", fixture_pub, "false")):
        f.write(f'  {{"{name}", {dev_only}, {{{", ".join(hex(b) for b in key)}}}}},\n')
    f.write("};\nstatic const int kTrustedKeyCount = 3;\n")

major, minor = arcpack.read_abi()


def module(arch=1, ram=0, abi=(major, minor), manifest=None):
    manifest = manifest or arcpack.pack_manifest("test", None, ram)
    hsize = struct.calcsize(arcpack.HEADER_FMT)
    seg_off = hsize + len(manifest)
    body_off = seg_off + struct.calcsize(arcpack.SEGMENT_FMT)
    text = struct.pack("<II", 0x12345678, 0x9abcdef0)
    seg = struct.pack(arcpack.SEGMENT_FMT, arch, *abi, body_off, len(text), 0, 0, 0, 0)
    head = struct.pack(arcpack.HEADER_FMT, arcpack.ARC_MAGIC, arcpack.ARC_FORMAT, hsize, hsize, len(manifest), seg_off, 1, 0)
    return head + manifest + seg + text


def cert(signer_seed, publisher_pub, name=b"Studio X"):
    body = struct.pack("<II", arcpack.ARC_CERT_MAGIC, struct.unpack_from("<I", ed25519.public_key(signer_seed))[0])
    body += publisher_pub + name.ljust(24, b"\0")
    return body + ed25519.sign(signer_seed, body)


def sign(blob, seed):
    key_id = struct.unpack_from("<I", ed25519.public_key(seed))[0]
    return blob + struct.pack("<II", arcpack.ARC_SIG_MAGIC, key_id) + ed25519.sign(seed, blob)


cases = []


def case(name, blob, expect, system=""):
    path = os.path.join(tmp, name + ".arc")
    open(path, "wb").write(blob)
    cases.extend([path, str(expect) + system])  # system: "s" may run as a system app, "n" may not


case("root_signed", sign(module(), root), OK, "s")
case("older_abi", sign(module(abi=(major, minor - 1)), root), BAD_ABI)
case("newer_abi", sign(module(abi=(major, minor + 1)), root), BAD_ABI)
case("different_abi_family", sign(module(abi=(major + 1, minor)), root), BAD_ABI)


def acmp(blob, minimum, sdk=(0, 1, 10)):
    """The SDK's compatibility record (sdk/docs/compatibility-wire.md) after the last segment."""
    head = b"ACMP" + struct.pack("<HH3H3H3HH", 1, 60, *sdk, *minimum, *minimum, 0)
    return blob + head + hashlib.sha256(blob + head).digest()


# The test loader is built as Arclet OS 0.1.41 (see build_loader).
case("acmp_older_os", sign(acmp(module(), (0, 1, 36)), root), OK, "s")
case("acmp_same_os", sign(acmp(module(), (0, 1, 41)), root), OK, "s")
case("acmp_newer_os", sign(acmp(module(), (0, 1, 42)), root), NEEDS_SYSTEM)
case("acmp_newer_os_publisher", sign(acmp(module(), (0, 2, 0)) + cert(root, pk["pub"]), pub), NEEDS_SYSTEM)
case("acmp_wrong_abi_first", sign(acmp(module(abi=(major, minor + 1)), (0, 1, 42)), root), BAD_ABI)
case("acmp_other_chip_first", sign(acmp(module(arch=2), (0, 1, 42)), root), WRONG_ARCH)
resource = b"map!" + bytes(128 * 1024 - 4) + b"end"
ram_start = (16 + len(resource) + 15) & ~15
body = bytearray(module())
segment = len(body) - 8 - struct.calcsize(arcpack.SEGMENT_FMT)
body[segment + 3] = 1
struct.pack_into("<II", body, segment + 16, ram_start + 4, 4)  # data, bss
struct.pack_into("<I", body, segment + 28, 1)
struct.pack_into("<I", body, len(body) - 4, ram_start)        # text points at first RAM data word
body += struct.pack("<4sIII", b"XIP2", ram_start, len(resource), ram_start)
body += resource.ljust(ram_start - 16, b"\0") + struct.pack("<II", 0xAABBCCDD, (1 << 30) | 4)
signed_resource = sign(body, root)
case("package_resource", signed_resource, OK, "s")
changed = bytearray(signed_resource)
changed[segment + 32 + 8 + 16] ^= 1
case("package_resource_tampered", changed, BAD_SIG)
struct.pack_into("<I", body, segment + 32 + 8 + 8, ram_start)
case("package_resource_invalid_length", sign(body, root), BAD_HEADER)
# A signed package is still loadable when its declared working heap exceeds
# one contiguous DRAM span; actual admission is decided by the runner.
case("large_session_heap", sign(module(ram=1024 * 1024), root), OK, "s")
large = sign(module() + bytes(2 * 1024 * 1024 + 1), root)
case("streamed_signed", large, OK, "s")
damaged = bytearray(large)
damaged[-73] ^= 1  # last signed byte, just before the signature trailer
case("streamed_damaged_tail", damaged, BAD_SIG)
case("publisher_with_cert", sign(module() + cert(root, pk["pub"]), pub), OK, "n")
case("store_key_with_cert", sign(module() + cert(root, pk["pub"], b"store"), pub), OK, "s")
case("system_key_with_cert", sign(module() + cert(root, pk["pub"], b"system"), pub), OK, "s")
case("unsigned", module(), UNSIGNED)
# Public-key pin and signed variants for the isolated private-test path.
# This deterministic seed is ONLY for test fixtures, never firmware configuration.
test_seed = bytes([0x26]) * 32
test_pub = ed25519.public_key(test_seed)
case("test_signer_not_a_root", sign(module(), test_seed), UNTRUSTED)
issued = 1797415200
expires = issued + 28 * 86400

def test_permit(end=expires, game=b"test", seed=test_seed, data=module(), magic=b"AT28"):
    wire = struct.pack("<4sQQ64s32s", magic, issued, end, hashlib.sha512(data).digest(), game)
    return (wire + ed25519.sign(seed, wire)).hex()

testers_database = bytearray(module())
struct.pack_into("<II", testers_database, struct.calcsize(arcpack.HEADER_FMT) + 24, 512, 512 | 256 | 2)
case("testers_database", bytes(testers_database), UNSIGNED)
testers_newer_os = acmp(bytes(testers_database), (0, 1, 42))
case("testers_newer_os", testers_newer_os, UNSIGNED)
case("service_lane_store", sign(bytes(testers_database) + cert(root, pk["pub"], b"store"), pub), OK, "s")
case("service_lane_usb", sign(bytes(testers_database), dev), UNTRUSTED)

with open(os.path.join(tmp, "test_permits.h"), "w") as f:
    f.write("static constexpr uint8_t usbFixtureKey[32] = {" +
            ", ".join(str(byte) for byte in ed25519.public_key(dev)) + "};\n")
    for label, permit in (
        ("validPermit", test_permit()), ("databasePermit", test_permit(data=bytes(testers_database))),
        ("newerOSPermit", test_permit(data=testers_newer_os)), ("overlong", test_permit(expires+1)),
        ("emptyRange", test_permit(issued)), ("reverseRange", test_permit(issued-1)),
        ("storeSigner", test_permit(seed=root)), ("otherGame", test_permit(game=b"other")),
        ("wrongPadding", test_permit(game=b"test\0x")), ("wrongData", test_permit(data=b"other")),
        ("wrongMagic", test_permit(magic=b"ARSG")),
    ):
        f.write(f'static constexpr const char *{label} = "{permit}";\n')
# System apps: permissions and the oldest OS are part of the signed manifest.
meta = Path(tmp) / "game.json"


def app(permissions=("store", "wifi"), min_system="0.1.41", block=None):
    meta.write_text(json.dumps({"kind": "system", "permissions": permissions, "min_system": min_system}))
    manifest = arcpack.pack_manifest("app", meta, 0)
    size = struct.calcsize(arcpack.SYSTEM_FMT)
    return module(manifest=manifest if block is None else manifest[:-size] + block(manifest[-size:]))


case("app_permissions", sign(app(), root), OK, "p5")
case("unsigned_system_usb", app(), UNSIGNED)
case("local_signed_system_usb", sign(app(), dev), UNTRUSTED)
local_tamper = bytearray(sign(module(), dev))
local_tamper[40] ^= 2
case("local_signed_tampered", local_tamper, UNTRUSTED)
case("app_without_permissions", sign(app(permissions=[]), root), OK, "p0")
case("app_before_permissions", sign(app(block=lambda b: b""), root), OK, "p15")
case("app_for_newer_os", sign(app(min_system="0.1.42"), root), NEEDS_SYSTEM)
case("app_for_next_major", sign(app(min_system="1.0.0"), root), NEEDS_SYSTEM)
case("app_unknown_permission", sign(app(block=lambda b: b[:8] + struct.pack("<I", 1 << 20) + b[12:]), root), NEEDS_SYSTEM)
case("app_longer_block", sign(app(block=lambda b: b[:4] + struct.pack("<H", 20) + b[6:] + bytes(4)), root), OK, "p5")
case("app_short_block", sign(app(block=lambda b: b[:12]), root), BAD_HEADER)
case("app_block_without_magic", sign(app(block=lambda b: bytes(4) + b[4:]), root), BAD_HEADER)
changed = bytearray(sign(app(), root))
changed[changed.index(struct.pack("<I", arcpack.ARC_SYSTEM_MANIFEST_MAGIC)) + 8] ^= 2
case("app_permissions_changed", changed, BAD_SIG)
for bad in ({"permissions": ["root"]}, {"permissions": ["wifi", "wifi"]}, {"permissions": None}, {"min_system": "1"},
            {"min_system": "0.1.256"}):
    meta.write_text(json.dumps({"kind": "system", "permissions": [], "min_system": "0.1.41", **bad}))
    try:
        arcpack.pack_manifest("app", meta, 0)
    except SystemExit:
        continue
    raise AssertionError(f"packed {bad}")
flipped = bytearray(sign(module(), root))
flipped[40] ^= 1
case("bit_flipped", bytes(flipped), BAD_SIG)
case("cert_from_unknown_root", sign(module() + cert(other, pk["pub"]), pub), UNTRUSTED)
forged = bytearray(cert(root, pk["pub"]))
forged[40:48] = b"Mallory\0"
case("cert_name_changed", sign(module() + bytes(forged), pub), BAD_CERT)
case("cert_for_other_publisher", sign(module() + cert(root, pk["pub2"]), pub), UNTRUSTED)
case("unknown_key", sign(module(), other), UNTRUSTED)
case("dev_key_in_release", sign(module(), dev), UNTRUSTED)
case("other_chip_only", sign(module(arch=3), root), WRONG_ARCH)

exe = os.path.join(tmp, "loader_test")
L = os.path.join(ROOT, "os", "kernel", "loader")
include = Path(ROOT) / "build/toolchain/sdk/engine/include"


def build_loader(output, api_include, signer=True, layout=True):
    flags = [f'-DARCLET_TEST_SIGNER_HEX="{test_pub.hex()}"'] if signer else []
    if layout:  # the checked-in layout describes the pinned SDK only
        flags += ["-include", "engine/native_abi_layout.h"]
    subprocess.run(["c++", "-std=c++17", "-O1", "-DARCLET_DEV_MODE=0", '-DARCLET_VERSION="0.1.41"', *flags, "-I", tmp, "-I", os.path.join(ROOT, "os"),
                    "-I", str(api_include), "-I", ROOT,
                    os.path.join(ROOT, "os", "tests", "loader_test.cpp"), os.path.join(L, "loader.cpp"),
                    os.path.join(L, "ed25519_verify.cpp"), os.path.join(L, "sha512.cpp"), "-o", output], check=True)


def check_fixture(loader):
    # A correctly signed game built for ABI 0.1 is refused: until 1.0 games are
    # rebuilt for each ABI minor instead of being kept compatible.
    for arch in ("esp32", "esp32s3"):
        print(f"Signed ABI 0.1 package on {arch} is refused", flush=True)
        subprocess.run([loader, str(fixture_arc), str(BAD_ABI)],
                       env=dict(os.environ, ARCLET_LOADER_TEST_ARCH=arch), check=True)


build_loader(exe, include)
subprocess.run([exe] + cases, check=True)
check_fixture(exe)
# A firmware without a configured test signer refuses private tests.
unconfigured_exe = os.path.join(tmp, "unconfigured_loader_test")
build_loader(unconfigured_exe, include, signer=False)
subprocess.run([unconfigured_exe, os.path.join(tmp, "unsigned.arc"), str(UNSIGNED)], check=True)

# In this test only, model a future SDK minor whose sole change is an appended
# slot. A module built for the current minor does not run there either.
future_include = Path(tmp) / "future-sdk"
shutil.copytree(include, future_include)
header = future_include / "arclet/system_api.h"
old = header.read_text()
new = old.replace(f"#define ARCLET_ABI_MINOR {minor}", f"#define ARCLET_ABI_MINOR {minor + 1}")
new = new.replace("} SystemApi;", "  void (*test_only_future_append)(void);\n} SystemApi;")
assert new != old and f"#define ARCLET_ABI_MINOR {minor + 1}" in new
header.write_text(new)
future_exe = os.path.join(tmp, "future_loader_test")
build_loader(future_exe, future_include, signer=False, layout=False)
current_minor = os.path.join(tmp, "current_minor.arc")
shutil.copyfile(os.path.join(tmp, "root_signed.arc"), current_minor)
subprocess.run([future_exe, current_minor, str(BAD_ABI)], check=True)
check_fixture(future_exe)
