#!/usr/bin/env python3
"""One deliberate break at a time to input reaching a frame (IFRAME.md
F.10.1's and F.10.2's as-built paragraphs; yonder's frames_input.inc, the
frame paths of pointer_input.inc and yonder.c, a frame's controls'
widgets in yonder.c's forms section, and the counters libpage and libhtml
keep of states and documents moved, which gate the frames' compare, and
the page's activation across its windows in scripts.c), against the scripted-page host's frames
input cases; to where a link or a form of a frame goes, and which frame a name
names (followed.inc, against YONDER_FRAMES_ONLY=followed; what an element
is aimed at is libpage's, against its own host); and to what a frame's scripts are
told of its pictures (IFRAME.md § A picture's events; the `pic-` mutants,
against YONDER_FRAMES_ONLY=pictures). A mutant is CAUGHT when they fail, and MISSED when they pass,
which means a test is missing and gets written. A build failure is neither.
Each verdict names the first case that failed, so a catch says which rule's
case saw it.

The shape is test_yonder_frame_scripts_mutants.py's: each mutant is applied
to the worktree's copy of its file, the cases are run with the frames
switch on (YONDER_FRAMES_ONLY=input runs input's alone, in both input modes),
and the file is put back from the bytes read before the change, checked
byte for byte, whatever happens. Run it from a clean tree, through
tools/mutants_parallel.py; the per-mutant logs are in --logs.
"""
import argparse
import pathlib
import re
import subprocess
import sys

parser = argparse.ArgumentParser()
parser.add_argument('--logs', type=pathlib.Path, default=pathlib.Path('/tmp/yonder-frames-input-mutants'))
parser.add_argument('--only', help='run the mutants whose name contains this')
args = parser.parse_args()
root = pathlib.Path(__file__).resolve().parent.parent
args.logs.mkdir(parents=True, exist_ok=True)

FRAMES = 'userland/apps/yonder/frames_input.inc'
POINTER = 'userland/apps/yonder/pointer_input.inc'
YONDER = 'userland/apps/yonder/yonder.c'
LIBPAGE_STATE = 'userland/libpage/state.c'
LIBPAGE_CORE = 'userland/libpage/core.c'
LIBPAGE_RESOLVE = 'userland/libpage/resolve.c'
LIBHTML_CORE = 'userland/libhtml/core.c'
SCRIPTS = 'userland/apps/yonder/scripts.c'
FOLLOW = 'userland/apps/yonder/followed.inc'
CASES = 'YONDER_FRAMES=on YONDER_FRAMES_ONLY=input bash tools/test_yonder_scripts_host.sh'
FOLLOWED = 'YONDER_FRAMES=on YONDER_FRAMES_ONLY=followed bash tools/test_yonder_scripts_host.sh'
FRAMES_OFF = 'YONDER_FRAMES=off YONDER_FRAMES_ONLY=followed bash tools/test_yonder_scripts_host.sh'
WINDOWS = 'YONDER_FRAMES=on YONDER_WINDOWS_ONLY=1 bash tools/test_yonder_scripts_host.sh'
WINDOW_OPEN = 'userland/libdom/window_open.inc'
LIBPAGE = 'bash tools/test_libpage_host.sh'
IMAGES = 'userland/apps/yonder/image_sources.inc'
CANVAS_IMAGE = 'userland/libdom/canvas_image.c'
PICTURES = 'YONDER_FRAMES=on YONDER_FRAMES_ONLY=pictures bash tools/test_yonder_scripts_host.sh'

# (name, file, old, new, harness). Each breaks one rule input in a frame
# keeps; none supplies a replacement expectation. A rule kept in two places
# of one file is broken by a tuple of olds and a tuple of news, applied in
# order.
#
# One line has no mutant: press_let_go owing a frame gesture's cancel. In a
# page whose scripts run, the window's own input (pointer_route) carries
# every press and release, and input lost owes the cancel itself; what
# else lets a press go while a frame gesture is held is the window's move
# saying no button is down, whose own sample ends the gesture at once
# (gesture_end in pointer_frames), or a page whose scripts stopped
# mid-gesture, which no case makes. With the line gone a case cannot tell.
#
# Nor has inputs_run's return when g.page_serial moved during an input:
# the page is replaced under a run only by a navigation arriving inside
# it, and a navigation a task asks departs the page at once and arrives
# at a later turn of the loop (fi_still's file page departing in the
# middle of a frame's input), while a frame's task may not navigate the
# page round it at all (fi_still's other cases are each such an ask,
# refused). With the return gone no case can reach it.
#
# Nor has inputs_run passing over a queued input of a frame gone for
# input. frame_input_run's dispatches go through page_event_in, which
# refuses such a frame, and what it does besides dispatching (but for
# change_if_edited noting the focused field's value) waits on
# frame_input_still, which refuses it too, so a frame's input run past the
# pass-over does nothing a case can see.
mutants = [
    # A frame's pictures: answered for the page's documents alone, told in
    # no turn, a first choice for no view, an empty src taken for none, a
    # src set again not told, an img moved there and back not told, a
    # document no window shows loading, a measured copy asking, a file
    # shown to a network page, and the record's lines.
    ('pic-page-alone', IMAGES,
     '    return p==&g.page || (p->parent && !p->measuring && !p->frame_going && !page_root(p)->frames_departed);',
     '    return p==&g.page;', PICTURES),
    ('pic-measured-copy-asks', IMAGES,
     '(p->parent && !p->measuring && !p->frame_going', '(p->parent && !p->frame_going', PICTURES),
    ('pic-any-file-shown', IMAGES,
     '    return !asking.file;', '    return false;', PICTURES),
    ('pic-moved-away-still-asked', IMAGES,
     '        if(os64_html_node_document(s->node)!=doc->document){s->dirty=true;continue;}',
     '        if(!os64_html_owns_node(doc,s->node))continue;', PICTURES),
    ('pic-waiting-is-refused', YONDER,
     '                unread=source->generation==0;\n', '', PICTURES),
    ('pic-turn-never-due', SCRIPTS,
     '        yonder_scripts_images_pending(f->own) || yonder_scripts_media_pending(f->own))',
     '        yonder_scripts_media_pending(f->own))', PICTURES),
    ('pic-turn-runs-none', YONDER,
     '    if (yonder_frame_image_fire(f, out))',
     '    if (false && yonder_frame_image_fire(f, out))', PICTURES),
    ('pic-choice-for-no-view', IMAGES,
     ' && !image_view_known(p))return;', ' && !image_view_known(p) && false)return;', PICTURES),
    ('pic-empty-src-is-none', IMAGES,
     'authored=os64_html_attr(s->node,"src")!=NULL', 'authored=*image_attr(s->node,"src")', PICTURES),
    ('pic-src-again-untold', CANVAS_IMAGE,
     '    if(!e->image_generation||!os64_strcmp(name,"src"))e->image_reported=false;',
     '    if(!e->image_generation)e->image_reported=false;', PICTURES),
    ('pic-there-and-back-untold', CANVAS_IMAGE,
     '        // Its new document may be one it was reported in before.\n        e->image_reported=false;\n',
     '', PICTURES),
    ('pic-windowless-loads', CANVAS_IMAGE,
     '{view->empty=true;return OS64_DOM_IMAGE_PENDING;}', '{}', PICTURES),
    ('pic-record-no-counts', YONDER,
     '    diag_frame_pictures(p);', '    (void)diag_frame_pictures;', PICTURES),
    # The deep hit goes down into a laid-out frame.
    ('frame-hit-no-descent', FRAMES,
     '    if (g.page.frames_count == 0)\n        return;\n    while (h->n <= FRAME_PAINT_DEPTH) {',
     '    if (g.page.frames_count >= 0)\n        return;\n    while (h->n <= FRAME_PAINT_DEPTH) {', CASES),
    # A gesture's samples stay in its frame, their hit cut at its document:
    # the Modern Web's (s_gesture, element_cut) and the classic release's.
    ('frame-gesture-not-kept', POINTER,
     '    Page *gesture = s_gesture != NULL ? s_gesture : yonder_scripts_pointer_active(g.page.scripts) ? &g.page : NULL;',
     '    Page *gesture = yonder_scripts_pointer_active(g.page.scripts) ? &g.page : NULL;', CASES),
    ('frame-gesture-hit-not-cut', POINTER,
     '        .hit = pointer_hit_in(gesture, element_cut(&h, gesture, inner), false)};',
     '        .hit = pointer_hit_in(gesture, inner, false)};', CASES),
    ('frame-release-hit-not-cut', YONDER,
     '    const os64_html_node_t *at = element_cut(&h, target, element);',
     '    const os64_html_node_t *at = element;', CASES),
    # A document above the pointer's hears its frame element entered at its
    # own point, not at the point in the document below.
    ('frame-boundary-at-inner-point', POINTER,
     '            .event = pointer_coordinates_at(p, &h->at[k], x, y, s_pointer_modifiers), .hit = e};',
     '            .event = pointer_coordinates_at(p, &h->at[h->n - 1], x, y, s_pointer_modifiers), .hit = e};', CASES),
    ('frame-boundary-at-inner-point-classic', YONDER,
     '            input_queue_in(p, IN_OVER, now, was, x, y, &h.at[k], 0);',
     '            input_queue_in(p, IN_OVER, now, was, x, y, &h.at[h.n - 1], 0);', CASES),
    # A frame's document going lets go of every input state naming it.
    ('frame-no-scrub', FRAMES,
     'static void input_scrub(Page *c, bool freed)\n{\n',
     'static void input_scrub(Page *c, bool freed)\n{\n    if (c != NULL)\n        return;\n', CASES),
    ('frame-focus-not-handed-up', FRAMES,
     '    if (freed && s_focus_page == c)\n        s_focus_page = c->parent == &g.page ? NULL : c->parent;\n', '', CASES),
    # The hit's memo is the hover chain: a level answers for its own frame
    # element alone.
    ('frame-memo-any-element', FRAMES,
     '        if (c != NULL && c->parent == p && c->frame == n && !c->frame_going)',
     '        if (c != NULL && c->parent == p && !c->frame_going)', CASES),
    # A frame's click is the frame's: under the Modern Web libdom's
    # activation has followed the link and sent the form before the default
    # runs, which must do neither again, and the classic click's default
    # goes from the frame, not from the page round it. A stand-in in a frame
    # is recorded as one.
    ('frame-link-followed-twice', FRAMES,
     '            if (bound)\n                return;\n', '', FOLLOWED),
    ('frame-form-sent-twice', FRAMES,
     '                !(bound && control->form >= 0))', '                true)', FOLLOWED),
    ('frame-link-navigates-window-classic', YONDER,
     '            frame_click_default(p, in->node, false);\n        break;',
     '            follow_link(os64_page_link_for(page_model(p), in->node));\n        break;', CASES),
    ('frame-stand-in-not-recorded', FRAMES,
     '        (node->tag == OS64_HTML_TAG_IFRAME || node->tag == OS64_HTML_TAG_FRAME)) {',
     '        (node->tag == OS64_HTML_TAG_IFRAME || node->tag == OS64_HTML_TAG_FRAME) && false) {', CASES),
    # A frame whose tree is dropped can no longer be pointed at: its
    # pointer states let go, its binding owing the word that the pointer
    # left, and a gesture whose frame cannot be taken down to ends.
    ('frame-tree-drop-keeps-input', YONDER,
     '    frames_mark(c, NULL);\n    input_treeless(c);\n', '    frames_mark(c, NULL);\n', CASES),
    ('frame-pointer-out-not-owed', POINTER,
     '    if (!p->frame_pointer_stale)\n        return;\n', '    if (p != NULL)\n        return;\n', CASES),
    ('frame-gesture-unplaced-sent', POINTER,
     '    if (where == NULL && gesture != &g.page) {', '    if (where == NULL && gesture == NULL) {', CASES),
    # A frame input never goes without a place in its own document: the
    # classic mouseout of a level it cannot be taken down to is not queued,
    # and the queue refuses one with no place.
    ('frame-out-unplaced-classic', YONDER,
     ('            if (s_hover[j].told != NULL && page_point_down(s_hover[j].page, x, y, &off))\n'
      '                input_queue_in(s_hover[j].page, IN_OUT, s_hover[j].told, NULL, x, y, &off, 0);',
      ' || (p != &g.page && at == NULL && mouse))'),
     ('            if (s_hover[j].told != NULL && (page_point_down(s_hover[j].page, x, y, &off) || true))\n'
      '                input_queue_in(s_hover[j].page, IN_OUT, s_hover[j].told, NULL, x, y, NULL, 0);',
      ' || (p != &g.page && at == NULL && mouse && false))'), CASES),
    # A frame that goes is gone for input at its mark, not at its free; and
    # the document after it owes nothing for the last one's pointer.
    ('frame-going-not-gone', YONDER,
     '        input_going(c);\n    }\n}', '        (void)input_going;\n    }\n}', CASES),
    ('frame-scrub-keeps-stale', FRAMES,
     '    c->frame_handlers_scanned = false;\n    c->frame_pointer_stale = false;\n',
     '    c->frame_handlers_scanned = false;\n', CASES),
    ('frame-going-keeps-focus', FRAMES,
     '    if (s_focus_page != NULL && page_in(s_focus_page, c))\n        s_focus_page = c->parent == &g.page ? NULL : c->parent;\n',
     '', CASES),
    # An unprevented primary press moves the focused document, in both
    # inputs; a cancelled one and another button's do not.
    ('frame-focus-cancelled-press-classic', YONDER,
     '        if (in->kind == IN_MOUSEDOWN && !prevented && frame_input_still(p, id, commits, doc)) {\n            s_focus_want = p;',
     '        if (in->kind == IN_MOUSEDOWN && (prevented || true) && frame_input_still(p, id, commits, doc)) {\n            s_focus_want = p;', CASES),
    ('frame-focus-press-up-front-classic', YONDER,
     '    if (!scripts_live() || at == NULL)\n        s_focus_want = inner;',
     '    s_focus_want = inner;', CASES),
    ('frame-focus-any-button', POINTER,
     '    if ((held == NULL && !(down && event->button == 0)) ||',
     '    if ((held == NULL && !down) ||', CASES),
    ('frame-focus-root-cancelled-press-classic', YONDER,
     '            if (!page_event(&ev, in.node) && in.kind == IN_MOUSEDOWN) {',
     '            if ((page_event(&ev, in.node) || true) && in.kind == IN_MOUSEDOWN) {', CASES),
    # A gesture cannot outlive its buttons: a sample saying none is down
    # ends a frame's, the one function that lets go of a press ends it too,
    # and the classic window's move lets go of a press a lost release held.
    ('frame-gesture-outlives-buttons', POINTER,
     '    if (s_gesture != NULL && s_pointer_buttons == 0 && act != OS64_DOM_POINTER_UP)\n        (void)gesture_end();\n',
     '', CASES),
    # A frame's gesture that ends without its own release ends in
    # gesture_end, which leaves the frame's binding agreeing: its gesture
    # cancelled, and its hover levels forgotten with its binding marked
    # stale (hover_forget), so the word that the pointer left reaches it
    # before the next input; marked stale and still remembered, the pointer
    # leaving it is told by a boundary, which ends no drain. The two lines
    # that cleared s_gesture alone break it as Codex found them.
    ('frame-gesture-end-no-cancel', FRAMES,
     '    s_gesture_native = false;\n    yonder_scripts_pointer_cancel(page_host(c));\n',
     '    s_gesture_native = false;\n', CASES),
    ('frame-gesture-end-not-stale', FRAMES,
     '            for (int32_t j = k; j < s_nhover && g.modern; j++)\n                if (s_hover[j].page != NULL)\n'
     '                    s_hover[j].page->frame_pointer_stale = true;\n', '', CASES),
    ('frame-gesture-end-keeps-hover', FRAMES,
     '    yonder_scripts_pointer_cancel(page_host(c));\n    hover_forget(c);\n',
     '    yonder_scripts_pointer_cancel(page_host(c));\n    c->frame_pointer_stale = true;\n', CASES),
    ('frame-gesture-lost-release-cleared-only', POINTER,
     '    if (s_gesture != NULL && s_pointer_buttons == 0 && act != OS64_DOM_POINTER_UP)\n        (void)gesture_end();\n',
     '    if (s_gesture != NULL && s_pointer_buttons == 0 && act != OS64_DOM_POINTER_UP)\n        s_gesture = NULL;\n', CASES),
    ('frame-gesture-unplaced-cleared-only', POINTER,
     '        // rule).\n        (void)gesture_end();\n',
     '        // rule).\n        yonder_scripts_pointer_cancel(page_host(gesture));\n        s_gesture = NULL;\n', CASES),
    ('frame-press-outlives-buttons-classic', YONDER,
     '        if (s_press_page != NULL && (ev.mouse.buttons & 7) == 0)\n            press_let_go();\n', '', CASES),
    # A press's activation is the frame Page's, so a host born after it is
    # born activated.
    ('frame-activation-not-seeded', YONDER,
     '    if (c->frame_host != NULL && c->touched)\n        yonder_scripts_activate_since(yonder_frame_member(c->frame_host), c->touched_us);\n',
     '', CASES),
    # A scroll key with the focus in a frame scrolls the frame, on the axes
    # a person may scroll it, and never the page round it.
    ('frame-keys-scroll-nothing', YONDER,
     '    if (c->tree == NULL)\n        return;\n    int32_t line = line_step();',
     '    if (c != NULL)\n        return;\n    int32_t line = line_step();', CASES),
    ('frame-keys-scroll-parent', YONDER,
     '        if (focus_page() != &g.page && key != KEY_POSITIONING) {',
     '        if (false && key != KEY_POSITIONING) {', CASES),
    ('frame-keys-ignore-person', YONDER,
     '    if (!frame_person_scrolls(c, true))\n        to.x = at.x;\n    if (!frame_person_scrolls(c, false))\n        to.y = at.y;\n',
     '', CASES),
    # F.10.2 (IFRAME.md's as-built paragraph): a frame's controls' widgets.
    # A frame's run is spliced at its iframe's place, not after the
    # document's controls.
    ('forms-frame-run-at-end', YONDER,
     '        while (c != NULL && next < nf && node_precedes(frames[next]->frame, c->node))',
     '        while (c != NULL && next < nf && false)', CASES),
    # A frame's widget is placed up the climb of the frames above it, each
    # level's view scroll taken off.
    ('forms-frame-no-climb', YONDER,
     '        if (climbed)\n            place = frame_climb_place(&k, place);\n', '', CASES),
    ('forms-climb-skips-scroll', YONDER,
     '        flow_point_t s = page_scroll(c);\n        os64_gui_rect_t local = {clamp32(',
     '        flow_point_t s = {0, 0};\n        os64_gui_rect_t local = {clamp32(', CASES),
    # A frame widget's edit is written to its own Page's model.
    ('forms-flush-root-model', YONDER,
     '        os64_page_t *model = page_model(fw->page);\n        const os64_page_control_t *c = os64_page_control(model, widget_control(fw));\n'
     '        if (c == NULL || (fw->kind != FW_TEXT && fw->kind != FW_PASSWORD))',
     '        os64_page_t *model = page_model(&g.page);\n        const os64_page_control_t *c = os64_page_control(model, widget_control(fw));\n'
     '        if (c == NULL || (fw->kind != FW_TEXT && fw->kind != FW_PASSWORD))', CASES),
    # A frame's layout moves its root's count of frames with controls.
    ('forms-count-not-moved', YONDER,
     '    root->frames_with_controls += (n > 0) - (c->form_controls > 0);\n',
     '    root->frames_with_controls += 0 * ((n > 0) - (c->form_controls > 0));\n', CASES),
    # A going frame's widgets go at its mark, not at its free: the case
    # holds its host's departure for turns.
    ('forms-scrub-not-at-going', FRAMES,
     '    input_treeless(c);\n    forms_scrub(c, true);\n', '    input_treeless(c);\n', CASES),
    # A cancelled click on a frame's checkbox is put back in the frame's
    # model, not the root's.
    ('forms-check-cancel-root-model', YONDER,
     '                os64_page_t *model = page_model(p);\n                int32_t control = os64_page_control_for(model, in->node);',
     '                os64_page_t *model = page_model(&g.page);\n                int32_t control = os64_page_control_for(model, in->node);',
     CASES),
    # The list's tree-order compares are made where it is built alone, and
    # an idle pass answers with the flags.
    ('forms-turn-places-every-pass', YONDER,
     '    if (!s_frame_forms_build && !s_frame_forms_place)\n        return;\n',
     '    if (!s_frame_forms_build && !s_frame_forms_place && g.page.frames_with_controls == 0)\n        return;\n', CASES),
    # The focus crossing documents names no relatedTarget across them, and
    # no line can be broken to make it: each document's steps run apart,
    # and the one left lets its element go with none to name
    # (OS64_DOM_FOCUS_LET_GO). A frame's control's focus moves the focused
    # document to the frame's.
    ('forms-focus-stays-root', YONDER,
     '    Page *to = reached != NULL ? rp : s_focus_want != NULL ? s_focus_want : from;',
     '    Page *to = reached != NULL ? &g.page : s_focus_want != NULL ? s_focus_want : from;', CASES),
    # A task's change to a frame's form state is synced into its widgets.
    ('forms-frame-sync-skipped', YONDER,
     '        sync |= v != c->form_state;\n', '', CASES),
    # The frames' compare runs when a state or a document anywhere moved,
    # a new state counted as a move.
    ('forms-epoch-ignores-documents', YONDER,
     '(os64_page_state_epoch() != s_forms_epoch ||\n'
     '                                                           os64_html_versions_moved() != s_forms_docs);',
     '(os64_page_state_epoch() != s_forms_epoch);', CASES),
    ('forms-epoch-not-at-birth', LIBPAGE_STATE,
     '    state->version = 1;\n    p_state_epoch_moved();\n', '    state->version = 1;\n', CASES),
    # A person's write is counted out of the epoch the compare sees, in a
    # frame's field and in the page's own, so a key visits no frame.
    ('forms-flush-frame-write-moves', YONDER,
     '            if (seen)\n                s_forms_epoch = os64_page_state_epoch();\n',
     '            if (seen && fw->page == &g.page)\n                s_forms_epoch = os64_page_state_epoch();\n', CASES),
    ('forms-flush-page-write-moves', YONDER,
     '            if (seen)\n                s_forms_epoch = os64_page_state_epoch();\n',
     '            if (seen && fw->page != &g.page)\n                s_forms_epoch = os64_page_state_epoch();\n', CASES),
    # A tick and a choice are counted out the same way.
    ('forms-tick-moves', YONDER,
     '    if (seen)\n        s_forms_epoch = os64_page_state_epoch();\n    forms_sync_from_model(false);\n    // The box',
     '    (void)seen;\n    forms_sync_from_model(false);\n    // The box', CASES),
    ('forms-choice-moves', YONDER,
     '    if (seen)\n        s_forms_epoch = os64_page_state_epoch();\n    forms_sync_from_model(false);\n    if (chosen',
     '    (void)seen;\n    forms_sync_from_model(false);\n    if (chosen', CASES),
    # A gesture's door is chosen at its press: a primary press that may
    # move the focus or press a control admits by every control type, and
    # a press that reached no binding keeps its release native.
    ('press-door-press-types-only', POINTER,
     '        return control_types();\n    return press_types();\n}',
     '        return press_types();\n    return press_types();\n}', CASES),
    ('gesture-native-ignored', POINTER,
     '    bool native = p == s_gesture && s_gesture_native;',
     '    bool native = false;', CASES),
    ('forms-versions-not-moved', LIBHTML_CORE,
     '    if (d->group) d->group->epoch++;\n    d_versions_moved();\n', '    if (d->group) d->group->epoch++;\n', CASES),
    # A frame's widgets are clipped to its view less its own bars.
    ('forms-climb-ignores-bars', YONDER,
     '        if (bars)\n            frame_view_unbarred(c, &w, &h);\n',
     '        if (bars && false)\n            frame_view_unbarred(c, &w, &h);\n', CASES),
    # Going is the chain's: a frame inside a going frame is gone for input.
    ('frame-going-own-only', YONDER,
     '    for (; p != NULL && p->parent != NULL; p = p->parent)\n'
     '        if (p->frame_going || yonder_frame_removed(p->frame_host))\n            return true;\n    return false;',
     '    if (p != NULL && p->parent != NULL && (p->frame_going || yonder_frame_removed(p->frame_host)))\n'
     '        return true;\n    return false;', CASES),
    # An element its own click took out of the page is gone at once, before
    # the frames' mark: a frame removed by its link's listener follows
    # nothing.
    ('frame-removed-in-the-task-follows', YONDER,
     '        if (p->frame_going || yonder_frame_removed(p->frame_host))',
     '        if (p->frame_going)', FOLLOWED),
    # A widget going cancels its own gesture, no other widget's.
    ('forms-destroy-cancels-every-gesture', YONDER,
     '    if (g.ui.grab == fw->w)\n        os64_ui_cancel_gestures(&g.ui);\n    else if (g.ui.hover == fw->w)',
     '    if (g.ui.grab != NULL)\n        os64_ui_cancel_gestures(&g.ui);\n    else if (g.ui.hover == fw->w)', CASES),
    # What follows a frame's dispatch asks whether the frame is still the
    # input's (input_holds, frame_input_still): Enter's steps after its
    # change handler, its invalid events and its submit, and the click's
    # record after the click's task.
    ('frame-still-implicit', YONDER,
     ('    change_if_edited(p, in->node);\n    if (!input_holds(&hold))\n        return;\n'
      '    int32_t control = os64_page_control_for(page_model(p), in->node), submitter = -1;',
      '!page_validates_in(p, control, how, &validated) || !input_holds(hold))',
      '!submit_event_in(p, control, how) && input_holds(hold) && s_submitting == form)'),
     ('    change_if_edited(p, in->node);\n'
      '    int32_t control = os64_page_control_for(page_model(p), in->node), submitter = -1;',
      '!page_validates_in(p, control, how, &validated))',
      '!submit_event_in(p, control, how) && s_submitting == form)'), CASES),
    ('frame-still-click-record', POINTER,
     '        if (!prevented && node != NULL && click && frame_input_still(p->page, p->identity, p->page_commits, p->doc))',
     '        if (!prevented && node != NULL && click)', CASES),
    # The click's record reads the frame's model brought up to its document.
    ('frame-click-record-stale-model', FRAMES,
     '    const os64_page_t *model = frame_model(c) ? page_model(c) : NULL;\n    const os64_html_document_t *doc = page_doc(c);',
     '    const os64_page_t *model = page_model(c);\n    const os64_html_document_t *doc = page_doc(c);', CASES),
    # A press inside a frame's control is the control's.
    ('frame-pressed-no-climb', POINTER,
     '    for (const os64_html_node_t *n = node; n != NULL && c->fw_own > 0; n = os64_html_flat_parent(doc, n))',
     '    for (const os64_html_node_t *n = node; n != NULL && c->fw_own > 0; (void)doc, n = NULL)', CASES),
    # A scriptless frame's control takes the press replayed into libui.
    ('frame-scriptless-no-replay', POINTER,
     '            ui_dispatch(&action->native);\n            action->replayed = true;\n            return;\n        }\n'
     '        if (sample->event.button != 0) return;',
     '            (void)0;\n        }\n        if (sample->event.button != 0) return;', CASES),
    # A submit control's keyboard activation and Enter validate first.
    ('frame-button-unvalidated', YONDER,
     '!page_validates_in(p, control, how, &validated) || !input_holds(hold))',
     '!(how == OS64_PAGE_ACTIVATE_CONTROL ? (validated = true) : page_validates_in(p, control, how, &validated)) ||\n'
     '        !input_holds(hold))', CASES),
    ('frame-implicit-unvalidated', YONDER,
     '!page_validates_in(p, control, how, &validated) || !input_holds(hold))',
     '!(how == OS64_PAGE_ACTIVATE_IMPLICIT ? (validated = true) : page_validates_in(p, control, how, &validated)) ||\n'
     '        !input_holds(hold))', CASES),
    # A frame's form has the root's door: what the model refuses is said
    # in the frame, with scripts and without, and every start reaches it.
    ('form-door-frame-refusal-unsaid', YONDER,
     '        form_refusal_say(p, ask);\n        os64_page_form_ask_free(ask);',
     '        if (p == &g.page)\n            form_refusal_say(p, ask);\n        os64_page_form_ask_free(ask);', CASES),
    ('frame-button-native-bypass', YONDER,
     '    form_send(fw->page, widget_control(fw), OS64_PAGE_ACTIVATE_CONTROL);\n}',
     '    if (fw->page == &g.page)\n        form_send(fw->page, widget_control(fw), OS64_PAGE_ACTIVATE_CONTROL);\n}', CASES),
    ('frame-enter-native-bypass', YONDER,
     '    form_send(fw->page, widget_control(fw), OS64_PAGE_ACTIVATE_IMPLICIT);\n}',
     '    if (fw->page == &g.page)\n        form_send(fw->page, widget_control(fw), OS64_PAGE_ACTIVATE_IMPLICIT);\n}', CASES),
    ('frame-implicit-blocked-silent', YONDER,
     '    if (control >= 0 && os64_page_submitter(page_model(p), what, &submitter)) {',
     '    if (control < 0 || !os64_page_submitter(page_model(p), what, &submitter))\n        return;\n    {', CASES),
    # A person's submission in a sandbox without allow-forms (F3.3b's
    # review): refused at the door, and before the frame's validation and
    # submit event, said once; a document that runs no scripts of its own
    # admits no frame's input to its binding.
    ('form-door-sandbox-ignored', YONDER,
     '    if ((c == NULL || c->form >= 0) && form_sandbox_refuses(p))\n        return;',
     '    if ((c == NULL || c->form >= 0) && form_sandbox_refuses(p) && false)\n        return;', CASES),
    # A control with no form: its submission is not one the sandbox
    # refuses, at the door and before a button's activation, and its reset
    # button resets no control, with scripts and without.
    ('form-door-sandbox-says-formless', YONDER,
     '    if ((c == NULL || c->form >= 0) && form_sandbox_refuses(p))\n        return;',
     '    if ((c == NULL || true) && form_sandbox_refuses(p))\n        return;', CASES),
    ('button-activates-formless', YONDER,
     '    if (control_form_in(p, control) == NULL) {\n        if (c->submits)',
     '    if (false) {\n        if (c->submits)', CASES),
    ('button-clicked-resets-formless', YONDER,
     '        if (c->form >= 0)\n            form_reset(fw->page, c->form);',
     '        form_reset(fw->page, c->form);', CASES),
    ('frame-button-sandbox-late', YONDER,
     '    if (form_sandbox_refuses(p) || !page_validates_in(p, control, how, &validated)',
     '    if ((how != OS64_PAGE_ACTIVATE_CONTROL && form_sandbox_refuses(p)) ||\n'
     '        !page_validates_in(p, control, how, &validated)', CASES),
    ('frame-implicit-sandbox-late', YONDER,
     '    if (form_sandbox_refuses(p) || !page_validates_in(p, control, how, &validated)',
     '    if ((how != OS64_PAGE_ACTIVATE_IMPLICIT && form_sandbox_refuses(p)) ||\n'
     '        !page_validates_in(p, control, how, &validated)', CASES),
    # A FRAME'S OWN LINKS AND FORMS (F.10.3's as-built paragraph;
    # followed.inc). Where it goes, what it replaces and what it keeps.
    ('followed-parent-is-the-page', FOLLOW,
     '        return p->parent != NULL ? p->parent : p;\n    case ADMIT_TOP:',
     '        return page_root(p);\n    case ADMIT_TOP:', FOLLOWED),
    ('followed-policy-ignored', FOLLOW,
     '    if (verdict != YONDER_NAV_ALLOWED) {', '    if (verdict != YONDER_NAV_ALLOWED && false) {', FOLLOWED),
    ('followed-place-beside-a-load-goes', FOLLOW,
     'page_place(target, f->url) && page_leaving(target)) {',
     'page_place(target, f->url) && page_leaving(target) && false) {', FOLLOWED),
    ('followed-referrer-kept', FOLLOW,
     "        f->from.source_url[0] = '\\0';\n", '        (void)0;\n', FOLLOWED),
    ('followed-keeps-the-older-ask', FOLLOW,
     '        os64_dom_context_navigation_held(yonder_frame_context(target->frame_host));\n',
     '        (void)0;\n', FOLLOWED),
    ('followed-kept-by-a-location', FOLLOW,
     '    if (p != NULL && !(url != NULL && (code_scheme(url)', '    if (p == NULL && !(url != NULL && (code_scheme(url)', FOLLOWED),
    # A place in the document, or code of its own, asked beside a link that
    # leaves it lets go of nothing; and what waits on a page arriving is
    # that page's, on the screen or given up.
    ('followed-lost-to-a-place', FOLLOW, '(page_place(p, url) && followed_leaves(p))', 'false', FOLLOWED),
    ('followed-lost-to-code', FOLLOW, '(url != NULL && (code_scheme(url) ||', '(url != NULL && (', FOLLOWED),
    ('followed-lost-as-its-page-arrives', YONDER, '    fresh.followed = found->followed;\n', '', FOLLOWED),
    ('followed-outlives-a-page-given-up', YONDER, '    followed_drop(&g.stream.page);\n', '', FOLLOWED),
    ('followed-opaque-not-its-own', FOLLOW, ', .own = asker == target}', ', .own = asker == NULL}', FOLLOWED),
    ('followed-root-link-replaces', FOLLOW,
     '    if (link == NULL || link->href.url == NULL || !page_leaving(p))',
     '    if (true || link == NULL || link->href.url == NULL || !page_leaving(p))', FOLLOWED),
    ('named-own-name-with-no-context-opens', WINDOW_OPEN,
     '    else if (!frameless_named(dom, name, name_length)) {',
     '    else if (!frameless_named(dom, name, name_length) || true) {', FRAMES_OFF),
    # A TARGET THAT IS A NAME (followed.inc § A name): the order it is
    # looked for in, who is passed over, what a frame is called, and that
    # the lookup is made as the click acts.
    ('named-own-name-not-first', FOLLOW,
     '    if (name_names(&ask, asker))\n        return asker;\n', '', FOLLOWED),
    ('named-own-frames-not-before-the-pages', FOLLOW,
     '    Page *found = named_under(&ask, asker);\n', '    Page *found = NULL;\n', FOLLOWED),
    ('named-page-not-looked-in', FOLLOW,
     '    if (found == NULL && root != asker)\n', '    if (false)\n', FOLLOWED),
    ('named-page-by-its-name-not-found', FOLLOW,
     'found = name_names(&ask, root) ? root : named_under(&ask, root);', 'found = named_under(&ask, root);', FOLLOWED),
    ('named-a-frames-frames-not-looked-in', FOLLOW,
     '        Page *in = named_under(ask, c);\n', '        Page *in = NULL;\n', FOLLOWED),
    ('named-shadow-trees-not-looked-in', FOLLOW,
     '        if (!frames_iframe(n))\n            continue;\n        Page *c = frames_child_of',
     '        const os64_html_node_t *top = n;\n        while (top->parent != NULL)\n            top = top->parent;\n'
     '        if (!frames_iframe(n) || top != root)\n            continue;\n        Page *c = frames_child_of', FOLLOWED),
    ('named-unfamiliar-frame-found', FOLLOW,
     '           (p->parent == NULL ||\n            page_may_navigate', '           (true || p->parent == NULL ||\n'
     '            page_may_navigate', FOLLOWED),
    ('named-inserted-frame-not-born', FOLLOW,
     '            c = frames_birth(p, doc, n);\n', '            c = NULL;\n', FOLLOWED),
    ('named-unturned-frame-born', FOLLOW,
     'if (c == NULL && !os64_dom_frame_unturned(yonder_scripts_binding(page_host(p)), n))', 'if (c == NULL)', FOLLOWED),
    ('named-put-back-frame-is-the-old-one', FOLLOW,
     '        if (c != NULL && yonder_frame_removed(c->frame_host)) {', '        if (false) {', FOLLOWED),
    ('named-by-the-birth-name-for-ever', FOLLOW,
     '    if (binding != NULL)\n        return os64_dom_window_name(binding, length);\n', '    (void)binding;\n', FOLLOWED),
    ('named-touched-frame-lost-with-its-scripts', FOLLOW,
     '    if (binding != NULL)\n        return os64_dom_window_name(binding, length);\n',
     '    if (p->frame_host != NULL)\n        return os64_dom_window_name(binding, length);\n', FOLLOWED),
    ('named-own-frame-of-its-origin-sandboxed', FOLLOW,
     '    for (Page *p = target; p != NULL; p = p->parent) {\n        way_origin_t own;\n        frame_js_origin(p, &own);\n'
     '        familiar = familiar ||',
     '    for (Page *p = target; p != NULL && !familiar; p = p->parent) {\n        way_origin_t own;\n'
     '        frame_js_origin(p, &own);\n        familiar = familiar ||', FOLLOWED),
    ('named-context-by-the-attribute', SCRIPTS,
     '    const char *named = document != NULL ? document->name : NULL;\n',
     '    const os64_html_attr_t *now = os64_html_attr(element, "name");\n'
     '    const char *named = now != NULL ? now->value : NULL;\n', FOLLOWED),
    ('named-root-link-stays', FOLLOW,
     '        if (p->parent == NULL && target == p) {', '        if (p->parent == NULL) {', FOLLOWED),
    ('named-pressed-link-stays', YONDER,
     '    if (target != &g.page || (l != NULL && read == NULL)) {', '    if (l != NULL && read == NULL) {', FOLLOWED),
    ('named-root-form-stays', YONDER,
     '    if (p->parent != NULL || target != p) {', '    if (p->parent != NULL) {', FOLLOWED),
    # A NAME NOBODY HAS, AND _blank (aimed_page, windows_aimed): what goes in
    # a window and what in place, whose window it is, who finds it again,
    # and what a person sees of it.
    ('window-taken-with-no-frames-looked-in', FOLLOW,
     '        if (!s_frames_switch)\n            return p;\n        break;', '        break;', FRAMES_OFF),
    ('window-given-a-form-too-large', FOLLOW,
     '               ? WINDOW_FITS\n               : WINDOW_TOO_LARGE;', '               ? WINDOW_FITS\n               : WINDOW_FITS;',
     WINDOWS),
    ('window-form-too-large-escapes-the-sandbox', FOLLOW,
     'if (fit == WINDOW_FITS || (p->sandbox & (WAY_SANDBOX_AUXILIARY | WAY_SANDBOX_PROPAGATES)))',
     'if (fit == WINDOW_FITS)', WINDOWS),
    ('window-form-too-large-unsaid', FOLLOW, '        *too_large = true;\n', '        *too_large = false;\n', WINDOWS),
    ('window-form-too-large-unsaid-as-it-goes', YONDER,
     '    if (request.in_place)\n        status_rest(FORM_TOO_LARGE_FOR_WINDOW);\n', '', WINDOWS),
    ('window-form-too-large-unsaid-by-its-answer', YONDER,
     '    fresh.answers_in_place = g.stream.has_sent && g.stream.sent.in_place;\n', '', WINDOWS),
    ('window-post-asked-for-as-a-get', FOLLOW,
     'request->method == OS64_PAGE_METHOD_POST ? &sent : NULL, door', 'sent.type != NULL ? NULL : &sent, door', WINDOWS),
    ('window-post-hides-its-downgrade', FOLLOW,
     '.downgrade = page_encrypted(c) && os64_streq(request->scheme, "http")', '.downgrade = false', WINDOWS),
    ('window-post-calls-each-a-downgrade', FOLLOW,
     '.downgrade = page_encrypted(c) && os64_streq(request->scheme, "http")', '.downgrade = true', WINDOWS),
    ('window-post-names-the-page-it-hides', FOLLOW,
     '                             .no_referrer = door.noreferrer};', '                             .no_referrer = false};', WINDOWS),
    ('window-post-hides-every-page', FOLLOW,
     '                             .no_referrer = door.noreferrer};', '                             .no_referrer = true};', WINDOWS),
    ('window-post-forgets-its-page-hides', YONDER,
     '    out->no_referrer = (navigate->bits & OWL_NAVIGATE_NO_REFERRER) != 0;\n', '', WINDOWS),
    ('window-post-sends-an-address-it-hides', YONDER,
     'request != NULL && !request->no_referrer && kind != NAV_RELOAD', 'request != NULL && kind != NAV_RELOAD', WINDOWS),
    ('window-post-names-its-hidden-origin', YONDER,
     '            asked.policy = WAY_POLICY_NO_REFERRER;\n', '            ;\n', WINDOWS),
    ('window-post-forgets-it-starts-one-alone', YONDER,
     '        asked.unopened = request != NULL && request->unopened && kind != NAV_RELOAD;\n', '', WINDOWS),
    ('window-post-calls-each-window-alone', YONDER,
     'request.unopened = posts && starts && unopened;', 'request.unopened = posts;', WINDOWS),
    ('window-navigate-is-nobodys-act', YONDER, '    const bool by_person = activated &&', '    const bool by_person = false &&', WINDOWS),
    ('window-form-with-an-opener-says-a-person', YONDER,
     'activated && !(posts && starts && !unopened);', 'activated;', WINDOWS),
    ('window-post-short-of-memory-sent', YONDER,
     '    if (!made || type == NULL || (navigate->body.length != 0 && body == NULL) ||\n',
     '    if (!made || type == NULL ||\n', WINDOWS),
    ('window-form-too-large-names-its-page', FOLLOW,
     '    ask->request.no_referrer = ask->request.in_place && door.noreferrer;\n', '', WINDOWS),
    ('window-form-in-place-hides-by-its-rel', FOLLOW,
     'ask->request.no_referrer = ask->request.in_place && door.noreferrer;',
     'ask->request.no_referrer = door.noreferrer;', WINDOWS),
    ('window-form-too-large-sends-its-frames-address', FOLLOW,
     '((link && door.noreferrer) || f->request.no_referrer)', '(link && door.noreferrer)', WINDOWS),
    ('window-form-too-large-names-its-frame', YONDER,
     '        trip->metadata.policy = WAY_POLICY_NO_REFERRER;\n', '        ;\n', WINDOWS),
    ('window-post-asks-by-its-referrer-alone', YONDER,
     '    out->downgrade = out->downgrade || (navigate->bits & OWL_NAVIGATE_DOWNGRADE) != 0;\n', '', WINDOWS),
    ('window-post-asks-by-its-bit-alone', YONDER,
     'out->downgrade = out->downgrade || (navigate->bits', 'out->downgrade = (navigate->bits', WINDOWS),
    ('window-post-asks-as-a-link', YONDER, '.way = posts ? WAY_ASK_SEND : WAY_ASK_GO', '.way = WAY_ASK_GO', WINDOWS),
    ('window-post-loses-its-fragment', YONDER,
     '    out->has_fragment = made && hash != \'\\0\';\n', '    out->has_fragment = false;\n', WINDOWS),
    ('window-post-loses-its-body', YONDER, '    out->body_len = navigate->body.length;\n', '', WINDOWS),
    ('window-post-loses-its-type', YONDER,
     '    span_text(navigate->type, type, navigate->type.length + 1);\n', '    type[0] = \'\\0\';\n', WINDOWS),
    ('window-given-what-it-cannot-load', FOLLOW, 'url != NULL && window_loads(url)', 'url != NULL', WINDOWS),
    ('window-given-a-forms-code', FOLLOW,
     '    if (request->url == NULL || !window_loads(request->url))\n', '    if (request->url == NULL)\n', FOLLOWED),
    ('window-question-is-asked-of-a-press', YONDER,
     'if (ask->pressed && window_question_pressed(*token))', 'if (false && window_question_pressed(*token))', WINDOWS),
    ('window-question-owed-outlives-a-press', YONDER,
     '    if (g.asker == ASK_WINDOW)\n        bar_answered(true);\n    else\n        window_question_end(LINKS_SAY_YES);',
     '    if (g.asker == ASK_WINDOW)\n        bar_answered(true);', WINDOWS),
    ('window-open-takes-another-contexts', YONDER, '                            .own_only = true, ',
     '                            .own_only = false, ', WINDOWS),
    ('window-link-of-a-frame-reads-its-href', LIBPAGE_RESOLVE, 'framed ? "src" : "href"', 'framed ? "href" : "href"', LIBPAGE),
    ('window-open-not-found-with-popups-off', FOLLOW,
     '(door.door == ADMIT_NAMED && windows_finds(p, door.name))',
     '(door.door == ADMIT_NAMED && windows_finds(p, door.name) && false)', WINDOWS),
    ('window-opened-with-popups-off', FOLLOW,
     '    if (s_popups != LINKS_POPUPS_OFF ||', '    if (true || s_popups != LINKS_POPUPS_OFF ||', FOLLOWED),
    ('window-of-the-page-filed-under-its-context', YONDER,
     '    if (p->parent == NULL)\n        return NULL;\n    const void *context = p->frame_host != NULL',
     '    if (p->parent == NULL)\n        return yonder_scripts_context(page_scripts(p));\n    const void *context = p->frame_host != NULL',
     WINDOWS),
    ('window-of-a-link-outlives-its-frame', YONDER,
     '        os64_dom_context_asked_window(yonder_frame_context(p->frame_host));\n', '        (void)0;\n', WINDOWS),
    ('window-found-by-a-press-stays-behind', YONDER,
     '== LINKS_FOUND && pressed)\n        (void)links_focus(s_links, token);',
     '== LINKS_FOUND && pressed)\n        (void)0;', WINDOWS),
    ('window-found-by-a-script-comes-forward', YONDER,
     '== LINKS_FOUND && pressed)', '== LINKS_FOUND)', WINDOWS),
    ('window-found-by-a-sandboxed-stranger', YONDER,
     '    ask->own_only = ask->own_only || (p->sandbox & WAY_SANDBOX_NAVIGATION) != 0;\n', '', WINDOWS),
    ('window-found-in-place-by-a-sandboxed-stranger', YONDER,
     '.own_only = (p->sandbox & WAY_SANDBOX_NAVIGATION) != 0, .document_origin', '.document_origin', WINDOWS),
    ('window-question-keeps-the-first-address', YONDER,
     '            window_question_readdress(p, *token, ask->address);\n', '            (void)0;\n', WINDOWS),
    ('window-question-answers-before-it-is-seen', YONDER,
     '        window_question_ask(token, g.window_host, up, words);',
     '        { if (up) os64_strcopy(g.qtext, sizeof(g.qtext), words); else window_question_ask(token, g.window_host, up, words); }',
     WINDOWS),
    ('named-found-frame-not-admitted', YONDER, '    (void)frame_join(found);\n', '', FOLLOWED),
    ('target-empty-leaves-the-base', LIBPAGE_CORE,
     "own != NULL && (own[0] != '\\0' || base == NULL) ? own : base;", 'own != NULL ? own : base;', LIBPAGE),
    ('target-broken-markup-is-a-name', LIBPAGE_CORE,
     '    return broken && open ? "_blank" : target;\n', '    (void)open;\n    return target;\n', LIBPAGE),
    # Enter in a frame: the default button's keyed click, which a cancel
    # ends, then the clicked button's own activation (fi_enter's row t3: a
    # click listener puts a submit button before it, and it still submits),
    # and the beforeinput, which a cancel ends.
    ('frame-implicit-no-default-click', YONDER, '        if (button != NULL) {\n            // From the click on,',
     '        if (false) {\n            // From the click on,', CASES),
    ('frame-default-found-again', YONDER,
     '                button_activate(p, node, &hold);\n            activating_let_go(NULL);\n            return;\n        }',
     '                control = os64_page_control_for(page_model(p), in->node);\n            else {\n'
     '                activating_let_go(NULL);\n                return;\n            }\n'
     '            activating_let_go(NULL);\n        }', CASES),
    ('frame-beforeinput-cancel-ignored', YONDER,
     '        if (page_event_in(p, &input, focused, control_types()) || !input_holds(&hold))\n            return true;',
     '        if ((page_event_in(p, &input, focused, control_types()) && false) || !input_holds(&hold))\n'
     '            return true;', CASES),
    ('frame-door-scripting-only', FRAMES,
     '        if (names == 0 || !frame_runs_own_scripts(c, c->sandbox) || c->load != NULL',
     '        if (names == 0 || !c->scripting || c->load != NULL', CASES),
    # The activation notification and consumption across the page's
    # windows, as Chrome 159 has them (CLICK-3, fi_user_activation): the
    # windows above the one the input reached, the same-origin ones and no
    # others, a frame with no host notifying its same-origin windows, every window's
    # transient activation used up together, a modifier alone activating
    # nothing, and each binding asking its own host.
    ('ua-notify-no-ancestors', SCRIPTS,
     '    if (s->context != NULL)\n        for (os64_dom_context_t *c = os64_dom_context_parent(s->context);',
     '    if (false)\n        for (os64_dom_context_t *c = os64_dom_context_parent(s->context);', CASES),
    ('ua-notify-no-same-origin', SCRIPTS,
     '        if (f->state == FRAME_LIVE && f->own != NULL && way_origin_same(&f->own->origin, origin))',
     '        if (f->state == FRAME_LIVE && f->own != NULL && false)', CASES),
    ('ua-notify-any-origin', SCRIPTS,
     '        if (f->state == FRAME_LIVE && f->own != NULL && way_origin_same(&f->own->origin, origin))',
     '        if (f->state == FRAME_LIVE && f->own != NULL)', CASES),
    ('ua-hostless-frame-alone', FRAMES,
     '    if (c->frame_host == NULL || !yonder_frame_serves(c->frame_host)) {\n        way_origin_t origin;',
     '    if (false) {\n        way_origin_t origin;', CASES),
    ('ua-consume-one-host', SCRIPTS,
     '    t->activated_us = -1;\n    for (struct yonder_frame *f = t->frames; f != NULL; f = f->next)\n'
     '        if (f->own != NULL)\n            f->own->activated_us = -1;',
     '    (void)t;', CASES),
    ('ua-modifiers-activate', SCRIPTS,
     '{"Escape", "Shift", "Control", "Alt", "AltGraph", "Meta", "CapsLock"}', '{"Escape"}', CASES),
    ('ua-no-provider', SCRIPTS,
     '    os64_dom_set_user_activation(s->dom, &(os64_dom_user_activation_t){',
     '    if (false) os64_dom_set_user_activation(s->dom, &(os64_dom_user_activation_t){', CASES),
    # A press at a frame's control its fieldset disables is a disabled
    # press, with the frame's scripts and without (fi_fieldset_press).
    ('frame-press-attribute-only', POINTER,
     '            if (fw->w->hidden || pointer_disabled_at(c, n) || element_at_in(c, x, y) != node)',
     '            if (fw->w->hidden || os64_html_attr(n, "disabled") || element_at_in(c, x, y) != node)', CASES),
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

print(f'\nframes input mutants: {len(caught)} caught, {len(missed)} missed, {len(unbuilt)} did not build')
if missed:
    print('missed: ' + ', '.join(missed))
if unbuilt:
    print('did not build: ' + ', '.join(unbuilt))
sys.exit(1 if missed or unbuilt else 0)
