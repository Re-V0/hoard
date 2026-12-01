#!/bin/sh
# Copyright (c) 2026 re-v0
# SPDX-License-Identifier: MPL-2.0
#
# Checks an installed package the way it is used: its files, the Python half
# from a folder of pictures to a taste model, and the window.
set -eu

test -x /usr/bin/hoard
test -f /usr/share/applications/io.github.re_v0.Hoard.desktop
test -f /usr/share/icons/hicolor/scalable/apps/io.github.re_v0.Hoard.svg
test -f /usr/share/hoard/schema.sql
test -f /usr/share/hoard/sources.json

home=$(mktemp -d)
export HOME="$home" XDG_DATA_HOME="$home/data" XDG_CONFIG_HOME="$home/config" XDG_CACHE_HOME="$home/cache"
export PYTHONDONTWRITEBYTECODE=1 LANG=C.UTF-8
mkdir -p "$home/pictures" "$XDG_CONFIG_HOME/hoard"
python3 -c "
from PIL import Image
for i in range(4):
    Image.new('RGB', (60 + i, 40), (60 * i, 90, 30)).save('$home/pictures/%d.png' % i)"
printf '[library]\nfolders=%s\n' "$home/pictures" > "$XDG_CONFIG_HOME/hoard/hoard.conf"

cd /usr/share/hoard/ml
python3 -m hoard_ml sources | grep -q '^Danbooru'
python3 -m hoard_ml import-library --no-blairqt --folder "$home/pictures" | grep -q 'added 4 images'
python3 -m hoard_ml train
python3 -m hoard_ml status | grep -q 'library: 4'

# The window opens, reads the library and stays until it is stopped (124).
cd /
code=0
QT_QPA_PLATFORM=offscreen timeout 15 hoard > "$home/out.txt" 2>&1 || code=$?
cat "$home/out.txt"
test "$code" = 124
if grep -qiE 'driver not loaded|cannot open|Could not (find|load) the Qt platform plugin' "$home/out.txt"; then
    exit 1
fi
echo "installed and working"
