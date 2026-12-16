"""Integration with a disposable Compose DB seeded with the signed Pixel Yard."""
from concurrent.futures import ThreadPoolExecutor
import json
from pathlib import Path
import tempfile
import time
from urllib.error import HTTPError

from match_load import Client, account, match, base

meta = json.loads((match.ROOT / "build/toolchain/sdk/sdk/examples/pixel-yard/game.json").read_text())


def call(user, action, **kwargs):
    return match.api(base, "lobby", dict(user, game=meta["id"], version=256, action=action, **kwargs))


def refused(user, action, **kwargs):
    try:
        call(user, action, **kwargs)
    except HTTPError as error:
        assert error.code == 409
        return
    raise AssertionError("request should be refused")


def join(user, code):
    c = Client(call(user, "worldJoin", code=code)["ticket"])
    c.send(1)
    reply = c.receive(1)
    assert len(reply) == 35
    c.slot = reply[13]
    return c


def wait_state(c, count, value):
    for _ in range(60):
        b = c.receive(2)
        assert b[13] == 255
        data = b[15:-16]
        if int.from_bytes(data[:4], "little").bit_count() == count and data[36] == value:
            return
    raise AssertionError("unexpected population or board")


def leave(c):
    c.send(3)
    c.sock.close()


def main():
    with ThreadPoolExecutor(3) as pool:
        users = list(pool.map(lambda _: account(), range(33)))
    host = users[0]
    page = call(host, "worldList")
    assert page["capacity"] == 32 and page["canCreate"]
    assert page["items"][0]["text"] == "Official"
    code = str(call(host, "worldCreate", text="New yard")["next"])
    refused(host, "worldCreate", text="Duplicate")
    clients = [join(user, code) for user in users[:32]]
    assert [c.slot for c in clients] == list(range(32))
    refused(users[32], "worldJoin", code=code)
    guest = clients[-1]
    wait_state(guest, 32, 0)
    guest.send(2, bytes([1, 0, 0, 1]))
    wait_state(clients[0], 32, 1)
    leave(clients[0])
    guest.send(2, bytes([1, 0, 0, 1]))
    wait_state(guest, 31, 1)
    clients[0] = join(users[32], code)
    wait_state(clients[0], 32, 1)
    for c in clients:
        leave(c)
    time.sleep(.6)
    again = join(host, code)
    wait_state(again, 1, 1)
    leave(again)
    print("32 seats, capacity, host exit, late join, retry and restore passed", flush=True)

    with tempfile.TemporaryDirectory() as tmp:
        keys = Path(tmp) / "keys.txt"
        keys.write_text("30 A\n33 -\n")
        args = ["--display", "mono", "--input", str(keys), "--frames", "72", "--realtime"]
        assert match.world(base, host, meta, args, server=code) == 0
    time.sleep(.6)
    again = join(host, code)
    wait_state(again, 1, 0)
    leave(again)
    print("Studio SDK command and persistent board passed")


if __name__ == "__main__":
    main()
