# Arclet

**Маленьке залізо. Безмежні світи.**

Arclet — відкрита портативна ігрова консоль на ESP32. Ігри — це невеликі підписані модулі (`.arc`),
які система завантажує і запускає без перепрошивки й перезавантаження. Рушій створений насамперед для кольорових екранів, але
працює і на моно-екранах 128×64; ігри Arduboy перекомпілюються з вихідного коду через шар
сумісності. Та сама гра працює на будь-якій збірці консолі й у симуляторі на комп'ютері.
Експериментальне середовище Java ME запускає й частину старих телефонних ігор `.jar`.

[English](README.md) · [Сайт](https://arclet.ostapyrih.com/) · [Документація для розробників](https://ostapyrih.github.io/Arclet-Docs/uk/)

> **Стан:** рання розробка. На прототипі з макетною платою працюють: завантажувач ігор і шар Arduboy,
> збереження, кольоровий і монохромний рушій та SDK, симулятор, підписані A/B оновлення системи через Wi-Fi,
> магазин, Bluetooth LE геймпади, експериментальне середовище Java ME та Arclet Network: Arclet ID, друзі, чат
> і Cloud Database для ігор. Settings, Games, Players, Arclet ID, Friends і Chat — системні застосунки, вшиті
> в прошивку; Store і Java ME ставляться з каталогу. Локальна гра через ESP-NOW ще попереду,
> хмарні збереження й онлайн-гра тестуються. ABI ігор, SDK та інструменти до 1.0
> змінюються вільно: ігри перезбираємо, а не тримаємо сумісність.

## Компоненти

| Частина | Де міститься | Що це |
| --- | --- | --- |
| **Arclet OS** | [`os/`](os/) | прошивка консолі: драйвери, завантажувач ігор, збереження, лаунчер, оновлення |
| **Arclet Engine** | [`engine/`](engine/) | реалізація ігрового API з SDK; працює у прошивці й симуляторі |
| **Arclet SDK** | [Arclet-SDK](https://github.com/ostapyrih/Arclet-SDK) | версійні заголовки, бібліотеки, інструменти ресурсів і збірки ігор |
| **Arclet CLI** | [Arclet-CLI](https://github.com/ostapyrih/Arclet-CLI) | встановлення SDK, створення проєктів, збірка, команди Network |
| **Arclet Studio** | [Arclet-Studio](https://github.com/ostapyrih/Arclet-Studio) | необов’язкове Studio Core для симуляції, профілювання, QEMU та USB |
| **Java ME** | [`apps/j2me/`](apps/j2me/DESIGN.md) | експериментальне середовище для частини CLDC 1.1 / MIDP 2.0; системна апка з каталогу |
| **Arclet Store** | [Arclet-Store](https://github.com/ostapyrih/Arclet-Store) | каталог ігор: окремий репозиторій, що збирає, підписує і публікує ігри на GitHub Pages; консолі ставлять їх по Wi-Fi |
| **Arclet Network** | [Arclet-Network](https://github.com/ostapyrih/Arclet-Network) | вебмагазин і кабінет розробника, Arclet ID та прив’язування консолей, онлайн-сервіси для ігор |
| **Arclet Docs** | [Arclet-Docs](https://github.com/ostapyrih/Arclet-Docs) | [сайт документації](https://ostapyrih.github.io/Arclet-Docs/uk/): CLI, SDK, Studio Core і публікація |

```
              Arclet-SDK: engine/include/arclet/system_api.h   (контракт)
             /                                      \
   SDK: ігри збираються з ним           Engine: реалізує його
                                          /                \
                                   OS (консоль)      Studio (емулятор / USB)
   Store: роздає підписані модулі .arc, зібрані з SDK
```

Ще в репозиторії: [`games/`](games/) (власні й портовані ігри), [`apps/`](apps/) (системні застосунки на внутрішньому System API та `arc::ui`: Settings, Games, Players, Arclet ID, Friends і Chat вшиті в прошивку, Store і Java ME ставляться з каталогу), [`third_party/`](third_party/)
(сторонній код прошивки), `keys/` (локальний ключ підпису, не в git).
Дизайн плат (схеми, PCB, завдання на корпуси) — в окремому репозиторії [Arclet-Hardware](https://github.com/ostapyrih/Arclet-Hardware).

## Розробка гри

Див. [швидкий старт](https://ostapyrih.github.io/Arclet-Docs/uk/start/) або [встановлення](https://ostapyrih.github.io/Arclet-Docs/uk/cli-install/), зокрема офлайн. Після встановлення CLI, SDK і компілятора Xtensa можна
працювати в будь-якому редакторі (зокрема VS Code) без цього репозиторію та GUI:

```sh
arclet new my-game "Моя гра"
cd my-game
arclet build                    # build/my-game.arc, версія SDK у game.json
arclet sim . --frames 90        # за наявності Studio Core
```

## Робота над Arclet OS

Команда `./arclet` керує ОС, а встановлена `arclet` працює з іграми.
Для збірки прошивки, вбудованих пакетів і тестів достатньо локальних
копій [SDK і Studio з перевіркою версій і хешів](os/tools/README.md) та адаптерів ОС.
Приватний доступ не потрібен. Підготуй кеш один раз, після цього можна збирати без мережі.

```sh
./arclet bootstrap-toolchain
./arclet test
./arclet build apps/store       # build/games/store.arc
./arclet run --profiles
./arclet run build/toolchain/sdk/sdk/examples/engine-demo --profile h1
./arclet flash                  # записує ОС на консоль через USB
```

`./arclet dev <аргументи>` викликає встановлену CLI з активного віртуального
середовища Python. Команди збірки й запуску не змінюють чернетку в магазині.
Для синхронізації використовуй `arclet services .` у теці гри.
Див. [опис переходу, команд і ключів](os/tools/README.md).

Потрібні Python 3 і компілятор C++, а для прошивки — [PlatformIO](https://platformio.org/) на Python 3.10+
(ESP-IDF 6.1 через платформу pioarduino; перша збірка завантажує інструменти й ESP-IDF, близько 15 хвилин).
Для емулятора потрібен Espressif QEMU, див. [налаштування Studio](os/sim/README.md).

```bash
pio run -e breadboard-mono            # зібрати прошивку
pio run -e breadboard-mono -t upload  # прошити
```

Журнал і серійна консоль вимкнені, доки комп'ютер не надішле `--arclet-dev` протягом 700 мс після старту
(лише збірки для розробки; [подробиці](os/README.md#developer-serial-commands-115200-baud)):

```bash
python3 os/tools/devconsole.py --port /dev/ttyUSB0 --env breadboard-mono --boot
pio device monitor --rts 0 --dtr 0   # журнал; U D L R A B натискають кнопки
```

Документація API та інструментів: [Українською](https://ostapyrih.github.io/Arclet-Docs/uk/) · [English](https://ostapyrih.github.io/Arclet-Docs/).

## Залізо

| Профіль плати | Екран | Звук | Стан |
| --- | --- | --- | --- |
| `breadboard-mono` | 1,3" SH1106 OLED 128×64, I²C | немає | робочий прототип |
| `devkit-color` | ST7789 320×240, SPI | підсилювач I²S | збирається; на залізі не перевірено |
| `gamepad-color` | ILI9341 320×240, SPI, без кнопок | п’єзо | збирається; на залізі не перевірено |
| `heltec-v3` | Heltec WiFi LoRa 32 V3: SSD1306 128×64, PRG = HOME, інших кнопок немає | немає | розрахований на геймпад; тестується |
| `h1-s3-r1` | Arclet H1: ST7789 320×240, 16 кнопок, стіки | підсилювач I²S | збирається; плату ще не виготовлено |
| `kodeck-v05` | Kodeck v0.5: ILI9341V 320×240, аналоговий стік і шість кнопок | MAX98357A I²S | працює на стенді (з 0.1.28) |

Прототип на макетній платі: ESP32-WROOM DevKit, 6 кнопок на GND (внутрішня підтяжка).

| Сигнал | GPIO |
| --- | --- |
| OLED SDA / SCL | 21 / 22 (живлення 3V3) |
| LEFT / UP / DOWN / RIGHT | 4 / 16 / 17 / 18 |
| B / A | 19 / 23 |
| HOME | затисни UP+DOWN+A+B на 1,5 с |

Нова плата — це один файл в [`os/boards/`](os/boards/): екран, кнопки й вихід звуку. Нове сімейство чипів — порт в [`os/port/`](os/port/); ядро й лаунчер не змінюються.

### Kodeck v0.5

Профіль `kodeck-v05` використовує [офіційну розпіновку](https://github.com/kodeckproject/kodeck-library/blob/main/src/KodeckConfig.h)
плати й стенда ESP32-S3 (16 МБ флешпам’яті, octal PSRAM). Підтримує екран ILI9341V 320×240,
шість кнопок, аналоговий стік, звук MAX98357A, microSD і показ рівня батареї.
Стік також працює як стрілки; для HOME затисни **L + R** на 1,5 с.
Коли підключено USB, біля батареї з'являється блискавка. Тачскрин не задіяний.

```bash
pio run -e kodeck-v05            # зібрати
pio run -e kodeck-v05 -t upload  # прошити через USB
```

Якщо завантажувач не запускається автоматично, затисни **X (BOOT)** під час скидання, а потім відпусти.
Перед першою прошивкою зроби копію наявної прошивки й даних: Arclet використовує власну таблицю розділів.

## Підтримка

Arclet безкоштовний і без реклами. Якщо він тобі подобається, підтримай розробку через
[GitHub Sponsors](https://github.com/sponsors/ostapyrih).

## Ліцензія

Вільний відкритий код. Система (`os/`, `engine/`) — **GPL-3.0-or-later**;
окремий SDK і його контракт API — **MIT**, тож ігри можуть мати будь-яку ліцензію,
зокрема закриту. Подробиці й виняток для ігор: [LICENSING.md](LICENSING.md).
Сторонній код має власні ліцензії: Arduboy2 (BSD-3-Clause), ArduBreakout (LGPL-2.1).
