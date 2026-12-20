"""Fixture tests for the signed-factory host boot (no network or PlatformIO)."""
import hashlib
import json
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PrivateKey

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "os/tools"))
import run
import studio_factory as factory


def fixture():
    image = bytearray(b"\xff" * 0x10100)
    for i, (kind, subtype, offset, length, label) in enumerate(factory._PARTS):
        struct.pack_into("<HBBLL16sL", image, 0x8000 + i * 32,
                         0x50AA, kind, subtype, offset, length, label, 0)
    return bytes(image)


def manifest(image):
    meta = {"format": 0, "version": "0.2.6", "factory": {"studio-s3": {
        "url": f"{factory._RELEASES}/studio-s3-v0.2.6/factory-studio-s3.bin",
        "sha512": hashlib.sha512(image).hexdigest(),
        "size": len(image), "partitions": "arclet_16mb_fs"}}}
    return json.dumps(meta).encode()


class SignedFactory(unittest.TestCase):
    def setUp(self):
        self.temp = self.enterContext(tempfile.TemporaryDirectory())
        self.root = Path(self.temp)
        self.image = fixture()
        self.meta = manifest(self.image)
        self.root_key = Ed25519PrivateKey.generate()
        self.pub = self.root_key.public_key().public_bytes_raw()
        self.key = self.root / "project.pub"
        self.key.write_text(self.pub.hex())
        self.sig = b"ARSG" + self.pub[:4] + self.root_key.sign(self.meta)

    def test_unified_channel_and_legacy_transition(self):
        cache = self.root / "cache"
        url = factory._CHANNEL
        def error(n): return factory.HTTPError(url,n,"HTTP error",None,None)
        for response, first_channel in ((self.meta.replace(b"/studio-s3-v", b"/v"), url),
                                       (self.meta, factory._LEGACY_CHANNEL)):
            signature = b"ARSG" + self.pub[:4] + self.root_key.sign(response)
            replies = ([error(404)] if first_channel != url else []) + [response,signature,self.image]
            with patch.object(factory,"download",side_effect=replies) as fetch:
                self.assertEqual(factory.official_factory(cache,self.key),self.image)
                calls = [call.args[0] for call in fetch.call_args_list]
                self.assertEqual(calls[:2] if first_channel == url else calls[:3],
                                 [url,url+".sig"] if first_channel == url else [url,first_channel,first_channel+".sig"])
        with patch.object(factory,"download",side_effect=error(503)) as fetch:
            with self.assertRaises(factory.HTTPError): factory.official_factory(cache,self.key)
            self.assertEqual(fetch.call_count,1)
        with patch.object(factory,"download",side_effect=[self.meta,b"not a signature"]) as fetch:
            with self.assertRaisesRegex(ValueError,"signature"): factory.official_factory(cache,self.key)
            self.assertEqual(fetch.call_count,2)

    def test_signed_download_cache_tampering_and_signed_metadata(self):
        cache = self.root / "cache"
        with patch.object(factory, "download", side_effect=[self.meta, self.sig, self.image]) as get:
            self.assertEqual(factory.official_factory(cache, self.key), self.image)
            self.assertEqual(get.call_count, 3)
        [cached] = list(cache.glob("*.bin"))
        with patch.object(factory, "download", side_effect=[self.meta, self.sig]) as get:
            self.assertEqual(factory.official_factory(cache, self.key), self.image)
            self.assertEqual(get.call_count, 2)
        cached.write_bytes(b"\0" * len(self.image))
        with patch.object(factory, "download", side_effect=[self.meta, self.sig, b"\0" * len(self.image)]):
            with self.assertRaisesRegex(ValueError, "SHA-512"):
                factory.official_factory(cache, self.key)
        corrupted_meta = self.meta.replace(b"0.2.6", b"0.2.7")
        with self.assertRaisesRegex(ValueError, "signature"):
            factory.verify_manifest(corrupted_meta, self.sig, self.pub)

    def test_official_system_leaf_only(self):
        leaf = Ed25519PrivateKey.generate()
        leaf_pub = leaf.public_key().public_bytes_raw()
        signed = b"ARSG" + leaf_pub[:4] + leaf.sign(self.meta)
        for role in (b"system", b"store"):
            body = b"ARCC" + self.pub[:4] + leaf_pub + role.ljust(24, b"\0")
            chain = body + self.root_key.sign(body) + signed
            if role == b"system":
                factory.verify_manifest(self.meta, chain, self.pub)
                wrong_root = Ed25519PrivateKey.generate().public_key().public_bytes_raw()
                with self.assertRaises(ValueError):
                    factory.verify_manifest(self.meta, chain, wrong_root)
            else:
                with self.assertRaisesRegex(ValueError, "system certificate"):
                    factory.verify_manifest(self.meta, chain, self.pub)

    def test_profiles_seed_once_ota_and_fs_survive(self):
        with patch.object(run, "ROOT", self.root), patch.object(factory, "official_factory", return_value=self.image) as fetch:
            for name in ("breadboard-mono", "h1", "kodeck-v05"):
                profile = run.PROFILES[name]
                with run.emulator("/bin/cat", True, name, profile) as (_, proc):
                    self.assertTrue(any("loader,addr=0x20030000" in arg for arg in proc.args))
                    self.assertFalse(any("0x20030008" in arg for arg in proc.args))
                flash = self.root / f"build/studio/{name}.bin"
                with flash.open("r+b") as output:
                    for offset, blob in ((0xE000, b"ota-state"), (0x310000, b"new-os"), (0x610000, b"save")):
                        output.seek(offset)
                        output.write(blob)
                before = flash.read_bytes()
                before_mtime = flash.stat().st_mtime_ns
                with run.emulator("/bin/cat", True, name, profile):
                    pass
                self.assertEqual(flash.read_bytes(), before)
                self.assertEqual(flash.stat().st_mtime_ns, before_mtime)
            self.assertEqual(fetch.call_count, 3)
            flash = self.root / "build/studio/breadboard-mono.bin"
            with flash.open("r+b") as output:
                output.seek(0x8000)
                output.write(b"legacy")
            before = flash.read_bytes()
            with self.assertRaisesRegex(ValueError, "legacy or invalid"):
                with run.emulator("/bin/cat", True, "breadboard-mono", run.PROFILES["breadboard-mono"]):
                    pass
            self.assertEqual(flash.read_bytes(), before)
            self.assertEqual(fetch.call_count, 3)


if __name__ == "__main__":
    unittest.main()
