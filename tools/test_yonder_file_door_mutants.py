#!/usr/bin/env python3
"""One deliberate break at a time to who may read a file of this machine:
the rule (libway's way_file_refused), the pool's one reader of files
(local_read.c), each door that asks before it opens one, the record's line
for a refusal and the one for a job that names no asker, against the harnesses that hold them. A mutant is
CAUGHT when its harness fails, and MISSED when it passes, which means a
test is missing and gets written. A build failure is neither.

Each mutant is applied to the worktree's copy of its file, its harness is
run (YONDER_FRAMES_ONLY=filedoor runs the scripted-page host's cases of
these alone), and the file is put back from the bytes read before the
change, checked byte for byte, whatever happens. Run it from a clean tree,
through tools/mutants_parallel.py with --with kernel; the per-mutant logs
are in --logs. A frame's chain is test_frame_policy_mutants.py's.
"""
import argparse
import pathlib
import re
import subprocess
import sys

parser = argparse.ArgumentParser()
parser.add_argument('--logs', type=pathlib.Path, default=pathlib.Path('/tmp/yonder-file-door-mutants'))
parser.add_argument('--only', help='run the mutants whose name contains this')
args = parser.parse_args()
root = pathlib.Path(__file__).resolve().parent.parent
args.logs.mkdir(parents=True, exist_ok=True)

RULE = 'userland/libway/origin.c'
READER = 'userland/apps/yonder/local_read.c'
FONT = 'userland/apps/yonder/webfont.c'
SCRIPT = 'userland/apps/yonder/script_job.c'
SHEET = 'userland/apps/yonder/sheet.c'
YONDER = 'userland/apps/yonder/yonder.c'
SOURCES = 'userland/apps/yonder/image_sources.inc'
PRELOAD = 'userland/apps/yonder/style_preload.inc'
ORIGINS = 'bash tools/test_way_origin_host.sh'
FONTS = 'bash tools/test_webfont_host.sh'
SCRIPT_JOBS = 'bash tools/test_yonder_script_job_host.sh'
CASES = 'YONDER_FRAMES=on YONDER_FRAMES_ONLY=filedoor bash tools/test_yonder_scripts_host.sh'

ASKS = '    return asker == NULL || !asker->opaque || !asker->file;'
NOTE = 'local_refused_note(yonder_scripts_diag(host), &job->hooks, job->url, '

# (name, file, old, new, harness)
mutants = [
    ('every-asker-reads', RULE, ASKS, '    (void)asker;\n    return false;', ORIGINS),
    ('no-asker-reads', RULE, ASKS, '    (void)asker;\n    return true;', ORIGINS),
    ('an-unknown-asker-reads', RULE, ASKS, '    return asker != NULL && (!asker->opaque || !asker->file);', ORIGINS),
    ('any-opaque-asker-reads', RULE, ASKS, '    return asker == NULL || !asker->opaque;', ORIGINS),
    ('the-mark-alone-reads', RULE, ASKS, '    return asker == NULL || !asker->file;', ORIGINS),
    ('every-address-is-a-file', RULE,
     '    if (!os64_url_scheme_of(url, scheme, sizeof(scheme)) || !os64_streq(scheme, "file"))\n        return false;\n    return asker',
     '    (void)url;\n    (void)scheme;\n    return asker', ORIGINS),
    ('the-reader-does-not-ask', READER,
     '    if (way_file_refused(&hooks->metadata.origin, url))\n        return YONDER_LOCAL_REFUSED;\n', '    (void)hooks;\n', CASES),
    ('the-reader-opens-first', READER,
     '    if (way_file_refused(&hooks->metadata.origin, url))\n        return YONDER_LOCAL_REFUSED;\n',
     '    if (way_file_refused(&hooks->metadata.origin, url)) {\n        (void)os64_slurp(url + 7, cap, bytes, len);\n'
     '        os64_free(*bytes);\n        *bytes = NULL;\n        return YONDER_LOCAL_REFUSED;\n    }\n', CASES),
    ('a-refused-font-could-not-be-read', FONT, '        if (local == YONDER_LOCAL_REFUSED)\n', '        if (false)\n', FONTS),
    ('a-refused-script-runs', SCRIPT, '        if (local != YONDER_LOCAL_READ)\n', '        if (local == YONDER_LOCAL_FAILED)\n',
     SCRIPT_JOBS),
    ('a-refused-sheet-is-an-empty-one', SHEET, '        if (local != YONDER_LOCAL_READ) {\n',
     '        if (local == YONDER_LOCAL_FAILED) {\n', CASES),
    ('a-picture-does-not-ask', SOURCES, '    return way_file_refused(&asking,url);', '    (void)url;\n    return false;', CASES),
    ('a-sound-does-not-ask', YONDER, '    if (way_file_refused(&origin, url)) {', '    if (false) {', CASES),
    ('a-link-does-not-ask', YONDER, ' && !way_file_refused(&asker, request->url)) {', ' && (true || !way_file_refused(&asker, request->url))) {', CASES),
    ('no-link-reaches-a-file', YONDER, ' && !way_file_refused(&asker, request->url)) {', ' && (false && !way_file_refused(&asker, request->url))) {', CASES),
    ('a-frames-asker-not-asked', YONDER,
     'ask != NULL && ask->from != NULL && way_file_refused(ask->origin, url))', 'false)', CASES),
    ('a-frame-sent-to-a-file-goes-blank', YONDER,
     '        (verdict == WAY_FRAME_LOCAL_REFUSED && ask != NULL && ask->from != NULL)) {',
     '        (followed && verdict == WAY_FRAME_LOCAL_REFUSED)) {', CASES),
    ('no-window-is-sent-by-a-file', YONDER, '        origin.file = asker.file;\n', '        origin.file = false;\n', CASES),
    ('any-unnamed-window-sends-to-a-file', YONDER, '        origin.file = asker.file;\n', '        origin.file = true;\n', CASES),
    ('a-script-refused-in-silence', YONDER, '        ' + NOTE + '"a script");', '        (void)0;', CASES),
    ('an-import-refused-in-silence', YONDER, '            ' + NOTE + '"a worker\'s imported script");', '            (void)0;',
     CASES),
    ('a-sheet-refused-in-silence', YONDER,
     '        local_refused_note(p == &g.stream.page ? g.stream.diag : p->diag, &job->hooks, job->url, "a style sheet");',
     '        (void)0;', CASES),
    ('a-preload-refused-in-silence', PRELOAD,
     '    local_refused_note(p == &g.stream.page ? g.stream.diag : p->diag, &job->hooks, job->url, "a preloaded style sheet");',
     '    (void)0;', CASES),
    ('a-frames-font-refused-in-silence', YONDER,
     '        local_refused_note(frames_diag(p), &job->hooks, job->url, "a frame\'s font");', '        (void)0;', CASES),
    ('nobody-is-somebody', RULE, "    return o->opaque || o->scheme[0] != '\\0';", '    return o != NULL;', ORIGINS),
    ('an-opaque-origin-is-nobody', RULE, "    return o->opaque || o->scheme[0] != '\\0';",
     "    return o->scheme[0] != '\\0';", ORIGINS),
    ('a-job-of-nobodys-in-silence', YONDER, '    if (what == NULL || way_origin_named(asker))\n',
     '    if (what == NULL || way_origin_named(asker) || url != NULL)\n', CASES),
    ('the-browsers-own-page-noted', YONDER, '    return m->site == WAY_SITE_NONE ? NULL : what;', '    return what;', CASES),
    ('an-unlisted-job-in-silence', YONDER, '        return "a job of no known kind";', '        return NULL;', CASES),
    ('a-picture-names-nobody', YONDER, '    hooks_ask_from(&job->hooks, &from, WAY_DEST_IMAGE);\n', '', CASES),
    ('every-file-noted', YONDER, '    if (!way_file_refused(&hooks->metadata.origin, url))\n        return;\n',
     '    (void)hooks;\n', CASES),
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

print(f'\nfile door mutants: {len(caught)} caught, {len(missed)} missed, {len(unbuilt)} did not build')
if missed:
    print('missed: ' + ', '.join(missed))
if unbuilt:
    print('did not build: ' + ', '.join(unbuilt))
sys.exit(1 if missed or unbuilt else 0)
