#!/usr/bin/env python3
"""An HTML iframe's navigate mark, its insertion fact and the iframe srcdoc
document's parse: the negative proofs of libhtml's rules for them (html.h's
THE NAVIGATE STAMP AND MARK, THE INSERTION FACT, and os64_html_options_t's
`srcdoc`), using isolated source files and bounded logs.

Each mutant breaks one rule in a copy of one libhtml source file, outside
the tree, and runs the iframe cases (`--iframe-count`: t_iframe_count,
t_iframe_src, t_iframe_addressed) and then the arrival cases
(test_html_arrival.inc, whose t_arrival_srcdoc parses with the flag through
the page parser and an arrival) built against it, stopping at the first
that catches it. A mutant is caught when the driver fails with a check's
FAIL, a sanitizer's report or libhtml's fatal; MISSED when both pass or one
dies of anything else; "did not build" when its copy does not compile. The
driver is the DOM suite's, built here with `-DHTML_RECLAIM_TEST` at -O1
under the sanitizers, and tools/mutants_parallel.py runs both suites
unmutated first:
    bash tools/test_html_dom_host.sh --iframe-count
    bash tools/test_html_dom_host.sh --arrival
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
DOM = "userland/libhtml/dom.c"
mutants = [
    # The mark: srcdoc navigates whatever its value; src only with no
    # srcdoc in no namespace left.
    ('mark-ignores-srcdoc', DOM,
     '    return !ns && (h_eq(name, "srcdoc") || (h_eq(name, "src") && !iframe_has_srcdoc(e)));',
     '    return !ns && h_eq(name, "src") && !iframe_has_srcdoc(e);'),
    ('verb-src-marks-under-srcdoc', DOM,
     '    return !ns && (h_eq(name, "srcdoc") || (h_eq(name, "src") && !iframe_has_srcdoc(e)));',
     '    return !ns && (h_eq(name, "srcdoc") || (h_eq(name, "src") && (iframe_has_srcdoc(e) || true)));'),
    ('srcdoc-same-value-unmarked', DOM,
     '        if (d_iframe(e) && iframe_navigates(e, name, existing->ns))',
     '        if (d_iframe(e) && !h_eq(name, "srcdoc") && iframe_navigates(e, name, existing->ns))'),
    ('srcdoc-removal-unmarked', DOM,
     '    if (d_iframe(e) && iframe_navigates(e, name, old->ns))',
     '    if (d_iframe(e) && !h_eq(name, "srcdoc") && iframe_navigates(e, name, old->ns))'),
    ('srcdoc-namespaced-holds-src-back', DOM,
     '        if (!a->ns && h_eq(a->name, "srcdoc"))',
     '        if (h_eq(a->name, "srcdoc"))'),
    # ...and in a batch, the srcdoc judged on the list the batch leaves.
    ('batch-ignores-srcdoc', DOM,
     '    if (d_iframe(e) && (iframe_attr_touched(had, changes, count, "srcdoc") ||',
     '    if (d_iframe(e) && (false ||'),
    ('batch-src-marks-under-srcdoc', DOM,
     '(iframe_attr_touched(had, changes, count, "src") && !iframe_has_srcdoc(e))))',
     'iframe_attr_touched(had, changes, count, "src")))'),
    # The insertion fact: a srcdoc in no namespace, any value, is an address.
    ('addressed-ignores-srcdoc', CORE,
     '    return os64_html_attr_ns(iframe, NULL, "srcdoc") || (src && src->value && iframe_src_addresses(src->value));',
     '    return src && src->value && iframe_src_addresses(src->value);'),
    ('addressed-namespaced-srcdoc', CORE,
     'os64_html_attr_ns(iframe, NULL, "srcdoc")', 'os64_html_attr(iframe, "srcdoc")'),
    # The iframe srcdoc document: no quirks whatever the doctype, and no
    # missing-doctype error or quirks without one; an arrival keeps the flag.
    ('srcdoc-quirks-doctype', TREE,
     "    if (p->opt.srcdoc)\n        quirks = limited = false;\n", ""),
    ('srcdoc-limited-quirks-doctype', TREE,
     "        quirks = limited = false;", "        quirks = false;"),
    ('srcdoc-quirks-missing-doctype', TREE,
     '        if (!p->opt.srcdoc) {\n            h_error(p, "missing-doctype");\n'
     '            p->status->quirks = OS64_HTML_QUIRKS;\n        }',
     '        if (!p->opt.srcdoc)\n            h_error(p, "missing-doctype");\n'
     '        p->status->quirks = OS64_HTML_QUIRKS;'),
    ('srcdoc-missing-doctype-error', TREE,
     '        if (!p->opt.srcdoc) {\n            h_error(p, "missing-doctype");\n'
     '            p->status->quirks = OS64_HTML_QUIRKS;\n        }',
     '        h_error(p, "missing-doctype");\n        if (!p->opt.srcdoc)\n'
     '            p->status->quirks = OS64_HTML_QUIRKS;'),
    ('arrival-drops-srcdoc', CORE,
     "    HNode *document = d_node_new(d, OS64_HTML_DOCUMENT, &why);\n    os64_html_parser_t *p = document ?",
     "    asked.srcdoc = false;\n"
     "    HNode *document = d_node_new(d, OS64_HTML_DOCUMENT, &why);\n    os64_html_parser_t *p = document ?"),
]
ARGUMENTS = ["--iframe-count", "--arrival"]
# What a caught mutant's log shows. A timeout, the file-size signal or an
# arbitrary crash is no evidence that a check recognized the defect.
MARKS = ["FAIL", "ERROR: AddressSanitizer", "runtime error:", "libhtml: "]


def child_limits():
    resource.setrlimit(resource.RLIMIT_FSIZE, (LIMIT, LIMIT))
    resource.setrlimit(resource.RLIMIT_CORE, (0, 0))


def tool_limits():
    resource.setrlimit(resource.RLIMIT_CORE, (0, 0))


# A driver runs under LIMIT, which bounds what a mutant can write. The
# compiler and the linker do not: their files are the source's size, not
# the mutant's, and the DOM host's assembly under -g and the sanitizers
# alone is past 8 MiB.
def run(command, log, limited=True):
    env = dict(os.environ)
    env["ASAN_OPTIONS"] = "detect_leaks=1"
    with log.open("wb") as stream:
        try:
            result = subprocess.run(command, cwd=ROOT, stdout=stream, stderr=subprocess.STDOUT,
                                    env=env, timeout=CASE_SECONDS,
                                    preexec_fn=child_limits if limited else tool_limits)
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
    status, excerpt = run(command, log, limited=False)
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
    with tempfile.TemporaryDirectory(prefix="html-iframe-mutants-") as work:
        work = Path(work)
        sources = HTML + ["tools/test_html_dom_host.c"]
        objects = {}
        for index, source in enumerate(sources):
            obj = work / (str(index) + ".o")
            built, excerpt = compile_source(ROOT / source, obj, source, work / "compile.log")
            if not built:
                # Every mutant needs this object, so none can have a verdict:
                # the last lines of the compiler's log excerpt say why, and the status
                # is not 1.
                tail = "\n".join(excerpt.splitlines()[-20:])
                print("BASE BUILD FAILED, no mutant run: " + source + "\n" + tail, file=sys.stderr, flush=True)
                return 2
            objects[source] = obj

        def link(executable, changed=None):
            paths = [changed[1] if changed and path == changed[0] else objects[path] for path in sources]
            status, excerpt = run(["cc"] + FLAGS + list(map(str, paths)) + ["-o", str(executable)], work / "link.log",
                                  limited=False)
            return status == 0, excerpt

        driver = work / "baseline"
        linked, excerpt = link(driver)
        for argument in ARGUMENTS:
            status, excerpt = run([str(driver), argument], work / "baseline.log") if linked else (1, excerpt)
            if status != 0:
                print("baseline failed (" + argument + ")\n" + excerpt[:4096], file=sys.stderr)
                return 2
        print("iframe and arrival baseline: PASS", flush=True)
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
                verdict = "MISSED"
                for argument in ARGUMENTS:
                    status, excerpt = run([str(driver), argument], log)
                    if status not in (0, None) and any(mark in excerpt for mark in MARKS):
                        verdict = "caught"
                        break
                    if status != 0:
                        break
                (caught if verdict == "caught" else missed).append(name)
            if args.logs:
                shutil.copyfile(log, args.logs / (name + ".log"))
            print(f"{name}: {verdict}", flush=True)
        print(f"\niframe mutants: {len(caught)} caught, {len(missed)} missed, {len(unbuilt)} did not build",
              flush=True)
    return 0 if len(caught) == len(selected) else 1


if __name__ == "__main__":
    raise SystemExit(main())
