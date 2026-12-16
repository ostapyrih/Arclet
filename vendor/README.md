# Pinned SDK and Studio sources for Arclet OS

SDK and Studio are developed in their own repositories. This OS checkout
contains only a source lock and compatibility paths, not a second SDK/Studio
source tree. A fresh checkout prepares a cache once:

```sh
./arclet bootstrap-toolchain
./arclet verify-toolchain
```

Bootstrap fetches the exact commit from each public GitHub repository, extracts
only the files named in [the lock](arclet-toolchain.lock.json), and checks each
SHA-256 before using it. It doesn't execute dependency code, use GitHub
credentials, or fetch a branch/tag. It changes no files outside the ignored
`vendor/arclet-sdk/` and `vendor/arclet-studio/` caches. Already prepared,
verified caches are a no-op, with no network. With local authorized Git clones
containing the locked commits, you can prepare a new checkout entirely offline:

```sh
./arclet bootstrap-toolchain --sdk ../Arclet-SDK --studio ../Arclet-Studio
```

The cache is readable, normal source. Historical paths (e.g. `sdk/include`
and `studio/simulator/image_out.cpp`) are relative links into it. Filesystems
must support symlinks. Firmware builds verify the lock before building or
reading signing keys. The OS entrypoint verifies before bundled builds and
simulation. CI and Store publishing each bootstrap before building, including
the signing jobs. Toolchain dependencies such as PlatformIO must also be
installed before a fully offline firmware build.

## Updating

Review upstream changes in SDK or Studio first; do not make split fixes
in alias paths. Update the exact commit and individual file SHA-256s together.
Re-bootstrap, run `./arclet test` and build every board. The lock includes the
sources' public origins to document the initial migration. This includes the
offline SDK service-header generator, derived from the OS's original code.
The optional `./arclet verify-toolchain --public-history` checks the initial
copies against that public baseline (needs its object in this checkout).

## What stays in firmware

* The OS compiler/link recipe (`sdk/tools/build_game.py`) still handles J2ME
  VM sources/libraries, OS vendored ports, and produces per-chip and combined
  packages with the original firmware signing inputs. Its shared C/C++ SDK,
  linker script and asset tools use pinned sources. The standalone compiler's
  per-project signing and pin semantics are not interchangeable with this recipe.
* The in-tree board/QEMU launch, USB diagnostics, pressure tests and the
  launcher simulator exercise this checkout's firmware and C++ engine. They
  share pinned Studio helpers, not Studio Core's prebuilt-firmware defaults.
  SDK examples remain fixtures for CI, host tests, ABI and network; there is no
  redundant game template.
* Compatibility imports for Network's integration tests remain until that
  workflow migrates to the standalone CLI; service header generation is from
  the SDK and reads no account credentials.
