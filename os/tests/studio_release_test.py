#!/usr/bin/env python3
"""Exercise the actual Studio release packager with throwaway test keys."""
import hashlib
import json
import struct
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import arckeys
import arcrelease
import ed25519
import studiorelease


class StudioReleaseTest(unittest.TestCase):
    def test_signed_studio_manifest_and_unchanged_physical_format(self):
        with tempfile.TemporaryDirectory() as work:
            folder = Path(work)
            root_seed, system_seed = bytes(range(32)), bytes(range(32, 64))
            root_key, system_key = folder / "root.key", folder / "system.key"
            root_key.write_text(root_seed.hex())
            system_key.write_text(system_seed.hex())
            root_pub = ed25519.public_key(root_seed)
            system_pub = ed25519.public_key(system_seed)
            system_pubfile, cert = folder / "system.pub", folder / "system.cert"
            system_pubfile.write_text(system_pub.hex())
            arckeys.cert(root_key, system_pubfile, "system", cert)
            ota, factory = folder / "ota.bin", folder / "factory.bin"
            ota.write_bytes(b"test application")
            factory.write_bytes(b"test merged flash image")
            with patch.object(arcrelease, "abi", return_value="1.0"):
                out = folder / "studio"
                data = studiorelease.package(out, ota, factory, system_key, cert, "0.2.6",
                                             {"en": "Virtual release", "uk": "Віртуальний реліз"})
                manifest = json.loads(data)
                self.assertEqual((manifest["format"], manifest["version"], manifest["abi"]), (0, "0.2.6", "1.0"))
                self.assertEqual(set(manifest["images"]), {"studio-s3"})
                self.assertEqual(set(manifest["factory"]), {"studio-s3"})
                base = "https://github.com/ostapyrih/Arclet/releases/download/studio-s3-v0.2.6/"
                for key, name, source in (
                    ("images", "firmware-studio-s3.bin", ota),
                    ("factory", "factory-studio-s3.bin", factory),
                ):
                    blob = source.read_bytes()
                    self.assertEqual((out / name).read_bytes(), blob)
                    self.assertEqual(manifest[key]["studio-s3"], {
                        "url": base + name, "partitions": "arclet_16mb_fs",
                        "size": len(blob), "sha512": hashlib.sha512(blob).hexdigest(),
                    })
                self.assertEqual((out / "firmware.json").read_bytes(), data)
                signature = (out / "firmware.json.sig").read_bytes()
                self.assertEqual(len(signature), 200)
                certificate, arc_signature = signature[:128], signature[128:]
                self.assertEqual(certificate[40:64].rstrip(b"\0"), b"system")
                self.assertTrue(ed25519.verify(root_pub, certificate[:64], certificate[64:]))
                self.assertEqual(struct.unpack_from("<I", arc_signature)[0], arcrelease.ARC_SIG_MAGIC)
                self.assertTrue(ed25519.verify(system_pub, data, arc_signature[8:]))
                self.assertFalse(ed25519.verify(system_pub, data + b"\n", arc_signature[8:]))
                retail = arcrelease.make(folder / "retail", system_key, "0.2.6", "2026-12-20",
                                          {"en": "Physical"}, {"kodeck-v05": (ota, "arclet_16mb_fs")})
                physical = json.loads(retail)
                self.assertNotIn("factory", physical)
                self.assertEqual(physical["images"]["kodeck-v05"]["url"], "firmware-kodeck-v05.bin")
                with self.assertRaises(ValueError):
                    studiorelease.package(out, ota, ota, system_key, cert, "0.2.6", {})
                for version in ("0.0.0", "0.2.06", "0.2.6-alpha", "0.2.256"):
                    with self.subTest(version=version), self.assertRaises(ValueError):
                        studiorelease.release_tag(version)


if __name__ == "__main__":
    unittest.main()
