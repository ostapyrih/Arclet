"""Temporary: which code both processors run while the menu stands still."""
import collections, json, os, re, socket, subprocess, sys, threading, time
from pathlib import Path
sys.path.insert(0, "tests")
import menu_smoke
from arclet_studio import console, tools
tools.environment()
rows, end = [], threading.Event()


ELF = sys.argv[2]
BIN = next((Path.home() / ".arclet/studio/tools").glob("**/bin/xtensa-esp32s3-elf-nm")).parent
symbols = {}
for row in subprocess.run([BIN / "xtensa-esp32s3-elf-nm", "-C", ELF], capture_output=True, text=True).stdout.splitlines():
    parts = row.split(" ", 2)
    if len(parts) == 3 and parts[0]:
        symbols[parts[2]] = int(parts[0], 16)


def find(name):
    hits = [k for k in symbols if k.endswith("::" + name) or k == name]
    print("symbol", name, [(k, hex(symbols[k])) for k in hits])
    return symbols[hits[0]]


FRAMES, MERGED, PENDING = find("g_frames"), find("g_merged"), find("g_nav_pending")
CURRENT, SUSPENDED = find("pxCurrentTCBs"), find("uxSchedulerSuspended")
TICKS, WAITER = find("xTickCount"), find("lwip_task$1")


def names(addresses):
    addresses = sorted(addresses)
    out = subprocess.run([BIN / "xtensa-esp32s3-elf-addr2line", "-fCe", ELF, *[hex(a) for a in addresses]],
                         capture_output=True, text=True).stdout.splitlines()
    return {a: f"{out[2 * i][:70]} {out[2 * i + 1].split('/')[-1]}" for i, a in enumerate(addresses)}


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

    def words(at, n):
        text = ask("human-monitor-command", **{"command-line": f"x /{n}xw {at:#x}"}).get("return", "")
        return [int(x, 16) for row in text.splitlines() for x in row.split(":", 1)[-1].split()]
    ask("qmp_capabilities")
    try:
        still, last = 0, None
        while not end.is_set():
            t = time.monotonic()
            values = [(words(a, 1) or [0])[0] for a in (FRAMES, MERGED, PENDING)]
            still = still + 1 if values[0] == last else 0
            last = values[0]
            stack, extra = [], ""
            if still >= 5 and still % 8 == 0 and values[0]:
                tcb = words(CURRENT, 1)[0]
                block = words(tcb, 24)
                name = b"".join(w.to_bytes(4, "little") for w in block[13:17])
                text = ask("human-monitor-command", **{"command-line": "info registers -a"}).get("return", "").split("CPU#")[1]
                regs = {k: re.search(rf"\b{k}=([0-9a-f]+)", text)[1] for k in ("PC", "PS", "INTERRUPT", "INTENABLE", "A00", "A01", "WINDOWBASE", "CCOUNT", "CCOMPARE0")}
                extra = f"cpu0 {name} prio {block[11:13]} suspended {words(SUSPENDED, 2)} ticks {words(TICKS, 1)} {regs}"
                sp = int(regs["A01"], 16)
                waiter = words(WAITER, 1)[0]
                if waiter:
                    top = words(waiter, 1)[0]
                    extra += f"\n      waiter {b''.join(w.to_bytes(4, 'little') for w in words(waiter, 24)[13:17])}\n        "
                    extra += "\n        ".join(list(dict.fromkeys(names({(w & 0x3fffffff) | 0x40000000}).popitem()[1] for w in words(top, 220) if w >> 24 in (0x40, 0x42, 0x80, 0x82, 0xc0, 0xc2)))[:26])
                stack = [int(regs["PC"], 16)] + (words(sp - 16, 260) if 0x3fc80000 <= sp < 0x3fd00000 or 0x3c000000 <= sp < 0x3e000000 else [])
            rows.append((t, time.monotonic() - t, values, stack, extra))
            time.sleep(.01)
    except (OSError, ValueError) as exc:
        print("sampler", repr(exc))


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
print("samples", len(rows), "slowest answers", sorted((round(r[1], 2) for r in rows), reverse=True)[:12])
last = max(a + b for a, b in stops)
began = rows[-1][0] - last


for length, start in sorted(stops, reverse=True)[:1]:
    print(f"== stop {length:.2f} from {start:.2f}")
    previous = None
    for t, cost, values, stack, extra in rows:
        if began + start - .4 < t < began + start + length + .3 and (values[0] != (previous or [None])[0] or stack):
            print(f"  {t - began:7.3f} cost {cost:.3f} frame {values[0]} held {values[1]:x} pending {values[2]:x}")
            previous = values
            if extra:
                print('     ', extra)
            code = [(w & 0x3fffffff) | 0x40000000 for w in stack if w >> 24 in (0x40, 0x42, 0x80, 0x82, 0xc0, 0xc2)]
            if code:
                known = names(set(code))
                print("      " + "\n      ".join(list(dict.fromkeys(known[c] for c in code if "??" not in known[c]))[:3]))
