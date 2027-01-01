#!/usr/bin/env python3
"""Break realm ownership selections one at a time; compilation is not a kill.

Use tools/mutants_parallel.py test_js_realms_mutants.py:12 for isolated
workers, each with an unmodified passing baseline. Direct execution restores
the mutated source's exact original bytes after each case, including on
interruption.
"""
import argparse
import pathlib
import re
import subprocess

parser = argparse.ArgumentParser()
parser.add_argument('--only')
parser.add_argument('--logs', type=pathlib.Path, default=pathlib.Path('/tmp/js-realms-mutants'))
args = parser.parse_args()
root = pathlib.Path(__file__).resolve().parent.parent
args.logs.mkdir(parents=True, exist_ok=True)
RUNTIME = 'userland/libjs/runtime/runtime.c'
SUITE = 'tools/test_js_realms_host.sh'
mutants = [
    ('retirement-slot-reuse', 'realm->retired = true;\n    return OS64_JS_OK;',
     'realm->retired = true; runtime->realm_count--;\n    return OS64_JS_OK;'),
    ('staging-drains-siblings', 'step_job_group(runtime, &realm->setup_jobs, &context, NULL)',
     'step_job_group(runtime, NULL, &context, NULL)'),
    ('staging-aborts-siblings', 'while (JS_DiscardJobGroup(runtime->engine, &realm->setup_jobs) ||',
     'while (JS_DiscardJobGroup(runtime->engine, NULL) ||'),
    ('staging-untagged-jobs', 'JS_SetJobGroup(runtime->engine, &realm->setup_jobs)',
     'JS_SetJobGroup(runtime->engine, NULL)'),
    ('staging-early-activation', '!realm->staged || !realm->setup_complete || runtime->setup_realm != NULL',
     '!realm->staged || runtime->setup_realm != NULL'),
    ('staging-renews-job-budget', 'JSJobGroup *previous = JS_SetJobGroup(runtime->engine, &realm->setup_jobs);',
     'runtime->jobs = 0; JSJobGroup *previous = JS_SetJobGroup(runtime->engine, &realm->setup_jobs);'),
    ('retirement-allow-dead-owner',
     'bool retired_ok = !realm->retired || retired_runs || (removed_runs && realm->retired_by_removal);',
     'bool retired_ok = true;\n    (void)retired_runs;\n    (void)removed_runs;'),
    ('retirement-enqueue-context-owner',
     '    return job_context_eligible(runtime, info->owner, false, false) &&\n           job_context_eligible(runtime, info->activity, false, false);\n}',
     '    return job_context_eligible(runtime, info->context, false, false) &&\n           job_context_eligible(runtime, info->activity, false, false);\n}'),
    ('retirement-ignore-activity',
     '    return job_context_eligible(runtime, info->owner, false, false) &&\n           job_context_eligible(runtime, info->activity, false, false);\n}',
     '    return job_context_eligible(runtime, info->owner, false, false);\n}'),
    # Removal against navigation (job_eligible's table, the origin query).
    ('removal-renames-navigated', 'bool first = realm != NULL && !realm->retired;', 'bool first = realm != NULL;'),
    ('removal-navigation-sets-bit', 'realm->retired = true;\n    return OS64_JS_OK;\n}\n\nJS_PUBLIC os64_js_status_t os64_js_realm_retire_removed',
     'realm->retired = true; realm->retired_by_removal = true;\n    return OS64_JS_OK;\n}\n\nJS_PUBLIC os64_js_status_t os64_js_realm_retire_removed'),
    ('removal-closed-jobs-run', '!realm->failed && !realm->jobs_closed && retired_ok', '!realm->failed && retired_ok'),
    ('removal-close-ignored', '    realm->jobs_closed = true;\n    return OS64_JS_OK;', '    return OS64_JS_OK;'),
    ('removal-close-live-realm', '    if (!realm->retired) return status(outcome, OS64_JS_ADMISSION_REFUSED, "realm is not retired");\n', ''),
    ('removal-owner-any-retired', '(removed_runs && realm->retired_by_removal)', '(removed_runs)'),
    ('removal-owner-refused', '(removed_runs && realm->retired_by_removal)', '(false && removed_runs)'),
    ('removal-promise-incumbent-refused', 'return job_incumbent_capture_as(opaque, incumbent, true);',
     'return job_incumbent_capture_as(opaque, incumbent, false);'),
    ('removal-finalization-incumbent-admitted', 'return job_incumbent_capture_as(opaque, incumbent, false);',
     'return job_incumbent_capture_as(opaque, incumbent, true);'),
    ('removal-retired-incumbent-job-discarded', 'job_context_eligible(runtime, incumbent, promise, promise);',
     'job_context_eligible(runtime, incumbent, promise, false);'),
    ('removal-finalization-job-as-promise', 'bool promise = info->activity == NULL;', 'bool promise = true;'),
    ('origin-refuses-retired', 'if (realm->retired && (!origin || realm->failed)) {',
     'if (realm->retired || (origin && false)) {'),
    ('settings-admits-retired', 'if (realm->retired && (!origin || realm->failed)) {',
     'if (realm->retired && (origin || realm->failed)) {'),
    ('retirement-charge-discard', 'runtime->discarded_jobs++;\n        return 2;', 'runtime->discarded_jobs++; runtime->jobs++;\n        return 2;'),
    ('retirement-execute-discard', '        (task ? JS_DiscardFinalizationTask : JS_DiscardJobGroup)(runtime->engine, group);',
     '        (task ? JS_ExecuteFinalizationTask : JS_ExecuteJobGroup)(runtime->engine, group, NULL);'),
    ('retirement-reset-budget', 'realm->retired = true;\n    return OS64_JS_OK;', 'realm->retired = true; runtime->jobs = 0;\n    return OS64_JS_OK;'),
    ('retirement-host-callback-bypass', 'if (callback_context != NULL && !job_context_eligible(runtime, callback_context, false, false))',
     'if (false && callback_context != NULL && !job_context_eligible(runtime, callback_context, false, false))'),
    ('admission-ignored-headroom', 'if (required_headroom > os64_js_heap_headroom(runtime))',
     'if (false && required_headroom > os64_js_heap_headroom(runtime))'),
    ('admission-wrapper-unaccounted', 'return runtime->allocator.allocation_limit - runtime->allocator.charged_bytes;',
     'return runtime->limits.memory_bytes - runtime->allocator.charged_bytes;'),
    ('admission-create-no-recheck', 'os64_js_realm_preflight(runtime, caller_abi, required_headroom, outcome);',
     'os64_js_realm_preflight(runtime, caller_abi, required_headroom > 0 ? 1 : 0, outcome);'),
    ('admission-masks-allocator-failure', 'if (runtime->allocator.failures != 0)',
     'if (false && runtime->allocator.failures != 0)'),
    ('loader-primary', 'char *name = realm->loader.resolve != NULL\n        ? realm->loader.resolve(realm->loader.opaque, base, specifier) : NULL;',
     'char *name = realm->loader.resolve != NULL\n        ? primary(runtime)->loader.resolve(primary(runtime)->loader.opaque, base, specifier) : NULL;'),
    ('module-list-primary', 'for (struct os64_js_module *m = realm->modules; m != NULL; m = m->next)',
     'for (struct os64_js_module *m = primary(realm->runtime)->modules; m != NULL; m = m->next)'),
    ('watcher-then-primary', 'JS_Call(context, realm->promise_then, promise, 2, args)',
     'JS_Call(context, primary(realm->runtime)->promise_then, promise, 2, args)'),
    ('output-handle-primary', 'os64_write(realm->output_handle, bytes, size)',
     'os64_write(primary(runtime)->output_handle, bytes, size)'),
    ('output-retired-refused', 'if (realm->staged || realm->failed)\n        return JS_ThrowTypeError(context, "output realm is not active");',
     'if (realm->staged || realm->failed || realm->retired)\n        return JS_ThrowTypeError(context, "output realm is not active");'),
    ('output-retired-unwritten', 'while (size != 0 && !realm->failed && !realm->staged && !observe(runtime)) {',
     'while (size != 0 && !realm->retired && !realm->failed && !realm->staged && !observe(runtime)) {'),
    ('console-depth-primary', 'console_text_open(&s, realm, indent_size(realm->console_depth));',
     'console_text_open(&s, realm, indent_size(primary(realm->runtime)->console_depth));'),
    ('exception-host-primary', 'os64_js_realm_t *realm = realm_for_context(runtime, context);\n    if (realm == NULL) jsport_fatal("exception context membership", __FILE__, __LINE__);',
     'os64_js_realm_t *realm = primary(runtime);\n    if (realm == NULL) jsport_fatal("exception context membership", __FILE__, __LINE__);'),
    ('late-module-owner-primary', 'caught(runtime, module->realm->context, reason);',
     'caught(runtime, primary(runtime)->context, reason);'),
    ('rejection-owner-primary', '*item = (Rejection){.realm_index = (uint32_t)(realm - runtime->realms),',
     '*item = (Rejection){.realm_index = 0,'),
    ('classic-run-primary', '    os64_js_runtime_t *runtime = realm != NULL ? realm->runtime : NULL;\n    return complete_run(runtime, eval_text(realm, source, length, source_name, NULL, outcome), outcome);',
     '    os64_js_runtime_t *runtime = realm != NULL ? realm->runtime : NULL;\n    return complete_run(runtime, eval_text(primary(runtime), source, length, source_name, NULL, outcome), outcome);'),
    ('handled-removal-scoped', 'if (place != NULL) {\n        if (handled) {',
     'if (place != NULL) {\n        if (handled && &runtime->realms[(*place)->realm_index] == realm_for_context(runtime, context)) {'),
    ('nested-budget-reset', '.borrowed = borrowed, .inherited = runtime->turn, .nested = nested};',
     '.borrowed = borrowed, .inherited = false, .nested = nested};'),
    ('console-owner-caller', 'os64_js_realm_t *realm = data_realm(context, data[2]);',
     'os64_js_realm_t *realm = JS_GetContextOpaque(context);'),
]
# The mutants whose site is in a file runtime.c includes, not in runtime.c.
ELSEWHERE = {'console-depth-primary': 'userland/libjs/runtime/console.inc'}
failed = False
for name, old, new in mutants:
    if args.only and args.only not in name:
        continue
    source = root / ELSEWHERE.get(name, RUNTIME)
    original = source.read_bytes()
    text = original.decode()
    if text.count(old) != 1:
        raise SystemExit(f'{name}: expected one mutation site, got {text.count(old)}')
    try:
        source.write_text(text.replace(old, new))
        with (args.logs / f'{name}.log').open('w') as log:
            try:
                result = subprocess.run(['bash', SUITE], cwd=root, stdout=log, stderr=subprocess.STDOUT, timeout=600)
            except subprocess.TimeoutExpired:
                print(f'{name}: timed out', flush=True)
                failed = True
                continue
        output = (args.logs / f'{name}.log').read_text()
        if re.search(r'(?<!runtime )error:|undefined reference|not found|No such file', output):
            verdict = 'did not build'
        elif result.returncode == 0:
            verdict = 'MISSED'
        elif re.search(r'FAIL:|ERROR: AddressSanitizer|runtime error:|libjs: engine invariant failure:', output):
            verdict = 'caught'
        else:
            verdict = 'unclassified failure'
        print(f'{name}: {verdict}', flush=True)
        failed |= verdict != 'caught'
    finally:
        source.write_bytes(original)
        if source.read_bytes() != original:
            raise SystemExit(f'{source.name} restoration failed')
raise SystemExit(failed)
