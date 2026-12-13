# Launcher

The Arclet OS shell (Phase 3). The home screen is a row of full-screen cards with icons:
Continue (the active player’s last game), Games, Store, Arclet Network, Settings, Players and
Add over Wi-Fi (when available). LEFT / RIGHT slide
between them, A opens one. Games are a grid of tiles (each game's initials on its own colour;
a red mark when this console lacks something the game needs); a game's page has Play, Erase
saves and Delete game. Store lists the catalog with Install / Update / Installed for each game,
a game's page with its description and what this console lacks, and a download progress bar;
the list stays readable offline. Settings: language, volume, brightness, theme on colour
screens, Wi-Fi (network list and an on-screen keyboard), System update, About, factory reset.
Arclet Network opens Arclet ID for the active player. Players → Arclet ID opens the same menu. English by default,
Ukrainian on choice; the language is asked at first start.

Players lets you create up to four local profiles, switch players or rename the current
player. Enter a unique name of up to 12 characters with the on-screen keyboard. The
first player keeps pre-upgrade saves. With multiple players, choose one at boot.
Games are shared. Erase saves affects only the active player, while deleting the game
keeps everyone's saves. Factory reset removes all players and saves.

Everything moves a little: cards glide, the grid cursor slides between tiles, screens slide up
into place, the focused card's icon bobs. Icons are drawn with primitives, so they scale from
the 128×64 mono screen to colour.

The launcher is portable. It draws with the same `SystemApi` as games (mono 128×64 or colour
160×120) and talks to the system only through `LauncherHost` (`launcher.h`): the firmware
implements it in `os/kernel/kernel.cpp`, the simulator in `sim/sim_launcher.cpp`.

    python3 studio/sim_build.py launcher
    build/sim/launcher --window            # arrows, Z = A, X = B
    build/sim/launcher --display mono --window

Reuse the same `--saves DIR` to test the player picker across simulator restarts.
The launcher simulator logs game launches. Standalone game simulations still use
their own `--saves DIR`.

## Arclet ID

Connect to Wi-Fi and choose Network. Register or sign in with the keyboard,
or choose Use browser, scan the QR code, and enter the five-minute code at
https://arclet.ostapyrih.com/id/. Press A to check, then confirm the nickname
on the device.
When registering directly, write down both halves of the recovery code in order.
Recovery rotates the code and signs out other sessions. Email is optional.
Sign-out keeps the association between the local slot and its Arclet ID.
The first linked account owns the console. Local play and saves still work offline.

Studio's full firmware emulator uses Arclet Studio NAT. The launcher-only
simulator uses a synthetic account when ARCLET_SIM_NETWORK=online.
Never enter real credentials in the stub or copy emulator images to other players.
