# Arclet OS: emulator and test harness

This OS harness tests firmware from this checkout and uses
[pinned Studio sources](../vendor/README.md) for shared helpers. For independent games use
[Arclet Studio Core](https://github.com/ostapyrih/Arclet-Studio) via the installed
`arclet` or `arclet-studio` command. See the [migration guide](../tools/README.md).

`./arclet run` builds a game's Xtensa `.arc`, sends it to the target, and starts
the firmware profiler before launching the game. Use a source directory or an
already built `.arc`. Both targets stream console output, FPS, memory, task and
allocation samples to the terminal.

```sh
./arclet run                                         # boot Arclet OS without launching a game
./arclet run build/toolchain/sdk/sdk/examples/engine-demo                 # open the emulated display
./arclet run --profiles                               # list emulator boards
./arclet run build/toolchain/sdk/sdk/examples/engine-demo --profile h1    # future H1 rev 1
./arclet run --profile kodeck-v05                      # boot the Kodeck v0.5 launcher
./arclet run build/toolchain/sdk/sdk/examples/engine-demo --headless      # same ESP32 without a window
./arclet run --devices                                # list serial ports
./arclet run build/toolchain/sdk/sdk/examples/engine-demo --port /dev/ttyUSB0
./arclet run --installed engine-demo --port /dev/ttyUSB0  # launch by ID without uploading
```

Without a game, Studio opens a native SDL2 system window (`sdl2-config` and
the SDL2 development libraries are required). The panel targets 60 Hz and reads
RGB565 video RAM independently of the firmware's frame rate. Click the
console buttons there or use the arrow keys, Enter (A), Escape (B) and Q
(HOME). You can open games from the library and return to the menu in the
same session. Close the window to stop the emulator. In Wi-Fi settings,
`Arclet Studio NAT` uses the host's network through QEMU's Ethernet adapter;
it does not scan nearby access points.

**Emulator (macOS/Linux).** Install PlatformIO and
[Espressif QEMU for Xtensa](https://github.com/espressif/qemu/releases).
Put `qemu-system-xtensa` on PATH or in `build/studio/bin`, or set `ARCLET_QEMU` to its executable. Use a build
with display support for windowed mode. Select a board with `--profile`:

| Profile | Chip / flash / PSRAM | Display and controls |
| --- | --- | --- |
| `breadboard-mono` (default) | ESP32-WROOM-32 / 4 MiB / none | SH1106 128×64, D-pad + A/B, no speaker |
| `breadboard-color` | Same as mono | Color 128×64, same buttons and no speaker |
| `h1` | ESP32-S3 / 16 MiB / 8 MiB octal | Color 320×240, 16 buttons, HOME and two sticks |
| `kodeck-v05` | ESP32-S3 / 16 MiB / 8 MiB octal | Color 320×240, A/B/X/Y/L/R and one stick |
| `esp32` | ESP32 / 4 MiB / none | Original Studio 160×120 color profile |

The two breadboards use the physical board's ESP-IDF settings and flash partition
table. The ESP32 has 520 KiB on-chip SRAM split between data and instruction
regions; 320 KiB is **not** a free heap guarantee. `[memory]` reports the actual
free internal heap and largest block after the OS and drivers have started.
The mono profile runs the SH1106 driver, including its page buffers, display task
and changed-page transfers. Its virtual I²C panel presents those writes to QEMU.
GPIO contacts come from the keyboard. Hardware FPS and electrical bus timing
still need a physical board.

While the emulator is running, ESP timers follow elapsed host time. A busy
host can still cause missed frames. Studio disables QEMU's timer-group
watchdogs because host scheduling delays can otherwise reset a healthy guest;
test watchdog behavior on hardware.

Each board keeps its installed games and saves in `build/studio/<profile>.bin`.
Existing `esp32.bin` installs are available with `--profile esp32`.
H1 and Kodeck need an Espressif QEMU build supporting `esp32s3` and octal `ssi_psram`.
H1 runs the mixer silently. Its stick keys emulate centre or
full deflection: F/H and T/G for left X/Y, J/; and I/K for right X/Y.
X/Y, 1–4, 5/6 and 7/8 operate X/Y, shoulder buttons, Start/Select and stick clicks.
On Kodeck, the arrows (or F/H/T/G) move the stick and send directional buttons
to games. X/Y map directly and 1/2 represent L/R. Q returns to HOME.

```sh
./arclet run --profile kodeck-v05 --sd-card build/studio/kodeck-sd.img --battery 25
```

The battery defaults to 80%; `--battery` accepts 0–100. SDL2 plays the guest
mixer in windowed sessions; use `--mute` to disable it. `--headless` is silent.
Without `--sd-card`, the slot is empty. A new image is created as a blank
64 MiB card; Arclet OS prompts before formatting it. Existing raw FAT
images mount as they are. **Settings → Storage → Format SD** can erase and
reformat the attached image. Changes persist in the image. Studio uses QEMU's
SD/MMC controller and a virtual audio output. The physical shared SPI, I²S
and battery ADC are board-level details that require Kodeck hardware.

**Device.** Flash a developer build from this checkout once (e.g.
`pio run -e heltec-v3 -t upload --upload-port /dev/cu.usbserial-3` for a Heltec V3).
Close other serial monitors. Run needs pyserial (the CLI also looks in PlatformIO's
Python environment). It resets the board into the temporary dev console, detects
the board's command framing and installs or replaces the package by manifest ID.
Interrupted uploads leave the previously installed game intact. Run does not
reflash the OS. The public 0.1.8 firmware does not have the Studio upload command.

Use **U/D/L/R**, **A/B**, and **Q** (HOME) in the terminal; the physical controls
also work on a device. Ctrl-C stops the session. The emulator resolves native
allocation addresses using its build's ELF. On hardware, pass
`--elf .pio/build/<board>/firmware.elf` from the build flashed onto that board.
`--installed` also accepts an installed Java game's `java-…` ID. With J2ME
installed, its method, allocation and GC samples use the same console stream.

The [host simulator](https://github.com/ostapyrih/Arclet-SDK/blob/main/sdk/docs/en/simulator.md) is still available via
`./arclet sim` for deterministic snapshots and the existing CI tests.
