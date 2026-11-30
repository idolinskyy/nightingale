# Журнал змін

Формат близький до [Keep a Changelog](https://keepachangelog.com/). Номери версій — як у `project(VERSION)` у `CMakeLists.txt`.

## [0.2.0] — 2026-11-30

Соловей 0.2.0 — шкільна математика, точні цілі та жива консоль.

### Додано

- Шкільна математика в кожній програмі, без окремого «включити». Кути в градусах. Є `е`, `синус`, `косинус`, `тангенс`, `котангенс`, `арксинус`, `арккосинус`, `арктангенс`, `арккотангенс`, `радіани`, `градуси`, `експонента`, `натуральний-логарифм`, `десятковий-логарифм`, `логарифм`, `корінь`, `нсд`, `нск`, `факторіал`, `перестановки`, `комбінації`, `розміщення`, `знак`, `гіпотенуза`, `середнє` і `відсоток`. Дії з одного списку приймають єдиний аргумент і без `з`: `синус 30` так само, як `синус з 30`. Це `довжина`, `модуль`, `округлити`, `квадратний-корінь`, `донизу`, `догори`, `сіяти`, `кількість`, `текст`, `число`, `прочитати файл` і шкільні дії з одним аргументом. `великими` і `малими` пишуть `з`.
- `округлити` приймає другий аргумент: кількість знаків після коми від −12 до 12. Від'ємне число округлює до десятків і далі.
- Точні цілі через GMP (`libgmp`). `факторіал`, `перестановки`, `комбінації`, `розміщення` і `нск` лишаються точними, коли результат уже не вміщується у звичайне число. Таке число можна додавати, віднімати, множити, підносити до степеня, ділити націло, брати остачу і порівнювати. Без GMP факторіал і перестановки лишаються в межах 0…18.
- Приклад `examples/математика.слв` у меню «Файл → Приклади».
- Жива консоль `nightingale` без аргументів: історія команд між запусками, підсвітка, доповнення Tab. У налагоджувачі є `де`, `змінні`, `стек`, `точки`, `точка N`, `прибрати N` і `до N`. `допомога` пояснює діалог і налагоджувач.
- У редакторі: початковий екран, «Довідка → Про програму…» і «Про Qt…».

### Змінено

- Довідка, картки `F1` і підказки редактора описують ті самі межі, що й виконання: аргумент факторіала від 0, зупинка понад 10000, частка великого точного числа має ділитися націло, дія звичайного числа приймає точне ціле, доки воно вміщується.
- У кожної вбудованої дії з кількома аргументами довідка називає, що стоїть на першому, другому і третьому місці. Дія і метод запису можуть не мати параметрів: тоді слова `з` немає.
- Словник Hunspell шукається під час запуску: змінні `NIGHTINGALE_HUNSPELL_AFF` і `NIGHTINGALE_HUNSPELL_DIC`, файли поруч із програмою, стандартні каталоги системи, і лише потім шлях зі збірки.
- Редактор і мовний сервер знову читають включені файли, коли ті змінюються на диску.
- Піктограми дій редактора беруть колір із поточної палітри.

### Виправлено

- Закриття вкладки або вікна, поки програма чекає на `прочитати`, більше не залишає виконання завислим. Запуск вкладки, що лишилась, іде далі.

## [0.1.0] — 2026-11-27

Перший випуск: мова українських речень, команда, редактор на Qt, мовний сервер, пакунки `.deb` і AppImage.

## English

### [0.2.0] — 2026-11-30

Nightingale 0.2.0 — school mathematics, exact integers, and a live console.

#### Added

- School mathematics in every program, with angles in degrees: `е`, sine, cosine, tangent, cotangent and their inverses, radians, degrees, exponential, natural and common logarithms, logarithm with a base, an integer root, gcd, lcm, factorial, permutations, combinations, arrangements, sign, hypotenuse, mean, and percent. A fixed list of one-argument actions accepts the argument without `з`, so `синус 30` is the same call as `синус з 30`. `великими` and `малими` keep `з`.
- `округлити` takes an optional second argument: decimal places from −12 to 12. A negative place rounds to tens and beyond.
- Exact integers through GMP (`libgmp`). Factorial, permutations, combinations, arrangements, and LCM stay exact past the ordinary number range and can be added, subtracted, multiplied, raised to a power, divided exactly, remaindered, and compared. Without GMP, factorial and permutations stay within 0…18.
- The example `examples/математика.слв` in File → Examples.
- A live `nightingale` console: command history, highlighting, and Tab completion. The debugger accepts `де`, `змінні`, `стек`, `точки`, `точка N`, `прибрати N`, and `до N`.
- A welcome screen, About, and About Qt in the editor.

#### Changed

- Help, F1 cards, and editor tooltips state the same limits the program enforces. Every built-in with several arguments names what stands in each place. An action and a record method may have no parameters: then there is no `з`.
- The Hunspell dictionary is found at run time: `NIGHTINGALE_HUNSPELL_AFF` and `NIGHTINGALE_HUNSPELL_DIC`, files beside the program, the system directories, then the configure-time path.
- The editor and the language server reread included files when those files change on disk.
- Toolbar icons follow the current palette.

#### Fixed

- Closing a tab or the window while a program is waiting at `прочитати` no longer leaves the run stuck.

### [0.1.0] — 2026-11-27

First release: the language of Ukrainian sentences, the command, the Qt editor, the language server, and the `.deb` and AppImage packages.
