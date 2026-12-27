# nightingale

[Українська](README.uk.md)

Nightingale (Соловей) is a programming language of Ukrainian sentences, plus a command, a Qt editor, and a language server. The language specification is in [docs/мова.md](docs/мова.md). The rules, examples, and limits are also in the editor help: `F1`, or Help → Contents. Includes and file actions stay inside the program directory. The files `examples/*.слв` open from File → Examples. Sine, cosine, tangent, logarithms, roots, factorial, and the rest of the school mathematics through grade 11 are available in every program. Angles are in degrees. Factorial, permutations, combinations, arrangements, and least common multiples stay exact integers.

```text
нехай ім'я це «Олена».
написати «Привіт, », ім'я, «!».
```

<img width="1919" height="1044" alt="image" src="https://github.com/user-attachments/assets/5e90899d-c62f-4cda-b1ea-2435e649727f" />

One build produces three programs:

| File | Role |
| --- | --- |
| `nightingale` | Run `.слв` or `.слвб`, check, assemble, disassemble, debug |
| `nightingale-gui` | Editor |
| `nightingale-lsp` | A separate language server for another editor. The Nightingale window does not start it. |

With no arguments, `nightingale` reads sentences from the terminal. The arrow keys walk the history and Tab completes a word. History is `dialog` under `$XDG_STATE_HOME/nightingale` or `~/.local/state/nightingale`; debugger commands are kept apart in `debug`. A pause also accepts `де`, `змінні`, `стек`, `точка`, `прибрати`, and `до`. `nightingale --допомога` prints the full list.

The program is GNU GPL version 3, in [LICENSE](LICENSE). Libraries used beside the program's own code are listed in [NOTICE](NOTICE).

The source version is 0.3.0. The change notes are in [CHANGELOG.md](CHANGELOG.md). `packaging/linux/release.sh` builds the Linux packages.

## Requirements

Exercised on Linux x86_64, Ubuntu 24.04, GCC 16, CMake 3.28, and Qt 6.12. The packaging scripts do not produce packages for other systems.

Required:

- CMake 3.25 or newer, and Ninja. There is no Visual Studio generator. Configuration downloads replxx for the command's history, highlighting, and completion. Catch2 is downloaded for the tests only when it is not already installed.
- A C++23 compiler with `<format>` and `<print>`. If those headers are missing, the failure is in the standard library.
- zlib headers (`zlib1g-dev` on Debian and Ubuntu). Configuration stops without zlib, because compressed `.слвб` files are part of the engine.
- For the editor, Qt 6 Widgets, Concurrent, and Svg, including `moc`. On Debian and Ubuntu the packages are `qt6-base-dev` and `qt6-svg-dev`. The project does not download Qt. If the kit is outside the system prefix, pass the directory that contains `lib/cmake/Qt6` as `CMAKE_PREFIX_PATH`. Svg has to belong to that same kit; otherwise CMake reports that Qt6Svg was not found.
- `dpkg-deb` for the `.deb` package. The AppImage script downloads `appimagetool` into `dist/tools` when it is missing, which needs network access.

Optional:

- Hunspell (`libhunspell-dev`) and the UTF-8 dictionary pair `uk_UA.aff` / `uk_UA.dic` (`hunspell-uk`). Configuration still succeeds when the library is missing, and the program keeps its built-in endings. The dictionary itself is found at run time: `NIGHTINGALE_HUNSPELL_AFF` and `NIGHTINGALE_HUNSPELL_DIC`, then `uk_UA` beside the executable, then `/usr/share/hunspell`, `/usr/local/share/hunspell`, and `/usr/share/myspell/dicts`. A path discovered at configure time is only the last fallback. A binary linked with Hunspell also needs the shared library at run time. Disable the search with `-DENABLE_HUNSPELL=OFF`.
- GMP (`libgmp-dev`). Exact integers for factorial, permutations, combinations, arrangements, and least common multiples once the result no longer fits an ordinary number. Configuration still succeeds when the library is missing: factorial and permutations stay within 0…18, and combinations, arrangements, and LCM stop when the result does not fit an ordinary number. Disable with `-DENABLE_GMP=OFF`.
- Catch2 3 for tests. Without the `catch2` package, the first configuration fetches v3.5.2 into the build directory and needs network access. `-DBUILD_TESTS=OFF` skips both the tests and that download.
- clang-format, clang-tidy, and clangd.

`ENABLE_SANITIZERS` works with GCC or Clang on Unix. Configuration stops on Windows when the flag is on. `ENABLE_CLANG_TIDY` requires `clang-tidy` on `PATH`.

The flags `-Wall -Wextra -Wpedantic -Wnon-virtual-dtor`, and for project code also `-Wconversion -Wsign-conversion -Wshadow`, are always on. `-DENABLE_WARNINGS_AS_ERRORS=ON` turns them into errors. That option is off by default.

## Build

Presets in `CMakePresets.json`: `dev`, `release`, `sanitized`, `analyze`, and `gui`. A local Qt path belongs in the ignored `CMakeUserPresets.json`.

```sh
cmake --preset dev
cmake --build --preset dev
ctest --preset dev --output-on-failure
./build/dev/apps/cli/nightingale --версія
./build/dev/apps/cli/nightingale examples/привітання.слв
./build/dev/apps/gui/nightingale-gui
```

Without a display, run the editor tests with:

```sh
QT_QPA_PLATFORM=offscreen ctest --preset dev --output-on-failure
```

The tests write Qt settings in the user configuration directory, so they need a usable home directory.

Other presets: `release` (tests off), `sanitized` (ASan and UBSan), and `analyze` (clang-tidy). The `format` and `format-check` targets appear when clang-format is found. `format` does not touch the scripts in `packaging/linux`.

Command only, without Qt:

```sh
cmake -S . -B build/cli -G Ninja -DBUILD_GUI=OFF
cmake --build build/cli
```

Clangd reads `build/gui/compile_commands.json` (see `.clangd`). Restart it after the compiler or the preset changes.

| Option | Default | Effect |
| --- | --- | --- |
| `BUILD_APPS` | ON | Command and `nightingale-lsp` |
| `BUILD_GUI` | ON | Editor. Requires Qt 6 |
| `BUILD_TESTS` | ON | Catch2 and `ctest`. Off in the `release` preset |
| `ENABLE_HUNSPELL` | ON | Dictionary when it is found |
| `ENABLE_GMP` | ON | Exact integers when libgmp is found |
| `ENABLE_WARNINGS_AS_ERRORS` | OFF | Warnings fail the build |
| `ENABLE_SANITIZERS` | OFF | ASan and UBSan |
| `ENABLE_CLANG_TIDY` | OFF | Analysis while compiling |

## Packages for 0.3

The script builds the `release` preset, then writes a `.deb` and an AppImage into `dist/`. Git ignores `dist/`.

```sh
CMAKE_PREFIX_PATH=/path/to/qt/gcc_64 packaging/linux/release.sh
```

Omit `CMAKE_PREFIX_PATH` when CMake already finds the same Qt 6 kit, including Svg. Separately:

```sh
packaging/linux/deb.sh build/release dist/nightingale_0.3.0_amd64.deb
packaging/linux/appimage.sh build/release dist/nightingale-0.3.0-amd64.AppImage
```

The `.deb` installs the command, the editor, and the language server in `/usr/bin`, and places the Qt libraries in `/opt/nightingale`. zlib, GMP, Hunspell, and the graphics libraries come from the system that built the package. `hunspell-uk` is only recommended: at run time the program looks for `uk_UA` in the standard directories of the machine where it is launched. A package built on another machine may refuse to install here when the library package names differ.

The AppImage opens the editor. The command inside the image is `./nightingale-0.3.0-amd64.AppImage --cli --версія`. The language server is `--lsp`. The image carries the Qt kit it was built with and still needs the system glibc, libstdc++ (GLIBCXX_3.4.32), and the X11, OpenGL, and font libraries. It is not a package for an older distribution.

Both packages contain `LICENSE`, `NOTICE`, the Lucide icon license, and, when the build machine has them, the zlib, GMP, Hunspell, and LGPL-3 texts.
