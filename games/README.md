# Games

Each folder is one game: `game.json` plus its sources (or a pointer to vendored sources).
Games here build with `./arclet build` and can be published in the
[Arclet Store](https://github.com/ostapyrih/Arclet-Store). Firmware only embeds
games that explicitly set `"embedded": true` in `game.json`. The SDK examples
are in [Arclet-SDK](https://github.com/ostapyrih/Arclet-SDK/tree/main/sdk/examples).

| Game | Type | Licence |
| --- | --- | --- |
| `ardubreakout` | Arduboy2 example sketch, changed only to honour HOME | LGPL-2.1 |
| `arduventure` | Arduboy port, Store-only (not in firmware) | MIT code, assets reserved (`LICENSE`) |
| `microcity` | Arduboy port of James Howard's MicroCity, Store-only | GPL-3.0 (`LICENSE`) |
| `tinydungeon` | Arduboy port of Lorandil's TinyDungeon, Store-only | MIT (`LICENSE`) |
| `two-doors` | Platformer made of scenes in Arclet Studio, Store-only | MIT |
