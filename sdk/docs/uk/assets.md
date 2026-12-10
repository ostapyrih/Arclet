# Ресурси

Поклади `assets.json` у теку гри. При збірці (`./arclet build`, `./arclet sim`) конвертер `sdk/tools/arcasset.py` перетворює файли на C-заголовок `assets.h`, який гра підключає `#include "assets.h"`. Нічого додатково ставити не треба: PNG читається власним кодом.

```json
[
  {"type": "palette", "name": "pal",    "file": "pal.png"},
  {"type": "sprite",  "name": "hero",   "file": "hero.png", "frame": [16, 16], "bpp": 4},
  {"type": "sprite",  "name": "tiles",  "file": "tiles.png", "frame": [8, 8], "bpp": 4, "transparent": 255},
  {"type": "tilemap", "name": "level1", "tiles": "tiles", "file": "level1.csv"},
  {"type": "font",    "name": "pixel",  "file": "pixel.bdf"},
  {"type": "sample",  "name": "boom",   "file": "boom.wav"},
  {"type": "song",    "name": "theme",  "file": "theme.song"},
  {"type": "strings", "name": "text",   "file": "strings.json"}
]
```

## Палітра і спрайти

- `palette`: кольори картинки по порядку (зліва направо, зверху вниз) стають палітрою `pal[]` (RGB565). У грі: `sys->gfx_palette(0, pal_count, pal)`. Без палітри використовується стандартна.
- `sprite`: аркуш кадрів `frame: [w, h]` (кадри зліва направо, потім рядками). Пікселі з альфою < 128 стають прозорим індексом (`transparent`, типово 0; 255 = без прозорості). Колір, якого нема в палітрі (для 4 bpp у перших 16 кольорах), дає попередження і замінюється найближчим. Попередження буде й тоді, коли видимий колір збігся з прозорим індексом.
- `tilemap`: CSV з номерами плиток, −1 = порожньо. Спрайт плиток має стояти в списку раніше.

## Шрифти

`.txt` у форматі системних шрифтів (див. `engine/fonts/main_5x7.txt`: заголовок `font <name> <w> <h> spacing=1 line_gap=1 [proportional]`, далі `glyph U+0410 А` і рядки з `#`/`.`) або `.bdf` з будь-якого редактора піксельних шрифтів. У грі: `arc::font(pixel)`.

## Звук

- `sample`: WAV PCM 8 або 16 біт, береться перший канал, частота знижується до 11 025 Гц (`"max_rate"` змінює межу).
- `song`: текстовий трекер.

```
tempo 110            # мс на рядок
channels 2
loop 0               # з якого рядка повторювати (без цього рядка: один раз)
sample 1 boom        # канал 1 може грати семпл boom (хвиля S)
C-5 A Q | C-3 C T    # нота, гучність 0-F, хвиля: Q меандр, T трикутник, N шум, S семпл
... | ...            # ... тримати ноту
=== 0 Q | === 0 T    # === відпустити
```

## Переклади

`strings.json`:

```json
{"en": {"start": "Start", "score": "Score"},
 "uk": {"start": "Почати", "score": "Рахунок"}}
```

Дає `text` і константи `TEXT_START`, `TEXT_SCORE`. `arc::tr(text, TEXT_START)` повертає рядок мовою системи. Англійська обов'язкова: вона є запасною для відсутніх перекладів, про кожен з яких конвертер попередить.
