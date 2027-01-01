#!/usr/bin/env python3
"""Exercise engine patch placement and refusal through the real preparer."""
import hashlib
import json
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[1]


class PrepareTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory(prefix='os64-js-prepare-')
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.lib = self.root / 'userland/libjs'
        self.lib.mkdir(parents=True)
        self.manifest = json.loads((ROOT / 'userland/libjs/manifest.json').read_text())
        for entry in self.manifest['retained_files'] + self.manifest['patches']:
            target = self.lib / entry['path']
            target.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(ROOT / 'userland/libjs' / entry['path'], target)
        (self.root / 'tools').mkdir()
        shutil.copyfile(ROOT / 'tools/js_prepare.py', self.root / 'tools/js_prepare.py')

    def prepare(self):
        # Rehash intentional fixture edits so the test reaches patch application.
        for entry in self.manifest['retained_files'] + self.manifest['patches']:
            entry['sha256'] = hashlib.sha256((self.lib / entry['path']).read_bytes()).hexdigest()
        (self.lib / 'manifest.json').write_text(json.dumps(self.manifest))
        return subprocess.run([sys.executable, str(self.root / 'tools/js_prepare.py'),
                               str(self.root / 'prepared')], text=True, capture_output=True)

    def test_pinned_series(self):
        result = self.prepare()
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        source = (self.root / 'prepared/quickjs.c').read_text()
        # 0007's arguments helper follows 0057's caller helper, which
        # follows the function 0007 was placed after.
        self.assertIn('return JS_EXCEPTION;\n}\n\n/* os64: the refusal of a function\'s legacy', source)
        self.assertIn('return JS_DupValue(ctx, frame->cur_func);\n}\n\n/* Browser compatibility:', source)
        self.assertIn('return JS_NULL;\n}\n\n#define GLOBAL_VAR_OFFSET', source)
        # 0008 hears a global miss at both ends of a lookup; 0029 tracks
        # the native hook without changing its placement.
        self.assertIn('        JS_ENGINE_CALLBACK_VOID(ctx->rt, ctx->global_miss(ctx->global_miss_opaque, '
                      'JS_AtomGetStr(ctx, buf, sizeof(buf), prop)));\n        return;\n    }\n', source)
        self.assertIn('                                                        JS_AtomGetStr(ctx, buf, sizeof(buf), prop)));\n}\n\n'
                      '/* os64: `flags` is JS_GET_PROPERTY_THROW_REF_ERROR', source)
        self.assertIn('js_hear_global_miss(ctx, obj, obj, atom); \\\n                            val = JS_UNDEFINED;',
                      source)
        # 0052 hears a marked object's miss inside 0008's hearing, behind
        # 0008's one test, and an object is made unmarked; 0064 hears it for
        # the receiver alone, or the receiver's walk resumed, by the handler
        # of the context that made the object named, and clears the
        # instance mark beside the other.
        miss = source[source.index('static void js_hear_global_miss('):]
        miss = miss[:miss.index('\n}\n')]
        self.assertLess(miss.index('js_census_named(missed, TRUE)'), miss.index('js_census_resumed(p, missed, prop)'))
        self.assertLess(miss.index('js_census_resumed(p, missed, prop)'), miss.index('js_census_realm(ctx, named)'))
        self.assertIn('    if (owner == NULL || owner->global_miss == NULL || owner->member_miss == NULL)\n'
                      '        return;\n', miss)
        self.assertNotIn('ctx->member_miss', miss)
        # A miss takes no fallback to the asking script's handlers: a
        # window's proxy answers a read through its own hook.
        self.assertNotIn('js_census_hearer', miss)
        self.assertIn('        js_hear_global_miss(ctx, obj, this_obj, prop);\n', source)
        self.assertIn('    p->script_record_is_module = 0;\n    p->member_miss_heard = 0;\n'
                      '    p->member_instances_heard = 0;\n', source)
        # 0064's instance test is the mark, then the shape's prototype and
        # its flags, before any walk, and a Proxy's prototype is never read;
        # the flags keep their word and JSObject its size.
        self.assertIn('    if (p->member_miss_heard)\n'
                      '        return p;\n'
                      '    if (!instances || p->class_id == JS_CLASS_PROXY)\n'
                      '        return NULL;\n'
                      '    proto = p->shape->proto;\n', source)
        self.assertIn('_Static_assert(sizeof(JSObject) == 72, "JSObject grew");\n', source)
        # The asking script is the nearest script on the stack, and its
        # context is what the census asks: a question and a listing need
        # one with a global-miss handler; a miss needs that only when a
        # script is on the stack, asked once the object is named and its
        # owner found.
        script = source[source.index('static JSContext *js_census_script_realm('):]
        script = script[:script.index('\n}\n')]
        self.assertIn('            return f->u.func.function_bytecode->realm;\n', script)
        self.assertNotIn('js_census_script_on_stack', source)
        self.assertLess(miss.index('js_census_realm(ctx, named)'), miss.rindex('js_census_script_realm(ctx)'))
        self.assertIn('        script = js_census_script_realm(ctx);\n'
                      '        if (script != NULL && script->global_miss == NULL)\n'
                      '            return;\n'
                      '        JS_ENGINE_CALLBACK_VOID(ctx->rt, ctx->global_miss(', miss)
        self.assertIn('JSContext *JS_GetNearestScriptContext(JSContext *ctx)\n{\n'
                      '    return js_census_script_realm(ctx);\n}\n', source)
        self.assertIn('    script = js_census_script_realm(ctx);\n'
                      '    if (script != NULL && script->global_miss == NULL)\n'
                      '        return;\n', miss)
        # A host's forward asks the whole chain, the object included.
        self.assertIn('    return js_census_chain_lacks(ctx, JS_VALUE_GET_OBJ(obj), prop, JS_CENSUS_WHOLE);\n', source)
        # 0053 keeps the frames on an Error, freed by the class's finalizer
        # (0054: only once its `stack` is in place), asks the frame's own
        # realm for a script's address, and lays out a host's own
        # implementation as native.
        self.assertIn('    { JS_ATOM_Error, js_error_finalizer, NULL }, /* JS_CLASS_ERROR */', source)
        self.assertIn('    if (p->class_id == JS_CLASS_ERROR && ret == 0) {\n'
                      '        js_error_capture_free(ctx->rt, p->u.opaque);\n'
                      '        p->u.opaque = capture;\n', source)
        self.assertIn('            if (b->is_host_implementation) {\n'
                      '                dbuf_printf(&dbuf, " (native)");\n', source)
        self.assertIn('                js_backtrace_put_file(b->realm, &dbuf, b->debug.filename, JS_TEXT_CSTRING);\n',
                      source)
        # 0054 lays out a v8 stack's frames when they are taken and its
        # first line at the first read, frees the frames' text with the lazy
        # property, and never lays an error out again where it is thrown.
        # The text that waits is escaped, the host's address too, and read
        # back whole.
        self.assertIn('            js_backtrace_put_file(b->realm, dbuf, b->debug.filename, JS_TEXT_ESCAPED);\n',
                      source)
        self.assertIn('    js_error_stack_autoinit, /* JS_AUTOINIT_ID_ERROR_STACK */\n', source)
        self.assertIn('    if (js_autoinit_get_id(pr) == JS_AUTOINIT_ID_ERROR_STACK)\n'
                      '        js_free_rt(rt, pr->u.init.opaque);\n', source)
        self.assertIn('                js_backtrace_put_v8(ctx, &dbuf, name, p, b, line_num1, col_num1);\n', source)
        self.assertIn('    if (ctx->error_dialect == JS_ERROR_DIALECT_V8 && p->u.opaque)\n'
                      '        return FALSE;\n', source)
        self.assertIn('    ctx->error_ctor = obj;\n', source)
        # 0055 words errors in V8's words under the v8 dialect, a stack
        # that ran out included, and takes the global InternalError away.
        self.assertIn('    return JS_ThrowRangeError(ctx, js_v8(ctx) ? JS_V8_STACK_OVERFLOW : "stack overflow");\n', source)
        # 0075: the parser and JSON.parse throw it too, once a parse, and
        # say nothing of the source after it.
        self.assertEqual(source.count('    if (s->stack_overflow || js_check_stack_overflow(s->ctx->rt, 0)) {\n'
                                      '        return js_parse_stack_overflow(s);\n'), 2)
        self.assertNotIn('js_parse_error(s, "stack overflow")', source)
        # A literal's compile that ran out is the parse's overflow too, told
        # by the mark libregexp's check leaves.
        self.assertIn('            s->ctx->rt->regexp_stack_overflow = FALSE;\n'
                      '            str = s->ctx->compile_regexp(', source)
        self.assertIn('                if (s->ctx->rt->regexp_stack_overflow)\n'
                      '                    return js_parse_stack_overflow(s);\n', source)
        self.assertIn('    ctx->rt->regexp_stack_overflow = TRUE;\n    return TRUE;\n', source)
        self.assertIn('    if (s->stack_overflow)\n        return -1;\n'
                      '    line_num = get_line_col(&col_num, s->buf_start, ptr - s->buf_start);\n', source)
        self.assertIn('        if (js_v8(ctx))\n'
                      '            JS_ThrowRangeError(ctx, JS_V8_STACK_OVERFLOW);\n'
                      '        else\n'
                      '            JS_ThrowRangeError(ctx, "too many arguments in function call (only %d allowed)",\n', source)
        # 0076: a call's list has a limit of its own, and a bound function's
        # long one is on the heap, behind a check of the stack.
        self.assertIn('    if (len64 > JS_MAX_CALL_ARGS) {\n', source)
        self.assertNotIn('len64 > JS_MAX_LOCAL_VARS', source)
        self.assertIn('    if (unlikely(arg_count > JS_BOUND_STACK_ARGS)) {\n'
                      '        /* A chain of bound functions meets no other check on its way. Only\n', source)
        self.assertIn('        if (js_check_stack_overflow(ctx->rt, 0) ||\n'
                      '            ctx->rt->held_args + own_count > JS_MAX_HELD_ARGS)\n'
                      '            return JS_ThrowStackOverflow(ctx);\n'
                      '        arg_heap = js_malloc(', source)
        # The lists of the calls under way are counted together: each list
        # built is taken off where it is freed.
        self.assertEqual(source.count('held_args += '), 2)
        self.assertEqual(source.count('held_args -= '), 3)
        self.assertEqual(source.count(' = build_arg_list('), 3)
        self.assertEqual(source.count('alloca('), 4)
        self.assertIn('                    JS_ThrowTypeError(caller_ctx, js_v8(caller_ctx) ? JS_V8_DERIVED_RETURN :\n',
                      source)
        self.assertIn('    js_internal_error_global(ctx, FALSE);\n', source)
        # 0056 defines Symbol.dispose and Symbol.asyncDispose beside the
        # other well-known symbols.
        self.assertIn('    JS_PROP_ATOM_DEF("dispose", JS_ATOM_Symbol_dispose, 0),\n'
                      '    JS_PROP_ATOM_DEF("asyncDispose", JS_ATOM_Symbol_asyncDispose, 0),\n', source)
        # 0057 finds a sloppy function's caller past an eval's and a
        # script's top level, a host or native frame ending the search.
        self.assertIn('        if (!js_class_has_bytecode(caller->class_id))\n'
                      '            return JS_NULL;\n'
                      '        bytecode = caller->u.func.function_bytecode;\n'
                      '        if (bytecode->func_name != JS_ATOM__eval_)\n'
                      '            break;\n', source)
        # 0058 records a realm's last match where a match is found, and
        # nothing until the realm installs the legacy statics, nor while
        # the host holds them for a match of its own.
        self.assertIn('        js_regexp_legacy_record(ctx, str, capture, capture_count, str_buf, shift);\n', source)
        self.assertIn('    if (!l->enabled || l->held)\n        return;\n', source)
        # 0059 asks the realm's zone namer for Date's local text, into the
        # text's own buffer.
        self.assertIn('                named = ctx->date_zone_namer(time, (int)fields[8], buf + pos + 2,\n'
                      '                                             sizeof(buf) - pos - 3);\n', source)
        # 0060 is V8's MathHypot: three arguments with one compensation.
        self.assertIn('        double error = (a + b) - a - b;\n'
                      '        double c = (v[2] / max) * (v[2] / max) - error;\n', source)
        # 0061 gives an Error that holds no frames its first throw's.
        self.assertIn('    } else if (is_capture_needed(rt->current_exception)) {\n'
                      '        sf->cur_pc = pc;\n'
                      '        build_backtrace(ctx, rt->current_exception, NULL, 0, 0,\n'
                      '                        JS_BACKTRACE_FLAG_FRAMES_ONLY);\n', source)
        # 0062 gives a host implementation's frame a kind of its own, and
        # the frames taken past v8's limit no place in one.
        self.assertIn('            capture->frames[n].kind = b->is_host_implementation ?\n'
                      '                JS_ERROR_FRAME_HOST : JS_ERROR_FRAME_SCRIPT;\n', source)
        self.assertIn('        if (js_class_has_bytecode(f->class_id) && f->u.func.function_bytecode->has_debug &&\n'
                      '            !f->u.func.function_bytecode->is_host_implementation)\n'
                      '            placed = TRUE;\n', source)
        # 0063 hears a question once it has its answer, behind 0008's one
        # test, at the operator and the builtins and never inside
        # JS_HasProperty, which also resolves a page's own globals; and a
        # listing of names, after they are in hand, never for symbols alone.
        self.assertIn('    ret = JS_HasProperty(ctx, op2, atom);\n'
                      '    if (unlikely(ctx->global_miss != NULL) && ret == 0)\n'
                      '        js_hear_question(ctx, op2, atom, FALSE);\n', source)
        self.assertIn('    ret = JS_HasProperty(ctx, obj, atom);\n'
                      '    if (unlikely(ctx->global_miss != NULL) && ret == 0)\n'
                      '        js_hear_question(ctx, obj, atom, FALSE);\n', source)
        self.assertEqual(source.count('    if (unlikely(ctx->global_miss != NULL) && ret == 0)\n'
                                      '        js_hear_question(ctx, obj, atom, TRUE);\n'), 2)
        self.assertIn('            goto exception;\n'
                      '        if (unlikely(ctx->global_miss != NULL) && res == 0)\n'
                      '            js_hear_question(ctx, obj, atom, TRUE);\n', source)
        self.assertIn('    if (unlikely(ctx->global_miss != NULL) && has_prop == 0)\n'
                      '        js_hear_question(ctx, obj, prop, TRUE);\n', source)
        has_property = source[source.index('int JS_HasProperty(JSContext *ctx, JSValueConst obj, JSAtom prop)'):]
        self.assertNotIn('js_hear_question', has_property[:has_property.index('\n}\n')])
        # A question is told to the ask handlers of its own, and never to
        # the miss handlers: 0052's hearing of a lookup and its comment are
        # 0052's own, and a lookup is all that reaches them.
        self.assertIn('    ctx->global_ask = handler;\n    ctx->global_ask_opaque = opaque;\n', source)
        self.assertIn('    ctx->member_ask = handler;\n    ctx->member_ask_opaque = opaque;\n', source)
        question = source[source.index('static void js_hear_question('):]
        question = question[:question.index('\n}\n')]
        self.assertNotIn('js_hear_global_miss', question)
        self.assertNotIn('global_miss(', question)
        self.assertNotIn('member_miss', question)
        # 0064 tells it to the context that made the object asked, which
        # for the global object is the context the act runs in, and for a
        # marked object whose maker cannot hear it, the asking script's
        # (js_census_hearer); a script must be asking, its census on.
        self.assertIn('    script = js_census_script_realm(ctx);\n'
                      '    if (script == NULL || script->global_miss == NULL)\n'
                      '        return;\n', question)
        self.assertIn('    if (global) {\n'
                      '        owner = ctx;\n'
                      '        if (owner->global_miss == NULL || owner->global_ask == NULL)\n'
                      '            return;\n'
                      '    } else {\n'
                      '        owner = js_census_hearer(ctx, p, script, JS_CENSUS_HEAR_ASK);\n', question)
        self.assertIn('    if (global)\n'
                      '        JS_ENGINE_CALLBACK_VOID(ctx->rt, owner->global_ask(owner->global_ask_opaque, '
                      'JS_AtomGetStr(ctx, buf, sizeof(buf), prop)));\n'
                      '    else\n'
                      '        JS_ENGINE_CALLBACK_VOID(ctx->rt, owner->member_ask(owner->member_ask_opaque, '
                      'JS_MKPTR(JS_TAG_OBJECT, p), JS_AtomGetStr(ctx, buf, sizeof(buf), prop)));', question)
        # A listing names no instance.
        listing = source[source.index('static void js_hear_listing('):]
        listing = listing[:listing.index('\n}\n')]
        self.assertIn('js_census_object(ctx, obj, FALSE, &walk)', listing)
        self.assertIn('owner->member_listed(owner->member_listed_opaque', listing)
        self.assertIn('    script = js_census_script_realm(ctx);\n'
                      '    if (script == NULL || script->global_miss == NULL)\n'
                      '        return;\n', listing)
        self.assertIn('        owner = js_census_hearer(ctx, p, script, JS_CENSUS_HEAR_LIST);\n', listing)
        # The hearer: the maker while it has its global-miss handler and the
        # one for the hearing, else the asking script's with that handler.
        hearer = source[source.index('static JSContext *js_census_hearer('):]
        hearer = hearer[:hearer.index('\n}\n')]
        self.assertIn('    JSContext *owner = js_census_realm(ctx, p);\n', hearer)
        self.assertIn('    if (owner != NULL && owner->global_miss != NULL &&\n'
                      '        (ask ? owner->member_ask != NULL : owner->member_listed != NULL))\n'
                      '        return owner;\n'
                      '    if (ask ? script->member_ask != NULL : script->member_listed != NULL)\n'
                      '        return script;\n'
                      '    return NULL;', hearer)
        self.assertIn('   (GET_FIELD_INLINE), which never calls it when the chain is plain. Both\n'
                      '   come here. */\n'
                      'static void js_hear_global_miss(', source)
        self.assertIn('    if (unlikely(ctx->global_miss != NULL) && (flags & JS_GPN_STRING_MASK))\n'
                      '        js_hear_listing(ctx, obj);\n', source)
        # for-in is heard once, on the path its fast-array branch and its
        # named branch share, so an array's is a listing too.
        for_in = source[source.index('static JSValue build_for_in_iterator('):]
        for_in = for_in[:for_in.index('\n}\n')]
        self.assertTrue(for_in.endswith('    }\n'
                                        '    /* os64: the object for-in begins at is the one listed, a fast array\n'
                                        '       as any other; the prototypes it goes on to are the walk\'s */\n'
                                        '    if (unlikely(ctx->global_miss != NULL))\n'
                                        '        js_hear_listing(ctx, obj);\n'
                                        '    return enum_obj;'))
        self.assertEqual(for_in.count('js_hear_listing'), 1)
        self.assertIn('        return -1;\n'
                      '    if (unlikely(ctx->global_miss != NULL))\n'
                      '        js_hear_listing(ctx, source);\n', source)
        self.assertIn('        goto exception;\n'
                      '    if (unlikely(ctx->global_miss != NULL))\n'
                      '        js_hear_listing(ctx, obj);\n'
                      '    r = JS_NewObject(ctx);\n', source)
        # The chain is walked for a page's Proxy before any object on it is
        # asked for the name.
        lacks = source[source.index('static int js_census_chain_lacks('):]
        lacks = lacks[:lacks.index('\n}\n')]
        self.assertLess(lacks.index('JS_CLASS_PROXY'), lacks.index('JS_GetOwnPropertyInternal'))
        # 0009 names the method only at the call the record was made for.
        self.assertIn('                if (unlikely(ctx->nc_atom != JS_ATOM_NULL) &&\n'
                      '                    !JS_IsFunction(ctx, call_argv[-1])) {', source)
        # 0010 refuses a definition whose emit failed, before anything is
        # transformed.
        self.assertIn('    BOOL strip_var_debug;\n    \n    /* os64: a parse whose emit ran out of memory',
                      source)
        self.assertIn('    if (dbuf_error(&fd->byte_code)) {\n        JS_ThrowOutOfMemory(ctx);\n'
                      '        goto fail;\n    }\n\n    /* recompute scope linkage */', source)
        # 0011a: get_lvalue reads a failed bytecode buffer as out of memory.
        self.assertIn('        if (dbuf_error(&fd->byte_code)) {\n            JS_ThrowOutOfMemory(s->ctx);\n'
                      '            return -1;\n        }\n    invalid_lvalue:', source)
        # 0011a: each closure-variable add in resolve_scope_var returns its
        # failure (a with object, the two eval variable objects, a direct
        # eval's closure and its variable objects, a global, a local).
        for check in (
                'vd->var_name, FALSE, FALSE, JS_VAR_NORMAL);\n'
                '                /* os64: upstream skipped the with-object test on failure */\n'
                '                if (idx < 0)\n                    return -1;\n'
                '                dbuf_putc(bc, OP_get_var_ref);',
                'fd->var_object_idx, vd->var_name,\n                                  FALSE, FALSE, JS_VAR_NORMAL);\n'
                '            /* os64: upstream emitted index -1 on failure */\n'
                '            if (idx < 0)\n                return -1;\n',
                'fd->arg_var_object_idx, vd->var_name,\n                                  FALSE, FALSE, JS_VAR_NORMAL);\n'
                '            /* os64: upstream emitted index -1 on failure */\n'
                '            if (idx < 0)\n                return -1;\n',
                '                    idx = idx1;\n                }\n'
                '                /* os64: upstream used index -1 on failure */\n'
                '                if (idx < 0)\n                    return -1;\n'
                '                if (cv->closure_type == JS_CLOSURE_GLOBAL ||',
                '                    idx = idx1;\n                }\n'
                '                /* os64: upstream emitted index -1 on failure */\n'
                '                if (idx < 0)\n                    return -1;\n'
                '                dbuf_putc(bc, OP_get_var_ref);',
                '            idx = idx1;\n        }\n'
                '        /* os64: upstream emitted index -1 on failure */\n'
                '        if (idx < 0)\n            return -1;\n    has_global_idx:',
                '        if (idx < 0)\n            return -1;\n        if (idx >= 0) {\n        has_idx:'):
            self.assertIn(check, source)
        # 0011a: a failed `arguments` or function-name add in
        # resolve_scope_var returns its failure, in the function's own scope
        # and in an enclosing one.
        for check in (
                '            var_idx = add_arguments_var(ctx, s);\n'
                '            /* os64: the binding exists, so -1 is a failed add; upstream\n'
                '               went on to the enclosing scopes and the global */\n'
                '            if (var_idx < 0)\n                return -1;\n',
                '            var_idx = add_func_var(ctx, s, var_name);\n'
                '            /* os64: the name exists, so -1 is a failed add; upstream\n'
                '               went on to the enclosing scopes and the global */\n'
                '            if (var_idx < 0)\n                return -1;\n',
                '            var_idx = add_arguments_var(ctx, fd);\n'
                '            /* os64: the binding exists, so -1 is a failed add; upstream\n'
                '               broke out with it and captured fd->args[-1 - offset] */\n'
                '            if (var_idx < 0)\n                return -1;\n            break;\n',
                '            var_idx = add_func_var(ctx, fd, var_name);\n'
                '            /* os64: the name exists, so -1 is a failed add; upstream\n'
                '               broke out with it and captured fd->args[-1 - offset] */\n'
                '            if (var_idx < 0)\n                return -1;\n            break;\n'):
            self.assertIn(check, source)
        # 0011a: resolve_variables takes a failed resolve_scope_var to its
        # fail path before the atom is freed, at both calls.
        self.assertIn('NULL, NULL, pos_next);\n            /* os64: -1 is a failed variable add;', source)
        self.assertIn('            if (pos_next < 0)\n                goto fail;\n            JS_FreeAtom(ctx, var_name);\n'
                      '            break;\n        case OP_scope_make_ref:', source)
        self.assertIn('bc_buf, ls, pos_next);\n                /* os64: as above, -1 is a failed variable add */\n'
                      '                if (pos_next < 0)\n                    goto fail;\n'
                      '                JS_FreeAtom(ctx, var_name);', source)
        # 0011a: a child with no constant-pool slot is out of memory, before
        # the child is made; the assertion is gone.
        self.assertIn('        if (cpool_idx < 0) {\n            JS_ThrowOutOfMemory(ctx);\n            goto fail;\n'
                      '        }\n        func_obj = js_create_function(ctx, fd1);', source)
        self.assertNotIn('assert(cpool_idx >= 0);', source)
        # 0015: a read given a name renames each function as its debug
        # information is read, and JS_ReadObject reads with none.
        self.assertIn('        if (bc_get_atom(s, &b->debug.filename))\n            goto fail;\n'
                      '        if (s->filename != JS_ATOM_NULL) {\n'
                      '            JS_FreeAtom(ctx, b->debug.filename);\n'
                      '            b->debug.filename = JS_DupAtom(ctx, s->filename);\n        }\n', source)
        self.assertIn('    return JS_ReadObjectInternal(ctx, buf, buf_len, flags, JS_ATOM_NULL);\n', source)
        # 0066: the console's kinds follow parseFloat, a Proxy before every
        # kind a Proxy could look like, and the header declares them after
        # JS_IsError.
        self.assertIn('    return ret;\n}\n\n/* os64: a value\'s kind and the builtins\' own conversions', source)
        self.assertIn('    switch(p->class_id) {\n    case JS_CLASS_PROXY:\n        return JS_VALUE_KIND_PROXY;\n'
                      '    case JS_CLASS_ARRAY:', source)
        self.assertIn('    return js_object_toString(ctx, val, 0, NULL);\n}\n\n/* Boolean */\n', source)
        # 0067: each join asks its realm's set after the separator, before
        # any element, and takes its frame out on both ways out; the typed
        # join the same; a context is freed with none in progress.
        self.assertIn('            c = -1;\n    }\n    /* os64: V8 asks after the length and the separator, before any '
                      'element */\n    if (js_join_enter(ctx, &frame, obj)) {', source)
        self.assertIn('    js_join_leave(ctx, &frame);\n    JS_FreeValue(ctx, sep);\n    JS_FreeValue(ctx, obj);\n'
                      '    return string_buffer_end(b);\n\nfail:\n    js_join_leave(ctx, &frame);\n', source)
        self.assertIn('    if (js_join_enter(ctx, &frame, this_val)) {', source)
        self.assertIn('    js_join_leave(ctx, &frame);\n    JS_FreeValue(ctx, sep);\n    return string_buffer_end(b);\n\n'
                      'fail:\n    js_join_leave(ctx, &frame);\n', source)
        self.assertIn('    assert(js_rc(ctx)->ref_count == 0);\n    /* os64: a join\'s function object holds its realm',
                      source)
        # 0068: the engine counts its blocks as they go, a small one at its
        # size class in each of the three paths, a large one at the host's
        # usable size, and reports what is left at teardown where asked.
        self.assertIn('            ar->n_used_blocks++;\n            s->used_small += block_size;\n', source)
        self.assertIn('        /* os64: the size class the block\'s header names */\n'
                      '        s->used_small -= block_size;\n', source)
        self.assertIn('            s->used_large -= js_malloc_large_bytes(s, lb);\n'
                      '            s->mf.js_free(&s->malloc_state, lb);\n', source)
        self.assertIn('            s->used_large += js_malloc_large_bytes(s, new_lb) - old_bytes;\n', source)
        self.assertIn('    if (rt->malloc_ctx.used_at_teardown)\n        *rt->malloc_ctx.used_at_teardown = '
                      'rt->malloc_ctx.used_small + rt->malloc_ctx.used_large;\n', source)
        # 0069: the end-of-walk hearing is skipped for an unheard get and
        # the ReferenceError is upstream's own bit; the Str form is the
        # unheard get through an atom.
        self.assertIn('    if (unlikely(ctx->global_miss != NULL) && tag == JS_TAG_OBJECT &&\n'
                      '        !(flags & JS_GET_PROPERTY_UNHEARD))\n'
                      '        js_hear_global_miss(ctx, obj, this_obj, prop);\n'
                      '    if (unlikely(flags & JS_GET_PROPERTY_THROW_REF_ERROR)) {\n', source)
        self.assertIn('    ret = JS_GetPropertyUnheard(ctx, this_obj, atom);\n', source)
        # OP_get_var passes `opcode - OP_get_var_undef` as the flags, which
        # is the throw bit only while get_var follows get_var_undef and the
        # throw bit is 1.
        self.assertIn('opcode - OP_get_var_undef);', source)
        opcodes = (self.lib / 'upstream/quickjs-opcode.h').read_text()
        self.assertRegex(opcodes, r'DEF\(\s*get_var_undef,[^\n]*\nDEF\(\s*get_var,')
        # 0070: the host's autoinit id takes the fourth slot past upstream's
        # three bits' worth, the init is called before anything is freed,
        # and the enumerable listings read its shape rather than its
        # descriptor.
        self.assertIn('    JS_AUTOINIT_ID_HOST, /* os64: opaque is the host\'s JSAutoInitHost, never freed here */\n'
                      '} JSAutoInitIDEnum;\n', source)
        self.assertIn('_Static_assert(JS_MALLOC_ALIGN >= 8, "an autoinit\'s id needs three clear bits");', source)
        self.assertIn('    return (JSContext *)(pr->u.init.realm_and_id & ~(uintptr_t)7);', source)
        self.assertIn('    if (id == JS_AUTOINIT_ID_HOST)\n        return js_autoinit_host(ctx, p, prop, pr, prs);', source)
        self.assertIn('    pending = JS_HasException(ctx);\n', source)
        self.assertIn('    if (JS_IsException(val) || (!pending && JS_HasException(ctx))) {\n'
                      '        JS_FreeValue(ctx, val);\n        free_var_ref(ctx->rt, var_ref);\n        return -1;\n    }\n'
                      '    js_autoinit_free(ctx->rt, pr);', source)
        self.assertIn('            if (prs && (prs->flags & JS_PROP_TMASK) == JS_PROP_AUTOINIT &&\n'
                      '                js_autoinit_get_id(pr) == JS_AUTOINIT_ID_HOST) {\n'
                      '                if (!(prs->flags & JS_PROP_ENUMERABLE))\n                    continue;\n'
                      '            } else {\n', source)
        # 0071: eval asks the host what an object stands for only when the
        # argument is an object and a callback is set; every other argument
        # takes upstream's two lines.
        self.assertIn('        if (!JS_IsObject(val) || !rt->host_code_for_eval)\n'
                      '            return JS_DupValue(ctx, val);\n', source)
        self.assertIn('        if (!JS_IsString(code)) {\n            JS_FreeValue(ctx, code);\n'
                      '            return JS_DupValue(ctx, val);\n        }\n', source)
        # 0072: JS_EvalObject is upstream's, eval alone goes through
        # js_eval_value, and each compiler asks the host once, by its kind.
        def body(text, start):
            at = text.index(start)
            return text[at:text.index('\n}\n', at)]
        definition = ('static JSValue JS_EvalObject(JSContext *ctx, JSValueConst this_obj,\n'
                      '                             JSValueConst val, int flags, int scope_idx)\n{')
        upstream = ROOT / 'userland/libjs/upstream/quickjs.c'
        self.assertEqual(body(source, definition), body(upstream.read_text(), definition))
        self.assertEqual(source.count('ret_val = js_eval_value(ctx, JS_UNDEFINED, obj,'), 2)
        self.assertIn('    return js_eval_value(ctx, js_global_this(ctx), argv[0], JS_EVAL_TYPE_INDIRECT, -1);\n', source)
        self.assertEqual(source.count('= JS_EvalObject(ctx, '), 2)
        self.assertEqual(source.count('host_can_compile(ctx, code, JS_HOST_COMPILE_EVAL, trusted, '), 1)
        self.assertEqual(source.count('host_can_compile(ctx, s, JS_HOST_COMPILE_FUNCTION, FALSE, '), 1)
        # 0073: a settings scope is refused for the barrier and a bad
        # argument, never for its depth.
        self.assertNotIn('SCOPE_LIMIT', source)
        self.assertEqual(source.count('rt->settings_depth++;'), 2)
        # 0071: each Function-constructor argument goes through the one
        # helper, which asks the host only for an object with a callback set
        # and otherwise takes upstream's ToString.
        self.assertEqual(source.count('if (js_function_concat_arg(ctx, b, argv['), 2)
        self.assertIn('    if (JS_IsObject(v) && ctx->rt->host_code_for_eval) {\n', source)
        self.assertIn('        JS_FreeValue(ctx, code);\n    }\n    return string_buffer_concat_value(b, v);\n}\n', source)
        # 0074: an import() call is numbered where its job is enqueued, its
        # own name is the first resolved for it, and both are published only
        # while its imports are asked for.
        self.assertIn('    args[6] = __JS_NewFloat64(ctx, (double)++ctx->rt->import_calls);\n', source)
        self.assertIn('                       7, args, FALSE,', source)
        self.assertIn('    if (rt->import_call && rt->import_name == JS_ATOM_NULL)\n'
                      '        rt->import_name = JS_DupAtom(ctx, module_name);\n', source)
        self.assertIn('    resolved = m ? js_resolve_module(ctx, m) : 0;\n    rt->import_call = 0;\n'
                      '    JS_FreeAtom(ctx, rt->import_name);\n    rt->import_name = JS_ATOM_NULL;\n', source)
        # Both toLocaleStrings hand each element the locales and the options.
        self.assertEqual(source.count('el = JS_ToLocaleStringFree(ctx, el, argc, argv);'), 2)
        self.assertIn('    args[0] = argc > 0 ? argv[0] : JS_UNDEFINED;\n    args[1] = argc > 1 ? argv[1] : JS_UNDEFINED;\n',
                      source)
        header = (self.root / 'prepared/quickjs.h').read_text()
        self.assertIn('JS_BOOL JS_IsError(JSContext *ctx, JSValueConst val);\n/* os64: what a console asks', header)
        for name in ('size_t JS_GetMallocUsed(JSRuntime *rt);',
                     'void JS_WalkMallocSmallUsed(JSRuntime *rt, size_t *counted, size_t *walked);',
                     'void JS_SetMallocUsedAtTeardown(JSRuntime *rt, size_t *out);',
                     '#define JS_GET_PROPERTY_THROW_REF_ERROR (1 << 0)',
                     '#define JS_GET_PROPERTY_UNHEARD (1 << 1)',
                     'return JS_GetPropertyInternal(ctx, this_obj, prop, this_obj, JS_GET_PROPERTY_UNHEARD);',
                     'JSValue JS_GetPropertyStrUnheard(JSContext *ctx, JSValueConst this_obj,',
                     'struct JSAutoInitHost {\n    JSAutoInitHostFunc *init;\n};',
                     'int JS_DefineAutoInitHostProperty(JSContext *ctx, JSValueConst obj,',
                     'typedef JSValue JSHostCodeForEval(JSContext *ctx, JSValueConst obj, void *opaque);',
                     'void JS_SetHostCodeForEval(JSRuntime *rt, JSHostCodeForEval *cb, void *opaque);',
                     'enum { JS_HOST_COMPILE_EVAL, JS_HOST_COMPILE_FUNCTION };',
                     'void JS_SetHostCanCompile(JSRuntime *rt, JSHostCanCompile *cb, void *opaque);'):
            self.assertIn(name, header)
        # 0065: both native calls return through the strict answer, and its
        # include takes a blank line's place.
        self.assertIn('#include "allocator.h"\n#endif\n#include "strict_native.h"\n#define OPTIMIZE', source)
        self.assertIn('    return JS_NATIVE_ANSWER(ctx, result, s->func, s->magic);\n}\n\n'
                      'JSValue JS_NewCFunctionData(', source)
        self.assertIn('    return JS_NATIVE_ANSWER(ctx, ret_val, func.generic, p->u.cfunc.magic);\n}\n\n'
                      'static JSValue js_call_bound_function(', source)

    def test_strict_native_off_is_the_engine_unpatched(self):
        # 0065 compiles to nothing without OS64_JS_STRICT_NATIVE: the engine
        # object, debug information included, is the same bytes with and
        # without the patch.
        def prepared(name):
            result = self.prepare()
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            where = self.root / name
            shutil.copytree(self.root / 'prepared', where)
            return where
        patched = prepared('patched')
        self.manifest['patches'] = [entry for entry in self.manifest['patches']
                                    if not entry['path'].startswith('patches/0065-')]
        unpatched = prepared('unpatched')
        self.assertIn('JS_NATIVE_ANSWER', (patched / 'quickjs.c').read_text())
        self.assertNotIn('JS_NATIVE_ANSWER', (unpatched / 'quickjs.c').read_text())
        flags = ['-O2', '-g', '-std=gnu11', '-ffreestanding', '-fno-builtin', '-fno-stack-protector',
                 '-DOS64_JS_TARGET', '-U__linux__', '-DCONFIG_VERSION="2026-06-04"', '-w']
        for path in ['userland/libjs/port/compat', 'userland/libjs/port', 'userland/libjs/include',
                     'userland/libmath/include', 'userland/libos64/include', 'abi/include']:
            flags += ['-I' + str(ROOT / path)]
        builds = [subprocess.Popen(['cc', *flags, '-fdebug-prefix-map=%s=.' % where, '-I.',
                                    '-c', 'quickjs.c', '-o', 'quickjs.o'], cwd=where,
                                   stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
                  for where in (patched, unpatched)]
        for build in builds:
            output = build.communicate()[0]
            self.assertEqual(build.returncode, 0, output)
        self.assertEqual((patched / 'quickjs.o').read_bytes(), (unpatched / 'quickjs.o').read_bytes())

    def test_engine_identity(self):
        # The identity a bytecode blob is tied to follows the prepared
        # engine: the same sources give the same one, and an edit to any of
        # them (a patch's effect included) gives another.
        def identity():
            result = self.prepare()
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            text = (self.root / 'prepared/os64_js_engine_id.h').read_text()
            self.assertRegex(text, r'#define OS64_JS_ENGINE_ID "[0-9a-f]{64}"\n')
            return text
        first = identity()
        self.assertEqual(identity(), first)
        path = self.lib / 'upstream/quickjs-opcode.h'
        path.write_text(path.read_text() + '\n')
        self.assertNotEqual(identity(), first)

    def test_line_shifts_preserve_output(self):
        result = self.prepare()
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        expected = {name: (self.root / 'prepared' / name).read_text()
                    for name in ('quickjs.c', 'quickjs.h')}
        for name in expected:
            path = self.lib / 'upstream' / name
            path.write_text('\n' * 17 + path.read_text())
        result = self.prepare()
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        for name, original in expected.items():
            self.assertEqual((self.root / 'prepared' / name).read_text(), '\n' * 17 + original)

    def refuse_context_drift(self, name, anchor,
                             patch='patches/0007-browser-legacy-function-arguments.patch'):
        path = self.lib / 'upstream' / name
        original = path.read_text()
        self.assertEqual(original.count(anchor), 1)
        path.write_text(original.replace(anchor, anchor.rstrip('\n') + ' /* drift */\n'))
        result = self.prepare()
        self.assertNotEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn('QuickJS patch failed: ' + patch, result.stderr)

    def test_c_context_drift_refused(self):
        # This edge line would be discarded by patch's default fuzz of two.
        self.refuse_context_drift('quickjs.c', '#define GLOBAL_VAR_OFFSET 0x40000000\n')

    def test_header_context_drift_refused(self):
        self.refuse_context_drift('quickjs.h',
                                 'int JS_DefineProperty(JSContext *ctx, JSValueConst this_obj,\n'
                                 '                      JSAtom prop, JSValueConst val,\n')

    def test_field_fast_path_drift_refused(self):
        # The inline field read's hunk: its other context lines are
        # backslash-padded braces that recur throughout the interpreter.
        self.refuse_context_drift('quickjs.c',
                                  '                        p = p->shape->proto;                            \\\n',
                                  'patches/0008-browser-global-miss-handler.patch')


if __name__ == '__main__':
    unittest.main()
