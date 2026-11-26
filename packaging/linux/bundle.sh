#!/bin/sh
set -eu

if [ "$#" -ne 2 ]; then
  echo "Використання: bundle.sh каталог-збірки каталог-пакунка" >&2
  exit 2
fi

build=$1
dest=$2
gui=$build/apps/gui/nightingale-gui
cli=$build/apps/cli/nightingale

if [ ! -x "$gui" ] || [ ! -x "$cli" ]; then
  echo "Не знайдено зібрані nightingale і nightingale-gui." >&2
  exit 1
fi

qtcore=$(ldd "$gui" | awk '/libQt6Core\.so/{print $3; exit}')
if [ -z "$qtcore" ] || [ ! -f "$qtcore" ]; then
  echo "Не знайдено libQt6Core поруч зі зібраним редактором." >&2
  exit 1
fi
qtroot=$(CDPATH= cd -- "$(dirname -- "$qtcore")/.." && pwd)

rm -rf "$dest"
mkdir -p "$dest/bin" "$dest/lib" "$dest/plugins"

cp "$gui" "$dest/bin/nightingale-gui"
cp "$cli" "$dest/bin/nightingale"

copy_qt() {
  binary=$1
  ldd "$binary" | awk '/=>/ {print $3}' | while read -r library; do
    case $library in
      "$qtroot"/*)
        name=$(basename "$library")
        if [ -f "$library" ] && [ ! -e "$dest/lib/$name" ]; then
          cp "$library" "$dest/lib/$name"
        fi
        ;;
    esac
  done
}

copy_qt "$dest/bin/nightingale-gui"

if [ -d "$qtroot/plugins/platforms" ]; then
  mkdir -p "$dest/plugins/platforms"
  cp "$qtroot/plugins/platforms/"*.so "$dest/plugins/platforms/" 2>/dev/null || true
  for plugin in "$dest/plugins/platforms/"*.so; do
    [ -f "$plugin" ] || continue
    copy_qt "$plugin"
  done
fi
if [ -d "$qtroot/plugins/iconengines" ]; then
  mkdir -p "$dest/plugins/iconengines"
  cp "$qtroot/plugins/iconengines/"*.so "$dest/plugins/iconengines/" 2>/dev/null || true
fi
if [ -d "$qtroot/plugins/imageformats" ]; then
  mkdir -p "$dest/plugins/imageformats"
  cp "$qtroot/plugins/imageformats/"libqsvg.so "$dest/plugins/imageformats/" 2>/dev/null || true
fi

cat > "$dest/bin/qt.conf" << 'EOF'
[Paths]
Prefix = ..
Plugins = plugins
Libraries = lib
EOF

cat > "$dest/nightingale-gui" << 'EOF'
#!/bin/sh
root=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
export LD_LIBRARY_PATH="$root/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
export QT_PLUGIN_PATH="$root/plugins"
exec "$root/bin/nightingale-gui" "$@"
EOF
chmod +x "$dest/nightingale-gui"

echo "$dest"
