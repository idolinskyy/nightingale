# nightingale

```sh
cmake --preset gui-local
cmake --build --preset gui-local
ctest --preset gui-local
cmake --preset gui-release-local
cmake --build --preset gui-release-local
```

English | [Українська](README.uk.md)

**Соловей** is a small programming language whose sentences stay close to ordinary
Ukrainian, together with a bytecode interpreter and a Qt editor. The project is
a C++23 program: one engine in `libs/core`, the `nightingale` command, and the
`nightingale-gui` editor.

Source is not free prose. Word order and case endings are open enough to read
naturally, but the grammar is fixed, so the text can be compiled. Diagnostics
are in Ukrainian and point at a line and column.

```text
// Привітання
нехай ім'я це «Олена».

якщо довжина імені більша за 3, тоді
    написати «Привіт, », ім'я, «!».
інакше
    написати «Ім'я закоротке.».
кінець.

для кожного числа від 1 до 3
    написати число.
кінець.

дія площа з шириною та висотою дає
    повернути ширину помножити на висоту.
кінець.

нехай результат це площа з 4 та 5.
написати результат.
```

The same program is in [examples/привітання.слв](examples/привітання.слв).
`ім'я` / `імені`, `числа` / `число` and `шириною` / `ширину` are forms of one
name. The engine recognizes a short list of endings and can additionally use
a Ukrainian Hunspell dictionary.
Practical programs in `examples` calculate a receipt, a budget, grades,
utilities, a recipe, a trip, body mass, a loan, a timesheet, tasks, tax, and
sleep. The other files each focus on one part of the language.

## Pipeline

`Engine` is the only API the command and the editor call.

```text
текст .слв → лексер → дерево → компілятор → байткод у пам'яті → стекова машина
```

Bytecode payload version is 1. When compression makes the file smaller, the on-disk
container is version 2: the body is zlib-compressed and expanded on open.
Uncompressed version 1 files still load.
`nightingale --зібрати програма.слв` creates that file. `--розібрати` prints the same
text for the source and for the bytecode file. `nightingale програма.слвб` runs the
bytecode and does not compile the source again; error messages still keep the
stored line. A different bytecode version is rejected and not executed. The editor
opens each file in its own tab. “Виконання → Зібрати” writes `.слвб` beside a saved
source and opens that file in a new tab with the disassembly. A long constant in that
listing is shortened; the full line is in the hover tip. A library example has no user folder, so its
bytecode stays in the tab. Run on a `.слв` tab still executes the text in that tab.
Each instruction keeps a source span. The machine
checks a stop flag between instructions, which is how the editor halts a run.

Values are dynamic: number, text, bool (`так` / `ні`), list, record, and empty.
A decimal is `3.5` or `3,5` with no space. The period after the number ends the sentence.
Unknown names and the wrong number of arguments are rejected before execution.
Beside a positional call, an action accepts arguments by parameter name:
`площа з висотою = 7 та шириною = 6`. Those arguments may appear in any order,
and every argument of that call is named. An unknown name, a repeated name, or
a missing parameter is a compile error. Inside parentheses, `=` remains a comparison.

## Checking And Bytecode

`Engine::check(source)` parses and compiles without running the machine: it
does not print, read input, or change a REPL session. It returns a `RunResult`
with status, diagnostics, and `symbols`, the declarations found in the text.
Each symbol includes its original spelling, kind, position, scope, action
arity (`arity`), and original parameter forms. The table remains available for
declarations parsed from erroneous text. `Engine::keywords()` supplies completion words, and
`Engine::declaration(source, line, column)` finds a declaration using the
engine's case and scope rules without choosing an ambiguous match. The command
has no separate check
mode; the editor calls it on a background thread after a short typing pause
and discards results for older text. While a program runs, execution errors
are shown; text changed during the run is checked again afterward. Background
checking neither executes the program nor requires saving the file.

One call returns up to 20 diagnostics in source order. The parser attempts to
recover after a period or block end and report later sentences. Malformed
sentences are not compiled, so subsequent messages may also mention names
whose declarations could not be processed. Programs with errors are not run.

Tokens, AST nodes, bytecode instructions, and diagnostics carry start and end
positions. Lines and columns are one-based; columns count Unicode code points,
and the end position is exclusive. A diagnostic's existing `line` and `column`
identify the reported position, while `span` covers the relevant token,
expression, or sentence. `--розібрати` shows both. Internal loop slots appear
as `<службове>`, not as user-defined names.
The command and editor error list also show nonempty diagnostic ranges as
`start_line:column-end_line:column`. A runtime error inside an action adds
`виклик з «ім'я»` lines, nearest caller first. The editor opens the failing
line and can jump to each call.

The compiler can fold constant numeric, logical, and comparison expressions.
Calls, input, division by zero, and computations that do not yield a finite
number remain for execution. Local slots in actions can be reused after values
are no longer live; the analysis accounts for branches and loops and keeps
parameter slots. It is skipped for very large actions, changing only frame
size, not behavior.

## Name Forms

Lookup preserves the previous rules. It first searches declared names by
spelling or a short list of endings. Inside an action, local names are checked
first, followed by globals, actions, and built-ins. Exact spelling takes
precedence over an ending match within each group. Case and apostrophe variants
are normalized; diagnostics retain the spelling used in the program.

Only if that lookup fails, and a Ukrainian Hunspell dictionary is available,
the engine compares stems of the reference and already declared names. It
consults the dictionary only for names containing Ukrainian letters and no
Latin letters, excluding keywords and internal names such as `$межа`. It uses
`stem`, never spelling suggestions. Each form may have multiple stems, but a
reference and a declared name must have exactly one stem in common. Multiple
common stems, or multiple matching names in one group, produce
`Неоднозначне ім'я`, names the declarations that collided and their lines,
rather than a guess. If no declared name matches, the name
remains unknown. At the dictionary stage local names take precedence over
globals, and globals over actions.

For example, with the dictionary, `нехай вікно це 7.` allows the value to be
read as `вікон` when the older lookup does not find that form. Without the
dictionary, that reference may be unknown. A name already resolved by the
previous lookup is not reinterpreted, even when another name has the same stem.
For example, if the dictionary gives `точка` and `точок` as stems of `точка`,
and only `точка` for `точці`, the reference `точці` matches the declared name
`точка`: there is one common stem. Without the dictionary, the older ending
rules may not recognize that form.

Declarations and updates via `нехай`, loop counters, parameters, and action
declarations still use only the previous name rules. For example,
`нехай вікно це 7. нехай вікон це 9.` creates two values, rather than updating
the first. To update an existing value, use the same spelling or a form
recognized by the previous ending rules. This preserves existing programs;
dictionary matching extends references to names, not their declarations.

The dictionary is loaded once per process when first needed, access is
synchronized, and stem results are cached for each compilation. If dictionary
files are missing, unreadable, or not UTF-8, the engine uses the ending rules.
Restart the program after changing dictionary files. The editor does not
consult Hunspell independently of the engine.

## Language, first version

Keywords ignore case. Names may use Ukrainian and Latin letters, digits, and an
apostrophe. Text is written in `«»` or `""`. A simple sentence ends with a
period. A block ends with `кінець`.

- `нехай ім'я це вираз.`
- `написати вираз, вираз.`
- `якщо вираз, тоді` … `інакше` … `кінець.`
- `поки вираз` … `кінець.`
- `для кожного ім'я від вираз до вираз` … `кінець.` (the range includes both ends)
- `зупинити.` exits the nearest loop; `далі.` starts its next iteration
- `дія ім'я з параметром та параметром дає` … `повернути вираз.` … `кінець.`
- `включити «фігури.слв».` reads that file relative to the file which contains the sentence. A cycle is an error that lists the path. Names from the included file are visible after the sentence. The same action name in two files is a compile error.
- call: `площа з 4 та 5`; `площа з шириною = 4 та висотою = 5`; `довжина тексту`; `прочитати`
- list: `список з 1, 2 та 3`
- list element: `елемент 1 у числах` (indices start at one)
- element write: `нехай елемент 2 у числах це 9.`; `нехай елемент це 4.` remains a name declaration
- record: `запис з x 1 та y 2`; field: `поле x у координатах`
- text character: `літера 1 у імені` (indices start at one)
- `додати 4 до списку числа.` appends; `прибрати 2 з списку числа.` removes by index
- `кількість числа`, `текст 42`, `число «42»`; empty value: `порожнє`
- comment: `//` to the end of the line

Operations are words or the usual signs. `помножити на`, `поділити на`,
`більша за`, `менша за`, `більше ніж`, `менше ніж`, and `не дорівнює` are
single tokens. The same operations can be written `*`, `/`, `>`, `<`,
`>=`, `<=`, and `!=` or `<>`. `+` is `додати`, `-` is `відняти` and also the
unary minus, `**` is power, and `%` is remainder. `=` and `==` compare; they
do not assign. From looser to tighter: `або`, `і`, `не`, comparison,
`+` / `-`, `*` / `/` / `%`, then `**`. Power associates to the right, and
unary minus is weaker than power, so `-2 ** 2` is `-4`. A hyphen inside a
name stays part of that name; subtraction between names needs spaces.

`елемент`, `прибрати`, `далі`, `зупинити`, and `порожнє` can also be names.
An existing visible name takes precedence over standalone `далі`, `зупинити`,
or `порожнє`. Use `далі цикл.` or `зупинити цикл.` for loop control and
`порожнє значення` for the empty value when a name conflicts.

Variables can share a list; changes are visible through each name. A list
cannot contain itself, directly or through another list or record. Indices
must be whole numbers within the list or text. `кількість` and `довжина` accept
lists, text, and records. `текст` converts a value
as printed; `число` accepts a number or a complete numeric string without
extra characters. Invalid types and numeric strings produce errors. In double
quotes, `\n` means a newline, `\\` a backslash, and `\"` a quote; `«»` is literal.

## Records And Nested Data

A record is a value with named fields. A field write is visible through every name of that same record:

```text
нехай координати це запис з x 1 та шириною 3.
написати поле x у координатах.
нехай поле x у координатах це 4.
написати поле ширину у координатах.
написати довжина координат.
```

Field names use the same spelling, ending, and optional dictionary rules as
declared names: exact spelling first, then endings, then exactly one common stem. An
unknown or ambiguous field, or field access on a non-record, produces an error
with the source position. Fields with the same previous ending key cannot be
repeated. When a first field name could start another expression, group it:
`запис з (довжина) 3`. Contextual words used as field names can be grouped too.

An empty record is `запис`; an already declared name `запис` takes precedence,
so `порожній запис` gives an unambiguous empty record. Printing produces forms
such as `запис з x 1 та y 2`. Equality compares field names and values without
regard to field order, using the same name rules; an ambiguous match is not
equal. Different value types are not implicitly equal: `1 дорівнює «1»` is `ні`.

Lists and records can contain other lists and records. Group nested literals
to bind commas and `та` to the intended level, for example
`список з (запис з x 1 та y 2) та (список з 3 та 4)`. Parentheses also group
arithmetic. Nested lists remain shared values; appending a value that would
create a cycle through a record is rejected.

`літера 1 у тексті` returns a text containing one Unicode code point, not one
byte. Indices start at one; zero, fractional, empty, out-of-range indices and
non-text values produce runtime errors. A grapheme consisting of several code
points, such as a letter followed by a combining mark, occupies several positions.
`підрядок з «Соловей» та 1 та 4` takes a slice with both ends included.
`замінити з тексту та «а» та «б»` replaces every occurrence.
`розділити з тексту та «,»` returns a list; an empty separator or an empty
search text is an error. `великими` and `малими` change the case of Ukrainian
and Latin letters. `починається` and `закінчується` return `так` or `ні`.

A record template declares actions. `себе` and `собі` are the same receiver, and the caller does not pass it:

```text
запис точка має
    дія зсунути з dx та dy дає
        нехай поле x у собі це поле x у собі + dx.
        повернути себе.
    кінець.
кінець.
нехай а це точка з x 1 та y 2.
зсунути у а з dx = 3 та dy = 1.
```

`точка з x 1 та y 2` builds a record of that template. `нехай точка це запис з x 2 та y 5` next to that template sets the initial fields, and `нехай а це точка` builds a new record from them. Without that sample, fields mentioned in the actions start as `порожнє`. Without a template, `нехай точка це запис з …` stays one shared record and has no actions.
The same action name may exist on two templates; the body comes from the value's template.
A program that contains a template is stored as bytecode version 3. A program without one stays version 1 or 2.

`відібрати`, `впорядкувати`, and `перетворити` build a new list and leave the source unchanged.
The action receives the element, and with two parameters also the index starting at one.
Sorting is stable and always compares two values. `знайти дію`, `номер дії`, `номер` of a value,
`містить`, `обернути`, `з'єднати`, `унікальні`, `скласти`, `усі`, and `якесь` follow the same rule.
`скласти … від` sets the start value; without `від` the start is the first element.

`включити` joins files into one program. Not in this version: type marks before a name, and a free case system.
The language server is the separate `nightingale-lsp` command.

## Command

```sh
./build/gui/apps/cli/nightingale examples/привітання.слв
./build/gui/apps/cli/nightingale --перевірити examples/привітання.слв
./build/gui/apps/cli/nightingale --форматувати examples/привітання.слв
./build/gui/apps/cli/nightingale --зібрати examples/привітання.слв
./build/gui/apps/cli/nightingale --розібрати examples/привітання.слвб
./build/gui/apps/cli/nightingale examples/привітання.слвб
./build/gui/apps/cli/nightingale --введення відповіді.txt examples/введення.слв
./build/gui/apps/cli/nightingale examples/чек.слв
./build/gui/apps/cli/nightingale
```

`--перевірити` compiles a source file without running it and returns status 1
when there are errors. `--форматувати` writes the aligned text to standard
output and writes nothing when the text does not parse. `--введення` supplies
`прочитати` from a file; during `--налагоджувати` the debugger commands stay
on the terminal. With no arguments the command reads a line at a time and
remembers names. `…` means the sentence is still open. `скасувати` drops that
unfinished text. An internal loop slot such as `$межа` is reused by the next sentence, and
trailing slots of that kind are released after the sentence. `--допомога` prints the usage.

## Input And Library

`прочитати` returns the next line without its line terminator. In the command
it reads standard input; end of input returns empty text. `прочитати файл з
«path»` returns the entire UTF-8 text file, including line breaks. `записати з
«path» та «text».` appends text, creating the file if needed, without adding
a newline. Both path and content must be text values. Open, read, and write
errors, invalid UTF-8 in the file, and a NUL in the path produce a diagnostic
at the call. Relative paths use the process's current working directory.
Programs can access files with the permissions of the user running them; there
is no sandbox.

`зараз` returns local system date and time as `YYYY-MM-DD HH:MM:SS` in the
system time zone. Math actions include `округлити з 2.5`,
`модуль з (число «-3.5»)`, `квадратний-корінь з 9`,
`остача з 7 та 3`, `мінімум з -2 та 5`, `максимум з -2 та 5`,
`донизу з -1.2`, and `догори з 3.2`. `пі` takes no arguments.
`сіяти з 1.` seeds the random numbers of this run.
`випадкове з 1 та 6` returns an integer from the first bound through the second,
and `випадкове` alone returns a fraction from 0 up to but not including 1.
Rounding halves goes away from zero; the remainder has the dividend's sign.
A zero divisor, a negative square-root argument, a non-integer or reversed
random bound, or an incorrect argument type is an error. Unary
`округлити`, `модуль`, `квадратний-корінь`, `донизу`, `догори`, and
`сіяти` also work without `з`.
The pen belongs to the run. `опустити перо.` and `підняти перо.` control the
trail. `колір пера «синій».` takes a name or `#rrggbb`. `товщина пера 4.`
sets a positive line width. `полотно 400 на 400.` sets the canvas once, at the top
level of the program, and moves the pen to its center. Without that sentence the
canvas is 640 by 480.
`уперед 80.`, `назад 40.`, `праворуч 90.`, and
`ліворуч 90.` move and turn. `додому.` returns the pen to the center, facing
up. `очистити малюнок.` clears the picture and homes the pen. The canvas keeps
its proportions. The editor opens the picture in its own
window, and `nightingale --малюнок файл.svg програма.слв` writes SVG when the pen
has drawn. The same source produces the same segments. A user name hides these
actions.
`нехай елемент 2 у числах це 9.` writes a list element. `нехай елемент це 4.`
remains a name declaration. Name forms not matched by the previous rules may be recognized
using the Hunspell dictionary.

For compatibility, the new library action names are not reserved: an existing
value, parameter, or action takes precedence over a built-in name under the
same name lookup rules. For example, `нехай зараз це 8.` makes `зараз` a
value, and a user-defined `дія записати ...` shadows the file action. If a
value is named `модуль`, calling `модуль з ...` does not turn it into an
action. Choose another user name to access the corresponding library action.

The previously reserved names `довжина` and `прочитати`, including their
previous ending keys, remain reserved. The compound `прочитати файл` is a
built-in construct. The existing syntax for `кількість`, `текст`, and `число`
is retained: with an argument and no `з`, the built-in action is used even if
a value has that name; a call with `з` can invoke a user-defined action. For
example, after `нехай число це 7.`, standalone `число` yields `7`, while
`число «42»` converts text to a number.

## Editor

`nightingale-gui` is a Qt Widgets window: highlighting, open and save of
`.слв` files, run on a background thread, stop, an output pane, and an error
list that moves the cursor to the reported line. “Файл → Відкрити теку” shows the `.слв` and `.слвб` files in that folder; opening one file lists the others beside the editor. Run starts from the current file, and an error in another file opens it and places the cursor. The editor checks changed text
without executing it and updates the error list. The window starts with the
language features example. “Файл → Приклади” opens the rest of the library in
`examples`: the dungeon game «Підземелля», arithmetic with signs, a quadratic equation, Gaussian elimination, logic, loops, actions, a shape library,
a program that includes that library, lists, records, methods, filtering, text, and input.
`packaging/linux/bundle.sh` packs `nightingale`, `nightingale-gui`, the Qt libraries, and the platform plugins together. Hunspell stays a system library.
A file or example just opened is not marked modified until the text
actually differs from what was loaded. The open dialog and the folder list show `*.слв` and `*.слвб` files. Each open file has its own tab. Under the output pane there is an input field. Its
lines are the stream for `прочитати`. Lines written before the run are read first; then the window waits, and Enter
sends the next line. An empty Enter, and the end of the stream in the console,
yield empty text. A direct `нехай число це прочитати` still becomes a number,
and `нехай прапор це прочитати` a boolean, because the compiler records that
mode. A larger expression keeps the line as text.
`nightingale-lsp` speaks LSP over standard streams and calls the same `Engine`.
It publishes diagnostics (UTF-16 positions from zero, a 350 ms pause, and a stale result is dropped),
completion, go to definition, hover, and formatting from `tabSize` and `insertSpaces`.
A diagnostic from `включити` stays on its own file. The server does not debug.
The editor calls the same `Engine` as the command. Click a line number to set a
breakpoint; the red mark sits to the left of the digit. “Налагодити” runs until
the next breakpoint. With none set, it pauses on the first sentence. The command
does the same: `nightingale --налагоджувати file.slv --точка 12`. While paused,
continue, step to the next sentence, step into an action, globals, locals, and the
call stack are available. The command and the editor do not debug a `.слвб` file.
The side rail shows line numbers, and diagnostic spans receive wavy underlines.
Selecting an error moves the cursor to its source position. While debugging is
paused, the current source line is highlighted and the cursor moves to it.
The highlight is cleared when the run finishes. Completion opens as a word is
typed and lists only matches for that prefix. A plain space does not open the
full list; `Ctrl+Space` opens completion at the cursor. It offers keywords and
visible declarations. `F1` opens the language reference at the word or sign under the cursor;
“Довідка → Зміст довідки” opens the full text.
Action entries show their parameters as originally declared; selecting one inserts
the action name. Local names are shown inside their action.

Hovering over or clicking a name in the editor opens a compact tooltip.
Inflected forms resolve through the engine's declaration rules.
It shows the symbol kind and declaration scope. Actions list every argument and
arity; variables show whether they are local and where they are declared; records
show fields; parameters show their action scope. Built-in actions show their purpose and
argument count. Completion does not open inside strings or comments. F12 or “Редагування → Перейти до
оголошення” finds the declaration under the cursor; ambiguous or unknown
names are not guessed.

“Редагування → Знайти” (`Ctrl+F`) opens forward/backward search with wrapping
and a “3 з 12” counter. Case and whole-word matching stay off until their
boxes are checked. The search toolbar can replace the current match or all
matches. `Ctrl+G` jumps to a line, and `F8` / `Shift+F8` move between errors.
The “Зміст” side list shows actions, records, and values. The error tab shows
how many there are. “Редагування → Форматувати” (`Ctrl+Shift+I`) normalizes
block indentation and spacing between tokens. It preserves name spelling,
quoted text, comments, and periods. The block width comes from the editor settings:
spaces or a tab. The default is four spaces.
Syntactically invalid text is not changed. The current line has a quiet background,
separate from the debug pause. Indent guides follow the indent width. The cursor
highlights a matching `якщо`, `поки`, `для`, `дія`, `кінець`, or parenthesis.
`Ctrl++`, `Ctrl+-`, and `Ctrl+0` zoom the font between 6 and 72 points and save it.
Submitted input is echoed in the output with “›”. Up and down recall lines from
the current run only, and the input field can be resized. While debugging is
paused, Enter submits a line only when the program is waiting on `прочитати`.
The values tab is a tree of globals and frames; clicking a frame jumps to its
line, and a value can be copied. An empty window shows a start screen with a new
file, recent texts, and a few examples. Saved paths reopen; examples that have
no path of their own are not stored as files. The unsaved-changes prompt stays.
The toolbar shows labels beside run, stop, and debug.
The engine checks that the
formatted token sequence is unchanged. Formatting is one undoable edit and
its result is discarded if the text changed while formatting was running.

“Файл → Останні файли” keeps up to ten opened or saved paths across launches;
the list can be cleared. On a `.слв` tab, run executes the text in the window even if it is
unsaved. On a `.слвб` tab, run executes the stored bytes. The editor does not format that listing,
save it as source, or assemble it again. If text changes during execution, the editor warns that the result
belongs to the earlier version and checks the new text again. Stop still
uses the instruction-level stop flag.

Latin letters `A–Z` and `a–z` in identifiers are highlighted in dark yellow on light editor
backgrounds and light yellow on dark ones to distinguish
them from Cyrillic, such as Latin `y` from Ukrainian `у`. In mixed identifiers
only Latin letters are highlighted; strings and comments retain their colors.

The Settings menu has Font, Highlighting, Window Theme, and Indent tabs. Highlighting offers
light, dark, and contrast presets plus separate colors and styles for keywords, strings,
comments, numbers, and Latin letters. The Window Theme tab controls window, editor,
button, selection, and selection-text colors.

The Font tab opens a font and size selector with a preview. The editor defaults to the system fixed-width font at 12 points;
the selectable range is 6–72 points. “Зберегти” applies and persists the
selection for future launches, while “Скасувати” leaves it unchanged. The
setting affects program text, not the output pane, and is stored per user
using Qt's platform settings.
On Linux this is usually `~/.config/Nightingale/Nightingale.conf`, or the
corresponding file under `$XDG_CONFIG_HOME`; the keys are `editor/fontFamily`,
`editor/fontSize`, `editor/indentTabs`, and `editor/indentSpaces`. Invalid stored values fall back to their defaults.
The Indent tab chooses spaces or a tab character and a width from 1 to 16 spaces.
Enter places the new line at the block level, Tab adds one level, and Shift+Tab removes one.
`кінець` and `інакше` at the start of a line move to that word's level.
Indentation does not change the program: a block ends at `кінець`, not at the spaces.

```sh
./build/gui/apps/gui/nightingale-gui
```

## Requirements

- CMake 3.25 or newer, Ninja, and Git.
- A C++23 compiler and standard library, including `<format>` and `<print>`.
  This tree is tested with GCC 16 and libstdc++ 16 on Linux.
- Qt 6 Widgets and Concurrent, including moc. On Debian or Ubuntu the package is usually
  `qt6-base-dev`. Qt is not downloaded by the project.
- Optional: Hunspell development files and the UTF-8 Ukrainian `uk_UA.aff`
  and `uk_UA.dic` files. On Debian or Ubuntu these are usually provided by
  `libhunspell-dev` and `hunspell-uk`.
- Optional: clangd, clang-format, and clang-tidy.

When tests are enabled, CMake uses an installed Catch2 3 (the `catch2` package
on Debian and Ubuntu). If none is installed, v3.5.2 is downloaded into the
build directory on the first configuration, which needs network.

## Build and test

```sh
cmake --preset dev
cmake --build --preset dev
ctest --preset dev
./build/dev/apps/cli/nightingale examples/привітання.слв

cmake -S . -B build/without-hunspell -G Ninja -DBUILD_GUI=OFF -DENABLE_HUNSPELL=OFF
cmake --build build/without-hunspell
ctest --test-dir build/without-hunspell --output-on-failure

cmake --preset release
cmake --build --preset release
```

`BUILD_GUI` defaults to ON. A Qt kit in a custom directory belongs in the
ignored `CMakeUserPresets.json`:

```json
{
    "version": 3,
    "configurePresets": [
        {
            "name": "gui-local",
            "inherits": "gui",
            "cacheVariables": {
                "CMAKE_PREFIX_PATH": "$env{HOME}/Qt/6.12.0/gcc_64"
            }
        }
    ],
    "buildPresets": [{ "name": "gui-local", "configurePreset": "gui-local" }]
}
```

Other presets: `sanitized` (ASan and UBSan) and `analyze` (clang-tidy).
`format` and `format-check` exist when clang-format is found.

`ENABLE_HUNSPELL` defaults to ON. At configure time CMake looks for the library
and the `uk_UA.aff` / `uk_UA.dic` pair, including in `/usr/share/hunspell`.
The `Ukrainian name forms` CMake message reports the selected mode. If any
dependency is missing, configuration succeeds and the build uses ending rules.
Reconfigure after installing a dictionary. Custom file paths can be supplied
through the CMake variables `HUNSPELL_UK_AFF` and `HUNSPELL_UK_DIC`.
Their discovered paths are embedded in the build and must remain accessible at
runtime; missing files cause a fallback. A Hunspell-enabled build also requires
the shared library at runtime.

| Option                      | Default | Purpose                           |
| --------------------------- | ------- | --------------------------------- |
| `BUILD_APPS`                | ON      | Build the command                 |
| `BUILD_GUI`                 | ON      | Build the editor                  |
| `BUILD_TESTS`               | ON      | Build tests with Catch2 3         |
| `ENABLE_WARNINGS_AS_ERRORS` | OFF     | Fail on project warnings          |
| `ENABLE_SANITIZERS`         | OFF     | Enable ASan and UBSan             |
| `ENABLE_CLANG_TIDY`         | OFF     | Analyze project sources           |
| `ENABLE_HUNSPELL`           | ON      | Use the dictionary when available |

Clangd reads `build/gui/compile_commands.json` (see `.clangd`). Configure
`gui` or `gui-local` before editing, then restart the language server if the
toolchain changes.
