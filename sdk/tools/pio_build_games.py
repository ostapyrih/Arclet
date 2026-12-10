# PlatformIO pre-build hook: rebuild every games/<id>/ into build/games/<id>.arc
import os
import subprocess
import sys

Import("env")  # noqa: F821  (provided by PlatformIO)

root = env.subst("$PROJECT_DIR")  # noqa: F821
games = os.path.join(root, "games")
for gid in sorted(os.listdir(games)):
    if os.path.isdir(os.path.join(games, gid)):
        subprocess.run([sys.executable, os.path.join(root, "sdk", "tools", "build_game.py"),
                        os.path.join(games, gid)], check=True)
