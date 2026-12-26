#!/usr/bin/env python3
"""The ownership rules' negative proofs (IFRAME.md F.2a and F.7.17), using
isolated source files and bounded child logs.

Each mutant breaks one rule in a copy of one source file, outside the tree,
and runs its suite's driver built against it: `--ownership` cases unless the
mutant names the driver's argument itself. `--ownership` runs the pin rule's
cases and its model (test_html_pins_model.inc); a mutant naming `--random`
is held by the walk's oracle, one naming `--arrival` by the arrivals, and
one naming `--pins-model` by the pins model alone, no hand case beside it. A mutant is caught when the driver fails
with a check's FAIL, a sanitizer's report or libhtml's fatal; MISSED when it
passes or dies of anything else; "did not build" when its copy does not
compile. The drivers are those of these suites, built here with
`-DHTML_RECLAIM_TEST` at -O1 under the sanitizers, and
tools/mutants_parallel.py runs the suites unmutated first:
    bash tools/test_html_dom_host.sh --ownership
    bash tools/test_html_dom_host.sh --random
    bash tools/test_html_dom_host.sh --pins-model 1 8 2000
    bash tools/test_libpage_host.sh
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
INCLUDES = ["userland/libhtml/include", "userland/libpage/include", "userland/libos64/include",
            "abi/include", "tools", "userland/libpage/upstream/ryu"]
HTML = ["userland/libhtml/" + name + ".c" for name in
        ["core", "encoding", "tokenizer", "tree", "dom", "fragment", "serialize", "shadow", "range"]]
PAGE = ["userland/libpage/" + name + ".c" for name in
        ["core", "state", "resolve", "value", "number", "range", "submit", "encode", "refresh", "activate"]]
PAGE += ["userland/libpage/upstream/ryu/ryu/d2s.c", "userland/apps/wend/render.c"]
PAGE += ["userland/libos64/" + name + ".c" for name in ["str", "bidi", "url", "fmt"]]
mutants = [
    ('creation-realm-overwritten', "html", "userland/libhtml/dom.c",
     "h_meta(n)->document = document_at(node, n, document);",
     "h_meta(n)->document = document_at(node, n, document); h_meta(n)->creation_realm = to->creation_realm;"),
    ('logical-document-not-moved', "html", "userland/libhtml/dom.c",
     "h_meta(n)->document = document_at(node, n, document);", "(void)document;"),
    ('physical-node-owner-lost', "html", "userland/libhtml/dom.c",
     "d = h_meta(n)->allocation_owner;", "d = d_node_document_owner(n);"),
    ('range-registry-not-moved', "html", "userland/libhtml/dom.c",
     "if (from != to) d_ranges_adopted(from, to);", "if (false) d_ranges_adopted(from, to);"),
    ('template-document-not-moved', "html", "userland/libhtml/dom.c",
     "return parent->template_contents == n ? template_document(owner) : owner;",
     "return parent->template_contents == n ? owner : owner;"),
    # The pin rule (core.c, Pins and retirement; dom.c, os64_html_adopt and d_collect).
    ('wide-pins-ignored', "html", "userland/libhtml/core.c",
     "uint64_t below = m == from || m->left_at > stamp ? stamp : m->left_at;",
     "uint64_t below = m == from ? stamp : 0;"),
    ('own-pins-narrow', "html", "userland/libhtml/core.c",
     "uint64_t below = m == from || m->left_at > stamp ? stamp : m->left_at;",
     "uint64_t below = m->left_at > stamp ? stamp : m->left_at;"),
    ('every-pin-wide', "html", "userland/libhtml/core.c",
     "uint64_t below = m == from || m->left_at > stamp ? stamp : m->left_at;",
     "uint64_t below = stamp;"),
    ('left-at-at-the-epoch', "html", "userland/libhtml/core.c",
     "        from->left_at = now + 1;", "        from->left_at = now;"),
    ('adopt-departure-not-recorded', "html", "userland/libhtml/dom.c",
     "may_be_borrowed(from, node)) d_left(from);", "may_be_borrowed(from, node)) (void)0;"),
    # What may_be_borrowed asks of a node leaving its member.
    ('departure-for-every-node', "html", "userland/libhtml/dom.c",
     "    return node->parent || host(node) ||", "    return true || node->parent || host(node) ||"),
    ('departure-for-every-node-by-the-model', "html", "userland/libhtml/dom.c",
     "    return node->parent || host(node) ||", "    return true || node->parent || host(node) ||",
     "--pins-model 1 8 2000"),
    ('departure-not-for-a-fragment-host', "html", "userland/libhtml/dom.c",
     "    return node->parent || host(node) ||", "    return node->parent ||"),
    ('departure-not-for-a-landmark', "html", "userland/libhtml/dom.c",
     "node == from->pub.html || node == from->pub.head ||\n           node == from->pub.body || ",
     "(from && false) || "),
    ('departure-not-for-children', "html", "userland/libhtml/dom.c",
     "node->first_child || node->shadow_root", "node->shadow_root"),
    ('departure-not-for-a-shadow-host', "html", "userland/libhtml/dom.c",
     "node->first_child || node->shadow_root ||\n", "node->first_child ||\n"),
    ('departure-not-for-template-contents', "html", "userland/libhtml/dom.c",
     "(node->template_contents && node->template_contents->first_child) ||", ""),
    ('departure-for-an-empty-template', "html", "userland/libhtml/dom.c",
     "(node->template_contents && node->template_contents->first_child)", "node->template_contents"),
    ('departure-for-an-empty-template-by-the-model', "html", "userland/libhtml/dom.c",
     "(node->template_contents && node->template_contents->first_child)", "node->template_contents",
     "--pins-model 1 40 3000"),
    ('departure-not-for-a-linked-node', "html", "userland/libhtml/dom.c",
     "first_child) ||\n           (h_meta(node)->flags & H_NODE_LINKED);", "first_child);"),
    ('parser-growth-by-the-parser', "html", "userland/libhtml/tree.c",
     "    if (h_text_put(p, owner, n, c))", "    if (h_text_put(p, p->d, n, c))"),
    ('retired-by-the-ledger', "html", "userland/libhtml/core.c",
     "    b->retired_by = d;", "    b->retired_by = b->owner;"),
    ('reclaim-by-the-ledger', "html", "userland/libhtml/core.c",
     "if (!d_retirement_held(b->retired_by, b->stamp))", "if (!d_retirement_held(b->owner, b->stamp))"),
    ('unit-by-the-first-member', "html", "userland/libhtml/dom.c",
     "            if (d_retirement_held(d_node_document_owner(n), m->stamp))",
     "            if (d_retirement_held(d, m->stamp))"),
    ('units-freed-as-judged', "html", "userland/libhtml/dom.c",
     "                m->pending_next = doomed;\n                doomed = n;",
     "                subtree_free(d, n);", "--arrival"),
    ('document-unit-freed-while-named', "html", "userland/libhtml/dom.c",
     "            if (names_waiting(d, n)) {",
     "            if (false && names_waiting(d, n)) {", "--pins-model 1 8 2000"),
    ('document-unit-freed-before-its-namer', "html", "userland/libhtml/dom.c",
     "            if (n->kind == DOCUMENT) {\n                m->pending_next = documents;",
     "            if (n->kind == DOCUMENT && names_waiting(d, n)) {\n                m->pending_next = documents;",
     "--pins-model 1 8 2000"),
    ('state-stays-in-source', "page", "userland/libpage/state.c",
     "os64_page_state_t *owner = os64_html_owns_node(to->doc, r->node) ? to : from;",
     "os64_page_state_t *owner = from;"),
    ('source-snapshot-freed-early', "page", "userland/libpage/state.c",
     "if (block->data.shared && g && group_borrowed(g))",
     "if (false && block->data.shared && g && group_borrowed(g))"),
    ('aggregate-state-cap-ignored', "page", "userland/libpage/state.c",
     "(state->group && total > state->group->limit - state->group->bytes)",
     "(false && state->group && total > state->group->limit - state->group->bytes)"),
    # A later member's join (os64_html_group_add's translation).
    ('join-retired-at-seen', "html", "userland/libhtml/core.c",
     "for (HBlock *b = d->retired; b; b = b->next) b->stamp = retired;",
     "for (HBlock *b = d->retired; b; b = b->next) b->stamp = seen;"),
    ('join-node-stamps-at-seen', "html", "userland/libhtml/core.c",
     "            h_meta(n)->stamp = retired;", "            h_meta(n)->stamp = seen;"),
    ('join-pins-kept-raw', "html", "userland/libhtml/core.c",
     "            if (d->pins[i]) d->pins[i] = seen;", "            if (false) d->pins[i] = seen;"),
    ('join-pins-at-group-epoch', "html", "userland/libhtml/core.c",
     "            if (d->pins[i]) d->pins[i] = seen;", "            if (d->pins[i]) d->pins[i] = group->epoch;"),
    ('join-epoch-one-step', "html", "userland/libhtml/core.c",
     "        group->epoch = retired;", "        group->epoch = seen;"),
    ('join-pending-units-not-moved', "html", "userland/libhtml/core.c",
     "        group->first->pending_units += d->pending_units;", ""),
    # The pin rules the translation stands on.
    ('delayed-stamp', "html", "userland/libhtml/dom.c",
     "m->stamp = d_epoch(d) + 1;", "m->stamp = d_epoch(d);", "--random"),
    ('pin-equality', "html", "userland/libhtml/core.c",
     "if (m->pins[i] && m->pins[i] < below) return true;",
     "if (m->pins[i] && m->pins[i] <= below) return true;", "--random"),
    ('pin-protection', "html", "userland/libhtml/dom.c",
     "            if (d_retirement_held(d_node_document_owner(n), m->stamp))\n                queue(d, n, true);",
     "            if (false && d_retirement_held(d_node_document_owner(n), m->stamp))\n                queue(d, n, true);"),
]
DEFAULT_ARGUMENT = "--ownership"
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
# the mutant's, and the DOM suite's assembly under -g and the sanitizers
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
    with tempfile.TemporaryDirectory(prefix="iframe-ownership-mutants-") as work:
        work = Path(work)
        suites = {"html": HTML + ["tools/test_html_dom_host.c"],
                  "page": HTML + PAGE + ["tools/test_libpage_host.c"]}
        needed = dict.fromkeys(source for m in selected for source in suites[m[1]])
        objects = {}
        for index, source in enumerate(needed):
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

        def link(suite, executable, changed=None):
            paths = [changed[1] if changed and path == changed[0] else objects[path] for path in suites[suite]]
            status, excerpt = run(["cc"] + FLAGS + list(map(str, paths)) + ["-o", str(executable)], work / "link.log",
                                  limited=False)
            return status == 0, excerpt

        baselines = dict.fromkeys((m[1], m[5] if len(m) > 5 else DEFAULT_ARGUMENT) for m in selected)
        for suite, argument in baselines:
            driver = work / (suite + "-baseline")
            linked, excerpt = link(suite, driver)
            status, excerpt = run([str(driver), *argument.split()], work / (suite + argument.replace(" ", "_") + ".log")) if linked else (1, excerpt)
            if status != 0:
                print(suite + " " + argument + " baseline failed\n" + excerpt[:4096], file=sys.stderr)
                return 2
            print(suite + " " + argument + " baseline: PASS", flush=True)
        caught, missed, unbuilt = [], [], []
        for mutant in selected:
            name, suite, filename, old, new = mutant[:5]
            argument = mutant[5] if len(mutant) > 5 else DEFAULT_ARGUMENT
            source = (ROOT / filename).read_text()
            if source.count(old) != 1:
                print(f"{name}: the text to break is not found once in {filename}", file=sys.stderr)
                return 2
            modified = work / (name + ".c")
            modified.write_text(source.replace(old, new))
            obj, driver, log = work / (name + ".o"), work / name, work / (name + ".log")
            built, excerpt = compile_source(modified, obj, filename, log)
            if built:
                built, excerpt = link(suite, driver, (filename, obj))
            if not built:
                verdict = "did not build"
                unbuilt.append(name)
            else:
                status, excerpt = run([str(driver), *argument.split()], log)
                if status not in (0, None) and any(mark in excerpt for mark in MARKS):
                    verdict = "caught"
                    caught.append(name)
                else:
                    verdict = "MISSED"
                    missed.append(name)
            if args.logs:
                shutil.copyfile(log, args.logs / (name + ".log"))
            print(f"{name}: {verdict}", flush=True)
        print(f"\nOwnership mutants: {len(caught)} caught, {len(missed)} missed, {len(unbuilt)} did not build",
              flush=True)
    return 0 if len(caught) == len(selected) else 1


if __name__ == "__main__":
    raise SystemExit(main())
