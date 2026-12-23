"""Temporary: which code both processors run while the menu stands still."""
import collections, json, os, re, socket, subprocess, sys, threading, time
from pathlib import Path
sys.path.insert(0, "tests")
import menu_smoke
from arclet_studio import console, tools
tools.environment()
rows, end = [], threading.Event()


def sample():
    path = "/tmp/probe.sock"
    while not end.is_set():
        try:
            link = socket.socket(socket.AF_UNIX); link.connect(path); break
        except OSError:
            link.close(); time.sleep(.05)
    file = link.makefile("rwb")
    file.readline()

    def ask(name, **a):
        file.write(json.dumps(dict(execute=name, arguments=a)).encode() + b"\n"); file.flush()
        while True:
            reply = json.loads(file.readline())
            if "return" in reply or "error" in reply:
                return reply
    ask("qmp_capabilities")
    try:
        while not end.is_set():
            t = time.monotonic()
            text = ask("human-monitor-command", **{"command-line": "info registers -a"}).get("return", "")
            cpus = []
            for part in text.split("CPU#")[1:]:
                pc = re.search(r"PC=([0-9a-f]+)", part); a0 = re.search(r"\bA00=([0-9a-f]+)", part)
                ps = re.search(r"\bPS=([0-9a-f]+)", part)
                cpus.append((pc and pc[1], a0 and a0[1], ps and ps[1]))
            rows.append((t, time.monotonic() - t, cpus, text if len(rows) < 1 else ""))
            time.sleep(.02)
    except (OSError, ValueError) as exc:
        print("sampler", exc)


stops = []
original = menu_smoke.max if hasattr(menu_smoke, "max") else max
menu_smoke.max = lambda s: (stops.extend(s), original(s))[1]
real = time.monotonic
thread = threading.Thread(target=sample); thread.start()
starts = []
enter = console.session


def session(params, emit):
    return enter(params, emit)


base = {}
class Clock:
    monotonic = staticmethod(time.monotonic); sleep = staticmethod(time.sleep)
menu_smoke.measure(sys.argv[1])
end.set(); thread.join()
print(rows[0][3][:1500])
print("samples", len(rows), "slowest answers", sorted((round(r[1], 2) for r in rows), reverse=True)[:12])
# Times in `stops` count from the first picture loop: align by the end of the last stop.
last = max(a + b for a, b in stops)
began = rows[-1][0] - last
elf = sys.argv[2]
tool = next(Path.home().glob(".arclet/studio/tools/**/bin/xtensa-esp*-elf-addr2line"), None)
print("addr2line", tool)


def names(addresses):
    addresses = sorted(addresses)
    out = subprocess.run([tool, "-fCe", elf, *["0x" + a for a in addresses]], capture_output=True, text=True).stdout.splitlines()
    return {a: f"{out[2 * i]} {out[2 * i + 1].split('/')[-1]}" for i, a in enumerate(addresses)}


def ret(a0):
    return a0 and f"{(int(a0, 16) & 0x3fffffff) | 0x40000000:08x}"


for length, start in sorted(stops, reverse=True)[:4]:
    inside = [r for r in rows if began + start - .3 < r[0] < began + start + length + .3]
    known = names({x for r in inside for c in r[2] for x in (c[0], ret(c[1])) if x})
    print(f"== stop {length:.2f} from {start:.2f}, samples {len(inside)}")
    for cpu in range(2):
        seen = collections.Counter((known.get(r[2][cpu][0]), known.get(ret(r[2][cpu][1])), r[2][cpu][2]) for r in inside if len(r[2]) > cpu)
        print(f" cpu {cpu}")
        for (pc, back, ps), n in seen.most_common(12):
            print(f"  {n:4} {pc} <- {back} ps={ps}")
