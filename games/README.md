# Games

Each folder is one game: `game.json` plus its sources (or a pointer to vendored sources).
`./arclet flash` builds every game here into the firmware image, except games with
`"embedded": false` in `game.json`: those are Store-only (they still build with
`./arclet build` and can be published in the [Arclet-Store](https://github.com/ostapyrih/Arclet-Store)).

| Game | Type | Licence |
| --- | --- | --- |
| `engine-demo` | native, Engine API (colour and mono) | MIT (`LICENSE-MIT`) |
| `ardubreakout` | Arduboy, unchanged source from `third_party/arduboy2/examples` | LGPL-2.1 |
| `arduventure` | Arduboy port, Store-only (not in firmware) | MIT (`LICENSE`) |
| `online-clock` | native, the online API | MIT (`LICENSE-MIT`) |
