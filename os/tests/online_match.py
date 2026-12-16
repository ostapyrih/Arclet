"""Run after loading the signed test Store on disposable local Compose."""
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import json
import secrets
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import match

base = "http://127.0.0.1:8787"


# Both players see P2 win with their own seat highlighted.
WIN_FRAMES = {'online-race': ['232d2232c353029f1c70c190f1b865e4baf1f4bfa41e5b6934e1ec146bd548ef',
                 '0b49fa70b5ccdd934ea58baad3292d95d2688fe9625ed8ba1e04454b790743e8'],
 'tap-race': ['a6eb7a819a6e08e895208a897289e7db3f8034dbf2bf8a03c9456cbb91dc95bc',
              '3ea59fcfeef1f46ef2ae7318c47e2d43ac6eec0a01eff5fef47064c67d386246']}


def account():
    user = dict(device=secrets.token_hex(32), slot=0)
    user["token"] = match.api(base, "register", dict(user, nick="P"+secrets.token_hex(6),
                                                    password=secrets.token_hex(12)))["token"]
    return user


def run(game):
    meta = json.loads((match.ROOT / "build/toolchain/sdk/sdk/examples" / game / "game.json").read_text())
    sessions = [account(), account()]
    room = match.api(base, "lobby", dict(sessions[0], action="create", game=game,
                                        version=256 if meta.get("server") else 512))["lobby"]

    for i, action in [(1, "join"), (0, "ready"), (1, "ready"), (0, "start")]:
        match.api(base, "lobby", dict(sessions[i], action=action, game=game,
                                      version=room["version"], code=room["code"]))

    def player(i):
        with tempfile.TemporaryDirectory() as tmp:
            keys = Path(tmp) / "keys.txt"
            keys.write_text("".join(f"{n} A\n{n+2} -\n" for n in range(90, 225, 5)) if i else "")
            args = ["--display", "mono", "--input", str(keys), "--frames", "285",
                    "--realtime", "--out", tmp, "--snap", "260"]
            assert match.play(base, sessions[i], meta, "resume", 2, args) == 0
            return (Path(tmp) / "frame_00260.png").read_bytes()
    with ThreadPoolExecutor(2) as pool:
        a, b = pool.map(player, [0, 1])
    from hashlib import sha256
    result = [sha256(frame).hexdigest() for frame in (a, b)]
    print(game, result)
    assert result == WIN_FRAMES[game]
    return result


if __name__ == "__main__":
    for game in ["tap-race", "online-race"]:
        run(game)
