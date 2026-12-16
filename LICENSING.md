# Licensing

Arclet is free and open source. Different parts carry different licences, so that the system
stays open while games can be released under any licence their authors choose.

| Path | Licence | Why |
| --- | --- | --- |
| `os/` | [GPL-3.0-or-later](LICENSE) | the console firmware: forks and modified firmware stay open |
| `engine/` | [GPL-3.0-or-later](LICENSE) | the engine is part of the firmware and of the simulator |
| `os/sim/`, [Studio release support](https://github.com/ostapyrih/Arclet-Studio) | [GPL-3.0-or-later](LICENSE) | OS simulator and pinned Studio support |
| SDK API contract | [MIT](https://github.com/ostapyrih/Arclet-SDK/blob/main/engine/include/LICENSE) | the API contract (`system_api.h`, `arc_format.h`) that games compile against |
| SDK release | [MIT](https://github.com/ostapyrih/Arclet-SDK/blob/main/sdk/LICENSE) | headers, tools, runtime and the Arduboy layer that end up in or build games |
| SDK examples | [MIT](https://github.com/ostapyrih/Arclet-SDK/blob/main/sdk/examples/LICENSE-MIT) | example games, free to copy |
| `apps/` | [GPL-3.0-or-later](LICENSE) | system apps (the Store and the Java ME runtime): part of the system, installed from the catalog |
| `games/ardubreakout` | LGPL-2.1 | upstream licence |
| `games/arduventure` | [MIT code, assets reserved](games/arduventure/LICENSE) | upstream code licence; the story, characters, art and music are not MIT |
| `games/microcity` | [GPL-3.0](games/microcity/LICENSE) | upstream licence, code and assets |
| `games/tinydungeon` | [MIT](games/tinydungeon/LICENSE) | upstream licence |
| `hardware/` (except the file below) | [GPL-3.0-or-later](LICENSE) | board and case design work, under the repository licence |
| `hardware/kicad/arclet.pretty/PS5_Hall_Stick.kicad_mod` | [CC BY-SA 4.0](hardware/kicad/arclet.pretty/README.md) | derived from an upstream footprint |
| Arduboy2, in the [SDK](https://github.com/ostapyrih/Arclet-SDK/tree/main/third_party/arduboy2) | BSD-3-Clause | upstream licence, unchanged |
| `third_party/qrcodegen` | MIT | Project Nayuki QR Code generator v1.8.0, licence in source headers |

## Games are not covered by the GPL

A game talks to the system only through the SDK’s `SystemApi` function table (MIT) and is linked only with MIT SDK code.
As an additional permission under section 7 of the GPL-3.0, the Arclet contributors state that
a game module (`.arc`) that uses Arclet only through that interface is not a work based on
Arclet OS, Arclet Engine or Arclet Studio, even when the system loads it into memory and runs it,
and even when the simulator compiles it together with the engine for local testing.
Game authors may license their games however they like, including as closed source.

## Contributing

By sending a contribution you agree that it is licensed under the licence of the part it
changes, as listed above.
