"""Build, launch and profile a game on an emulated ESP32 or a USB console."""
import argparse
from contextlib import contextmanager, ExitStack
import fcntl
import os
from pathlib import Path
from typing import NamedTuple
import select
import shutil
import socket
import struct
import subprocess
import sys
import tempfile
import termios
import time
import tty

ROOT = Path(__file__).resolve().parents[2]
TOOLS = ROOT / "os/tools"
sys.path.insert(0, str(TOOLS))
from local_project import game_id


class Profile(NamedTuple):
    env: str
    machine: str
    flash_mb: int
    description: str
    boot_profile: int = 0

    @property
    def build_dir(self):
        return ROOT / ".pio/studio-build" / self.env


PROFILES = {
    "breadboard-mono": Profile("studio-s3", "esp32s3", 16, "Studio S3, Mono OLED 128x64", 2),
    "breadboard-color": Profile("studio-breadboard-color", "esp32", 4, "WROOM-32, 520 KiB SRAM, no PSRAM, color 128x64"),
    "h1": Profile("studio-s3", "esp32s3", 16, "Studio S3, H1 color 320x240", 1),
    "kodeck-v05": Profile("studio-s3", "esp32s3", 16, "Studio S3, Kodeck color 320x240", 0),
    "esp32": Profile("studio-esp32", "esp32", 4, "Original Studio color 160x120"),
}
DEFAULT_PROFILE = "breadboard-mono"


@contextmanager
def console(port):
    import serial
    with serial.Serial(port=None, baudrate=115200, timeout=0.2, write_timeout=5) as conn:
        conn.port = port
        conn.dtr = conn.rts = False
        conn.open()
        yield conn


def find_qemu():
    search_path = os.pathsep.join((os.environ.get("PATH", ""), str(ROOT / "build/studio/bin")))
    binary = shutil.which(os.environ.get("ARCLET_QEMU", "qemu-system-xtensa"), path=search_path)
    if not binary:
        raise ValueError("Install Espressif QEMU for Xtensa and set ARCLET_QEMU to qemu-system-xtensa.")
    return binary


def build_emulator(profile):
    binary = find_qemu()
    # PlatformIO environments share the ESP-IDF managed_components and
    # generated firmware assets, even though each has its own build directory.
    folder = ROOT / "build/studio"
    folder.mkdir(parents=True, exist_ok=True)
    with (folder / "firmware-build.lock").open("a") as lock:
        fcntl.flock(lock, fcntl.LOCK_EX)
        subprocess.run(["pio", "run", "-c", "os/port/esp32/emulator.ini", "-e", profile.env],
                       cwd=ROOT, env=dict(os.environ, ARCLET_RELEASE="0"), check=True)
    return binary


class QemuConsole:
    """Line-oriented UART over QEMU stdio; keep partial lines across timeouts."""
    def __init__(self, process):
        self.process = process
        self.buffer = bytearray()

    def readline(self):
        while b"\n" not in self.buffer:
            pipe = self.process.stdout
            if not select.select([pipe], [], [], 0.2)[0]:
                return b""
            chunk = os.read(pipe.fileno(), 8192)
            if not chunk:
                raise ValueError("QEMU closed its UART.")
            self.buffer.extend(chunk)
        line, _, rest = self.buffer.partition(b"\n")
        self.buffer = rest
        return bytes(line) + b"\n"

    def write(self, data):
        self.process.stdin.write(data)
        self.process.stdin.flush()


@contextmanager
def emulator(binary, headless, name, profile, monitor=None, isolated=False, *, filesystem=None, icount=False,
             sd_card=None, battery=None, audio=None, local_firmware=False):
    if filesystem is not None and not isolated:
        raise ValueError("A seeded filesystem requires isolated emulator flash.")
    folder = ROOT / "build/studio"
    folder.mkdir(parents=True, exist_ok=True)
    capacity = profile.flash_mb << 20
    with ExitStack() as stack:
        if isolated:
            folder = Path(stack.enter_context(tempfile.TemporaryDirectory(prefix="arclet-test-")))
        suffix = "-local" if local_firmware and not isolated else ""
        flash = folder / f"{name}{suffix}.bin"
        lock = stack.enter_context(flash.with_suffix(".lock").open("a"))
        try:
            fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except BlockingIOError:
            raise ValueError("The Studio emulator is already running.") from None
        from studio_factory import atomic_write, check_layout, official_factory
        if filesystem is not None and not local_firmware:
            raise ValueError("Filesystem fixtures require explicit local developer firmware.")
        if not local_firmware and profile.env != "studio-s3":
            raise ValueError(f"{name} has no signed Studio S3 factory. Use --local-firmware for a developer build.")
        if flash.exists() and not local_firmware:
            if not check_layout(flash):
                raise ValueError(f"{flash} has a legacy or invalid layout. Back up and migrate it first; "
                                 "the existing flash and its saves were not changed.")
        elif not flash.exists():
            if local_firmware:
                factory = (profile.build_dir / "firmware.factory.bin").read_bytes()
            else:
                factory = official_factory(ROOT / "build/studio/factories", ROOT / "keys/project.pub")
            system_b = 0x310000 if profile.machine == "esp32s3" else 0x190000
            if not 0x10000 < len(factory) <= capacity or local_firmware and len(factory) > system_b:
                raise ValueError(f"Invalid emulator factory image for {name}.")
            image = bytearray(b"\xff" * capacity)
            image[:len(factory)] = factory
            if filesystem is not None:
                offset, contents = filesystem
                if offset < system_b or offset + len(contents) > capacity:
                    raise ValueError("The filesystem does not fit in emulator flash.")
                image[offset:offset + len(contents)] = contents
            atomic_write(flash, image)
        else:
            # This path is opt-in and uses the separate -local.bin image.
            # Preserve developer saves while refreshing the developer OS.
            factory = (profile.build_dir / "firmware.factory.bin").read_bytes()
            system_b = 0x310000 if profile.machine == "esp32s3" else 0x190000
            if (flash.stat().st_size != capacity or not 0x10000 < len(factory) <= system_b):
                raise ValueError(f"Invalid developer flash layout: {flash}")
            with flash.open("r+b") as image:
                image.seek(0x8000)
                if image.read(4096) != factory[0x8000:0x9000]:
                    raise ValueError(f"Back up and migrate the developer flash {flash} first.")
                image.seek(0)
                image.write(factory[:0x9000])
                image.seek(0xe000)
                image.write(factory[0xe000:])
        args = [binary, "-M", profile.machine, "-monitor", "none", "-serial", "stdio",
                 "-nic", "none" if isolated else "user,model=open_eth",
                "-drive", f"file={flash},if=mtd,format=raw", "-no-reboot"]
        if isolated and icount:
            args += ["-icount", "shift=3,sleep=off"]
        # Interactive default leaves icount off: ESP timers follow elapsed host time while the VM runs.
        # Desktop scheduling can starve one vCPU past the timer-group watchdog
        # deadline. Suppress that peripheral in QEMU, not in board firmware.
        args += ["-global", f"driver=timer.{profile.machine}.timg,property=wdt_disable,value=true"]
        if profile.machine == "esp32s3":
            efuse = flash.with_suffix(".efuse")
            if not efuse.exists():
                data = bytearray(1024)
                data[64] = 1  # S3 factory ADC calibration version in BLK2
                efuse.write_bytes(data)
            args += ["-m", "8M", "-global", "ssi_psram.is_octal=true",
                     "-drive", f"file={efuse},if=none,format=raw,id=efuse",
                     "-global", "driver=nvram.esp32s3.efuse,property=drive,value=efuse"]
        if headless:
            args += ["-display", "none"]
        fds = []
        if monitor:
            args += ["-chardev", f"socket,id=studio,fd={monitor.fileno()}", "-mon", "chardev=studio,mode=control"]
            fds.append(monitor.fileno())
        if profile.env == "studio-s3":
            # Matches studio_peripherals.h. Load just beyond the visible framebuffer.
            config = 0x41430000 | (profile.boot_profile << 12) | (0xff if battery is None else battery)
            if sd_card is not None:
                try:
                    with sd_card.open("xb") as image:
                        image.truncate(64 << 20)
                except FileExistsError:
                    if not sd_card.is_file():
                        raise ValueError(f"SD image must be a regular file: {sd_card}") from None
                config |= 1 << 8
                filename = str(sd_card.resolve()).replace(",", ",,")
                args += ["-drive", f"file={filename},if=sd,format=raw"]
            if audio is not None:
                config |= 1 << 10
                args += ["-chardev", f"socket,id=pcm,fd={audio.fileno()}", "-serial", "chardev:pcm"]
                fds.append(audio.fileno())
            args += ["-device", f"loader,addr=0x20030000,data={config:#x},data-len=4"]
            epoch = int(time.time())
            if 1_700_000_000 < epoch < 4_102_444_800:
                clock = (0x41525443 << 32) | epoch
                args += ["-device", f"loader,addr=0x20030008,data={clock:#x},data-len=8,data-be=off"]
        proc = stack.enter_context(subprocess.Popen(args, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                                    bufsize=0, pass_fds=tuple(fds)))
        if monitor:
            monitor.close()
        if audio is not None:
            audio.close()
        conn = QemuConsole(proc)
        try:
            yield conn, proc
        finally:
            if proc.poll() is None:
                proc.terminate()
            proc.wait()


def studio_reply(conn, proc, timeout=20):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        if proc and proc.poll() is not None:
            raise ValueError("QEMU exited before launch.")
        line = conn.readline()
        if b"[studio] " in line:
            return line.split(b"[studio] ", 1)[1].strip()
        if b"Guru Meditation Error" in line or b"assert failed:" in line:
            raise ValueError(line.decode(errors="replace").strip())
        if line and not line.startswith(b"[profile]"):
            print(line.decode(errors="replace").rstrip(), flush=True)
    raise ValueError("No Studio reply. Use current developer firmware, the correct USB port and a free serial console.")


def deploy(conn, proc, package, installed=None, expected_board=None, pressure=False, local_key=None):
    ready = studio_reply(conn, proc, 90 if proc else 30).split()
    if len(ready) != 2 or ready[0] != b"ready":
        raise ValueError(f"Unexpected Studio greeting: {ready!r}")
    if expected_board and ready[1] != expected_board.encode():
        raise ValueError(f"Expected {expected_board} firmware, got {ready[1].decode(errors='replace')}.")
    prefix = b"arc:" if ready[1] == b"heltec-v3" else b""
    if pressure:
        conn.write(b"~")
        deadline = time.monotonic() + 30
        while time.monotonic() < deadline:
            line = conn.readline()
            if b"[probe] pressure ready" in line:
                break
            if b"pressure failed" in line:
                raise RuntimeError("Radio pressure unavailable")
        else:
            raise TimeoutError("Radio pressure not acknowledged")
    if installed:
        conn.write(prefix + b"I" + installed.encode("ascii") + b"\n")
    else:
        key_arg = b" " + local_key.hex().encode("ascii") if local_key else b""
        conn.write(prefix + b"T%d" % len(package) + key_arg + b"\n")
    offset = 0
    while offset < len(package):
        reply = studio_reply(conn, proc)
        fields = reply.split()
        if len(fields) != 3 or fields[0] != b"send" or int(fields[1]) != offset:
            raise ValueError(f"Upload refused: {reply.decode(errors='replace')}")
        count = int(fields[2])
        if not 0 < count <= min(512, len(package) - offset):
            raise ValueError("Invalid upload chunk length.")
        conn.write(package[offset:offset + count])
        offset += count
    reply = studio_reply(conn, proc, 45)
    if not reply.startswith(b"launch "):
        raise ValueError(f"Game was not launched: {reply.decode(errors='replace')}")
    print(f"{ready[1].decode()}: {reply.decode()} (live profiler)", flush=True)
    return prefix


def play(conn, proc, prefix, resolve, profile=None):
    print("Terminal controls: U/D/L/R, A/B, Q = HOME. Ctrl-C ends the session.", flush=True)
    extended = b"XY12345678FHTGJ;IK"
    enabled = b""
    if profile == "h1":
        enabled = extended
        print("H1: X/Y, 1/2=L1/R1, 3/4=L2/R2, 5/6=Start/Select, 7/8=L3/R3;"
              " F/H/T/G=left stick, J/;/I/K=right stick.", flush=True)
    elif profile == "kodeck-v05":
        enabled = b"XY12FHTG"
        print("Kodeck: X/Y, 1/2=L/R; F/H/T/G also moves the stick.", flush=True)
    with ExitStack() as stack:
        keyboard = sys.stdin.isatty()
        if keyboard:
            attrs = termios.tcgetattr(sys.stdin)
            stack.callback(termios.tcsetattr, sys.stdin, termios.TCSADRAIN, attrs)
            tty.setcbreak(sys.stdin)
        try:
            while not proc or proc.poll() is None:
                if keyboard and select.select([sys.stdin], [], [], 0)[0]:
                    key = os.read(sys.stdin.fileno(), 1).upper()
                    if key in (b"U", b"D", b"L", b"R", b"A", b"B", b"Q"):
                        conn.write(prefix + (b"q" if key == b"Q" else key))
                    elif key and key in enabled:
                        conn.write(bytes([0x86 + extended.index(key)]))
                line = conn.readline().decode(errors="replace").strip()
                if not line:
                    continue
                print(line, flush=True)
                if resolve and " native_alloc " in line and " pc=" in line:
                    print("  " + " <- ".join(resolve(pc) for pc in line.split(" pc=")[1].split(",")), flush=True)
                if line.startswith("[studio] exit "):
                    return int(line.split()[-1])
                if "Guru Meditation Error" in line or line.startswith("assert failed:"):
                    raise ValueError(line)
            raise ValueError("QEMU closed.")
        except KeyboardInterrupt:
            if not proc or proc.poll() is None:
                conn.write(prefix + b"q" + prefix + b"O")
            raise


def test_package(package):
    # Studio's developer firmware can load an unsigned ordinary game. Only
    # remove the signing envelope; leave all tested code and metadata intact.
    if len(package) < 284 or package[:4] != b"ACL0":
        raise ValueError("Expected an Arclet game package.")
    manifest, size, table, count = struct.unpack_from("<4I", package, 8)
    if (manifest != 28 or size != 256 or table != manifest + size or not 1 <= count <= 4
            or table + count*32 > len(package) or package[table-4:table] != b"\0"*4):
        raise ValueError("Private testing requires an ordinary Arclet game.")
    end = table + count*32
    for i in range(count):
        start, text, data, _, _, relocs = struct.unpack_from("<6I", package, table+i*32+8)
        if start != end or not text:
            raise ValueError("Invalid game segment.")
        end = (start + text + data + 4*relocs + 3) & ~3
        if end > len(package):
            raise ValueError("Truncated game segment.")
    trailer = package[end:]
    if (not trailer or len(trailer) == 72 and trailer.startswith(b"ARSG")
            or len(trailer) == 200 and trailer.startswith(b"ARCC") and trailer[128:132] == b"ARSG"):
        return package[:end]
    raise ValueError("Invalid game signature envelope.")


def find_local_key(package, explicit=None):
    if len(package) < 72 or package[-72:-68] != b"ARSG":
        if explicit:
            raise ValueError("--local-key applies to a directly signed game")
        return None
    home = Path(os.environ.get("ARCLET_HOME", str(Path.home() / ".arclet")))
    paths = [explicit] if explicit else [home / "keys/dev.pub", ROOT / "keys/dev.pub"]
    for path in paths:
        if path.suffix != ".pub" or not path.is_file():
            continue
        try:
            key = bytes.fromhex(path.read_text().strip())
        except (ValueError, UnicodeError):
            if explicit:
                raise ValueError("Expected a 32-byte hexadecimal public key (.pub), not a signing key")
            continue
        if len(key) == 32 and key[:4] == package[-68:-64]:
            return key
    if explicit:
        raise ValueError("Public key does not match the game package")
    return None


def parse_args(argv=None):
    parser = argparse.ArgumentParser(prog="./arclet run", description=__doc__)
    parser.add_argument("game", nargs="?", type=Path, help="Game source directory or built .arc")
    parser.add_argument("--installed", metavar="ID", help="Launch an existing library ID, including an installed MIDlet")
    parser.add_argument("--port", help="Run on this USB serial device instead of QEMU")
    parser.add_argument("--local-key", type=Path, help="Public .pub key for this USB game, if not the default developer key")
    parser.add_argument("--devices", action="store_true", help="List serial devices and exit")
    parser.add_argument("--profiles", action="store_true", help="List emulator boards and exit")
    parser.add_argument("--profile", choices=PROFILES, help=f"Emulator board (default: {DEFAULT_PROFILE})")
    parser.add_argument("--headless", action="store_true", help="QEMU without a display window")
    parser.add_argument("--local-firmware", action="store_true",
                        help="Explicitly build developer firmware with PlatformIO in separate flash")
    parser.add_argument("--test-build", action="store_true", help="Test a downloaded game in fresh offline Studio flash")
    parser.add_argument("--sd-card", metavar="IMAGE", type=Path, help="Kodeck: mount a FAT image or create a 64 MiB card")
    parser.add_argument("--battery", metavar="PERCENT", type=int, help="Kodeck: set battery level (default: 80)")
    parser.add_argument("--mute", action="store_true", help="Kodeck: disable audio playback")
    parser.add_argument("--elf", type=Path, help="Resolve native allocation PCs with matching firmware ELF")
    return parser, parser.parse_args(argv)


def ensure_serial(parser):
    try:
        import serial  # noqa: F401
    except ImportError:
        python = Path.home() / ".platformio/penv/bin/python"
        if python.is_file() and str(python) != sys.executable:
            os.execv(python, [str(python), __file__, *sys.argv[1:]])
        parser.error("Install pyserial in the Python environment.")


def main():
    parser, args = parse_args()
    if args.profiles:
        for name, profile in PROFILES.items():
            print(f"{name:17} {profile.machine}, {profile.flash_mb} MiB flash: {profile.description}")
        return 0
    if args.port and args.profile:
        parser.error("--profile selects an emulator; --port selects a physical board.")
    if args.port or args.devices:
        ensure_serial(parser)
    if args.devices:
        from serial.tools.list_ports import comports
        for port in sorted(comports()):
            print(f"{port.device}\t{port.description}")
        return 0
    system = not args.game and not args.installed
    if args.game and args.installed or args.port and (args.headless or system):
        parser.error("Specify a game or --installed ID; --headless applies only to the emulator.")
    if args.local_key and (not args.port or not args.game):
        parser.error("--local-key needs a game package and a USB port")
    if args.installed and any(c not in "abcdefghijklmnopqrstuvwxyz0123456789-_" for c in args.installed):
        parser.error("Invalid library ID.")
    path = args.game
    if path and not path.is_dir() and not (path.is_file() and path.suffix == ".arc"):
        parser.error("Expected a game project directory or an .arc package.")
    if args.test_build and (not path or not path.is_file() or args.port):
        parser.error("--test-build requires an .arc file and runs in the Studio emulator.")
    name = args.profile or DEFAULT_PROFILE
    profile = PROFILES[name]
    if args.port and args.local_firmware:
        parser.error("--local-firmware applies only to the emulator.")
    if not args.port and not args.local_firmware and (not system or profile.env != "studio-s3"):
        parser.error("Use --local-firmware for developer game uploads, installed-ID launch, or legacy emulator profiles.")
    kodeck = name == "kodeck-v05"
    if not kodeck and (args.sd_card is not None or args.battery is not None or args.mute):
        parser.error("--sd-card, --battery and --mute require --profile kodeck-v05.")
    if args.battery is not None and not 0 <= args.battery <= 100:
        parser.error("--battery must be between 0 and 100.")
    if args.test_build and args.sd_card is not None:
        parser.error("--test-build uses isolated storage and cannot attach an SD image.")
    if path and path.is_dir():
        subprocess.run([sys.executable, TOOLS / "build_game.py", path.resolve()], check=True)
        path = ROOT / "build/games" / (game_id(path) + ".arc")
    package = path.read_bytes() if path else b""
    if args.test_build:
        package = test_package(package)
    if path and not package:
        parser.error("Empty game package.")
    local_key = find_local_key(package, args.local_key) if args.port and path else None
    binary = None if args.port else (build_emulator(profile) if args.local_firmware else find_qemu())
    with ExitStack() as stack:
        if args.port:
            from devconsole import boot
            conn = stack.enter_context(console(args.port))
            proc = None
            boot(conn)
        else:
            monitor = None
            audio = None
            battery = args.battery if args.battery is not None else (80 if kodeck else None)
            if kodeck and not (args.headless or args.mute or args.test_build):
                from system_window import build_panel
                playback, audio = socket.socketpair()
                with playback:
                    stack.enter_context(audio)
                    stack.enter_context(subprocess.Popen([build_panel(), "--audio"], stdin=playback))
                    # Close the guest end before waiting for the player on any startup failure.
                    stack.callback(audio.close)
            if system and not args.headless:
                from system_window import show_system
                host, monitor = socket.socketpair()
                stack.enter_context(host)
                stack.enter_context(monitor)
            conn, proc = stack.enter_context(emulator(
                binary, args.headless or system, name, profile, monitor, args.test_build,
                sd_card=args.sd_card, battery=battery, audio=audio, local_firmware=args.local_firmware))
            if system:
                ready = studio_reply(conn, proc, 90)
                if ready != b"ready " + profile.env.encode():
                    raise ValueError(f"Unexpected Studio greeting: {ready!r}; existing flash was not replaced. "
                                     "Check its Studio target and back it up before migrating.")
                if monitor is not None:
                    return show_system(host, conn, proc, name)
                return play(conn, proc, b"", None, name)
        from devconsole import symbolizer
        elf = args.elf or (profile.build_dir / "firmware.elf" if proc else None)
        resolve = symbolizer(elf, parser) if elf else None
        prefix = deploy(conn, proc, package, args.installed, profile.env if proc else None, local_key=local_key)
        return play(conn, proc, prefix, resolve, name if proc else None)


if __name__ == "__main__":
    try:
        sys.exit(main())
    except KeyboardInterrupt:
        sys.exit(130)
    except (OSError, ValueError, subprocess.CalledProcessError) as e:
        sys.exit(str(e))
