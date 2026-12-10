# Launcher

The Arclet OS system menu (Phase 3): status bar, Library (play, delete a game, delete its saves),
Continue, Settings (language, volume, brightness, theme on colour screens, factory reset) and
About. English by default, Ukrainian on choice; the language is asked at first start.

The launcher is portable. It draws with the same `SystemApi` as games (mono 128×64 or colour
160×120) and talks to the system only through `LauncherHost` (`launcher.h`): the firmware
implements it in `os/kernel/kernel.cpp`, the simulator in `sim/sim_launcher.cpp`.

    python3 studio/sim_build.py launcher
    build/sim/launcher --window            # arrows, Z = A, X = B
