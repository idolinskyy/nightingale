#!/bin/sh
# Копіює GPL і нотатки про окремі бібліотеки в каталог пакунка.

copy_notices() {
  dest=$1
  root=$2
  mkdir -p "$dest"
  cp "$root/LICENSE" "$dest/LICENSE"
  cp "$root/NOTICE" "$dest/NOTICE"
  cp "$root/apps/gui/resources/LUCIDE-LICENSE.txt" "$dest/LUCIDE-LICENSE.txt"
  if [ -f /usr/share/doc/zlib1g/copyright ]; then
    cp /usr/share/doc/zlib1g/copyright "$dest/zlib.copyright"
  fi
  if [ -f /usr/share/doc/libgmp10/copyright ]; then
    cp /usr/share/doc/libgmp10/copyright "$dest/gmp.copyright"
  fi
  if [ -f /usr/share/doc/libhunspell-1.7-0/copyright ]; then
    cp /usr/share/doc/libhunspell-1.7-0/copyright "$dest/hunspell.copyright"
  fi
  if [ -f /usr/share/common-licenses/LGPL-3 ]; then
    cp /usr/share/common-licenses/LGPL-3 "$dest/LGPL-3.txt"
  fi
}
