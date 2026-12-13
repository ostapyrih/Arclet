"""Run against local Compose. Two installations of one Arclet ID."""
from sessions import base, user, match, HTTPError, Path, tempfile
from cloud import Cloud, pack


def main():
    a, _ = user()
    b, _ = user()
    def call(action, account=a, **kw):
        return match.api(base,"lobby",dict(account,action=action,game="offline-java",**kw))
    with tempfile.TemporaryDirectory() as tmp:
        first = Cloud(Path(tmp)/"a",call)
        second = Cloud(Path(tmp)/"b",call)
        rms = "726d73.bin"
        (first.folder/rms).write_bytes(bytes(range(256))*16)
        first.upload()
        assert "next" not in call("cloudHead",b)
        second.before()
        assert pack(first.folder)==pack(second.folder)
        (first.folder/rms).write_bytes(b"one")
        (second.folder/rms).write_bytes(b"two")
        first.upload()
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
        second.call=lambda op,**kw: {} if op=="cloudPart" else call(op,**kw)
        try:
            second.before()
        except ValueError:
            pass
        else:
            raise AssertionError("partial save accepted")
        assert (Cloud(Path(tmp)/"b",call).folder/rms).read_bytes()==b"two"
    print("Cloud RMS, offline conflict, isolation and interrupted transfer passed")


if __name__=="__main__":
    main()
