//   >>>>>  T-I-N-Y  D-U-N-G-E-O-N v2.0.1 for ATTINY85  MIT License <<<<
//						Tinyjoypad rev2 compatible
//                   Developer: Sven B 2021-2026
//              Contact EMAIL: Lorandil@gmx.de

//  Tiny Dungeon is free software: you can redistribute it and/or modify
//  it under the terms of the MIT License.
  
//  This program is distributed in the hope that it will be useful,
//  but WITHOUT ANY WARRANTY; without even the implied warranty of
//  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
//  MIT License for more details.

// Resources:
// ----------
// A SSD1306 library for I2C is required:
// - for ATtiny85 
//   - a modified version of the <ssd1306xled> library by Tinusaur/Neven Boyanov/Tejashwi Kalp Taru is required
//   or 
//   - the FastTinyDriver by Electro L.I.B (provided unter GPLv3)
// - for all other micro controllers the Adafruit_SSD1306 library is used.
//
// Because the Arduino IDE doesn't come with ATtiny85 support, a suitable core is also required:
//   To stuff all code and data into the 8192 bytes of the ATtiny85
//   the ATTinyCore (v1.5.2) by Spence Konde is recommended.
//   The core is available at github: [https://github.com/SpenceKonde/ATTinyCore], just add the
//   following board manager to the Arduino IDE: [http://drazzy.com/package_drazzy.com_index.json]
//   Please enable LTO (link time optimization) and disable 'millis()' and
//   'micros()' and set the PLL to 16MHZ Internal PLL.

#include "dungeon.h"
#include "TinyJoypadUtils.h"
#include "soundFX.h"

static Dungeon theDungeon;

// Keep this notice in the downloadable Arclet binaries as well as in LICENSE.
static const char tinyDungeonLicense[] = R"(MIT License

Copyright (c) 2021-2026 Lorandil

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
)";

/*--------------------------------------------------------*/
void setup()
{
  // Reference the notice through the compiler so linker GC keeps it.
  asm volatile("" : : "r"(tinyDungeonLicense));

  // initialize the pins (and serial port if present)
  InitTinyJoypad();

  // switch to vertical addressing mode
  InitDisplayVertical();
}

/*--------------------------------------------------------*/
void loop()
{
  theDungeon.gameLoop();
}
