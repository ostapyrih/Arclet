# Arclet native ABI 1.0

This is the contract between Arclet OS and a native module (`.arc`): how the module
starts, how it finds what the OS offers, what its signed manifest promises, and the one
rule that decides whether it may start. The C declarations are in the SDK
(`engine/include/arclet/abi.h`, `system_api.h`, `arc_format.h`); this page is the
rule book they follow. The checklist that led here is [abi-1.0-checklist.md](abi-1.0-checklist.md).

ABI 1.0 replaces the pre-release ABI 0.x. Nothing of 0.x is carried over: no table,
adapter or fallback. A 0.x package is refused before it starts, with the reason
"built for a pre-release ABI; rebuild it with SDK 0.2 or newer".

## Entry

A module exports one function, `int __arc_entry(const ArcHost *host)`. The SDK's
start-up code provides it, runs the module's constructors and calls `game_main`.

```c
typedef struct ArcHost {
  uint16_t abi_major, abi_minor;  /* the ABI the OS runs: 1, 0 */
  uint32_t size;                  /* sizeof(ArcHost) */
  const ArcInterface *(*query)(uint32_t id, uint32_t version);
} ArcHost;
```

`ArcHost` never grows: everything else is an interface.

## Interfaces

An interface is a table of functions with an ID and a version. Every table starts with

```c
typedef struct ArcInterface { uint16_t id, version; uint32_t size; } ArcInterface;
```

`version` is `ARC_VERSION(major, minor)`. `query(id, ARC_VERSION(M, m))` returns the
table when the OS implements major `M` of that interface at minor `m` or newer, and NULL
otherwise. Within a major:

- a minor only appends functions at the end of the table. An existing slot, type,
  constant or meaning never changes;
- `size` says which slots this OS has. A module that wants a slot from a newer minor
  than it asked for checks `size` first (`ARC_HAS_SLOT`);
- an incompatible change is a new major of that interface. The OS may offer several
  majors of one interface at once.

IDs are never reused.

| ID | Interface | What |
| --- | --- | --- |
| 1 | `core` | time, log, frame loop, exit, events, language, `caps` |
| 2 | `display` | the panel, canvas modes, open the canvas |
| 3 | `gfx` | 2D drawing, images and surfaces, effects, tag and pick |
| 4 | `text` | fonts, UTF-8 text, translated strings |
| 5 | `input` | buttons, sticks, pointer, rumble |
| 6 | `audio` | tones, the 4-channel mixer, music; 1.1: a PCM stream for the game's own mixer; 1.2: pan, the volume and pan of music, stereo samples and a stereo stream |
| 7 | `saves` | named saves |
| 8 | `memory` | the game's heap |
| 9 | `resources` | the package's resource block |
| 10 | `net` | Wi-Fi state, network time, HTTPS GET, downloaded content |
| 11 | `local` | nearby multiplayer (ESP-NOW) |
| 12 | `online` | Arclet Network: sessions, rooms, queues, runtime instances, RPC, match messages |
| 13 | `database` | Cloud Database |
| 14 | `files` | Cloud Files |
| 15 | `achievements` | |
| 16 | `r3d` | 3D, drawn by a render3d driver |
| 64 | `system` | system apps only (`os/system/system_app.h`); never in a game's list |

Three things are kept apart:

- **whether an interface exists** is `query()`'s answer;
- **what the hardware is** is `core->caps()->hardware` (`ARC_HW_*`: what is soldered
  on, and what is plugged in right now);
- **whether a service is open to this game now** is `core->caps()->services`
  (`ARC_SERVICE_*`: signed in, Cloud Database enabled for this project and launch).

`ArcSys` in `system_api.h` gathers the tables a module got into one struct. It is SDK
code compiled into the module, not ABI: the OS never sees it.

## Package requirements

The signed manifest (`ArcManifest`, format version 1) holds everything the OS, the
Store and Studio decide a launch by. Nothing is read from anywhere else.

| Field | Meaning |
| --- | --- |
| `interfaces[]` | up to 20 `{id, version}`; `id | ARC_REQ_REQUIRED` marks one the module cannot run without. An optional one may be NULL at run time and the module takes its fallback. |
| segment `arch` | the ISA of each code segment. An Xtensa segment never runs elsewhere; another ISA is another segment built from the same code. |
| segment `abi_major/minor` | the ABI the segment's code needs: major 1, the oldest minor |
| `min_os`, `os_floor` | the oldest OS it runs on, and the floor the SDK computed (below). `min_os >= os_floor`. |
| `sdk` | the SDK that built it. Provenance only: it never decides a launch. |
| `panels` | `1 << ARC_PANEL_MONO`, `1 << ARC_PANEL_COLOR` |
| `canvas_formats`, `canvas_min_w/h` | the canvas formats it draws in and the smallest canvas it lays out |
| `actions_required/used` | `ARC_ACTION_CONFIRM`, `BACK`, `MOVE` |
| `buttons_required/used`, `axes_required/used`, `pointer` | input beyond the actions: extra buttons, analog axes, a pointer (0 none, 1 uses, 2 needs) |
| `hardware_required/used` | `ARC_HW_*` |
| `permissions`, `net_hosts` | `ARC_PERMIT_NET` with its hosts, `ARC_PERMIT_CLOUD_DATABASE`, `ARC_PERMIT_CLOUD_FILES` |
| `ram_min`, `ram_wanted` | heap at run time beyond data and bss |

The SDK fills the interface list from what the game calls: a call through an interface
lists it as required unless the game declared it optional in `game.json`.

### The OS floor

Each interface version names the first OS that has it. The floor is the newest of those
over the **required** interfaces only; an optional interface does not raise it, since the
game has a fallback. A newer SDK with the same calls gives the same floor.

| Interface version | First OS |
| --- | --- |
| every interface at 1.0 | 0.2.0 |
| `audio` 1.1: the PCM stream | 0.2.22 |
| `audio` 1.2: stereo | 0.2.25 |
| `online` 1.1: the server module is no longer in the package | 0.2.22 |

When a later OS adds a minor, it gets a row here and in the SDK's table
(`sdk/tools/arclet_compat`). Where the SDK cannot tell which minor a call needs, it takes
the newest minor of that interface, so the floor errs high, never low.

### Store build policy

The Store may refuse to publish a package built with an SDK older than its policy. That
is a rule for uploading a release, not for players: a package already published keeps
running on every OS its manifest admits.

## Admission

One rule, the same in the firmware (`os/kernel/loader/fit.h`), the Store and Studio
Core (`sdk/tools/arclet_compat`), the CLI (which prints it) and Arclet Network
(`server/abi1.go`). The checks run in this order, and the first that fails is the reason:

| Code | Refused when |
| --- | --- |
| `format` | not an Arclet package, or format version 0 (pre-release): "rebuild with SDK 0.2 or newer" |
| `abi` | no segment has ABI major 1 |
| `isa` | no segment for this chip |
| `abi_minor` | the segment for this chip needs a newer ABI minor than the OS runs |
| `os` | `min_os` is newer than this OS |
| `interface` | a required interface is unknown here (names it) |
| `interface_version` | a required interface's version is newer than the OS has (names both) |
| `panel` | the panel is not in `panels` |
| `canvas` | no canvas of `canvas_min_w x canvas_min_h` in one of `canvas_formats` fits the panel |
| `input` | a required action, button, axis count or pointer cannot be had here |
| `hardware` | required hardware is missing (names it) |

A required action can be had in more than one way: `confirm` by A or a pointer tap,
`back` by B, `move` by the d-pad, a stick or the pointer. The admission never asks for a
particular button when an action would do.

The firmware runs the rule on every install and on every start. The Store runs it
against each console's profile before offering a package. Studio Core runs it against
the profile it simulates. Arclet Network runs the device-independent part (`format`,
`abi`, `interface`, `interface_version` against the newest published OS, and
`min_os >= os_floor`) before it accepts an upload, so a package cannot claim lower
requirements than its interfaces need.

The fixtures that every implementation runs are in the SDK, `sdk/tests/admission/`:
console profiles, manifests, and the expected code for each pair.

## Display

`display->info()` reports the panel (mono or colour), its size and orientation, the
canvas formats it can show and the safe insets. The game asks for a canvas with
`display->choose()`: its smallest and largest useful size, the formats it draws in and a
placement policy. The OS answers with a mode, which the game opens with `display->open()`.

- `ARC_CANVAS_FIT` (the SDK's default): the largest whole-number scale at which the
  canvas fits, centred, the rest of the panel black. Never stretched, never cropped.
- `ARC_CANVAS_NATIVE`: scale 1, the canvas is the panel; the game lays it out itself.

The canvas formats are `INDEX4` and `INDEX8` (palette indexes). A mono panel shows the
palette by brightness (`gfx->mono_map`). 160x120 and 128x64 are not modes: they are
only sizes a game may ask for, and sizes some panels have.

## Input

`input->info()` reports the buttons that can be pressed now, the analog axes and
whether there is a pointer. The pointer is in canvas coordinates: the OS maps the panel
through the open canvas mode. The SDK turns these into actions (`confirm`, `back`,
`move` and the game's own); which button or gesture makes an action depends on the
device. HOME is the system's.

## Removed with 0.x

`SystemApi` and `game_main(const SystemApi *)`; the fixed modes `ARC_GFX_COLOR16`,
`COLOR256`, `MONO` and `present_mono`; `local(op, ...)`; Arc Worlds (headers, IDs,
documentation and the Network endpoints); the `needs`/`uses` feature bits and the
`ARC_CAP_*` flags; `api_type`; the ACMP compatibility record (its fields are in the
manifest now, which the signature covers).
