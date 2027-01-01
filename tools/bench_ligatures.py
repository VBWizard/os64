#!/usr/bin/env python3
"""Build the same real-font flow_layout driver against either source tree."""
import argparse
import concurrent.futures
from pathlib import Path
import runpy
import shlex
import subprocess
import tempfile

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("root", type=Path, help="source tree with tools, userland, shared and abi")
parser.add_argument("output", type=Path)
args = parser.parse_args()
root = args.root.resolve()
driver = Path(__file__).resolve().with_suffix(".c")
suite = (root / "tools/test_libflow_host.sh").read_text()


def array(name):
    return shlex.split(suite.split(name + "=(", 1)[1].split(")", 1)[0])


fonts, port = runpy.run_path(str(root / "tools/test_freetype_host.py"))["sources"]()
sources = [driver if s == "tools/test_libflow_host.c" else root / s
           for s in array("host_sources")] + fonts + port
flags = ["-std=c11", "-O2", "-ffunction-sections", "-fdata-sections",
         "-fno-builtin", "-fno-tree-loop-distribute-patterns", "-fcf-protection=none",
         "-DOS64_FREETYPE_HOSTED", "-Iuserland/libfreetype/port",
         "-Iuserland/libfreetype/upstream/include"]
# Use the suite's headers without its fault-injection allocation sizes.
includes = iter(array("host_flags"))
for flag in includes:
    if flag.startswith("-I"):
        flags.append("-I" + next(includes) if flag == "-I" else flag)


def build(pair):
    index, source = pair
    obj = Path(work) / f"{index}.o"
    extra = ["-DFT2_BUILD_LIBRARY"] if source in fonts else []
    subprocess.run(["cc", *flags, *extra, "-c", source, "-o", obj], cwd=root, check=True)
    return obj


with tempfile.TemporaryDirectory() as work, concurrent.futures.ThreadPoolExecutor(3) as pool:
    objects = list(pool.map(build, enumerate(sources)))
    subprocess.run(["cc", "-Wl,--gc-sections", *objects, "-lm", "-o", args.output], check=True)
