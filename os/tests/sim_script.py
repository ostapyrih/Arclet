"""Drives a simulator build by controller: presses, pictures, and what it printed."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[2]
tmp = Path(tempfile.mkdtemp())
KEYS = ["1234567890", "qwertyuiop", "asdfghjkl'", "zxcvbnm-_."]


def build(source):
    subprocess.run([sys.executable, ROOT / "os/tools/sim_build.py", source], check=True, stdout=subprocess.DEVNULL)


class Script:
    """Presses, each held for two frames, and the frames to keep as pictures."""
    def __init__(self, app, prefix):
        self.sim, self.prefix = ROOT / "build/sim" / app, prefix
        self.frame, self.lines, self.snaps = 10, [], []

    def press(self, buttons):
        for button in buttons.split():
            self.lines += [f"{self.frame} {button}", f"{self.frame + 2} -"]
            self.frame += 6
        return self

    def tap(self, x, y):
        """A finger on this pixel of the panel."""
        self.lines += [f"{self.frame} @{x},{y}", f"{self.frame + 3} -"]
        return self.wait(8)

    def drag(self, x, y, to_x, to_y, steps=8):
        for i in range(steps + 1):
            self.lines.append(f"{self.frame + i} @{x + (to_x - x) * i // steps},{y + (to_y - y) * i // steps}")
        self.lines.append(f"{self.frame + steps + 1} -")
        return self.wait(steps + 6)

    def type(self, text):
        """Types on the system's keyboard, which has just opened, and confirms."""
        x, y = 0, 1
        for letter in text:
            row = next(i for i, keys in enumerate(KEYS) if letter in keys)
            column = KEYS[row].index(letter)
            self.press(("DOWN " if row > y else "UP ") * abs(row - y) + ("RIGHT " if column > x else "LEFT ") * abs(column - x) + "A")
            x, y = column, row
        return self.press("DOWN " * (4 - y) + "RIGHT " * (4 - x // 2) + "A")

    def wait(self, frames):
        self.frame += frames
        return self

    def snap(self):
        self.wait(2).snaps.append(self.frame)
        return self.wait(2)

    def run(self, display, lang="en", frames=None, expect=0, saves=None, touch=False, **env):
        """What it printed, and the pictures. saves: a directory to keep between runs."""
        (tmp / "in.txt").write_text("\n".join(self.lines) + "\n")
        out = tmp / f"out-{display}"
        cmd = [self.sim, "--display", display, "--lang", lang, "--frames", str(frames or self.frame + 30), "--input",
               tmp / "in.txt", "--saves", saves or tempfile.mkdtemp(dir=tmp), "--out", out]
        if touch:
            cmd.append("--touch")
        if self.snaps:
            cmd += ["--snap", ",".join(map(str, self.snaps))]
        r = subprocess.run(list(map(str, cmd)), capture_output=True, text=True, timeout=120,
                           env=dict(os.environ, ARCLET_SIM_LANG="1" if lang == "uk" else "0", **env))
        said = [line.split(self.prefix, 1)[1] for line in r.stdout.splitlines() if self.prefix in line]
        if r.returncode != expect:
            sys.exit(f"exit code {r.returncode}\n{r.stdout}\n{r.stderr}")
        return said, [(out / f"frame_{n:05}.png").read_bytes() for n in self.snaps]


def check(what, actual, wanted):
    if actual != wanted:
        sys.exit(f"FAIL {what}: expected {wanted!r}, got {actual!r}")
    print(f"ok   {what}")
