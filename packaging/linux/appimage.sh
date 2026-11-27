#!/bin/sh
# appimage.sh каталог-збірки файл.AppImage
set -eu

if [ "$#" -ne 2 ]; then
  echo "Використання: appimage.sh каталог-збірки файл.AppImage" >&2
  exit 2
fi

build=$1
outfile=$2
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
root=$(CDPATH= cd -- "$here/../.." && pwd)
arch=$(dpkg --print-architecture)
if [ "$arch" != "amd64" ]; then
  echo "Цей скрипт збирає AppImage лише для amd64, зараз $arch." >&2
  exit 1
fi
tools=${NIGHTINGALE_TOOL_DIR:-$root/dist/tools}
stage=$(mktemp -d)
trap 'rm -rf "$stage"' EXIT
appdir=$stage/AppDir

"$here/bundle.sh" "$build" "$appdir"
cp "$here/nightingale.desktop" "$appdir/nightingale.desktop"
python3 "$here/make-icon.py" "$appdir/nightingale.png"
# shellcheck disable=SC1091
. "$here/notices.sh"
copy_notices "$appdir/usr/share/doc/nightingale" "$root"

cat > "$appdir/AppRun" << 'EOF'
#!/bin/sh
root=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
case "${1:-}" in
  --cli)
    shift
    exec "$root/bin/nightingale" "$@"
    ;;
  --lsp)
    shift
    exec "$root/bin/nightingale-lsp" "$@"
    ;;
esac
exec "$root/nightingale-gui" "$@"
EOF
chmod 755 "$appdir/AppRun"

mkdir -p "$tools"
tool=$tools/appimagetool-x86_64.AppImage
if [ ! -x "$tool" ]; then
  curl -fsSL -o "$tool" \
    https://github.com/AppImage/appimagetool/releases/download/continuous/appimagetool-x86_64.AppImage
  chmod 755 "$tool"
fi

mkdir -p "$(dirname -- "$outfile")"
ARCH=x86_64 APPIMAGE_EXTRACT_AND_RUN=1 "$tool" "$appdir" "$outfile" >/dev/null
chmod 755 "$outfile"
echo "$outfile"
