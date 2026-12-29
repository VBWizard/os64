#!/bin/bash
# The fonts tools/pages/pile3-fonts.html names, into tools/pages/fonts/
# (not kept in git): copies of the licensed fixtures, and a WOFF made from
# one with Python's zlib, each table compressed (font_unwrap.c's input).
set -eu
cd "$(git rev-parse --show-toplevel)"
out=tools/pages/fonts
mkdir -p "$out"
src=userland/libfreetype/fixtures
cp "$src/DejaVuSansMono.woff2" "$src/SourceCodePro-Regular.woff2" "$out/"
cp "$src/SourceCodePro-Regular.otf" "$src/DejaVuSerif.ttf" "$src/DejaVuSerif-Italic.ttf" "$out/"
python3 -I tools/pages/sfnt_to_woff.py "$src/DejaVuSans-Bold.ttf" "$out/DejaVuSans-Bold.woff"
ls -la "$out"
