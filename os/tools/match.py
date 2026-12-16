#!/usr/bin/env python3
"""Build a game and launch a Studio online match with a short-lived seat key."""
import argparse
from concurrent.futures import ThreadPoolExecutor
from contextlib import ExitStack
from hashlib import sha256
from pinned_tools import released_module

Cloud = released_module("studio", "arclet_studio/cloud.py").Cloud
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

ROOT = Path(__file__).resolve().parents[2]


def api(base, op, data):
    request = Request(base + "/api/v1/id/" + op, json.dumps(data).encode(),
                      {"Content-Type": "application/json"})
    with urlopen(request, timeout=12) as result:
        return json.load(result)


def launch(base, game, reply, args):
    host = reply.get("matchHost") or urlparse(base).hostname
    env = dict(os.environ, ARCLET_MATCH_HOST=host, ARCLET_MATCH_TICKET=reply["ticket"])
    return subprocess.call([ROOT / "build/sim" / game, *args], env=env)


def sessions(base, session, meta, args):
    """The game controls its own session. The parent keeps the account token."""
    import socket
    import struct
    major, minor, patch = map(int, meta["version"].split("."))
    version = major << 16 | minor << 8 | patch
    actions = ("", "Create", "Find", "Join", "Resume", "Start", "Invite", "Leave")
    modes = ("", "relay", "wasm")
    def string(b):
        return b.split(b"\0", 1)[0].decode("ascii")

    def exchange(data):
        cursor, action, limit, flags, mode, code, tag, save, nick = struct.unpack("<I4B13s25s25s21s", data[:92])
        if not 1<=action<=23:
            raise ValueError()
        name = ("session"+actions[action] if action<8 else
                ["dataRead","dataWrite","dataDelete","dataList","gameRPC",
                 "current","create","quick","join","ready","start","ticket","leave",
                 "worldList","worldCreate","worldJoin"][action-8])
        request = dict(session, action=name, game=meta["id"], version=version,
                       limit=limit, public=bool(flags & 1), late=bool(flags & 2), cursor=cursor,
                       operation=modes[mode], code=string(code), text=string(tag), detail=string(save), nick=string(nick))
        if action>=13:
            request.update(operation=("wasm" if meta.get("server") else "relay") if action==19 else "")
        elif action>=8:
            request.update(job=cursor if action in (9,10) else 0, operation=data[92:].hex(), limit=1)
        page = api(base, "lobby", request)
        items = page.get("items", [])[:4]
        next_value,code=page.get("next",0),page.get("code","")
        if 13<=action<=20:
            room=page.get("lobby",{})
            next_value=int(room.get("host",False))+2*int(room.get("started",False))
            code=room.get("code","")
        if action==21 and len(page.get("items",[]))>4:
            next_value=items[-1]["id"]
        result = struct.pack("<I13sBB", next_value, code.encode(),
                             len(items), page.get("canCreate", False))
        if action in (8,12):
            raw = bytes.fromhex(page.get("value", ""))
            result = struct.pack("<I13sBB", page.get("next", 0), b"", len(raw), 0)+raw
        for item in items:
            if action==21:
                title=item.get("text") if item.get("nick") else "Official"
                result += struct.pack("<13s25sBBB", str(item["id"]).encode(), title.encode()[:24],
                                      item.get("online",0),page["capacity"],0)
                continue
            if 13<=action<=20:
                result += struct.pack("<13s25sBBB", b"", item["nick"].encode(),item["state"]=="ready",0,0)
                continue
            if action==11:
                result += struct.pack("<13s25sBBB", str(item["id"]).encode(), item["text"].encode(), 0,0,0)
                continue
            result += struct.pack("<13s25sBBB", item["text"].encode(), item.get("status", "").encode(),
                                  item.get("online", 0), item["id"], modes.index(item["state"]))
        host = page.get("matchHost") or urlparse(base).hostname
        return struct.pack("<i184s65s256s", 200, result, page.get("ticket", "").encode(), host.encode())

    parent, child = socket.socketpair(type=socket.SOCK_DGRAM)
    with parent, child:
        fd = child.fileno()
        env = dict(os.environ, ARCLET_SESSION_FD=str(fd))
        with subprocess.Popen([ROOT / "build/sim" / meta["id"], *args], env=env, pass_fds=(fd,)) as proc:
            child.close()
            parent.settimeout(.2)
            while proc.poll() is None:
                try:
                    data = parent.recv(256)
                except socket.timeout:
                    continue
                try:
                    response = exchange(data)
                except HTTPError as e:
                    response = struct.pack("<i", e.code)
                except (ValueError, KeyError, IndexError, OSError, struct.error):
                    response = struct.pack("<i", -1)
                try:
                    parent.send(response)
                except OSError:
                    break
            return proc.wait()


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
    return launch(base, meta["id"], call("worldJoin", code=str(server)), args)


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
    return launch(base, game, call("ticket", code, "wasm" if meta.get("server") else "relay"), args)


def parse_args(argv=None):
    parser = argparse.ArgumentParser(prog="./arclet online", description=__doc__)
    parser.add_argument("game", type=Path)
    parser.add_argument("--nick", required=True, action="append", help="Repeat for additional clients")
    parser.add_argument("--cloud",action="store_true",help="Synchronize saves, including offline games")
    parser.add_argument("--development",action="store_true",help="Local Compose with its own database")
    parser.add_argument("--lag",type=int,default=0,help="Inbound UDP delay in milliseconds")
    parser.add_argument("--loss",type=int,default=0,help="Inbound UDP loss percentage")
    parser.add_argument("--cut",type=int,default=0,help="Disconnect after N seconds")
    parser.add_argument("--stats",action="store_true")
    parser.add_argument("--players", type=int, choices=[2, 3, 4], default=2)
    parser.add_argument("--network", default="https://arclet.ostapyrih.com")
    group = parser.add_mutually_exclusive_group()
    group.add_argument("--in-game",action="store_true",help="Let the game manage rooms or worlds")
    group.add_argument("--host", action="store_const", const="create", dest="mode")
    group.add_argument("--join", dest="mode", metavar="CODE")
    group.add_argument("--resume", action="store_const", const="resume", dest="mode")
    group.add_argument("--servers", action="store_true")
    group.add_argument("--server", type=int)
    group.add_argument("--create-server")
    return parser, parser.parse_args(argv)


def main():
    parser, args = parse_args()
    base = "http://127.0.0.1:8787" if args.development else args.network.rstrip("/")
    if not (0<=args.lag<=5000 and 0<=args.loss<=100 and 0<=args.cut<=86400):
        parser.error("Invalid network simulation parameters")
    os.environ.update(ARCLET_LAG=str(args.lag),ARCLET_LOSS=str(args.loss),ARCLET_CUT=str(args.cut))
    if args.stats:
        os.environ["ARCLET_STATS"]="1"
    if args.cloud:
        os.environ["ARCLET_CLOUD"]="1"
    if not base.startswith("https://") and base != "http://127.0.0.1:8787":
        parser.error("Use an HTTPS service")
    if not all(re.fullmatch("[a-zA-Z0-9_]{3,20}", n) for n in args.nick):
        parser.error("Invalid nickname")
    meta = json.loads((args.game / "game.json").read_text())
    if not re.fullmatch("[a-zA-Z0-9_-]{1,63}",meta["id"]):
        parser.error("Invalid game ID")
    if len(set(n.lower() for n in args.nick))!=len(args.nick) or len(args.nick)>32:
        parser.error("Use up to 32 distinct accounts")
    if not args.cloud and not meta.get("sessions") and not meta.get("server") and not any("match" in meta.get(k, {}).get("features", [])
                                          for k in ("requires", "uses")):
        parser.error("This game has no match support")
    if meta.get("world") and args.mode:
        parser.error("Use --servers, --server ID or --create-server NAME")
    if not meta.get("world") and (args.servers or args.server or args.create_server):
        parser.error("This game has no persistent servers")
    subprocess.run([sys.executable, ROOT / "os/tools/sim_build.py", args.game], check=True)
    folder = Path.home() / ".arclet" / "os/tools"
    if base!="https://arclet.ostapyrih.com":
        folder /= sha256(base.encode()).hexdigest()[:16]
    folder.mkdir(mode=0o700,parents=True,exist_ok=True)

    def launch_client(client):
        session, cloud, params = client
        if meta.get("sessions") or args.in_game or (meta["id"] in ("online-race","pixel-yard","tap-race") and not (args.mode or args.server or args.servers or args.create_server)):
            status = sessions(base,session,meta,params)
        elif meta.get("world"):
            status = world(base,session,meta,params,args.server,args.create_server,args.servers)
        elif meta.get("server") or any("match" in meta.get(k,{}).get("features",[]) for k in ("requires","uses")):
            status = play(base,session,meta,args.mode or "quick",args.players,params)
        else:
            status = subprocess.call([ROOT/"build/sim"/meta["id"],*params])
        if cloud and status==0:
            cloud.upload()
        return status or 0

    with ExitStack() as stack:
        clients = []
        for nick in args.nick:
            path = folder / (nick.lower()+".device")
            if not path.exists():
                with path.open("x") as f:
                    os.fchmod(f.fileno(),0o600)
                    f.write(secrets.token_hex(32))
            session = dict(device=path.read_text().strip(),slot=0)
            password = getpass.getpass(f"{nick} @ {base}: ")
            session["token"] = api(base,"login",dict(session,nick=nick,password=password))["token"]
            stack.callback(api,base,"logout",session)
            directory = folder/nick.lower()/meta["id"]
            cloud = None
            if args.cloud:
                def call(action, account=session, **kw):
                    return api(base,"lobby",dict(account,game=meta["id"],action=action,**kw))
                cloud = Cloud(directory/"cloud",call)
                cloud.before()
                directory = cloud.folder
            directory.mkdir(parents=True,exist_ok=True)
            clients.append((session,cloud,["--window","--saves",str(directory)]))
        with ThreadPoolExecutor(max_workers=len(clients)) as pool:
            return int(any(list(pool.map(launch_client,clients))))


if __name__ == "__main__":
    try:
        sys.exit(main())
    except HTTPError as e:
        sys.exit(f"HTTP {e.code}. Check login, room, game version and Store module.")
    except URLError as e:
        sys.exit(str(e))
