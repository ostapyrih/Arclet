# Native game ABI

Arclet publishes separate versions for OS firmware, the game SDK, the
`.arc` container and the native game function table. The native ABI is
**0.3** (SDK 0.1.11); it is not the firmware version. Until 1.0 the ABI is
not frozen: a new minor may add, remove and reorder `SystemApi` slots and
change payloads, so a package runs only on firmware with exactly its ABI
minor. The loader and Store apply the same rule. Games and apps are rebuilt
with each SDK instead of being kept compatible.

## Layout and data

- `engine/native_abi_layout.h` records every slot's index and signature and
  the payload sizes of the current minor as independent assertions, so a
  header change cannot move a slot by accident. When a new SDK minor is
  pinned, regenerate the slot list with `python3 os/tools/abi_layout.py` and
  review the payload checks by hand. Host pointers are a different size;
  a host simulator is not a native binary-compatibility test.
- Return values, numeric mode/button/capability values, and the negative
  errors declared per API keep their meanings within a minor. `ArcCaps`
  is a borrowed OS snapshot; do not cache it across frames.
- `ArcStrings` has exactly two rows, English then Ukrainian, and
  unknown languages or missing translations fall back to English.
- These entrypoints are for the game task, not IRQs or detached threads.
  Asset/sample/song pointers can remain in use after the call; keep data
  stable for the operation (for sound, until stopped or finished; for a
  registered image or font, until the game exits). Borrowed package resource
  maps, managed game memory, image, surface and font numbers expire on game
  exit, including forced HOME. Copy borrowed metadata if it must remain
  stable and return from `game_main` when exiting.
- Rendering follows PLAN 2.7: a game describes what to draw and never reads
  the finished frame. Sprites are registered once (`gfx_image`) and drawn by
  number; per-pixel work goes into a game surface (`gfx_surface`); effects are
  requested by name (`gfx_effect`); `gfx_pick` answers what is under a point.
  SDK 2D helpers may evolve independently of the table.
- 3D (`r3d_*`, `engine/include/arclet/render3d.h`) goes to a render3d driver:
  a signed module of kind `ARC_KIND_DRIVER`, installed in `/apps` from the
  system catalog and loaded into RAM next to a game whose manifest lists the
  `3d` feature. The engine checks the driver's function
  table (`engine/render3d.cpp`) and closes it before the game's memory goes;
  every driver buffer comes from the game's heap. Without a driver
  `caps()->render3d` is 0 and the calls return `ARC_GFX_EUNSUPPORTED`; a game
  that requires 3D is not started. Textures and meshes are registered once and
  drawn by handle; the game reads neither the 3D frame nor its depth and asks
  `r3d_pick` what is under a point. The driver table has its own version
  (`ARC_R3D_VERSION`), so a driver is updated apart from the OS.
- Which driver: after `ArcSystemManifest` a driver carries an
  `ArcDriverManifest` (`arc_format.h`): what it provides (`ARC_DRIVER_*`) at
  which interface version, the `ARC_HW_*` hardware it needs, and a priority.
  `caps()->hardware` is the board's own `BoardDesc.hardware` plus what the
  kernel finds connected at the time (display, PSRAM, a mounted SD card,
  audio, Wi-Fi, a gamepad). One rule (`os/kernel/loader/driver_pick.h`)
  picks the driver in the kernel and in the Store's install of a 3D game (the
  Drivers screen marks the rest incompatible): the interface and version the
  engine speaks, code for
  the chip, the ABI and the OS (like any package), all of its hardware; then
  the highest priority and the newest version. The portable `soft3d` has
  priority 0, so a driver for an accelerator replaces it where it fits.

## Separate compatibility gates

One rule decides whether a package runs here: `os/kernel/loader/fit.h`.
It needs a segment for this chip, exactly this ABI minor, and an Arclet OS
no older than the package's minimum. A game's minimum is the signed ACMP
record the SDK writes after the last segment (`min_system` there, never below
the SDK's floor); a package without ACMP has no minimum of its own. The
loader applies the rule to every launch and install (Store, Developer
Console builds, USB and Studio test launches), the library lists only what
passes it, and the Store applies it to the catalogue's `abi` and
`min_system`, which the publisher reads from the same bytes. A system app
also carries its own minimum OS and permissions, in an `ArcSystemManifest`
behind `ArcManifest` (`os/system/system_app.h`); `manifest_size` covers both. Architecture, container
format, signature/trust, minimum ABI, display and capabilities remain
separate. Native slices of one package agree on ABI. The public
`system_app` slot returns a borrowed optional privileged interface which
is unavailable to ordinary games. `ArcSystemApi` and `ArcJavaHost`
are separate layout contracts (the retired `ArcUi` slot stays, always NULL); privileged consumers check that the size
covers their last mandatory member and check bounds before optional
members. Their privilege checks and signature requirements do not change
when the game ABI grows.

## Release checklist

CI checks `engine/native_abi_layout.h` against the pinned SDK headers. The
host loader regression refuses the immutable signed SDK 0.1 package
(`os/tests/fixtures/native-abi-0.1`) on both native slices, and checks that
a test-only next minor refuses packages built for the current one. Do not
rebuild or re-sign that package. When changing the ABI, raise
`ARCLET_ABI_MINOR`, rebuild every game and system app, check listing,
installation, normal game exit, save handling and system apps on a board,
and release the SDK and the OS together. 1.0 freezes the ABI and needs a
written compatibility policy first.
