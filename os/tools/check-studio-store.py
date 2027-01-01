#!/usr/bin/env python3
"""Install and start every game of the live catalog on an emulated console.

Boots one Studio image with an empty flash. On the S3 consoles it opens the Store from the
launcher and installs the first page of the catalog with the buttons, as a player does; that
needs open Internet access in QEMU. The emulated ESP32 has no network: there the published
modules arrive over UART, and the console checks their signature before it installs them."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import socket
import subprocess
import tempfile
import threading
import time
import urllib.request

CATALOG = "https://ostapyrih.github.io/Arclet-Store/v1/"
# QEMU machine, flash size, boot configuration (S3 only)
CONSOLES = {"kodeck": ("esp32s3", 16 << 20, 0x41430000), "mono": ("esp32s3", 16 << 20, 0x41432000),
            "esp32": ("esp32", 4 << 20, None)}


def fetch(url):
    with urllib.request.urlopen(url, timeout=30) as reply:
        return reply.read()


def games():
    """The current revision and the IDs in the order the Store lists them."""
    revision = json.loads(fetch(CATALOG + "index.json"))["revision"]
    return revision, [g["id"] for g in json.loads(fetch(f"{CATALOG}{revision}/pages/1.json"))["games"]]


def published(revision, name, target):
    """The signed module the catalog offers a console of this target."""
    entry = json.loads(fetch(f"{CATALOG}{revision}/games/{name}.json"))["game"]["targets"][target]
    data = fetch(entry["url"])
    if len(data) != entry["size"] or hashlib.sha512(data).hexdigest() != entry["sha512"]:
        raise RuntimeError(f"{name}: the file does not match the catalog")
    return data


class Console:
    def __init__(self, qemu, factory, name, work, network):
        machine, size, config = CONSOLES[name]
        flash, image = work / "flash.bin", factory.read_bytes()
        flash.write_bytes(image + b"\xff" * (size - len(image)))
        command = [qemu, "-M", machine, "-nic", f"user,model=open_eth{network}", "-display", "none",
                   "-monitor", f"unix:{work}/monitor,server,nowait", "-serial", "stdio", "-no-reboot",
                   "-drive", f"file={flash},if=mtd,format=raw",
                   "-global", f"driver=timer.{machine}.timg,property=wdt_disable,value=true"]
        if config is not None:
            fuse = bytearray(1024)
            fuse[64] = 1  # Studio's S3 factory ADC calibration setting.
            (work / "efuse.bin").write_bytes(fuse)
            command += ["-m", "8M", "-global", "ssi_psram.is_octal=true",
                        "-drive", f"file={work}/efuse.bin,if=none,format=raw,id=efuse",
                        "-global", "driver=nvram.esp32s3.efuse,property=drive,value=efuse",
                        "-device", f"loader,addr=0x20030000,data=0x{config:x},data-len=4"]
        self.work, self.command = work, command
        self.log, self.seen, self.began = bytearray(), 0, time.monotonic()
        self.start()

    def start(self):
        self.process = subprocess.Popen(self.command, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                        stderr=subprocess.STDOUT)
        self.reader = threading.Thread(target=self.read, daemon=True)
        self.reader.start()

    def read(self):
        while chunk := os.read(self.process.stdout.fileno(), 8192):
            self.log.extend(chunk)

    def wait(self, *marks, timeout=90):
        """The first of the marks printed after the previous one."""
        end = time.monotonic() + timeout
        while time.monotonic() < end:
            found = [(at, m) for m in marks if (at := self.log.find(m.encode(), self.seen)) >= 0]
            if found:
                at, mark = min(found)
                self.seen = at + len(mark)
                if "send" not in mark:
                    print(f"{time.monotonic() - self.began:6.1f} s  {mark}", flush=True)
                return mark
            if b"Guru Meditation" in self.log or b"assert failed" in self.log or self.process.poll() is not None:
                raise RuntimeError("the console crashed")
            time.sleep(.1)
        raise RuntimeError("no " + " or ".join(map(repr, marks)))

    def send(self, text):
        os.write(self.process.stdin.fileno(), text.encode())

    def press(self, keys, pause=1.0):
        for key in keys:
            self.send(key)
            time.sleep(pause)

    def shot(self, out, name):
        from PIL import Image
        with socket.socket(socket.AF_UNIX) as monitor:
            monitor.connect(f"{self.work}/monitor")
            monitor.sendall(f"screendump {self.work}/{name}.ppm\n".encode())
            time.sleep(1)
        try:
            Image.open(self.work / f"{name}.ppm").save(out / f"{name}.png")
        except OSError as error:
            print(f"no screenshot {name}: {error}")


def play(console, out, name):
    console.wait("loaded in")
    time.sleep(6)
    console.shot(out, f"{name}-game")
    console.press("q")
    console.wait("[loader] game exited with code")
    console.wait("after unload")
    time.sleep(2)


def check(console, out, names):
    console.wait("[studio] ready ")
    console.wait("[net] connected to")
    console.wait("stage=sntp_ready", "[net] time from Arclet Network")
    time.sleep(3)
    console.press("AAADA", 3)  # a new console: language, Wi-Fi, time zone, no Arclet ID
    console.shot(out, "home")
    console.press("RA", 3)
    console.shot(out, "get-store")
    console.press("A")  # "Install this app?"
    console.wait("[store] installed store ", timeout=240)
    time.sleep(3)
    console.press("A")  # "is installed"
    console.wait("[launcher] start store")
    console.wait("loaded in")
    time.sleep(25)
    console.shot(out, "store")
    for i, name in enumerate(names):
        if i:
            console.press("D")
        console.press("A", 10)
        console.shot(out, f"{name}-page")
        console.press("A")
        console.wait(f"[store] downloading {name} ", timeout=60)
        if console.wait(f"[store] installed {name} ", "[store] install failed", timeout=240).endswith("failed"):
            time.sleep(1)
            raise RuntimeError(f"{name} was not installed")
        time.sleep(8)  # the notice follows a refresh of the page
        console.press("A", 8)  # "is installed"
        console.press("B", 3)
    console.shot(out, "installed")
    console.press("q", 3)
    for name in names:
        console.send(f"I{name}\n")
        console.wait(f"[launcher] start {name}")
        play(console, out, name)
    console.shot(out, "end")


def check_uploads(console, out, revision, names):
    packages = {name: published(revision, name, "esp32") for name in names}
    console.wait("[studio] ready ")
    console.wait("[net] connected to")
    time.sleep(3)
    console.press("AAADA", 3)  # a new console: language, Wi-Fi, time zone, no Arclet ID
    for name, data in packages.items():
        console.send(f"T{len(data)}\n")
        for offset in range(0, len(data), 256):
            console.wait(f"[studio] send {offset} ", timeout=20)
            os.write(console.process.stdin.fileno(), data[offset:offset + 256])
        if console.wait(f"[launcher] start {name}", "[studio] rejected").endswith("rejected"):
            time.sleep(1)
            raise RuntimeError(f"{name} was rejected")
        play(console, out, name)
    console.shot(out, "end")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--qemu", required=True)
    parser.add_argument("--factory", type=Path, required=True)
    parser.add_argument("--console", choices=CONSOLES, required=True)
    parser.add_argument("--out", type=Path, required=True, help="folder for the log and screenshots")
    parser.add_argument("--offline", action="store_true", help="only boot, without a network")
    args = parser.parse_args()
    args.out.mkdir(parents=True, exist_ok=True)
    revision, names = (None, []) if args.offline else games()
    print("catalog:", ", ".join(names))
    with tempfile.TemporaryDirectory(prefix="store-") as work:
        console = Console(args.qemu, args.factory, args.console, Path(work), ",restrict=on" if args.offline or args.console == "esp32" else "")
        try:
            if args.offline:
                console.wait("[studio] ready ")
                time.sleep(3)
                console.press("A", 3)
                console.press("R")
                console.shot(args.out, "home")
            elif args.console == "esp32":
                check_uploads(console, args.out, revision, names)
            else:
                check(console, args.out, names)
            print(f"Verified {args.console}: {len(names)} games installed and started.")
        except RuntimeError as error:
            console.shot(args.out, "failure")
            raise SystemExit(f"{args.console}: {error}\n" + console.log[-6000:].decode("utf-8", "replace"))
        finally:
            console.process.kill()
            console.process.wait()
            (args.out / "console.log").write_bytes(console.log)


if __name__ == "__main__":
    main()
