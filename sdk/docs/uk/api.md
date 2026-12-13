# Довідник API

Заголовки: `<arclet/system_api.h>` (таблиця функцій `SystemApi`, мова C) і `<arclet/arclet.h>` (те саме плюс короткі обгортки `arc::` для C++ і глобальний `arc_sys`). Поки до релізу ABI не зафіксований. До Arclet 1.0 таблиця може змінюватися як завгодно, ігри перезбираються разом із системою, а завантажувач приймає лише модулі, зібрані саме під його ABI. Правила сумісності почнуться з 1.0. Що вміє пристрій (кнопки, осі, екран, звук, пам'ять), повідомляє `caps()`.

## Система

| Функція | Опис |
|---|---|
| `system_version()` | рядок версії ОС |
| `display_class()` | `ARC_DISPLAY_MONO` або `ARC_DISPLAY_COLOR` |
| `language()` | `ARC_LANG_EN` / `ARC_LANG_UK` із налаштувань |
| `battery_percent()` | 0..100, −1 якщо невідомо |
| `should_exit()` | ≠0 після HOME: збережись і поверни з `game_main` |
| `exit_to_launcher()` | гра сама просить вийти |
| `poll_event()` | `ARC_EVENT_PAUSE / RESUME / EXIT / NONE` |
| `rumble(ms)` | вібрація геймпада, якщо є |
| `log(msg)` | рядок у серійну консоль / stdout симулятора |

## Час і кадри

| Функція | Опис |
|---|---|
| `set_frame_rate(fps)` | частота кадрів, типово 30 |
| `next_frame()` | чекає наступного кадру, оновлює кнопки; повертає мс від попереднього |
| `frame_count()` | номер кадру |
| `millis()`, `micros()`, `delay_ms(ms)` | час; стоїть, поки система тримає гру на паузі (відключився геймпад) |
| `random32()` | апаратний генератор випадкових чисел (у симуляторі детермінований) |

## Ввід

Знімок стану оновлюють `next_frame()` або `input_update()`.

| Функція | Опис |
|---|---|
| `buttons_held()` | утримувані кнопки (`ARC_BTN_*`) |
| `buttons_pressed()` / `buttons_released()` | змінилися в цьому кадрі |
| `button_frames(btn)` | скільки кадрів утримується, 0 = відпущена |
| `set_repeat(delay_ms, rate_ms)` / `buttons_repeat()` | автоповтор для меню |
| `input_sources()` | `ARC_INPUT_BUTTONS`, `ARC_INPUT_GAMEPAD` |
| `stick(axis)` | 0 lx, 1 ly, 2 rx, 3 ry: −32767..32767, y від'ємний = вгору (0 без стіка). Стіки плати, а без них — підключеного Bluetooth-геймпада |

## Графіка

Одне полотно з індексованими кольорами. `gfx_begin(mode)`: `ARC_GFX_COLOR16` / `ARC_GFX_COLOR256` (160×120), `ARC_GFX_MONO` (128×64). Повертає <0, якщо режим не підтримується (кольоровий на моно-консолі) або бракує пам'яті.

| Функція | Опис |
|---|---|
| `gfx_width()`, `gfx_height()` | розмір полотна |
| `gfx_palette(first, n, rgb565)` | задати кольори палітри |
| `gfx_mono_map(levels)` | яскравість 0..16 для кожного кольору в моно; NULL = за яскравістю |
| `gfx_remap(from, to)` | малювати `from` як `to` (from==to скидає) |
| `gfx_camera(x, y)` | зсув для спрайтів і тайлмапів |
| `gfx_clip(x, y, w, h)` | обрізання; w ≤ 0 = усе полотно |
| `gfx_clear`, `gfx_pixel`, `gfx_get_pixel`, `gfx_line`, `gfx_rect`, `gfx_fill_rect`, `gfx_circle`, `gfx_fill_circle` | примітиви |
| `gfx_sprite(s, frame, x, y, flags)` | спрайт 4/8 bpp, прозорий колір, `ARC_FLIP_X/Y` |
| `gfx_tilemap(m, x, y)` | тайлмап; малюються лише видимі плитки |
| `gfx_end_frame()` | показати кадр (подвійний буфер: можна одразу малювати наступний) |

Старіший шлях для ігор у стилі Arduboy: `present_mono(frame)` з буфером 1024 байти. На кольоровому екрані система показує його у двоколірній темі з цілим масштабом (2× на 320×240).

## Текст

| Функція | Опис |
|---|---|
| `font_builtin(id)` | `ARC_FONT_SMALL` (великі літери, пропорційний), `ARC_FONT_MAIN` (5×7), `ARC_FONT_LARGE` (10×16) |
| `text_font(f)` | вибрати шрифт (вбудований або свій з конвертера) |
| `text_draw(s, x, y, c, align)` | UTF-8, `\n`, вирівнювання `ARC_ALIGN_LEFT/CENTER/RIGHT` відносно x; повертає ширину |
| `text_width(s)` | ширина в пікселях |
| `text_box(s, x, y, w, c, align)` | перенесення слів у ширину w; повертає висоту |
| `tr(table, id)` | рядок мовою системи, якщо перекладу нема, то англійською |

Усі шрифти мають латиницю, українську і російську кирилицю (зокрема ґ, є, і, ї) та знаки ’ « » – — … ° №. Невідомий символ малюється як `?`.

## Звук

4 канали, 22 050 Гц. Хвилі: `ARC_WAVE_SQUARE`, `TRIANGLE`, `NOISE`, `SAMPLE`.

| Функція | Опис |
|---|---|
| `snd_note(ch, wave, hz, vol, ms)` | нота; vol 0..15; ms 0 = до `snd_stop` |
| `snd_sample(ch, s, vol)` | семпл (int8) |
| `snd_stop(ch)` | тиша на каналі |
| `music_play(song)`, `music_stop()`, `music_playing()` | трекерна музика; ефекти мають пріоритет над музикою на своєму каналі |
| `tone`, `tone_sequence`, `tone_stop`, `tone_playing` | простий одноголосий звук (формат ArduboyTones), канал 0 |

На п'єзо звучить лише канал 0. Вихід (немає / п'єзо / ЦАП / I²S) задає профіль заліза, гра про нього не знає.

## Збереження

У кожної гри до 4 КБ: 4 слоти і пари ключ-значення.

| Функція | Опис |
|---|---|
| `save_load(slot, buf, n)` / `save_store` / `save_erase` | слоти 0..3 |
| `kv_get(key, buf, n)` / `kv_set` | ключ 1..32 символи, не починається з `#` |

Результат: кількість байтів, 0 = запису нема, <0 = помилка (`ARC_SAVE_EQUOTA` тощо).

## Онлайн

Для ігор, що вказують `net` у `game.json` (`"uses": {"features": ["net"]}`, або `requires`, якщо
без мережі гра не має сенсу) разом з адресами, до яких звертаються:

```json
"uses": {"features": ["net"]},
"net": {"hosts": ["api.example.org"]}
```

На першому запуску консоль питає гравця, чи можна грі в інтернет. Приклад: [`sdk/examples/online-clock`](../../examples/online-clock).

| Функція | Опис |
|---|---|
| `net_status()` | `ARC_NET_ONLINE`, `ARC_NET_CONNECTING`, `ARC_NET_OFF` або `ARC_NET_DENIED` (немає `net` у game.json, або гравець не дозволив) |
| `arc_network_status(sys)` / `arc::networkStatus()` | З Wi-Fi повертає ARC_NET_ONLINE для готового сервера або ARC_NETWORK_UNAVAILABLE. Studio підтримує ARCLET_SIM_NETWORK=online, unavailable, connecting, denied, off. |
| `time_unix()` | секунди UTC з мережі; 0, поки консоль не синхронізувала годинник. Працює для всіх ігор |
| `http_get(url, buf, n, &status)` | HTTPS GET у `buf`; повертає довжину відповіді або `ARC_NET_E*`. Лише `https://` до вказаних адрес. Блокує до ~20 с: спершу намалюй кадр «завантаження» |
| `content_save(name, data, n)` / `content_load(name, offset, buf, n)` / `content_size` / `content_erase` | власні завантажені файли гри (рівні, картинки), разом 256 КБ, видаляються з грою. Імена: 1..24 символи з `a-z 0-9 _ . -` |

Помилки: `ARC_NET_EDENIED`, `ARC_NET_EOFFLINE`, `ARC_NET_EHOST` (не https або адреси нема в
списку), `ARC_NET_ETOOBIG` (відповідь не влазить), `ARC_NET_EFAIL` (див. `status`). У симуляторі
мережі немає, а контент лежить поруч зі збереженнями.

## Публікація в магазині

Магазин — це репозиторій [Arclet-Store](https://github.com/ostapyrih/Arclet-Store): додай свою гру
до його `store.json` через pull request. Заповни в `game.json` `version`, `description` (`en`, `uk`),
`genre`, `license` і `source_url`; магазин пропонує оновлення, коли `version` росте.

## Обгортки `arc::` (C++)

`frameRate, nextFrame, running, held, pressed, released, repeat, width, height, clear, pixel, line, rect, fillRect, circle, fillCircle, sprite, tilemap, camera, endFrame, font, text, tr, note, music, load/store<T>, kvGet/kvSet<T>`. Вони лише скорочують виклики `arc_sys->...` і не додають коду.

## Обмеження модулів

- Немає стандартної бібліотеки C/C++ із системи. Є `memcpy/memset/strlen/...` і `snprintf` у `sdk/runtime`. Купи (`malloc/new`) нема: використовуй статичні масиви.
- Код живе в IRAM (до ~190 КБ разом), дані в DRAM.
- Виклики системи йдуть лише через `SystemApi`. Пакувальник відхилить модуль, що посилається на адреси поза собою.

## Досягнення

Додай у game.json масив на зразок "achievements": [{"id":"five","title":"Five taps","goal":5}].
Унікальні ID мають відповідати [a-z][a-z0-9_]{0,23}, а назви містити до 48 байтів UTF-8.
Зберігай ID та додатну цілу ціль (типово 1) між версіями гри.

Підключи "achievements.h" у C++ і викликай achievements::a_five.progress(taps) при зміні
загального лічильника або achievements::a_five.unlock() для розблокування. Передай 0,
щоб показати початкову ціль. ОС зберігає найбільше значення для кожного гравця й гри.
Перше розблокування показує сповіщення й повертає 1. Інші успішні виклики повертають 0.
Від’ємне значення означає помилку або відсутність підтримки на старій прошивці.
Приклад є у sdk/examples/achievements.

## Локальна гра

Додай `"requires": {"features": ["local"]}` у game.json. Якщо є й одиночний режим, вкажи
`local` у `uses.features` і перевіряй `ARC_CAP_LOCAL`. Приклад є у `sdk/examples/tap-race`.

1. Створи `ArcLocal room{};`. Виклич `arc::local(room, ARC_LOCAL_HOST, 1)` для створення
   або `arc::local(room, ARC_LOCAL_SCAN, 1)` для пошуку. Останній аргумент задає версію
   протоколу гри. Піднімай її при несумісних змінах. Учасники мають однакові ID гри й версію протоколу.
2. Кожного кадру викликай `arc::local(room)`. Клієнт передає ненульовий ID із `room.rooms`
   через `ARC_LOCAL_JOIN`, у лобі викликає `ARC_LOCAL_READY` з аргументом 1.
   Хост має слот 0 й запускає `ARC_LOCAL_START`, коли всі готові. Поля players і ready є бітовими масками.
3. У стані `ARC_LOCAL_PLAYING` читання повертає до одного повідомлення за виклик.
   Якщо size ненульовий, sender містить номер слота, data містить байти.
   Для передачі заповни data і size (1–230), виклич `arc::local(room, ARC_LOCAL_SEND)`.
   Це відкритий широкомовний обмін без гарантії доставки. Перевіряй дані, періодично повторюй
   стан, не передавай секрети. Від’ємний результат означає помилку.
4. Після втрати хоста (3,5 с) стан змінюється на `ARC_LOCAL_LOST`. Завершуй сеанс через
   `ARC_LOCAL_LEAVE`. На платі під час сеансу Wi-Fi призупинено, ESP-NOW працює на каналі 6.

Для перевірки збери `python3 studio/sim_build.py sdk/examples/tap-race` і двічі запусти
`build/sim/tap-race --window`. Вікна спілкуються через UDP на цьому комп’ютері.
Для синхронного запуску без вікон додай `--realtime` до кожної команди з `--input`.

## Онлайн-матчі

У game.json додай `"match"` до `uses.features` для додаткового режиму або до
`requires.features` для онлайн-гри. На консолі відкрий онлайн-лобі Arclet ID.
Для Studio запусти у двох терміналах з різними акаунтами, підставивши код першого гравця.

    python3 studio/match.py sdk/examples/tap-race --nick PlayerOne --host
    python3 studio/match.py sdk/examples/tap-race --nick PlayerTwo --join CODE

Без параметра кімнати працює швидкий пошук. Є `--resume` та `--players 2` (до 4).
Пароль вводиться в терміналі. Для кожного ніка Studio створює локальний ідентифікатор пристрою.
Учасники мають використовувати одну версію гри.

Викликай `arc::match(room)` з `ArcLocal room{}` щокадру для приймання даних і підтримання зв'язку.
Результат −1 означає відсутність матчу. Стани — ARC_LOCAL_JOINING, ARC_LOCAL_PLAYING,
ARC_LOCAL_LOST. Поле slot містить власне місце 0–3, players — маску учасників.
Якщо size більше нуля, прочитай data та sender. Для відправлення заповни data і size
(1–230 байтів) та виклич `arc::match(room, ARC_MATCH_SEND)`. Relay пересилає пакет
іншим учасникам. UDP може втрачати пакети. Повторюй стан або нумеруй дії, як у прикладах.
Вміст пакетів не шифрується.

### Серверна логіка

Дивись sdk/examples/online-race. Укажи `"server":"server/race.cpp"` у game.json.
Для збірки через sdk/tools/build_game.py потрібні clang++ з wasm32 і wasm-ld (lld).
Підключи `<arclet/server.h>`. Реалізуй `int arc_event(int event, int seat, int size)`.
Події ARC_JOIN, ARC_PACKET і ARC_LEAVE передають місце гравця. ARC_TICK надходить
10 разів на секунду, ARC_FINISH завершує матч. Вхідні дані у packet. Запиши відповідь
у той самий буфер і поверни довжину для всіх учасників (sender 255) або 0 для тиші.

На кожну кімнату виділено окремий модуль без імпортів, до 64 КіБ коду і 256 КіБ
лінійної пам'яті. Ліміти виконання — 5 мс на виклик і 35 мс за секунду.
Network перевіряє підписаний каталог Store кожні 5 хвилин. Публікуй нову версію
гри при кожній зміні модуля. До реєстрації версії матч із WASM недоступний.

## Постійні сервери

    ./arclet new games/my-yard --world
    ./arclet build games/my-yard
    ./arclet online games/my-yard --nick PlayerOne --servers
    ./arclet online games/my-yard --nick PlayerOne --server 1

Шаблон копіює Pixel Yard. Стрілки рухають курсор, A перемикає клітинку, B виходить.
Для входу потрібна зареєстрована на Network версія. Підстав ID зі списку серверів.
На консолі відкрий Arclet ID → Онлайн-лобі → Сервери. У Studio для локальної
розробки додай `--network http://127.0.0.1:8787`. Як завантажити тестовий каталог,
описано в Arclet-Network/docs/matches.md.

У game.json вкажи `"server":"server/yard.cpp"` і
`"world":{"max_players":32,"player_servers":false}`. Місткість від 1 до 32.
Кожна версія отримує офіційний сервер. Зі значенням true гравець може створити
один публічний сервер на версію гри через меню або `--create-server "Мій двір"`.
Новий шаблон має false. Приклад Pixel Yard має true. Сервер застосовує політику
з підписаного каталогу. Зміна версії створює окремі світи.

- Опиши State і Command у спільному заголовку. Використовуй однакове бінарне
  представлення на всіх платформах, без вказівників і прихованих байтів вирівнювання.
- На клієнті створи `arc::World<State, Command>` із `<arclet/world.h>`.
  Викликай `poll(sys->millis())` щокадру. true означає новий стан у state.
  Методи ready(), lost(), seat() і маска players описують підключення.
  send(cmd) приймає одну команду до 229 байтів. Поки busy() істинне, SDK повторює
  її кожні 200 мс і відмовляє новим командам. Чергу додаткових дій веде гра.
- У WASM підключи `<arclet/world_server.h>` і створи `arc::Players users`.
  Викликай users.event(kind, seat, size) на початку arc_event. Слоти 0–31
  перевикористовуються. Для прогресу гравця використовуй users.id[seat].
  На ARC_PACKET перевір users.command(seat, size, cmd) і валідність ходу.
  SDK відкидає повтори. Підтвердження означає отримання команди.
- На ARC_TICK повертай users.snapshot(state) для всіх або users.snapshot(state, seat)
  для одного гравця. До 194 байтів стану, 10 тактів/с. Новий гравець отримує
  найближчий знімок. Для більших світів передавай видиму частину.
- `ARC_WORLD_SAVE(Board, board)` виділяє до 16 КіБ постійних даних. Network
  відновлює їх до першого ARC_JOIN і зберігає зміни кожні 5 с, при засинанні
  та штатній зупинці. Тримай тимчасові курсори й маску присутності поза board.
  Порожній світ спить до наступного входу. При аварії зміни після останнього
  запису можуть загубитися.

## Сесії та сервіси Network

Створи приклад через `./arclet new games/demo --sessions`. У `game.json` секція
`sessions` визначає `max_players` (1–32), `player_create`, `relay`, `wasm` і
`save`. Network читає політику з підписаного каталогу для точної версії гри.
Якщо `player_create=false`, створювати сесії може власник проєкту. Для WASM
потрібен `server`. Старі ігри з `world` використовують попередній API.

Використовуй один `arc::Services` з `<arclet/services.h>`. Кожен запит повертає
true, коли прийнятий ОС. Викликай `poll()` щокадру до відповіді (0 очікування,
200 успіх, 409 конфлікт або недоступний запис, від’ємне значення означає
локальну помилку). Читай `result` лише після успіху.

- `create(options)`, `find(tag, mode, cursor)`, `join(code)`, `invite(code,nick)`,
  `start(code)`, `resume(code)`, `leave(code)`. Код має 12 символів. Тег і ключ
  збереження до 24 символів з A–Z, a–z, 0–9, дефіса та підкреслення.
  Для пошуку читай `result.entries`, `count`, `next` і `canCreate`.
  Дивись `sdk/examples/session-lab`. Ключ прив’язано до власника та гри.
- `write(collection,key,revision,bytes,size,publish)`, `read(collection,key,owner)`,
  `list(collection,cursor,owner)`, `erase(collection,key,revision)`. Порожній
  owner означає себе. Версія 0 створює запис. Після read або write `result.next`
  містить версію. Після read дані у `value()` довжиною `result.count`. Список дає
  до 4 ключів у `entries[i].tag`, версію десятковим рядком у `code`, курсор у
  `next` (0 кінець). До 512 записів по 128 Б. Для міграції зберігай номер
  схеми в даних, читай стару версію та записуй нову з перевіркою ревізії.
- `rpc(method, nonce, bytes, size)` приймає до 64 Б. Для повтору того самого
  запиту протягом 24 год використовуй той самий унікальний nonce (8–12 знаків).
  `ARC_RPC(handler)` отримує `arc::Rpc`. Поверни `r.commit(state)` або -1.
  Метод із префіксом `shared_` має спільний стан для гри. Інші методи
  отримують окремий стан на акаунт у захищеній колекції `rpc`.
- `ARC_SESSION_INIT(unsigned capacity)` і `ARC_SESSION_ACCEPT(unsigned long long
  account,unsigned seat)` повертають 1 для дозволу. `ARC_SESSION_RECORD("add")`
  завантажує запис rpc/add гравця перед допуском. У `packet[0]` довжина,
  далі дані. `arc_event` отримує JOIN, LEAVE, PACKET, TICK і FINISH. Поверни
  `ARC_END_SESSION` для завершення. `Players::snapshot(state,seat)` адресує стан
  одному учаснику, без seat отримають усі. `ARC_WORLD_SAVE` зберігає 16 КіБ
  лише за наявності saveKey. Після відключення є 30 с на повернення.
- `<arclet/netcode.h>` дає NetObject, NetVar та NetTransform. Для кожного
  одержувача зберігай підтверджений Baseline, передавай рівно стільки байтів,
  скільки повернув encode. Для нового учасника або після втрати бази надішли
  повний стан. На сервері перевіряй owns перед змінами. Приклад у
  `studio/tests/netcode.cpp`. Для команд із повтором є World і Players.

### Studio

`./arclet online sdk/examples/session-lab --development --nick Alice --nick Bob --lag 30 --loss 5 --stats`
відкриває два клієнти. Локальний Network на 8787/8788 має містити підписаний
каталог прикладу. Без `--development` використовується Production. Для іншої
інсталяції задай `--network https://...`. Кожна потребує власної БД.
Затримка в мс та втрати у відсотках діють на вхідні UDP-пакети, `--cut 10`
відключить UDP в обидва боки після 10 с. Статистика показує місце, маску,
стан, байти, втрати й чергу. `--cloud` синхронізує окрему директорію
акаунта перед грою та після успішного виходу, зокрема для офлайн-ігор.
Консоль автоматично синхронізує ARCS активного профілю включно з RMS.
