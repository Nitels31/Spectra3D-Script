# SDK Spectra3D Script — інтеграція в рушій (C API)

Спектра3D Script — це байткодова мова скриптів, яка вбудовується в ігровий
рушій через чистий C API (стабільний ABI, без залежностей). SDK містить все,
щоб розпочати:

| Шлях у SDK | Що це |
|---|---|
| `include/sps/` | публічні заголовки C API (7 файлів) |
| `include/spl/spl.hpp` | header-only парсер/записник формату `.spl` для C++ |
| `lib/libsps.a` | статична бібліотека (компілятор + VM + API) |
| `bin/spsc.exe` | компілятор скриптів (CLI) |
| `bin/spsvm.exe` | автономна VM (запуск `.spc`) |
| `example/host_example.cpp` | міні-рушій-приклад на C++ |
| `example/game.sps` | скрипт приклада гри |
| `engine-api.md` | повний довідник API рушія (мови скриптів) |
| `assets/` | приклад `.spl` файлу даних |

---

## 1. Мінімальна інтеграція (5 рядків)

```cpp
#include "sps/sps.h"

SpsContext* ctx = sps_context_new();
sps_context_set_error_handler(ctx, my_error_handler, NULL);
sps_register_function(ctx, "log", my_log, NULL);
sps_context_exec_file(ctx, "scripts/game.sps");
sps_context_free(ctx);
```

---

## 2. Кроки інтеграції

### Крок 1 — Підключення заголовків і бібліотеки

```cmake
target_include_directories(MyEngine PRIVATE ${SPS_SDK}/include)
target_link_libraries(MyEngine PRIVATE ${SPS_SDK}/lib/libsps.a)
```

Або вручну (gcc/g++):

```bash
g++ -std=c++17 -O2 -Iinclude my_engine.cpp lib/libsps.a -o my_engine
```

### Крок 2 — Створення контексту та обробник помилок

Контекст — це незалежний екземпляр VM зі своїми globals.

```cpp
static void on_error(SpsContext* ctx, const char* message, void* user) {
    fprintf(stderr, "Script error: %s\n", message);
    // контекст все ще дійсний — не викликати sps_context_free тут
}

SpsContext* ctx = sps_context_new();
sps_context_set_error_handler(ctx, on_error, NULL);
```

Без обробника помилок VM виведе помилку + stack trace у `stderr` та викличе `exit(1)`.

### Крок 3 — Реєстрація функцій рушія (native functions)

Скрипти викликають C-функції за іменем:

```cpp
static SpsValue native_log(SpsContext* ctx, int argc, SpsValue* argv, void* user) {
    for (int i = 0; i < argc; i++)
        printf("%s ", sps_value_as_cstring(ctx, argv[i]));
    putchar('\n');
    return sps_value_nil();
}

sps_register_function(ctx, "log", native_log, NULL);
```

У скрипті: `log("hello", 42)`.

### Крок 4 — Реєстрація класів рушія (host classes / userdata)

Надати скрипту свої об'єкти з методами, конструктором та властивостями:

```cpp
SpsHostClass* cls = sps_host_class_new(ctx, "Entity");
sps_host_class_constructor(cls, entity_ctor);
sps_host_class_method(cls, "move", entity_move);
sps_host_class_property(cls, "name", entity_get_name, entity_set_name, NULL);
```

У скрипті:

```sps
var e = Entity("player")
e.move(1, 0, 0)
print(e.name)
```

### Крок 5 — Виклик функцій скрипта з mão рушія

Взяти функцію скрипта і викликати її:

```cpp
SpsValue fn = sps_context_get_global(ctx, "on_update");
SpsValue delta = sps_value_float(0.016f);
sps_call(ctx, fn, 1, &delta);
```

---

## 3. 컴іляція та запуск скриптів

Компілятор усередині бібліотеки — рушій компілює скрипти сам:

```cpp
// компілювати та запустити зараз
sps_context_exec_file(ctx, "scripts/game.sps");

// або окремо: компілювати в chunk, потім запустити (для hot reload)
SpsChunk* chunk = sps_compile_file(ctx, "scripts/level.sps");
if (chunk) {
    sps_context_run(ctx, chunk);
    sps_chunk_free(chunk);
}
```

### Hot reload (без перезапуску рушія)

```cpp
// оновити скрипт на льоту під час роботи гри
SpsChunk* chunk = sps_compile_file(ctx, "scripts/player.sps");
if (chunk) {
    sps_context_run(ctx, chunk);
    sps_chunk_free(chunk);
}
```

---

## 4. Значення (SpsValue)

API працює з тегованими значеннями `SpsValue`:

| Конструктор | Опис |
|---|---|
| `sps_value_nil()` | nil |
| `sps_value_bool(bool)` | true / false |
| `sps_value_int(int64)` | ціле число |
| `sps_value_float(double)` | число з плаваючою точкою |
| `sps_value_string(ctx, str)` | рядок |
| `sps_value_list(ctx, n, vals)` | список |
| `sps_value_dict(ctx, n, keys, vals)` | словник |

Доступ:

```cpp
sps_value_is_int(v)   sps_value_as_int(v)
sps_value_is_bool(v)  sps_value_as_bool(v)
sps_value_is_float(v) sps_value_as_float(v)
sps_value_is_string(v) sps_value_as_string(v)
```

---

## 5. Формат даних .spl (для C++ рушків)

Замість JSON використовуйте `.spl` — компактний формат даних Spectra3D
(ключі без лапок, коментарі, опційні коми, одинарні лапки в рядках):

```cpp
#include "spl/spl.hpp"

spl::Value level;
spl::Error error;
if (spl::load_file("assets/level.spl", level, error)) {
    int hp = level["player"]["hp"].as_int();
    level["player"]["hp"] = hp - 10;
    spl::save_file("assets/level.spl", level);
}
```

Оскільки C-бібліотека і C++ заголовок реалізують одне й те саме, ви можете
парсити ті самі файли обох шляхів — результати побайтово ідентичні
(перевіряється тестом `spl_compat_test`).

---

## 6. Приклад міні-рушія

`example/host_example.cpp` — повний міні-рушій, що реєструє класи:
`Entity`, `Scene`, `Camera`, `Light`, `Rigidbody`, `Collider`, `Trigger`,
`AudioSource`, `Label`, `Button`, `Vector3`, `Color`, `Shader`, `Material`,
`Quaternion`, `Matrix4` і функції вводу, звуку, часу, фізики та подій.

Збірка прикладу:

```bash
g++ -std=c++17 -O2 -Iinclude example/host_example.cpp lib/libsps.a -o host_example
./host_example example/game.sps
```

Очікуваний вивід див. у `expected.txt` (з репозиторію).

---

## 7. API за заголовками

| Заголовок | Що містить |
|---|---|
| `sps/sps.h` | оглуhoviy заголовок, включає решту; `SPS_VERSION_*` та `sps_version()` |
| `sps/sps_types.h` | не透ричнi типи (`SpsContext*`, `SpsValue`, `SpsChunk*`, `SpsHostClass*`) та колбеки |
| `sps/sps_value.h` | конструктори та приведження значень |
| `sps/sps_context.h` | життєвий цикл контексту, обробка помилок, globals, виконання скриптів |
| `sps/sps_function.h` | реєстрація нативних функцій, виклик функцій скрипта |
| `sps/sps_class.h` | класи рушія: об'єкти, методи, конструктори, властивості |
| `sps/sps_compiler.h` | компіляція у байткод, діагностика компілятора |

Умий заголовок, який потрібно включати рушю — `sps/sps.h`.

---

## 8. Збірка SDK з нуля

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
```

SDK збирається в `build/out/sdk/`. Запуск `build.bat` (Windows) робить те саме
через CMake (тонка обгортка).

---

## Лицензія

Blue Oak Model License 1.0.0 — див. `LICENSE` у корені репозиторію.
