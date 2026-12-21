#!/usr/bin/env python3
"""One deliberate break at a time to CSS transitions running and sending
their events (TRANSITIONS.md §§ 5-8, slices T2 and T3): transition.c's
rules, the records on the timeline and their clock, the transitions' step
in libflow's styles, the reads between writes that must restyle (N2) and
the restyles that must decline (N1), yonder's choice of which layouts are
style change events, and libdom's seen table, phase table and order of
the events — against the cases that state those rules: libflow's
--transitions and --restyle runs, the yonder window's host, and the DOM
host's web animations and frames door parts. A mutant
is CAUGHT when they fail, MISSED when they pass, which means a test is
missing and gets written. A build failure is neither.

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
`trn.skip`).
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
PENDING = 'userland/libflow/pending.inc'
RESTYLE = 'userland/libflow/restyle.inc'
YONDER = 'userland/apps/yonder/yonder.c'
GARB = 'userland/libgarb/cascade.c'
WA = 'userland/libdom/webanimation.c'
KEEP = 'userland/libdom/window_keep.inc'

TRANS = 'bash tools/test_libflow_host.sh --transitions'
REST = 'bash tools/test_libflow_host.sh --restyle'
WINDOW = 'YONDER_TRANSITIONS_ONLY=1 bash tools/test_yonder_scripts_host.sh'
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
     '    bool finish = c->env->animations_off || c->env->transitions_finish;',
     '    bool finish = c->env->transitions_finish;', TRANS),
    ('a-zoom-finishes-nothing', STYLE,
     '    bool finish = c->env->animations_off || c->env->transitions_finish;',
     '    bool finish = c->env->animations_off;', TRANS),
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
     '        if (r->state != F_TR_CANCELLED && !r->outdated)\n            (void)f_transition_value(r, now, before, alloc, ctx);',
     '        if (r->state != F_TR_CANCELLED && !r->outdated && tr_state(r, now) != F_TR_FINISHED)\n'
     '            (void)f_transition_value(r, now, before, alloc, ctx);', TRANS),
    ('an-outdated-end-is-laid-in', MOTION,
     '        if (r->state != F_TR_CANCELLED && !r->outdated)\n',
     '        if (r->state != F_TR_CANCELLED)\n', TRANS),
    ('nothing-is-outdated', MOTION,
     '        if (fate[i] == F_TR_OUTDATE)\n            r->outdated = true;',
     '        (void)0;', TRANS),
    ('a-cancel-is-not-kept', MOTION,
     '        if (fate[i] == F_TR_CANCEL && (state == F_TR_PENDING || state == F_TR_RUNNING)) {\n'
     '            r->state = F_TR_CANCELLED;',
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
     '                                   .born_finished = r->born_finished, .started = !r->paused,',
     '                                   .started = !r->paused,', WINDOW),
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
     '    double start_at = run_at + (s->started ? fmax(s->delay, 0) : 0);',
     '    double start_at = run_at;', DOM),
    ('a-negative-delay-elapses-nothing', WA,
     '    double from = fmin(fmax(-s->delay, 0), s->active);',
     '    double from = 0;', DOM),
    ('an-end-elapses-from-its-start', WA,
     '        tr_queue(dom, s, "transitionend", phase == TR_AFTER ? s->active : from,',
     '        tr_queue(dom, s, "transitionend", phase == TR_AFTER ? s->active - from : from,', DOM),
    ('a-cancel-elapses-nothing', WA,
     '        if (was != TR_AFTER) tr_queue(dom, s, "transitioncancel", tr_active_at(s, r->cancel_ms), r->cancel_ms);',
     '        if (was != TR_AFTER) tr_queue(dom, s, "transitioncancel", 0, r->cancel_ms);', DOM),
    ('a-cancel-is-never-sent', WA,
     '        if (was != TR_AFTER) tr_queue(dom, s, "transitioncancel", tr_active_at(s, r->cancel_ms), r->cancel_ms);',
     '', DOM),
    ('one-gone-owes-no-cancel', WA,
     '            tr_queue(dom, first, "transitioncancel", tr_active_at(first, now), now);',
     '            (void)first;', DOM),
    ('a-step-nobody-hears-lists-nothing', WA,
     '        if (r.id > dom->wa_tr_listed) dom->wa_tr_listed = r.id;\n        if (!listening) continue;',
     '        if (!listening) continue;\n        if (r.id > dom->wa_tr_listed) dom->wa_tr_listed = r.id;', DOM),
    ('seeding-hears-what-a-step-listed', WA,
     '        tr_events(dom, &r, i, now, seeding && (r.id <= listed || r.settled));',
     '        (void)listed;\n        tr_events(dom, &r, i, now, seeding && r.settled);', DOM),
    ('seeding-quiets-what-this-step-lists', WA,
     '        tr_events(dom, &r, i, now, seeding && (r.id <= listed || r.settled));',
     '        (void)listed;\n        tr_events(dom, &r, i, now, seeding && (r.id <= dom->wa_tr_listed || r.settled));',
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
     '        tr_events(dom, &r, i, now, seeding && (r.id <= listed || r.settled));',
     '        tr_events(dom, &r, i, now, seeding && r.id <= listed);', DOM),
    ('a-listener-hears-the-past', WA,
     '        tr_events(dom, &r, i, now, seeding && (r.id <= listed || r.settled));',
     '        (void)listed; (void)seeding;\n        tr_events(dom, &r, i, now, false);', DOM),
    ('a-pending-one-is-not-due', WA,
     '    if (tr_heard && dom->wa_tr_pending) return 0;',
     '', DOM),
    ('a-transition-end-is-not-due', WA,
     '    return s->start + s->delay + s->active;\n}',
     '    return INFINITY;\n}', DOM),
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
