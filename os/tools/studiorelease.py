#!/usr/bin/env python3
"""Package one signed, virtual-only Arclet firmware release."""
import argparse
import configparser
import datetime
import os
import re
from pathlib import Path

import arcrelease

BOARD = "studio-s3"
MAX_FLASH = 16 * 1024 * 1024
ORIGIN = "https://github.com/ostapyrih/Arclet/releases/download"


def release_tag(version):
    if (not re.fullmatch(r"(?:0|[1-9][0-9]*)\.(?:0|[1-9][0-9]*)\.(?:0|[1-9][0-9]*)", version)
            or any(int(part) > 255 for part in version.split(".")) or version == "0.0.0"):
        raise ValueError(f"invalid firmware version: {version}")
    return f"{BOARD}-v{version}"


def package(out, ota, factory, key, cert, version, changes):
    tag = release_tag(version)
    ini = configparser.RawConfigParser(inline_comment_prefixes=(";",))
    ini.read(Path(arcrelease.ROOT) / "os/port/esp32/emulator.ini")
    target = ini[f"env:{BOARD}"]
    if target["extends"] != "env:kodeck-v05" or target.get("board_build.partitions"):
        raise ValueError("studio-s3 partition source changed; review its release layout")
    partitions = arcrelease.envs()["kodeck-v05"]
    if partitions != "arclet_16mb_fs":
        raise ValueError("studio-s3 release requires arclet_16mb_fs")
    if os.path.samefile(ota, factory):
        raise ValueError("factory and OTA inputs must be separate images")
    for image in (ota, factory):
        if not 0 < Path(image).stat().st_size <= MAX_FLASH:
            raise ValueError(f"empty or oversize image: {image}")
    return arcrelease.make(out, key, version, datetime.date.today().isoformat(),
                           changes, {BOARD: (ota, partitions)}, ORIGIN + "/" + tag + "/",
                           cert, factories={BOARD: factory})


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--out", required=True)
    parser.add_argument("--ota", required=True)
    parser.add_argument("--factory", required=True)
    parser.add_argument("--key", required=True)
    parser.add_argument("--cert", required=True)
    parser.add_argument("--changes-en", required=True)
    parser.add_argument("--changes-uk", default="")
    args = parser.parse_args()
    changes = {"en": args.changes_en}
    if args.changes_uk:
        changes["uk"] = args.changes_uk
    print(release_tag(arcrelease.read_version()))
    package(args.out, args.ota, args.factory, args.key, args.cert, arcrelease.read_version(), changes)


if __name__ == "__main__":
    main()
