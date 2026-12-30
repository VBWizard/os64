#!/bin/bash
# Preview from tools/pages. The variable gallery loads sibling files,
# as in the staged pages lot. pile3-fonts.html uses fonts/ and includes
# a WOFF made with Python's zlib, each table compressed separately.
set -eu
cd "$(git rev-parse --show-toplevel)"
out=tools/pages/fonts
mkdir -p "$out"
src=userland/libfreetype/fixtures
cp "$src/switch.ttf" "$src/switch.woff" "$src/switch.woff2" tools/pages/
cp "$src/DejaVuSansMono.woff2" "$src/SourceCodePro-Regular.woff2" "$out/"
cp "$src/SourceCodePro-Regular.otf" "$src/DejaVuSerif.ttf" "$src/DejaVuSerif-Italic.ttf" "$out/"
python3 -I tools/pages/sfnt_to_woff.py "$src/DejaVuSans-Bold.ttf" "$out/DejaVuSans-Bold.woff"
ls -la "$out"
