# Arclet SDK

> Основна версія документації англійська: [sdk/docs/en](../en/README.md).

Ігри для Arclet пишуться на C/C++ і збираються у модуль `.arc`: код, дані, таблиця релокацій, метадані та підпис. Система завантажує модуль у пам'ять і викликає `game_main(const SystemApi *sys)`. Уся робота з залізом іде через `SystemApi`, тому одна й та сама гра працює на будь-якій збірці консолі (моно 128×64 чи кольоровий 320×240, з динаміком чи без) і в симуляторі на комп'ютері.

## Швидкий старт

```bash
./arclet new games/my-game "Моя гра"   # нова гра з шаблону
./arclet run games/my-game              # емулятор ESP32 із профайлером
./arclet run games/my-game --port /dev/ttyUSB0  # запуск на платі через USB
./arclet sim games/my-game --frames 90 --snap 90 --out shots   # без вікна: знімок кадру 90
./arclet build games/my-game            # підписаний модуль build/games/my-game.arc
./arclet flash                          # запис dev-прошивки на консоль по USB
./arclet test                           # тести SDK: підписи і прогін усіх ігор у симуляторі
```

Потрібно: Python 3, компілятор C++ (clang або gcc) для симулятора, PlatformIO для збірки під консоль.

## Документи

| Документ | Про що |
|---|---|
| [Перша гра](first-game.md) | покроково: шаблон, малювання, керування, звук, збереження |
| [Довідник API](api.md) | усі функції `SystemApi` і обгортки `arc::` |
| [Ресурси](assets.md) | PNG → спрайти, тайлмапи, палітра; шрифти; музика; переклади |
| [Симулятор](simulator.md) | вікно, headless-режим для CI, запис вводу, знімки, звук |
| [Портування з Arduboy](porting-arduboy.md) | як запустити гру Arduboy2 без змін або з мінімальними |

## Що всередині модуля

```
games/<id>/
  game.json      id, назви uk/en, тип (native | arduboy), версія, автор, режими дисплея, ліцензія
  *.cpp, *.c     код гри
  assets.json    (необов'язково) список ресурсів для конвертера
```

`game.json`:

```json
{"id": "my-game", "name": {"en": "My Game", "uk": "Моя гра"}, "type": "native",
 "version": "1.0.0", "author": "Я", "display": ["color", "mono"], "license": "MIT", "ram": 20000,
 "requires": {"buttons": ["dpad", "a"]}, "uses": {"buttons": ["b", "x"], "features": ["audio"]}}
```

- `display`: де гра може працювати. Гра лише для `color` не запуститься на моно-консолі; лаунчер це перевіряє.
- `requires` / `uses`: без чого в гру не пограти, і що вона використає, якщо є. Кнопки: `up down left right a b x y l1 r1 l2 r2 start select l3 r3` або групи `dpad` і `core` (хрестовина + A + B, набір Arduboy). Ще `"axes": 2|4` (аналогові стіки) і `features`: `audio net sd rumble`. Консолі бувають від шести кнопок Arduboy до повного геймпада: лаунчер позначає гру, якій бракує чогось на цьому пристрої, і каже чого. У грі `arc_sys->caps()` повідомляє, що є зараз (геймпад може підключитися пізніше). Типово: кнопки `core`.
- `ram`: скільки DRAM треба грі понад власні дані (полотно, буфери). Полотно 160×120 у 4 bpp займає 2×9,6 КБ (подвійний буфер).

## Підпис модулів

Кожен `.arc` підписаний Ed25519. При першій збірці створюється твій ключ розробника `keys/dev.key` (не потрапляє в git). Прошивка, зібрана на твоїй машині в режимі розробника (`ARCLET_DEV_MODE=1`), довіряє цьому ключу і приймає непідписані модулі. Релізна прошивка приймає лише модулі, підписані ключем проєкту (`keys/project.pub`). Зіпсований або змінений модуль не завантажиться.

Видавці підписують власним ключем, за який ручається кореневий ключ сертифікатом. Сертифікат їде всередині кожного `.arc`, який вони підписали:

    python3 sdk/tools/arckeys.py publisher studio-x                    # keys/publishers/studio-x.key
    python3 sdk/tools/arckeys.py cert keys/dev.key keys/publishers/studio-x.pub "Studio X" studio-x.cert
    ARCLET_SIGN_KEY=keys/publishers/studio-x.key ARCLET_SIGN_CERT=studio-x.cert ./arclet build games/my-game

Кожен `.arc` містить код для кожного підтримуваного чипа (ESP32, ESP32-S3; згодом RISC-V); `./arclet build` збирає всі, а консоль завантажує свій.
