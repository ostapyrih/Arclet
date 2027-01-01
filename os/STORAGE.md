# Arclet storage

Settings → Storage shows the console's memory and the SD card as two tanks with
what fills them: games, apps (including the Java ME runtime), saves, and in grey
everything else. Open a kind of files to move or delete one of them.
Removing a package keeps its saves. Games and apps are shared. Saves shows
only the current player's files, including those for uninstalled games.
Built-ins are part of the firmware and cannot be moved.

The Store puts a new package on the SD card while it has room, else in Flash.
**New files** there, shown with a card, chooses where new saves go, and where
games sent from the website go (or that the console asks). Existing files
stay where they are on update. Moves require a mounted destination, space for
the copy and 8 KiB of headroom. The console compares the files before removing
the source. Keep power connected during transfers. If both copies exist, check
the contents before removing either one. Flash takes precedence at discovery.

| Flash | Data start | Shared LittleFS size | Each system slot |
| --- | --- | --- | --- |
| 4 MiB | 0x310000 | 960 KiB | 1.5 MiB |
| 8 MiB | 0x410000 | 4032 KiB | 2 MiB |
| 16 MiB | 0x610000 | 10176 KiB | 3 MiB |

Under internal /fs and card /sd/arclet, games/ holds .arc and .j2p files,
apps/ holds system .arc files, and saves/, saves2/, saves3/, saves4/ hold
profile saves. Store metadata and downloaded auxiliary game content remain
internal. An imported Java game's optional packed icon lives beside its package
as a 260-byte `.j2p.ico` sidecar, bound to the exact package rather than the
display name. An interrupted or damaged sidecar cannot block a launch. The
import's web cover never comes to the console. Raw USB packages remain `.j2p`
files and do not require artwork; an update without new art retains the valid
icon for the same suite. NVS holds settings. A small .sav.sd marker on Flash prevents a
missing SD from silently starting a separate save. If SD is the default for
saves, insert the card before starting a new game or change that default.
Use the same card for an existing SD save.

Studio can temporarily mount the inactive system slot as /tmp. Usually this
is system_b, but after OTA it can be system_a. OTA and the Java ME launch
cache share this space exclusively. Never put persistent files there.

## SD over SPI

Insert the card before power-on and power off before removing it. Arclet
mounts readable FAT cards as they are. If it detects a card without a
readable FAT filesystem, it offers to format it at startup. You can also
choose **Settings → Storage → Format SD**. Confirming creates a new FAT
volume on the card, erases access to all of its files, and leaves internal
Flash alone. Use a 3.3 V compatible interface and common ground.

| Board | SCK | MOSI | MISO | CS |
| --- | --- | --- | --- | --- |
| breadboard-mono | 14 | 13 | 27 | 26 |
| h1-s3-r1 | 39 | 40 | 41 | 42 |
| kodeck-v05 | 12 | 11 | 41 | 39 |

Kodeck shares SPI2 with its display, using separate chip selects. Other boards
require all four build flags ARCLET_SD_SCK, ARCLET_SD_MOSI,
ARCLET_SD_MISO and ARCLET_SD_CS on unused GPIOs with SPI3 available.

## Migrating an existing console via USB

**Back up before changing firmware or partition tables.** Keep the complete
dump private. It contains NVS and Wi-Fi credentials. OTA cannot repartition
the device. The old CSVs describe the legacy layout only.

For a standard unencrypted board, use esptool v5 and replace PORT with its
serial port. Run these commands from the repository root before uploading.

    esptool --port PORT read-flash 0 ALL backup.bin
    python -m pip install littlefs-python==0.19.2
    python os/tools/migrate_storage.py backup.bin fs.bin

The converter checks the original partition table, copies both filesystems,
and reads every file back. It produces only the data partition. If conversion
fails, stop and retain the original firmware and backup. A legacy Java game
present only in the spare slot should be reimported from its JAR.

Once verified, upload the new firmware and partition table for your board
over USB without erasing NVS. Then write fs.bin to the address printed by
the converter. Example for breadboard-mono with 4 MiB only:

    pio run -e breadboard-mono -t upload --upload-port PORT
    esptool --port PORT write-flash 0x310000 fs.bin
    esptool --port PORT verify-flash 0x310000 fs.bin

Retain the backup until you have checked all profiles and games. For a Studio
emulator, copy its old build/studio/*.bin outside the build folder first.
Run the converter on that copy. Start Studio with a fresh image, close it,
then replace the bytes from the printed offset to the end of the new image
with fs.bin. A fresh emulator starts with fresh NVS settings.

## Private play-time checkpoint journal

Native and Java ME games time complete gameplay minutes on the system core,
even when disconnected. System apps and system controller holds are excluded.
Timing is a count of the minutes a game is running, not a measure of attention
or a game-specific pause menu. A signed-in profile needs a prior server privacy
scope; anonymous and locally opted-out profiles are not recorded. Loss of
Wi-Fi is not the same as opting out in presence settings. A device that is
disconnected cannot immediately detect a server-side preference change;
it checks the current scope before upload and purges obsolete local records.

Only internal LittleFS `/fs/playtime/` is used. It is not game-accessible save
data, SD, cloud backup, or the inactive-app-slot `/tmp`. Existing unified
LittleFS mounts keep this behavior after OTA and hard Reset: partition maps and
saves do not change. The latest whole minute confirmed by LittleFS can be
recovered after a Reset. The partial minute and a write interrupted before commit
may be lost. There is no filesystem repair or migration triggered by timing.

Each local profile can have 16 unsent sessions (64 console-wide); files are
created lazily. Each session has a 76-byte CRC header binding the server profile
scope, random session ID, and game/version, then appends one logical byte and
calls fsync for each complete minute. After 64 appended bytes, the next minute
and checkpoint base go into the other small file. On reboot either valid lane
may survive; the greater confirmed count wins. It is safe to lose power between
lane writes because the current lane is not being replaced. File data remains
at most 140 B per lane (280 B per session, including both headers), not a
2,880-byte growing log for 48 h. Actual space includes LittleFS metadata and
4 KiB block granularity. One minute report supports 0–65,535 total minutes.

The launcher piggybacks one report on an existing online home sync and retires
the older lane first, latest last, only after the exact sent session ID is
acknowledged. Lost or ambiguous replies do not delete data. Retiring a local
profile, signing out or receiving the server's opt-out/scope rotation also
purges that profile's old data, independently of acknowledgement. No
timestamps are invented for offline play: Network assigns the first confirmed
UTC report day.

Admission checks for at least 32 KiB of free internal filesystem space before
a new session; this is a safety floor, not reserved capacity. If the journal
is unavailable/full, there is one bounded volatile fallback, which cannot
survive Reset. If that is already occupied, further untimed sessions are logged
and skipped rather than overwriting unsent sessions. If a durable checkpoint
fails mid-game, the preserved prefix survives and gameplay continues.
The timer and fallback are 92 and 80 B, plus status fields. No file stays open
during gameplay; an ESP LittleFS file's transient cache is 512 B plus VFS state.

**LittleFS is not erase-free or real-time.** The fsync may rewrite/program some
metadata and sometimes compact and erase a 4 KiB block. Preallocating a large
file does not remove LittleFS metadata commits or reserve latency. The
64-minute lanes keep the journal inline to avoid copying large file tails.
No extra networking task, connection, or second-resolution writes are added.

### Checking reset and performance

`python os/tests/run_network.py` tests timing and sync state with a mocked
journal. `python os/tests/run_playtime_littlefs.py <LittleFS src/littlefs>`
repeats append, lane-rollover and ACK-unlink power cuts on the pinned ESP
LittleFS implementation with simulated 128 B program units and 4 KiB blocks.
It exercises the 48 h count with 15 other pending sessions, a near-full
volume, and remount of the same volume with preserved game saves. The measured
NOR operations are not physical timings and the host fixture does not model
all ESP VFS attributes.

On Breadboard Mono and an S3 color board, log frame intervals and bracket
checkpoint I/O with a microsecond timestamp or GPIO in a development-only
benchmark. Compare the same native and Java ME workload with timing disabled
and enabled (new fs and aged, near-full fs, both with prior pending sessions).
In an accelerated debug run, exercise 64-minute rollovers and metadata
compaction, then repeat representative cases at real cadence. Capture the
longest frame interval as well as p95/p99, checkpoint jitter, core-stack/heap
high-water and any audio glitch. With no network, use the hardware Reset pin
during both an append and a rollover, verify intact saves, then reconnect and
verify one deduplicated report after a forced lost reply. Do not rely on an
accelerated host benchmark or ordinary FPS average to rule out rare stalls.
