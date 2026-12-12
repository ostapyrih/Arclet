# Arduventure — notices

## Upstream game

**Arduventure**, Arduboy version 1.0.1 (2017–2018), by **TEAM a.r.g.**:

- JO3RI Gantois
- Gavin Atkin
- Olivier Huard
- Siegfried Croes
- Additional level design: Jace Atkin

Upstream project: <https://github.com/Team-ARG-Museum/ID-46-Arduventure> (`ARDU_AB/`).
The original game is also documented at <http://www.team-arg.org/ardu-manual.html>.

Arduventure's source code is released under the MIT licence, reproduced in
[`LICENSE`](LICENSE). The upstream licence says explicitly that the story, characters,
sprites, tiles, design and art are copyrighted to TEAM a.r.g. and are **not** covered by
the MIT licence.

## What this port is

This is an **unofficial native port for Arclet**, made by the Arclet contributors. It is
not made, endorsed or supported by TEAM a.r.g.

The port recompiles the complete v1.0.1 game through Arclet's Arduboy compatibility layer.
It is not a remake and contains no new story, characters or art. Game code and game data
are the upstream v1.0.1 files, with the small changes described in [`README.md`](README.md).

## Licensing of this directory

| Part | Licence |
| --- | --- |
| Port changes to Arduventure and build metadata | MIT |
| Original Arduventure code | MIT, Copyright (c) 2018 TEAM a.r.g. |
| Story, characters, sprites, tiles, design and art | Copyright TEAM a.r.g.; not MIT |
| Music and song data (`songs.h`) | Copyright TEAM a.r.g.; not MIT |
| ATMlib player (`ATMlib.h`, `ATMlib.cpp`) | BSD-3-Clause, Copyright (c) TEAM a.r.g. and Davey Taylor |

The MIT text in [`LICENSE`](LICENSE) applies to the Arduventure code. The original game
assets are included only as part of Arduventure. This port grants no licence to extract,
reuse or distribute them separately, and it does not change their copyright.

## ATMlib

The original game plays music through ATMlib, the tracker player by TEAM a.r.g. and Davey
Taylor (<https://github.com/T-arg/ATMlib>, BSD-3-Clause). Arclet has no AVR timer
interrupt or speaker pin, so `ATMlib.cpp` is a portable reimplementation of the ATMlib
player. It keeps the upstream song format, parser, tempo and effect behaviour and sends
each of the four ATM channels to an Arclet mixer voice. The song data in `songs.h` is
unchanged from upstream v1.0.1.

## Arclet

Arclet is the open ESP32 game console and SDK this port targets:
<https://github.com/ostapyrih/Arclet>. The Arduboy2 compatibility layer, EEPROM shim,
mixer, build tools and the simulator come from Arclet and keep their own licences.

## Redistribution status

The upstream MIT licence does not grant permission to redistribute the copyrighted
assets, including in a port. No separate permission for public Arclet Store
distribution is documented here. This port is free, with no ads, DRM or monetisation.

If you are a rights holder and want this port changed or removed, please open an issue in
the Arclet repository.
