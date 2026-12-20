"""One real packaging + release gate, throwaway signing cert, no signing secrets or network."""
import hashlib
import io
import json
import os
import shutil
import subprocess
from pathlib import Path
import struct
import sys
import tarfile
import tempfile
import unittest
import zipfile

import yaml

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "os/tools"))
import arckeys
import arcrelease
import check_release_assets as gate
import ed25519
import studio_factory
import studiorelease


class UnifiedRelease(unittest.TestCase):
    def test_workflow(self):
        path = ROOT / ".github/workflows/release.yml"
        jobs = yaml.safe_load(path.read_text())["jobs"]
        self.assertIn("refs/heads/main", jobs["check"]["if"])
        self.assertEqual(set(jobs["build"]["strategy"]["matrix"]["env"]), set(arcrelease.envs()))
        self.assertEqual(set(jobs["release"]["needs"]), {"check", "build", "studio"})
        self.assertNotIn("contents: write", yaml.safe_dump(jobs["studio"]))
        self.assertIn("for profile in kodeck mono", yaml.safe_dump(jobs["studio"]["steps"]))
        self.assertEqual(path.read_text().count("gh release create"), 1)
        self.assertNotIn("gh release upload", path.read_text())
        self.assertFalse((path.parent / "release-studio-s3.yml").exists())
        self.assertIn("check_release_assets.py --physical", "\n".join(s.get("run","") for s in jobs["release"]["steps"]))
        self.assertNotIn("--physical", "\n".join(s.get("run","") for s in jobs["studio"]["steps"]))

    def test_join(self):
        with tempfile.TemporaryDirectory() as tmp:
            d=Path(tmp); physical=d/"physical"; virtual=d/"virtual"; virtual.mkdir()
            root, key, pub, cert=[d/n for n in ("root","key","pub","cert")]
            seed=bytes(range(32)); leaf=bytes(range(32,64)); root.write_text(seed.hex())
            trust=ed25519.public_key(seed); key.write_text(leaf.hex()); pub.write_text(ed25519.public_key(leaf).hex())
            arckeys.cert(root,pub,"system",cert)
            v="0.2.10"; sha="a"*40; ota=d/"ota"; factory=d/"factory"; ota.write_bytes(b"studio-ota")
            image=bytearray(b"\xff"*(0x10000+ota.stat().st_size))
            for i,(kind,sub,off,sz,label) in enumerate(studio_factory._PARTS):
                struct.pack_into("<HBBLL16sL",image,0x8000+i*32,0x50AA,kind,sub,off,sz,label,0)
            image[0x10000:]=ota.read_bytes(); factory.write_bytes(image)
            studio=d/"signed"
            studiorelease.package(studio,ota,factory,key,cert,v,{"en":"test"})
            gate.verify_studio(studio,trust,v)
            digest=lambda b:hashlib.sha256(b).hexdigest()
            with zipfile.ZipFile(virtual/"studio-s3-signed-release.zip","w") as archive:
                sums=[]
                for name in ("firmware.json","firmware.json.sig","firmware-studio-s3.bin","factory-studio-s3.bin"):
                    b=(studio/name).read_bytes();archive.writestr(name,b)
                    (virtual/name.replace("firmware.json","firmware-studio-s3.json")).write_bytes(b)
                    if name.endswith(".bin"): sums.append(f"{digest(b)}  {name}\n")
                archive.writestr("SHA256SUMS","".join(sums))
            receipt={"source_commit":sha,"factory_sha256":digest(image),"manifest_sha256":digest((studio/"firmware.json").read_bytes())}
            (virtual/"Studio-S3-device-link.json").write_text(json.dumps(receipt))
            (virtual/"Studio-S3-hal-closure.json").write_text("{}")
            with tarfile.open(virtual/"studio-s3-source-and-evidence.tar.gz","w:gz") as archive:
                b=json.dumps({"source":sha,"factory_sha256":digest(image)}).encode()
                member=tarfile.TarInfo("./guest-source-and-notices/source-notice-manifest.json");member.size=len(b);archive.addfile(member,io.BytesIO(b))
            boards=arcrelease.envs()
            images={}
            for board,parts in boards.items():
                b=d/board;b.write_text(board);images[board]=(b,parts)
            arcrelease.make(physical,key,v,"2026-01-01",{"en":"test"},images,cert=cert)
            for board in boards: (physical/f"factory-{board}.bin").write_bytes(b"\xff"*0x10000 + board.encode())
            def verify(source=sha): gate.verify_release(physical,virtual,trust,v,source)
            verify()
            # Exercise the actual final Actions shell, using a local gh recorder.
            # A tampered/incomplete packet must fail before gh is ever called.
            workflow = yaml.safe_load((ROOT/".github/workflows/release.yml").read_text())
            shell, = [s["run"] for s in workflow["jobs"]["release"]["steps"] if s.get("name") == "Publish"]
            host=d/"runner";host.mkdir()
            shutil.copytree(physical,host/"dist")
            shutil.copytree(physical,host/"images")
            shutil.copytree(virtual,host/"studio")
            shutil.copytree(ROOT/"os/tools",host/"os/tools",ignore=shutil.ignore_patterns("__pycache__"))
            shutil.copytree(ROOT/"os/partitions",host/"os/partitions")
            shutil.copytree(ROOT/"build/toolchain",host/"build/toolchain")
            for name in ("toolchain.lock.json","platformio.ini"):shutil.copy2(ROOT/name,host/name)
            (host/"keys").mkdir(); (host/"keys/project.pub").write_text(trust.hex())
            gh=host/"gh";gh.write_text("#!/bin/sh\nprintf '%s\\n' \"$@\" > gh-call\n");gh.chmod(0o755)
            env=dict(os.environ,PATH=str(host)+":"+os.environ["PATH"],V=v,GITHUB_SHA=sha,CHANGES_EN="Fixture",CHANGES_UK="Тест")
            subprocess.run(["git","init","-q"],cwd=host,check=True)
            subprocess.run(["git","remote","add","origin",str(host)],cwd=host,check=True)
            def publish():
                return subprocess.run(["bash","-euo","pipefail","-c",shell],cwd=host,env=env,capture_output=True,text=True)
            test_bin=host/"studio/firmware-studio-s3.bin"
            test_bin.write_bytes(b"wrong");self.assertNotEqual(publish().returncode,0)
            self.assertFalse((host/"gh-call").exists())
            test_bin.write_bytes(ota.read_bytes());result=publish()
            self.assertEqual(result.returncode,0,result.stderr)
            call=(host/"gh-call").read_text().splitlines()
            self.assertEqual(call[:3],["release","create","v"+v])
            self.assertEqual(call[call.index("--target")+1],sha)
            assets={n for n in call if n.startswith("dist/")}
            self.assertEqual(assets,{"dist/"+p.name for p in (host/"dist").iterdir()})
            self.assertIn("dist/firmware.json.sig",assets)
            self.assertIn("dist/firmware-studio-s3.json.sig",assets)
            # An unrelated tag must not silently win over --target.
            (host/"gh-call").unlink()
            subprocess.run(["git","-c","user.name=fixture","-c","user.email=test@example.invalid",
                            "commit","-q","--allow-empty","-m","fixture"],cwd=host,check=True)
            subprocess.run(["git","tag","v"+v],cwd=host,check=True)
            for path in virtual.iterdir(): (host/"dist"/path.name).unlink()
            (host/"dist/SHA256SUMS").unlink()
            refused=publish()
            self.assertNotEqual(refused.returncode,0)
            self.assertIn("Existing tag points elsewhere",refused.stdout)
            self.assertFalse((host/"gh-call").exists())
            with self.assertRaisesRegex(ValueError,"receipt"): verify("b"*40)
            signature = virtual/"firmware-studio-s3.json.sig"
            original = signature.read_bytes()
            signature.write_bytes(original[:-1] + bytes([original[-1] ^ 1]))
            with self.assertRaisesRegex(ValueError,"signature"):verify()
            signature.write_bytes(original)
            factory_p=physical/"factory-kodeck-v05.bin";factory_p.unlink()
            with self.assertRaisesRegex(ValueError,"board assets"):verify()
            factory_p.write_bytes(b"foreign firmware")
            with self.assertRaisesRegex(ValueError,"does not contain its board OTA"):verify()
            factory_p.write_bytes(b"\xff"*0x10000 + b"kodeck-v05")
            (virtual/"firmware-studio-s3.bin").write_bytes(b"wrong board")
            with self.assertRaisesRegex(ValueError,"wrong content"):verify()


if __name__ == "__main__":
    unittest.main()
