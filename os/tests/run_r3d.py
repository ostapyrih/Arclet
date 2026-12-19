"""3D through the render3d driver: the contract game, the two SDK examples, the OBJ importer,
and the signed soft3d driver package."""
from pathlib import Path
import re
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[2]
EXAMPLES = "build/toolchain/sdk/sdk/examples"


def run(*args, expected=0):
    proc = subprocess.run(args, cwd=ROOT, text=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    if proc.returncode != expected:
        raise RuntimeError(f"{' '.join(map(str, args))}: exit {proc.returncode}\n{proc.stdout[-4000:]}")
    return proc.stdout


def frames(log, count=120):
    assert f"exit code 0 after {count} frames" in log, log[-2000:]
    return re.findall(r"frame [0-9]+ hash ([a-f0-9]+)", log)


def main():
    log = run(sys.executable, "os/tools/sim_build.py", "os/tests/r3d-contract")
    log = run(ROOT / "build/sim/r3d-contract", "--display", "color", "--frames", "2", "--heap-kib", "256")
    assert "3D contract passed" in log, log
    print("r3d: handles, frame order, pick, shadows, effects and steady memory passed")

    with tempfile.TemporaryDirectory() as out:
        # The importer: deterministic output, relative indices, a clear error.
        demo = ROOT / EXAMPLES / "crystal-lab"
        result = Path(out, "crystal.h")
        importer = "build/toolchain/sdk/sdk/tools/obj3d.py"
        run(sys.executable, importer, demo / "assets/crystal.obj", result, "--materials", demo / "assets/crystal.json",
            "--namespace", "crystal", "--scale", "24")
        assert result.read_bytes() == (demo / "crystal.h").read_bytes(), "crystal.h is not what obj3d.py makes"
        obj = Path(out, "negative.obj")
        obj.write_text("v 0 0 0\nv 0 1 0\nv 1 0 0\nf -3 -2 -1\n")
        run(sys.executable, importer, obj, result)
        obj.write_text("v 0 0 0\nf 0 1 1\n")
        assert "OBJ index zero" in run(sys.executable, importer, obj, result, expected=1)
        print("r3d: OBJ import is deterministic and checks its input")

        options = ("--display", "color", "--frames", "120", "--snap", "1,20,120", "--out", out)
        run(sys.executable, "os/tools/sim_build.py", f"{EXAMPLES}/sunset-circuit")
        track = ROOT / "build/sim/sunset-circuit"
        baseline = frames(run(track, *options))
        assert len(set(baseline)) == 3, baseline
        assert frames(run(track, *options)) == baseline, "the same run draws other frames"
        assert frames(run(track, *options, "--heap-kib", "64", "--psram-kib", "8192")) == baseline
        controls = Path(out, "drive.txt")
        controls.write_text("1 A+RIGHT\n20 -\n50 B\n80 -\n")
        driven = frames(run(track, *options, "--input", controls))
        assert driven[1] != baseline[1] and driven[2] != baseline[2]
        assert "needs a colour display with the 3D driver" in run(track, "--display", "mono", "--frames", "2")
        assert "not enough memory" in run(track, "--display", "color", "--heap-kib", "80", "--frames", "2", expected=1)
        print("r3d: Sunset Circuit is deterministic, interactive, runs from PSRAM and refuses mono and low memory")

        run(sys.executable, "os/tools/sim_build.py", f"{EXAMPLES}/crystal-lab")
        lab = ROOT / "build/sim/crystal-lab"
        normal = frames(run(lab, *options))
        controls.write_text("4 A\n8 -\n12 B\n16 -\n")
        toggled = frames(run(lab, *options, "--input", controls))
        assert normal[0] == toggled[0] and normal[1:] != toggled[1:]
        print("r3d: Crystal Lab animates and switches filtering and shadows")

    if "--native" in sys.argv[1:]:
        print(run(sys.executable, "os/tools/build_game.py", "drivers/soft3d").strip().splitlines()[-1])
        for game in ("os/tests/r3d-contract", f"{EXAMPLES}/crystal-lab", f"{EXAMPLES}/sunset-circuit"):
            print(run(sys.executable, "os/tools/build_game.py", game).strip().splitlines()[-1])


if __name__ == "__main__":
    main()
