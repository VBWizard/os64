#!/usr/bin/env python3
"""Regenerate the checked-in WOFF2 fixtures. See fixtures/FIXTURES.md."""
from hashlib import sha256
from pathlib import Path
from fontTools.ttLib.woff2 import compress

fixtures = Path(__file__).resolve().parents[2] / "userland/libfreetype/fixtures"
for name in ("DejaVuSans.ttf", "DejaVuSansMono.ttf",
             "SourceCodePro-Regular.otf", "SourceSans3-Regular.otf"):
    src = fixtures / name
    dest = src.with_suffix(".woff2")
    compress(src, dest)
    print(f"| `{dest.name}` | `{sha256(dest.read_bytes()).hexdigest()}` | {dest.stat().st_size:,} |")
