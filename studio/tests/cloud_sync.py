"""Run against local Compose. Two installations of one Arclet ID."""
from hashlib import sha512
from pathlib import Path
import os
import secrets
import tempfile
from urllib.error import HTTPError

from online_match import base, match
from cloud import CHUNK, Cloud


def main():
    url = os.environ.get("ARCLET_TEST_URL", base)
    credentials = dict(nick="S"+secrets.token_hex(5), password=secrets.token_hex(10))

    def install(op, credentials):
        device = dict(device=secrets.token_hex(32), slot=0)
        return dict(device, token=match.api(url, op, dict(device, **credentials))["token"])

    a, second_device = install("register", credentials), install("login", credentials)
    unrelated = install("register", dict(nick="S"+secrets.token_hex(5), password=secrets.token_hex(10)))

    def call(action, identity=a, **kw):
        return match.api(url, "lobby", dict(identity, action=action, game="offline-java", **kw))

    def second_call(action, **kw):
        return call(action, second_device, **kw)

    def conflict(action, **kw):
        try:
            second_call(action, **kw)
        except HTTPError as err:
            assert err.code == 409
        else:
            raise AssertionError("incomplete or stale upload accepted")

    with tempfile.TemporaryDirectory() as tmp:
        first = Cloud(Path(tmp)/"a",call)
        second = Cloud(Path(tmp)/"b", second_call)
        rms = "726d73.bin"
        original = bytes(range(256))*300
        (first.folder/rms).write_bytes(original)
        for i in range(262):
            (first.folder/(f"slot{i}".encode().hex()+".bin")).write_bytes(bytes([i % 256]))
        first.upload()
        assert "next" not in call("cloudHead", unrelated)
        second.before()
        assert (second.folder/rms).read_bytes() == original
        assert len(list(second.folder.glob("*.bin"))) == 263
        old_rev = second.revision
        interrupted = b"\0" * (CHUNK + 1)
        upload = second_call("cloudBegin", job=old_rev, cursor=len(interrupted),
                             text=sha512(interrupted).hexdigest())["next"]
        second_call("cloudPush", job=upload, cursor=0, operation=interrupted[:CHUNK].hex())
        conflict("cloudCommit", job=upload)
        assert call("cloudHead")["next"] == old_rev
        (first.folder/rms).write_bytes(b"one")
        (second.folder/rms).write_bytes(b"two")
        first.upload()
        conflict("cloudPush", job=upload, cursor=CHUNK, operation=interrupted[CHUNK:].hex())
        try:
            second.upload()
        except HTTPError as err:
            assert err.code==409
        else:
            raise AssertionError("lost update")
        second.before(lambda _: "local")
        assert (first.folder/rms).read_bytes()==b"one"
        first.before()
        assert (first.folder/rms).read_bytes()==b"two"
        (first.folder/rms).write_bytes(b"three")
        first.upload()
        second.call=lambda op,**kw: {} if op=="cloudPart" else second_call(op,**kw)
        try:
            second.before()
        except ValueError:
            pass
        else:
            raise AssertionError("partial save accepted")
        assert (Cloud(Path(tmp)/"b",call).folder/rms).read_bytes()==b"two"
    print("Cloud large saves, RMS, offline conflict, isolation and interrupted transfer passed")


if __name__=="__main__":
    main()
