/* THE CONSOLE'S LINE (CHROME_LIKE.md CL.37 and CL.38).
 *
 * A console call runs the page code Chrome runs with nothing attached, in
 * Chrome's order, and no other, because a page can count what runs: its
 * hooks are its own functions. Three steps run page code, each the way
 * Chrome's does:
 *
 *   1. A count's or a timer's label is a WebIDL DOMString (console_label):
 *      `undefined` is "default", a Symbol is a TypeError, anything else is
 *      ToString'd, and a throw leaves the call.
 *   2. The Formatter (console_formatted), for the methods that have one and
 *      only when the first argument is a string: `%s` is String(x), `%d`
 *      and `%i` parseInt(x, 10), `%f` parseFloat(x), a Symbol NaN for the
 *      last three; a throw leaves the call. `%o`, `%O`, `%c` and `%_`
 *      take their argument and convert nothing.
 *   3. Each argument's text (console_argument), each argument by itself: a
 *      string, number, boolean, null or undefined as itself; a Symbol as
 *      String(x) and a BigInt as its digits and `n`, neither running
 *      anything; a Proxy as `[object Proxy]`, asking it nothing; a String,
 *      Number, Boolean, Symbol or BigInt object as its primitive; an Array
 *      element by element by [[Get]] (each by these rules, null and
 *      undefined empty, an array already being walked empty, joined with
 *      ","); an Error, function, RegExp or Date by ToString; any other
 *      object by the language's own Object.prototype.toString, whose one
 *      [[Get]] is @@toStringTag (when that throws, the value's ToString
 *      runs next). A throw here is the page's and is not seen: the
 *      exception is cleared and the ARGUMENT FAILS, its text empty, the
 *      arguments after it described as ever (console_threw). A throwing
 *      description stops the argument's walk; a throwing element read is
 *      skipped and the walk goes on until the next text it would add
 *      (console_text_value), whose hooks run first. An argument that
 *      would walk more than CONSOLE_ARRAY_BUDGET elements, counted by each
 *      array's length as it is entered, or more than CONSOLE_ARRAY_DEPTH
 *      arrays deep, fails the same way. Those two numbers are Chrome's: a
 *      page can count the getters they let run.
 *
 * What a script cannot catch is not the page's to lose: the engine's
 * interrupt, an exception a native marked uncatchable, and any exception
 * while the runtime has failed (its memory, its time), stays pending and
 * leaves the call as it would leave any native (console_threw). A stack
 * overflow is an exception like another: in step 3 its argument fails, in
 * steps 1 and 2 it leaves the call, as in Chrome.
 *
 * The line is yonder's: the indent, the head, and each argument's text, a
 * space between them, the Formatter's directives replaced in it (`%c` and
 * `%_` and their argument's text removed, `%%` as `%`, a directive with no
 * argument left as written), an Error that holds its own `stack` as a
 * data string shown by that stack, and the whole built before anything is
 * written, then written with ONE write_output, so a hook's own line comes
 * out first and a failed argument leaves nothing behind. A line that holds
 * nothing past its indent is not written, as Chrome's log writes none for
 * an empty text. The text stops at CONSOLE_TEXT_CAP bytes; the steps still
 * run to the end. DIVERGENCES.md § The console's text. */

#define CONSOLE_ARRAY_BUDGET 10000u
#define CONSOLE_ARRAY_DEPTH 33u
#define CONSOLE_TEXT_CAP 16384u
/* Room past the cap for the line's ending: " ... (N more bytes)\n". */
#define CONSOLE_TEXT_TAIL 48u
#define CONSOLE_TEXT_INLINE 512u

/* A step's result: its text kept; the argument failed, nothing pending (its
 * walk stops, its text is dropped); or the call left, the exception
 * pending. */
enum { CONSOLE_DESCRIBED, CONSOLE_STOPPED, CONSOLE_FAILED };

typedef struct {
    JSContext *context;
    os64_js_runtime_t *runtime;
    char *text;                 /* inline_text, or a block of the heap */
    size_t used, room;          /* room excludes the CONSOLE_TEXT_TAIL */
    size_t over;                /* bytes past the cap, or after memory ran out */
    bool out_of_memory;
    size_t indent;              /* bytes of indent for a line after a line break */
    bool owed;                  /* a line break was written: its indent is owed */
    uint32_t muted;             /* inside `%c`'s or `%_`'s argument: run its steps, keep no text */
    bool caught;                /* the argument met a throw: it has failed */
    uint32_t budget, depth;
    void *path[CONSOLE_ARRAY_DEPTH];
    char inline_text[CONSOLE_TEXT_INLINE + CONSOLE_TEXT_TAIL];
} ConsoleText;

static void console_text_open(ConsoleText *s, os64_js_realm_t *realm, size_t indent)
{
    s->context = realm->context;
    s->runtime = realm->runtime;
    s->text = s->inline_text;
    s->used = s->over = 0;
    s->room = CONSOLE_TEXT_INLINE;
    s->out_of_memory = s->owed = s->caught = false;
    s->indent = indent;
    s->muted = s->budget = s->depth = 0;
}

static void console_text_close(ConsoleText *s)
{
    if (s->text != s->inline_text) os64_free(s->text);
}

/* Room for `need` more bytes of text, growing toward the cap. */
static bool console_text_reserve(ConsoleText *s, size_t need)
{
    if (s->used + need <= s->room) return true;
    size_t room = s->room * 2;
    if (room < s->used + need) room = s->used + need;
    if (room > CONSOLE_TEXT_CAP) room = CONSOLE_TEXT_CAP;
    char *text = os64_malloc(room + CONSOLE_TEXT_TAIL);
    if (text == NULL) return false;
    os64_memcpy(text, s->text, s->used);
    console_text_close(s);
    s->text = text;
    s->room = room;
    return true;
}

/* Bytes as they are, up to the cap; a cut backs off to the start of a
 * UTF-8 sequence, and nothing after a cut is kept. */
static void console_text_raw(ConsoleText *s, const char *bytes, size_t size)
{
    if (s->over != 0 || s->out_of_memory) {
        s->over += size;
        return;
    }
    size_t take = size < CONSOLE_TEXT_CAP - s->used ? size : CONSOLE_TEXT_CAP - s->used;
    if (take < size)
        while (take != 0 && ((unsigned char)bytes[take] & 0xC0) == 0x80) take--;
    if (!console_text_reserve(s, take)) {
        s->out_of_memory = true;
        s->over += size;
        return;
    }
    os64_memcpy(s->text + s->used, bytes, take);
    s->used += take;
    s->over += size - take;
}

/* Text, each line after a line break indented as the line's first was,
 * once something follows the break, so no line is only an indent. */
static void console_text_put(ConsoleText *s, const char *bytes, size_t size)
{
    if (s->muted != 0) return;
    while (size != 0) {
        if (s->owed && bytes[0] != '\n') {
            console_text_raw(s, kSpaces, s->indent);
            s->owed = false;
        }
        size_t line = 0;
        while (line < size && bytes[line] != '\n') line++;
        bool newline = line < size;
        if (newline) line++;
        console_text_raw(s, bytes, line);
        if (newline) s->owed = true;
        bytes += line;
        size -= line;
    }
}

/* The line's ending: what was cut, and the line break. */
static void console_text_end(ConsoleText *s)
{
    char tail[CONSOLE_TEXT_TAIL];
    int n = s->out_of_memory ? os64_snprintf(tail, sizeof(tail), " ... (out of memory)\n")
          : s->over != 0 ? os64_snprintf(tail, sizeof(tail), " ... (%lu more bytes)\n", (unsigned long)s->over)
          : os64_snprintf(tail, sizeof(tail), "\n");
    if (n < 0 || (size_t)n >= sizeof(tail)) n = 0;
    os64_memcpy(s->text + s->used, tail, (size_t)n);
    s->used += (size_t)n;
}

/* A step threw. A script-catchable exception is the page's: cleared, and
 * the argument failed. One no script can catch, or any while the runtime
 * has failed, stays pending and leaves the call. */
static int console_threw(ConsoleText *s)
{
    if (JS_IsUncatchableException(s->context) || observe(s->runtime)) return CONSOLE_FAILED;
    discard_exception(s->context);
    s->caught = true;
    return CONSOLE_STOPPED;
}

/* `string`'s text; it is let go of. A value that is not a string is
 * converted the way a number, boolean, null or undefined converts, which
 * runs nothing. Text an argument that has failed would add stops its walk
 * instead, after the hooks that made it, as in Chrome. */
static int console_text_value(ConsoleText *s, JSValue string)
{
    if (JS_IsException(string)) return console_threw(s);
    if (s->caught) {
        JS_FreeValue(s->context, string);
        return CONSOLE_STOPPED;
    }
    size_t length;
    const char *text = s->muted != 0 ? NULL : JS_ToCStringLen(s->context, &length, string);
    JS_FreeValue(s->context, string);
    if (s->muted != 0) return CONSOLE_DESCRIBED;
    if (text == NULL) return console_threw(s);
    console_text_put(s, text, length);
    JS_FreeCString(s->context, text);
    return CONSOLE_DESCRIBED;
}

static int console_primitive(ConsoleText *s, JSValueConst value, bool element)
{
    if (element && (JS_IsNull(value) || JS_IsUndefined(value))) return CONSOLE_DESCRIBED;
    if (JS_IsSymbol(value)) return console_text_value(s, JS_StringFunction(s->context, value));
    int result = console_text_value(s, JS_DupValue(s->context, value));
    if (result == CONSOLE_DESCRIBED && JS_IsBigInt(s->context, value)) console_text_put(s, "n", 1);
    return result;
}

static int console_value(ConsoleText *s, JSValueConst value, bool element);

/* An Array by [[Get]] of each index, below its length: an index getter
 * runs, and a hole is read through the prototype chain. A read that
 * throws fails the argument and is skipped; the walk goes on. */
static int console_array(ConsoleText *s, JSValueConst array)
{
    void *self = JS_VALUE_GET_PTR(array);
    for (uint32_t i = 0; i < s->depth; i++)
        if (s->path[i] == self) return CONSOLE_DESCRIBED;
    if (s->depth == CONSOLE_ARRAY_DEPTH) return CONSOLE_STOPPED;
    /* An Array's length is its own data property: reading it runs nothing. */
    int64_t length = 0;
    JSValue held = JS_GetPropertyStr(s->context, array, "length");
    if (JS_IsException(held) || JS_ToInt64(s->context, &length, held) < 0) {
        JS_FreeValue(s->context, held);
        return console_threw(s);
    }
    JS_FreeValue(s->context, held);
    if (length < 0 || (uint64_t)length > s->budget) return CONSOLE_STOPPED;
    s->budget -= (uint32_t)length;
    s->path[s->depth++] = self;
    int result = CONSOLE_DESCRIBED;
    for (int64_t i = 0; i < length && result == CONSOLE_DESCRIBED; i++) {
        if (i != 0) console_text_put(s, ",", 1);
        JSValue element = JS_GetPropertyUint32(s->context, array, (uint32_t)i);
        if (JS_IsException(element)) {
            if (console_threw(s) == CONSOLE_FAILED) result = CONSOLE_FAILED;
            continue;
        }
        result = console_value(s, element, true);
        JS_FreeValue(s->context, element);
    }
    s->depth--;
    return result;
}

/* An Error by ToString, which is what runs in Chrome; the text is the
 * stack it holds as its own data string when it has one (by the realm's
 * dialect, as write_error lays it out), else ToString's. Reading that one
 * descriptor runs no getter: an Error is not a Proxy. */
static int console_error(ConsoleText *s, JSValueConst error)
{
    JSValue text = JS_ToString(s->context, error), stack = JS_UNDEFINED;
    if (JS_IsException(text) || s->caught) return console_text_value(s, text);
    if (error_field(s->context, error, "stack", &stack) < 0) {
        JS_FreeValue(s->context, text);
        return console_threw(s);
    }
    if (!JS_IsString(stack)) return console_text_value(s, text);
    int result = CONSOLE_DESCRIBED;
    if (JS_GetErrorDialect(s->context) == JS_ERROR_DIALECT_V8) {
        JS_FreeValue(s->context, text);
    } else {
        result = console_text_value(s, text);
        if (result == CONSOLE_DESCRIBED) console_text_put(s, "\n", 1);
    }
    size_t length;
    const char *bytes = result != CONSOLE_DESCRIBED ? NULL : JS_ToCStringLen(s->context, &length, stack);
    JS_FreeValue(s->context, stack);
    if (result != CONSOLE_DESCRIBED) return result;
    if (bytes == NULL) return console_threw(s);
    console_text_put(s, bytes, length != 0 && bytes[length - 1] == '\n' ? length - 1 : length);
    JS_FreeCString(s->context, bytes);
    return CONSOLE_DESCRIBED;
}

/* Any other object by the language's Object.prototype.toString. When its
 * @@toStringTag read throws, Chrome asks the value's ToString next, and the
 * argument has failed whatever that gives. */
static int console_object(ConsoleText *s, JSValueConst object)
{
    JSValue text = JS_ObjectProtoToString(s->context, object);
    if (!JS_IsException(text)) return console_text_value(s, text);
    if (console_threw(s) == CONSOLE_FAILED) return CONSOLE_FAILED;
    return console_text_value(s, JS_ToString(s->context, object));
}

/* One value's text by its kind. `element` is an Array's element, where
 * null and undefined are empty. */
static int console_value(ConsoleText *s, JSValueConst value, bool element)
{
    switch (JS_GetValueKind(s->context, value)) {
    case JS_VALUE_KIND_PRIMITIVE:
        return console_primitive(s, value, element);
    case JS_VALUE_KIND_PROXY:
        console_text_put(s, "[object Proxy]", 14);
        return CONSOLE_DESCRIBED;
    case JS_VALUE_KIND_WRAPPER: {
        JSValue primitive = JS_GetWrappedPrimitive(s->context, value);
        int result = console_primitive(s, primitive, false);
        JS_FreeValue(s->context, primitive);
        return result;
    }
    case JS_VALUE_KIND_ARRAY:
        return console_array(s, value);
    case JS_VALUE_KIND_ERROR:
        return console_error(s, value);
    case JS_VALUE_KIND_FUNCTION:
    case JS_VALUE_KIND_REGEXP:
    case JS_VALUE_KIND_DATE:
        return console_text_value(s, JS_ToString(s->context, value));
    default:
        return console_object(s, value);
    }
}

/* One argument: its own element budget and depth, and its own failure. An
 * argument that fails leaves no text: the text goes back to where the
 * argument began. CONSOLE_DESCRIBED or CONSOLE_FAILED. */
static int console_argument(ConsoleText *s, JSValueConst value)
{
    if (observe(s->runtime)) return CONSOLE_FAILED;
    size_t used = s->used, over = s->over;
    bool owed = s->owed, out_of_memory = s->out_of_memory;
    s->budget = CONSOLE_ARRAY_BUDGET;
    s->depth = 0;
    s->caught = false;
    int result = console_value(s, value, false);
    if (result == CONSOLE_FAILED) return CONSOLE_FAILED;
    if (result == CONSOLE_STOPPED || s->caught) {
        s->used = used;
        s->over = over;
        s->owed = owed;
        s->out_of_memory = out_of_memory;
        s->caught = false;
    }
    return CONSOLE_DESCRIBED;
}

static int console_arguments(ConsoleText *s, int from, int argc, JSValueConst *args)
{
    int result = CONSOLE_DESCRIBED;
    for (int i = from; i < argc && result == CONSOLE_DESCRIBED; i++) {
        if (i != 0) console_text_put(s, " ", 1);
        result = console_argument(s, args[i]);
    }
    return result;
}

/* Whether a directive (the byte after a '%') consumes an argument: 's',
 * 'd', 'i' and 'f' convert it (console_converts), 'o', 'O', 'c' and '_'
 * do not. */
static bool console_consumes(char directive)
{
    return directive == 's' || directive == 'd' || directive == 'i' || directive == 'f' ||
           directive == 'o' || directive == 'O' || directive == 'c' || directive == '_';
}

/* Whether a directive's argument is described without keeping its text. */
static bool console_mutes(char directive)
{
    return directive == 'c' || directive == '_';
}

static bool console_converts(char directive)
{
    return directive == 's' || directive == 'd' || directive == 'i' || directive == 'f';
}

/* The Formatter's conversion of `value` for `directive`. */
static JSValue console_convert(JSContext *context, char directive, JSValueConst value)
{
    if (directive == 's') return JS_StringFunction(context, value);
    if (JS_IsSymbol(value)) return JS_NewFloat64(context, __builtin_nan(""));
    return directive == 'f' ? JS_ParseFloat(context, value) : JS_ParseIntDecimal(context, value);
}

/* args[0] is a string: the Formatter first, every conversion in the order
 * of its directive (a throw leaves the call), then the text in the order
 * of the arguments, each directive's argument at its place, the arguments
 * left over after it. */
static int console_formatted(ConsoleText *s, int argc, JSValueConst *args)
{
    JSContext *context = s->context;
    size_t length;
    const char *format = JS_ToCStringLen(context, &length, args[0]);
    if (format == NULL) return CONSOLE_FAILED;
    JSValue inline_values[8], *values = argc <= 8 ? inline_values : os64_malloc(sizeof(JSValue) * (size_t)argc);
    if (values == NULL) {
        JS_FreeCString(context, format);
        JS_ThrowOutOfMemory(context);
        return CONSOLE_FAILED;
    }
    for (int i = 0; i < argc; i++) values[i] = JS_UNDEFINED;
    int result = CONSOLE_DESCRIBED, next = 1;
    for (size_t at = 0; at + 1 < length && next < argc && result == CONSOLE_DESCRIBED; at++) {
        if (format[at] != '%') continue;
        char directive = format[++at];
        if (!console_consumes(directive)) continue;
        if (console_converts(directive)) {
            values[next] = console_convert(context, directive, args[next]);
            if (JS_IsException(values[next])) {
                values[next] = JS_UNDEFINED;
                result = CONSOLE_FAILED;
            }
        }
        next++;
    }
    next = 1;
    size_t plain = 0;
    for (size_t at = 0; at < length && result == CONSOLE_DESCRIBED; at++) {
        if (format[at] != '%' || at + 1 == length) continue;
        char directive = format[at + 1];
        bool consumes = console_consumes(directive) && next < argc;
        if (!consumes && directive != '%') continue;
        console_text_put(s, format + plain, at - plain);
        if (directive == '%') {
            console_text_put(s, "%", 1);
        } else {
            if (console_mutes(directive)) s->muted++;
            result = console_argument(s, console_converts(directive) ? values[next] : args[next]);
            if (console_mutes(directive)) s->muted--;
            next++;
        }
        plain = ++at + 1;
    }
    if (result == CONSOLE_DESCRIBED) console_text_put(s, format + plain, length - plain);
    JS_FreeCString(context, format);
    for (int i = 0; i < argc; i++) JS_FreeValue(context, values[i]);
    if (values != inline_values) os64_free(values);
    return result == CONSOLE_DESCRIBED ? console_arguments(s, next, argc, args) : result;
}

/* One console line: the indent its group gives it at the call, the `head`
 * pieces run together, then the arguments (a space between the head and
 * them), through the Formatter when `format` says the method has one;
 * written whole, or not at all: not when it holds nothing past its indent,
 * and not when the call leaves with an exception. */
static JSValue console_line(os64_js_realm_t *realm, JSContext *context, const char *const *head,
                            size_t pieces, bool format, int argc, JSValueConst *args)
{
    ConsoleText s;
    console_text_open(&s, realm, indent_size(realm->console_depth));
    console_text_raw(&s, kSpaces, s.indent);
    for (size_t i = 0; i < pieces; i++) console_text_put(&s, head[i], os64_strlen(head[i]));
    if (pieces != 0 && argc != 0) console_text_put(&s, " ", 1);
    int result = format && argc != 0 && JS_IsString(args[0]) ? console_formatted(&s, argc, args)
                                                             : console_arguments(&s, 0, argc, args);
    bool written = true;
    if (result == CONSOLE_DESCRIBED && (s.used != s.indent || s.over != 0 || s.out_of_memory)) {
        console_text_end(&s);
        written = write_output(realm, s.text, s.used);
    }
    console_text_close(&s);
    if (result == CONSOLE_DESCRIBED && written) return JS_UNDEFINED;
    return JS_HasException(context) ? JS_EXCEPTION : JS_ThrowInternalError(context, "host output failed");
}

/* A label, a WebIDL DOMString: its first argument by ToString, or
 * "default". A Symbol is a TypeError. JS_ATOM_NULL with the exception
 * pending. */
static JSAtom console_label(JSContext *context, int argc, JSValueConst *args)
{
    if (argc == 0 || JS_IsUndefined(args[0])) return JS_NewAtom(context, "default");
    if (JS_IsSymbol(args[0])) {
        JS_ThrowTypeError(context, "Cannot convert a Symbol value to a string");
        return JS_ATOM_NULL;
    }
    JSValue text = JS_ToString(context, args[0]);
    if (JS_IsException(text)) return JS_ATOM_NULL;
    JSAtom label = JS_ValueToAtom(context, text);
    JS_FreeValue(context, text);
    return label;
}
