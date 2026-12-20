# Arclet OS development and toolchain

Use installed [Arclet CLI](https://github.com/ostapyrih/Arclet-CLI) for game
development, [SDK](https://github.com/ostapyrih/Arclet-SDK) for the game API,
and optional [Studio](https://github.com/ostapyrih/Arclet-Studio) for game
simulation, USB and profiling. They are separate public projects; none needs
an Arclet OS checkout to make a game. The OS does not ship copies or aliases
of these repositories.

## Prepare a fresh OS checkout

```sh
./arclet bootstrap-toolchain
./arclet verify-toolchain
./arclet test
```

[toolchain.lock.json](../../toolchain.lock.json) names the exact release tags,
ZIP filenames, SHA-256 digests and required members. Bootstrap fetches the
named HTTPS assets without credentials, validates each archive before opening
it, and writes only the listed, hash-checked files under `build/toolchain/`.
No source checkout, floating tag, GitHub token or package install is needed.
A matching prepared cache is reusable offline. To preseed a fresh checkout
without network access, transfer both exact ZIPs and run:

```sh
./arclet bootstrap-toolchain \
  --sdk-file /path/to/arclet-sdk-0.1.2.zip \
  --studio-file /path/to/arclet-studio-os-0.1.2.zip
```

Normal builds verify cached inputs and fail if files are missing or changed;
they never fetch them implicitly. The firmware/Store compile toolchain
(PlatformIO, Xtensa, Python and other system dependencies) is separate. If
upgrading from the old layout, the ignored legacy `vendor/arclet-sdk` and
`vendor/arclet-studio` caches are no longer used.

## OS-specific work stays here

* Firmware packaging, release catalog/keys, J2ME and USB/QEMU board support:
  [`os/tools/`](.) and [`os/port/esp32/emulator.ini`](../port/esp32/emulator.ini).
* Host tests and fixtures that exercise this firmware: [`os/tests/`](../tests).
  The public SDK release supplies its own example games to that test matrix.
* Firmware's C++ simulator entry and local transport: [`os/sim/`](../sim).
  The Studio release supplies shared serial-panel, cloud and simulator helpers.
* Signing keys belong to the OS or Store as before; no keys come from SDK or
  Studio. Local development defaults to `keys/dev.key`. A release still needs
  its existing matching key and certificate. Normal build and simulator paths
  do not sync draft listings. Use CLI's `arclet services .` explicitly.

`./arclet flash`, `release`, `j2me`, `test`, `sim launcher` and
`run --profiles` stay in the OS. Use `./arclet build apps/store` for a signed
bundled package. An independent project uses the standalone CLI and its
`game.json` SDK pin; `./arclet dev` explicitly bridges to the installed CLI.
SDK examples in the verified cache are OS regression targets, not second
editable source copies.

For a pin update, review upstream releases, verify both archive and required
file hashes, update the lock, and exercise fresh online and preseeded offline
builds plus the board CI matrix. Store uses the OS builder and signing APIs;
the Network integration test uses CLI and the pinned SDK header helper.

### Signed Studio system boot

Run `./arclet run --profile kodeck-v05`, `--profile h1`, or
`--profile breadboard-mono`. These profiles use one official Studio S3
firmware. First boot needs network access and Python `cryptography`
to verify and cache the signed factory. A normal boot never invokes PlatformIO.
Subsequent boots use the existing profile flash without fetching firmware or
rewriting it; update the guest from its System Updates screen. Make a backup
before migrating incompatible flash. The graphical panel still needs the
pinned Studio tools; use `--headless` for UART-only operation.

Use `--local-firmware` for explicit PlatformIO developer builds (including
game upload, installed-ID launch, or `--test-build`). It uses separate local
developer flash, or a fresh isolated image for `--test-build`.
