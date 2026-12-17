# Native game ABI

Arclet publishes separate versions for OS firmware, the game SDK, the
`.arc` container and the native game function table. The first frozen
native ABI is **0.1**; it is not the firmware version. An ABI family may
grow only by appending to `SystemApi`. The loader and Store use the same
inclusive minor range within that family. The frozen floor is 0.1, not 0.0.
A package requiring a newer minor is not allowed to start, even if its
firmware minimum and board capabilities otherwise match.

## Stable prefix and data

- Existing names, indices, function signatures, calling convention and
  payload fields cannot move or change meaning. The initial prefix is 85
  slots with size 344 bytes and alignment 4 on supported Xtensa targets
  (with two 16-bit version fields). Host pointers are a different size;
  a host simulator is not a native binary-compatibility test.
- Code may call a newly appended slot only after checking the relevant
  minimum ABI minor. Whether the platform supports or permits the
  service is separate; query its capability/status when applicable.
  Code that needs a new slot must be built and packaged with that
  minimum minor. Do not infer this from `system_version()`, which returns
  the firmware build version as an OS-owned string.
- Return values, numeric mode/button/capability values, and the negative
  errors declared per API retain their meanings. Prefer additive,
  independently negotiated functions over changing meanings. `ArcCaps`
  is a borrowed OS snapshot; check its size before using newly appended
  fields and do not cache it across frames. Do not widen its existing
  flags field. Caller-owned `ArcSaveEntry`, `ArcMemoryStats` and
  `ArcLocal` must not grow in place: use a new structure and function
  with a size argument if a real need arises.
- `ArcStrings` 0.1 has exactly two rows, English then Ukrainian, and
  unknown languages or missing translations fall back to English.
  A language setting change must not change the shape of an installed
  game's strings table. Future multi-language assets need their own
  versioned format, not a larger legacy table.
- These entrypoints are for the game task, not IRQs or detached threads.
  Asset/sample/song pointers can remain in use after the call; keep data
  stable for the operation (for sound, until stopped or finished).
  Borrowed package resource maps and managed game memory expire on game
  exit, including forced HOME. Copy borrowed metadata if it must remain
  stable and return from `game_main` when exiting. For frame buffers use
  the existing present/return contract and do not reuse a buffer the OS
  can still be reading.
- Game-specific rendering, sprites/tilemaps/physics helpers, SDK 2D
  helpers and Jet may evolve independently. They do not imply putting
  their C++ types or internal rendering methods in the OS game table.

## Separate compatibility gates

`min_system` belongs to the signed catalogue; it is not part of an
installed native package's `ArcManifest`. Only a system app carries its own
minimum OS and permissions, in an `ArcSystemManifest` behind `ArcManifest`
(`os/system/system_app.h`); `manifest_size` covers both. Architecture, container
format, signature/trust, minimum ABI, display and capabilities remain
separate. Native slices of one package agree on ABI. The public
`system_app` slot returns a borrowed optional privileged interface which
is unavailable to ordinary games. `ArcSystemApi` and `ArcJavaHost`
are separate layout contracts (the retired `ArcUi` slot stays, always NULL); privileged consumers check that the size
covers their last mandatory member and check bounds before optional
members. Their privilege checks and signature requirements do not change
when the game ABI grows.

## Release checklist

Check the compiled attributes of every frozen slot and the data
contracts, not just `sizeof`. CI checks the independently recorded 0.1
prefix in `engine/native_abi_0_1.h`; the host loader regression also
accepts the immutable signed SDK 0.1 package from both native slices,
against today's loader and a test-only future ABI with one appended
slot. Do not rebuild its package under test, re-sign release packages
to change their ABI number, or change the old parser's architecture or
signature rules. When intentionally extending the ABI, verify old signed
packages on native ESP32/S3 (physical boards or real firmware emulation),
verify newer requirements are refused by older firmware, and check
listing/installation, normal game exit, save handling and system apps.
A new major/family requires a deliberate release decision and explicit
compatibility plan. Partially supported future functionality must remain
optional, not masquerade as an existing capability.
