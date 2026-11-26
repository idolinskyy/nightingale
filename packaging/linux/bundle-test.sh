#!/bin/sh
set -eu

root=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
build=${1:-$root/build/gui}
stage=$(mktemp -d)
trap 'rm -rf "$stage"' EXIT

"$root/packaging/linux/bundle.sh" "$build" "$stage/bundle" >/dev/null

if [ ! -x "$stage/bundle/bin/nightingale" ] || [ ! -x "$stage/bundle/nightingale-gui" ]; then
  echo "У пакунку немає команди або редактора." >&2
  exit 1
fi
if [ ! -f "$stage/bundle/lib/libQt6Core.so.6" ]; then
  echo "У пакунку немає бібліотеки Qt." >&2
  exit 1
fi
if [ ! -f "$stage/bundle/plugins/platforms/libqoffscreen.so" ]; then
  echo "У пакунку немає додатка платформи." >&2
  exit 1
fi
if find "$stage/bundle" -iname '*hunspell*' | grep -q .; then
  echo "Пакунок не має містити Hunspell." >&2
  exit 1
fi

output=$("$stage/bundle/bin/nightingale" "$root/examples/привітання.слв")
printf '%s' "$output" | grep -q "Привіт, Олена!"

QT_QPA_PLATFORM=offscreen "$stage/bundle/nightingale-gui" >/tmp/nightingale-bundle-gui.log 2>&1 &
pid=$!
sleep 1
if ! kill -0 "$pid" 2>/dev/null; then
  echo "Редактор із пакунка не відкрився." >&2
  cat /tmp/nightingale-bundle-gui.log >&2 || true
  exit 1
fi
if ! grep -q "$stage/bundle/lib/libQt6Core" "/proc/$pid/maps"; then
  echo "Редактор узяв Qt не з пакунка." >&2
  kill "$pid" || true
  wait "$pid" || true
  exit 1
fi
kill "$pid"
wait "$pid" || true
