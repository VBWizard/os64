#!/usr/bin/env python3
"""One deliberate break at a time to CSS transitions running and sending
their events (TRANSITIONS.md §§ 5-8, slices T2 to T4): transition.c's
rules, the records on the timeline and their clock (and libgarb's test of
when a running one is over, which libdom asks too), the transitions' step
in libflow's styles, the reads between writes that must restyle (N2) and
the restyles that must decline (N1), yonder's choice of which layouts are
style change events, the ends it shows of what its cost rule has stopped
(§ 10), libdom's seen table, phase table and order of the
events, and a script's CSSTransition driving its record — against the
cases that state those rules: libflow's --transitions and --restyle runs,
the yonder window's host, and the DOM host's web animations and frames
door parts. A mutant is CAUGHT when they fail, MISSED when they pass,
which means a test is missing and gets written. A build failure is
neither.

The shape is test_motion_mutants.py's: each mutant is applied to the
worktree's copy of its file, its cases are run, and the file is put back
from the bytes read before the change, checked byte for byte, whatever
happens. Run it from a clean tree, and never beside another harness that
edits the same tree; the per-mutant logs are in --logs.

Breaks are left out where nothing can tell them apart from the code: the
per-element test asking for `runs` without a style change event (the
step then starts nothing, which costs time and changes no answer), and
`runs` ignoring a delay (it may already say yes for an item that starts
nothing, and the rules decide); and the lengths compared while the
element's own animation moves its font size (its lengths in `em` keep the
value its base font size gave them under that animation, so the two
sides are equal and nothing starts either way: DEBTS.md's row "A length
in `em` does not follow its own element's animated font size", whose fix
brings back the break `lengths-under-its-own-font-are-compared`, `if
(own_font)` made `if (false)` where `animate` adds the lengths to
`trn.skip`); and a script's cancel marked met by a layout that did not
meet its element (`tr_carry` taking `was->canceled` for
`was->cancel_met`): a timeline is committed with the tree its layout
made, so the next style change compares with a tree that has no style
for the element, which starts nothing and looks at no record, and the
layout that meets the element marks the cancel met either way; and a
record past its end by its clock taken as relevant by getAnimations
(`tr_record_relevant` answering true): the CSSTransition made for it is
finished, so not relevant, and is neither listed nor reachable, and the
record going later cancels nothing, since it was listed ended.
"""
import argparse
import pathlib
import re
import subprocess
import sys

parser = argparse.ArgumentParser()
parser.add_argument('--logs', type=pathlib.Path, default=pathlib.Path('/tmp/transitions-mutants'))
parser.add_argument('--only', help='run the mutants whose name contains this, or any of these, comma-separated')
args = parser.parse_args()
root = pathlib.Path(__file__).resolve().parent.parent
args.logs.mkdir(parents=True, exist_ok=True)

TRANSITION = 'userland/libflow/transition.c'
MOTION = 'userland/libflow/motion.c'
STYLE = 'userland/libflow/style.c'
FLOW = 'userland/libflow/flow.c'
PENDING = 'userland/libflow/pending.inc'
RESTYLE = 'userland/libflow/restyle.inc'
YONDER = 'userland/apps/yonder/yonder.c'
GARB = 'userland/libgarb/cascade.c'
GARB_TIMING = 'userland/libgarb/include/garb/timing.h'
WA = 'userland/libdom/webanimation.c'
KEEP = 'userland/libdom/window_keep.inc'

TRANS = 'bash tools/test_libflow_host.sh --transitions'
REST = 'bash tools/test_libflow_host.sh --restyle'
WINDOW = 'YONDER_TRANSITIONS_ONLY=1 bash tools/test_yonder_scripts_host.sh'
STOPPED = 'YONDER_FRAMES=on YONDER_STOPPED_ONLY=1 bash tools/test_yonder_scripts_host.sh'
DOM = 'bash tools/test_dom_host.sh --web-animations'
DOOR = 'bash tools/test_dom_host.sh --frames-door'
CASE_SECONDS = 900

# (name, file, old, new, cases). Each breaks one rule the design states.
mutants = [
    # transition.c: which longhands the lists name, and their timing.
    ('all-names-nothing', TRANSITION,
     '                if (f_animatable((garb_prop_t)p))\n                    item[p] = i;',
     '                (void)p;', TRANS),
    ('a-shorthand-names-one-longhand', TRANSITION,
     '        for (int32_t k = 0; k < n; k++)\n            if (f_animatable(props[k]))',
     '        for (int32_t k = 0; k < n && k < 1; k++)\n            if (f_animatable(props[k]))', TRANS),
    ('the-first-item-naming-wins', TRANSITION,
     '            if (f_animatable(props[k]))\n                item[props[k]] = i;',
     '            if (item[props[k]] < 0 && f_animatable(props[k]))\n                item[props[k]] = i;', TRANS),
    ('durations-are-not-repeated', TRANSITION,
     '    *duration = tr->nduration > 0 ? tr->duration[i % tr->nduration] : 0;',
     '    *duration = tr->nduration > i ? tr->duration[i] : 0;', TRANS),
    ('delays-are-not-repeated', TRANSITION,
     '    *delay = tr->ndelay > 0 ? tr->delay[i % tr->ndelay] : 0;',
     '    *delay = tr->ndelay > i ? tr->delay[i] : 0;', TRANS),
    # The rules.
    ('a-superseded-record-lays-its-end', TRANSITION,
     '            if (!f_value_same(p, o->end, c->after))\n                c->fate[j] = F_TR_OUTDATE;',
     '            (void)0;', TRANS),
    ('an-unnamed-longhand-runs-on', TRANSITION,
     '            c->fate[j] = F_TR_CANCEL;   // rule 3',
     '            (void)0;   // rule 3', TRANS),
    ('the-same-end-starts-again', TRANSITION,
     '        if (f_props_has(c->skip, p) || f_props_has(c->held, p) || f_value_same(p, o->end, c->after))',
     '        if (f_props_has(c->skip, p) || f_props_has(c->held, p))', TRANS),
    ('a-record-under-an-animation-put-on-above-is-answered', TRANSITION,
     '        if (f_props_has(c->skip, p) || f_props_has(c->held, p) || f_value_same(p, o->end, c->after))',
     '        if (f_props_has(c->skip, p) || f_value_same(p, o->end, c->after))', TRANS),
    ('a-stale-length-starts-one', TRANSITION,
     '            f_props_has(c->skip, (garb_prop_t)p) || f_props_has(c->stale, (garb_prop_t)p) ||',
     '            f_props_has(c->skip, (garb_prop_t)p) ||', TRANS),
    ('a-write-back-starts-a-transition', TRANSITION,
     '        if (f_value_same(p, c->before, c->after) || (duration > 0 ? duration : 0) + delay <= 0 ||',
     '        if ((duration > 0 ? duration : 0) + delay <= 0 ||', TRANS),
    ('nothing-reverses', TRANSITION,
     '        if (f_value_same(p, o->reverse_start, c->after)) {',
     '        if (false) {', TRANS),
    ('a-reversal-takes-the-whole-duration', TRANSITION,
     '            s->duration_ms = duration * f;',
     '            s->duration_ms = duration;', TRANS),
    ('the-shortening-forgets-the-last-factor', TRANSITION,
     '            double f = o->progress * o->factor + 1 - o->factor;',
     '            double f = o->progress;', TRANS),
    ('a-live-record-is-started-beside', TRANSITION,
     '        if (live(c->old[j].state) && c->fate[j] == F_TR_KEEP)',
     '        if (false && live(c->old[j].state))', TRANS),
    ('no-time-starts-anyway', TRANSITION,
     '        if ((duration > 0 ? duration : 0) + delay <= 0 ||\n            !f_interpolates(',
     '        if (!f_interpolates(', TRANS),
    # style.c: the transitions' step.
    ('names-never-run', STYLE,
     '        bool names = t->nproperty == 0 || t->property[i].text != NULL;',
     '        bool names = t->nproperty == 0;', TRANS),
    ('an-element-with-records-is-not-stepped', STYLE,
     '                        f_timeline_has_transitions(tl, n));',
     '                        false);', TRANS),
    ('the-before-change-style-leaves-records-out', STYLE,
     '        f_transitions_before(tl, n, now, before, transition_alloc, c);',
     '        (void)0;', TRANS),
    ('an-element-shown-as-none-compares', STYLE,
     '    if (was != NULL && was->style.display != FLOW_DISPLAY_NONE && (after->transitions.runs || nold > 0)) {',
     '    if (was != NULL && (after->transitions.runs || nold > 0)) {', TRANS),
    ('the-outline-is-compared-as-drawn', STYLE,
     '        if (was->motion != NULL && after->outline_width != own_outline) {',
     '        if (false) {', TRANS),
    ('animations-off-are-not-born-finished', STYLE,
     '    bool all = c->env->animations_off || c->env->transitions_finish;',
     '    bool all = c->env->transitions_finish;', TRANS),
    ('a-zoom-finishes-nothing', STYLE,
     '    bool all = c->env->animations_off || c->env->transitions_finish;',
     '    bool all = c->env->animations_off;', TRANS),
    ('a-layout-that-does-not-compare-outdates-nothing', STYLE,
     '        fate[i] = shown == NULL && ends &&',
     '        fate[i] = false && ends &&', TRANS),
    ('a-running-one-is-outdated', STYLE,
     '        bool ends = old[i].state == F_TR_FINISHED ||',
     '        bool ends = true ||', TRANS),
    # What an ancestor's motion hands down (FMovedDown).
    ('what-it-takes-of-an-animation-above-is-never-held', STYLE,
     '            trn.held.w[w] = moved->anim->w[w];',
     '            (void)w;', TRANS),
    ('lengths-under-a-font-above-are-never-held', STYLE,
     '        else if (trn.lengths_above)\n            props_add_lengths(&trn.held);',
     '', TRANS),
    ('nothing-stays-attached', MOTION,
     '        for (int w = 0; anim_live(&m->anims[a]) && w < F_PROP_WORDS; w++)',
     '        for (int w = 0; false && anim_live(&m->anims[a]) && w < F_PROP_WORDS; w++)', TRANS),
    ('what-is-attached-above-is-not-handed-down', STYLE,
     ' || !moved_join(c, &moved->attached, &own_attached))',
     ')', TRANS),
    ('a-font-attached-is-not-handed-down', STYLE,
     '    moved->font_attached = moved->font_attached || f_props_has(&own_attached, GARB_FONT_SIZE);',
     '', TRANS),
    ('the-roots-attached-font-is-never-followed', STYLE,
     '        moved->root_attached = moved->font_attached;',
     '', TRANS),
    ('the-after-change-style-inherits-the-transition', STYLE,
     '    if (transitions && moved->tr != NULL) {',
     '    if (false) {', TRANS),
    ('a-transition-hands-down-nothing', STYLE,
     '        if (!moved_join(c, &moved->tr, &m->anims[a].props))',
     '        if (false)', TRANS),
    ('an-own-colour-hands-down-the-ancestors', STYLE,
     '            if (takes != f_props_has(&less, p)) {',
     '            if (takes && !f_props_has(&less, p)) {', TRANS),
    ('an-inherit-keyword-takes-nothing', STYLE,
     '            bool takes = takes_parent(&st.sets[i]);',
     '            bool takes = takes_parent(&st.sets[i]) && garb_prop_inherited(p);', TRANS),
    ('a-longhand-that-does-not-inherit-goes-on-down', STYLE,
     '                if (!garb_prop_inherited(p)) {',
     '                if (false) {', TRANS),
    ('an-animation-out-of-effect-is-kept', MOTION,
     '        if (!anim_live(an) || !anim_clock(an, now).in_effect)',
     '        if (!anim_live(an) || (false && !anim_clock(an, now).in_effect))', TRANS),
    ('a-record-at-its-end-lays-a-mix', MOTION,
     '    if (progress == 1 || progress == 0) {',
     '    if (false) {', TRANS),
    ('a-current-colour-moves-with-its-colour', MOTION,
     '    return (a->current_colours & b->current_colours & current) != 0 || same_value(p, a, b);',
     '    return ((void)current, same_value(p, a, b));', TRANS),
    # motion.c: the records and their clock.
    ('a-finished-one-leaves-its-half-on-screen', MOTION,
     '        } else if (r->state != F_TR_CANCELLED && !r->outdated) {\n'
     '            (void)f_transition_value(r, now, before, alloc, ctx);',
     '        } else if (r->state != F_TR_CANCELLED && !r->outdated && tr_state(r, now) != F_TR_FINISHED) {\n'
     '            (void)f_transition_value(r, now, before, alloc, ctx);', TRANS),
    ('an-outdated-end-is-laid-in', MOTION,
     '        } else if (r->state != F_TR_CANCELLED && !r->outdated) {\n',
     '        } else if (r->state != F_TR_CANCELLED) {\n', TRANS),
    ('nothing-is-outdated', MOTION,
     '        if (fate[i] == F_TR_OUTDATE)\n            r->outdated = true;',
     '        (void)0;', TRANS),
    ('a-cancel-is-not-kept', MOTION,
     '        if (fate[i] == F_TR_CANCEL && (state == F_TR_PENDING || state == F_TR_RUNNING)) {\n'
     '            tr_cancel(r, now);',
     '        if (fate[i] == F_TR_CANCEL && (state == F_TR_PENDING || state == F_TR_RUNNING)) {\n'
     '            r->state = F_TR_FINISHED;', TRANS),
    ('a-start-is-not-pending', MOTION,
     '            r->state = F_TR_PENDING;\n            r->paused = true;',
     '            r->state = F_TR_RUNNING;\n            r->paused = false;\n            r->start = now;', TRANS),
    ('a-reversal-keeps-its-own-start', MOTION,
     '            r->rblock = old[s->reverses].record->block;\n            r->rfrom = 1;',
     '            r->rblock = block;\n            r->rfrom = 0;', TRANS),
    ('finishing-at-once-ends-later', MOTION,
     '    r->start = now - tr_end(r);',
     '    r->start = now;', TRANS),
    ('ready-starts-at-the-layout', MOTION,
     '        r->start = (double)frame_ms;',
     '        r->start = 0 * (double)frame_ms;', TRANS),
    ('a-seen-record-is-never-dropped', MOTION,
     '            if (was->reported)\n                continue;',
     '            if (false)\n                continue;', TRANS),
    ('an-element-leaving-cancels-nothing', MOTION,
     '            } else if (ok && complete && state != F_TR_CANCELLED) {',
     '            } else if (false) {', TRANS),
    ('an-element-leaving-drops-a-finished-one-unlisted', MOTION,
     '            FTrState state = tr_state(was, t->now);\n            FRecord *r = tr_carry(t, was);',
     '            FTrState state = tr_state(was, t->now);\n            if (complete && state == F_TR_FINISHED)\n'
     '                continue;\n            FRecord *r = tr_carry(t, was);', TRANS + ' && ' + WINDOW),
    ('an-element-leaving-cancels-a-finished-one', MOTION,
     '            if (ok && complete && state == F_TR_FINISHED) {\n                r->outdated = true;\n'
     '            } else if',
     '            if', TRANS + ' && ' + WINDOW),
    ('a-superseded-record-is-dropped-unlisted', MOTION,
     '        FTrState state = tr_state(was, now);\n        FRecord *r = tr_carry(t, was);',
     '        FTrState state = tr_state(was, now);\n        if (fate[i] == F_TR_OUTDATE && state == F_TR_FINISHED)\n'
     '            continue;\n        FRecord *r = tr_carry(t, was);', TRANS + ' && ' + WINDOW),
    ('born-finished-is-not-handed-on', MOTION,
     '                                   .born_finished = r->born_finished, .started = tr_started(r),',
     '                                   .started = tr_started(r),', WINDOW),
    ('settle-counts-nothing-cancelled', MOTION,
     '        if (state == F_TR_CANCELLED)\n            t->counts.cancelled++;',
     '        if (state == F_TR_CANCELLED)\n            (void)0;', TRANS),
    ('a-pending-one-is-not-due', MOTION,
     '        if (state != F_TR_RUNNING)\n            return now_ms;      // pending, or ended and not yet seen',
     '        if (state != F_TR_RUNNING)\n            continue;', TRANS),
    ('a-running-one-is-due-at-its-start', MOTION,
     '        double end = r->start + tr_end(r) / r->rate;',
     '        double end = r->start;', TRANS),
    # N2 and N1.
    ('a-read-in-a-document-with-transitions-paints', PENDING,
     '    if (garb_cascade_declares_transitions(cascade))\n        return pending_restyle(why, cap, "a transition declared");',
     '', REST),
    ('a-sheet-declares-no-transition', GARB,
     '        c->declares_transitions |= sets[k].prop >= GARB_TRANSITION_PROPERTY && sets[k].prop <= GARB_TRANSITION_BEHAVIOR;',
     '        (void)k;', REST),
    ('a-transition-is-restyled-in-place', RESTYLE,
     '    if (was->style.transitions.runs || is->style.transitions.runs)\n'
     '        return keep_declined(k, FLOW_RESTYLE_MOTION, node, "a transition");',
     '', REST),
    # yonder: which layouts are style change events.
    ('a-zoom-is-a-style-change-event', YONDER,
     '    s_env.transitions_from = !zoomed && p->parser_fresh == 0 ? shown : NULL;',
     '    s_env.transitions_from = p->parser_fresh == 0 ? shown : NULL;', WINDOW),
    ('a-parser-sheet-is-a-style-change-event', YONDER,
     '    s_env.transitions_from = !zoomed && p->parser_fresh == 0 ? shown : NULL;',
     '    s_env.transitions_from = !zoomed ? shown : NULL;', WINDOW),
    ('a-script-sheet-is-the-parsers', YONDER,
     '    sh->parser = !p->parse_over;',
     '    sh->parser = true;', WINDOW),
    ('transitions-are-never-ready', YONDER,
     '        (void)flow_timeline_ready(p->timeline, now);',
     '        (void)now;', WINDOW),
    ('a-transition-is-never-due', YONDER,
     '    if ((next = transitions_next()) < due)\n        due = next;',
     '    (void)transitions_next();', WINDOW),
    ('a-turn-short-of-the-update-steps-settles', YONDER,
     '    return ready && (s_update_steps_ran || !g.scripts_on || g.page.scripts == NULL);',
     '    return ready;', WINDOW),
    ('a-rebuilt-cascade-forgets-its-transitions', YONDER,
     '        garb_cascade_declares_transitions_from(cascade, p->cascade);\n',
     '', WINDOW),
    ('a-reused-import-arrives-again', YONDER,
     '            sh->kept_ready = true;\n',
     '', WINDOW),
    ('lengths-held-only-under-the-root-font', STYLE,
     '                 .lengths_above = moved->font_here || moved->root_font,',
     '                 .lengths_above = moved->root_font,', TRANS),
    ('lengths-compared-after-the-font-moved', STYLE,
     '        bool font_was = was->moved.font_here || was->moved.root_font;',
     '        bool font_was = was->moved.root_font;', TRANS),
    ('lengths-compared-after-the-root-font-moved', STYLE,
     '        bool font_was = was->moved.font_here || was->moved.root_font;',
     '        bool font_was = was->moved.font_here;', TRANS),
    ('lengths-under-an-attached-font-are-only-stale', STYLE,
     '        if (now_moved->lengths_attached &&\n',
     '        if (false && now_moved->lengths_attached &&\n', TRANS),
    ('a-font-delay-ending-above-is-compared', STYLE,
     '            (font_was || (now_moved->lengths_above && (was->moved.font_attached || was->moved.root_attached))))',
     '            (font_was || (false && now_moved->lengths_above && (was->moved.font_attached || '
     'was->moved.root_attached))))', TRANS),
    ('the-root-font-is-never-followed', STYLE,
     '        moved->root_font = moved->font;\n',
     '', TRANS),
    ('what-animations-on-screen-set-is-compared', STYLE,
     '            unseen.w[w] |= was->motion->effect.w[w];',
     '            (void)0;', TRANS),
    ('an-animations-time-above-is-compared', STYLE,
     '            unseen.w[w] |= was->moved.anim->w[w] & now_moved->attached.w[w];',
     '            (void)0;', TRANS),
    ('an-animation-taken-off-above-is-not-compared', STYLE,
     '            unseen.w[w] |= was->moved.anim->w[w] & now_moved->attached.w[w];',
     '            unseen.w[w] |= was->moved.anim->w[w];', TRANS),
    ('a-delay-ending-above-is-compared', STYLE,
     '            unseen.w[w] |= now_moved->anim->w[w] & was->moved.attached->w[w];',
     '            (void)0;', TRANS),
    ('an-animation-put-on-above-is-not-compared', STYLE,
     '            unseen.w[w] |= now_moved->anim->w[w] & was->moved.attached->w[w];',
     '            unseen.w[w] |= now_moved->anim->w[w];', TRANS),
    ('a-relative-font-size-cuts-the-chain', STYLE,
     '    if (v->kind == GARB_V_LENGTH)\n        return v->unit != GARB_U_PX',
     '    if (v->kind == GARB_V_LENGTH)\n        return false && v->unit != GARB_U_PX', TRANS),
    # libdom: the events (T3, §§ 7 and 8).
    ('nobody-listens-for-a-transition', WA,
     '    for (int kind = D_EVENT_TRANSITIONRUN; kind <= D_EVENT_TRANSITIONCANCEL; kind++)\n'
     '        if (d_event_listens(dom, kind)) return true;',
     '    (void)dom;\n    for (int kind = D_EVENT_TRANSITIONRUN; kind <= D_EVENT_TRANSITIONCANCEL; kind++)\n'
     '        (void)kind;', DOM),
    ('an-end-alone-is-not-listening', WA,
     '    for (int kind = D_EVENT_TRANSITIONRUN; kind <= D_EVENT_TRANSITIONCANCEL; kind++)',
     '    for (int kind = D_EVENT_TRANSITIONRUN; kind < D_EVENT_TRANSITIONEND; kind++)', DOM),
    ('a-run-is-never-sent', WA,
     '    if (was == TR_IDLE) tr_queue(dom, s, "transitionrun", from, run_at);',
     '', DOM),
    ('a-start-waits-for-no-delay', WA,
     '    if ((was == TR_IDLE || was == TR_BEFORE) && phase != TR_BEFORE)',
     '    if (was == TR_IDLE || was == TR_BEFORE)', DOM),
    ('a-start-is-at-the-run', WA,
     '    double start_at = s->started ? tr_crossed(s, &last, fmax(s->delay, 0), now) : run_at;',
     '    double start_at = run_at;', DOM),
    ('a-negative-delay-elapses-nothing', WA,
     '    double from = fmin(fmax(-s->delay, 0), s->active);',
     '    double from = 0;', DOM),
    ('an-end-elapses-from-its-start', WA,
     '        tr_queue(dom, s, "transitionend", phase == TR_AFTER ? s->active : from,',
     '        tr_queue(dom, s, "transitionend", phase == TR_AFTER ? s->active - from : from,', DOM),
    ('a-cancel-elapses-nothing', WA,
     '            tr_queue(dom, s, "transitioncancel", tr_active_at(s, r->cancel_ms), r->cancel_ms);',
     '            tr_queue(dom, s, "transitioncancel", 0, r->cancel_ms);', DOM),
    ('a-cancel-is-never-sent', WA,
     '            tr_queue(dom, s, "transitioncancel", tr_active_at(s, r->cancel_ms), r->cancel_ms);',
     '            (void)0;', DOM),
    ('one-gone-owes-no-cancel', WA,
     '            tr_queue(dom, first, "transitioncancel", tr_active_at(first, now), now);',
     '            (void)first;', DOM),
    ('a-step-nobody-hears-lists-nothing', WA,
     '        if (r.id > dom->wa_tr_listed) dom->wa_tr_listed = r.id;\n'
     '        DWaAnimation *a = css_find(dom, r.id);\n'
     '        if (a != NULL) tr_listed(dom, a, &r);\n'
     '        if (a != NULL && r.state != OS64_DOM_TRANSITION_CANCELLED) a->css_pass = pass;\n'
     '        if (!listening) continue;',
     '        DWaAnimation *a = css_find(dom, r.id);\n'
     '        if (a != NULL) tr_listed(dom, a, &r);\n'
     '        if (a != NULL && r.state != OS64_DOM_TRANSITION_CANCELLED) a->css_pass = pass;\n'
     '        if (!listening) continue;\n        if (r.id > dom->wa_tr_listed) dom->wa_tr_listed = r.id;', DOM),
    ('seeding-hears-what-a-step-listed', WA,
     '        tr_events(dom, a, &r, i, now, seeding && (r.id <= listed || r.settled));',
     '        (void)listed;\n        tr_events(dom, a, &r, i, now, seeding && r.settled);', DOM),
    ('seeding-quiets-what-this-step-lists', WA,
     '        tr_events(dom, a, &r, i, now, seeding && (r.id <= listed || r.settled));',
     '        (void)listed;\n        tr_events(dom, a, &r, i, now, seeding && (r.id <= dom->wa_tr_listed || r.settled));',
     DOM + ' && ' + WINDOW),
    ('one-gone-unlisted-is-not-counted', WA,
     '            dom->wa_tr_unlisted++;',
     '            (void)0;', DOM),
    ('born-finished-events-at-its-clock', WA,
     '    if (r->born_finished) run_at = start_at = end_at = r->made_ms;\n',
     '', DOM + ' && ' + WINDOW),
    ('a-gone-one-stays-seen', WA,
     '        if (dom->wa_tr_seen[i].pass != pass) tr_seen_drop(dom, i);',
     '        (void)i;', DOM + ' && ' + DOOR),
    ('a-settled-one-is-heard-late', WA,
     '        tr_events(dom, a, &r, i, now, seeding && (r.id <= listed || r.settled));',
     '        tr_events(dom, a, &r, i, now, seeding && r.id <= listed);', DOM),
    ('a-listener-hears-the-past', WA,
     '        tr_events(dom, a, &r, i, now, seeding && (r.id <= listed || r.settled));',
     '        (void)listed; (void)seeding;\n        tr_events(dom, a, &r, i, now, false);', DOM),
    ('a-pending-step-is-not-due', WA,
     '    if (tr_heard && dom->wa_tr_pending) return 0;',
     '', DOM),
    ('a-transition-end-is-not-due', WA,
     '    double b = s->rate > 0 ? (local < k.before_end ? k.before_end : local < k.active_end ? k.active_end : NAN)',
     '    double b = s->rate > 0 ? (local < k.before_end ? k.before_end : NAN)', DOM),
    ('events-sorted-unstably', WA,
     '        while (*at != NULL && !(event_when(e) < event_when(*at))) at = &(*at)->next;',
     '        while (*at != NULL && event_when(*at) < event_when(e)) at = &(*at)->next;', DOM),
    ('a-transition-event-is-an-animation-event', WA,
     '                DValue *proto = e->transition ? dom->wa_transition_event_prototype : dom->wa_css_event_prototype;',
     '                DValue *proto = dom->wa_css_event_prototype;', DOM),
    ('a-kept-window-carries-its-transitions', KEEP,
     ' ||\n        dom->wa_tr_nseen != 0;',
     ';', DOOR),
    ('yonder-lists-no-transitions', YONDER,
     '    return flow_timeline_transitions(css_animations_of(opaque, false));',
     '    (void)opaque;\n    return 0;', WINDOW),
    ('yonder-settles-nothing-for-the-binding', YONDER,
     '                                       .settled = t.reported, .born_finished = t.born_finished,',
     '                                       .born_finished = t.born_finished,', WINDOW + ' && ' + DOM),
    ('the-settle-asks-the-binding-first', YONDER,
     '        if (flow_timeline_transitions(p->timeline) == 0 || p->tr_stepped == s_tr_frame)',
     '        if (p->tr_stepped == s_tr_frame)', WINDOW),
    ('yonder-hands-on-no-born-finished', YONDER,
     '                                       .settled = t.reported, .born_finished = t.born_finished,',
     '                                       .settled = t.reported,', WINDOW),
    ('yonder-settles-what-the-step-never-saw', YONDER,
     '        if (flow_timeline_transitions(p->timeline) == 0 || p->tr_stepped == s_tr_frame)',
     '        if (flow_timeline_transitions(p->timeline) == 0)', WINDOW),

    # T4: a script's CSSTransition (§ 7, A script's CSSTransition). libflow:
    # the drive of a transition's record and the before-change value of
    # one a script cancelled.
    ('a-transition-is-driven-as-an-animation', MOTION,
     '            tr_drive(r, clock);\n            return true;',
     '            (void)tr_drive;\n            r->scripted = true;\n            return true;', TRANS + ' && ' + WINDOW),
    # A script's cancel cancels wherever its clock had reached (Chrome t15
    # s05 to s07): finishing one past its end either way it ran, or only
    # one over by the rule (forwards), is each a break.
    ('a-script-cancel-past-the-end-finishes', MOTION,
     '    if (clock->canceled) {\n        if (r->state == F_TR_RUNNING) {\n            r->paused = true;',
     '    if (clock->canceled) {\n        if (r->state == F_TR_RUNNING && clock->hold_ms >= tr_end(r)) {\n'
     '            tr_finish(r, clock->start_ms);\n            return;\n        }\n'
     '        if (r->state == F_TR_RUNNING) {\n            r->paused = true;', TRANS + ' && ' + DOM),
    ('a-script-cancel-of-one-over-finishes', MOTION,
     '    if (clock->canceled) {\n        if (r->state == F_TR_RUNNING) {\n            r->paused = true;',
     '    if (clock->canceled) {\n'
     '        if (r->state == F_TR_RUNNING && garb_transition_over(clock->hold_ms, tr_end(r), clock->rate)) {\n'
     '            tr_finish(r, clock->start_ms);\n            return;\n        }\n'
     '        if (r->state == F_TR_RUNNING) {\n            r->paused = true;', TRANS),
    ('a-cancel-past-the-end-reads-the-duration', WA,
     '    return fmax(tr_seen_local(s, at) - s->delay, 0);',
     '    return fmax(fmin(tr_seen_local(s, at) - s->delay, s->active), 0);', DOM),
    ('a-script-cancel-leaves-no-mark', MOTION,
     '        tr_cancel(r, clock->start_ms);\n        r->canceled = true;',
     '        tr_cancel(r, clock->start_ms);', TRANS + ' && ' + WINDOW),
    ('a-script-cancel-forgets-where-it-reached', MOTION,
     '            r->paused = true;\n            r->hold = clock->hold_ms;\n        }\n        tr_cancel',
     '            r->paused = true;\n        }\n        tr_cancel', TRANS + ' && ' + WINDOW),
    ('a-cancel-forgets-a-held-clock', MOTION,
     '    if (r->state == F_TR_RUNNING && (r->paused || r->rate != 1)) {',
     '    if (false) {', TRANS),
    ('a-pending-one-cancelled-has-a-start', MOTION,
     '    return r->state != F_TR_PENDING && !(r->state == F_TR_CANCELLED && r->paused);',
     '    return r->state != F_TR_PENDING;', TRANS),
    ('a-driven-one-is-never-held', MOTION,
     '    r->state = F_TR_RUNNING;\n    r->paused = clock->paused;',
     '    r->state = F_TR_RUNNING;\n    r->paused = false;', TRANS + ' && ' + WINDOW),
    ('a-script-cancel-lays-nothing-before', MOTION,
     '            if (!newer)\n                f_value_take',
     '            if (0)\n                f_value_take', TRANS + ' && ' + WINDOW),
    ('an-older-record-speaks-over-a-script-cancel', MOTION,
     '                newer = o->prop == r->prop && o->id > r->id;',
     '                newer = o->prop == r->prop && o->id < r->id;', TRANS),
    ('room-for-the-old-keeps-the-first-listed', MOTION,
     '        if (at >= cap) {\n',
     '        if (at >= cap) {\n            continue;\n', TRANS),
    ('the-hand-out-says-a-cancelled-pending-one-started', MOTION,
     '.started = tr_started(r),',
     '.started = ((void)tr_started, r->state != F_TR_PENDING),', DOM + ' && ' + TRANS),
    # yonder: the clock handed to libdom.
    ('yonder-hands-on-no-hold', YONDER,
     '                                       .start_ms = t.start_ms, .hold_ms = t.hold_ms, .rate = t.rate,',
     '                                       .start_ms = t.start_ms, .rate = t.rate,', WINDOW),
    ('yonder-hands-on-no-easing', YONDER,
     '    (void)flow_easing_text(&t.easing, out->easing, sizeof(out->easing));',
     '    out->easing[0] = 0;', WINDOW + ' && ' + DOM),
    ('yonder-hands-on-a-short-easing', YONDER,
     '    (void)flow_easing_text(&t.easing, out->easing, sizeof(out->easing));',
     '    (void)flow_easing_text(&t.easing, out->easing, 64);', WINDOW),
    # libdom: the CSSTransition, its clock and its cancel.
    ('getanimations-lists-no-transition', WA,
     '        if (a == NULL && mine && tr_record_relevant(dom, &r)) a = tr_wrap(dom, ctx, &r);',
     '        (void)tr_record_relevant;\n        if (false) a = tr_wrap(dom, ctx, &r);', DOM + ' && ' + WINDOW),
    ('getanimations-keeps-a-cancelled-transition', WA,
     '        if (a != NULL && (r.state == OS64_DOM_TRANSITION_CANCELLED || a->css_tr_settle)) {',
     '        if (a != NULL && a->css_tr_settle) {', DOM),
    ('getanimations-settles-nothing', WA,
     '        if (a != NULL && (r.state == OS64_DOM_TRANSITION_CANCELLED || a->css_tr_settle)) {',
     '        if (a != NULL && r.state == OS64_DOM_TRANSITION_CANCELLED) {', DOM),
    ('a-pending-record-is-not-pending', WA,
     '    if (r->state == OS64_DOM_TRANSITION_PENDING) {\n        a->held = 0;\n        a->pending_play = true;',
     '    if (r->state == OS64_DOM_TRANSITION_PENDING) {\n        a->held = 0;\n        a->pending_play = false;', DOM),
    ('a-held-record-runs', WA,
     '    } else if (r->paused) {\n        a->held = r->hold_ms;',
     '    } else if (false) {\n        a->held = r->hold_ms;', DOM),
    ('a-wrapped-transition-has-no-delay', WA,
     '    t.delay_ms = r->delay_ms;\n    t.iterations = 1;',
     '    t.iterations = 1;', DOM),
    ('a-wrapped-transition-fills-nothing', WA,
     '    t.fill = GARB_FILL_BACKWARDS;\n    /* What',
     '    t.fill = GARB_FILL_NONE;\n    /* What', DOM),
    ('a-wrapped-transition-is-linear', WA,
     '    if (!easing_read(r->easing, os64_strlen(r->easing), &t.easing)) os64_memset(&t.easing, 0, sizeof(t.easing));',
     '    os64_memset(&t.easing, 0, sizeof(t.easing));', DOM),
    ('a-script-cancel-says-no-time', WA,
     '        start = css_face_now(dom);\n        hold = a->css_cancel_local;',
     '        hold = a->css_cancel_local;', DOM + ' && ' + WINDOW),
    ('a-script-cancel-says-nowhere', WA,
     '        a->css_cancel_local = isnan(t) ? 0 : t;',
     '        (void)t;\n        a->css_cancel_local = 0;', DOM + ' && ' + WINDOW),
    ('a-finished-transition-is-cancelled-when-it-goes', WA,
     '    if (!a->css_transition || (!a->css_tr_ended && !finished_by(a, at)))',
     '    (void)at;\n    (void)finished_by;\n    if (true)', DOM),
    ('an-ended-record-is-cancelled-when-it-goes', WA,
     '    if (!a->css_transition || (!a->css_tr_ended && !finished_by(a, at)))',
     '    if (!a->css_transition || !finished_by(a, at))', DOM),
    ('a-finished-object-is-cancelled-when-it-goes', WA,
     '    if (!a->css_transition || (!a->css_tr_ended && !finished_by(a, at)))',
     '    (void)at;\n    (void)finished_by;\n    if (!a->css_transition || !a->css_tr_ended)', DOM),
    ('a-cancel-is-judged-at-the-look', WA,
     '    return a->start + (a->rate > 0 ? effect_end(a) : 0) / a->rate <= at;',
     '    return true;', DOM),
    ('a-listing-keeps-no-cancel-time', WA,
     '    a->css_tr_cancel = r->state == OS64_DOM_TRANSITION_CANCELLED ? r->cancel_ms : NAN;',
     '    a->css_tr_cancel = NAN;', DOM),
    ('the-step-finds-no-transition', WA,
     '        if (a != NULL && r.state != OS64_DOM_TRANSITION_CANCELLED) a->css_pass = pass;',
     '        (void)a;', DOM),
    ('a-css-transition-has-no-property', WA,
     '"Expected a CSSTransition");\n        return JS_NewStringLen(ctx, a->css_name, a->css_name_len);',
     '"Expected a CSSTransition");\n        return JS_NewStringLen(ctx, "", 0);', DOM + ' && ' + WINDOW),
    ('a-held-clock-is-due', MOTION,
     '        if (r->paused || r->rate <= 0)\n            continue;           // a clock held',
     '        if (r->rate <= 0)\n            continue;           // a clock held', TRANS),
    ('a-held-transition-sends-its-end-by-the-clock', WA,
     '    if (!s->started || s->phase == TR_CANCELLED || s->paused || s->rate == 0) return INFINITY;',
     '    if (!s->started || s->phase == TR_CANCELLED) return INFINITY;', DOM),
    ('the-seen-clock-ignores-the-rate', WA,
     '    return s->paused ? s->hold : (at - s->start) * s->rate;',
     '    return s->paused ? s->hold : (at - s->start);', DOM),

    # The T4 cold read (§ 7): a cancel's end laid into the first layout
    # that meets its element and no later one; the seen phase and its next
    # boundary by the clock's direction; a crossing dated by the clock it
    # was crossed on; a record run back sends no cancel; a record the host
    # finishes finishes its object.
    ('a-met-cancel-still-lays-its-end', MOTION,
     '            if (r->cancel_met)\n                continue;\n',
     '', TRANS),
    ('a-met-cancel-is-never-marked', MOTION,
     '        if (was->canceled)\n            r->cancel_met = true;',
     '        if (false)\n            r->cancel_met = true;', TRANS),
    ('the-seen-phase-ignores-the-direction', WA,
     '    return garb_clock_at(&t, local, s->rate < 0);',
     '    return garb_clock_at(&t, local, false);', DOM),
    ('the-seen-next-ignores-a-clock-run-back', WA,
     '(local > k.active_end ? k.active_end : local > k.before_end ? k.before_end : NAN);',
     'NAN;', DOM),
    ('a-crossing-is-dated-at-the-step', WA,
     '    if ((s->paused || s->rate == 0) && last->started && !last->paused && last->rate != 0)',
     '    if (false)', DOM),
    ('a-crossing-is-dated-past-the-step', WA,
     '        return fmin(tr_when(last, local, now), now);',
     '        return tr_when(last, local, now);', DOM),
    ('a-run-back-one-sends-its-cancel', WA,
     '    bool ended = r->state == OS64_DOM_TRANSITION_CANCELLED && s->started && s->phase != TR_CANCELLED &&',
     '    bool ended = false &&', DOM),
    ('an-ended-cancel-is-judged-at-the-step', WA,
     '(a != NULL ? finished_by(a, r->cancel_ms - dom->wa_face) : tr_ended_by(&own, r->cancel_ms));',
     '(a != NULL ? finished_by(a, now - dom->wa_face) : tr_ended_by(&own, now));', DOM),
    ('a-cancel-reads-the-clock-last-seen', WA,
     '(a != NULL ? finished_by(a, r->cancel_ms - dom->wa_face) : tr_ended_by(&own, r->cancel_ms));',
     '((void)a, (void)own, tr_ended_by(s, r->cancel_ms));', DOM),
    ('a-crossing-owed-is-dated-ahead', WA,
     '    return fmin(tr_when(s, local, now), now);',
     '    return tr_when(s, local, now);', DOM),
    ('a-retarget-reads-its-clock-forwards', MOTION,
     '    garb_clock_t k = clock_at(&t, local_time(r, now), r->rate < 0);',
     '    garb_clock_t k = clock_at(&t, local_time(r, now), false);', TRANS),
    ('a-retarget-eases-past-the-boundary', MOTION,
     '    return garb_ease(&r->easing, k.progress, k.before);',
     '    return garb_ease(&r->easing, k.progress, false);', TRANS),
    ('a-host-finish-leaves-it-running', WA,
     '    if (state != WA_FINISHED && state != WA_IDLE) css_quietly(ctx, finish(ctx, a));',
     '    (void)state;\n    (void)ctx;', DOM),
    ('a-listing-never-settles', WA,
     '        a->css_tr_settle = true;\n    a->css_tr_state = r->state;',
     '        (void)0;\n    a->css_tr_state = r->state;', DOM),
    ('a-record-that-ended-by-its-clock-is-not-ended', WA,
     '                      (r->state == OS64_DOM_TRANSITION_RUNNING &&\n                       garb_transition_over(',
     '                      (false &&\n                       garb_transition_over(', DOM),
    ('the-listing-ends-a-clock-run-back', WA,
     '                       garb_transition_over(tr_local(r, css_face_now(dom)), r->delay_ms + r->active_ms, r->rate));',
     '                       tr_local(r, css_face_now(dom)) >= r->delay_ms + r->active_ms);', DOM),
    # libgarb: when a running transition is over, which the host and the
    # binding both ask.
    ('a-run-back-past-its-end-is-over', GARB_TIMING,
     '    return rate >= 0 && local >= end;',
     '    (void)rate;\n    return local >= end;', TRANS + ' && ' + WINDOW),
    # A half the cost rule has stopped (§ 10): what the ticks' half is, in
    # libflow's step and in what a tree shows.
    ('ticks-stopped-finish-nothing', STYLE,
     '        finish = all || ticking;',
     '        finish = all;', TRANS),
    ('ticks-stopped-end-nothing-uncompared', STYLE,
     '    bool ticking = now_moved->ticks && transitions_tick(old, NULL, nold, NULL, 0);',
     '    bool ticking = false;', TRANS),
    ('ticks-stopped-asks-no-start', STYLE,
     '        ticking = now_moved->ticks && transitions_tick(old, fate, nold, starts, nstarts);',
     '        ticking = now_moved->ticks && transitions_tick(old, fate, nold, starts, 0);', TRANS),
    ('a-width-ended-is-the-ticks', STYLE,
     '        ticking = now_moved->ticks && transitions_tick(old, fate, nold, starts, nstarts);',
     '        ticking = now_moved->ticks && (all || transitions_tick(old, fate, nold, starts, nstarts));', TRANS),
    ('both-stopped-is-the-layouts-alone', STYLE,
     '        ticking = now_moved->ticks && transitions_tick(old, fate, nold, starts, nstarts);',
     '        ticking = !all && now_moved->ticks && transitions_tick(old, fate, nold, starts, nstarts);', TRANS),
    ('one-under-way-is-not-the-ticks', MOTION,
     '            t->ended_ticking |= ticking;\n        }\n',
     '        }\n', TRANS),
    ('one-that-starts-is-not-the-ticks', MOTION,
     '            t->ended_ticking |= ticking;\n        } else {\n',
     '        } else {\n', TRANS),
    ('the-ticks-ending-is-any', MOTION,
     '(ticks ? t->ended_ticking : t->ended)',
     '((void)ticks, t->ended)', TRANS),
    ('ticks-stopped-counts-a-cancelled-one', STYLE,
     '            (fate == NULL || fate[i] != F_TR_CANCEL) && !f_prop_ticks',
     '            (fate == NULL || true) && !f_prop_ticks', TRANS),
    ('ticks-stopped-asks-no-animation', STYLE,
     '                 .ticks = c->env->ticks_stopped && f_motion_ticks(m)};',
     '                 .ticks = c->env->ticks_stopped};', TRANS),
    ('ticks-stopped-show-what-lays-out', FLOW,
     'st->motion->ntr > 0 && (!ticks || st->motion->ticks))',
     'st->motion->ntr > 0 && (!ticks || true))', TRANS),
    # yonder: a change on a stopped page, and the rule stopping one.
    ('stopped-layouts-finish-nothing', YONDER,
     '    s_env.transitions_finish = zoomed || (s_animations && (stopped & STOPPED_LAYOUTS) != 0);',
     '    s_env.transitions_finish = zoomed;', STOPPED),
    ('stopped-ticks-finish-nothing', YONDER,
     '    s_env.ticks_stopped = s_animations && (stopped & STOPPED_TICKS) != 0;',
     '    s_env.ticks_stopped = false;', STOPPED),
    ('a-stop-finishes-nothing-that-runs', YONDER,
     '    bool finish = motion_finish_due(&g.page);\n',
     '    bool finish = false;\n', STOPPED),
    ('a-stop-finishes-nothing-in-a-frame', YONDER,
     '        bool finish = motion_finish_due(c);\n',
     '        bool finish = false;\n', STOPPED),
    ('a-finish-is-a-frame-of-the-rules', YONDER,
     '        (void)lay_out_shown(true, finish ? LAID_FOR_FINISH : LAID_FOR_MOTION);',
     '        (void)lay_out_shown(true, LAID_FOR_MOTION);', STOPPED),
    ('a-finish-is-a-frame-of-the-rules-in-a-frame', YONDER,
     '    bool for_motion = c->motion_owed && !c->motion_owed_finish;',
     '    bool for_motion = c->motion_owed;', STOPPED),
    ('a-refused-finish-is-asked-again', YONDER,
     '    if (stopped == 0 || p->motion.finished_for == p->tree_given ||',
     '    if (stopped == 0 ||', STOPPED),
    ('a-covered-window-finishes', YONDER,
     '    return !g.covered && !page_rebuild_owed(p) &&',
     '    return !page_rebuild_owed(p) &&', STOPPED),
    ('a-covered-window-calls-its-finish-a-pause', YONDER,
     '    if (motion_finish_owed(&g.page))\n        return false;\n',
     '    if (motion_finish_due(&g.page))\n        return false;\n', STOPPED),
    ('a-finish-asks-for-no-frame', YONDER,
     '    if (motion_finish_due(&g.page))\n        return 0;\n',
     '', STOPPED),
    ('a-finish-asks-for-no-frame-in-a-frame', YONDER,
     '        if (motion_finish_due(c))\n            return 0;\n',
     '', STOPPED),
    ('a-pause-is-said-before-the-finish', YONDER,
     '    if (motion_finish_owed(&g.page))\n        return false;\n',
     '', STOPPED),
    ('a-pause-is-said-before-the-finish-in-a-frame', YONDER,
     '    if (diag != NULL && !motion_finish_owed(c) && !c->motion_owed_finish)',
     '    if (diag != NULL)', STOPPED),
    # What a stopped page says.
    ('what-the-layouts-ended-is-not-said', YONDER,
     '                motion->ended_by |= STOPPED_LAYOUTS;\n',
     '                motion->ended_by |= 0;\n', STOPPED),
    ('what-the-ticks-ended-is-not-said', YONDER,
     '                motion->ended_by |= STOPPED_TICKS;\n',
     '                motion->ended_by |= 0;\n', STOPPED),
    ('running-layouts-are-said-to-have-ended-one', YONDER,
     '            if ((stopped & STOPPED_LAYOUTS) != 0 && flow_transitions_ended(fresh, false))',
     '            if (flow_transitions_ended(fresh, false))', STOPPED),
    ('any-ending-is-the-ticks', YONDER,
     '            if (flow_transitions_ended(fresh, true))',
     '            if (flow_transitions_ended(fresh, false))', STOPPED),
    ('a-page-let-go-remembers-what-it-ended', YONDER,
     '        motion->ended_by &= stopped;\n',
     '', STOPPED),
    ('a-half-let-go-with-animations-off-remembers', YONDER,
     '        motion->ended_by &= stopped;\n',
     '        if (s_animations) motion->ended_by &= stopped;\n', STOPPED),
    ('a-zoom-is-said-to-be-the-rules', YONDER,
     '        if (s_animations && !zoomed) {',
     '        if (s_animations) {', STOPPED),
    ('animations-off-are-said-to-be-the-rules', YONDER,
     '        if (s_animations && !zoomed) {',
     '        if (!zoomed) {', STOPPED),
    ('one-half-is-said-for-what-the-other-ended', YONDER,
     '    bool tick_ended = tick_over && (m->ended_by & STOPPED_TICKS) != 0;',
     '    bool tick_ended = tick_over && m->ended_by != 0;', STOPPED),
    ('a-failed-half-hides-the-others-cost', YONDER,
     '        lay_stopped = lay_ended && !(lay_us == UINT64_MAX && tick_ended && tick_may);',
     '        lay_stopped = lay_ended;', STOPPED),
    ('what-a-layout-ended-is-lost-with-its-copy', YONDER,
     '        Motion *motion = reclaim != NULL ? &reclaim->motion : &p->motion;',
     '        Motion *motion = &p->motion;', STOPPED),
    ('too-slow-is-said-over-a-pause', YONDER,
     '    if (lay_stopped || tick_stopped) {\n        says',
     '    if ((lay_stopped || tick_stopped) && !ended) {\n        says', STOPPED),
    ('ticks-that-move-on-are-not-some', YONDER,
     '        *some = !lay_ends || (tick_owed && !tick_over);',
     '        *some = !lay_ends;', STOPPED),
    ('ticks-alone-stopped-are-all', YONDER,
     '        *some = !lay_ends || (tick_owed && !tick_over);',
     '        *some = tick_owed && !tick_over;', STOPPED),
    ('a-failed-frame-is-timed', YONDER,
     '    if (cost_us == UINT64_MAX) {\n        os64_strcopy(out, cap, "a frame failed");',
     '    if (false) {\n        os64_strcopy(out, cap, "a frame failed");', STOPPED),
    ('a-failed-frame-is-on-the-row', YONDER,
     '    else if (says == MOTION_SAYS_SLOW)',
     '    else if (says != MOTION_SAYS_NOTHING)', STOPPED),
    ('a-frame-with-nothing-moving-says-nothing', YONDER,
     '    if (!c->moving)\n        frame_pause_said(c);\n',
     '', STOPPED),
    # The quickest layout since a page arrived is what it is judged by
    # before its first animation frame, and which layouts count.
    ('least-is-the-last', YONDER,
     '    if (p->least_ticks == 0 || ticks < p->least_ticks)', '    if (true)', STOPPED),
    ('least-is-the-first', YONDER,
     '    if (p->least_ticks == 0 || ticks < p->least_ticks)', '    if (p->least_ticks == 0)', STOPPED),
    ('least-takes-a-refused-layout', YONDER,
     '    if (!laid || p->laid_width <= 0 ||', '    if ((!laid && p->tree == NULL) || p->laid_width <= 0 ||', STOPPED),
    ('least-takes-a-frame-of-no-size', YONDER,
     '    if (!laid || p->laid_width <= 0 || p->laid_height <= 0 ||', '    if (!laid ||', STOPPED),
    ('least-takes-an-unfinished-layout', YONDER,
     ' || flow_incomplete(p->tree) || p->tree == shown)\n        return;\n    if (ticks == 0)',
     ' || p->tree == shown)\n        return;\n    if (ticks == 0)', STOPPED),
    ('least-takes-the-shown-tree-restyled', YONDER,
     ' || flow_incomplete(p->tree) || p->tree == shown)\n        return;\n    if (ticks == 0)',
     ' || flow_incomplete(p->tree) || (shown == NULL && false))\n        return;\n    if (ticks == 0)', STOPPED),
    ('least-waits-for-the-rate', YONDER,
     '    if (s_counter_per_ms == 0)\n        (void)counter_per_ms();\n}', '}', STOPPED),
    ('least-lost-at-a-pages-next-layout', YONDER,
     '        p->least_ticks = next.least_ticks;\n', '', STOPPED),
    ('least-outlives-a-frames-document', YONDER,
     '    c->laid_ticks = c->least_ticks = 0;\n', '    c->laid_ticks = 0;\n', STOPPED),
    ('least-outlives-its-first-frame', YONDER,
     '    return p->motion.layout.had ? p->motion.layout.us : counter_us(p->least_ticks);',
     '    return counter_us(p->least_ticks);', STOPPED),
]

caught, missed, unbuilt = [], [], []
for name, rel, old, new, cases in mutants:
    if args.only and not any(o in name for o in args.only.split(',')):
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
                result = subprocess.run(['bash', '-c', cases], cwd=root, stdout=out, stderr=out,
                                        timeout=CASE_SECONDS)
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

print(f'\ntransitions mutants: {len(caught)} caught, {len(missed)} missed, {len(unbuilt)} did not build')
if missed:
    print('missed: ' + ', '.join(missed))
if unbuilt:
    print('did not build: ' + ', '.join(unbuilt))
sys.exit(1 if missed or unbuilt else 0)
