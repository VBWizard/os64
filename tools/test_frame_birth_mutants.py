#!/usr/bin/env python3
"""One deliberate break at a time to the born blank's load (IFRAME.md § The
born blank's load) and to the body's onload (§ The body's onload):
libhtml's debt and libdom's doors against the frames door host
(tools/test_dom_frames_door.c, `--frames-door`), the reopen's erase against
its own (`--frame-write`), and yonder's stops, births and door against the
scripted-page host's born cases (YONDER_FRAMES_ONLY=born, run with frames
off and on). A mutant is CAUGHT
when its cases fail, and MISSED when they pass, which means a test is
missing and gets written. A build failure is neither. Row H's mutants (an
end held inside the window's load) are test_frame_written_mutants.py's.

The shape is test_frame_written_mutants.py's: each mutant is applied to the
worktree's copy of its file, its cases are run, and the file is put back
from the bytes read before the change, checked byte for byte, whatever
happens. Run it from a clean tree, through tools/mutants_parallel.py; the
per-mutant logs are in --logs.
"""
import argparse
import pathlib
import re
import subprocess
import sys

parser = argparse.ArgumentParser()
parser.add_argument('--logs', type=pathlib.Path, default=pathlib.Path('/tmp/frame-birth-mutants'))
parser.add_argument('--only', help='run the mutants whose name contains this')
args = parser.parse_args()
root = pathlib.Path(__file__).resolve().parent.parent
args.logs.mkdir(parents=True, exist_ok=True)

HTML = 'userland/libhtml/core.c'
HTML_DOM = 'userland/libhtml/dom.c'
BIRTH = 'userland/libdom/birth_load.inc'
CONTEXT = 'userland/libdom/browsing_context.inc'
NODE = 'userland/libdom/node.c'
CONTENT = 'userland/libdom/content.c'
WINDOW = 'userland/libdom/window.c'
EVENT = 'userland/libdom/event.c'
SCRIPTS = 'userland/apps/yonder/scripts.c'
YONDER = 'userland/apps/yonder/yonder.c'
DOOR = 'bash tools/test_dom_host.sh --frames-door'
DOM_WRITE = 'bash tools/test_dom_host.sh --frame-write'
BORN = 'YONDER_FRAMES_ONLY=born bash tools/test_yonder_scripts_host.sh'
# A frame's loads and its parent's (the `scripts` group holds them; the
# `events` group alone fails a departure-record case at the base, which
# would read every mutant as caught).
LOADS = 'YONDER_FRAMES=on YONDER_FRAMES_ONLY=scripts bash tools/test_yonder_scripts_host.sh'

# (name, file, old, new, harness). Each breaks one rule; none supplies a
# replacement expectation.
mutants = [
    # libhtml: which iframes are owed, and when the debt ends.
    ('fragment-owes-no-load', HTML,
     "            if (*at == '#')\n                return false;", "            if (*at == 1)\n                return false;",
     DOOR),
    ('query-is-still-born-blank', HTML,
     "    return length > n && value[n] != '?' && value[n] != '#';",
     "    return length > n && value[n] != '#';", DOOR),
    ('unlink-ends-the-debt', HTML,
     '    if (iframe_placement(d_node_document_owner(n), d_node_document_owner(n), n))\n        iframe_births_end(n);\n',
     '    if (iframe_placement(d_node_document_owner(n), d_node_document_owner(n), n) && false)\n'
     '        iframe_births_end(n);\n', DOOR),
    # libhtml: the debt is the bit alone, and the born fact is settled at
    # the turn and ended by a navigating attribute after it, not before.
    ('owed-is-the-bit-alone', HTML,
     '    return node && d_iframe(node) && (*h_word(node) & H_IFRAME_BIRTH);\n}',
     '    return node && d_iframe(node) && (*h_word(node) & H_IFRAME_BIRTH) && iframe_born_blank(node);\n}', DOOR),
    ('a-fragment-keeps-the-born-document', HTML,
     '                *h_word(at) |= H_IFRAME_BORN | (iframe_born_blank(at) ? H_IFRAME_BIRTH : 0);',
     '                *h_word(at) |= iframe_born_blank(at) ? H_IFRAME_BIRTH | H_IFRAME_BORN : 0;', BORN),
    ('turn-settles-the-born-fact', HTML,
     '    if ((word & H_IFRAME_BORN) && iframe_addresses(iframe))\n        word &= ~H_IFRAME_BORN;\n', '', BORN),
    ('mark-after-the-turn-ends-born', HTML_DOM,
     '    if (!(*h_word(e) & H_IFRAME_BIRTH))\n        *h_word(e) &= ~H_IFRAME_BORN;\n', '', BORN),
    ('mark-before-the-turn-leaves-born', HTML_DOM,
     '    if (!(*h_word(e) & H_IFRAME_BIRTH))\n        *h_word(e) &= ~H_IFRAME_BORN;\n',
     '    *h_word(e) &= ~H_IFRAME_BORN;\n', DOOR),
    # libdom: the debt taken before the dispatch, read again at the turn,
    # every debt taken by a door that stops early, the walk gated by the
    # stamp, and the bound.
    ('debt-taken-before-the-dispatch', BIRTH,
     '    if (!os64_html_iframe_birth_take(iframe)) return 0;\n    os64_dom_t *owner',
     '    if (!os64_html_iframe_born(iframe)) return 0;\n    os64_dom_t *owner', DOOR),
    ('debt-read-again-at-the-turn', BIRTH,
     '    if (!os64_html_iframe_birth_take(iframe)) return 0;\n    os64_dom_t *owner',
     '    (void)os64_html_iframe_birth_take(iframe);\n    os64_dom_t *owner', DOOR),
    ('a-stopped-verb-takes-the-rest', BIRTH,
     '    birth_rest_take(nodes, i, count);\n', '', DOOR),
    ('a-stopped-walk-takes-the-rest', BIRTH,
     '    birth_rest_take(b.list, i, b.count);\n', '', DOOR),
    ('nested-walk-gated-by-the-stamp', BIRTH,
     '    if (placed == window->births_placed) return 0;\n', '', DOM_WRITE),
    ('the-depth-bound', BIRTH,
     ' || cluster->births_firing >= D_BIRTH_DEPTH_MAX)', ')', DOOR),
    ('unturned-iframe-gets-no-window', CONTEXT,
     ' ||\n        (cluster->connects_turning != 0 && os64_html_iframe_birth_owed(element)))\n        return 0;',
     ')\n        return 0;', DOOR),
    ('connect-list-counted', BIRTH,
     '    if (dom->cluster != NULL) dom->cluster->connects_turning++;\n', '', DOOR),
    ('heard-by-the-onload-attribute', BIRTH,
     '    if (os64_html_attr(iframe, "onload") != NULL) return true;\n', '', BORN),
    ('heard-by-a-load-listener', BIRTH,
     '        if (cluster->members[i]->listen_counts[D_EVENT_LOAD] != 0) return true;\n',
     '        if (cluster->members[i]->listen_counts[D_EVENT_LOAD] != 0 && false) return true;\n', DOOR),
    # libdom: each door.
    ('verbs-collect-the-iframes', NODE,
     '    bool iframes = dom->cluster != NULL && dom->cluster->frame_wanted != NULL;',
     '    bool iframes = false;', DOOR),
    ('innerhtml-fires-its-births', CONTENT,
     'node->template_contents == NULL && d_births_under(dom, node) < 0)',
     'node->template_contents == NULL && false)', DOOR),
    ('sethtmlunsafe-fires-its-births', CONTENT,
     '        case D_HTML_SET: placed = d_tree_change(dom, ctx, D_REPLACE_CHILDREN, parent, fragment, NULL); break;',
     '        case D_HTML_SET: placed = d_replace_content(dom, (os64_html_node_t *)parent, fragment) < 0 ? -1 : 0; break;',
     DOOR),
    ('written-parse-fires-before-each-script', WINDOW,
     '        if (d_births_nested(window) < 0 || d_script_connected(window, &script, 1) < 0) return -1;',
     '        if (d_script_connected(window, &script, 1) < 0) return -1;', BORN),
    ('written-parse-fires-before-its-end', WINDOW,
     '    if (d_births_nested(window) < 0) return -1;\n    return status != OS64_HTML_BAD_ARGUMENT',
     '    return status != OS64_HTML_BAD_ARGUMENT', BORN),
    ('write-fires-its-births', WINDOW,
     '        return d_births_nested(window) < 0 ? JS_EXCEPTION : JS_UNDEFINED;',
     '        return JS_UNDEFINED;', BORN),
    ('parser-door-takes-before-it-fires', BIRTH,
     '        if (!os64_html_iframe_birth_take(iframe) || stopped',
     '        if (!os64_html_iframe_born(iframe) || stopped', DOOR),
    ('birth-load-mutes-an-open', WINDOW,
     '                       window->written_muted || d_birth_hearing(window));',
     '                       window->written_muted);', BORN),
    # yonder: the stops, the stamp, and a birth that owes no load.
    ('root-parser-stop-fires-births', YONDER,
     '            stream_sheets();\n            stream_births();\n', '            stream_sheets();\n', BORN),
    ('births-gated-by-the-stamp', SCRIPTS,
     '           os64_html_iframe_placed(s->doc) != s->births_placed;', '           true;', BORN),
    ('frame-turn-fires-births-first', YONDER,
     '    if (yonder_scripts_births_due(member) && yonder_frame_births_fire(frame->frame_host, out)) {',
     '    if (false) {', BORN),
    ('born-frame-owes-no-load', YONDER,
     '            if (born)\n                frame_count_leave(c, FRAME_LEAVES_LOADED);\n            else\n'
     '                frame_owe(c, FRAME_OWES_ELEMENT_LOAD);\n',
     '            frame_owe(c, FRAME_OWES_ELEMENT_LOAD);\n', BORN),
    ('an-addressed-birth-still-owes-one', YONDER,
     '    bool born = birth && os64_html_iframe_born(c->frame);', '    bool born = birth;', LOADS),
    # Code a frame is asked for at its birth gives it a load unless its
    # iframe's own turn did, which an address set before that turn denies.
    ('the-turns-answer-is-kept', HTML,
     '    *h_word(iframe) = word | (loads ? H_IFRAME_LOADED : 0);',
     '    *h_word(iframe) = word | H_IFRAME_LOADED;', BORN),
    ('a-new-connection-has-no-load-yet', HTML,
     '~(H_IFRAME_ADDRESSED | H_IFRAME_BIRTH | H_IFRAME_BORN | H_IFRAME_LOADED);',
     '~(H_IFRAME_ADDRESSED | H_IFRAME_BIRTH | H_IFRAME_BORN);', DOOR),
    ('browser-asks-the-turns-answer', YONDER,
     '        bool heard = birth && os64_html_iframe_birth_loaded(c->frame);',
     '        bool heard = birth && !os64_html_iframe_addressed(c->frame);', BORN),
    # The browser asks libhtml's fact and never derives it again from the
    # attributes as they stand at its turn; a src of spaces is about:blank.
    ('browser-asks-the-born-fact', YONDER,
     '    bool born = birth && os64_html_iframe_born(c->frame);',
     '    bool born = birth && srcdoc == NULL &&\n'
     '                way_frame_address(resolved ? url : NULL, NULL, NULL, 0) == WAY_FRAME_BLANK;', BORN),
    ('spaces-are-about-blank', YONDER,
     "        if (*value != ' ' && *value != '\\t' && *value != '\\n' && *value != '\\f' && *value != '\\r')\n            return false;",
     '        return false;', BORN),
    ('no-binding-without-an-onload-drops', SCRIPTS,
     '            os64_html_iframe_births_drop(s->doc);\n            return false;\n', '            return false;\n', BORN),
    # The body's onload (IFRAME.md § The body's onload): the door at the
    # load step, before the dispatch, only for the attribute and a
    # document that runs scripts; and the erase forgets the slots' text.
    ('body-onload-door', YONDER,
     '    if (c->frame_host == NULL && frame_runs_own_scripts(c, c->sandbox) && frame_body_hears_load(c))\n        (void)frame_join(c);\n',
     '    if (c->frame_host == NULL && frame_runs_own_scripts(c, c->sandbox) && frame_body_hears_load(c) && false)\n'
     '        (void)frame_join(c);\n', BORN),
    ('body-onload-door-before-the-dispatch', YONDER,
     '    if (c->frame_host == NULL && frame_runs_own_scripts(c, c->sandbox) && frame_body_hears_load(c))\n        (void)frame_join(c);\n'
     '    yonder_frame_t *f = c->frame_host;',
     '    yonder_frame_t *f = c->frame_host;\n'
     '    if (c->frame_host == NULL && frame_runs_own_scripts(c, c->sandbox) && frame_body_hears_load(c))\n        (void)frame_join(c);\n', BORN),
    ('body-onload-door-asks-the-attribute', YONDER,
     '            return os64_html_attr(at, "onload") != NULL;', '            return true;', BORN),
    ('body-onload-door-asks-scripting', YONDER,
     '    if (c->frame_host == NULL && frame_runs_own_scripts(c, c->sandbox) && frame_body_hears_load(c))',
     '    if (c->frame_host == NULL && frame_body_hears_load(c))', BORN),
    ('erase-forgets-the-slots-text', EVENT,
     '        if (slot->handler == D_LISTENER || slot->removed) continue;\n        d_free(dom, slot->seen);\n        slot->seen = NULL;\n',
     '        if (slot->handler == D_LISTENER || slot->removed) continue;\n', DOM_WRITE),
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

print(f'\nframe birth mutants: {len(caught)} caught, {len(missed)} missed, {len(unbuilt)} did not build')
if missed:
    print('missed: ' + ', '.join(missed))
if unbuilt:
    print('did not build: ' + ', '.join(unbuilt))
sys.exit(1 if missed or unbuilt else 0)
