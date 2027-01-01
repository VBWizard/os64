#!/usr/bin/env python3
"""One deliberate break at a time to Web Animations' slices A and B
(WEB_ANIMATIONS.md): libdom's Animation state machine, its promises,
events and holds, keyframe and timing processing, the effects it
publishes, KeyframeEffect as an object of its own, the removal of
replaced animations and commitStyles; yonder's keeping of a binding a tree may still read, and the
scripts a measured layout reads; libflow's script effects under
`display: none`; B2's composite add and accumulate, CSSAnimation driving
libflow's record, and the CSS animation events. A mutant is CAUGHT when one of its harnesses fails, MISSED
when they all pass, which means a test is missing and gets written. A build
failure is neither.

Each mutant is applied to the worktree's copy of its file, its harnesses
are run, and the file is put back from the bytes read before the change —
checked byte for byte — whatever happens. Nothing else is touched. Run it
from a clean tree, one run at a time, or through tools/mutants_parallel.py.
"""
import argparse
import pathlib
import re
import subprocess
import sys

parser = argparse.ArgumentParser()
parser.add_argument('--logs', type=pathlib.Path, default=pathlib.Path('/tmp/web-animations-mutants'))
parser.add_argument('--only', help='run the mutants whose name contains this')
args = parser.parse_args()
root = pathlib.Path(__file__).resolve().parent.parent
args.logs.mkdir(parents=True, exist_ok=True)

WA_C = 'userland/libdom/webanimation.c'
SCRIPTS_C = 'userland/apps/yonder/scripts.c'
YONDER_C = 'userland/apps/yonder/yonder.c'
STYLE_C = 'userland/libflow/style.c'
DOM = 'tools/test_dom_host.sh --web-animations'
YON = 'tools/test_yonder_scripts_host.sh'
FLOW = 'tools/test_libflow_host.sh'
FLOW_FX = 'tools/test_libflow_host.sh --script-effects'
FLOW_MOTION = 'tools/test_libflow_host.sh --motion'
MOTION_C = 'userland/libflow/motion.c'
FLOW_C = 'userland/libflow/flow.c'

mutants = [
    # ── The state machine ───────────────────────────────────────────────
    ('seek-unconstrained-is-current', WA_C, 'double unconstrained = did_seek ? current_time(a)',
     'double unconstrained = false ? current_time(a)', [DOM]),
    ('finished-needs-start', WA_C,
     'if (!isnan(unconstrained) && !isnan(a->start) && !a->pending_play && !a->pending_pause) {',
     'if (!isnan(unconstrained) && !a->pending_play && !a->pending_pause) {', [DOM]),
    ('seek-completes-pause', WA_C, '    if (silently_set(ctx, a, seek) < 0) return -1;\n    if (a->pending_pause) {',
     '    if (silently_set(ctx, a, seek) < 0) return -1;\n    if (false) {', [DOM]),
    ('finish-notifies-at-once', WA_C, '    update_finished(ctx, a, true, true);\n    return 0;',
     '    update_finished(ctx, a, true, false);\n    return 0;', [DOM]),
    ('notify-still-finished', WA_C, '    if (play_state(a) != WA_FINISHED || a->finished_done) return;',
     '    if (a->finished_done) return;', [DOM]),
    ('unfinished-new-promise', WA_C, '    if (!finished && a->finished_done) {', '    if (false) {', [DOM]),
    ('cancel-rejects-ready', WA_C,
     '            promise_call(ctx, a->ready_reject, reason);\n            mark_handled(a->dom, ctx, a->ready);',
     '            mark_handled(a->dom, ctx, a->ready);', [DOM]),
    ('cancel-fires', WA_C, '        queue_event(ctx, a, "cancel", NAN, wa_now(a->dom), wa_now(a->dom));\n', '', [DOM]),
    ('reverse-seeks-end', WA_C, '        seek = end;\n    } else if (rate == 0 && isnan(t)) {',
     '        seek = 0;\n    } else if (rate == 0 && isnan(t)) {', [DOM]),
    ('hold-goes-without-seek', WA_C,
     '            if (did_seek && !isnan(a->held)) a->start = wa_now(a->dom) - a->held / a->rate;\n'
     '            a->held = NAN;',
     '            if (did_seek && !isnan(a->held)) a->start = wa_now(a->dom) - a->held / a->rate;\n'
     '            if (did_seek) a->held = NAN;', [DOM]),
    ('pause-of-paused-nothing', WA_C, '    if (a->pending_pause || play_state(a) == WA_PAUSED) return 0;',
     '    if (a->pending_pause) return 0;', [DOM]),
    ('publish-only-on-change', WA_C, '    if (a->published && same_time(a->pub_held, a->held)',
     '    if (false && a->published && same_time(a->pub_held, a->held)', [DOM]),
    ('relevant-rate-zero', WA_C, '    return a->rate > 0 ? k.phase == GARB_PHASE_BEFORE',
     '    return a->rate >= 0 ? k.phase == GARB_PHASE_BEFORE', [DOM]),
    ('time-not-negative-zero', WA_C, 'JS_NewFloat64(ctx, t + 0.0);', 'JS_NewFloat64(ctx, t);', [DOM]),
    # ── Events ──────────────────────────────────────────────────────────
    ('events-by-schedule', WA_C, '    return isnan(e->scheduled) ? -INFINITY : e->scheduled;',
     '    return isnan(e->scheduled) ? -INFINITY : 0;', [DOM]),
    ('finish-scheduled-at-end', WA_C,
     'double scheduled = !isnan(a->start) && a->rate != 0 ? a->start + end / a->rate : NAN;',
     'double scheduled = ((void)end, wa_now(a->dom));', [DOM]),
    # ── Holding and letting go ──────────────────────────────────────────
    ('live-while-running', WA_C,
     '    if (a->pending_play || a->pending_pause || play_state(a) == WA_RUNNING) return true;\n    return a->replace',
     '    if (a->pending_play || a->pending_pause) return true;\n    return a->replace', [DOM]),
    ('busy-while-running', WA_C,
     '        if (a->pending_play || a->pending_pause || play_state(a) == WA_RUNNING) return true;',
     '        if (a->pending_play || a->pending_pause) return true;', [DOM]),
    ('sweep-lets-go', WA_C, '            if (!wa_live(a)) {', '            if (false) {', [DOM]),
    ('hold-unmarked', WA_C, '    JS_MarkValue(rt, a->effect, mark);\n    JS_MarkValue(rt, a->ready, mark);',
     '    JS_MarkValue(rt, a->effect, mark);\n    JS_MarkValue(rt, a->hold, mark);\n    JS_MarkValue(rt, a->ready, mark);',
     [DOM]),
    ('release-by-generation', WA_C, '        if (d->died < oldest) {', '        if (d->died <= oldest) {', [DOM]),
    ('drain-buries', WA_C, '    data_bury(dom, e->data);\n    e->data = NULL;',
     '    data_free(dom, e->data);\n    e->data = NULL;', [YON]),
    # ── Keyframes and timing ────────────────────────────────────────────
    ('every-easing-parsed', WA_C,
     '        for (size_t i = 0; r == 0 && i < n[1]; i++) r = easing_of(ctx, items[1][i], &easings[i]);',
     '        for (size_t i = 0; r == 0 && i < n[1] && (int32_t)i < out->n; i++)\n'
     '            r = easing_of(ctx, items[1][i], &easings[i]);', [DOM]),
    ('easing-list-repeats', WA_C, '            out->v[i].easing = easings[(size_t)i % n[1]];',
     '            out->v[i].easing = easings[0];', [DOM]),
    ('places-are-no-offsets', WA_C,
     '        for (int32_t i = 0; i < out->n && (size_t)i < n[2]; i++) out->v[i].offset = offsets[i];',
     '        for (int32_t i = 0; i < out->n; i++) out->v[i].offset = out->v[i].place;\n'
     '        for (int32_t i = 0; i < out->n && (size_t)i < n[2]; i++) out->v[i].offset = offsets[i];', [DOM]),
    ('null-keyframe-empty', WA_C, '    bool empty = JS_IsNull(obj) || JS_IsUndefined(obj);', '    bool empty = false;',
     [DOM]),
    ('properties-by-name', WA_C, 'j > 0 && os64_strcmp(v[j - 1].idl, v[j].idl) > 0; j--) {',
     'j > 0 && os64_strcmp(v[j - 1].idl, v[j].idl) > 0 && false; j--) {', [DOM]),
    ('declarations-alone', WA_C, '        if (c == \'\\0\') return false;\n', '', [DOM]),
    ('lone-keyframe-at-end', WA_C, '    if (out->n == 1 && isnan(out->v[0].offset)) out->v[0].offset = 1;',
     '    if (out->n == 1 && isnan(out->v[0].offset)) out->v[0].offset = 0;', [DOM]),
    ('offsets-in-order', WA_C, '            if (out->v[i].offset < last) {',
     '            if (out->v[i].offset < last && false) {', [DOM]),
    ('members-webidl-order', WA_C,
     '"iterationStart", "iterations", "composite", "iterationComposite",\n                                           "pseudoElement", "id"};',
     '"iterationStart", "iterations", "composite", "iterationComposite",\n                                           "id", "pseudoElement"};',
     [DOM]),
    ('composite-checked', WA_C, '    if (!JS_IsUndefined(v) && enum_of(ctx, v, kComposites, 4, &w) < 0) return -1;',
     '    if (!JS_IsUndefined(v) && enum_of(ctx, v, kComposites, 4, &w) < 0) JS_FreeValue(ctx, JS_GetException(ctx));', [DOM]),
    ('pseudo-syntax-error', WA_C, '                    d_error(ctx, known ? "NotSupportedError" : "SyntaxError",',
     '                    d_error(ctx, known ? "NotSupportedError" : "NotSupportedError",', [DOM]),
    # ── What libflow is handed ──────────────────────────────────────────
    ('idle-not-handed', WA_C, 'a->replace != WA_REMOVED && play_state(a) != WA_IDLE;',
     'a->replace != WA_REMOVED;', [DOM]),
    ('start-on-face-clock', WA_C, '        fx->start_ms = a->start + a->dom->wa_face;',
     '        fx->start_ms = a->start;', [DOM]),
    ('change-touches', WA_C,
     '    if (wa_target(a) != NULL) (void)os64_html_touch(a->dom->document, (os64_html_node_t *)wa_target(a));\n}',
     '}', [YON]),
    ('frame-samples-timeline', 'userland/libdom/animation.c', '    double timestamp=d_web_animations_sample(dom,at);\n',
     '    double timestamp=(double)(at-dom->time_origin_us)/1000.0;\n',
     [DOM]),
    ('held-keeps-direction', 'userland/libflow/motion.c', '        return garb_clock_at(&x->timing, local, x->rate < 0);',
     '        return garb_clock_at(&x->timing, local, !x->held && x->rate < 0);', [FLOW]),
    ('eased-held-interval-now', 'userland/libflow/motion.c', '                       ? (isnan(base) || bent ? now',
     '                       ? (isnan(base) || (bent && false) ? now', [FLOW]),
    ('effect-easing-unbounds-shadow', STYLE_C,
     '        unbounded |= an->script != NULL && f_easing_overshoot(&an->script->timing.easing) > 0;\n', '', [FLOW]),
    ('sort-moves-the-entry', WA_C, 'j > 0 && os64_strcmp(v[j - 1].idl, v[j].idl) > 0; j--) {',
     'j > 0 && os64_strcmp(v[j - 1].idl, v[n].idl) > 0; j--) {', [DOM]),
    ('side-effects-by-direction', 'userland/libflow/motion.c',
     '        bool current = k.phase == GARB_PHASE_ACTIVE || (rate > 0 && k.phase == GARB_PHASE_BEFORE) ||\n'
     '                       (rate < 0 && k.phase == GARB_PHASE_AFTER);',
     '        bool current = ((void)rate, k.phase != GARB_PHASE_AFTER);', [FLOW]),
    ('unknown-properties-unread', WA_C,
     ' &&\n                      garb_prop_animatable_named(p->css, os64_strlen(p->css), false))) {', ')) {', [DOM]),
    ('non-animatable-unread', WA_C,
     '                      garb_prop_animatable_named(p->css, os64_strlen(p->css), false))) {',
     '                      garb_prop_known(p->css, os64_strlen(p->css), false))) {', [DOM]),
    ('float-names-no-property', WA_C,
     '    if (os64_streq(idl, "float") || os64_streq(idl, "offset")) return false;\n', '', [DOM]),
    ('transition-longhand-not-animatable', 'userland/libgarb/props.c',
     '    case GARB_TRANSITION_DURATION:\n', '', [DOM]),
    ('animation-longhand-not-animatable', 'userland/libgarb/props.c',
     'bool garb_prop_animatable(garb_prop_t prop)\n{\n    switch (prop) {\n    case GARB_ANIMATION_NAME:\n',
     'bool garb_prop_animatable(garb_prop_t prop)\n{\n    switch (prop) {\n', [DOM]),
    ('will-change-not-animatable', 'userland/libgarb/props.c', '    case GARB_WILL_CHANGE:\n        return false;',
     '        return false;', [DOM]),
    ('handled-through-intrinsic', WA_C,
     '    JSValue r = JS_Call(ctx, dom->wa_promise_then->value, promise, 2, args);',
     '    (void)dom;\n    JSValue then = JS_GetPropertyStr(ctx, promise, "then");\n'
     '    JSValue r = JS_IsFunction(ctx, then) ? JS_Call(ctx, then, promise, 2, args) : JS_UNDEFINED;\n'
     '    JS_FreeValue(ctx, then);', [DOM]),
    ('below-zero-first-frame', 'userland/libflow/motion.c', '    if (progress < 0 && zeros > 1) {',
     '    if (progress < 0 && zeros > 1 && false) {', [FLOW]),
    ('narrower-declaration-wins', WA_C, '                        if (k < ranks[had]) {',
     '                        if (k >= ranks[had]) {', [DOM]),
    # ── yonder ──────────────────────────────────────────────────────────
    ('orphan-waits-for-trees', SCRIPTS_C, '    if (!standing) {\n        os64_dom_free(s->retired_dom);',
     '    if (true) {\n        os64_dom_free(s->retired_dom);', [YON]),
    ('retire-keeps-held', SCRIPTS_C, '    if (os64_dom_effects_held(s->dom) && s->retired_dom == NULL)',
     '    if (false && s->retired_dom == NULL)', [YON]),
    ('measured-reads-stream-scripts', YONDER_C, '    s_measuring.scripts = page_scripts(p);\n', '', [YON]),
    # ── libflow ─────────────────────────────────────────────────────────
    ('script-effects-under-none', STYLE_C,
     '        if (!animate(c, n, &sp, &ua, parent, item, root, &motion))\n            return NULL;',
     '        if (sp.s.display != FLOW_DISPLAY_NONE && !animate(c, n, &sp, &ua, parent, item, root, &motion))\n'
     '            return NULL;', [FLOW]),
    ('css-animations-end-under-none', STYLE_C,
     '    bool shown = tl != NULL && sp->s.display != FLOW_DISPLAY_NONE;',
     '    bool shown = tl != NULL;', [FLOW]),
    # ── Slice B1: effects of their own, removal, commitStyles ──────────
    ('effect-stays-with-its-old-animation', WA_C,
     '    if (previous != NULL) set_effect(ctx, previous, JS_NULL);\n', '    (void)previous;\n', [DOM]),
    ('given-offset-is-the-computed-one', WA_C,
     'isnan(d->kept[i].given) ? JS_NULL : JS_NewFloat64(ctx, d->kept[i].given)',
     'JS_NewFloat64(ctx, d->frames[i].offset)', [DOM]),
    ('unparsed-value-given-back', WA_C,
     '                if (k > 0 || holds_var(piece)) accepted[this_piece] = true;',
     '                if (k > 0 || holds_var(piece) || true) accepted[this_piece] = true;', [DOM]),
    ('custom-property-not-given-back', WA_C,
     '                if (garb_decl_is_custom(&p->items[j].decl)) {\n                    accepted[this_piece] = true;',
     '                if (garb_decl_is_custom(&p->items[j].decl)) {', [DOM]),
    ('update-timing-not-atomic', WA_C,
     '        if (timing_of(ctx, arg, &timing, &spec, WA_TIMING_UPDATE) < 0) return JS_EXCEPTION;\n',
     '        int refused = timing_of(ctx, arg, &timing, &spec, WA_TIMING_UPDATE);\n'
     '        if (refused < 0) {\n'
     '            JSValue delay = JS_GetPropertyStr(ctx, arg, "delay");\n'
     '            if (e->data != NULL) (void)JS_ToFloat64(ctx, &e->data->fx.timing.delay_ms, delay);\n'
     '            JS_FreeValue(ctx, delay);\n'
     '            return JS_EXCEPTION;\n'
     '        }\n', [DOM]),
    ('fill-auto-forgotten', WA_C, '                    ns.fill_auto = w == 4;', '                    ns.fill_auto = false;', [DOM]),
    ('number-duration-still-auto', WA_C,
     '        t->duration_ms = d;\n        spec->duration_auto = false;', '        t->duration_ms = d;', [DOM]),
    ('new-keyframes-lose-the-timing', WA_C, '        d->fx.timing = e->data->fx.timing;\n', '', [DOM]),
    ('removed-effect-still-drawn', WA_C,
     'wa_data(a) != NULL && a->replace != WA_REMOVED && play_state(a) != WA_IDLE;',
     'wa_data(a) != NULL && play_state(a) != WA_IDLE;', [DOM]),
    ('replacement-ignores-the-target', WA_C,
     '                if (wa_target(v[j]) != wa_target(a)) continue;\n', '', [DOM]),
    ('persisted-is-removed', WA_C,
     '        if (a->replace != WA_ACTIVE) continue;', '        if (a->replace == WA_REMOVED) continue;', [DOM]),
    ('remove-event-not-queued', WA_C,
     '        queue_event(ctx, a, "remove", current_time(a), wa_now(dom), wa_now(dom));\n', '', [DOM]),
    ('running-is-replaceable', WA_C,
     '           play_state(a) == WA_FINISHED && wa_clock(a).in_effect;', '           wa_clock(a).in_effect;', [DOM]),
    ('removed-not-in-get-animations', WA_C,
     '        if (a->css_id != 0 || target == NULL || a->replace == WA_REMOVED || !wa_relevant(a)) continue;',
     '        if (a->css_id != 0 || target == NULL || !wa_relevant(a)) continue;', [DOM]),
    ('css-listed-twice', WA_C,
     '        if (a->css_id != 0 || target == NULL || a->replace == WA_REMOVED || !wa_relevant(a)) continue;',
     '        if (target == NULL || a->replace == WA_REMOVED || !wa_relevant(a)) continue;', [DOM]),
    ('persist-does-not-restyle', WA_C,
     '            a->replace = WA_PERSISTED;\n            wa_restyle(a);', '            a->replace = WA_PERSISTED;', [DOM]),
    ('commit-writes-nothing', WA_C,
     "        JSValue done = text[0] != '\\0' ? d_style_write", "        JSValue done = false ? d_style_write", [DOM]),
    ('commit-unrendered-allowed', WA_C,
     '    if (!rendered) {\n        d_error(ctx, "InvalidStateError"', '    if (!rendered && false) {\n        d_error(ctx, "InvalidStateError"', [DOM]),
    ('no-timeline-starts', WA_C, '            if (a->no_timeline) continue;\n', '', [DOM]),
    ('moved-effect-not-rechecked', WA_C,
     '    a->published = false;\n    /* Which effect, target or keyframes it has moves what replaces what. */\n    a->dom->wa_replace_check = true;',
     '    a->published = false;', [DOM]),
    ('two-arguments-copy', WA_C, '    DWaEffect *source = argc == 1 ? fx_state(argv[0]) : NULL;',
     '    DWaEffect *source = argc >= 1 ? fx_state(argv[0]) : NULL;', [DOM]),
    ('no-timeline-not-kept', WA_C, '    if (a->no_timeline) return a->replace != WA_REMOVED && wa_relevant(a);',
     '    if (a->no_timeline) return false;', [DOM]),
    ('commit-ancestor-ignored', WA_C,
     'n != NULL && n->kind == OS64_HTML_ELEMENT; n = n->parent) {', 'n != NULL && n->kind == OS64_HTML_ELEMENT; n = NULL) {', [DOM]),
    ('commit-contents-allowed', WA_C, ' || (n == target && os64_streq(word, "contents"));', ' || (n == target && false);', [DOM]),
    ('detached-replaceable', WA_C, '           d_in_window_tree(a->dom, wa_target(a)) && wa_data(a) != NULL &&',
     '           wa_data(a) != NULL &&', [DOM]),
    ('animation-subclass-ignored', WA_C,
     '    JSValue object = JS_IsObject(prototype) ? JS_NewObjectProtoClass(ctx, prototype, cid)',
     '    JSValue object = false ? JS_NewObjectProtoClass(ctx, prototype, cid)', [DOM]),
    ('effect-subclass-ignored', WA_C, '                   : JS_IsObject(prototype) ? JS_NewObjectProtoClass(ctx, prototype, id)',
     '                   : false ? JS_NewObjectProtoClass(ctx, prototype, id)', [DOM]),
    ('no-timeline-keeps-stepping', WA_C, '        if (a->no_timeline) continue;\n        if (a->pending_play', '        if (a->pending_play', [DOM]),
    ('target-set-not-republished', WA_C,
     '        e->element = element;\n        effect_changed(ctx, e, false);', '        e->element = element;', [DOM]),
    # ── B2: composite add and accumulate, iterationComposite ───────────
    ('composite-auto-is-replace', WA_C,
     'd->kept[i].composite == WA_COMPOSITE_AUTO ? e->composite : d->kept[i].composite;',
     'd->kept[i].composite == WA_COMPOSITE_AUTO ? WA_COMPOSITE_REPLACE : d->kept[i].composite;', [DOM]),
    ('iteration-composite-ignored', WA_C,
     'd->fx.iteration_accumulate = e->iteration_composite == WA_COMPOSITE_ACCUMULATE;',
     'd->fx.iteration_accumulate = false;', [DOM]),
    ('rotations-not-composed', MOTION_C,
     '    } else if (u->fn == FLOW_FN_ROTATE && v->fn == FLOW_FN_ROTATE && !accumulate) {',
     '    } else if (u->fn == FLOW_FN_ROTATE && v->fn == FLOW_FN_ROTATE && !accumulate && false) {', [FLOW_FX]),
    ('adding-ends-mask-underneath', MOTION_C,
     'if (!s.implicit && !e.implicit && an->frames[s.frame].composite == GARB_COMPOSITE_REPLACE &&\n'
     '                an->frames[e.frame].composite == GARB_COMPOSITE_REPLACE)',
     'if (!s.implicit && !e.implicit)', [FLOW_FX]),
    ('accumulate-first-pass-overridden', MOTION_C, 'e.frame, resolved_first(p) ? NULL : look->out);',
     'e.frame, look->out);', [FLOW_FX]),
    ('css-cancel-elapsed-stale', WA_C,
     '            css_queue(dom, first, "animationcancel", seen_active_at(first, now), wa_now(dom));',
     '            css_queue(dom, first, "animationcancel", seen_active_at(first, first->start), wa_now(dom));', [DOM]),
    ('add-is-accumulate', MOTION_C, 'op == GARB_COMPOSITE_ACCUMULATE, look->alloc, look->ctx);',
     'true, look->alloc, look->ctx);', [FLOW_FX]),
    ('composite-not-applied', MOTION_C, '                    if (op != GARB_COMPOSITE_REPLACE)\n                        (void)add_prop(',
     '                    if (false)\n                        (void)add_prop(', [FLOW_FX]),
    ('iterations-not-accumulated', MOTION_C, '                    if (last != NULL)\n                        accumulate_onto(',
     '                    if (false)\n                        accumulate_onto(', [FLOW_FX]),
    ('accumulate-after-composite', MOTION_C,
     '                    if (last != NULL)\n                        accumulate_onto((garb_prop_t)p, &met[end], last, k.iteration, look);\n'
     '                    if (op != GARB_COMPOSITE_REPLACE)\n                        (void)add_prop((garb_prop_t)p, &under, &met[end], &met[end],\n'
     '                                       op == GARB_COMPOSITE_ACCUMULATE, look->alloc, look->ctx);',
     '                    if (op != GARB_COMPOSITE_REPLACE)\n                        (void)add_prop((garb_prop_t)p, &under, &met[end], &met[end],\n'
     '                                       op == GARB_COMPOSITE_ACCUMULATE, look->alloc, look->ctx);\n'
     '                    if (last != NULL)\n                        accumulate_onto((garb_prop_t)p, &met[end], last, k.iteration, look);', [FLOW_FX]),
    ('accumulate-once', MOTION_C, '    for (double n = fmin(floor(iterations), 0x1p62); n >= 1; n = floor(n / 2)) {',
     '    for (double n = fmin(floor(iterations), 1); n >= 1; n = floor(n / 2)) {', [FLOW_FX]),
    ('accumulate-capped', MOTION_C, '    for (double n = fmin(floor(iterations), 0x1p62); n >= 1; n = floor(n / 2)) {',
     '    for (double n = fmin(floor(iterations), 1000); n >= 1; n = floor(n / 2)) {', [FLOW_FX]),
    ('accumulate-implicit-underlying', MOTION_C, '    if (e.implicit)\n        return NULL;\n', '', [FLOW_FX]),
    ('implicit-end-not-accumulated', MOTION_C, '                    if (last == NULL && op == GARB_COMPOSITE_REPLACE)\n                        continue;',
     '                    if (op == GARB_COMPOSITE_REPLACE && (last == NULL || f->implicit))\n                        continue;', [FLOW_FX]),
    ('added-current-kept', MOTION_C, '                        look->out->current_colours &= (uint8_t)~FLOW_CURRENT_BACKGROUND;\n', '', [FLOW_FX]),
    ('colour-clamped-before-mix', MOTION_C, '        w.c[i] += n * x.c[i];', '        w.c[i] = fmin(w.c[i] + n * x.c[i], 255 * 255);', [FLOW_FX]),
    ('colour-not-accumulated', MOTION_C, '                        if (last != NULL && !isnan(k.iteration))\n',
     '                        if (false)\n', [FLOW_FX]),
    ('colour-not-composited', MOTION_C, '                        if (op != GARB_COMPOSITE_REPLACE)\n                            w[end] = wide_add(w[end], u, 1);',
     '                        if (op != GARB_COMPOSITE_REPLACE && false)\n                            w[end] = wide_add(w[end], u, 1);', [FLOW_FX]),
    ('implicit-accumulates-onto-under', MOTION_C, '                    if (last != NULL && f->implicit) {\n',
     '                    if (last != NULL && f->implicit && false) {\n', [FLOW_FX]),
    ('implicit-unadded-kind-takes-final', MOTION_C,
     '                        if (!add_prop((garb_prop_t)p, &under, &met[end], &met[end], false, look->alloc, look->ctx))\n                            met[end] = *f->style;\n',
     '                        (void)add_prop((garb_prop_t)p, &under, &met[end], &met[end], false, look->alloc, look->ctx);\n', [FLOW_FX]),
    ('records-in-name-order', MOTION_C, '    names = tmp;\n    bool ok = true;', '    bool ok = true;', [FLOW_MOTION]),
    ('scale-add-adds', MOTION_C, '            one->a[i] = u->a[i] * v->a[i];', '            one->a[i] = u->a[i] + v->a[i];',
     [FLOW_FX]),
    ('accumulate-unpaired-concatenates', MOTION_C, '    if (accumulate && !pairwise) {', '    if (false) {', [FLOW_FX]),
    ('script-frames-drop-iteration-accumulate', STYLE_C, '        an->iteration_accumulate = x->iteration_accumulate;',
     '        an->iteration_accumulate = false;', [FLOW_FX]),
    # ── B2: CSS animations a script drives ──────────────────────────────
    ('drive-not-scripted', MOTION_C, '        r->scripted = true;\n', '', [FLOW_MOTION]),
    ('scripted-not-carried', MOTION_C, '        r->scripted = was->scripted;\n', '', [FLOW_MOTION]),
    ('record-rate-ignored', MOTION_C, '    return r->paused ? r->hold : (now - r->start) * r->rate;',
     '    return r->paused ? r->hold : now - r->start;', [FLOW_MOTION]),
    ('record-backwards-ignored', MOTION_C, 'local_time(an->record, now), an->record->rate < 0);',
     'local_time(an->record, now), false);', [FLOW_MOTION]),
    ('canceled-applies', MOTION_C, '    return (an->record != NULL && !an->record->canceled) || an->script != NULL;',
     '    return an->record != NULL || an->script != NULL;', [FLOW_MOTION]),
    ('canceled-not-carried', MOTION_C, '        r->canceled = was->canceled;\n', '', [FLOW_MOTION]),
    ('css-push-skipped', WA_C, '    if (a->css) {\n        css_push(a);\n        return;', '    if (a->css) {\n        if (false) css_push(a);\n        return;', [DOM]),
    ('css-push-pause-as-running', WA_C, '    bool paused = !isnan(a->held), canceled = !paused && isnan(a->start);',
     '    bool paused = false, canceled = isnan(a->held) && isnan(a->start);', [DOM]),
    ('css-wrapper-not-kept', WA_C, '    if (a->css_id != 0) return true;\n', '', [DOM]),
    ('css-play-state-ignored', WA_C, '    if (r->style_paused != a->css_style_paused) {', '    if (false) {', [DOM]),
    ('css-timing-not-pulled', WA_C, '        a->css_timing = t;\n        d->fx.timing = t;', '        a->css_timing = t;', [DOM]),
    ('css-vanish-ignored', WA_C, '        if (a != NULL && a->css_id != 0) css_vanish(ctx, a);', '        if (a != NULL && a->css_id != 0 && false) css_vanish(ctx, a);', [DOM]),
    ('css-new-not-pending', WA_C, '    } else if (!r->canceled && r->start_ms > now) {', '    } else if (false && r->start_ms > now) {', [DOM]),
    ('css-step-before-pending', WA_C,
     '            held[n++] = JS_DupValue(ctx, a->target.value);\n        for (size_t i = 0; i < n; i++) {',
     '            held[n++] = JS_DupValue(ctx, a->target.value);\n'
     '        if (ctx != NULL) css_step(ctx, dom, (double)now, since);\n        for (size_t i = 0; i < n; i++) {', [DOM]),
    # ── B2: the CSS animation events ────────────────────────────────────
    ('css-events-skip-end-with-start', WA_C,
     '        css_queue(dom, s, "animationstart", from, css_when(dom, s, delay + from));\n'
     '        css_queue(dom, s, "animationend", to, css_when(dom, s, delay + to));\n    } else if (was == CSS_ACTIVE && phase == CSS_BEFORE)',
     '        css_queue(dom, s, "animationstart", from, css_when(dom, s, delay + from));\n'
     '    } else if (was == CSS_ACTIVE && phase == CSS_BEFORE)', [DOM]),
    ('css-iteration-elapsed-count', WA_C,
     '        double at = (k.iteration < s->iteration ? k.iteration + 1 : k.iteration) * s->timing.duration_ms;',
     '        double at = (k.iteration < s->iteration ? k.iteration + 1 : k.iteration);', [DOM]),
    ('css-iteration-back-uses-new-start', WA_C,
     '        double at = (k.iteration < s->iteration ? k.iteration + 1 : k.iteration) * s->timing.duration_ms;',
     '        double at = k.iteration * s->timing.duration_ms;', [DOM]),
    ('css-cancel-on-vanish-skipped', WA_C,
     '            css_queue(dom, first, "animationcancel", seen_active_at(first, now), wa_now(dom));\n', '', [DOM]),
    ('css-cancels-reversed', WA_C,
     '            DWaSeen *s = &dom->wa_seen[i];\n'
     '            if (s->pass != pass && s->place >= next && (first == NULL || s->place < first->place)) first = s;',
     '            DWaSeen *s = &dom->wa_seen[i];\n'
     '            if (s->pass != pass && s->place >= next && (first == NULL || s->place > first->place)) first = s;',
     [DOM]),
    ('css-place-not-kept', WA_C, '    double canceled_at = seen_active_at(s, now);\n    s->pass = dom->wa_css_pass;\n    s->place = place;',
     '    double canceled_at = seen_active_at(s, now);\n    s->pass = dom->wa_css_pass;\n    (void)place;', [DOM]),
    ('css-events-unsorted', WA_C, '        while (*at != NULL && !(event_when(e) < event_when(*at))) at = &(*at)->next;',
     '        while (*at != NULL && (event_when(e), true)) at = &(*at)->next;', [DOM]),
    ('css-events-do-not-bubble', WA_C, "d_event_new_proto(dom, ctx, proto->value, e->type, true,",
     "d_event_new_proto(dom, ctx, proto->value, e->type, false,", [DOM]),
    ('css-due-no-boundary', WA_C, '    if (local < delay) b = delay;', '    if (local < delay) b = INFINITY;', [DOM]),
    ('css-due-ignores-listener', WA_C, '    if (listening != dom->wa_css_listening || tr_heard',
     '    if (false || tr_heard', [DOM]),
    ('css-seed-loud', WA_C, 'css_events(dom, &r, i, now, seeding && r.start_ms <= since, pending);',
     'css_events(dom, &r, i, now, false && seeding && r.start_ms <= since, pending);', [DOM]),
    ('css-seed-paused-quiet', WA_C, 'css_events(dom, &r, i, now, seeding && r.start_ms <= since, pending);',
     'css_events(dom, &r, i, now, seeding && (r.paused || r.start_ms <= since), pending);', [DOM]),
    ('css-events-while-pending', WA_C, '    s->place = place;\n    if (pending) return;', '    s->place = place;\n    (void)pending;', [DOM]),
    ('css-seed-everything', WA_C, 'css_events(dom, &r, i, now, seeding && r.start_ms <= since, pending);',
     'css_events(dom, &r, i, now, seeding && (true || r.start_ms <= since), pending);', [DOM]),
    ('css-due-from-now', WA_C, 'double due = INFINITY, then = (double)dom->wa_last_step;',
     'double due = INFINITY, then = (double)dom->options.now_ms(dom->options.host_opaque);', [DOM]),
    # ── C: a pseudo-element's CSS animations ────────────────────────────
    ('pseudo-not-animated', STYLE_C,
     '    if (!animate(c, el, which, &sp, &ua, &of->style, of->lays_out_items, false, &moved, &motion))\n        return false;\n',
     '    (void)moved;\n', [FLOW_MOTION]),
    ('pseudo-records-seen-by-scripts', MOTION_C,
     '        FRecord *r = record_add(t, n, pseudo, an->timing.name.text, an->timing.name.len, was,\n'
     '                                pseudo == GARB_PSEUDO_NONE);',
     '        FRecord *r = record_add(t, n, pseudo, an->timing.name.text, an->timing.name.len, was, true);',
     [FLOW_MOTION]),
    ('pseudo-records-not-skipped', MOTION_C, '    const FRecord *r = t->records[t->seen[i]];',
     '    const FRecord *r = t->records[i];', [FLOW_MOTION]),
    ('pseudo-records-under-the-element', MOTION_C, '    return head == NULL || f_map_put(&t->by_node[pseudo], n, head);',
     '    return head == NULL || f_map_put(&t->by_node[0], n, head);', [FLOW_MOTION]),
    ('pseudo-boxes-the-element', FLOW_C, '    if (b->node == NULL || b->pseudo == GARB_PSEUDO_NONE)\n        return b->node;',
     '    if (true)\n        return b->node;', [FLOW_MOTION]),
    ('pseudo-first-box-unkeyed', FLOW_C, '    if (pseudo != GARB_PSEUDO_NONE && f_map_get(&bd->t->first, own) == NULL &&',
     '    if (false && f_map_get(&bd->t->first, own) == NULL &&', [FLOW_MOTION]),
    ('pseudo-group-the-element', FLOW_C, "        const os64_html_node_t *by = l->part == PART_OPEN ? box_styled_node(st, l->box) : NULL;",
     "        const os64_html_node_t *by = l->part == PART_OPEN && l->box->pseudo == GARB_PSEUDO_NONE ? l->box->node : NULL;",
     [FLOW_MOTION]),
    ('pseudo-faded-unpainted', STYLE_C,
     '    out->transparent = (sp.s.opacity == 0 && !(sp.s.animating & FLOW_WILL_OPACITY)) || of->transparent;',
     '    out->transparent = sp.s.opacity == 0 || of->transparent;', [FLOW_MOTION]),
    # ── C: a script takes the play state over ───────────────────────────
    ('take-over-not-by-play', WA_C, '    if (magic == A_PLAY || magic == A_PAUSE ||', '    if (magic == A_PAUSE ||', [DOM]),
    ('take-over-not-by-pause', WA_C, '    if (magic == A_PLAY || magic == A_PAUSE ||', '    if (magic == A_PLAY ||', [DOM]),
    ('take-over-by-any-reverse', WA_C, '(magic == A_REVERSE && flipped)', '(magic == A_REVERSE)', [DOM]),
    ('take-over-by-any-start', WA_C, '(magic == A_START && set && flipped)', '(magic == A_START && set)', [DOM]),
    ('take-over-not-by-start', WA_C, '(magic == A_START && set && flipped)', '(false && set && flipped)', [DOM]),
    ('take-over-ignored', WA_C, '    if (restyled && !a->css_overridden) {', '    if (restyled) {', [DOM]),
]

caught, missed, unbuilt = [], [], []
for name, rel, old, new, harnesses in mutants:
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
    codes = []
    try:
        path.write_text(text.replace(old, new))
        with log.open('w') as out:
            for harness in harnesses:
                script, *flags = harness.split()
                try:
                    result = subprocess.run(['bash', str(root / script), *flags], cwd=root, stdout=out, stderr=out,
                                            timeout=2400)
                    codes.append(result.returncode)
                except subprocess.TimeoutExpired:
                    codes.append('timeout')
                if codes[-1] != 0:
                    break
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
    elif any(code != 0 for code in codes):
        caught.append(name)
        verdict = 'caught'
    else:
        missed.append(name)
        verdict = 'MISSED'
    print(f'{name}: {verdict}', flush=True)

print(f'\nweb animations mutants: {len(caught)} caught, {len(missed)} missed, {len(unbuilt)} did not build')
if missed:
    print('missed: ' + ', '.join(missed))
if unbuilt:
    print('did not build: ' + ', '.join(unbuilt))
sys.exit(1 if missed or unbuilt else 0)
