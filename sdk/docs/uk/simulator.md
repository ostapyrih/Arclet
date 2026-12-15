# Симулятор

Гра збирається під комп'ютер (macOS / Linux) і працює на тому самому рушії, що й консоль (`engine/`): графіка, текст, мікшер і збереження ті самі.

```bash
./arclet sim games/my-game --window                 # вікно, клавіатура, звук (потрібен SDL2)
./arclet sim games/my-game --display mono --window  # моно-консоль 128×64
```

Клавіші: стрілки або WASD, A = Z або J, B = X або K, X = C або U, Y = V або I, L1 = Q, R1 = E, L2 = 1, R2 = 3, START = Enter, SELECT = Backspace або Tab, L3 = F, R3 = G, HOME = Esc. З `--buttons core` працюють лише шість кнопок найменшої консолі, і `caps()` це повідомляє: так видно, чи гра там грається.

## Без вікна (CI)

Типовий режим, коли нема `--window` або SDL2. Час віртуальний, тому прогін детермінований: однаковий ввід дає однакові кадри.

```bash
build/sim/my-game --frames 300 --input run.txt --snap 60,300 --out shots --wav run.wav
```

| Параметр | Опис |
|---|---|
| `--display mono\|color` | тип консолі (типово color, 320×240) |
| `--frames N` | після N кадрів просити вийти (як HOME); якщо гра ігнорує 60 кадрів, її зупиняє «система» |
| `--input FILE` | сценарій кнопок: рядки `<кадр> <кнопки>`, напр. `30 A+RIGHT`, `45 -` |
| `--record FILE` | записати натискання у вікні в такий самий файл |
| `--snap 1,60,120` | зберегти ці кадри в PNG і надрукувати їхній хеш |
| `--out DIR` | куди класти PNG |
| `--wav FILE` | записати звук |
| `--saves DIR` | де зберігати збереження гри (типово `sim_saves`) |
| `--lang en\|uk` | мова системи (типово en, як на консолі) |
| `--buttons full\|core` | усі 16 кнопок (типово) або лише хрестовина + A + B, як на найменшій консолі |
| `--heap-kib N` | розмір внутрішньої купи гри в КіБ (типово 160) |
| `--psram-kib N` | розмір зовнішньої купи гри в КіБ (типово 0, без PSRAM) |

Хеші кадрів можна порівнювати з еталонними в CI. `./arclet test` проганяє всі ігри з `games/` на обох типах дисплея.

## Перевірка пам’яті й ресурсів пакета

```bash
./arclet sim games/my-game --display mono --heap-kib 96 --psram-kib 0 --frames 120
./arclet run --profiles
./arclet run games/my-game --profile breadboard-mono
./arclet run games/my-game --profile kodeck-v05
```

Настільний симулятор перевіряє мінімум `ram` з урахуванням заданих бюджетів
купи. Файл `resources` у ньому доступний через `resource_read()`;
`resource_map()` недоступний. Команда `./arclet run` запускає справжній
завантажувач прошивки в емуляторі QEMU у Studio. Перевір `flash_xip: true`
і `flash_xip: false`, щоб протестувати відображення з флешу та виконання з RAM
із читанням ресурсів блоками.

Профіль `kodeck-v05` відтворює екран 320×240, 8 МіБ PSRAM, стік і звук через
SDL2. `--sd-card IMAGE` підключає FAT-образ із записом, а `--battery 25` задає
рівень заряду. Перед форматуванням порожнього образу Arclet просить
підтвердження. Клавіші й обмеження описані в
[документації Studio](../../../studio/README.md#arclet-studio).

## SDL2

Вікно потребує SDL2 (`sdl2-config` у PATH): на macOS `brew install sdl2`, на Debian/Ubuntu `sudo apt install libsdl2-dev`. Без нього симулятор збирається лише в headless-режимі.
