#!/bin/sh
# Copyright (c) 2026 re-v0
# SPDX-License-Identifier: MPL-2.0
#
# The icon of hoard.exe (data/io.github.re_v0.Hoard.ico), every size
# Windows asks for, drawn from the app's SVG. Needs rsvg-convert and Pillow.
# Run again after the SVG changes; the .ico is kept in the repository.
set -e
cd "$(dirname "$0")/.."
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
svg=data/icons/hicolor/scalable/apps/io.github.re_v0.Hoard.svg
for size in 16 20 24 32 40 48 64 96 128 256; do
    rsvg-convert -w "$size" -h "$size" "$svg" -o "$work/$size.png"
done
python3 -I - "$work" data/io.github.re_v0.Hoard.ico <<'PY'
import sys
from PIL import Image
work, target = sys.argv[1], sys.argv[2]
sizes = [16, 20, 24, 32, 40, 48, 64, 96, 128, 256]
images = [Image.open(f"{work}/{size}.png").convert("RGBA") for size in sizes]
images[-1].save(target, format="ICO", sizes=[(s, s) for s in sizes], append_images=images[:-1])
PY
echo "data/io.github.re_v0.Hoard.ico written"
