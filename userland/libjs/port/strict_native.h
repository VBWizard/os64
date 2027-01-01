#ifndef OS64_JS_STRICT_NATIVE_H
#define OS64_JS_STRICT_NATIVE_H

/* What a native function answers, as the engine takes it back (patch 0065,
 * at the return of js_call_c_function and js_c_function_data_call).
 *
 * A native that returns JS_EXCEPTION with no exception pending leaves the
 * engine unwinding with nothing to throw: the page sees an exception with
 * no value, or none at all. libdom's members answer a retired window
 * without throwing (internal.h, the owner's door), so a member that forgot
 * its inert answer and returned JS_EXCEPTION would be exactly that.
 *
 * Under OS64_JS_STRICT_NATIVE, which only the DOM host's sanitized profile
 * defines (tools/test_dom_host.sh, its engine flags), such a return stops
 * the host with the native's address, symbolized, and its magic. Every
 * other build takes the answer as it is: the macro is the value itself, so
 * the engine compiled without the macro is the engine without the patch. */
#ifdef OS64_JS_STRICT_NATIVE
#include <stdio.h>
#include <stdlib.h>

void __sanitizer_symbolize_pc(void *pc, const char *fmt, char *out, size_t size);
void __sanitizer_print_stack_trace(void);

static inline JSValue js_strict_native_answer(JSContext *ctx, JSValue value, const void *native, int magic)
{
    if (JS_IsException(value) && !JS_HasException(ctx)) {
        char where[512];
        /* The symbolizer takes a return address and looks one byte back,
         * so the function's first byte is handed as the byte after it. */
        __sanitizer_symbolize_pc((void *)((const char *)native + 1), "%F %L", where, sizeof(where));
        fprintf(stderr, "strict native: %s (magic %d) returned JS_EXCEPTION with no exception pending\n",
                where, magic);
        __sanitizer_print_stack_trace();
        abort();
    }
    return value;
}
#define JS_NATIVE_ANSWER(ctx, value, native, magic) js_strict_native_answer(ctx, value, (const void *)(native), magic)
#else
#define JS_NATIVE_ANSWER(ctx, value, native, magic) (value)
#endif

#endif
