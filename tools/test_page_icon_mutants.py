#!/usr/bin/env python3
"""One deliberate break at a time to a page's icon (PAGE_ICON.md): which one is
asked for (icon.c) against the captured ladders (tools/test_icon_host.sh), and
the request, the table, the drawing and a Favorite's copy against the
scripted-page host's icon cases (tools/test_yonder_icon.inc,
YONDER_FRAMES_ONLY=icon). A mutant is CAUGHT when its cases fail, and MISSED
when they pass, which means a test is missing and gets written. A build
failure is neither.

Each mutant is applied to the worktree's copy of its file, its cases are run,
and the file is put back from the bytes read before the change, checked byte
for byte, whatever happens. Run it from a clean tree, through
tools/mutants_parallel.py --with kernel; the per-mutant logs are in --logs.
"""
import argparse
import pathlib
import re
import subprocess
import sys

parser = argparse.ArgumentParser()
parser.add_argument('--logs', type=pathlib.Path, default=pathlib.Path('/tmp/page-icon-mutants'))
parser.add_argument('--only', help='run the mutants whose name contains this')
args = parser.parse_args()
root = pathlib.Path(__file__).resolve().parent.parent
args.logs.mkdir(parents=True, exist_ok=True)

ICON = 'userland/apps/yonder/icon.c'
JOB = 'userland/apps/yonder/icon_job.c'
PAGE = 'userland/apps/yonder/page_icon.inc'
PICTURE = 'userland/apps/yonder/picture.c'
YONDER = 'userland/apps/yonder/yonder.c'
UI = 'userland/apps/yonder/favorites_ui.inc'
RULE = 'bash tools/test_icon_host.sh'
CASES = 'YONDER_FRAMES=on YONDER_FRAMES_ONLY=icon bash tools/test_yonder_scripts_host.sh'

# (name, file, old, new, harness). Each breaks one rule; none supplies a
# replacement expectation.
mutants = [
    # Which one.
    ('icon-first-of-equals', ICON,
     '            (next == NULL || w->links[i].mark >= next->mark))',
     '            (next == NULL || w->links[i].mark > next->mark))', RULE),
    ('icon-huge-is-merely-large', ICON,
     '    if (c >= 128)\n', '    if (c >= 129)\n', RULE),
    ('icon-sixteen-is-merely-small', ICON,
     '    if (c == 16)\n', '    if (c == 15)\n', RULE),
    ('icon-any-is-a-size', ICON,
     '        if (is_word(w, n, "any"))\n            return YONDER_ICON_MARK_FULL;\n', '', RULE),
    ('icon-walk-never-ends-early', ICON,
     '        if (!w->links[i].tried && w->links[i].mark > w->best &&',
     '        if (!w->links[i].tried &&', RULE),
    ('icon-worse-replaces-better', ICON,
     '    if (mark <= w->best)\n        return false;\n', '', RULE),
    # When, and which links.
    ('icon-before-load', YONDER,
     '    p->loaded = true;\n    if (shown)\n        page_icon_begin(p);\n',
     '    p->loaded = true;\n', CASES),
    ('icon-not-without-scripts', YONDER,
     '        p->loaded = true;\n        page_icon_begin(p);\n', '        p->loaded = true;\n', CASES),
    ('icon-of-no-files-page', PAGE,
     '    bool links = http || os64_memcmp(p->way.url, "file:", 5) == 0;', '    bool links = http;', CASES),
    ('icon-goes-out-as-a-picture', PICTURE,
     '        request.icon=j->hooks.metadata.dest==WAY_DEST_ICON;\n', '', CASES),
    ('icon-links-of-the-body', PAGE,
     '        if (n->kind == OS64_HTML_ELEMENT && n->ns == OS64_HTML_NS_HTML && n->tag == OS64_HTML_TAG_HEAD)\n            return n;\n    return NULL;',
     '        if (n->kind == OS64_HTML_ELEMENT && n->ns == OS64_HTML_NS_HTML && n->tag == OS64_HTML_TAG_HEAD)\n            return root;\n    return NULL;', CASES),
    ('icon-media-not-judged', PAGE,
     '                (media == NULL || garb_media_text_matches(media->value, view)))',
     '                (media == NULL || media->value != NULL))', CASES),
    ('icon-empty-href-is-the-page', PAGE,
     " && href != NULL && href->value[0] != '\\0' &&", ' && href != NULL &&', CASES),
    ('icon-no-favicon', PAGE,
     '    if (icon->n == 0 && http) {', '    if (false) {', CASES),
    ('icon-http-on-https', PAGE,
     '        return "http on an https page";', '        (void)from;', CASES),
    ('icon-is-a-pictures-priority', PAGE,
     '    hooks_ask_from(&j->hooks, &from, WAY_DEST_ICON);',
     '    hooks_ask_from(&j->hooks, &from, WAY_DEST_IMAGE);', CASES),
    # The table.
    ('icon-table-not-asked', PAGE,
     '        if (k != NULL && !icon->reload) {', '        if (false) {', CASES),
    ('icon-reload-trusts-the-table', PAGE,
     '        if (k != NULL && !icon->reload) {', '        if (k != NULL) {', CASES),
    ('icon-404-asked-again', PAGE,
     '    if (got != NULL && (got->ok || got->gone))', '    if (got != NULL && got->ok)', CASES),
    ('icon-trouble-remembered', PAGE,
     '    if (got != NULL && (got->ok || got->gone))', '    if (got != NULL)', CASES),
    ('icon-key-without-the-site', PAGE,
     '        os64_snprintf(key, room, "%s %s", origin, address);',
     '        os64_snprintf(key, room, "%s", address);', CASES),
    ('icon-table-drops-the-newest', PAGE,
     '            if (s_icons_known[i].used < k->used)', '            if (s_icons_known[i].used > k->used)', CASES),
    # Links that change, and answers that are late.
    ('icon-request-outlives-its-page', PAGE,
     '    p->icon = NULL;\n    if (icon->id != 0 && g.pool != NULL)', '    p->icon = NULL;\n    if (false)', CASES),
    ('icon-record-counts-every-walk', PAGE,
     '    icon->asked = icon->failed = 0;\n', '', CASES),
    ('icon-change-not-followed', PAGE,
     '    if (!changed || os64_html_document_element(doc) != icon->root)', '    if (true)', CASES),
    ('icon-any-change-is-a-walk', PAGE,
     '    if (n == 0 || same) {', '    if (n == 0) {', CASES),
    ('icon-taken-away-is-gone', PAGE,
     '    if (n == 0 || same) {', '    if (same) {', CASES),
    # What is drawn, and where.
    ('icon-shape-not-kept', JOB,
     '        *fh = (uint32_t)(((uint64_t)h * side + longer / 2) / longer);', '        *fh = side;', CASES),
    ('icon-drawing-not-scaled-up', JOB,
     '    h = (uint32_t)(((uint64_t)p->height * side + longer / 2) / longer);', '    h = p->height;', CASES),
    ('icon-of-another-site-kept', PAGE,
     "    } else if (state == NOTHING || site[0] == '\\0' || !os64_streq(site, s_icon_face.site)) {",
     '    } else if (state == NOTHING) {', CASES),
    ('icon-blinks-between-pages', PAGE,
     "    } else if (state == NOTHING || site[0] == '\\0' || !os64_streq(site, s_icon_face.site)) {",
     '    } else {', CASES),
    # A Favorite's.
    ('icon-any-size-on-the-windows-thread', JOB,
     '                image.width <= ICON_SIDE_MAX && image.height <= ICON_SIDE_MAX &&\n', '', CASES),
    ('icon-of-the-page-on-a-links-favorite', UI,
     'os64_streq(url, g.page.way.url) ? page_icon_text(&g.page) : NULL;', 'page_icon_text(&g.page);', CASES),
]

caught, missed, unbuilt = [], [], []
for name, rel, old, new, harness in mutants:
    if args.only and args.only not in name:
        continue
    path = root / rel
    original = path.read_bytes()
    text = original.decode()
    if text.count(old) != 1:
        print(f'{name}: the text to break is not found once in {rel}', file=sys.stderr)
        unbuilt.append(name)
        continue
    log = args.logs / f'{name}.log'
    try:
        path.write_text(text.replace(old, new))
        with log.open('w') as out:
            try:
                result = subprocess.run(['bash', '-c', harness], cwd=root, stdout=out, stderr=out, timeout=2400)
                code = result.returncode
            except subprocess.TimeoutExpired:
                code = 'timeout'
    finally:
        path.write_bytes(original)
        if path.read_bytes() != original:
            print(f'{name}: {rel} WAS NOT RESTORED', file=sys.stderr)
            sys.exit(2)
    body = log.read_text(errors='replace')
    # A compiler's error, not a sanitizer's "runtime error:", which is a catch.
    built = re.search(r'\.(c|h|inc):\d+:\d+: error:', body) is None and 'undefined reference' not in body
    if not built:
        unbuilt.append(name)
        verdict = 'did not build'
    elif code != 0:
        caught.append(name)
        verdict = 'caught'
    else:
        missed.append(name)
        verdict = 'MISSED'
    print(f'{name}: {verdict}', flush=True)

print(f'\npage icon mutants: {len(caught)} caught, {len(missed)} missed, {len(unbuilt)} did not build')
if missed:
    print('missed: ' + ', '.join(missed))
if unbuilt:
    print('did not build: ' + ', '.join(unbuilt))
sys.exit(1 if missed or unbuilt else 0)
