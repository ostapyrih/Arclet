# Arclet Studio

Desktop tools for making Arclet games. Today: the simulator. Later: a GUI around it
(asset preview, input recording, profiling).

| Path | What |
| --- | --- |
| `simulator/` | runs a game on macOS / Linux on the same engine as the console |
| `sim_build.py` | builds one game for the simulator: `build/sim/<id>` |
| `tests/run_sim_games.py` | CI smoke test: games, SDK examples and apps on both display types |

```bash
./arclet sim sdk/examples/engine-demo --window              # window, keyboard, sound
build/sim/engine-demo --frames 300 --snap 60 --out shots     # headless: deterministic frames for CI
```

The window needs SDL2 (`sdl2-config` on PATH, in `~/.local/bin`, or from Homebrew); without it the
simulator builds headless only. All options: [sdk/docs/en/simulator.md](../sdk/docs/en/simulator.md).
To populate the simulated launcher's library, set `ARCLET_SIM_GAMES` to a directory of `.arc` files.
