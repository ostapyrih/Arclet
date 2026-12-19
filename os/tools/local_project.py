"""OS fixture discovery shared by the maintainer driver and emulator."""
import json
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
FIXTURES = ("apps", "games", "os/tests", "drivers")
SDK_EXAMPLES = "build/toolchain/sdk/sdk/examples"


def manifest(directory):
    path = Path(directory) / "game.json"
    if not path.is_file():
        return {}
    meta = json.loads(path.read_bytes())
    if not isinstance(meta, dict):
        raise ValueError(f"{path}: expected a JSON object")
    return meta


def game_id(directory):
    return manifest(directory).get("id", Path(directory).absolute().name)


def bundled(directory):
    path = Path(directory).resolve()
    if path.suffix == ".arc" and path.is_file():
        return path.parent == ROOT / "build/games"
    if ROOT / SDK_EXAMPLES in path.parents:
        return (path / "game.json").is_file()
    if not any(ROOT / top in path.parents for top in FIXTURES):
        return False
    return (path / "game.json").is_file() and "sdk" not in manifest(path)
