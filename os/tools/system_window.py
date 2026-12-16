"""Feed the native display from QEMU's RGB565 video RAM over a local FIFO."""
import json
import os
from pathlib import Path
from pinned_tools import ROOT, STUDIO
import select
import shlex
import shutil
import subprocess
import sys
import tempfile


def build_panel():
    source = STUDIO / "panel.cpp"
    binary = ROOT / "build/studio/bin/arclet-panel"
    if binary.is_file() and binary.stat().st_mtime_ns >= source.stat().st_mtime_ns:
        return binary
    config = shutil.which("sdl2-config")
    if not config:
        raise ValueError("Install the SDL2 development package (sdl2-config) for the Studio display.")
    flags = shlex.split(subprocess.check_output([config, "--cflags", "--libs"], text=True))
    binary.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=binary.parent) as folder:
        out = Path(folder) / binary.name
        subprocess.run(["c++", "-std=c++17", "-O2", source, "-o", out, "-lSDL2_test", *flags], check=True)
        out.replace(binary)
    return binary


def show_system(host, console, proc, profile):
    binary = build_panel()
    w, h = {"esp32": (160, 120), "h1": (320, 240), "kodeck-v05": (320, 240)}.get(profile, (128, 64))
    host.settimeout(5)
    with tempfile.TemporaryDirectory(prefix="arclet-panel-") as folder, host.makefile("rwb") as qmp:
        fifo = Path(folder) / "pixels"
        os.mkfifo(fifo, 0o600)

        def command(name, **arguments):
            qmp.write(json.dumps({"execute": name, "arguments": arguments}).encode() + b"\n")
            qmp.flush()
            while True:
                reply = json.loads(qmp.readline())
                if "error" in reply:
                    raise ValueError(reply["error"]["desc"])
                if "return" in reply:
                    return

        if "QMP" not in json.loads(qmp.readline()):
            raise ValueError("No display monitor from QEMU.")
        command("qmp_capabilities")
        args = [binary, profile, str(w), str(h), fifo]
        # A final pmemsave can race the user closing the window. Keep its
        # nonblocking read end alive so QEMU never waits for a FIFO to open.
        guard = os.open(fifo, os.O_RDONLY | os.O_NONBLOCK)
        with os.fdopen(guard, "rb"), subprocess.Popen(args, stdout=subprocess.PIPE, bufsize=0) as window:
            try:
                while window.poll() is None and proc.poll() is None:
                    ready, _, _ = select.select([window.stdout, proc.stdout], [], [], 0.2)
                    if proc.stdout in ready:
                        sys.stdout.buffer.write(os.read(proc.stdout.fileno(), 8192))
                        sys.stdout.flush()
                    if window.stdout in ready:
                        for key in os.read(window.stdout.fileno(), 256):
                            if key == 0:
                                command("pmemsave", val=0x20000000, size=w*h*2, filename=str(fifo))
                            else:
                                console.write(bytes([key]))
                return window.wait() if proc.poll() is None else proc.returncode
            finally:
                if window.poll() is None:
                    window.terminate()
