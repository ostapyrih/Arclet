"""Verify the assembled release before the one publication step."""
import argparse
import csv
import hashlib
import json
from pathlib import Path
import tarfile
import zipfile

import arcrelease
import studio_factory
import studiorelease


def require(value, message):
    if not value:
        raise ValueError(message)


def verify_manifest(folder, name, key, version):
    raw = (folder / name).read_bytes()
    signature = (folder / (name + ".sig")).read_bytes()
    require(len(signature) == 200, "official releases require a certified system signature")
    studio_factory.verify_signature(raw, signature, key)
    data = json.loads(raw)
    require(data["version"] == version and data["format"] == 0 and data["abi"] == arcrelease.abi(),
            "wrong OS version, ABI or format")
    return data


def verify_asset(path, entry, url, partitions):
    data = path.read_bytes()
    require(data and entry["url"] == url and entry["partitions"] == partitions
            and entry["size"] == len(data) and entry["sha512"] == hashlib.sha512(data).hexdigest(),
            f"wrong content, URL, size or partition table: {path.name}")


def verify_studio(folder, key, version, name="firmware.json"):
    manifest = verify_manifest(folder, name, key, version)
    require(set(manifest["images"]) == set(manifest["factory"]) == {"studio-s3"}, "wrong Studio target")
    base = f"{studiorelease.ORIGIN}/{studiorelease.release_tag(version)}/"
    for field, asset in (("images", "firmware-studio-s3.bin"), ("factory", "factory-studio-s3.bin")):
        verify_asset(folder / asset, manifest[field]["studio-s3"], base + asset, studio_factory._LAYOUT)
    factory = folder / "factory-studio-s3.bin"
    require(studio_factory.check_layout(factory, capacity=False), "wrong Studio factory layout")
    with factory.open("rb") as stream:
        app = (folder / "firmware-studio-s3.bin").read_bytes()
        stream.seek(0x10000)
        require(stream.read(len(app)) == app, "Studio factory does not contain its OTA")


def verify_release(physical, virtual, key, version, source):
    boards = arcrelease.envs()
    physical_files = {"firmware.json", "firmware.json.sig"} | {
        f"{kind}-{board}.bin" for board in boards for kind in ("factory", "firmware")}
    studio_files = {"firmware-studio-s3.json", "firmware-studio-s3.json.sig", "factory-studio-s3.bin",
                    "firmware-studio-s3.bin", "Studio-S3-device-link.json", "Studio-S3-hal-closure.json",
                    "studio-s3-signed-release.zip", "studio-s3-source-and-evidence.tar.gz"}
    require({p.name for p in physical.iterdir()} == physical_files, "missing or unexpected board assets")
    require({p.name for p in virtual.iterdir()} == studio_files, "missing or unexpected Studio assets")
    require(not physical_files & studio_files, "release asset name collision")
    manifest = verify_manifest(physical, "firmware.json", key, version)
    require(set(manifest["images"]) == set(boards) and "factory" not in manifest, "physical target set changed")
    for board, layout in boards.items():
        name = f"firmware-{board}.bin"
        verify_asset(physical / name, manifest["images"][board], name, layout)
        # Every supported table names the OTA_0 application system_a. Verify the
        # corresponding board image is embedded at its declared factory offset.
        table = Path(arcrelease.ROOT) / "os/partitions" / (layout + ".csv")
        with table.open() as partitions:
            rows = ([field.strip() for field in row] for row in csv.reader(partitions))
            slot, = [r for r in rows if r[:3] == ["system_a", "app", "ota_0"]]
        with (physical / f"factory-{board}.bin").open("rb") as flash:
            offset, capacity = int(slot[3], 0), int(slot[4], 0)
            image = (physical / name).read_bytes()
            flash.seek(offset)
            require(len(image) <= capacity and flash.read(len(image)) == image,
                    f"physical factory does not contain its board OTA: {board}")
    verify_studio(virtual, key, version, "firmware-studio-s3.json")
    receipt = json.loads((virtual / "Studio-S3-device-link.json").read_bytes())
    require(receipt["source_commit"] == source and receipt["factory_sha256"] ==
            hashlib.sha256((virtual / "factory-studio-s3.bin").read_bytes()).hexdigest() and
            receipt["manifest_sha256"] == hashlib.sha256((virtual / "firmware-studio-s3.json").read_bytes()).hexdigest(),
            "Studio receipt and OS release differ")
    with zipfile.ZipFile(virtual / "studio-s3-signed-release.zip") as bundle:
        names = ["firmware.json", "firmware.json.sig", "factory-studio-s3.bin", "firmware-studio-s3.bin"]
        require(sorted(bundle.namelist()) == sorted(["SHA256SUMS", *names]), "wrong Studio archive members")
        for n in names:
            target = n.replace("firmware.json", "firmware-studio-s3.json")
            require(bundle.read(n) == (virtual / target).read_bytes(), "Studio archive differs from release")
    with tarfile.open(virtual / "studio-s3-source-and-evidence.tar.gz") as bundle:
        record = json.load(bundle.extractfile("./guest-source-and-notices/source-notice-manifest.json"))
        require(record["source"] == source and record["factory_sha256"] == receipt["factory_sha256"],
                "source bundle differs from released guest")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--version", required=True)
    parser.add_argument("--studio", type=Path, required=True)
    parser.add_argument("--physical", type=Path)
    parser.add_argument("--source")
    args = parser.parse_args()
    key = bytes.fromhex((Path(arcrelease.ROOT) / "keys/project.pub").read_text().strip())
    if args.physical:
        require(bool(args.source), "supply release commit")
        verify_release(args.physical, args.studio, key, args.version, args.source)
    else:
        verify_studio(args.studio, key, args.version)
