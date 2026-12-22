# SpecGram — Telegram-боти для Spectra3D Script (.sps)

Асинхронна бібліотека для Telegram Bot API у стилі telebot, але на C++17 з
futures, транспортом на `curl_multi` і JSON на `yyjson`. Працює на Windows
та Linux. Дві поверхні:

1. **C++ API** (`specgram.hpp`) — для хост-застосунків.
2. **SPS-біндінг** (`specgram_sps.hpp`) — для скриптів `.sps`: весь синтаксис
   telebot, де `_` замінено на `.`, плюс асинхронні `Task`-и.

## Швидкий старт (.sps)

API у стилі telebot (`bot.message_handler`, `bot.polling()`, `bot.reply_to`, ...):

```sps
import specgram

var bot = TeleBot(getenv("TELEGRAM_BOT_TOKEN"))

bot.message_handler(commands=["start", "help"], func=def(message) {
    bot.reply_to(message, "Hello from SpecGram!")
})

bot.message_handler(func=def(message) {
    bot.reply_to(message, message.text)
})

bot.callback_query_handler(func=def(cb) {
    bot.answer_callback_query(cb.id, "pressed: " + cb.data)
    cb.message.edit("You pressed: " + cb.data)
})

bot.polling()
```

`SpecGram(...)` — стара назва того самого класу. Старі dot-проксі
(`bot.message.handler`, `bot.callback.handler`, `bot.polling.start`,
`bot.send.message`) теж працюють. Клавіатури: `InlineKeyboard()` або
`InlineKeyboardMarkup()`, `ReplyKeyboard()` або `ReplyKeyboardMarkup()`.

Збірка і запуск (SpecGram збирається за замовчуванням):

```bat
cmake -S . -B build
cmake --build build
build\bin\specgram_sps_bot.exe src\lib\SpecGram\examples_sps\echo.sps
```

Результат збірки: `build/lib/libspecgram.a` (статична бібліотека: ядро,
SPS-біндінг, yyjson) і `build/bin/specgram_sps_bot.exe` (хост, який лінкує
`libspecgram.a` і тримає процес живим, поки бот поллиться; Ctrl+C зупиняє).
Вимкнути: `-DSPS_WITH_TELEGRAM=OFF`.

Як і `pyparse`, SpecGram — імпортований модуль: класи (`SpecGram`,
`InlineKeyboard`, `Router`, …) з'являються тільки після
`import specgram` (є і `lazy import specgram`). Без імпорту компілятор
чесно скаже `undefined variable 'SpecGram'`; у чистому `spsc` скаже, що
модуль недоступний у цьому хості — запускати треба через `specgram_sps_bot`.

Раннер після завершення верхнього рівня скрипта тримає процес живим, поки
бот поллиться/слухає webhook (Ctrl+C зупиняє). Polling **не** блокує VM:
`bot.polling.start()` повертається одразу, хендлери виконуються на воркерах,
а коли скрипт викликається назад у VM — серіалізовано одним мьютексом
(VM однопотокова; мережа при цьому повністю асинхронна).

## Швидкий старт (C++)

```cpp
auto bot = std::make_shared<specgram::Bot>("123456:ABC...");
bot->on_command("start", [](specgram::Bot& b, specgram::Message& m) {
    b.send_message_async(m.chat->id, "Hello!").then([](const auto& r) {
        if (!r) std::fprintf(stderr, "%s\n", r.error.to_string().c_str());
    });
});
bot->polling();   // блокує головний потік
```

Токен можна не передавати — візьметься з `TELEGRAM_BOT_TOKEN`.

## Синтаксис telebot → SpecGram (.sps)

| telebot (Python) | SpecGram (.sps) |
|---|---|
| `TeleBot(token)` | `SpecGram(token)` або `SpecGram({...options...})` |
| `TeleBot(token)` | `TeleBot(token)` або `SpecGram(token)` |
| `@bot.message_handler(commands=['start'])` | `bot.message_handler(commands=["start"], func=def(message) {...})` |
| `@bot.message_handler(func=lambda m: True)` | `bot.message_handler(func=def(message) {...})` |
| `@bot.callback_query_handler(func=...)` | `bot.callback_query_handler(func=def(cb) {...})` |
| `bot.send_message(chat, text)` | `bot.send_message(chat, text)` → `Task` |
| `bot.send_photo(chat, photo)` | `bot.send_photo(chat, "path.jpg" \| file_id \| bytes)` |
| `bot.reply_to(message, text)` | `bot.reply_to(message, text)` або `message.reply(text)` |
| `bot.edit_message_text(text, chat, msg)` | `bot.edit_message_text(text, chat, msg)` |
| `bot.delete_message(chat, msg)` | `bot.delete_message(chat, msg)` |
| `bot.forward_message(to, from, msg)` | `bot.forward_message(to, from, msg)` |
| `bot.pin_chat_message(chat, msg)` | `bot.pin_chat_message(chat, msg)` |
| `bot.answer_callback_query(id, text)` | `bot.answer_callback_query(id, text)` |
| `bot.get_me()` | `bot.get_me()` → `Task` (`task.result.username`) |
| `bot.get_file(file_id)` | `bot.get_file(file_id)` |
| `bot.set_webhook(url)` | `bot.set_webhook(url, secret)` |
| `bot.delete_webhook()` | `bot.delete_webhook()` |
| `bot.polling()` | `bot.polling()` (неблокуючий, хост тримає процес живим) |
| `types.InlineKeyboardMarkup` | `InlineKeyboardMarkup()` + `.add(text, data)`, `.addUrl(text, url)`, `.row([...])` |
| `types.ReplyKeyboardMarkup` | `ReplyKeyboardMarkup()` + `.add(text)`, `.row([...])`, `.resize = true` |
| будь-який інший метод Bot API | `bot.call("метод", {...})` → `Task` |
| автоперезапуск бота | `specgram.restart(m"20")` — одиниця `s`/`ms`/`m`/`h` перед рядком часу; межі 20 хвилин .. 2 тижні (поза межами — обрізається з попередженням) |
| локальні дані користувача | `var u = specgram.local(message.fromId)` — свої значення для кожного id: `u.set("ai", true)`, `u.get("ai", false)`, `u.has`, `u.remove`, `u.keys()`, `u.all()`; `specgram.newId()` дає новий id, `specgram.local()` без id — новий запис; зберігається у `specgram_data.json` (шлях можна передати другим аргументом) |

kwargs у SPS передаються значеннями у порядку запису (імена губляться), тому
`message_handler` розпізнає аргументи за типом: функція — хендлер, список або
рядок — команди, dict — повний фільтр: `bot.message_handler({"commands": ["start"], "state": "age", "chat": "private", "content": "photo", "regexp": "^/x", "from": 42}, func=fn)`.

Об'єкти: `message.text`, `message.chat.id`, `message.from.username`,
`message.photo.file_id`, `message.command`, `message.args`, `message.entities`,
`cb.data`, `cb.message`, `file.filePath` тощо (camelCase, як решта SPS).

## Async у .sps: Task

Кожен `bot.send.*`, `bot.get.*`, `message.reply(...)` тощо повертає `Task`
і **не блокує** скрипт. Результат — через `.then`/`.catch`, або блокуючий
`.wait()` коли треба значення просто зараз:

```sps
var task = bot.send.message(chat_id, "hi", kb)
task.then(def(done) { log("sent:", done.ok, done.result.text) })
task.catch(def(done) { log("failed:", done.error) })

var me = bot.get.me().wait()       // User або nil
if me != nil { log(me.username) }
```

У C++ те саме — `Task<Result<T>>`: `send_message_async(...)` не блокує,
`send_message(...)` — синхронний двійник; `.then(cb)` виконується на пулі.

## Можливості

- **Покриття Bot API**: типові методи (`send/edit/delete/forward/pin`,
  медіа з multipart-upload, опитування, чат-керування, invite links,
  файли) + універсальний `bot.call("будьЯкийМетод", params)` на 100% API.
- **Polling і webhook**: long-polling (`getUpdates`) і вбудований
  HTTP-сервер (Winsock/POSIX сокети, секретний заголовок підтримується).
- **JSON — yyjson**: парсинг апдейтів у typed-struct'и (`Message`, `Chat`,
  `User`, `CallbackQuery`, …) зі збереженням raw-JSON (`message.raw` у C++,
  dict-и в .sps).
- **Фільтри-handler'и**: `command(s)`, `text`, `regexp`, `chat_type`,
  `content_type`, `from_user`, `state_is` + комбінатори `& | ~`
  (у .sps — список команд, слово-тип або dict-опції, див. таблицю вище).
- **FSM**: стани на ключ `chat:user`, memory-сховище (інтерфейс
  `FsmStorage` для свого), state-хендлери мають пріоритет над безстанними.
- **Middleware**: onion-ланцюг у C++ (`bot.use(...)`), вбудовані `logging()`
  і `only_from(ids)`; у .sps `bot.use(def(ctx) {...})` — `false` зупиняє
  ланцюг, плюс `bot.whitelist([ids])` і `bot.onError(fn)`.
- **Router'и**: `Router()`, `router.message.handler(...)`,
  `bot.include.router(router)`.
- **Клавіатури**: inline/reply/remove/force-reply білдери; у .sps також
  звичайні list/dict-маркрапи прямо в `bot.send.message(chat, text, markup)`.
- **Файли**: upload multipart (шлях/`bytes`/file_id/URL), `getFile` +
  binary download у пам'ять або на диск (`file.download(path)`).
- **Навантаження**: один `curl_multi`-потік на всі запити, пул воркерів,
  **per-chat черги** (один чат — строго по порядку, різні — паралельно),
  rate-limiter (~30 msg/s глобально, 1/s на чат) і авто-retry на 429
  (`retry_after`) та 5xx з експоненційним backoff — без сну воркерів.
- **Помилки**: `Result<T>` без exceptions; `error.code/http_status/
  retry_after/network`; глобальний `on_error` хук.
- **Чужі API з хендлера**: `bot.raw_request_async(url, body)` у C++ і
  `bot.http.get(url)` / `bot.http.post(url, dict|string)` у .sps — той самий
  curl_multi-транспорт (проксі з опцій бота застосовується). Так портовані
  боти ходять у Gemini REST API без окремого HTTP-клієнта.
- **Конфіг**: токен (ctor або env), `proxy` (curl-синтаксис, включно з
  SOCKS5), `base_url` для локального Bot API сервера (файли > 20MB).

## Збірка

Потрібні: C++17, CMake ≥ 3.16, libcurl (на Linux: `libcurl4-openssl-dev`).
yyjson береться з `third_party/yyjson` цього репозиторію (fallback —
FetchContent), тож мережа для збірки не потрібна.

```bat
:: все разом зі SPS (увімкнено за замовчуванням), ucrt64 на Windows
set PATH=C:\msys64\ucrt64\bin;%PATH%
cmake -S . -B build
cmake --build build
:: build/lib/libspecgram.a  - бібліотека
:: build/bin/specgram_sps_bot.exe - хост для .sps-ботів

:: тільки бібліотека + офлайн-тести
cmake -S src/lib/SpecGram -B build/specgram
cmake --build build/specgram
build\specgram\specgram_tests.exe
```

Приклади: `examples/echo_bot.cpp`, `examples/keyboard_bot.cpp` (C++),
`examples_sps/echo.sps`, `keyboard.sps`, `fsm.sps`, `webhook.sps`.

## Обмеження

- SPS-скриптові хендлери виконуються серіалізовано (однопотокова VM);
  асинхронність мережі від цього не страждає.
- Бота треба тримати в `shared_ptr` у C++ (`make_shared<Bot>`), щоб
  `message.reply(...)` знав, куди слати. У .sps раннер тримає ботів сам.
- Хендлери реєструють до старту polling/webhook.
