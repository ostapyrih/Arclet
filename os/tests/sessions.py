"""Use only with local Compose seeded with the signed session-lab example."""
from pathlib import Path
import tempfile
import json
import time
import secrets
from urllib.error import HTTPError

from match_load import match, Client, base

meta = json.loads((match.ROOT / "build/toolchain/sdk/sdk/examples/session-lab/game.json").read_text())


def user():
    nick = 'S'+secrets.token_hex(5)
    device = dict(device=secrets.token_hex(32), slot=0)
    response = match.api(base, "register", dict(device, nick=nick, password=secrets.token_hex(10)))
    return dict(device, token=response["token"]), nick


def call(who, action, code="", **fields):
    return match.api(base, "lobby", dict(who, game=meta["id"], version=1024,
                                         action="session"+action, code=code, **fields))


def reject(*args, **fields):
    try:
        call(*args, **fields)
    except HTTPError as error:
        assert error.code == 409
        return
    raise AssertionError("unexpected admission")


def connect(page):
    c = Client(page["ticket"])
    c.send(1)
    assert len(c.receive(1)) == 36
    return c


def counter(c, expected):
    for _ in range(30):
        if int.from_bytes(c.receive(2)[51:55], "little") == expected:
            return
    raise AssertionError("saved counter mismatch")


def main():
    a, alice = user()
    b, bob = user()
    c, _ = user()
    match.api(base, "social", dict(a, action="request", nick=bob))
    match.api(base, "social", dict(b, action="accept", nick=alice))
    reject(a, "Create", limit=9, operation="relay")
    private = call(a, "Create", limit=3, operation="relay")
    code = private["code"]
    one = connect(private)
    assert not any(i["text"] == code for i in call(b, "Find").get("items", []))
    call(a, "Invite", code, nick=bob)
    assert match.api(base, "social", dict(b, action="history", nick=alice))["items"][0]["text"] == code
    two = connect(call(b, "Join", code))
    reject(b, "Start", code)
    call(a, "Start", code)
    reject(c, "Join", code)
    two = connect(call(b, "Resume", code))
    one.send(2, b"hello")
    two.receive(2, b"hello")
    call(a, "Leave", code)
    call(b, "Leave", code)
    time.sleep(.4)
    reject(a, "Resume", code)
    print("ok  private, invites, capacity, start, resume, relay and expiry", flush=True)

    def saved():
        return call(a,"Create",operation="wasm",limit=2,public=True,late=True,text="count",detail="counter")
    page = saved()
    code = page["code"]
    one = connect(page)
    call(a,"Start",code)
    assert any(i["text"]==code for i in call(b,"Find",text="count",operation="wasm")["items"])
    two = connect(call(b,"Join",code))
    reject(c,"Join",code)
    one.send(2,bytes([1,1]))
    counter(two,1)
    call(a,"Leave",code)
    two.send(2,bytes([1,1]))
    counter(two,2)
    call(b,"Leave",code)
    time.sleep(.5)
    with tempfile.TemporaryDirectory() as tmp:
        keys = Path(tmp)/"input"
        keys.write_text("10 UP\n13 -\n75 A\n78 -\n")
        assert match.sessions(base,a,meta,["--realtime","--frames","115","--input",str(keys)])==0
    time.sleep(.5)
    page=saved()
    one=connect(page)
    call(a,"Start",page["code"])
    counter(one,3)
    call(a,"Leave",page["code"])
    print("ok  late join, host departure, WASM, SDK, keyed restore")


if __name__=="__main__":
    main()
