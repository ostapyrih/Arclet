# ArduBreakout

This is the source used to publish ArduBreakout in Arclet Store. The
[upstream Arduboy2 sketch](https://github.com/MLXXXp/Arduboy2/tree/master/examples/ArduBreakout)
is distributed under the [GNU LGPL 2.1 or later](COPYING.LESSER). Copyright
and modification notices are in [`ArduBreakout.ino`](ArduBreakout.ino).
[`cover.svg`](cover.svg) is the Store artwork.

To build locally, run `arclet build games/ardubreakout` from the Arclet root with Arclet-CLI installed.

## Arclet port changes

For 0.1.2, the title, pause and high-score loops honour the Arclet system exit request. It supports Mono and Color. The original source notices and LGPL terms in COPYING.LESSER still apply.
