"""Offline regression checks for ./arclet: no package installs, hardware or account."""
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import venv

ROOT = Path(__file__).resolve().parents[2]
DRIVER = ROOT / "arclet"


def main():
    with tempfile.TemporaryDirectory() as work:
        tmp = Path(work).resolve()
        venv.EnvBuilder(with_pip=False).create(tmp / "venv")
        bin_dir = tmp / "venv/bin"
        env = dict(os.environ, PATH=f"{bin_dir}:{ROOT}:{os.environ['PATH']}", PYTHONPATH=str(tmp))

        def call(*args, expected=0):
            p = subprocess.run([DRIVER, *args], cwd=tmp, env=env, capture_output=True,
                               text=True, timeout=15)
            assert p.returncode == expected, (args, p.returncode, p.stdout, p.stderr)
            return p.stdout if expected != 1 else p.stderr

        # No recursion through PATH, CWD package shadowing or silent fallback.
        (tmp / "arclet_cli.py").write_text("raise RuntimeError('wrong CLI')\n")
        assert "Install Arclet-CLI" in call("dev", "--help", expected=1)
        assert "breadboard-mono" in call("run", "--profiles")
        site = subprocess.check_output([bin_dir / "python", "-I", "-c",
                                        "import sysconfig;print(sysconfig.get_path('purelib'))"], text=True)
        (Path(site.strip()) / "arclet_cli.py").write_text(
            "import json, os, sys\nprint(json.dumps([os.getcwd(), sys.argv[1:]]))\nsys.exit(23)\n")
        project = tmp / "external game"
        project.mkdir()
        (project / "game.json").write_text('{"id":"test"}')
        for args in (["new", "demo", "Game Title"], ["build", str(project)], ["sim", str(project)],
                     ["run", "--profile", "h1", str(project), "--headless"], ["services", "."],
                     ["online", "--nick", "player", str(project)], ["upload", "build/demo.arc"],
                     ["dev", "build", str(ROOT / "apps/store")], ["sdk", "list"]):
            observed = json.loads(call(*args, expected=23))
            assert observed == [str(tmp), args[1:] if args[0] == "dev" else args], observed

        # Exercise the actual flash entry point without opening a device.
        # PATH contains only this fake pio ahead of normal tooling.
        pio = bin_dir / "pio"
        pio.write_text('#!/bin/sh\nprintf "%s\\n" "$PWD" "$@"\n')
        pio.chmod(0o755)
        env["ARCLET_ENV"] = "kodeck-v05"
        assert call("flash", "--upload-port", "fake").splitlines() == [
            str(ROOT), "run", "-e", "kodeck-v05", "-t", "upload", "--upload-port", "fake"]

        # No private repository, credentials or network needed; then corrupt one
        # input in a synthetic checkout and prove that the verifier rejects it.
        assert "verified" in call("verify-toolchain")
        import shutil
        sys.path.insert(0, str(ROOT / "os/tools"))
        import pinned_tools
        staged = tmp / "pinned"
        data = json.loads(pinned_tools.LOCK.read_bytes())
        shutil.copytree(ROOT / "vendor", staged / "vendor")
        for source, target in data["aliases"].items():
            alias = staged / source
            alias.parent.mkdir(parents=True, exist_ok=True)
            alias.symlink_to(os.path.relpath(staged / target, alias.parent))
        pinned_tools.ROOT = staged
        pinned_tools.LOCK = staged / "vendor/arclet-toolchain.lock.json"
        pinned_tools.verify()
        sample = next(iter(data["sources"]["sdk"]["files"]))
        source = staged / "vendor/arclet-sdk" / sample
        source.write_bytes(source.read_bytes() + bytes([0]))
        try:
            pinned_tools.verify()
        except ValueError as exc:
            assert "Pinned source drift" in str(exc)
        else:
            raise AssertionError("Corrupt SDK source was accepted")


        sys.path.insert(0, str(ROOT / "sdk/tools"))
        import local_project
        assert local_project.bundled(ROOT / "apps/store")
        assert local_project.bundled(ROOT / "sdk/examples/pixel-yard")
        local_project.ROOT = tmp / "os"
        game = local_project.ROOT / "games/demo"
        game.mkdir(parents=True)
        (game / "game.json").write_text('{"id":"demo"}')
        assert local_project.bundled(game)
        (game / "game.json").write_text('{"id":"demo", "sdk":"0.1.0"}')
        assert not local_project.bundled(game)
        link = game.parent / "other"
        link.symlink_to(project, target_is_directory=True)
        assert not local_project.bundled(link)
    print("OS driver: isolated tools and developer CLI routing passed")


if __name__ == "__main__":
    main()
