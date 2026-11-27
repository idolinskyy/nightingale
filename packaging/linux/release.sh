#!/bin/sh
# Збирає випуск: бінарники, .deb і AppImage.
# Qt поза системним префіксом: CMAKE_PREFIX_PATH=/шлях/до/gcc_64 packaging/linux/release.sh
set -eu

root=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
version=$(sed -n 's/^    VERSION \([0-9][0-9.]*\).*/\1/p' "$root/CMakeLists.txt" | head -n 1)
if [ -z "$version" ]; then
  echo "У CMakeLists.txt немає VERSION." >&2
  exit 1
fi
arch=$(dpkg --print-architecture)
build=${NIGHTINGALE_BUILD_DIR:-$root/build/release}
dist=$root/dist

cd "$root"
if [ -n "${CMAKE_PREFIX_PATH:-}" ]; then
  cmake --preset release -DCMAKE_PREFIX_PATH="${CMAKE_PREFIX_PATH}"
else
  cmake --preset release
fi
cmake --build --preset release

if [ ! -x "$build/apps/cli/nightingale" ] \
  || [ ! -x "$build/apps/gui/nightingale-gui" ] \
  || [ ! -x "$build/apps/lsp/nightingale-lsp" ]; then
  echo "Після збірки немає nightingale, nightingale-gui або nightingale-lsp." >&2
  exit 1
fi

mkdir -p "$dist"
"$root/packaging/linux/deb.sh" "$build" "$dist/nightingale_${version}_${arch}.deb"
"$root/packaging/linux/appimage.sh" "$build" "$dist/nightingale-${version}-${arch}.AppImage"
echo "$dist"
