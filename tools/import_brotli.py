#!/usr/bin/env python3
"""Import the decoder portion of the pinned Brotli release, or verify it offline."""
import argparse
import hashlib
import json
from pathlib import Path
import tarfile

ROOT = Path(__file__).resolve().parents[1]
DEST = ROOT / "userland/libfreetype/brotli"
LICENSE = ROOT / "license/brotli-LICENSE"
VERSION = "1.2.1"
URL = f"https://codeload.github.com/google/brotli/tar.gz/refs/tags/v{VERSION}"
SHA256 = "98d35d11a78dc453aebb7d10c3748f3f73ff78c8267c0dc697b8631f67bf7e8f"


def manifest():
    files = {str(p.relative_to(DEST)): hashlib.sha256(p.read_bytes()).hexdigest()
             for p in sorted(DEST.rglob("*")) if p.is_file() and p != DEST / "manifest.json"}
    return dict(version=VERSION, url=URL, sha256=SHA256, files=files)


def install(archive):
    if hashlib.sha256(archive.read_bytes()).hexdigest() != SHA256:
        raise SystemExit("unexpected Brotli archive digest")
    imported = set()
    with tarfile.open(archive) as tar:
        for entry in tar:
            if not entry.isfile():
                continue
            name = Path(entry.name).relative_to(f"brotli-{VERSION}")
            if not (name == Path("LICENSE") or
                    (name.parent in (Path("c/common"), Path("c/dec"))
                     and name.suffix in (".c", ".h")) or
                    (name.parent == Path("c/include/brotli") and
                     name.name in ("decode.h", "port.h", "types.h", "shared_dictionary.h"))):
                continue
            imported.add(str(name))
            path = DEST / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(tar.extractfile(entry).read())
    if imported != set(manifest()["files"]):
        raise SystemExit("unexpected files in Brotli tree, check for stale sources")
    LICENSE.write_bytes((DEST / "LICENSE").read_bytes())
    (DEST / "manifest.json").write_text(json.dumps(manifest(), indent=2) + "\n")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    group = parser.add_mutually_exclusive_group(required=True)
    group.add_argument("--import", dest="archive", type=Path, metavar="ARCHIVE")
    group.add_argument("--verify", action="store_true")
    args = parser.parse_args()
    if args.archive:
        install(args.archive)
    if (manifest() != json.loads((DEST / "manifest.json").read_text())
            or LICENSE.read_bytes() != (DEST / "LICENSE").read_bytes()):
        raise SystemExit("Brotli source, pin or licence differs from manifest")
    print(f"Brotli {VERSION} decoder and licence verified")


if __name__ == "__main__":
    main()
