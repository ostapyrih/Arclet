"""Build and upload a private .arc to an existing Arclet developer project."""
import argparse
import getpass
import hashlib
import json
from http.cookies import SimpleCookie
from pathlib import Path
import re
import subprocess
import sys
import urllib.error

from arclet import ROOT, TOOLS, game_id
from developer_cli import CredentialStore, DEFAULT_NETWORK, origin, post


ID = re.compile(r"[a-z0-9][a-z0-9_-]{0,26}")
COOKIE = "__Host-arclet"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("--nick", help="prompt for a password instead of using the saved CLI login")
    parser.add_argument("--network", default=DEFAULT_NETWORK, help="Arclet Network base URL")
    args = parser.parse_args()
    base = origin(args.network)
    token = None if args.nick else CredentialStore(base).read()
    if not args.nick and not token:
        raise ValueError("run ./arclet login before uploading a build")
    source = args.source.resolve()
    if source.is_dir():
        if not (source / "game.json").is_file():
            parser.error("expected a directory containing game.json")
        game = game_id(source)
        if not isinstance(game, str) or not ID.fullmatch(game):
            parser.error("invalid Game ID in game.json")
        if token:
            from service_sync import Project
            Project(source, base, token).sync()
        subprocess.run([sys.executable, str(Path(TOOLS) / "build_game.py"), str(source)], check=True)
        source = Path(ROOT) / "build" / "games" / f"{game}.arc"
    if source.suffix != ".arc" or not source.is_file():
        parser.error("expected a .arc file")
    blob = source.read_bytes()
    if len(blob) < 100 or blob[:4] != b"ACL0":
        parser.error("invalid .arc file")
    offset = int.from_bytes(blob[8:12], "little")
    try:
        game = blob[offset + 48:offset + 76].rstrip(b"\0").decode("ascii")
    except UnicodeError:
        parser.error("invalid Game ID in .arc")
    if not ID.fullmatch(game):
        parser.error("invalid Game ID in .arc")

    session = None
    try:
        if args.nick:
            credentials = json.dumps({"nick": args.nick, "password": getpass.getpass("Arclet ID password: ")}).encode()
            with post(base, "/api/v1/id/login", credentials) as response:
                cookies = SimpleCookie(response.headers.get("Set-Cookie", ""))
                session = cookies[COOKIE].value
        headers = {"Cookie": f"{COOKIE}={session}"} if session else {"Authorization": f"Bearer {token}"}
        with post(base, f"/api/v1/developer/builds/{game}", blob, "application/octet-stream", **headers) as response:
            result = json.load(response)
        if result["sha512"] != hashlib.sha512(blob).hexdigest():
            raise ValueError("uploaded build hash did not match")
    except urllib.error.HTTPError as error:
        detail = error.read(512).decode("utf-8", errors="replace").strip()
        if error.code == 404:
            detail = f"create the '{game}' project in the developer console first"
        raise SystemExit(f"arclet upload: HTTP {error.code}: {detail}") from None
    except (urllib.error.URLError, KeyError, ValueError) as error:
        raise SystemExit(f"arclet upload: {error}") from None
    finally:
        if session:
            try:
                post(base, "/api/v1/id/logout", b"{}", Cookie=f"{COOKIE}={session}").close()
            except urllib.error.URLError:
                print("Could not close the Arclet ID session.", file=sys.stderr)
    print(f"Uploaded {game} ({result['architectures']})\n{base}/developer/games/{game}/")


if __name__ == "__main__":
    try:
        main()
    except (OSError, ValueError) as error:
        raise SystemExit(f"arclet upload: {error}") from None
