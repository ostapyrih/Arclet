# Launcher

The Arclet OS shell (Phase 3). The home screen is a row of full-screen cards with icons:
Continue (the last game), Games, Store, Arclet Network and Settings. LEFT / RIGHT slide
between them, A opens one. Games are a grid of tiles (each game's initials on its own colour;
a red mark when this console lacks something the game needs); a game's page has Play, Erase
saves and Delete game. Settings: language, volume, brightness, theme on colour screens, About,
factory reset. Store and Arclet Network say "coming soon" until Phases 4–5. English by default,
Ukrainian on choice; the language is asked at first start.

Everything moves a little: cards glide, the grid cursor slides between tiles, screens slide up
into place, the focused card's icon bobs. Icons are drawn with primitives, so they scale from
the 128×64 mono screen to colour.

The launcher is portable. It draws with the same `SystemApi` as games (mono 128×64 or colour
160×120) and talks to the system only through `LauncherHost` (`launcher.h`): the firmware
implements it in `os/kernel/kernel.cpp`, the simulator in `sim/sim_launcher.cpp`.

    python3 studio/sim_build.py launcher
    build/sim/launcher --window            # arrows, Z = A, X = B
    build/sim/launcher --display mono --window
