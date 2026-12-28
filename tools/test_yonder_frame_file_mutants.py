#!/usr/bin/env python3
"""One deliberate break at a time to a file that comes to a frame (IFRAME.md
§ A file aimed at a frame and § A file nobody pressed for): libway's
judgement of the head and its reading of a Content-Disposition line, against
its fetch host and its own; yonder's answer to it, the
question or the line in the frame's box, against the scripted-page host's
file cases (YONDER_FRAMES_ONLY=files); and which iframes are the parser's,
against libhtml's DOM host. A mutant is CAUGHT when its cases fail, and
MISSED when they pass, which means a test is missing and gets written. A
build failure is neither. Each verdict names the first case that failed.

Each mutant is applied to the worktree's copy of its file, its cases are
run, and the file is put back from the bytes read before the change, checked
byte for byte, whatever happens. Run it from a clean tree, through
tools/mutants_parallel.py; the per-mutant logs are in --logs.
"""
import argparse
import pathlib
import re
import subprocess
import sys

parser = argparse.ArgumentParser()
parser.add_argument('--logs', type=pathlib.Path, default=pathlib.Path('/tmp/yonder-frame-file-mutants'))
parser.add_argument('--only', help='run the mutants whose name contains this')
args = parser.parse_args()
root = pathlib.Path(__file__).resolve().parent.parent
args.logs.mkdir(parents=True, exist_ok=True)

LOAD = 'userland/libway/load.c'
YONDER = 'userland/apps/yonder/yonder.c'
LINE = 'userland/apps/yonder/frame_line.inc'
OFFER = 'userland/apps/yonder/offer.c'
FOLLOW = 'userland/apps/yonder/followed.inc'
SCRIPTS = 'userland/apps/yonder/scripts.c'
POINTER = 'userland/apps/yonder/pointer_input.inc'
HOVER = 'userland/apps/yonder/hover_input.inc'
HTML_CORE = 'userland/libhtml/core.c'
HTML_TREE = 'userland/libhtml/tree.c'
SESSION = 'userland/libway/session.c'
WAY = 'bash tools/test_way_fetch_host.sh'
WAY_WORDS = 'bash tools/test_way_host.sh'
FILES = 'YONDER_FRAMES=on YONDER_FRAMES_ONLY=files bash tools/test_yonder_scripts_host.sh'
DOM = 'bash tools/test_html_dom_host.sh'

# (name, file, old, new, harness). Each breaks one rule; none supplies a
# replacement expectation. A rule kept in two places of one file is broken by
# a tuple of olds and a tuple of news, applied in order.
mutants = [
    # libway: a file is judged before the framing rule, never from a 204 or
    # 205, and its size is said only when it is the file's own.
    ('way-file-judged-after-the-framing', LOAD,
     '    if (frame != NULL && head != NULL && !file) {',
     '    if (frame != NULL && head != NULL) {', WAY),
    ('way-204-is-a-file', LOAD,
     'head != NULL && head->status != 204 && head->status != 205 &&',
     'head != NULL && head->status != 205 &&', WAY),
    ('way-size-of-a-coded-body', LOAD,
     "if (head->has_length && head->encoding[0] == '\\0' &&",
     'if (head->has_length &&', WAY),
    ('way-size-outlives-its-load', LOAD,
     '    s->offer.length = -1;\n',
     '', WAY),
    # A reply sent as an attachment: how the header's line is read, whose
    # head it is, and what the reply is then called.
    ('disposition-inline-in-small-letters-alone', SESSION,
     '(value[i] | 0x20) != shown[i - from]',
     'value[i] != shown[i - from]', WAY_WORDS),
    ('disposition-of-no-token-saves', SESSION,
     '        if (!token_byte(value[i]))\n',
     '        if (false && !token_byte(value[i]))\n', WAY_WORDS),
    ('disposition-of-nothing-saves', SESSION,
     '    if (from == end)\n        return false;\n    bool is_shown',
     '    if (from == end)\n        return true;\n    bool is_shown', WAY_WORDS),
    ('disposition-parameters-read-as-its-type', SESSION,
     "while (end < len && value[end] != ';')",
     'while (end < len)', WAY_WORDS),
    ('disposition-blank-before-kept', SESSION,
     "while (from < end && (value[from] == ' ' || value[from] == '\\t'))",
     "while (from < end && value[from] == '\\t')", WAY_WORDS),
    ('disposition-blank-after-kept', SESSION,
     "while (end > from && (value[end - 1] == ' ' || value[end - 1] == '\\t'))",
     "while (end > from && value[end - 1] == '\\t')", WAY_WORDS),
    ('disposition-nobody-knows-is-shown', SESSION,
     '    return !is_shown;\n',
     "    return !is_shown && end - from == sizeof(\"attachment\") - 1;\n", WAY_WORDS),
    ('way-long-disposition-not-heard', LOAD,
     's->offer.attachment = way_disposition_saves(value, value_len);',
     's->offer.attachment = value_len < sizeof(s->offer.disposition) && way_disposition_saves(value, value_len);',
     WAY),
    ('way-redirects-attachment-kept', LOAD,
     "        s->offer.disposition[0] = '\\0';\n        s->offer.attachment = false;\n",
     "        s->offer.disposition[0] = '\\0';\n", WAY),
    ('way-redirects-file-name-kept', LOAD,
     "        s->offer.disposition[0] = '\\0';\n        s->offer.attachment = false;\n",
     '        s->offer.attachment = false;\n', WAY),
    ('way-final-heads-attachment-forgotten', LOAD,
     '    if (hop->kind != OS64_FETCH_HOP_NONE) {',
     '    if (true) {', WAY),
    ('way-attachment-outlives-its-load', LOAD,
     '    s->offer.file = s->offer.attachment = false;',
     '    s->offer.file = false;', WAY),
    ('way-file-outlives-its-load', LOAD,
     '    s->offer.file = s->offer.attachment = false;',
     '    s->offer.attachment = false;', WAY),
    ('way-attachment-is-shown', LOAD,
     '(sent || !way_body_of_type(',
     '(!way_body_of_type(', WAY),
    ('way-posts-attachment-is-a-file', LOAD,
     'head != NULL && s->offer.attachment && !posted;',
     'head != NULL && s->offer.attachment;', WAY),
    ('way-file-not-said', LOAD,
     '        s->offer.file = true;\n',
     '', WAY),
    ('way-attachment-called-no-page', LOAD,
     'sent ? "sent as an attachment" : "not a page"',
     'sent ? "not a page" : "not a page"', WAY),
    ('way-file-of-no-type-unnamed', LOAD,
     '            type = "a file";',
     '            type = "";', WAY),
    ('frame-file-known-by-its-type', YONDER,
     '} else if (l->verdict.offer.file) {',
     "} else if (l->verdict.offer.type[0] != '\\0') {", FILES),
    ('frame-attachment-not-carried', YONDER,
     '.attachment = offer.attachment};',
     '.attachment = false};', FILES),
    ('frame-attachment-recorded-as-no-page', YONDER,
     'f->attachment ? "sent as an attachment" : "not a page");',
     '"not a page");', FILES),
    ('frame-file-of-no-type-unnamed', YONDER,
     """f->type[0] != '\\0' ? f->type : "no type",""",
     'f->type,', FILES),
    ('line-attachment-not-kept', LINE,
     '    line->attachment = f->attachment;\n',
     '', FILES),
    ('line-of-no-type-unnamed', LINE,
     """line->type[0] != '\\0' ? line->type : "no type",""",
     'line->type,', FILES),
    ('offer-web-page-is-a-file', OFFER,
     '        {"text/html", "Web page"},\n',
     '', FILES),
    ('offer-xhtml-is-a-file', OFFER,
     '        {"application/xhtml+xml", "Web page"},\n',
     '', FILES),
    ('offer-text-is-a-file', OFFER,
     '        {"text/plain", "Text file"},\n',
     '', FILES),
    ('offer-csv-is-a-file', OFFER,
     '        {"text/csv", "CSV file"},\n',
     '', FILES),
    # The question: who may be asked, what the frame keeps, and what the
    # request and the record say.
    ('file-sandbox-not-asked', YONDER,
     '    if ((f->word & WAY_SANDBOX_DOWNLOADS) != 0) {',
     '    if (false) {', FILES),
    ('file-askers-sandbox-not-asked', YONDER,
     '.word = l->sandbox | l->asker_sandbox,',
     '.word = l->sandbox,', FILES),
    ('file-frames-sandbox-not-asked', YONDER,
     '.word = l->sandbox | l->asker_sandbox,',
     '.word = l->asker_sandbox,', FILES),
    ('file-made-here-askers-sandbox-not-asked', YONDER,
     '.word = word | (ask != NULL ? ask->sandbox : 0),',
     '.word = word,', FILES),
    ('file-links-sandbox-not-sent', FOLLOW,
     '    f->from.restrictions = c->sandbox;\n',
     '', FILES),
    ('file-scripts-sandbox-not-sent', SCRIPTS,
     '    out->sandbox = (uint32_t)r->snapshot.restrictions;\n',
     '', FILES),
    ('file-frame-loses-its-document', YONDER,
     '    frame_keeps(c);\n'
     '    frame_file(c, &file);',
     '    frame_file(c, &file);', FILES),
    ('file-a-failure', YONDER,
     '        } else if (l->verdict.offer.file) {',
     '        } else if (false) {', FILES),
    ('file-posts-asked-again', YONDER,
     '.why_not = again ? NULL : why_not,',
     '.why_not = NULL,', FILES),
    ('file-request-is-always-a-press', YONDER,
     '        asked.activation = f->by_person;',
     '        asked.activation = true;', FILES),
    ('file-request-is-never-a-press', YONDER,
     '        asked.activation = f->by_person;',
     '        asked.activation = false;', FILES),
    ('file-refusal-not-on-the-record', YONDER,
     '    if (why != NULL) {\n'
     '        frame_file_unsaved(c, f->url, why);\n'
     '    } else {',
     '    if (why != NULL) {\n'
     '        (void)0;\n'
     '    } else {', FILES),
    ('file-question-waits-for-an-event', YONDER,
     '    (void)os64_gui_event_ring(g.win, BELL_DOWNLOAD);\n'
     '    return NULL;',
     '    return NULL;', FILES),
    ('file-made-here-of-a-born-frame-holds-the-count', YONDER,
     '(memory_answer == MEMORY_STAYS || memory_answer == MEMORY_FILE))',
     'memory_answer == MEMORY_STAYS)', FILES),
    # Pressed or not: whose activation it is, and which iframes nobody
    # pressed for.
    ('line-for-a-pressed-file', YONDER,
     '    if (!f->pressed && !c->frame_navigated',
     '    if (!c->frame_navigated', FILES),
    ('line-over-a-document', YONDER,
     '!f->pressed && !c->frame_navigated && !c->frame_written)',
     '!f->pressed && !c->frame_written)', FILES),
    ('line-over-a-written-document', YONDER,
     '!f->pressed && !c->frame_navigated && !c->frame_written)',
     '!f->pressed && !c->frame_navigated)', FILES),
    ('line-never', YONDER,
     '    if (!f->pressed && !c->frame_navigated',
     '    if (false && !c->frame_navigated', FILES),
    ('pressed-only-by-hand', YONDER,
     'ask != NULL && (ask->by_person || ask->activated)',
     'ask != NULL && ask->by_person', FILES),
    ('pressed-whatever-the-activation', YONDER,
     'by_script && yonder_scripts_activation_transient(page_host(c->parent))',
     'by_script', FILES),
    ('pressed-by-another-sites-activation', YONDER,
     'by_script && yonder_scripts_activation_transient(page_host(c->parent))',
     'by_script && yonder_scripts_activation_transient(g.page.scripts)', FILES),
    ('pressed-for-the-parsers-iframe', YONDER,
     '!os64_html_iframe_parsed(element) || os64_html_iframe_navigate_marked(element)',
     'true', FILES),
    ('pressed-src-over-the-parsers-forgotten', YONDER,
     '!os64_html_iframe_parsed(element) || os64_html_iframe_navigate_marked(element)',
     '!os64_html_iframe_parsed(element)', FILES),
    ('pressed-links-activation-not-sent', FOLLOW,
     '    f->activated = activated;\n',
     '', FILES),
    # libhtml: the parser's iframes, by each of its ways of linking one, and
    # none a verb links.
    ('parsed-not-marked-in-a-plain-document', HTML_TREE,
     '        h_attach(d, parent, before, n);\n'
     '        h_iframes_parsed(n);',
     '        h_attach(d, parent, before, n);', DOM),
    ('parsed-not-marked-in-a-disturbed-one', HTML_TREE,
     '        h_iframes_parsed(n);\n'
     '        tell_placed(d, parent, n, before, &seen);\n'
     '    }',
     '        tell_placed(d, parent, n, before, &seen);\n'
     '    }', DOM),
    ('parsed-mark-outlives-its-connection', HTML_CORE,
     'H_IFRAME_LOADED | H_IFRAME_PARSED);',
     'H_IFRAME_LOADED);', DOM),
    ('parsed-mark-out-of-the-document', HTML_CORE,
     '        if (d_iframe(at) && os64_html_shadow_including_root(at)->kind == OS64_HTML_DOCUMENT)\n'
     '            *h_word(at) |= H_IFRAME_PARSED;',
     '        if (d_iframe(at))\n'
     '            *h_word(at) |= H_IFRAME_PARSED;', DOM),
    # The line: what it keeps and says, and its life.
    ('line-host-not-named', LINE,
     '    if (way_origin_same_site(&from, &top))\n'
     "        out[0] = '\\0';",
     '    if (true)\n'
     "        out[0] = '\\0';", FILES),
    ('line-host-is-the-askers', LINE,
     '    if (from.opaque)\n'
     '        from = *f->initiator;',
     '    from = *f->initiator;', FILES),
    ('line-of-no-origin-not-said', LINE,
     'from.opaque ? "another page" : from.host',
     'from.host', FILES),
    ('line-not-counted-out', LINE,
     '    s_frame_lines--;\n',
     '', FILES),
    ('line-outlives-its-document', YONDER,
     '    frame_line_drop(c);\n',
     '    if (c == NULL)\n'
     '        frame_line_drop(c);\n', FILES),
    ('line-second-file-not-said', LINE,
     '        yonder_offer_say(&g.ui, &fw->u.offer, says);\n'
     '    // Its',
     '        (void)0;\n'
     '    // Its', FILES),
    ('line-unsaved-not-on-the-record', LINE,
     '        frame_file_unsaved(c, f->url, line == NULL ? "no memory" : why);',
     '        (void)0;', FILES),
    ('line-save-is-no-press', LINE,
     '    asked.activation = true;',
     '    asked.activation = false;', FILES),
    ('line-save-asks-as-the-page', LINE,
     '    way_metadata_frame(&asked, &line->initiator);',
     '    way_origin_t top;\n'
     '    page_origin(&g.page, &top);\n'
     '    way_metadata_frame(&asked, &top);', FILES),
    ('line-save-refusal-not-said', LINE,
     '        frame_file_unsaved(c, line->url, why);\n'
     '        return;',
     '        return;', FILES),
    ('line-two-saves-lose-one', LINE,
     '            else\n'
     '                s_frame_lines_owed = true;\n'
     '        }',
     '        }', FILES),
    ('line-shown-in-an-unpainted-frame', LINE,
     '        if (k.box[i]->unpainted)\n'
     '            return false;',
     '        if (k.box[i]->unpainted)\n'
     '            continue;', FILES),
    ('line-shown-over-a-scripts-words', LINE,
     'c->tree == NULL || (doc->body != NULL && doc->body->first_child != NULL) ||',
     'c->tree == NULL || doc == NULL ||', FILES),
    ('line-hidden-not-said', LINE,
     '        if (now == LINE_HIDDEN && !line->told) {',
     '        if (false) {', FILES),
    ('line-hidden-said-each-time', LINE,
     '            line->told = true;\n',
     '', FILES),
    ('line-judged-once', LINE,
     '        if (now == line->state)\n'
     '            continue;',
     '        if (line->state != LINE_UNJUDGED)\n'
     '            continue;', FILES),
    # Where it is drawn: cut to what the page leaves clear of the frame.
    ('line-over-what-covers-the-frame', YONDER,
     '    int32_t mx = seen.x + seen.w / 2, my = seen.y + seen.h / 2;\n',
     '    if (seen.w > 0)\n'
     '        return seen;\n'
     '    int32_t mx = seen.x + seen.w / 2, my = seen.y + seen.h / 2;\n', FILES),
    ('line-over-a-covered-corner', YONDER,
     '    for (int32_t i = 0; i < 4; i++) {\n'
     '        int32_t *side = &x[i & 1]',
     '    for (int32_t i = 4; i < 4; i++) {\n'
     '        int32_t *side = &x[i & 1]', FILES),
    ('line-corner-cuts-the-side-that-loses-more', YONDER,
     '        if (lost_x < lost_y)\n'
     '            *side = sx;',
     '        if (lost_x > lost_y)\n'
     '            *side = sx;', FILES),
    # Presses and keys on it are the window's, and no document's.
    ('line-press-reaches-the-page', POINTER,
     '    if ((down || up) && !active && frame_line_at(x, y)) return false;\n',
     '', FILES),
    ('line-other-buttons-release-reaches-the-page', POINTER,
     '    if ((down || up) && !active && frame_line_at',
     '    if (down && !active && frame_line_at', FILES),
    ('line-press-makes-the-frame-active', HOVER,
     ' &&\n'
     '            !frame_line_at(ev->mouse.x, ev->mouse.y)) {',
     ') {', FILES),
    ('line-drag-off-it-is-the-pages', HOVER,
     '            return g.fw[i]->kind == FW_OFFER;',
     '            return false;', FILES),
    ('line-save-by-another-button', OFFER,
     '        if (ev->mouse.button == OS64_GUI_MOUSE_LEFT && o->says.saves && on_save',
     '        if (o->says.saves && on_save', FILES),
    ('line-save-though-let-go-off-it', OFFER,
     '            if (act)\n'
     '                o->save(o, o->user);',
     '            (void)act;\n'
     '            o->save(o, o->user);', FILES),
    ('line-save-anywhere-on-it', OFFER,
     '    return x >= r.x && y >= r.y && x < r.x + r.w && y < r.y + r.h;',
     '    (void)x;\n'
     '    (void)y;\n'
     '    return r.w > 0;', FILES),
    ('line-save-not-by-a-key', OFFER,
     '            o->save(o, o->user);\n'
     '            return true;',
     '            return true;', FILES),
    ('line-unsavable-takes-the-focus', OFFER,
     '    o->w.focusable = says->saves;',
     '    o->w.focusable = true;', FILES),
    # offer.c's arithmetic: every form has room for what it must say.
    ('offer-long-host-cut-to-nothing', OFFER,
     '    if (least < host_w)\n'
     '        least = host_w;\n',
     '', FILES),
    ('offer-save-alone-hides-the-host', OFFER,
     '    } else if (saves && !host && b.w >= save_w) {',
     '    } else if (saves && b.w >= save_w) {', FILES),
    ('offer-host-cut-at-its-end', OFFER,
     'yonder_offer_cut(o->says.host, YONDER_OFFER_CUT_START,',
     'yonder_offer_cut(o->says.host, 0,', FILES),
    ('offer-extension-not-kept', OFFER,
     "        if (name[len - n] == '.')\n"
     '            return n;',
     "        if (name[len - n] == '.')\n"
     '            return 0;', FILES),
    ('offer-types-odd-bytes-drawn', OFFER,
     "plain[n++] = *s > 0x20 && *s < 0x7f ? *s : '_';",
     'plain[n++] = *s;', FILES),
    ('offer-cut-through-a-character', OFFER,
     '    head = os64_ui_text_snap(text, len, head, false);\n',
     '', FILES),
]

caught, missed, unbuilt = [], [], []
for name, rel, old, new, harness in mutants:
    if args.only and args.only not in name:
        continue
    path = root / rel
    original = path.read_bytes()
    text = original.decode()
    olds, news = (old, new) if isinstance(old, tuple) else ((old,), (new,))
    broken = text
    for o, n in zip(olds, news):
        if broken.count(o) != 1:
            break
        broken = broken.replace(o, n)
    else:
        o = None
    if o is not None:
        print(f'{name}: the text to break is not found once in {rel}', file=sys.stderr)
        unbuilt.append(name)
        continue
    log = args.logs / f'{name}.log'
    try:
        path.write_text(broken)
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
    by = ''
    if not built:
        unbuilt.append(name)
        verdict = 'did not build'
    elif code != 0:
        caught.append(name)
        first = re.search(r'^FAIL: (.*)$', body, re.M)
        sanitizer = re.search(r'^(==\d+==ERROR: .*|.*runtime error: .*)$', body, re.M)
        seen = min((m for m in (first, sanitizer) if m is not None), key=lambda m: m.start(), default=None)
        verdict = 'caught'
        by = '\n    by ' + (seen.group(1) if seen is not None else f'exit {code}')
    else:
        missed.append(name)
        verdict = 'MISSED'
    # The verdict line alone is what tools/mutants_parallel.py reads (its
    # VERDICT pattern); the case that caught it follows on a line of its own.
    print(f'{name}: {verdict}{by}', flush=True)

print(f'\nframe file mutants: {len(caught)} caught, {len(missed)} missed, {len(unbuilt)} did not build')
if missed:
    print('missed: ' + ', '.join(missed))
if unbuilt:
    print('did not build: ' + ', '.join(unbuilt))
sys.exit(1 if missed or unbuilt else 0)
