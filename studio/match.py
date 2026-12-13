#!/usr/bin/env python3
"""Build a game and launch a Studio online match with a short-lived seat key."""
import argparse
import getpass
import json
import os
from pathlib import Path
import re
import secrets
import subprocess
import sys
import time
from urllib.parse import urlparse
from urllib.request import Request, urlopen
from urllib.error import HTTPError, URLError

ROOT = Path(__file__).resolve().parents[1]


def api(base, op, data):
    request = Request(base + "/api/v1/id/" + op, json.dumps(data).encode(),
                      {"Content-Type": "application/json"})
    with urlopen(request, timeout=12) as result:
        return json.load(result)


def launch(base, game, ticket, args):
    env = dict(os.environ, ARCLET_MATCH_HOST=urlparse(base).hostname, ARCLET_MATCH_TICKET=ticket)
    return subprocess.call([ROOT / "build/sim" / game, *args], env=env)


def world(base, session, meta, args, server=None, create=None, listing=False):
    major, minor, patch = map(int, meta["version"].split("."))
    def call(action, **fields):
        return api(base, "lobby", dict(session, action=action, game=meta["id"],
                                      version=major << 16 | minor << 8 | patch, **fields))

    if create:
        server = call("worldCreate", text=create)["next"]
    if not server:
        cursor = 0
        while True:
            page = call("worldList", cursor=cursor)
            for item in page["items"]:
                print(item["id"], item.get("online", 0), "/", page["capacity"],
                      item["text"], item.get("nick", "Arclet"))
            cursor = page.get("next")
            if not cursor or not listing:
                break
        if listing:
            return 0
        server = input("Server ID: ")
    ticket = call("worldJoin", code=str(server))["ticket"]
    return launch(base, meta["id"], ticket, args)


def play(base, session, meta, mode, count, args):
    game = meta["id"]
    major, minor, patch = map(int, meta["version"].split("."))
    version = major << 16 | minor << 8 | patch

    def call(action, code="", operation=""):
        return api(base, "lobby", dict(session, action=action, game=game,
                                      version=version, code=code, operation=operation))

    page = call("current")
    if not page.get("lobby"):
        if mode == "resume":
            raise SystemExit("No active room")
        page = call(mode) if mode in ("create", "quick") else call("join", mode)
    room = page["lobby"]
    code = room["code"]
    if (room["game"], room["version"]) != (game, version) or (
            mode not in ("quick", "create", "resume") and mode.lower() != code):
        raise SystemExit("Leave the other lobby in Arclet ID first")
    print("Room", code, flush=True)
    if not room["started"]:
        page = call("ready", code)
    while not page["lobby"]["started"]:
        members = page["items"]
        if room["host"] and len(members) >= count and all(m["state"] == "ready" for m in members):
            page = call("start", code)
            break
        time.sleep(2)
        page = call("current")
        if page.get("lobby", {}).get("code") != code:
            raise SystemExit("Room closed")
    ticket = call("ticket", code, "wasm" if meta.get("server") else "relay")["ticket"]
    return launch(base, game, ticket, args)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("game", type=Path)
    parser.add_argument("--nick", required=True)
    parser.add_argument("--players", type=int, choices=[2, 3, 4], default=2)
    parser.add_argument("--network", default="https://arclet.ostapyrih.com")
    group = parser.add_mutually_exclusive_group()
    group.add_argument("--host", action="store_const", const="create", dest="mode")
    group.add_argument("--join", dest="mode", metavar="CODE")
    group.add_argument("--resume", action="store_const", const="resume", dest="mode")
    group.add_argument("--servers", action="store_true")
    group.add_argument("--server", type=int)
    group.add_argument("--create-server")
    args = parser.parse_args()
    base = args.network.rstrip("/")
    if not base.startswith("https://") and base != "http://127.0.0.1:8787":
        parser.error("Use an HTTPS service")
    if not re.fullmatch("[a-zA-Z0-9_]{3,20}", args.nick):
        parser.error("Invalid nickname")
    meta = json.loads((args.game / "game.json").read_text())
    if not meta.get("server") and not any("match" in meta.get(k, {}).get("features", [])
                                          for k in ("requires", "uses")):
        parser.error("This game has no match support")
    if meta.get("world") and args.mode:
        parser.error("Use --servers, --server ID or --create-server NAME")
    if not meta.get("world") and (args.servers or args.server or args.create_server):
        parser.error("This game has no persistent servers")
    subprocess.run([sys.executable, ROOT / "studio/sim_build.py", args.game], check=True)
    folder = Path.home() / ".arclet" / "studio"
    folder.mkdir(mode=0o700, parents=True, exist_ok=True)
    path = folder / (args.nick.lower() + ".device")
    if not path.exists():
        with path.open("x") as f:
            os.fchmod(f.fileno(), 0o600)
            f.write(secrets.token_hex(32))
    session = dict(device=path.read_text().strip(), slot=0)
    session["token"] = api(base, "login", dict(session, nick=args.nick, password=getpass.getpass()))["token"]
    try:
        if meta.get("world"):
            return world(base, session, meta, ["--window"], args.server, args.create_server, args.servers)
        return play(base, session, meta, args.mode or "quick", args.players, ["--window"])
    finally:
        api(base, "logout", session)


if __name__ == "__main__":
    try:
        sys.exit(main())
    except HTTPError as e:
        sys.exit(f"HTTP {e.code}. Check login, room, game version and Store module.")
    except URLError as e:
        sys.exit(str(e))
