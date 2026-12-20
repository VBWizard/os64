#!/usr/bin/env python3
"""A document of its own, written: the negative proofs of libhtml's second
kind of parser (os64_html_parser_for_document; the rules are html.h's A
DOCUMENT OF ITS OWN, WRITTEN), using isolated source files and bounded logs.

Each mutant breaks one rule in a copy of one libhtml source file, outside
the tree, and runs the made-document cases (test_html_made.inc) built
against it. A mutant is caught when the driver fails with a check's FAIL, a
sanitizer's report or libhtml's fatal; MISSED when it passes or dies of
anything else; "did not build" when its copy does not compile. The driver is
the DOM suite's, built here with `-DHTML_RECLAIM_TEST` at -O1 under the
sanitizers, and tools/mutants_parallel.py runs the suite unmutated first:
    bash tools/test_html_dom_host.sh --made
--only runs the mutants whose name contains it; --logs keeps each mutant's
log."""
import argparse
import os
from pathlib import Path
import resource
import shutil
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parent.parent
LIMIT = 8 * 1024 * 1024
CASE_SECONDS = 600
FLAGS = ["-std=c11", "-O1", "-g", "-Wall", "-Wextra", "-Werror", "-pthread",
         "-DHTML_RECLAIM_TEST", "-fsanitize=address,undefined", "-fno-sanitize-recover=all"]
INCLUDES = ["userland/libhtml/include", "userland/libos64/include", "abi/include", "tools"]
HTML = ["userland/libhtml/" + name + ".c" for name in
        ["core", "encoding", "tokenizer", "tree", "dom", "fragment", "serialize", "shadow", "range"]]
CORE = "userland/libhtml/core.c"
TREE = "userland/libhtml/tree.c"
mutants = [
    # The status is the parser's own, in both directions: what a made parse
    # meets is not said of the page...
    ('status-refusal-is-the-parsers', CORE,
     "        p->status->refusal = status;", "        p->d->pub.refusal = status;"),
    ('status-work-is-the-parsers', CORE,
     "    p->status->work += n;", "    p->d->pub.work += n;"),
    # ...and the page's refusal does not stop the made parse.
    ('status-page-refusal-not-the-made', CORE,
     "    if (p->status->refusal)\n        return p->status->refusal;\n    if (len && !d_text_ok",
     "    if (p->d->pub.refusal)\n        return p->d->pub.refusal;\n    if (len && !d_text_ok"),
    # Its caps are the arena's own parser's, not libhtml's defaults.
    ('caps-bytes-are-the-pages', CORE,
     "    p->opt.max_bytes = d->max_bytes;", ""),
    ('caps-work-is-the-pages', CORE,
     "    p->opt.max_work = d->max_work;", ""),
    # Born started: UTF-8 text with no sniff, parsed as it is appended.
    ('born-started', CORE,
     "        p->started = p->straight = true;", "        p->straight = true;"),
    # Its scripts carry the host's bits.
    ('script-born-marked', TREE,
     "        n->binding |= p->created_binding;", "        (void)p;"),
    # It takes text by append alone.
    ('feed-is-not-the-made-parsers', CORE,
     "    if (p->ended || p->made)", "    if (p->ended)"),
    # The tell's owner: an append with an element it may link under in
    # another arena is refused whole, and so is the end, however it is
    # reached; an open template's contents count; `end` is not its verb.
    ('foreign-append-refused', CORE,
     "    if (foreign(p)) {", "    if (false && foreign(p)) {"),
    ('foreign-end-refused', CORE,
     "    if ((p->cut || p->ended) && !p->status->refusal && p->made && foreign(p))\n"
     "        h_refuse(p, OS64_HTML_NOT_SUPPORTED);",
     ""),
    ('foreign-template-contents', CORE,
     "            (open->template_contents && !os64_html_owns_node(doc, open->template_contents)))",
     "            false)"),
    ('end-is-not-the-made-parsers', CORE,
     "    if (p->made)\n        return OS64_HTML_BAD_ARGUMENT;\n    p->moved = false;\n    p->ended = true;",
     "    p->moved = false;\n    p->ended = true;"),
    # Every way out releases the writer: the count, the references it took,
    # and destroy as abandon.
    ('release-drops-the-writer', CORE,
     "        d->writers--;", ""),
    # The mode outlives the parser, on its document.
    ('release-leaves-the-mode', CORE,
     "        if (p->made)\n            ((HNode *)p->root)->quirks = (uint8_t)p->status->quirks;\n", ""),
    ('release-drops-its-own-refs', CORE,
     "    d_ref(d, p->root, true, false);\n    d_ref(d, p->html, true, false);",
     "    d_ref(d, &d->root, true, false);\n    d_ref(d, &d->html, true, false);"),
    ('destroy-abandons', CORE,
     "    if (p->second) {\n        os64_html_parser_abandon(p);\n        return;\n    }", ""),
    # The writers count guards both frees.
    ('writers-guard-document-free', CORE,
     "    if (d->writers)\n        fatal(", "    if (false)\n        fatal("),
    ('writers-guard-group-free', CORE,
     "        if (d->held || d->pinned || d->readers || d->ranges || d->parser || d->writers)",
     "        if (d->held || d->pinned || d->readers || d->ranges || d->parser)"),
    ('writers-counted', CORE,
     "    d->writers++;", ""),
    # The input buffer keeps its storage between appends.
    ('buffer-compacted-not-freed', CORE,
     "            p->written_len = p->written_at = p->insertion = 0;", "            written_free(p);"),
]
ARGUMENT = "--made"
# What a caught mutant's log shows. A timeout, the file-size signal or an
# arbitrary crash is no evidence that a check recognized the defect.
MARKS = ["FAIL", "ERROR: AddressSanitizer", "runtime error:", "libhtml: "]


def child_limits():
    resource.setrlimit(resource.RLIMIT_FSIZE, (LIMIT, LIMIT))
    resource.setrlimit(resource.RLIMIT_CORE, (0, 0))


def run(command, log):
    env = dict(os.environ)
    env["ASAN_OPTIONS"] = "detect_leaks=1"
    with log.open("wb") as stream:
        try:
            result = subprocess.run(command, cwd=ROOT, stdout=stream, stderr=subprocess.STDOUT,
                                    env=env, timeout=CASE_SECONDS, preexec_fn=child_limits)
            status = result.returncode
        except subprocess.TimeoutExpired:
            status = None
    # Deliberately bounded even for a mutant producing repeated diagnostics.
    with log.open("rb") as stream:
        excerpt = stream.read(65536).decode("utf-8", errors="replace")
    return status, excerpt


def compile_source(source, output, original, log):
    command = ["cc"] + FLAGS + ["-I" + str(ROOT / path) for path in INCLUDES]
    command += ["-I" + str((ROOT / original).parent), "-c", str(source), "-o", str(output)]
    status, excerpt = run(command, log)
    return status == 0, excerpt


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("--only", help="run the mutants whose name contains this")
    parser.add_argument("--logs", type=Path, help="keep each mutant's log here")
    args = parser.parse_args()
    selected = [m for m in mutants if not args.only or args.only in m[0]]
    if not selected:
        parser.error("no mutant matches --only")
    if args.logs:
        args.logs.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="html-made-mutants-") as work:
        work = Path(work)
        sources = HTML + ["tools/test_html_dom_host.c"]
        objects = {}
        for index, source in enumerate(sources):
            obj = work / (str(index) + ".o")
            built, excerpt = compile_source(ROOT / source, obj, source, work / "compile.log")
            if not built:
                print("compile failed: " + source + "\n" + excerpt, file=sys.stderr)
                return 2
            objects[source] = obj

        def link(executable, changed=None):
            paths = [changed[1] if changed and path == changed[0] else objects[path] for path in sources]
            status, excerpt = run(["cc"] + FLAGS + list(map(str, paths)) + ["-o", str(executable)], work / "link.log")
            return status == 0, excerpt

        driver = work / "baseline"
        linked, excerpt = link(driver)
        status, excerpt = run([str(driver), ARGUMENT], work / "baseline.log") if linked else (1, excerpt)
        if status != 0:
            print("baseline failed\n" + excerpt[:4096], file=sys.stderr)
            return 2
        print("made baseline: PASS", flush=True)
        caught, missed, unbuilt = [], [], []
        for name, filename, old, new in selected:
            source = (ROOT / filename).read_text()
            if source.count(old) != 1:
                print(f"{name}: the text to break is not found once in {filename}", file=sys.stderr)
                return 2
            modified = work / (name + ".c")
            modified.write_text(source.replace(old, new))
            obj, driver, log = work / (name + ".o"), work / name, work / (name + ".log")
            built, excerpt = compile_source(modified, obj, filename, log)
            if built:
                built, excerpt = link(driver, (filename, obj))
            if not built:
                verdict = "did not build"
                unbuilt.append(name)
            else:
                status, excerpt = run([str(driver), ARGUMENT], log)
                if status not in (0, None) and any(mark in excerpt for mark in MARKS):
                    verdict = "caught"
                    caught.append(name)
                else:
                    verdict = "MISSED"
                    missed.append(name)
            if args.logs:
                shutil.copyfile(log, args.logs / (name + ".log"))
            print(f"{name}: {verdict}", flush=True)
        print(f"\nMade-document mutants: {len(caught)} caught, {len(missed)} missed, {len(unbuilt)} did not build",
              flush=True)
    return 0 if len(caught) == len(selected) else 1


if __name__ == "__main__":
    raise SystemExit(main())
