# J2ME on Arclet (spec Phase 6.5)

Arclet has an experimental J2ME runtime for a subset of CLDC 1.1 and MIDP 2.0. The runtime
is a signed system app (`j2me.arc`, GPL-3.0-or-later). Opening a Java game offers to
install the runtime from the catalog if it is missing. When connected, the launcher
refreshes the signed catalog before starting a Java game and offers a compatible
newer runtime. Choose Play or press B to keep the installed version. If the check or
download fails, the installed runtime remains usable. Gameplay works offline.

## Try it on the breadboard

Run `pio run -e breadboard-mono -t upload`, then let Arclet finish booting.
To load a game, run this from the repository root (replace the serial port as needed):

```sh
./arclet j2me path/to/game.jar --env breadboard-mono --port /dev/cu.usbserial-0001
```

The installer needs a JDK, a C++17 compiler, and pyserial (included with PlatformIO). Close
the serial monitor and leave the console in the launcher. To build the
bundled Rock Rain example first:

```sh
PYTHONPATH=sdk/tools python3 -c 'import j2me; j2me.build_tools()'
python3 apps/j2me/samples/rockrain/build.py build/j2me/lib build/j2me/rockrain.jar
./arclet j2me build/j2me/rockrain.jar --env breadboard-mono --port /dev/cu.usbserial-0001
```

Open **Rock Rain** in the console's game library. Press A to start and use Left/Right to dodge
the rocks. The installer adds the game to the library or replaces the same suite, leaving
other games and saves in place. Use `--no-flash` to build the `.j2p` package locally.

`python3 apps/j2me/tests/run_j2me.py` runs the parser and VM tests with sanitizers, compares Java
program output against a desktop JVM, and runs Rock Rain from its JAR with scripted keys and
a PNG screenshot.

## Where it lives

- The Store serves the signed package for the console's chip. The interpreter and MIDP
  natives execute from the inactive slot under the same lease as the game image.
  `os/kernel/j2me.cpp` runs them with the selected suite's save identity.
- `apps/j2me/vm/`: the portable core (C++17, no ESP-IDF): jar reader, class converter,
  interpreter, heap and the Java class library natives. `apps/j2me/midp/` contains the graphics
  and PNG code. The system app and headless tests build the same interpreter.
- The class library is written in Java where it can be (`java.util.Vector`, `Hashtable`,
  `StringBuffer`...), compiled by `javac` at build time and converted like a game; natives in
  C++ do the rest (`String`, `Object`, `System`, `Graphics`, `Image`...).

JARs need a manifest with a `MIDlet-1` entry. Both installers link each JAR with the Arclet
class library before uploading it.

The CLDC `Calendar` subset reads UTC date and time fields and supports `Date` round trips.
`Calendar.getInstance()`, `Date()` and `System.currentTimeMillis()` start from the console's
SNTP-set system clock and advance with monotonic time during the game. A clock correction
applies on the next launch so it cannot shift timers in a running game. If the console has
not synchronized its clock, or an older OS does not supply it, Java retains the uptime fallback.

**Display compatibility:** all MIDlets use the same `Graphics`, font, clipping and
frame presentation rules. Implement missing APIs or device capabilities in the
runtime; do not select drawing behavior by suite name, vendor, main class,
asset name or recognizable pixels. Use `Nokia-MIDlet-Original-Display-Size`
when declared (up to 1024 pixels per dimension). MIDP does not require games to
declare a resolution: without one the board's normal Java canvas is used, unless
a virtual phone screen was selected at conversion (`./arclet j2me GAME.jar --screen 128x128`).
Fit the complete game frame
to the physical display, preserving its aspect ratio.

## Where converted games live

The converted image must be one contiguous, memory-mapped piece of flash; littlefs files are
not contiguous, and a 4 MB board has no free flash for a new partition
(1.5 + 1.5 MB system slots, 960 KiB shared storage).

**The installed game lives under `games/` on Flash or SD; the inactive system slot is only a launch cache.**
The USB installer requires the [developer serial boot flag](../../os/README.md#developer-serial-commands-115200-baud);
pass `--dev-boot` to reset and enable it in the same connection.
It sends the versioned `.j2p` package without accessing flash directly.

- **Install:** store a compressed, prepared game file in the same `games/` folder
  as native titles. The `.j2p` header contains its format version, stable game ID, expanded
  size and CRC. The library scans these files regardless of the cache contents.
  Keeping just the original JAR would require a Java linker on the console or the phone
  to be present again after an update; the current firmware has no on-device importer.
- **Launch:** for J2ME, reuse a matching verified image in the spare slot. On a miss,
  stream-decompress the installed file in bounded chunks into the slot, verify it, then
  publish the cache header last and map the image. A power loss only invalidates the cache.
  Emulators that can read ordinary files need not use this slot at all.
- **System update:** may overwrite the launch cache. Installed games remain in `games/`
  and saves in the player’s save folder. Once the new firmware confirms itself, the next launch restores
  a compatible image locally, without Wi-Fi or another upload. A future incompatible
  runtime format needs an explicit migration or reimport, not silent removal of the title.
- **Capacity:** budget the compressed installation against free space on the selected volume and the
  expanded image against the slot space below the runtime cache. Code and read-only data
  each occupy whole 64 KiB mapping pages at the top of the slot. The loader compares and
  replaces sectors from the verified `.arc` before each launch. Gravity Defied uses 111,778 bytes in `games/` before
  filesystem overhead, and expands to 417,296 bytes. Blocks are independently compressed
  so the console only needs two 8 KiB buffers to restore the image. An existing legacy
  USB game is copied over on boot if there is space; reinstalling it over USB produces
  the smaller compressed package.

The bootloader does not care what is in the inactive slot: it boots only the slot `otadata`
names, and checks its image.

## Import through Arclet ID

Select a linked console at https://arclet.ostapyrih.com/id/ and open Java ME import.
The browser prepares a JAR locally with automatic or custom screen dimensions.
A prepared J2P keeps its original screen profile. Only the J2P goes to the server.
Guest requests need the owner's approval. The console downloads an approved
package on its home screen, checks its suite ID and installs it through the same
streaming validator as USB. The server discards it on completion or after 24 hours.
The console no longer runs an HTTP listener. The QR code is for Arclet ID pairing.

Regenerate the converter with `python3 sdk/tools/build_j2me_web.py` using
Emscripten 4.0.23 and a JDK. Copy the three outputs to Arclet-Network/web/java.
USB installation and offline launch with the runtime installed remain available.

## Install-time conversion

On install the host translates a JAR into an Arclet image. Running a game needs no class-file
parsing or constant-pool lookups:

1. Read the JAR (our own ZIP reader and inflate) and its manifest.
2. Parse every class; resolve the constant pool against the game and the system library:
   field references become slot offsets, method references become direct method numbers or
   vtable indexes, class references become class numbers, strings are interned once.
3. Lay out objects (field offsets, instance sizes) and build vtables and interface tables.
4. Rewrite bytecode into our own instruction set ("quickened"): typed, with resolved operands,
   no constant-pool indirection.
5. Write one read-only, position-independent image: classes, methods, code, constants,
   strings, and resources. Supported PNGs are also decoded by the converter, so
   `Image.createImage(String)` can draw immutable pixels straight from mapped flash.
   Images created from byte arrays, streams, or mutable pixel buffers still use RAM.

At run time the image is read in place from flash (memory-mapped), so RAM holds only the
game's objects, stacks and its frame buffer. This is what lets games run without PSRAM.

Later, measured first: compiling hot methods to Xtensa code in exec RAM (a template
compiler) on top of the quickened bytecode.

## Screens and pixel formats

The current runtime draws in RGB332. On mono it uses a 128×64 canvas and dithers to the
display; on colour it caps the canvas at 240×240. The following phone-sized canvases and
display-specific formats are a future design:

A game draws to its own frame buffer at the size it asks for (`Canvas.getWidth/Height`, we
report 128x128, 176x208 or 240x320 by its `.jad` / manifest hints and the console's screen).
The buffer format depends on the console:

| Console | Buffer | 176x208 costs |
| --- | --- | --- |
| mono 128x64 | 4-bit grey | 18 KB |
| colour, no PSRAM | 8-bit (6x6x6 cube + greys, like the engine's 256 mode) | 36 KB |
| colour with PSRAM | RGB565 | 72 KB |

`getRGB`/`drawRGB` convert at the call. Images are stored in the same format, so drawing is a
copy. The frame is scaled to the screen; on mono screens it is scaled and dithered to 128x64
automatically (the game is shown whole; a zoom mode that follows the centre is a later option).

## Java heap and allocation failures

- The object heap uses multiple free regions of byte-addressable RAM, keeping a reserve for
  native buffers, saves and thread stacks. It takes the largest spans first, without
  reserving and freeing a temporary buffer in the middle of a span. On PSRAM-equipped
  systems the runtime can use up to 4 MiB of external RAM for the Java heap.
  Each Java object fits in one region. Objects
  have an 8-byte header and use a non-moving mark-sweep collector. File streams read
  directly from the linked image without copying whole JAR entries onto the Java heap.
- Java threads are green threads inside the interpreter (games use `Thread` for the loop):
  switched every N instructions and on `sleep`/`wait`; one native task.
- A failed Java allocation throws `OutOfMemoryError`. The VM keeps one instance rooted
  so it can deliver the exception even on a full heap. If the game does not catch it,
  the launcher explains the RAM shortage in the selected language.

## Input

The d-pad maps to the MIDP directions and A maps to `FIRE`. B, L1 and START map to the
left soft key; R1 and SELECT map to the right soft key. X and Y map to `*` and `#`.

## Status

- Done: jar reader with our own inflate, class parser; the system library in Java
  (`apps/j2me/lib`: java.lang, java.util, java.io, ~1300 lines, natives in `vm/natives.cpp`);
  the linker (`vm/link.cpp`: classes, fields and methods to numbers, vtables, quickened
  bytecode); the interpreter (`vm/vm.cpp`) with green threads, monitors, wait/notify,
  exceptions, class initialisation and a mark-sweep collector (conservative on stacks,
  exact on objects). `tests/run_j2me.py` runs Java programs on it and compares the output
  with the real JVM line by line (arithmetic edge cases, objects, strings, collections,
  exceptions, threads, a 64 KB heap that must be collected).
- Done: a flat flash image, USB installer, library launch, input and display integration, and
  a basic MIDP layer (`Canvas`, `GameCanvas`, graphics, PNG, fonts and timers). Basic
  `RecordStore` persists named stores and records in Arclet saves, with a 4 KiB encoded
  quota per game per player. RMS shares the native save layout on the storage volume.
  Player one keeps `/saves/<id>.sav`, with separate directories `/saves2` through
  `/saves4` for the other players. The runtime commits the `rms` named save
  atomically on each successful RMS write.
  A suite with the same `MIDlet-Vendor` and `MIDlet-Name` keeps its save across JAR
  updates.
  The tests verify reads after a second VM starts.
- Still planned: Wi-Fi install, a persistent multi-game JAR library, audio and broader
  phone API coverage.

## Order of work

1. Jar reader + inflate, class file parser, host tests with classes compiled by `javac`.
2. Converter and image format; interpreter for CLDC 1.1 bytecode with green threads and GC;
   `java.lang`, `java.util`, `java.io` subset. Runs in the simulator.
3. MIDP for games: `Canvas`, `GameCanvas`, `Graphics`, `Image` (PNG), `Font`, keys,
   `RecordStore` on Arclet saves, `Timer`. First real game in the simulator.
4. The system app on the console: install flow, flash-mapped images, mono conversion.
5. Nokia UI API, sound (tones, then MIDI), `List`/`Form`/`Alert`, per-game key map.
