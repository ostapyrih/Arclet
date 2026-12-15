# Arclet storage

Settings → Storage shows the space used on Flash and SD. Choose Games, Apps
(including the Java ME runtime) or Saves, then an item to move or delete.
Removing a package keeps its saves. Games and apps are shared. Saves shows
only the current player's files, including those for uninstalled games.
Built-ins are part of the firmware and cannot be moved.

Defaults selects Flash or SD independently for each category. Existing files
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
internal. NVS holds settings. A small .sav.sd marker on Flash prevents a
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
    python sdk/tools/migrate_storage.py backup.bin fs.bin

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
