#!/usr/bin/env python3
"""One deliberate break at a time to a frame's motion (IFRAME.md F.8, its
as-built paragraph, and F.9.7's forced paints and paint line), against the
scripted-page host's frames motion cases, or the page on screen's own cases
or the frames' paint cases where a mutant names those: a mutant is CAUGHT
when they fail, and MISSED when they pass, which means a test is missing
and gets written. A build failure is neither.

The shape is test_yonder_frame_scripts_mutants.py's: each mutant is applied
to the worktree's copy of its file, its cases are run (the frames switch on
and YONDER_FRAMES_ONLY=motion for most, which runs them alone), and the file is put back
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
parser.add_argument('--logs', type=pathlib.Path, default=pathlib.Path('/tmp/yonder-frames-motion-mutants'))
parser.add_argument('--only', help='run the mutants whose name contains this')
args = parser.parse_args()
root = pathlib.Path(__file__).resolve().parent.parent
args.logs.mkdir(parents=True, exist_ok=True)

SCRIPTS = 'userland/apps/yonder/scripts.c'
YONDER = 'userland/apps/yonder/yonder.c'
FLOW = 'userland/libflow/flow.c'
CASES = 'YONDER_FRAMES=on YONDER_FRAMES_ONLY=motion bash tools/test_yonder_scripts_host.sh'
# The page on screen's own cases (tick_forced_cases among them) are the
# suite's, run with frames off; the record's paint line is the frames'
# paint cases'.
ROOT = 'YONDER_FRAMES=off bash tools/test_yonder_scripts_host.sh'
PAINT = 'YONDER_FRAMES=on YONDER_FRAMES_ONLY=paint bash tools/test_yonder_scripts_host.sh'

# (name, file, old, new, harness). Each breaks one rule a frame's motion
# keeps; none supplies a replacement expectation.
mutants = [
    # A frame's layout reads its member's script effects.
    ('frame-effects-read-the-root', YONDER,
     '    return yonder_scripts_effects(p != NULL ? page_host(p) : NULL, node, out);',
     '    return yonder_scripts_effects(p != NULL ? page_scripts(p) : NULL, node, out);', CASES),
    # A frame's tree is followed by its member.
    ('frame-tree-told-to-the-root', YONDER,
     '    yonder_scripts_tree_made(page_host(p), tree);',
     '    yonder_scripts_tree_made(page_scripts(p), tree);', CASES),
    ('member-trees-not-followed', SCRIPTS,
     '    TreeMarks *m = s->frame != NULL ? member_marks(s) : &s->marks;',
     '    TreeMarks *m = s->frame != NULL ? ((void)member_marks, (TreeMarks *)NULL) : &s->marks;', CASES),
    # A member's tree with no entry is followed by none of the member's later
    # trees, and what its binding held goes when the member is freed.
    ('refused-entry-then-a-later-one', SCRIPTS,
     '    if (k == NULL || m->refused_in != NULL)\n        return NULL;',
     '    if (k == NULL)\n        return NULL;', CASES),
    ('refused-member-never-releases', SCRIPTS,
     '        os64_dom_effects_release(m->refused_dom, UINT64_MAX);\n        k->members_refused--;',
     '        k->members_refused--;', CASES),
    # The settings a frame's layout was made under owe it a layout when one moves.
    ('settings-stamp-without-animations', YONDER,
     '(s_animations ? LS_ANIMATIONS : 0)', '(s_animations ? 0 : 0)', CASES),
    ('settings-stamp-without-positioning', YONDER,
     '(s_env.static_only ? LS_STATIC : 0)', '(s_env.static_only ? 0 : 0)', CASES),
    # A tick's group bounds are worked in storage the tree keeps.
    ('tick-group-bounds-made-each-tick', FLOW,
     '    if (n > tree->tick_bounds_cap) {',
     '    if (n > 0) {', CASES),
    # A binding whose trees have all gone holds back nothing in its cluster.
    ('empty-marks-hold-the-cluster', SCRIPTS,
     '        os64_dom_effects_release(dom, oldest);',
     '        os64_dom_effects_release(dom, oldest == UINT64_MAX ? os64_dom_effects_mark(dom) : oldest);', CASES),
    # A frame's Web Animations update step runs in the root's display frames.
    ('frames-web-animations-skipped', YONDER,
     '    if (framing && frames_web_animations(clock, frame_us, &rendering))',
     '    if (framing && false && frames_web_animations(clock, frame_us, &rendering))', CASES),
    ('member-web-animations-refused', SCRIPTS,
     '    os64_memset(out, 0, sizeof(*out));\n    if (s != NULL) {\n        s->written = 0;\n'
     '        s->task_address = NULL;\n        s->task_us = -1;\n    }\n'
     '    if (s == NULL || s->dead || !os64_dom_web_animations_update(',
     '    os64_memset(out, 0, sizeof(*out));\n    if (member_refused(s))\n        return false;\n'
     '    if (s != NULL) {\n        s->written = 0;\n'
     '        s->task_address = NULL;\n        s->task_us = -1;\n    }\n'
     '    if (s == NULL || s->dead || !os64_dom_web_animations_update(', CASES),
    # A frame's running animations keep the display's frames coming.
    ('frames-step-not-asked-for', YONDER,
     '        if (stepped < due)\n            due = stepped;\n    }\n    return due;',
     '    }\n    return due;', CASES),
    # A frame's document reads its own CSS animations.
    ('member-css-animations-root-only', SCRIPTS,
     '    if (s->options.css_animations.count != NULL)',
     '    if (root && s->options.css_animations.count != NULL)', CASES),
    ('member-css-animations-the-roots', SCRIPTS,
     '    if (m->options.css_animations.opaque == page)\n        m->options.css_animations.opaque = doc;\n',
     '', CASES),
    ('frame-css-animations-none', YONDER,
     '    if (p == NULL || (p != &g.page && p->parent == NULL))\n        return NULL;\n',
     '    if (p == NULL || p != &g.page)\n        return NULL;\n', CASES),
    # A frame is laid out with a timeline of its own, which goes with its
    # document.
    ('frame-laid-out-without-timeline', YONDER,
     '    page_timeline(c);\n    // Its first layout owes the view step too',
     '    // Its first layout owes the view step too', CASES),
    ('frame-timeline-kept-across-documents', YONDER,
     '    frame_tree_drop(c);\n    flow_timeline_free(c->timeline);\n    c->timeline = NULL;\n',
     '    frame_tree_drop(c);\n', CASES),
    # A root's list holds its frames with motion to show, and no others.
    ('list-joined-whatever-the-layout', YONDER,
     '    frame_moving_set(c, flow_motion_pending(c->tree));',
     '    frame_moving_set(c, true);', CASES),
    ('list-kept-past-the-tree', YONDER,
     '    c->tree = NULL;\n    frame_moving_set(c, false);\n',
     '    c->tree = NULL;\n', CASES),
    ('list-leave-unlinks-nothing', YONDER,
     '        if (*at == c)\n            *at = c->moving_next;\n',
     '', CASES),
    ('list-left-behind-in-a-move', YONDER,
     '    to->frames_moving = from->frames_moving;\n',
     '', CASES),
    # A frame leaving the list owes its animations nothing.
    ('list-left-still-painting', YONDER,
     '        c->motion.layout.painting = c->motion.tick.painting = false;\n',
     '', CASES),
    # The frames' motion runs in the display's frames, and asks for them.
    ('frames-motion-not-run', YONDER,
     '        tick_page(animation_time_ms(), true);\n    frames_motion(now);\n',
     '        tick_page(animation_time_ms(), true);\n    (void)frames_motion;\n', CASES),
    ('frames-motion-not-asked-for', YONDER,
     '    if ((next = frames_motion_next()) < due)\n        due = next;\n',
     '', CASES),
    # A frame that cannot be seen is not ticked and asks for nothing.
    ('hidden-frame-ticked', YONDER,
     '        if (put_off != NULL || !frame_place(c) || c->place.came_in)\n            continue;\n',
     '        if (put_off != NULL)\n            continue;\n', CASES),
    # A frame come into view is not ticked as a frame in the display frame
    # whose paint brought it in.
    ('came-in-ticked-as-a-frame', YONDER,
     '        if (put_off != NULL || !frame_place(c) || c->place.came_in)\n            continue;\n',
     '        if (put_off != NULL || !frame_place(c))\n            continue;\n', CASES),
    ('hidden-frame-asks', YONDER,
     '        if (!frame_place(c))\n            continue;\n        if (motion_finish_due(c))\n            return 0;',
     '        if (motion_finish_due(c))\n            return 0;', CASES),
    # A moving frame's place is judged again only when the stamp moved, and
    # the stamp moves with the boxes' moves and the scrolls.
    ('place-judged-every-time', YONDER,
     '    if (pl->judged && place_stamp_same(&pl->at, &now))\n        return pl->shown;\n',
     '    (void)place_stamp_same;\n', CASES),
    ('place-stamp-misses-ticks', YONDER,
     '    return a->trees == b->trees && a->ticks == b->ticks && a->scrolls == b->scrolls',
     '    return a->trees == b->trees && a->scrolls == b->scrolls', CASES),
    ('place-stamp-misses-the-scroll', YONDER,
     'a->sx == b->sx && a->sy == b->sy && a->w',
     'a->sx == b->sx && a->w', CASES),
    ('frame-tick-moves-nothing-inside', YONDER,
     '        frame_forms_moved(c);\n        if (c->first_child != NULL)\n            s_ticks_moved++;\n'
     '    }\n    c->motion.tick.had = true;',
     '        frame_forms_moved(c);\n    }\n    c->motion.tick.had = true;', CASES),
    # Whatever moves a frame's boxes without a layout owes its controls a
    # place (frame_forms_moved), and only while a frame has controls.
    ('frame-tick-places-no-controls', YONDER,
     '    if (moved) {\n        frame_forms_moved(c);\n        if (c->first_child != NULL)\n'
     '            s_ticks_moved++;\n    }\n    c->motion.tick.had = true;',
     '    if (moved) {\n        if (c->first_child != NULL)\n'
     '            s_ticks_moved++;\n    }\n    c->motion.tick.had = true;', CASES),
    ('came-in-places-no-controls', YONDER,
     '            frame_forms_moved(c);\n            if (c->first_child != NULL)\n                s_ticks_moved++;\n'
     '        }\n    }\n}',
     '            if (c->first_child != NULL)\n                s_ticks_moved++;\n'
     '        }\n    }\n}', CASES),
    ('root-tick-places-nothing', YONDER,
     '    if (moved) {\n        forms_place();\n        s_ticks_moved++;',
     '    if (moved) {\n        s_ticks_moved++;', CASES),
    ('controls-owed-without-controls', YONDER,
     '    if (g.page.frames_with_controls > 0 && page_root(c) == &g.page) {\n        c->fw_place_owed = true;',
     '    if (page_root(c) == &g.page) {\n        c->fw_place_owed = true;', CASES),
    # A frame's tick marks where it shows, and nothing else.
    ('frame-tick-marks-the-window', YONDER,
     '        frame_place_mark(c, &meet);\n    s_tick_marking = false;',
     '        mark_whole(WHOLE_FRAME, false);\n    s_tick_marking = false;', CASES),
    # The clock: read once for the display frame's motion, not at each tick.
    ('frames-clock-read-each-tick', YONDER,
     '        spent += frame_animations_tick(c, sample, now);\n',
     '        spent += frame_animations_tick(c, sample, now);\n        (void)os64_micros();\n', CASES),
    # The budget, on the counter, and its rotation.
    ('frames-budget-ignored', YONDER,
     '        if (began && spent >= (uint64_t)FRAMES_TICK_BUDGET_MS * s_counter_per_ms) {',
     '        if (false) {', CASES),
    ('frames-budget-not-spent', YONDER,
     '        spent += frame_animations_tick(c, sample, now);\n',
     '        (void)frame_animations_tick(c, sample, now);\n', CASES),
    ('frames-budget-no-rotation', YONDER,
     '    if (put_off != NULL)\n        frames_motion_rotate(&g.page, put_off);\n',
     '    (void)frames_motion_rotate;\n', CASES),
    # A frame's tick is its frame, its paint added; the paint is charged to
    # the frames that moved.
    ('frame-tick-not-a-frame', YONDER,
     '    c->motion.tick.had = true;\n    c->motion.tick.painting = true;\n',
     '    c->motion.tick.had = true;\n', CASES),
    ('frames-paint-not-charged', YONDER,
     '        motion_frame_painted(&c->motion.layout, ended, paint_us);\n'
     '        motion_frame_painted(&c->motion.tick, ended, paint_us);\n',
     '', CASES),
    # A frame's pause is said on the root's record.
    ('frames-pause-not-said', YONDER,
     '    frames_pause_said();\n    if (motion_finish_owed',
     '    (void)frames_pause_said;\n    if (motion_finish_owed', CASES),
    # A frame's layout for its animations is the walk's, and their frame.
    ('motion-layout-not-owed', YONDER,
     'c->frame_owed || c->motion_owed || c->frame_laid_at',
     'c->frame_owed || c->frame_laid_at', CASES),
    ('motion-layout-unrecorded', YONDER,
     '    bool for_motion = c->motion_owed && !c->motion_owed_finish;',
     '    bool for_motion = false;', CASES),
    ('motion-owed-still-due', YONDER,
     '|| motion_unpainted(p) ||\n        p->motion_owed)\n        return YONDER_NEVER;\n    // The rule first',
     '|| motion_unpainted(p))\n        return YONDER_NEVER;\n    // The rule first', CASES),
    ('frame-tick-refused-not-laid', YONDER,
     '        frame_motion_owe(c, LAID_FOR_TICK, now);\n        return own;\n    }\n    if (moved) {\n        frame_forms_moved(c);',
     '        return own;\n    }\n    if (moved) {\n        frame_forms_moved(c);', CASES),
    # A frame come into view is brought to now before the paint.
    ('frames-came-in-not-ticked', YONDER,
     '    frames_ticks_before_paint();\n    const os64_gui_rect_t v = g.view.bounds;',
     '    (void)frames_ticks_before_paint;\n    const os64_gui_rect_t v = g.view.bounds;', CASES),
    # Each page is charged its own work and the paint, measured, which they
    # share (s_motion, motion_paint_counted, motion_painted).
    ('paint-not-measured', YONDER,
     '    s_motion.paint += ticks;',
     '    (void)ticks;', CASES),
    ('paint-carried-to-the-next-motion', YONDER,
     '    s_motion.paint = 0;',
     '', CASES),
    ('own-work-not-charged', YONDER,
     '    f->us = counter_us(f->own) + paint_us;',
     '    f->us = paint_us;', CASES),
    ('frame-layout-own-not-counted', YONDER,
     '            motion_own(f, c->laid_ticks + c->motion_carried);',
     '            motion_own(f, c->motion_carried);', CASES),
    # A tick not taken is charged to the layout standing in for it
    # (motion_carried), the page's and a frame's.
    ('frame-tick-not-carried', YONDER,
     '        c->motion_carried = own;\n        frame_motion_owe(c, LAID_FOR_TICK, now);',
     '        frame_motion_owe(c, LAID_FOR_TICK, now);', CASES),
    ('root-tick-not-carried', YONDER,
     '        g.page.motion_carried = cost_so_far(PS_TICKS) - own_from;',
     '        g.page.motion_carried = 0;', CASES),
    ('frame-tick-own-not-counted', YONDER,
     '    motion_own(&c->motion.tick, own);\n    s_frames_ticked++;',
     '    motion_own(&c->motion.tick, 0);\n    s_frames_ticked++;', CASES),
    ('root-tick-own-not-counted', YONDER,
     '        motion_own(&g.page.motion.tick, cost_so_far(PS_TICKS) - own_from);',
     '        motion_own(&g.page.motion.tick, 0);', CASES),
    ('display-motion-never-ends', YONDER,
     '    bool began = s_motion.on;\n    s_motion.on = false;\n',
     '    bool began = s_motion.on;\n', CASES),
    # A frame is judged by its own quickest layout before its first frame.
    ('frame-judged-by-the-roots-layout', YONDER,
     '    return p->motion.layout.had ? p->motion.layout.us : counter_us(p->least_ticks);',
     '    return p->motion.layout.had ? p->motion.layout.us : counter_us(page_root(p)->least_ticks);', CASES),
    ('frame-layout-time-not-kept', YONDER,
     '    p->laid_ticks = cost_layout_ticks() - own_from;',
     '    (void)own_from;\n    p->laid_ticks = 0;', CASES),
    # A refused layout holds the layouts' half still, is said, is no frame,
    # and leaves no tick owing a layout.
    ('refused-layout-still-due', YONDER,
     '    if (cost_us > (uint64_t)MOTION_COST_MS * 1000 || motion_refused(p))\n        return YONDER_NEVER;',
     '    if (cost_us > (uint64_t)MOTION_COST_MS * 1000)\n        return YONDER_NEVER;', CASES),
    ('refused-pause-not-said', YONDER,
     '    bool refused = motion_refused(p);',
     '    bool refused = false;', CASES),
    ('refused-layout-a-frame', YONDER,
     '        if (laid || c->motion_owed_tick) {',
     '        if (true) {', CASES),
    ('refused-tick-owes-a-layout', YONDER,
     '        if (motion_cost_us(c) > (uint64_t)MOTION_COST_MS * 1000 || motion_refused(c)) {',
     '        if (motion_cost_us(c) > (uint64_t)MOTION_COST_MS * 1000) {', CASES),
    # Backstop: nothing owes a layout while a refusal holds, so this is
    # expected to be equivalent.
    ('refusal-return-keeps-owed', YONDER,
     '        c->motion_owed = c->motion_owed_tick = c->motion_owed_finish = false;\n        c->motion_carried = 0;\n        return;\n    }',
     '        c->motion_carried = 0;\n        return;\n    }', CASES),
    ('owed-layout-keeps-its-old-time', YONDER,
     '        if (c->motion_owed) {\n            c->motion_owed_at = now;\n            continue;\n        }\n',
     '        if (c->motion_owed)\n            continue;\n', CASES),
    # The costs are compared before a tree is walked, and the frames are
    # asked once each.
    ('pause-walks-before-the-compare', YONDER,
     '    if (!lay_may && !tick_may && !ended)\n        return MOTION_SAYS_NOTHING;\n    bool lay_owed',
     '    bool walked = flow_motion_pending_in(p->tree, false);\n    if (!walked && !lay_may && !tick_may && !ended)\n'
     '        return MOTION_SAYS_NOTHING;\n    bool lay_owed', CASES),
    ('loop-asks-each-frame-twice', YONDER,
     '        uint64_t asked = yonder_frame_rendering_next(c->frame_host, &stepped);\n        if (asked < due)',
     '        uint64_t asked = yonder_frame_rendering_next(c->frame_host, &stepped);\n'
     '        (void)yonder_frame_rendering_next(c->frame_host, &stepped);\n        if (asked < due)', CASES),
    ('callbacks-always-walk-again', YONDER,
     '    } else if (!r->asked || r->ran || r->freed != s_frames_freed) {',
     '    } else {', CASES),
    ('step-script-not-told', YONDER,
     '    r->ran = r->ran || ran;\n',
     '', CASES),
    ('root-callbacks-not-told', YONDER,
     '            rendering.ran = true;\n',
     '', CASES),
    # Expected to be equivalent: a frame Page is freed between the two parts
    # only by a script, which already asks for the walk again.
    ('callbacks-walk-kept-after-a-free', YONDER,
     '    } else if (!r->asked || r->ran || r->freed != s_frames_freed) {',
     '    } else if (!r->asked || r->ran) {', CASES),
    # What strikes a moving frame's place.
    ('tree-drop-strikes-nothing', YONDER,
     '    input_treeless(c);\n    s_places_struck++;\n',
     '    input_treeless(c);\n', CASES),
    ('going-strikes-nothing', YONDER,
     '        s_places_struck++;\n        input_going(c);',
     '        input_going(c);', CASES),
    ('place-ignores-a-going-frame-above', YONDER,
     'k->parent->tree != NULL && !k->frame_going ?',
     'k->parent->tree != NULL ?', CASES),
    ('place-stamp-misses-struck', YONDER,
     ' && a->struck == b->struck &&',
     ' &&', CASES),
    # No case reaches the reclaim retry for a frame: it takes a frame's
    # layout coming back incomplete (the text engine's budget spent), which
    # the host stages only for the page on screen; reported. For the same
    # reason no case and no mutant reaches the rest of what that retry
    # owes a frame (frame_tree_goes from the reclaim: its widgets' place,
    # hidden when the retry is refused, its pointer states, its box
    # marked); this one keeps all of that and strikes nothing.
    ('reclaim-retry-strikes-nothing', YONDER,
     '        if (reclaim->parent != NULL)\n            frame_tree_goes(reclaim);\n'
     '        else\n            s_places_struck++;\n',
     '        if (reclaim->parent != NULL) {\n            frames_mark(reclaim, NULL);\n'
     '            input_treeless(reclaim);\n            frame_forms_moved(reclaim);\n        }\n', CASES),
    # Expected to be equivalent: a frame past FRAME_PAINT_DEPTH has no
    # layout, so no tree, and is never judged this far.
    ('place-past-the-depth', YONDER,
     '        if (b == NULL || pl->depth == FRAME_PAINT_DEPTH) {',
     '        if (b == NULL) {', CASES),
    # A frame the painter does not draw for its box's visibility, or a
    # frame's above it, is not shown.
    ('hidden-frame-is-shown', YONDER,
     '        if (b == NULL || !yonder_box_visible(b))\n            return CLIMB_NONE;',
     '        if (b == NULL)\n            return CLIMB_NONE;', CASES),
    # No tick changes `visibility`: it inherits, so it is outside the tick
    # set, and an animation of it is the page's layout, which gives a tree
    # and moves the place stamp. Ticked in place, it would move no stamp.
    ('visibility-ticks-in-place', 'userland/libflow/motion.c',
     '    case GARB_BORDER_LEFT_COLOR: case GARB_BOX_SHADOW:\n        return true;',
     '    case GARB_BORDER_LEFT_COLOR: case GARB_BOX_SHADOW: case GARB_VISIBILITY:\n        return true;', CASES),
    # A tick not taken as a frame comes in asks for nothing.
    ('came-in-refused-owes', YONDER,
     '            flow_motion_tick(c->tree, now, page_scroll(c), NULL, NULL, &moved) && moved) {\n',
     '            !flow_motion_tick(c->tree, now, page_scroll(c), NULL, NULL, &moved))\n'
     '            frame_motion_owe(c, LAID_FOR_TICK, now);\n        else if (moved) {\n', CASES),
    # The scrolls that move a place.
    ('frame-scroll-moves-no-scroll', YONDER,
     '    c->frame_scroll = to;\n    s_scrolls_moved++;\n',
     '    c->frame_scroll = to;\n', CASES),
    ('reveal-moves-no-scroll', YONDER,
     '        flow_scroll_reveal(t, b);\n        s_scrolls_moved++;\n',
     '        flow_scroll_reveal(t, b);\n', CASES),
    ('script-scroll-moves-no-scroll', YONDER,
     '    if (now.x != was.x || now.y != was.y) {\n        s_scrolls_moved++;\n        if (p == &g.page)',
     '    if (now.x != was.x || now.y != was.y) {\n        if (p == &g.page)', CASES),
    ('wheel-moves-no-scroll', YONDER,
     '        if (now.x != was.x || now.y != was.y) {\n            s_scrolls_moved++;\n'
     '            if (flow_scroller(t, i)->pseudo == 0)',
     '        if (now.x != was.x || now.y != was.y) {\n'
     '            if (flow_scroller(t, i)->pseudo == 0)', CASES),
    ('place-stamp-misses-the-size', YONDER,
     ' && a->w == b->w && a->h == b->h && a->fs == b->fs;',
     ' && a->fs == b->fs;', CASES),
    ('place-stamp-misses-full-screen', YONDER,
     ' && a->h == b->h && a->fs == b->fs;',
     ' && a->h == b->h;', CASES),
    # Through two levels, and through a group.
    ('place-mark-misses-frame-scroll', YONDER,
     '        x0 -= k->frame_scroll.x, x1 -= k->frame_scroll.x;\n        y0 -= k->frame_scroll.y, y1 -= k->frame_scroll.y;\n',
     '', CASES),
    ('place-through-a-group-bare', YONDER,
     '        if (damage_unbounded(b)) {\n            pl->whole = true;',
     '        if (false) {\n            pl->whole = true;', CASES),
    # What a frame's motion forgets.
    ('new-document-keeps-the-motion', YONDER,
     '    c->motion = (Motion){0};\n    c->motion_pause[0]',
     '    c->motion_pause[0]', CASES),
    ('list-leave-keeps-the-ask', YONDER,
     '        c->motion_owed = c->motion_owed_tick = c->motion_owed_finish = false;\n        c->motion_carried = 0;\n        c->motion.layout.painting',
     '        c->motion_carried = 0;\n        c->motion.layout.painting', CASES),
    # Expected to be equivalent: a new document's first layout sets it
    # before anything reads it.
    ('new-document-keeps-the-layout-time', YONDER,
     '    c->laid_ticks = c->least_ticks = 0;\n',
     '    c->least_ticks = 0;\n', CASES),
    # A paint something else forced whole is no animation's cost (F.9.7,
    # whole_forced), the frames' and the root's.
    ('forced-paint-charged', YONDER,
     '    uint64_t paint_us = began && !s_motion.forced ? counter_us(s_motion.paint) : 0;',
     '    uint64_t paint_us = began ? counter_us(s_motion.paint) : 0;', CASES),
    ('forced-paint-charged-root', YONDER,
     '    uint64_t paint_us = began && !s_motion.forced ? counter_us(s_motion.paint) : 0;',
     '    uint64_t paint_us = began ? counter_us(s_motion.paint) : 0;', ROOT),
    ('forced-not-carried-to-the-motion', YONDER,
     '    s_motion.forced = s_motion.forced || forced;',
     '    (void)forced;', CASES),
    ('forced-not-taken-at-the-mark', YONDER,
     '    else\n        s_whole_forced = true;',
     '', CASES),
    # Charged wins (whole_take, mark_whole): an OR of the charged, not of
    # the forced.
    ('forced-wins', YONDER,
     '    bool forced = s_whole_forced && !s_whole_charged;',
     '    bool forced = s_whole_forced;', CASES),
    ('forced-wins-root', YONDER,
     '    bool forced = s_whole_forced && !s_whole_charged;',
     '    bool forced = s_whole_forced;', ROOT),
    ('charged-kept-into-the-next-paint', YONDER,
     '    s_whole_forced = s_whole_charged = false;\n    return forced;',
     '    s_whole_forced = false;\n    return forced;', CASES),
    # The provenance is the work's, carried (s_motion_work): read at the
    # mark, set where the work begins, put back where it ends.
    ('work-not-read-at-the-mark', YONDER,
     '    if (s_motion_work || !whole_forced(by))',
     '    if (!whole_forced(by))', CASES),
    ('work-flag-never-set', YONDER,
     '        s_motion_work_found_whole = os64_ui_dirty_covers(&g.ui, g.view.bounds);\n    s_motion_work = true;',
     '        s_motion_work_found_whole = os64_ui_dirty_covers(&g.ui, g.view.bounds);', CASES),
    ('work-flag-never-put-back', YONDER,
     '        s_whole_charged = true;\n    s_motion_work = was;',
     '        s_whole_charged = true;', CASES),
    ('work-flag-never-put-back-root', YONDER,
     '        s_whole_charged = true;\n    s_motion_work = was;',
     '        s_whole_charged = true;', ROOT),
    ('work-flag-cleared-not-restored', YONDER,
     '        s_whole_charged = true;\n    s_motion_work = was;',
     '        s_whole_charged = true;\n    s_motion_work = false;', CASES),
    # Each site's carry.
    ('motion-tick-not-work', YONDER,
     '    bool was = motion_work_begin();\n    uint64_t now = yonder_now_ms();',
     '    bool was = s_motion_work;\n    uint64_t now = yonder_now_ms();', CASES),
    ('tick-page-not-work', YONDER,
     '    bool was = motion_work_begin();\n    tick_page_run(now, frame);',
     '    bool was = s_motion_work;\n    tick_page_run(now, frame);', CASES),
    ('frame-motion-layout-not-work', YONDER,
     '    if (!c->motion_owed && (c->tree == NULL || c->parent->motion_tree_given <= c->frame_motion_seen)) {',
     '    if (c->tree == NULL || c->parent->motion_tree_given <= c->frame_motion_seen) {', CASES),
    ('frame-resize-not-work', YONDER,
     '    if (!c->motion_owed && (c->tree == NULL || c->parent->motion_tree_given <= c->frame_motion_seen)) {',
     '    if (!c->motion_owed) {', CASES),
    # A document's first layout is its arrival's, never its parent's
    # animation's, and a frame with a tree answers its parent's provenance
    # in a field of its own wherever it looks at its box (Codex 4853069305).
    ('first-layout-on-the-parents-account', YONDER,
     '    if (!c->motion_owed && (c->tree == NULL || c->parent->motion_tree_given <= c->frame_motion_seen)) {',
     '    if (!c->motion_owed && c->parent->motion_tree_given <= c->frame_motion_seen) {', CASES),
    ('seen-not-taken-at-a-layout', YONDER,
     '    c->frame_motion_seen = c->parent->motion_tree_given;\n    c->frame_paint_cache_refused = false;',
     '    c->frame_paint_cache_refused = false;', CASES),
    ('seen-not-taken-at-a-look', YONDER,
     '        c->frame_parent_tree = c->parent->tree_given;\n        c->frame_motion_seen = c->parent->motion_tree_given;\n'
     '        frame_restage_stalled(c);',
     '        c->frame_parent_tree = c->parent->tree_given;\n        frame_restage_stalled(c);', CASES),
    ('seen-not-taken-at-a-refusal', YONDER,
     '        c->frame_motion_seen = c->parent->motion_tree_given;\n        frames_restage_inside(c);',
     '        frames_restage_inside(c);', CASES),
    ('tree-given-by-work-not-kept', YONDER,
     '    if (s_motion_work)\n        p->motion_tree_given = p->tree_given;',
     '', CASES),
    ('tree-given-always-the-work', YONDER,
     '    if (s_motion_work)\n        p->motion_tree_given = p->tree_given;',
     '    p->motion_tree_given = p->tree_given;', CASES),
    ('work-end-sees-no-whole', YONDER,
     '    if (!was && !s_motion_work_found_whole && os64_ui_dirty_covers(&g.ui, g.view.bounds))',
     '    if (false)', ROOT),
    ('work-end-charges-a-whole-found', YONDER,
     '    if (!was && !s_motion_work_found_whole && os64_ui_dirty_covers(&g.ui, g.view.bounds))',
     '    if (!was && os64_ui_dirty_covers(&g.ui, g.view.bounds))', ROOT),
    ('backdrop-widening-not-charged', YONDER,
     '            os64_rect_intersect(at, v, &in) && in.w == v.w && in.h == v.h)\n            s_whole_charged = true;',
     '            os64_rect_intersect(at, v, &in) && in.w == v.w && in.h == v.h)\n            (void)0;', CASES),
    ('backdrop-widening-not-charged-root', YONDER,
     '            os64_rect_intersect(at, v, &in) && in.w == v.w && in.h == v.h)\n            s_whole_charged = true;',
     '            os64_rect_intersect(at, v, &in) && in.w == v.w && in.h == v.h)\n            (void)0;', ROOT),
    ('backdrop-any-reach-charged', YONDER,
     '        if ((wide.x != page.x || wide.y != page.y || wide.w != page.w || wide.h != page.h) &&\n'
     '            os64_rect_intersect(at, v, &in) && in.w == v.w && in.h == v.h)',
     '        if (os64_rect_intersect(at, v, &in))', CASES),
    ('forced-kept-into-the-next-frame', YONDER,
     '    s_motion.on = true;\n    s_motion.forced = false;',
     '    s_motion.on = true;', CASES),
    # A reach that covers the view without growing charges nothing (the
    # change declined for Codex 4851971518), and the display frame after a
    # forced one, nothing forcing it, is charged.
    ('reach-covering-the-view-charged-root', YONDER,
     '        if ((wide.x != page.x || wide.y != page.y || wide.w != page.w || wide.h != page.h) &&\n'
     '            os64_rect_intersect(at, v, &in) && in.w == v.w && in.h == v.h)',
     '        if (os64_rect_intersect(at, v, &in) && in.w == v.w && in.h == v.h)', ROOT),
    ('forced-kept-into-the-next-frame-root', YONDER,
     '    s_motion.on = true;\n    s_motion.forced = false;',
     '    s_motion.on = true;', ROOT),
    ('forced-kept-into-the-next-paint-root', YONDER,
     '    s_whole_forced = s_whole_charged = false;\n    return forced;',
     '    s_whole_charged = false;\n    return forced;', ROOT),
    # The paint's scratch is let go after the paint's measure
    # (scratch_let_go), never inside it, and never forgotten.
    ('scratch-let-go-inside-the-paint', YONDER,
     "    // What sat idle is let go after the paint's measure (scratch_let_go).\n    s_scratch_paints++;",
     '    yonder_scratch_paint_end(g.paint_scratch);', ROOT),
    ('scratch-let-go-inside-the-measure', YONDER,
     '    bool forced = paint();\n    motion_paint_counted(counter_since(counter(), painted_from), forced);\n'
     '    scratch_let_go();',
     '    bool forced = paint();\n    scratch_let_go();\n'
     '    motion_paint_counted(counter_since(counter(), painted_from), forced);', ROOT),
    ('scratch-never-let-go', YONDER,
     '    motion_paint_counted(counter_since(counter(), painted_from), forced);\n    scratch_let_go();',
     '    motion_paint_counted(counter_since(counter(), painted_from), forced);\n    (void)scratch_let_go;', ROOT),
    # The three that grew from parts stay charged.
    ('parts-forced', YONDER,
     '    case WHOLE_PARTS:\n    case WHOLE_REFUSED:\n    case WHOLE_BIG_PART:\n',
     '    case WHOLE_PARTS:\n        return true;\n    case WHOLE_REFUSED:\n    case WHOLE_BIG_PART:\n',
     CASES),
    ('refused-forced', YONDER,
     '    case WHOLE_REFUSED:\n    case WHOLE_BIG_PART:\n',
     '    case WHOLE_REFUSED:\n        return true;\n    case WHOLE_BIG_PART:\n', CASES),
    ('big-part-forced', YONDER,
     '    case WHOLE_BIG_PART:\n    case WHOLE_TOOLKIT:\n',
     '    case WHOLE_BIG_PART:\n        return true;\n    case WHOLE_TOOLKIT:\n', CASES),
    # Outside the work, the canvas's background and a frame's change force.
    ('backdrop-always-charged', YONDER,
     '    case WHOLE_BACKDROP:\n    case WHOLE_FRAME:\n',
     '    case WHOLE_BACKDROP:\n        return false;\n    case WHOLE_FRAME:\n', CASES),
    ('frame-always-charged', YONDER,
     '    case WHOLE_FRAME:\n    case WHOLE_LAYOUT:\n',
     '    case WHOLE_FRAME:\n        return false;\n    case WHOLE_LAYOUT:\n', CASES),
    # Each of the reasons that force the paint.
    ('scroll-charged', YONDER,
     '    case WHOLE_SCROLL:\n', '    case WHOLE_SCROLL:\n        return false;\n', CASES),
    ('scroll-charged-root', YONDER,
     '    case WHOLE_SCROLL:\n', '    case WHOLE_SCROLL:\n        return false;\n', ROOT),
    ('layout-charged', YONDER,
     '    case WHOLE_LAYOUT:\n', '    case WHOLE_LAYOUT:\n        return false;\n', CASES),
    ('layout-charged-root', YONDER,
     '    case WHOLE_LAYOUT:\n', '    case WHOLE_LAYOUT:\n        return false;\n', ROOT),
    ('script-charged', YONDER,
     '    case WHOLE_SCRIPT:\n', '    case WHOLE_SCRIPT:\n        return false;\n', CASES),
    ('picture-charged', YONDER,
     '    case WHOLE_PICTURE:\n', '    case WHOLE_PICTURE:\n        return false;\n', CASES),
    ('face-charged', YONDER,
     '    case WHOLE_FACE:\n', '    case WHOLE_FACE:\n        return false;\n', CASES),
    ('window-charged', YONDER,
     '    case WHOLE_WINDOW:\n', '    case WHOLE_WINDOW:\n        return false;\n', CASES),
    # The frames' paint caches on the record's paint line.
    ('frames-caches-not-said', YONDER,
     '        caches++;\n',
     '', PAINT),
    ('frames-caches-hits-not-summed', YONDER,
     '        framed.hits += k.hits;\n',
     '', PAINT),
    ('frames-caches-made-not-summed', YONDER,
     '        framed.made += k.made;\n',
     '', PAINT),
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

print(f'\nframes motion mutants: {len(caught)} caught, {len(missed)} missed, {len(unbuilt)} did not build')
if missed:
    print('missed: ' + ', '.join(missed))
if unbuilt:
    print('did not build: ' + ', '.join(unbuilt))
sys.exit(1 if missed or unbuilt else 0)
