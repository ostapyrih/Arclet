# J2ME on Arclet (spec Phase 6.5)

Old Java phone games (MIDP 2.0 on CLDC 1.1, `.jar` + `.jad`) run on Arclet. Everything here
is our own code: no KVM, phoneME, miniJVM or J2ME-Loader sources (their licences and their
memory use do not fit). Part of the system (GPL-3.0-or-later, like `apps/`).

## Where it lives

- `apps/j2me/`: a system app (`"kind": "system"`), installed from the catalog like the Store.
  The firmware slot does not grow, and its code runs from exec RAM, which is faster than flash.
- `apps/j2me/vm/`: the portable core (C++17, no ESP-IDF): jar reader, class converter,
  interpreter, heap, the Java class library natives and MIDP. The simulator and host tests
  build the same files.
- The class library is written in Java where it can be (`java.util.Vector`, `Hashtable`,
  `StringBuffer`...), compiled by `javac` at build time and converted like a game; natives in
  C++ do the rest (`String`, `Object`, `System`, `Graphics`, `Image`...).

Jar games are never in the Store: they are copyrighted. The owner copies them to the console
(USB or Wi-Fi upload); the console converts them on install.

## Install-time conversion

On install a jar is translated once into an Arclet image (`.jimg`), so running a game does no
parsing, no constant-pool lookups and no PNG decoding:

1. Read the jar (our own ZIP reader and inflate), the manifest and the `.jad` if any.
2. Parse every class; resolve the constant pool against the game and the system library:
   field references become slot offsets, method references become direct method numbers or
   vtable indexes, class references become class numbers, strings are interned once.
3. Lay out objects (field offsets, instance sizes) and build vtables and interface tables.
4. Rewrite bytecode into our own instruction set ("quickened"): typed, with resolved operands,
   no constant-pool indirection, common sequences merged.
5. Decode every PNG resource into the console's pixel format (below), with an alpha mask.
6. Write one read-only, position-independent image: classes, methods, code, constants,
   strings, resources. Nothing in it points to RAM.

At run time the image is read in place from flash (memory-mapped), so RAM holds only the
game's objects, stacks and its frame buffer. This is what lets games run without PSRAM.

Later, measured first: compiling hot methods to Xtensa code in exec RAM (a template
compiler) on top of the quickened bytecode.

## Screens and pixel formats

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

Phone keys map to buttons: d-pad = 2/4/6/8 and the `UP/DOWN/LEFT/RIGHT` game actions, A = 5
and `FIRE`, B = right soft key, START = left soft key, SELECT = `*`, X = `#`, Y = 0. The map
can be changed per game.

## Order of work

1. Jar reader + inflate, class file parser, host tests with classes compiled by `javac`.
2. Converter and image format; interpreter for CLDC 1.1 bytecode with green threads and GC;
   `java.lang`, `java.util`, `java.io` subset. Runs in the simulator.
3. MIDP for games: `Canvas`, `GameCanvas`, `Graphics`, `Image` (PNG), `Font`, keys,
   `RecordStore` on Arclet saves, `Timer`. First real game in the simulator.
4. The system app on the console: install flow, flash-mapped images, mono conversion.
5. Nokia UI API, sound (tones, then MIDI), `List`/`Form`/`Alert`, per-game key map.

## Open questions

- Where the memory-mapped image sits on 4 MB boards (a raw area is needed: littlefs files
  are not contiguous).
- How to copy jars to the console (USB mass storage is not available on the ESP32; a Wi-Fi
  page or the serial tool).
