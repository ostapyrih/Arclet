# MicroCity for Arclet

Unofficial port of [MicroCity 1.1](https://github.com/jhhoward/MicroCity) by James
Howard, based on upstream commit [`ae265f1`](https://github.com/jhhoward/MicroCity/tree/ae265f1923e9ac9789df601bb438faa29b7ae339).
The original game assets and the port are distributed under [GPL-3.0](LICENSE).
Build with the Arclet SDK in this repository:

```sh
./arclet build games/microcity
./arclet sim games/microcity --display mono --window
```

The D-pad moves the cursor, A opens the toolbar, and B confirms or builds.
Use **Save City** in the toolbar's save menu to keep your city. The port uses
an Arclet named save; original Arduboy EEPROM saves are not imported.
Arclet launches directly into the MicroCity menu, skipping the Arduboy
hardware recovery controls and boot logo.
