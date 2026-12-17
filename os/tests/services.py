"""Integration with local Network seeded with signed session-lab v0.4.0."""
from sessions import base, user, match, HTTPError


def main():
    a, _ = user()
    b, _ = user()

    def call(who, action, collection="stats", key="item", fail=False, **fields):
        try:
            result = match.api(base, "lobby", dict(who, game="session-lab", version=1024,
                               action=action, text=collection, detail=key, **fields))
        except HTTPError as e:
            if fail and e.code in (400,401,403,409,410):
                return
            raise
        assert not fail, result
        return result

    for action in ("dataRead", "dataWrite", "dataDelete", "dataList"):
        call(a, action, fail=True)
    for nonce, count in (("01234567",1),("01234567",1),("12345678",2)):
        assert call(a,"gameRPC","add","",code=nonce)["value"] == count.to_bytes(4,"little").hex()
    call(a,"gameRPC","add","",code="01234567",operation="11",fail=True)
    call(a,"gameRPC","bad","",code="87654321",fail=True)
    import secrets
    first = call(a,"gameRPC","shared_add","",code=secrets.token_hex(6))
    second = call(b,"gameRPC","shared_add","",code=secrets.token_hex(6))
    def number(page):
        return int.from_bytes(bytes.fromhex(page["value"]),"little")
    assert number(second)==number(first)+1
    print("Retired record ops are unavailable; WASM RPC and replay passed")


if __name__ == "__main__":
    main()
