#!/usr/bin/env python3
"""A second parser of an arena: the negative proofs of libhtml's document
of its own, written (os64_html_parser_for_document; html.h's A DOCUMENT OF
ITS OWN, WRITTEN), of an arrival and its promote
(os64_html_parser_for_arrival, os64_html_document_promote; html.h's AN
ARRIVAL, AND THE PROMOTE) and of a reopen (os64_html_parser_for_reopen;
html.h's A REOPEN), using isolated source files and bounded logs.

Each mutant breaks one rule in a copy of one libhtml source file, outside
the tree, and runs the made-document cases (test_html_made.inc), the
arrival cases (test_html_arrival.inc) and the reopen cases
(test_html_reopen.inc) built against it, in that order, stopping at the
first that catches it. A mutant is caught when the driver fails with a
check's FAIL, a sanitizer's report or libhtml's fatal; MISSED when every
suite passes or one dies of anything else; "did not build" when its copy
does not compile. The driver is the DOM suite's, built here with
`-DHTML_RECLAIM_TEST` at -O1 under the sanitizers, and
tools/mutants_parallel.py runs the suites unmutated first:
    bash tools/test_html_dom_host.sh --made
    bash tools/test_html_dom_host.sh --arrival
    bash tools/test_html_dom_host.sh --reopen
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
ENCODING = "userland/libhtml/encoding.c"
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
     "    if (p->ended || p->made || p->reopen)", "    if (p->ended || p->reopen)"),
    # The tell's owner: with an element it may link under in another arena,
    # nothing more is parsed: an append or a write is refused before it
    # takes its text, a pump before it parses what waits (a resume's, a
    # finish's), and the end however it is reached; an open template's
    # contents count; `end` is not its verb.
    ('foreign-append-refused', CORE,
     "    if (refuse_foreign(p))\n        return p->status->refusal;\n    p->moved = false;\n"
     "    /* `max_bytes` bounds the text",
     "    p->moved = false;\n    /* `max_bytes` bounds the text"),
    ('foreign-write-refused', CORE,
     "    if (refuse_foreign(p))\n        return p->status->refusal;\n    p->moved = false;\n"
     "    /* The first write of a run",
     "    p->moved = false;\n    /* The first write of a run"),
    ('foreign-pump-refused', CORE,
     "    if (!p->status->refusal && !stopped(p) && waiting && !refuse_foreign(p))",
     "    if (!p->status->refusal && !stopped(p) && waiting)"),
    ('foreign-end-refused', CORE,
     "    if (p->cut || p->ended)\n        refuse_foreign(p);\n", ""),
    ('foreign-template-contents', CORE,
     "            (open->template_contents && !os64_html_owns_node(doc, open->template_contents)))",
     "            false)"),
    ('end-is-not-the-made-parsers', CORE,
     "    if (p->made || (p->reopen && p->d->arrival == p))\n        return OS64_HTML_BAD_ARGUMENT;",
     "    if (p->reopen && p->d->arrival == p)\n        return OS64_HTML_BAD_ARGUMENT;"),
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
    # An arrival: one at a time, and only in an arena that can take one --
    # an HTML arena whose own parse is over, and not a fragment's staging.
    ('arrival-no-arena', CORE,
     "    if (!d || d->pub.is_xml || d->node_document || d->parser || d->arrival) {",
     "    if (d->pub.is_xml || d->node_document || d->parser || d->arrival) {"),
    ('arrival-xml-arena', CORE,
     "    if (!d || d->pub.is_xml || d->node_document || d->parser || d->arrival) {",
     "    if (!d || d->node_document || d->parser || d->arrival) {"),
    ('arrival-staging-arena', CORE,
     "    if (!d || d->pub.is_xml || d->node_document || d->parser || d->arrival) {",
     "    if (!d || d->pub.is_xml || d->parser || d->arrival) {"),
    ('arrival-beside-an-open-parse', CORE,
     "    if (!d || d->pub.is_xml || d->node_document || d->parser || d->arrival) {",
     "    if (!d || d->pub.is_xml || d->node_document || d->arrival) {"),
    ('arrival-a-second', CORE,
     "    if (!d || d->pub.is_xml || d->node_document || d->parser || d->arrival) {",
     "    if (!d || d->pub.is_xml || d->node_document || d->parser) {"),
    # A construction that fails gives back the document node it made.
    ('arrival-failed-keeps-its-document', CORE,
     "        if (document)\n            d_detached(d, document);\n        d_collect(d);",
     "        d_collect(d);"),
    # An abandon before the promote gives back everything: the document it
    # made, and the arena's arrival.
    ('arrival-abandon-keeps-its-document', CORE,
     "    if (!arenas && !p->made && !p->reopen && !(h_meta(p->root)->flags & H_NODE_PENDING))\n"
     "        d_detached(d, p->root);\n",
     ""),
    ('arrival-abandon-stays-the-arrival', CORE,
     "        if (d->arrival == p)\n            d->arrival = NULL;\n", ""),
    # A node made after the promote is the arena's current document's.
    ('arrival-new-node-the-born-documents', CORE,
     "    m->document = d->node_document ? d->node_document : d->pub.document;",
     "    m->document = d->node_document ? d->node_document : &d->root;"),
    # May promote: this arena's arrival or reopen, not fed, not ended, in an
    # arena whose own parser is closed; a reopen's document has no element.
    ('promote-no-arena', DOM,
     "    if (!d || !p || d->arrival != p || d->parser || p->status->input_bytes || p->ended)",
     "    if (!p || d->arrival != p || d->parser || p->status->input_bytes || p->ended)"),
    ('promote-no-parser', DOM,
     "    if (!d || !p || d->arrival != p || d->parser || p->status->input_bytes || p->ended)",
     "    if (!d || d->arrival != p || d->parser || p->status->input_bytes || p->ended)"),
    ('promote-any-parser', DOM,
     "    if (!d || !p || d->arrival != p || d->parser || p->status->input_bytes || p->ended)",
     "    if (!d || !p || d->parser || p->status->input_bytes || p->ended)"),
    ('promote-a-begun-parse', DOM,
     "    if (!d || !p || d->arrival != p || d->parser || p->status->input_bytes || p->ended)",
     "    if (!d || !p || d->arrival != p || d->parser || p->ended)"),
    ('promote-an-ended-parse', DOM,
     "    if (!d || !p || d->arrival != p || d->parser || p->status->input_bytes || p->ended)",
     "    if (!d || !p || d->arrival != p || d->parser || p->status->input_bytes)"),
    ('reopen-promote-beside-an-open-parse', DOM,
     "    if (!d || !p || d->arrival != p || d->parser || p->status->input_bytes || p->ended)",
     "    if (!d || !p || d->arrival != p || p->status->input_bytes || p->ended)"),
    # A reopen is promoted only from a document with no element left.
    ('reopen-promote-keeps-an-element', DOM,
     "    if (p->reopen && child_of_kind((const HNode *)d->pub.document, ELEMENT, NULL, NULL))\n"
     "        return OS64_HTML_BAD_ARGUMENT;\n", ""),
    # The promote: the document an arrival leaves behind keeps its mode, and
    # a reopen writes none on its node and keeps the arena's charsets; what
    # an emptying left binds the reopen's parse; the block goes, the parser
    # stops being a writer and the arrival and becomes the arena's, and the
    # version, every reader and the placement stamp move.
    ('promote-left-behind-mode', DOM,
     "    if (!p->reopen)\n        d->pub.document->quirks = (uint8_t)d->pub.quirks;\n", ""),
    ('reopen-promote-writes-no-mode', DOM,
     "    if (!p->reopen)\n        d->pub.document->quirks = (uint8_t)d->pub.quirks;\n",
     "    d->pub.document->quirks = (uint8_t)d->pub.quirks;\n"),
    ('reopen-promote-keeps-the-charsets', DOM,
     "    if (!p->reopen) {\n        d->pub.charset = block->charset;",
     "    {\n        d->pub.charset = block->charset;"),
    ('promote-keeps-the-block', DOM,
     "    h_free(d, block);\n", "    (void)block;\n"),
    ('promote-stays-a-writer', DOM,
     "    d->writers--;\n    d->arrival = NULL;", "    d->arrival = NULL;"),
    ('promote-stays-the-arrival', DOM,
     "    d->arrival = NULL;\n    d->parser = p;", "    d->parser = p;"),
    ('promote-moves-no-version', DOM,
     "    d->parser = p;\n    d_version_advance(d);\n    log_lost(d);", "    d->parser = p;\n    log_lost(d);"),
    ('promote-readers-read-on', DOM,
     "    d_version_advance(d);\n    log_lost(d);\n    d->iframe_placed++;",
     "    d_version_advance(d);\n    d->iframe_placed++;"),
    ('promote-moves-no-stamp', DOM,
     "    log_lost(d);\n    d->iframe_placed++;\n    return OS64_HTML_OK;", "    log_lost(d);\n    return OS64_HTML_OK;"),
    # A reopen: one at a time, and only in an HTML arena that is no
    # fragment's staging; the arena's arrival until its promote, born
    # started, with the scripting it was asked for.
    ('reopen-a-second', CORE,
     "    if (!d || d->pub.is_xml || d->node_document || d->arrival) {",
     "    if (!d || d->pub.is_xml || d->node_document) {"),
    ('reopen-xml-arena', CORE,
     "    if (!d || d->pub.is_xml || d->node_document || d->arrival) {",
     "    if (!d || d->node_document || d->arrival) {"),
    ('reopen-staging-arena', CORE,
     "    if (!d || d->pub.is_xml || d->node_document || d->arrival) {",
     "    if (!d || d->pub.is_xml || d->arrival) {"),
    ('reopen-born-started', CORE,
     "    p->started = true;\n    p->opt.scripting = asked.scripting;",
     "    p->opt.scripting = asked.scripting;"),
    ('reopen-takes-the-scripting', CORE,
     "    p->started = true;\n    p->opt.scripting = asked.scripting;",
     "    p->started = true;"),
    ('reopen-is-the-arenas-arrival', CORE,
     "    p->opt.srcdoc = d->srcdoc;\n"
     "    d->arrival = p;\n    if (status)\n        *status = OS64_HTML_OK;\n    return p;\n}\nconst",
     "    p->opt.srcdoc = d->srcdoc;\n"
     "    if (status)\n        *status = OS64_HTML_OK;\n    return p;\n}\nconst"),
    # A document stays the srcdoc document it was parsed as, or is none.
    ('reopen-srcdoc-is-the-documents', CORE, "    p->opt.srcdoc = d->srcdoc;\n", ""),
    ('reopen-srcdoc-is-the-askers', CORE, "    p->opt.srcdoc = d->srcdoc;\n", "    p->opt.srcdoc = asked.srcdoc;\n"),
    ('page-parser-notes-srcdoc', CORE, "    d->srcdoc = opt.srcdoc;\n", ""),
    ('promote-notes-srcdoc', DOM, "        d->srcdoc = p->opt.srcdoc;\n", ""),
    ('reopen-promote-forgets-srcdoc', DOM,
     "        d->srcdoc = p->opt.srcdoc;\n    }\n", "    }\n    d->srcdoc = !p->reopen && p->opt.srcdoc;\n"),
    # Its input: text appended once it is the arena's parser and never while
    # a script it stopped at runs, never fed; an end only after the promote;
    # a late meta inert; an element adopted away refuses the end too.
    ('reopen-append-while-running', CORE,
     "    if (p->reopen && (p->d->arrival == p || p->running))",
     "    if (p->reopen && p->d->arrival == p)"),
    ('reopen-append-before-the-promote', CORE,
     "    if (p->reopen && (p->d->arrival == p || p->running))",
     "    if (p->reopen && p->running)"),
    ('reopen-append-refused', CORE,
     "    if ((!p->made && !p->reopen) || p->ended || (!utf8 && len))",
     "    if (!p->made || p->ended || (!utf8 && len))"),
    ('reopen-feed-refused', CORE,
     "    if (p->ended || p->made || p->reopen)", "    if (p->ended || p->made)"),
    ('reopen-end-before-the-promote', CORE,
     "    if (p->made || (p->reopen && p->d->arrival == p))\n        return OS64_HTML_BAD_ARGUMENT;",
     "    if (p->made)\n        return OS64_HTML_BAD_ARGUMENT;"),
    ('reopen-finish-before-the-promote-parses', CORE,
     "    if (p->reopen && p->d->arrival == p)\n        return release(p);\n", ""),
    ('reopen-late-meta-inert', ENCODING,
     "    if (p->fragment_context || p->made || p->reopen)", "    if (p->fragment_context || p->made)"),
    ('reopen-foreign-refused', CORE,
     "    if (!p->status->refusal && (p->made || p->reopen) && foreign(p))",
     "    if (!p->status->refusal && p->made && foreign(p))"),
    # The release never detaches the live document, and one before the
    # promote seats its html in a document left with none.
    ('reopen-release-keeps-the-root', CORE,
     "    if (!arenas && !p->made && !p->reopen && !(h_meta(p->root)->flags & H_NODE_PENDING))",
     "    if (!arenas && !p->made && !(h_meta(p->root)->flags & H_NODE_PENDING))"),
    ('reopen-release-seats-its-html', CORE,
     "    else if (p->reopen && d->pub.html == p->html)\n        d_seat_html(d, p->root, p->html);", ""),
    # While reopening the verbs let the document's element go, and the
    # landmarks name the reopen's html.
    ('reopen-emptying-remove', DOM,
     "node->kind == ELEMENT && !reopening(d))\n        return OS64_HTML_ROOT_REQUIRED;\n    bool touched",
     "node->kind == ELEMENT)\n        return OS64_HTML_ROOT_REQUIRED;\n    bool touched"),
    ('reopen-emptying-replace', DOM,
     "        if (replacing && child->kind == ELEMENT && !element && !reopening(d))",
     "        if (replacing && child->kind == ELEMENT && !element)"),
    ('reopen-emptying-move-out', DOM,
     "        parent != source->pub.document && !reopening(source))",
     "        parent != source->pub.document)"),
    ('reopen-emptying-adopt', DOM,
     "node->kind == ELEMENT && !reopening(from))", "node->kind == ELEMENT)"),
    ('reopen-landmarks-name-its-html', DOM,
     "    else if (reopening(d))\n        d->pub.html = d->arrival->html;\n", ""),
]
ARGUMENTS = ["--made", "--arrival", "--reopen"]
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
    with tempfile.TemporaryDirectory(prefix="html-made-mutants-") as work:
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
        print("made, arrival and reopen baseline: PASS", flush=True)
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
        print(f"\nSecond-parser mutants: {len(caught)} caught, {len(missed)} missed, {len(unbuilt)} did not build",
              flush=True)
    return 0 if len(caught) == len(selected) else 1


if __name__ == "__main__":
    raise SystemExit(main())
