# ABI 1.0: where the work stands (branch `abi-1.0`)

Work in progress across the `abi-1.0` branches of Arclet, Arclet-SDK, Arclet-Studio,
Arclet-CLI, Arclet-Store and Arclet-Network. Nothing is merged or released. The contract
is `os/abi-1.0.md`; the checklist is `os/abi-1.0-checklist.md`.

## Works

- SDK 0.2.0 candidate: entry `__arc_entry(const ArcHost *)`, interface tables, the
  requirements manifest (format 1, 356 bytes), the shared admission rule (Python and C
  agree on all 85 fixture cases). SDK unit tests and C++ tests pass.
- Arclet pins the local SDK 0.2.0 candidate (`toolchain.lock.json`); rebuild it with
  `python -m arclet_sdk.release . --out DIR` in the SDK branch and pin it again.
- Firmware: `pio run -e breadboard-mono` builds (Flash 95.6%, 1 504 423 B).
- System apps build and pack with the system interface (`run_apps` passes).
- Simulator: Settings runs on mono and colour; in Studio, Firefly Hollow (SDK example)
  runs on a 128x64 mono panel and a 320x240 colour panel from one build.
- Passing host tests: tools, ed25519, admission, hid, background, app_bridge, update,
  system_ui, settings, apps, mipi_dma, j2me.

## Left

- Port the host tests still on the 0.x API: loader, game_memory, frame_timing, frame_api,
  r3d (contract game), profiles, java_icon, network, cloud_database, store, launcher,
  plus `run_sim_games.py`.
- Not run: firmware on a board, other board environments (kodeck-v05 etc.).
- Store: tests still use 0.x package fixtures.
- Network: Go code changed without a local Go toolchain; not compiled. Its tests still
  use 0.x fixtures and removed identifiers, so the image build (`go test`) will fail until
  they are ported. Do not merge to main before that: a push to main deploys production.
- CLI: `arclet inspect` and upload read the new manifest; not tested end to end.
- Docs: SDK api.md, compatibility-wire.md, Arclet-Docs.
- Releases: SDK 0.2.0, Arclet OS 0.2.0, Studio, CLI, then Store and Network, only on the
  owner's word.
