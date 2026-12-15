# API reference

Headers: `<arclet/system_api.h>` (the `SystemApi` function table, C) and `<arclet/arclet.h>` (the same plus short `arc::` C++ wrappers and the global `arc_sys`). Pre-release: the ABI is not frozen. Until Arclet 1.0 the table may change in any way, games are rebuilt together with the system, and the loader accepts only modules built against exactly its ABI. Compatibility rules start with 1.0. What the device can do (buttons, axes, display, sound, memory) is in `caps()`.

## System

| Function | Description |
|---|---|
| `system_version()` | OS version string |
| `display_class()` | `ARC_DISPLAY_MONO` or `ARC_DISPLAY_COLOR` |
| `language()` | `ARC_LANG_EN` / `ARC_LANG_UK` from the settings |
| `battery_percent()` | 0..100, −1 when unknown |
| `should_exit()` | non-zero after HOME: save and return from `game_main` |
| `exit_to_launcher()` | the game asks to leave |
| `poll_event()` | `ARC_EVENT_PAUSE / RESUME / EXIT / NONE` |
| `rumble(ms)` | gamepad vibration, if there is one |
| `log(msg)` | a line to the serial console / simulator stdout |

## Time and frames

| Function | Description |
|---|---|
| `set_frame_rate(fps)` | frame rate, default 30 |
| `next_frame()` | waits for the next frame, updates input; returns ms since the previous one |
| `frame_count()` | frame number |
| `millis()`, `micros()`, `delay_ms(ms)` | time; stops while the system holds the game (the gamepad dropped) |
| `random32()` | hardware random numbers (deterministic in the simulator) |

## Input

The snapshot is updated by `next_frame()` or `input_update()`.

| Function | Description |
|---|---|
| `buttons_held()` | buttons held (`ARC_BTN_*`) |
| `buttons_pressed()` / `buttons_released()` | changed this frame |
| `button_frames(btn)` | frames held, 0 = up |
| `set_repeat(delay_ms, rate_ms)` / `buttons_repeat()` | auto-repeat for menus |
| `input_sources()` | `ARC_INPUT_BUTTONS`, `ARC_INPUT_GAMEPAD` |
| `stick(axis)` | 0 lx, 1 ly, 2 rx, 3 ry: −32767..32767, y negative = up (0 without a stick). The board's own sticks, else a connected Bluetooth gamepad's |

## Graphics

One canvas of indexed colours. `gfx_begin(mode)`: `ARC_GFX_COLOR16` / `ARC_GFX_COLOR256` (160×120), `ARC_GFX_MONO` (128×64). Returns <0 when the mode is unsupported (colour on a mono console) or memory is short.

| Function | Description |
|---|---|
| `gfx_width()`, `gfx_height()` | canvas size |
| `gfx_palette(first, n, rgb565)` | set palette colours |
| `gfx_mono_map(levels)` | brightness 0..16 per colour in mono; NULL = by luminance |
| `gfx_remap(from, to)` | draw `from` as `to` (from==to resets) |
| `gfx_camera(x, y)` | offset for sprites and tilemaps |
| `gfx_clip(x, y, w, h)` | clipping; w ≤ 0 = whole canvas |
| `gfx_clear`, `gfx_pixel`, `gfx_get_pixel`, `gfx_line`, `gfx_rect`, `gfx_fill_rect`, `gfx_circle`, `gfx_fill_circle` | primitives |
| `gfx_sprite(s, frame, x, y, flags)` | 4/8 bpp sprite, transparent colour, `ARC_FLIP_X/Y` |
| `gfx_tilemap(m, x, y)` | tilemap; only visible tiles are drawn |
| `gfx_end_frame()` | show the frame (double buffered: start the next one right away) |

The older path for Arduboy-style games: `present_mono(frame)` with a 1024-byte buffer. On a colour screen the system shows it in a two-colour theme, scaled by a whole number (2× on 320×240).

## Text

| Function | Description |
|---|---|
| `font_builtin(id)` | `ARC_FONT_SMALL` (capitals, proportional), `ARC_FONT_MAIN` (5×7), `ARC_FONT_LARGE` (10×16) |
| `text_font(f)` | pick a font (built-in or your own from the converter) |
| `text_draw(s, x, y, c, align)` | UTF-8, `\n`, `ARC_ALIGN_LEFT/CENTER/RIGHT` relative to x; returns the width |
| `text_width(s)` | width in pixels |
| `text_box(s, x, y, w, c, align)` | word wrap within w; returns the height |
| `tr(table, id)` | string in the system language, English if there is no translation |

Every font has Latin, Ukrainian and Russian Cyrillic (including ґ, є, і, ї) and ’ « » – — … ° №. An unknown character is drawn as `?`.

## Sound

4 channels at 22,050 Hz. Waves: `ARC_WAVE_SQUARE`, `TRIANGLE`, `NOISE`, `SAMPLE`.

| Function | Description |
|---|---|
| `snd_note(ch, wave, hz, vol, ms)` | a note; vol 0..15; ms 0 = until `snd_stop` |
| `snd_sample(ch, s, vol)` | an int8 sample |
| `snd_stop(ch)` | silence a channel |
| `music_play(song)`, `music_stop()`, `music_playing()` | tracker music; effects win over music on their channel |
| `tone`, `tone_sequence`, `tone_stop`, `tone_playing` | simple one-voice sound (ArduboyTones format), channel 0 |

A piezo plays channel 0 only. The output (none / piezo / DAC / I²S) comes from the hardware profile; the game never sees it.

## Saves

Use named saves from the game task. Arclet OS 0.1.28 uses ABI 0.1; rebuild
native packages for it. ARCS v2 saves remain readable. Older ARCS v1
archives open as empty and are replaced on the first successful save.
Saves belong to the active player and game ID. Names are 1–32 bytes; the SDK
does not cap the number of records or impose a per-game storage quota.

| Function | Description |
|---|---|
| `arc_save_write(sys, name, buf, n)` | Write and commit a small save in one call. |
| `named_save_read(name, offset, buf, n)` | Read a chunk; returns bytes, `0` at EOF or `ARC_SAVE_ENOTFOUND` for a missing name. |
| `named_save_list(index, &entry)` | Start at `0`; returns `1` with the name and size or `0` at the end. Finish listing before changing saves. |
| `named_save_delete(name)` | Returns `1` if deleted or `0` if absent. |
| `named_save_begin(name, total)` → `named_save_append(buf, n)` → `named_save_finish(1)` | Write exactly `total` bytes in chunks. Only one write can be open at a time. |

Begin, finish and `arc_save_write` return `0` on success; append returns bytes
written. A negative result is an `ARC_SAVE_E*` error. Call `named_save_finish(0)`
to cancel. A failed append cancels the write. The previous save stays readable
until a successful commit and survives a failed write. The selected volume
must have room for the replacement archive while the old one still exists.
Exiting the game discards an unfinished write. Private one-shot test launches
cannot modify the player's persistent saves.

Arduboy EEPROM and Java ME RMS store their images as named saves. Arclet
Cloud transfers archives in chunks, including large named saves. A new
revision is visible only after the entire archive passes checksum verification.

## Online

For games that list `net` in `game.json` (`"uses": {"features": ["net"]}`, or `requires` if the
game is useless offline) together with the hosts they talk to:

```json
"uses": {"features": ["net"]},
"net": {"hosts": ["api.example.org"]}
```

On the first start the console asks the player whether the game may go online. Example:
[`sdk/examples/online-clock`](../../examples/online-clock).

| Function | Description |
|---|---|
| `net_status()` | `ARC_NET_ONLINE`, `ARC_NET_CONNECTING`, `ARC_NET_OFF`, or `ARC_NET_DENIED` (no `net` in game.json, or the player said no) |
| `arc_network_status(sys)` / `arc::networkStatus()` | With Wi-Fi, returns ARC_NET_ONLINE for a ready service or ARC_NETWORK_UNAVAILABLE. Studio supports ARCLET_SIM_NETWORK=online, unavailable, connecting, denied, off. |
| `time_unix()` | UTC seconds from the network; 0 until the console has synced its clock. Works for every game |
| `http_get(url, buf, n, &status)` | HTTPS GET into `buf`; returns the body's length or `ARC_NET_E*`. Only `https://` to a listed host. Blocks up to ~20 s: draw a "loading" frame first |
| `content_save(name, data, n)` / `content_load(name, offset, buf, n)` / `content_size` / `content_erase` | the game's own downloaded files (levels, pictures), 256 KB in all, deleted with the game. Names: 1..24 of `a-z 0-9 _ . -` |

Errors: `ARC_NET_EDENIED`, `ARC_NET_EOFFLINE`, `ARC_NET_EHOST` (not https or not listed),
`ARC_NET_ETOOBIG` (the answer does not fit), `ARC_NET_EFAIL` (see `status`). In the simulator the
network is off and content is kept next to the saves.

## Publishing in the Store

Create a [Developer Console](https://arclet.ostapyrih.com/developer/) project matching the ID in `game.json`.
Run `./arclet login` and `./arclet upload games/my-game`, or upload a built `.arc` from Builds.
Rebuild network games with the current SDK so the package hash covers the sessions policy.

Use Test build to send up to 2 MiB to your own console. Compare the first 12 SHA-512 characters and confirm within 30 minutes. This is a one-time offline run with temporary saves. Native code can access device memory, so only run trusted builds. For online tests create a project on a separate Development installation. Pass its URL with `--network` for login, upload and online, and register the version in the Development console.

Complete the listing, add 2–6 distinct screenshots and submit for review. Each release needs a higher version. Analytics reports player activity and downloads. Services shows monthly consumption and current game state.

## `arc::` wrappers (C++)

`frameRate, nextFrame, running, held, pressed, released, repeat, width, height, clear, pixel, line, rect, fillRect, circle, fillCircle, sprite, tilemap, camera, endFrame, font, text, tr, note, music, saveRead<T>, saveWrite<T>`. These wrap `SystemApi` calls.

## Module limits

- No C/C++ standard library from the system. `sdk/runtime` provides `memcpy/memset/strlen/...` and `snprintf` (no `%f`). Use the session heap for dynamic memory.
- RAM-loaded code uses executable memory (EXEC). Writable data and BSS use DRAM. With XIP, code and read-only data can be mapped from flash.
- System calls only through `SystemApi`. The packer refuses a module that refers to addresses outside itself.

## Session memory

Check `sys->caps()->flags & ARC_CAP_GAME_MEMORY` before using `memory_alloc`,
`memory_resize`, `memory_free`, or `memory_stats`. Allocations are uninitialised
and belong to the game until freed or until the session ends. Pass `0` for
internal RAM or `1` to prefer PSRAM with internal RAM fallback. A failed resize
returns `NULL` and preserves the original block; a resize to zero frees it.
A resize may temporarily need enough space for both blocks.

`memory_stats` reports the two pools separately, including bytes charged to
engine canvases, launch limits, peaks, current headroom, and the largest
estimated contiguous allocation. Other system activity can change what fits.
`ram` in `game.json` is the minimum session budget in bytes at launch;
`ram_wanted` is an advisory target. Use actual stats to size optional caches.

For native games, `./arclet build` prints static allocations per chip: EXEC
and DRAM for RAM loading, plus DRAM and mapped resources for XIP-enabled
builds. It shows the task stack, required and desired heap budgets, and
standard double-buffered canvas estimates separately. Canvas buffers count
towards the game heap when used. The report cannot predict actual runtime
allocations; use `memory_stats` or the [simulator](simulator.md) to test them.

## Package resources

Package resources require Arclet OS 0.1.26 or later. See
[Assets](assets.md#package-resources) for `game.json` settings. Check
`sys->caps()->flags & ARC_CAP_PACKAGE_RESOURCES` and call these from the game task:

| Function | Description |
|---|---|
| `resource_size()` | Size in bytes, or `0` for a game without resources. |
| `resource_read(offset, buf, n)` | Read up to `n` bytes. Returns bytes read, `0` at the end, or `-1` on failure. |
| `resource_map()` | Read-only view valid until game exit, or `NULL` if unavailable. |

Always keep a `resource_read` path for consoles that cannot map the resource
and for the desktop simulator.

## Achievements

In game.json add an array such as "achievements": [{"id":"five","title":"Five taps","goal":5}].
Use unique IDs matching [a-z][a-z0-9_]{0,23} and printable titles up to 48 UTF-8 bytes.
Keep the ID and positive integer goal (default 1) stable across releases.

Include "achievements.h" in C++ and call achievements::a_five.progress(taps) when the absolute
count changes, or achievements::a_five.unlock() to finish. Report 0 to show an unstarted goal.
The OS keeps the highest value per player and game. A first unlock shows a notification and
returns 1. Other successful calls return 0. A negative value means unavailable or failed.
Older firmware skips the call via ARC_CAP_ACHIEVEMENTS. See sdk/examples/achievements.

## Local multiplayer

Declare `"requires": {"features": ["local"]}` in game.json. For optional multiplayer use
`uses.features` and check `ARC_CAP_LOCAL`. See `sdk/examples/tap-race`.

1. Create `ArcLocal room{};`. Call `arc::local(room, ARC_LOCAL_HOST, 1)` to host or
   `arc::local(room, ARC_LOCAL_SCAN, 1)` to discover rooms. The last argument is the game
   protocol version. Change it for incompatible formats. Game IDs and protocols must match.
2. Poll with `arc::local(room)` every frame. Pass a nonzero room ID from `room.rooms`
   to `ARC_LOCAL_JOIN`, then use `ARC_LOCAL_READY` with argument 1 in the lobby.
   The host (slot 0) calls `ARC_LOCAL_START` when everyone is ready. players and ready are bit masks.
3. During `ARC_LOCAL_PLAYING` each poll returns at most one packet. Nonzero size means
   sender holds the slot index and data holds the payload. Fill data and size (1–230 bytes)
   and call `arc::local(room, ARC_LOCAL_SEND)` to broadcast. Packets are public and unreliable.
   Validate input, repeat state updates and never send secrets. Negative results indicate errors.
4. Host timeout (3.5 s) yields `ARC_LOCAL_LOST`. End the session with `ARC_LOCAL_LEAVE`.
   ESP-NOW uses channel 6 while the regular Wi-Fi connection is suspended.

Build with `python3 studio/sim_build.py sdk/examples/tap-race` and run
`build/sim/tap-race --window` twice on the same computer. Studio uses loopback UDP.
For scripted headless matches pass `--realtime` with `--input` to each process.

## Online matches

Add `"match"` to uses.features in game.json for optional multiplayer or to
requires.features for an online game. Use `<arclet/rooms.h>` from the game. Online Race calls
`arc::rooms::race()` after graphics initialization for quick play (A),
a private room (Up) or an invitation code (Down). Tap Race opens the same
screen with Up. For a custom UI use `arc::Rooms::request` and poll it.
Arclet ID chat shows codes. The OS synchronizes saves automatically.
Run `./arclet online sdk/examples/online-race --nick PlayerOne --in-game`
to try the in-game controls. In Studio use two accounts and the same game version. Replace CODE
with the first player's room code.

    python3 studio/match.py sdk/examples/tap-race --nick PlayerOne --host
    python3 studio/match.py sdk/examples/tap-race --nick PlayerTwo --join CODE

Omit the room option for quick play. Use --resume for an existing room or
--players 2 through 4 for the start threshold. Studio prompts for the password
and stores a local device ID per nickname.

Call `arc::match(room)` with `ArcLocal room{}` every frame to receive packets
and maintain the connection. A return value of -1 means no session. States
are ARC_LOCAL_JOINING, ARC_LOCAL_PLAYING and ARC_LOCAL_LOST. Read slot (0–3),
players (bitmask) and, when size is positive, data and sender. Fill data and
size (1–230 bytes) and call `arc::match(room, ARC_MATCH_SEND)` to send.
Relay forwards to all other seats. UDP is unreliable and unencrypted.
Repeat snapshots or number inputs as in the examples.

### Server logic

See sdk/examples/online-race. Set `"server":"server/race.cpp"` in game.json.
Building via sdk/tools/build_game.py requires clang++ with wasm32 and wasm-ld
(lld). Include `<arclet/server.h>` and implement
`int arc_event(int event, int seat, int size)`. ARC_JOIN, ARC_PACKET and
ARC_LEAVE identify a player. ARC_TICK runs at 10 Hz. ARC_FINISH ends the match.
Read input from packet. Write the response into the same buffer and return
the length to broadcast (sender 255) or zero for no output.

Each room has a private instance with no imports, up to 64 KiB of code,
256 KiB linear memory, 5 ms per call and 35 ms execution per second.
Network checks the signed Store every five minutes. Bump the game version
on every module change. WASM matches need that exact version registered.

## Persistent servers

    ./arclet new games/my-yard --world
    ./arclet build games/my-yard
    ./arclet online games/my-yard --nick PlayerOne --servers
    ./arclet online games/my-yard --nick PlayerOne --server 1

Use the ID from the list after registering the exact game version on Network.
For local Studio development add `--network http://127.0.0.1:8787` and see
Arclet-Network/docs/matches.md for test catalog setup. Pixel Yard calls `arc::rooms::yard()` for server selection inside the game. The Pixel Yard starter uses arrows to move, A to
toggle a tile and B to leave.

Set `"server":"server/yard.cpp"` and
`"world":{"max_players":32,"player_servers":false}` in game.json. Capacity is
1–32. Each version has an official world and independent saves. Enable
player_servers to allow one public world per account per game version via the
menu or `--create-server "My Yard"`. The new starter defaults to false. The
Pixel Yard example enables creation. Network enforces the signed catalog policy.

- Share plain fixed-width State and Command layouts without pointers or padding.
- Client code includes `<arclet/world.h>`. Call `arc::World<State, Command>`'s
  poll(sys->millis()) every frame. It returns true on fresh state. Read state,
  players (bitmask), ready(), lost() and seat(). send(cmd) accepts one command
  up to 229 bytes. While busy(), the SDK retries every 200 ms and rejects new
  sends. Queue additional actions in game code.
- WASM includes `<arclet/world_server.h>`. Declare `arc::Players users` and
  call users.event(kind, seat, size) at the start of arc_event. Seats 0–31
  are reused. Use users.id[seat] for player progress. On ARC_PACKET check
  users.command(seat, size, cmd) and validate the move. The SDK filters retries.
  An acknowledgement means receipt, independent of validation.
- On ARC_TICK return users.snapshot(state) for all or users.snapshot(state, seat)
  for one recipient. Limit state to 194 bytes at 10 Hz. New arrivals receive
  the next snapshot. For large worlds send a viewport.
- `ARC_WORLD_SAVE(Board, board)` persists up to 16 KiB. Network restores it
  before the first ARC_JOIN and saves changes every five seconds, on sleep and
  on graceful shutdown. Keep cursors and presence outside this region. Empty
  worlds sleep until the next join. Crashes can lose uncheckpointed changes.

## Universal sessions and services

Start with `./arclet new games/demo --sessions` or read `sdk/examples/session-lab`.
The signed catalog's `sessions` policy sets `max_players` (1–32), `player_create`,
`relay`, `wasm` and `save`. When player creation is off only the project owner
can create sessions. WASM requires a server segment. Keep legacy `world` separate.

Use one `arc::Services` from `<arclet/services.h>`. Requests return true when
queued. Call `poll()` each frame until nonzero. Read result only on 200.
409 means conflict or unavailable, negative means local failure. Tags,
keys and collection names use up to 24 ASCII letters, digits, underscores
or hyphens.

- Use create(options), find(tag,mode,cursor), join(code), invite(code,nick),
  start(code), resume(code) and leave(code). Codes are 12 characters.
  Check result.canCreate, count, entries and next. A save key belongs to
  the owner and game across versions. Disconnected seats have a 30s grace period.
- write(collection,key,revision,bytes,size,publish), read(collection,key,owner),
  list(collection,cursor,owner), erase(collection,key,revision). Default owner is
  self. Revision zero creates. Read/write return revision in result.next.
  Read and RPC return result.count bytes at value(). List returns up to four
  entries with key in tag and decimal revision in code. Use next until zero.
  Allow 512 records of 128 bytes. Store a schema byte and migrate using a
  conditional write against the revision read.
- rpc(method,nonce,bytes,size) takes up to 64 bytes. Retry the identical request
  with the same unique 8–12 character nonce within 24h. ARC_RPC(handler)
  receives arc::Rpc. Return r.commit(state) or -1. Methods starting with
  shared_ share state across accounts. Other methods own one protected rpc
  record per player.
- ARC_SESSION_INIT(unsigned capacity) and ARC_SESSION_ACCEPT(unsigned long long
  account,unsigned seat) return 1 to accept. ARC_SESSION_RECORD("add") loads
  the player's rpc/add state for admission. packet[0] holds length followed
  by data. arc_event handles JOIN, LEAVE, PACKET, TICK and FINISH. Return
  ARC_END_SESSION to close. Players::snapshot(state,seat) targets one player,
  omit seat for broadcast. ARC_WORLD_SAVE persists 16 KiB with a saveKey.
- See `studio/tests/netcode.cpp` for NetObject, NetVar and NetTransform.
  Retain an acknowledged Baseline per observer. Send exactly the byte count
  returned by encode. Send a full snapshot on join or lost baseline.
  Validate owns on the server. Use World and Players for retried commands.

### Studio

`./arclet online sdk/examples/session-lab --development --nick Alice --nick Bob --lag 30 --loss 5 --stats`
launches two clients against local Compose with the signed example catalog.
Production is the default. Use `--network https://...` for a separate installation.
Give each installation a separate database. Delay in milliseconds and loss
percentage apply to incoming UDP. `--cut 10` disconnects both directions after
10 seconds. Stats report seat, presence, state, bytes, drops and queue depth.
Use `--cloud` to sync account-specific saves before and after a successful run,
including offline titles. Linked consoles automatically sync ARCS including RMS.

### Developer Console service settings

Sign in with `./arclet login` as the owner of the matching Game ID. Run
`./arclet run games/my-game` or `./arclet sim games/my-game` to sync on startup
and every four seconds while Studio is open. For an external editor use
`./arclet services games/my-game --watch`. Omit `--watch` for one exchange.
`./arclet build` syncs once when signed in. Set ARCLET_NETWORK for a separate
Studio instance and use the same origin with `login --network`.
Studio syncs the matching owner's draft. Store listing fields are `name` and
`description` (en/uk), `cover` (relative PNG/JPEG path), optional `icon`
(relative square PNG/JPEG path, rendered as a 16×16 pixel icon in Store tiles)
and `screenshots` (an ordered array of up to six relative PNG/JPEG paths, each
up to 1 MiB and 2048 × 2048). Downloads go into store-media/. Removing a draft
image keeps the file on disk. Existing SVG/WebP covers stay local. Keep titles
within 31 UTF-8 bytes for English and 47 for Ukrainian.

The Builds page reads `requires`, `uses`, `display`, RAM, network hosts and
package metadata. Matchmaking edits `sessions.max_players` (1–32),
`player_create`, `relay` and `save`. WASM follows the relative server source
path. For world projects use `world.max_players` and `world.player_servers`.
Achievements and server paths sync, but the code and local source settings
stay on disk. The following service flags also sync.

```json
"services": {"matches": true, "runtime": false, "storage": true, "awards": false}
```

Include the generated header `arclet_services.h` and guard optional code
with `#if ARCLET_SERVICE_STORAGE` or the matching uppercase flag. Rebuild to use
new values. Existing sessions, match features, server and achievements can seed
unset flags. Flags do not implement gameplay, alter signed policies, remove
server code or disable profile cloud sync. Keep the sessions and server fields
and achievement definitions in source. Use explicit false to disable a flag.
Independent changes merge. For conflicts compare both copies before running
`./arclet services games/my-game --prefer local` or `--prefer remote`.
