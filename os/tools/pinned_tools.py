"""Install/verify the exact SDK and Studio OS release inputs, never Git trees."""
import argparse
from contextlib import contextmanager
from functools import lru_cache
import hashlib
import importlib.util
import json
from pathlib import Path, PurePosixPath
import re
import stat
import sys
import tempfile
from urllib.parse import urlparse
from urllib.request import HTTPRedirectHandler, build_opener
from zipfile import ZipFile, BadZipFile

ROOT = Path(__file__).resolve().parents[2]
LOCK = ROOT / "toolchain.lock.json"
CACHE = ROOT / "build/toolchain"
SDK = CACHE / "sdk"
STUDIO = CACHE / "studio/arclet_studio"
API = SDK / "engine/include"
SDK_TOOLS = SDK / "sdk/tools"
SDK_EXAMPLES = SDK / "sdk/examples"
LIMIT = 16 * 1024 * 1024
RELEASE_HOSTS = {"github.com", "release-assets.githubusercontent.com", "objects.githubusercontent.com"}


def relative(raw):
    path = PurePosixPath(raw)
    if path.is_absolute() or "\\" in raw or ".." in path.parts or path.as_posix() != raw:
        raise ValueError(f"Bad pinned path: {raw}")
    return path


@lru_cache(maxsize=1)
def read_lock():
    lock = json.loads(LOCK.read_bytes())
    if lock["schema"] != 2 or set(lock["sources"]) != {"sdk", "studio"}:
        raise ValueError("Unsupported toolchain lock")
    for name, spec in lock["sources"].items():
        repo = {"sdk": "Arclet-SDK", "studio": "Arclet-Studio"}[name]
        tag, asset = spec["tag"], spec["asset"]
        if not re.fullmatch(r"v\d+\.\d+\.\d+", tag) or not re.fullmatch(r"[a-z0-9._-]+\.zip", asset):
            raise ValueError(f"Not a versioned ZIP asset: {tag}/{asset}")
        if spec["url"] != f"https://github.com/ostapyrih/{repo}/releases/download/{tag}/{asset}":
            raise ValueError(f"Unexpected {name} release URL")
        if not re.fullmatch(r"[0-9a-f]{64}", spec["sha256"]):
            raise ValueError(f"Missing SHA-256 for {name} archive")
    return lock


def sha(blob):
    return hashlib.sha256(blob).hexdigest()


class ReleaseRedirect(HTTPRedirectHandler):
    def redirect_request(self, req, fp, code, msg, headers, newurl):
        dest = urlparse(newurl)
        if dest.scheme != "https" or dest.hostname not in RELEASE_HOSTS or dest.username or dest.password:
            raise ValueError("Unexpected release asset redirect")
        return super().redirect_request(req, fp, code, msg, headers, newurl)


def load_archive(spec, local):
    if local is not None:
        with local.open("rb") as stream:
            blob = stream.read(LIMIT + 1)
    else:
        with build_opener(ReleaseRedirect()).open(spec["url"], timeout=45) as stream:
            blob = stream.read(LIMIT + 1)
    if len(blob) > LIMIT or sha(blob) != spec["sha256"]:
        raise ValueError(f"Wrong release archive SHA-256: {spec['asset']}")
    return blob


def check_file(name, raw, expected):
    folder = CACHE / name
    file = folder / relative(raw)
    if file.resolve() != file or not file.is_file():
        raise ValueError(f"Missing or redirected toolchain file {file.relative_to(ROOT)}. "
                         "Run ./arclet bootstrap-toolchain.")
    if sha(file.read_bytes()) != expected:
        raise ValueError(f"Toolchain cache drift: {file.relative_to(ROOT)}. Run ./arclet bootstrap-toolchain.")
    return file


def verify():
    lock = read_lock()
    for name, spec in lock["sources"].items():
        for raw, expected in spec["files"].items():
            check_file(name, raw, expected)
    return lock


def prepare(local):
    from io import BytesIO

    lock = read_lock()
    CACHE.mkdir(parents=True, exist_ok=True)
    if CACHE.resolve() != CACHE:
        raise ValueError("Toolchain cache must not be a symlink")
    for name, spec in lock["sources"].items():
        folder = CACHE / name
        if folder.is_symlink() or (folder.exists() and not folder.is_dir()):
            raise ValueError(f"Unexpected toolchain cache: {folder}")
        # A supplied offline file must validate even when the cache is present.
        blob = load_archive(spec, local[name]) if local.get(name) else None
        try:
            for raw, expected in spec["files"].items():
                check_file(name, raw, expected)
        except ValueError:
            pass
        else:
            continue
        if blob is None:
            blob = load_archive(spec, None)
        with tempfile.TemporaryDirectory(prefix=f".{name}-", dir=CACHE) as temporary:
            work = Path(temporary)
            out = work / "new"
            with ZipFile(BytesIO(blob)) as archive:
                if len(set(archive.namelist())) != len(archive.namelist()):
                    raise ValueError(f"Duplicate ZIP member: {spec['asset']}")
                for raw, expected in spec["files"].items():
                    target = out / relative(raw)
                    info = archive.getinfo(raw)
                    mode = stat.S_IFMT(info.external_attr >> 16)
                    if info.file_size > LIMIT or info.is_dir() or mode not in (0, stat.S_IFREG):
                        raise ValueError(f"Unexpected release archive member: {raw}")
                    contents = archive.read(info)
                    if sha(contents) != expected:
                        raise ValueError(f"Wrong released file SHA-256: {raw}")
                    target.parent.mkdir(parents=True, exist_ok=True)
                    target.write_bytes(contents)
            saved = work / "old"
            if folder.exists():
                folder.rename(saved)
            try:
                out.rename(folder)
            except OSError:
                if saved.exists():
                    saved.rename(folder)
                raise
    return verify()


# Modules a released tool imports by name, some of them only while it runs.
TRANSITIVE = {"sdk/tools/arcasset.py": ("arcfont", "arcimage")}


@contextmanager
def pinned_imports(raw):
    """Resolve a released tool's own imports from the same pin, not from Python's
    bytecode cache, current directory, or another installed SDK."""
    missing = object()
    old = {name: sys.modules.get(name, missing) for name in TRANSITIVE.get(raw, ())}
    try:
        for name in old:
            sys.modules[name] = released_module("sdk", f"sdk/tools/{name}.py")
        yield
    finally:
        for name, module in old.items():
            if module is missing:
                sys.modules.pop(name, None)
            else:
                sys.modules[name] = module


@lru_cache(maxsize=None)
def released_module(name, raw):
    """Import only an explicitly locked release file, without extending import paths."""
    expected = read_lock()["sources"][name]["files"][raw]
    file = check_file(name, raw, expected)
    data = file.read_bytes()
    if sha(data) != expected:
        raise ValueError(f"Released tool changed while opening: {raw}")
    info = importlib.util.spec_from_file_location(f"_arclet_release_{name}_{file.stem}", file)
    module = importlib.util.module_from_spec(info)
    saved = sys.path[:]
    try:
        with pinned_imports(raw):
            exec(compile(data, str(file), "exec"), module.__dict__)
    finally:
        sys.path[:] = saved
    if raw in TRANSITIVE:  # image assets import arcimage during build()
        build = module.build

        def pinned_build(*args, **kwargs):
            with pinned_imports(raw):
                return build(*args, **kwargs)

        module.build = pinned_build
    return module


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--bootstrap", action="store_true", help="Prepare missing or stale locked assets")
    parser.add_argument("--sdk-file", type=Path, help="Pre-downloaded exact SDK release ZIP")
    parser.add_argument("--studio-file", type=Path, help="Pre-downloaded exact Studio OS release ZIP")
    args = parser.parse_args()
    if not args.bootstrap and (args.sdk_file or args.studio_file):
        parser.error("Use --sdk-file and --studio-file with bootstrap-toolchain")
    try:
        lock = prepare({"sdk": args.sdk_file, "studio": args.studio_file}) if args.bootstrap else verify()
    except (OSError, ValueError, KeyError, BadZipFile) as exc:
        sys.exit(f"Arclet toolchain: {exc}")
    for name, spec in lock["sources"].items():
        print(f"{name}: verified {len(spec['files'])} files from {spec['tag']}/{spec['asset']}")


if __name__ == "__main__":
    main()
