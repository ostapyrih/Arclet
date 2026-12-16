# OS workspace and game development

Use the installed **`arclet`** for game development, including VS Code. Use
**`./arclet`** in this repository for OS maintenance. The OS does not fetch or
auto-install a different compiler, CLI, SDK, key or emulator from a game. On a
fresh OS checkout, run `./arclet bootstrap-toolchain` before building or testing.
An OS checkout still needs the build dependencies described in the root README.

## Existing game projects

1. Install [Arclet-CLI](https://github.com/ostapyrih/Arclet-CLI) and
   [Arclet-SDK](https://github.com/ostapyrih/Arclet-SDK) in a Python virtual
   environment. These are Git repositories, not PyPI packages.
   For simulation, profiling, USB or QEMU, add
   [Arclet-Studio Core](https://github.com/ostapyrih/Arclet-Studio) to the same
   environment. Core is not a GUI. Its standalone entry is `arclet-studio`.
2. Pin the version you installed, e.g. `"sdk": "0.1.0"`, in the top-level
   `game.json` of an independent project. New projects already include the pin.
   Do not add a pin to OS fixtures: they track this checkout's API and toolchain.
3. In the project's directory, use `arclet build`. The output is
   `build/<id>.arc` **inside that project**. A missing SDK is an error; no
   fallback to an unrelated OS checkout. Use `arclet sim . --frames 90` for
   headless simulation. Native QEMU requires matching developer firmware.
4. Sign in only when needed. Use `arclet services .` for a single draft sync,
   or add `--watch` to keep syncing. Build, sim, run and online no longer start
   draft sync. Set a custom service origin on login and services, not run.
   `arclet upload .` builds a pinned game before uploading. For a bundled OS
   package, pass its existing signed file, e.g. `arclet upload build/games/store.arc`
   from this checkout. Upload is not part of building.

Standalone builds default to `$ARCLET_HOME/keys/dev.key` (normally
`~/.arclet/keys/dev.key`). This does not change the set of keys trusted by
an OS image. Normal signed launches require firmware that trusts that signer.
Do not add private keys to a project, disable verification or modify a signed
package. The existing explicit emulator-only test mode remains separate.

## Routing from this checkout

| Command | Owner |
| --- | --- |
| `./arclet test`, `flash`, `release`, `j2me` | OS only |
| `./arclet run` without a game, `run --profiles`, `sim launcher` | Local OS emulator / simulator |
| `./arclet build`, `sim`, `run` or `online` on an unpinned bundled fixture | Local tools; packages go to the repository's `build/games/` |
| `./arclet run build/games/<id>.arc` | Local OS emulator / USB transport |
| External or SDK-pinned projects, other package paths | Installed CLI and, where needed, Studio Core |
| `./arclet new`, `sdk`, `login`, `logout`, `services`, `upload`, `usb` | Installed CLI |
| `./arclet dev <args>` | Always installed CLI, e.g. `./arclet dev run --profiles` bypasses OS option parsing |

The bridge runs `python3 -I -m arclet_cli` in the active environment, never a
same-named script found on the project path. For a CLI installed separately
(e.g. via pipx), invoke its `arclet` directly. Paths are resolved from the
caller's directory. Fixture roots are `apps/`, `games/`, `sdk/examples/`,
`os/tests/` and `studio/tests/`; symlinks to external projects stay external.

## What still belongs here

* PlatformIO and release CI use `sdk/tools/pio_build_games.py`,
  `build_game.py`, signing utilities and `arcrelease.py` directly. Store CI
  also uses `./arclet build` on bundled projects with explicit signing inputs.
  Those paths resolve to [pinned shared source](../../vendor/README.md) where
  possible. The OS-specific compiler recipe and signing remain in this checkout.
* Host CI compiles the checked-in WASM examples and exercises the local
  simulator, OS loader, signatures, update path and device profiles. Game
  scaffolding belongs to the standalone tools, not firmware CI.
* The in-tree Studio harness boots **this** firmware. The local service header
  generator and Network compatibility imports (`service_sync`, `project_sync`,
  `developer_cli`) remain for build and integration tests. They do not start
  sync during builds. Retire those imports only after their consumers migrate.
