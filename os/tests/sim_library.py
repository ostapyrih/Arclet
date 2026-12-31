"""A library of made-up games for the Games app in the simulator."""
import json
from pathlib import Path
import struct
import sys
import tempfile

from sim_script import ROOT, tmp

sys.path.insert(0, str(ROOT / "os/tools"))
import arcpack  # noqa: E402


def library(*titles):
    folder = Path(tempfile.mkdtemp(dir=tmp))
    for number, (title, needs) in enumerate(titles):
        meta = folder / "game.json"
        meta.write_text(json.dumps({"id": f"game-{number}", "name": {"en": title, "uk": title}, "version": "1.2.3",
                                    "author": "Somebody", "display": ["color", "mono"], "license": "MIT",
                                    "requires": {"buttons": needs}}))
        manifest = arcpack.pack_manifest(f"game-{number}", str(meta), 0)
        size = struct.calcsize(arcpack.HEADER_FMT)
        header = struct.pack(arcpack.HEADER_FMT, arcpack.ARC_MAGIC, arcpack.ARC_FORMAT, size, size, len(manifest), 0, 0, 0)
        (folder / f"game-{number:02}.arc").write_bytes(header + manifest)
    return str(folder)
