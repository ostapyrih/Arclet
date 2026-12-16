"""Prepare or verify the pinned SDK and Studio Core sources."""
import argparse
import hashlib
import os
import json
from pathlib import Path, PurePosixPath
import re
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[2]
LOCK = ROOT / "vendor/arclet-toolchain.lock.json"


def git_blob(checkout, revision, path):
    return subprocess.check_output(
        ["git", "-C", str(checkout), "show", f"{revision}:{path}"]
    )


def relative(raw):
    path = PurePosixPath(raw)
    if path.is_absolute() or ".." in path.parts or path.as_posix() != raw:
        raise ValueError(f"Bad pinned path: {raw}")
    return path


def read_lock():
    lock = json.loads(LOCK.read_bytes())
    if lock["schema"] != 1 or set(lock["sources"]) != {"sdk", "studio"}:
        raise ValueError("Unsupported vendor lock")
    for spec in lock["sources"].values():
        if not re.fullmatch(r"[a-f0-9]{40}", spec["commit"]):
            raise ValueError("Expected an exact Git commit in the toolchain lock")
    return lock


def prepare(local):
    """Fetch exact public commits, and hydrate only pinned, hash-verified files."""
    lock = read_lock()
    for name, spec in sorted(lock["sources"].items()):
        path = ROOT / "vendor" / f"arclet-{name}"
        if path.is_symlink() or path.parent.resolve() != path.parent:
            raise ValueError(f"Unexpected symlink in {path}")
        try:
            check_source(name, spec)
        except ValueError:
            pass
        else:
            continue
        with tempfile.TemporaryDirectory(prefix=f".{name}-", dir=path.parent) as tmp:
            work = Path(tmp)
            if name in local and local[name]:
                repo = local[name]
            else:
                suffix = {"sdk": "SDK", "studio": "Studio"}[name]
                remote = f"https://github.com/ostapyrih/Arclet-{suffix}"
                if spec["repository"] != remote:
                    raise ValueError(f"Unexpected upstream repository: {spec['repository']}")
                repo = work / "repo"
                env = dict(os.environ, GIT_TERMINAL_PROMPT="0", GIT_CONFIG_GLOBAL=os.devnull,
                           GIT_CONFIG_NOSYSTEM="1")
                subprocess.run(["git", "init", "-q", repo], env=env, check=True)
                subprocess.run(["git", "-C", repo, "fetch", "--quiet", "--depth=1", "--",
                                remote, spec["commit"]], env=env, check=True)
            out = work / "source"
            for raw, entry in sorted(spec["files"].items()):
                file = out / relative(raw)
                blob = git_blob(repo, spec["commit"], raw)
                if hashlib.sha256(blob).hexdigest() != entry["sha256"]:
                    raise ValueError(f"Upstream hash mismatch: {raw}")
                file.parent.mkdir(parents=True, exist_ok=True)
                file.write_bytes(blob)
            # Do not destroy a working cache until the new bytes are verified.
            if path.exists():
                if not path.is_dir():
                    raise ValueError(f"Unexpected vendor cache: {path}")
                saved = work / "old"
                path.rename(saved)
                try:
                    out.rename(path)
                except OSError:
                    saved.rename(path)
                    raise
            else:
                out.rename(path)
    return verify()


def check_source(name, spec, upstream=None, public_history=False):
    path = ROOT / "vendor" / f"arclet-{name}"
    if path.resolve() != path:
        raise ValueError(f"Unexpected symlink in {path}")
    for raw, entry in sorted(spec["files"].items()):
        file = path / relative(raw)
        if file.resolve() != file or not file.is_file():
            raise ValueError(f"Missing or redirected tool source: {file.relative_to(ROOT)}. "
                             "Run ./arclet bootstrap-toolchain first.")
        blob = file.read_bytes()
        if hashlib.sha256(blob).hexdigest() != entry["sha256"]:
            raise ValueError(f"Pinned source drift: {file.relative_to(ROOT)}. "
                             "Run ./arclet bootstrap-toolchain to refresh.")
        if upstream:
            expected = git_blob(upstream, spec["commit"], raw)
            if blob != expected:
                raise ValueError(f"Upstream mismatch: {raw}")
        if public_history:
            original = git_blob(ROOT, read_lock()["public_base"], entry["public_source"])
            if raw == "sdk/tools/services.py":
                expected = original[original.index(b"KEYS ="):original.index(b"def merge")].strip()
                source = blob[blob.index(b"KEYS ="):].strip()
            else:
                expected, source = original, blob
            if source != expected:
                raise ValueError(f"Not present in the public baseline: {raw}")


def verify(upstream=None, public_history=False):
    lock = read_lock()
    for name, spec in sorted(lock["sources"].items()):
        check_source(name, spec, (upstream or {}).get(name), public_history)
    for source, target in sorted(lock["aliases"].items()):
        alias = ROOT / relative(source)
        expected = ROOT / relative(target)
        if not alias.is_symlink() or alias.resolve() != expected or not expected.exists():
            raise ValueError(f"Broken pinned-source alias: {source}")
    return lock


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--bootstrap", action="store_true", help="Prepare missing or stale locked sources")
    parser.add_argument("--sdk", type=Path, help="Use a local SDK clone")
    parser.add_argument("--studio", type=Path, help="Verify against a local Studio clone")
    parser.add_argument("--public-history", action="store_true",
                        help="Verify the bytes already existed in the public firmware baseline")
    args = parser.parse_args()
    try:
        clones = {"sdk": args.sdk, "studio": args.studio}
        if args.bootstrap:
            prepare(clones)
        lock = verify(clones, args.public_history)
    except (OSError, ValueError, KeyError, subprocess.CalledProcessError) as error:
        sys.exit(f"Arclet toolchain: {error}")
    for name, spec in sorted(lock["sources"].items()):
        print(f"{name}: verified {len(spec['files'])} source files at {spec['commit'][:12]}")


if __name__ == "__main__":
    main()
