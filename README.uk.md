# Arclet

**Маленьке залізо. Безмежні світи.**

Arclet — відкрита портативна ігрова консоль на ESP32. Ігри — це невеликі підписані модулі (`.arc`),
які система завантажує і запускає без перепрошивки й перезавантаження. Рушій створений насамперед для кольорових екранів, але
працює і на моно-екранах 128×64; ігри Arduboy перекомпілюються з вихідного коду через шар
сумісності. Та сама гра працює на будь-якій збірці консолі й у симуляторі на комп'ютері.

[English](README.md)

> **Стан:** рання розробка. Фази 0–5 завершено: завантажувач, шар Arduboy, збереження, рушій, SDK,
> симулятор, шари платформи (HAL, capabilities, `.arc` під кілька чипів), лаунчер, Wi-Fi з підписаними
> A/B оновленнями системи, магазин з онлайн-API для ігор, а також Bluetooth LE геймпади (Phase 6:
> Xbox Wireless Controller працює, гра стає на паузу, коли геймпад відключився; гра через ESP-NOW ще попереду).
> До версії 1.0 API для ігор і формат `.arc` можуть змінюватися, ігри перезбираються разом із системою.

## Компоненти

| Частина | Де міститься | Що це |
| --- | --- | --- |
| **Arclet OS** | [`os/`](os/) | прошивка консолі: драйвери, завантажувач ігор, збереження, лаунчер, оновлення |
| **Arclet Engine** | [`engine/`](engine/) | реалізація ігрового API з SDK; працює у прошивці й симуляторі |
| **Arclet SDK** | [Arclet-SDK](https://github.com/ostapyrih/Arclet-SDK) | версійні заголовки, бібліотеки, інструменти ресурсів і збірки ігор |
| **Arclet CLI** | [Arclet-CLI](https://github.com/ostapyrih/Arclet-CLI) | встановлення SDK, створення проєктів, збірка, команди Network |
| **Arclet Studio** | [Arclet-Studio](https://github.com/ostapyrih/Arclet-Studio) | необов’язкове Studio Core для симуляції, профілювання, QEMU та USB |
| **Arclet Store** | [Arclet-Store](https://github.com/ostapyrih/Arclet-Store) | каталог ігор: окремий репозиторій, що збирає, підписує і публікує ігри на GitHub Pages; консолі ставлять їх по Wi-Fi |
| **Arclet Network** | [Arclet-Network](https://github.com/ostapyrih/Arclet-Network) | вебмагазин і кабінет розробника, Arclet ID та прив’язування консолей, онлайн-сервіси для ігор |

Ще в репозиторії: [`games/`](games/) (власні й портовані ігри), [`apps/`](apps/) (системні апки з каталогу, як-от магазин), [`third_party/`](third_party/)
(бібліотека Arduboy2 без змін), `hardware/` (робота над платою), `keys/` (локальний ключ підпису, не в git).

## Розробка гри

Див. [встановлення CLI](https://github.com/ostapyrih/Arclet-CLI#readme)
з репозиторію або офлайн. Після встановлення CLI, SDK і компілятора Xtensa можна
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

Документація SDK: [English](https://github.com/ostapyrih/Arclet-SDK/blob/main/sdk/docs/en/README.md) · [Українською](https://github.com/ostapyrih/Arclet-SDK/blob/main/sdk/docs/uk/README.md).

## Kodeck v0.5

Профіль `kodeck-v05` використовує [офіційну розпіновку](https://github.com/kodeckproject/kodeck-library/blob/main/src/KodeckConfig.h)
плати й стенда ESP32-S3 (16 МБ флешпам’яті, octal PSRAM). Підтримує екран ILI9341V 320×240,
шість кнопок, аналоговий стік, звук MAX98357A, microSD і показ рівня батареї.
Стік також працює як стрілки; для HOME затисни **L + R** на 1,5 с.
Тачскрин і визначення живлення від USB не задіяні. Потрібна перевірка на фізичній консолі.

```bash
pio run -e kodeck-v05            # зібрати
pio run -e kodeck-v05 -t upload  # прошити через USB
```

Якщо завантажувач не запускається автоматично, затисни **X (BOOT)** під час скидання, а потім відпусти.
Перед першою прошивкою зроби копію наявної прошивки й даних: Arclet використовує власну таблицю розділів.

## Ліцензія

Вільний відкритий код. Система (`os/`, `engine/`) — **GPL-3.0-or-later**;
Окремий SDK і його контракт API — **MIT**, тож ігри можуть мати будь-яку ліцензію,
зокрема закриту. Подробиці й виняток для ігор: [LICENSING.md](LICENSING.md).
Сторонній код має власні ліцензії: Arduboy2 (BSD-3-Clause), ArduBreakout (LGPL-2.1).
