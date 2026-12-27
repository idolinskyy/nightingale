#!/bin/sh
# deb.sh каталог-збірки файл.deb
set -eu

if [ "$#" -ne 2 ]; then
  echo "Використання: deb.sh каталог-збірки файл.deb" >&2
  exit 2
fi

build=$1
outfile=$2
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
root=$(CDPATH= cd -- "$here/../.." && pwd)
version=$(sed -n 's/^    VERSION \([0-9][0-9.]*\).*/\1/p' "$root/CMakeLists.txt" | head -n 1)
arch=$(dpkg --print-architecture)
stage=$(mktemp -d)
trap 'rm -rf "$stage"' EXIT

"$here/bundle.sh" "$build" "$stage/opt/nightingale"
mkdir -p "$stage/usr/bin" "$stage/usr/share/applications" \
  "$stage/usr/share/icons/hicolor/scalable/apps" \
  "$stage/usr/share/icons/hicolor/256x256/apps" \
  "$stage/usr/share/doc/nightingale" "$stage/DEBIAN"

cat > "$stage/usr/bin/nightingale" << 'EOF'
#!/bin/sh
exec /opt/nightingale/bin/nightingale "$@"
EOF
cat > "$stage/usr/bin/nightingale-gui" << 'EOF'
#!/bin/sh
exec /opt/nightingale/nightingale-gui "$@"
EOF
cat > "$stage/usr/bin/nightingale-lsp" << 'EOF'
#!/bin/sh
exec /opt/nightingale/bin/nightingale-lsp "$@"
EOF
chmod 755 "$stage/usr/bin/nightingale" "$stage/usr/bin/nightingale-gui" "$stage/usr/bin/nightingale-lsp"

sed 's|^Exec=.*|Exec=/usr/bin/nightingale-gui|' "$here/nightingale.desktop" > "$stage/usr/share/applications/nightingale.desktop"
cp "$root/apps/gui/resources/icons/book-open.svg" "$stage/usr/share/icons/hicolor/scalable/apps/nightingale.svg"
python3 "$here/make-icon.py" "$stage/usr/share/icons/hicolor/256x256/apps/nightingale.png"
# shellcheck disable=SC1091
. "$here/notices.sh"
copy_notices "$stage/usr/share/doc/nightingale" "$root"

libs=$(mktemp)
LD_LIBRARY_PATH="$stage/opt/nightingale/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" \
  find "$stage/opt/nightingale" -type f \( -name '*.so' -o -name '*.so.*' -o -perm -111 \) -print \
  | while read -r binary; do
      ldd "$binary" 2>/dev/null || true
    done \
  | awk '/=>/ && $3 ~ /^\// {print $3}' \
  | sort -u \
  | while read -r library; do
      case $library in
        "$stage"/*) continue ;;
      esac
      readlink -f "$library"
    done \
  | sort -u > "$libs"
if [ ! -s "$libs" ]; then
  echo "Не вдалося визначити бібліотеки пакунка." >&2
  rm -f "$libs"
  exit 1
fi
depends=$(xargs dpkg -S < "$libs" 2>/dev/null | cut -d: -f1 | sed 's/^ *//;s/ *$//' | sort -u | paste -sd ',' -)
rm -f "$libs"
if [ -z "$depends" ]; then
  echo "Не вдалося визначити залежності пакунка." >&2
  exit 1
fi

recommends=
if ldd "$stage/opt/nightingale/bin/nightingale" | grep -q hunspell; then
  recommends="hunspell-uk"
fi

size=$(du -sk "$stage" | awk '{print $1}')
{
  echo "Package: nightingale"
  echo "Version: $version"
  echo "Section: devel"
  echo "Priority: optional"
  echo "Architecture: $arch"
  echo "Maintainer: Ihor Dolinskyi <idolinskyy@gmail.com>"
  echo "Installed-Size: $size"
  echo "Depends: $depends"
  if [ -n "$recommends" ]; then
    echo "Recommends: $recommends"
  fi
  echo "Description: українська мова програмування Соловей"
  echo " Команда nightingale, редактор nightingale-gui і мовний сервер nightingale-lsp."
  echo " Редактор містить довідку мови. Пакунок зібрано для Linux $arch."
  echo " Бібліотеки Qt лежать у /opt/nightingale. zlib, Hunspell і графічні"
  echo " бібліотеки системи беруться з залежностей. Словник hunspell-uk лише"
  echo " рекомендований: під час запуску програма шукає uk_UA у стандартних"
  echo " каталогах тієї системи, де її запустили."
} > "$stage/DEBIAN/control"

mkdir -p "$(dirname -- "$outfile")"
dpkg-deb --root-owner-group -Zxz --build "$stage" "$outfile" >/dev/null
echo "$outfile"
