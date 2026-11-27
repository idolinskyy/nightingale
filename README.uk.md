# Соловей

[English](README.md)

Соловей — мова, у якій програма складається з українських речень, разом із командою, редактором на Qt і мовним сервером. Правила мови, приклади й межі описано в довідці редактора: `F1` або «Довідка → Зміст довідки». Файли `examples/*.слв` відкриваються з меню «Файл → Приклади».

```text
нехай ім'я це «Олена».
написати «Привіт, », ім'я, «!».
```

<img width="1919" height="1044" alt="image" src="https://github.com/user-attachments/assets/e6bbc14f-53c0-46ea-b11e-1438ddb80d93" />


Три програми з однієї збірки:

| Файл | Що це |
| --- | --- |
| `nightingale` | Команда: виконати `.слв` або `.слвб`, перевірити, зібрати, розібрати, налагодити |
| `nightingale-gui` | Редактор |
| `nightingale-lsp` | Окремий мовний сервер для іншого редактора. Вікно Солов'я його не запускає |

Ліцензія програми — GNU GPL версії 3, файл [LICENSE](LICENSE). Бібліотеки, які програма використовує окремо, перелічено в [NOTICE](NOTICE).

Версія вихідних текстів — 0.1.0. Пакунки Linux збирає `packaging/linux/release.sh`.

## Вимоги

Перевірено на Linux x86_64, Ubuntu 24.04, GCC 16, CMake 3.28, Qt 6.12. Інші системи скрипт пакування не готує.

Потрібно:

- CMake 3.25 або новіший і Ninja. Проєкт не має генератора Visual Studio і не завантажує залежності, крім Catch2, якщо тестів у системі немає.
- Компілятор C++23 із `<format>` і `<print>`. Без них збірка зупиниться на стандартній бібліотеці, не на коді Солов'я.
- Заголовки zlib (`zlib1g-dev` у Debian і Ubuntu). Без zlib конфігурування завершується помилкою: стиснення `.слвб` є частиною рушія.
- Для редактора — Qt 6 з компонентами Widgets, Concurrent і Svg, включно з `moc`. У Debian і Ubuntu це `qt6-base-dev` і `qt6-svg-dev`. Проєкт Qt не завантажує. Якщо комплект лежить не в системному префіксі, його каталог (той, де є `lib/cmake/Qt6`) треба передати як `CMAKE_PREFIX_PATH`. Svg має бути з того самого комплекту: інакше CMake напише, що Qt6Svg не знайдено.
- Для пакунків `.deb` — `dpkg-deb`. Для AppImage скрипт сам бере `appimagetool`, якщо його ще немає в `dist/tools`, і для цього потрібна мережа.

Необов'язково:

- Hunspell (`libhunspell-dev`) і словник `uk_UA.aff` / `uk_UA.dic` у UTF-8 (`hunspell-uk`). Якщо чогось немає, конфігурування не падає: лишаються закінчення зі списку в програмі. Рядок CMake `Ukrainian name forms` показує, який режим вийшов. Шляхи до словника, знайдені під час конфігурування, записуються у бінарник і мають існувати за тими самими шляхами під час запуску. Спільна бібліотека Hunspell теж потрібна під час запуску, якщо збірку з нею злінкували. Вимкнути пошук: `-DENABLE_HUNSPELL=OFF`. Свої шляхи: `-DHUNSPELL_UK_AFF=...` і `-DHUNSPELL_UK_DIC=...`.
- Catch2 3 для тестів. Якщо пакунка `catch2` немає, перше конфігурування завантажує v3.5.2 у каталог збірки. Без мережі в цей момент конфігурування тестів зупиниться. `-DBUILD_TESTS=OFF` прибирає тести і це завантаження.
- clang-format, clang-tidy, clangd.

`ENABLE_SANITIZERS` працює лише з GCC або Clang на Unix. На Windows конфігурування з цим прапорцем зупиняється. `ENABLE_CLANG_TIDY` вимагає `clang-tidy` у `PATH`.

Попередження `-Wall -Wextra -Wpedantic -Wnon-virtual-dtor`, а для коду проєкту ще `-Wconversion -Wsign-conversion -Wshadow`, увімкнені завжди. `-DENABLE_WARNINGS_AS_ERRORS=ON` робить їх помилками. Типово цей прапорець вимкнений.

## Збірка

Пресети в `CMakePresets.json`: `dev`, `release`, `sanitized`, `analyze`, `gui`. Локальний шлях до Qt записують в ігнорований `CMakeUserPresets.json`.

```sh
cmake --preset dev
cmake --build --preset dev
ctest --preset dev --output-on-failure
./build/dev/apps/cli/nightingale --версія
./build/dev/apps/cli/nightingale examples/привітання.слв
./build/dev/apps/gui/nightingale-gui
```

Без дисплея тести редактора запускають так:

```sh
QT_QPA_PLATFORM=offscreen ctest --preset dev --output-on-failure
```

Тести пишуть налаштування Qt у каталог користувача. Їм потрібен доступний домашній каталог.

Інші пресети: `release` (без тестів), `sanitized` (ASan і UBSan), `analyze` (clang-tidy). Цілі `format` і `format-check` з'являються, якщо знайдено clang-format. `format` не чіпає скрипти в `packaging/linux`.

Збірка лише команди, без Qt:

```sh
cmake -S . -B build/cli -G Ninja -DBUILD_GUI=OFF
cmake --build build/cli
```

Clangd читає `build/gui/compile_commands.json` (файл `.clangd`). Після зміни компілятора або пресета мовний сервер редактора коду варто перезапустити.

| Параметр | Типово | Наслідок |
| --- | --- | --- |
| `BUILD_APPS` | ON | Команда і `nightingale-lsp` |
| `BUILD_GUI` | ON | Редактор. Потребує Qt 6 |
| `BUILD_TESTS` | ON | Catch2 і `ctest`. У пресеті `release` вимкнено |
| `ENABLE_HUNSPELL` | ON | Словник, якщо його знайдено |
| `ENABLE_WARNINGS_AS_ERRORS` | OFF | Попередження стають помилками |
| `ENABLE_SANITIZERS` | OFF | ASan і UBSan |
| `ENABLE_CLANG_TIDY` | OFF | Аналіз під час компіляції |

## Пакунки 0.1

Скрипт збирає пресет `release`, потім `.deb` і AppImage у каталог `dist/`. Каталог `dist/` ігнорується git.

```sh
CMAKE_PREFIX_PATH=/шлях/до/qt/gcc_64 packaging/linux/release.sh
```

`CMAKE_PREFIX_PATH` не потрібен, якщо CMake сам знаходить той самий Qt 6 з компонентом Svg. Окремо:

```sh
packaging/linux/deb.sh build/release dist/nightingale_0.1.0_amd64.deb
packaging/linux/appimage.sh build/release dist/nightingale-0.1.0-amd64.AppImage
```

`.deb` ставить команду, редактор і мовний сервер у `/usr/bin`, а бібліотеки Qt — у `/opt/nightingale`. Залежності zlib, Hunspell і графічних бібліотек беруться з системи, на якій зібрано пакунок. Словник `hunspell-uk` лише рекомендований: бінарник шукає `uk_UA` за шляхом часу збірки. Пакунок, зібраний на іншій машині, на цю систему може не встановитися, якщо назви пакунків бібліотек інші.

AppImage відкриває редактор. Команда всередині образу: `./nightingale-0.1.0-amd64.AppImage --cli --версія`. Мовний сервер: `--lsp`. Образ містить Qt цього комплекту і все одно потребує системні glibc, libstdc++ (GLIBCXX_3.4.32) та бібліотеки X11, OpenGL і шрифтів. Це не переносний пакунок для старішого дистрибутива.

У обидва пакунки входять `LICENSE`, `NOTICE`, ліцензія піктограм Lucide і, якщо вони є в системі збірки, тексти zlib, Hunspell і LGPL-3.
