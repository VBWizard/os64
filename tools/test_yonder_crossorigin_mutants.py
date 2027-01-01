#!/usr/bin/env python3
"""One deliberate break at a time to what an element's `crossorigin` does
(ORIGIN.md § 11): a classic script's CORS request and what its page is told
of its errors, the page's origin a Chrome agent names to its own host, and
what a sound's, a video's and a poster's requests say and may be kept as,
against the harnesses that hold each rule. A mutant is CAUGHT when its
harness fails, and MISSED when it passes, which means a test is missing and
gets written. A build failure is neither.

The shape is test_yonder_referrer_mutants.py's: each mutant is applied to
the worktree's copy of its file, its harness is run, and the file is put
back from the bytes read before the change, checked byte for byte, whatever
happens. Run it from a clean tree, through tools/mutants_parallel.py with
--with kernel; the per-mutant logs are in --logs.
"""
import argparse
import pathlib
import re
import subprocess
import sys

parser = argparse.ArgumentParser()
parser.add_argument('--logs', type=pathlib.Path, default=pathlib.Path('/tmp/yonder-crossorigin-mutants'))
parser.add_argument('--only', help='run the mutants whose name contains this')
args = parser.parse_args()
root = pathlib.Path(__file__).resolve().parent.parent
args.logs.mkdir(parents=True, exist_ok=True)

ORIGIN = 'userland/libway/origin.c'
REPORT = 'userland/libdom/report.c'
YONDER = 'userland/apps/yonder/yonder.c'
SCRIPTS = 'userland/apps/yonder/scripts.c'
JOB = 'userland/apps/yonder/script_job.c'
DECODE = 'userland/apps/yonder/script_decode.c'
SHEET = 'userland/apps/yonder/sheet.c'
PICTURE = 'userland/apps/yonder/picture.c'
MEDIA = 'userland/apps/yonder/media.c'
FETCH = 'userland/apps/yonder/fetch_job.c'
WAY = 'bash tools/test_way_origin_host.sh'
THREADS = 'bash tools/test_yonder_media_threads_host.sh'
FETCHES = 'bash tools/test_yonder_fetch_job_host.sh'
DOM = 'bash tools/test_dom_host.sh --report'
WORKER = 'bash tools/test_yonder_script_job_host.sh'
WINDOW = 'YONDER_LOOP_ONLY=1 bash tools/test_yonder_scripts_host.sh'
ELEMENTS = 'YONDER_FRAMES=on YONDER_FRAMES_ONLY=module-requests bash tools/test_yonder_scripts_host.sh'
SANDBOX = 'YONDER_FRAMES=on YONDER_FRAMES_ONLY=sandbox bash tools/test_yonder_scripts_host.sh'

# (name, file, old, new, harness)
mutants = [
    # 1. The request a script's element asks for.
    ('a-crossorigin-script-is-asked-plainly', YONDER, '    job->cors = said->cors;\n', '', WINDOW),
    ('its-credentials-are-dropped', YONDER, '    job->credentials = said->credentials;\n', '', WINDOW),
    ('its-pages-prohibition-is-dropped', YONDER,
     '    job->credentials = said->credentials;\n    job->prohibits_mixed = request_prohibits_mixed(page_of_host(host));\n',
     '    job->credentials = said->credentials;\n', SANDBOX),
    ('its-options-are-those-of-its-run', SCRIPTS,
     '        char engine_name[32];\n        if (!os64_dom_script_name_as(',
     '        char engine_name[32];\n        if (it->node != NULL)\n            os64_dom_script_options(it->node, &it->options);\n'
     '        if (!os64_dom_script_name_as(', WINDOW),
    ('its-job-asks-without-cors', JOB, '    if (j->cors)\n        return cors_run(', '    if (j->cors && j->import)\n        return cors_run(',
     WORKER),
    ('a-refusal-is-not-explained', JOB, '        os64_strcopy(s->why, sizeof(s->why), got->why);\n', "        s->why[0] = '\\0';\n", WORKER),
    ('nor-is-it-in-the-record', YONDER, "got != NULL && got->why[0] != '\\0') {", "got != NULL && got->why[0] == '\\1') {", WINDOW),
    ('a-refused-answer-is-its-source', JOB, '    if (got->ok && got->status >= 200', '    if (got->status >= 200', WORKER),
    ('a-failed-status-is-its-source', JOB, 'got->status >= 200 && got->status < 300 && !cancelled(ctx) &&',
     '!cancelled(ctx) &&', WORKER),
    ('its-address-is-the-one-asked-for', JOB, '        os64_strcopy(s->url, sizeof(s->url), got->url);\n', '', WORKER),
    ('its-origin-is-not-named', JOB,
     '    fetch->request.names_origin = way_identity_element_origin(j->hooks.identity);\n', '', WORKER),
    # 2. What the page is told of it.
    ('its-answer-is-muted-by-where-it-came-from', DECODE, '    return !job->cors && !way_origin_same',
     '    return !way_origin_same', WORKER),
    ('its-errors-are-muted-by-where-it-came-from', REPORT, 'far && !(options != NULL && options->cors)', 'far', DOM),
    ('any-word-of-an-element-unmutes', REPORT, 'far && !(options != NULL && options->cors)', 'far && options == NULL', DOM),
    # 3. The page's origin to its own host, and a header block's MIME type.
    ('a-sheet-names-no-origin', SHEET,
     '    fetch->request.names_origin = way_identity_element_origin(j->hooks.identity);\n', '', ELEMENTS),
    ('a-picture-names-no-origin', PICTURE,
     '        request.request.names_origin=way_identity_element_origin(j->hooks.identity);\n', '', ELEMENTS),
    ('a-plain-request-names-its-origin-too', ORIGIN, '!(r->names_origin && r->mode == WAY_MODE_CORS)',
     '!r->names_origin', WAY),
    ('content-types-are-not-joined', ORIGIN, "        if (n != 0)\n            types[n++] = ',';\n        os64_memcpy(types + n, h.value",
     '        os64_memcpy(types + n, h.value', WAY),
    ('any-header-is-a-content-type', ORIGIN,
     '        if (!is_nocase(h.name, h.name_len, "Content-Type"))\n            continue;\n', '', WAY),
    # 4. A media element's request: its range, and the cache behind it.
    ('the-first-request-has-no-range', MEDIA,
     '(from > 0 || is_scheme(m->url, "http:") || is_scheme(m->url, "https:"))', 'from > 0', THREADS),
    ('a-data-address-has-a-range', MEDIA,
     '(from > 0 || is_scheme(m->url, "http:") || is_scheme(m->url, "https:"))', 'true', THREADS),
    ('a-seek-may-use-the-cache', MEDIA, 'job->range_whole = from == 0;', 'job->range_whole = true;', THREADS),
    ('a-video-asks-as-a-sound', MEDIA, '    job->video = m->picture;\n', '', THREADS),
    ('the-first-parts-version-is-forgotten', MEDIA, "        if (m->validator[0] == '\\0')\n", '        if (false)\n', THREADS),
    ('a-first-part-is-the-whole', MEDIA, 'bool short_part = m->ranges && m->size >= 0 && end < (uint64_t)m->size;',
     'bool short_part = m->ranges && end > UINT64_MAX - 1;', THREADS),
    ('its-whole-uses-no-cache', FETCH, 'while (!range && !job->range_whole && way_header_next(',
     'while (!range && way_header_next(', FETCHES),
    ('a-part-is-kept-as-the-whole', FETCH, 'first == 0 && total >= 0 && (uint64_t)total == got->body_len', 'got != NULL', FETCHES),
    ('it-is-kept-as-a-part', FETCH, '        e->status = 200;\n', '        e->status = head->status;\n', FETCHES),
    ('it-is-kept-with-its-range', FETCH, '        if (head->status == 206)\n', '        if (false)\n', FETCHES),
    ('a-videos-body-does-not-stream', FETCH, ' || destination == WAY_DEST_VIDEO;', ';', FETCHES),
    # 5. A video's poster.
    ('every-agents-poster-follows-the-word', YONDER,
     'way_identity_poster_cors(g.way.identity)\n', 'true\n', WINDOW),
    ('no-poster-follows-the-word', YONDER,
     'way_identity_poster_cors(g.way.identity)\n', 'false\n', WINDOW),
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

print(f'\ncrossorigin mutants: {len(caught)} caught, {len(missed)} missed, {len(unbuilt)} did not build')
if missed:
    print('missed: ' + ', '.join(missed))
if unbuilt:
    print('did not build: ' + ', '.join(unbuilt))
sys.exit(1 if missed or unbuilt else 0)
