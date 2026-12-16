#!/usr/bin/env python3
"""Build the versioned browser converter fetched by the Arclet Store website (Emscripten 4.0.23)."""
import argparse
import os
from pathlib import Path
import subprocess
import tempfile
from zipfile import ZIP_DEFLATED, ZipFile, ZipInfo

ROOT = Path(__file__).resolve().parents[2]
J2ME = ROOT / "apps" / "j2me"


def build(emcc, out):
    out.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory() as tmp:
        classes = Path(tmp) / "classes"
        lib = J2ME / "lib"
        subprocess.run(["javac", "-g:none", "-Xlint:-options", "-source", "8", "-target", "8", "-bootclasspath", lib,
                        "-sourcepath", lib, "-d", classes, *sorted(lib.rglob("*.java"))], check=True)
        with ZipFile(out / "j2me-classes.zip", "w", ZIP_DEFLATED, compresslevel=9) as archive:
            for path in sorted(classes.rglob("*.class")):
                archive.writestr(ZipInfo(path.relative_to(classes).as_posix()), path.read_bytes(),
                                 compress_type=ZIP_DEFLATED, compresslevel=9)
        sources = [J2ME / "tools" / name for name in ("web_convert.cpp", "convert.cpp")]
        sources += [J2ME / "vm" / name for name in ("classfile.cpp", "zip.cpp", "inflate.cpp", "link.cpp")]
        sources += [J2ME / "midp" / "png.cpp", ROOT / "os/kernel/loader/sha512.cpp"]
        subprocess.run([emcc, "-std=c++17", "-Oz", "-flto", "-fno-exceptions", "-fno-rtti",
                        "-I", J2ME, "-I", ROOT / "os", "-I", ROOT / "build/toolchain/sdk/engine/include", *sources,
                        "-sALLOW_MEMORY_GROWTH=1", "-sFILESYSTEM=0", "-sENVIRONMENT=web,worker",
                        "-sMODULARIZE=1", "-sEXPORT_ES6=1",
                        "-sEXPORTED_FUNCTIONS=_malloc,_free,_convert_web,_converted_web,_conversion_error",
                        "-sEXPORTED_RUNTIME_METHODS=UTF8ToString,HEAPU8", "-o", out / "j2me.js"], check=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--emcc", default=os.environ.get("EMXX", "em++"))
    parser.add_argument("--out", type=Path, default=J2ME / "web")
    args = parser.parse_args()
    build(args.emcc, args.out.resolve())
