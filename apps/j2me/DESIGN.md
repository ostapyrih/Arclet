# J2ME on Arclet (spec Phase 6.5)

Arclet has an experimental J2ME runtime for a subset of CLDC 1.1 and MIDP 2.0. The runtime
is part of the firmware (GPL-3.0-or-later, like `apps/`).

## Try it on the breadboard

Run `pio run -e breadboard-mono -t upload`, then let Arclet finish booting.
To load a game, run this from the repository root (replace the serial port as needed):

```sh
./arclet j2me path/to/game.jar --env breadboard-mono --port /dev/cu.usbserial-0001
```

The installer needs a JDK, a C++17 compiler, and PlatformIO's ESP flashing tools. To build the
bundled Rock Rain example first:

```sh
PYTHONPATH=sdk/tools python3 -c 'import j2me; j2me.build_tools()'
python3 apps/j2me/samples/rockrain/build.py build/j2me/lib build/j2me/rockrain.jar
./arclet j2me build/j2me/rockrain.jar --env breadboard-mono --port /dev/cu.usbserial-0001
```

Open **Rock Rain** in the console's game library. Press A to start and use Left/Right to dodge
the rocks. The installer checks the board's partition layout and requires a confirmed system
slot. It writes one converted game into the inactive slot, replacing its previous contents
(including any older firmware). A later system update can overwrite the game. Use `--no-flash`
to convert a JAR locally without touching the console.

`python3 apps/j2me/tests/run_j2me.py` runs the parser and VM tests with sanitizers, compares Java
program output against a desktop JVM, and runs Rock Rain from its JAR with scripted keys and
a PNG screenshot.

## Where it lives

- The interpreter and MIDP natives run from firmware flash. `os/kernel/j2me.cpp` maps the
  converted image and runs it from the game library.
- `apps/j2me/vm/`: the portable core (C++17, no ESP-IDF): jar reader, class converter,
  interpreter, heap and the Java class library natives. `apps/j2me/midp/` contains the graphics
  and PNG code. The firmware and headless host tests use the same runtime.
- The class library is written in Java where it can be (`java.util.Vector`, `Hashtable`,
  `StringBuffer`...), compiled by `javac` at build time and converted like a game; natives in
  C++ do the rest (`String`, `Object`, `System`, `Graphics`, `Image`...).

JARs are loaded locally over USB. They need a manifest with a `MIDlet-1` entry. The host
converter links each JAR with the Arclet class library before uploading it.

## Where converted games live

The converted image must be one contiguous, memory-mapped piece of flash; littlefs files are
not contiguous, and a 4 MB board has no free flash for a new partition
(1.5 + 1.5 MB system slots, 768 KB games, 192 KB storage).

**The inactive system slot holds the J2ME cache.** The current installer writes one image with
a versioned header containing its title, size and CRC. The firmware checks the CRC and maps
the image directly from flash. The following multi-game cache is a future design:

- The jar itself is kept in the games partition (`j2me/<id>.jar`, compressed, the smallest form).
- Converting writes the image into the free slot (`esp_partition_write`, then
  `esp_partition_mmap`): 1.5 MB on 4 MB boards, 2 MB on the Heltec V3, 3 MB on the H1.
  Several games fit; the least recently played is dropped when space runs out.
- A header at the start of the slot (magic, J2ME app version, list of images with their jar's
  CRC) says what is there. A system update erases the slot first, as it does now; afterwards
  the cache is empty and a game is converted again when it is next started (a few seconds,
  shown on screen). The same happens after a J2ME app update that changes the format.
- Never touched while the running system is pending verification, so rollback is never at risk.
- Flash wear: a conversion is one erase of the pages it uses; even daily it is far below the
  100 000 cycles flash is rated for.

The bootloader does not care what is in the inactive slot: it boots only the slot `otadata`
names, and checks its image.

## Uploading jars over Wi-Fi (planned)

The J2ME app has an "Add games" screen. It shows the console's address
(`http://192.168.x.x/`) and a 4-digit code; the console listens only while that screen is open.
On a phone or computer in the same network, the page served by the console takes `.jar`
(and `.jad`) files and the code; the console stores each jar in the games partition, converts
it, and the game appears in the library with a J2ME mark. The page shows free space.

The firmware gives system apps a minimal TCP listener (accept, read, write, close on lwIP
sockets, a few KB of code); the HTTP handling and the page are in the app, so the firmware
slot hardly grows.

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
   strings, and resources. PNGs are decoded by the runtime when the game loads them.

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

## Memory without PSRAM

- Object heap: one block taken at start, as big as the console can give (~100 KB on ESP32
  with Wi-Fi off). Objects have an 8-byte header; mark-sweep, non-moving, size-class free
  lists. Arrays of primitives are the bulk and are allocated from the same heap.
- Java threads are green threads inside the interpreter (games use `Thread` for the loop):
  switched every N instructions and on `sleep`/`wait`; one native task.
- A game that does not fit says so in the launcher ("needs more memory") instead of crashing:
  the converter estimates the frame buffer and image sizes at install.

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
  a basic MIDP layer (`Canvas`, `GameCanvas`, graphics, PNG, fonts and timers).
- Still planned: Wi-Fi install, a persistent multi-game JAR library, `RecordStore`, audio
  and broader phone API coverage.

## Order of work

1. Jar reader + inflate, class file parser, host tests with classes compiled by `javac`.
2. Converter and image format; interpreter for CLDC 1.1 bytecode with green threads and GC;
   `java.lang`, `java.util`, `java.io` subset. Runs in the simulator.
3. MIDP for games: `Canvas`, `GameCanvas`, `Graphics`, `Image` (PNG), `Font`, keys,
   `RecordStore` on Arclet saves, `Timer`. First real game in the simulator.
4. The system app on the console: install flow, flash-mapped images, mono conversion.
5. Nokia UI API, sound (tones, then MIDI), `List`/`Form`/`Alert`, per-game key map.
