#include "internal.h"
#include "os64/fmt.h"

/* DATATRANSFER (HTML § 6.11.3 to § 6.11.5): DataTransfer, its
 * DataTransferItemList and its DataTransferItems, as Chrome 159 answers a
 * page that makes one (kit missing_probe/m2a2, the capture this file is
 * checked against). One row of the Modern Web table, a window's: Chrome's
 * workers have none.
 *
 * WHAT IT IS HERE. No drag and no clipboard reaches a page, so the only
 * DataTransfer is one a script constructed, and its drag data store is in
 * read/write mode for its whole life. It is a working store: setData,
 * getData, clearData, the item list's add, remove and clear, `types`,
 * `files` (a FileList of the File items, live, which a file field takes:
 * `input.files = dt.files`). The rest is Chrome's answer for a store no
 * drag owns: dropEffect and effectAllowed read "none" and ignore what is
 * set, setDragImage does nothing.
 *
 * THE STORE is the DataTransfer object's own record: its items, in order,
 * each held as its DataTransferItem, and the [SameObject] answers (`items`,
 * `files`, the frozen `types` until the store changes). An item's kind,
 * type and data (a string, or a File) are its DataTransferItem's own
 * record, so an item taken out of the store keeps answering as it did, as
 * Chrome's does (its getAsString still calls back). Each engine value has
 * one holder that marks it: the store marks its items and answers, an item
 * its data and its DataTransfer, the list and the FileList their
 * DataTransfer; the engine collects the cycles. An item is made by the
 * method that adds it, so it is of that method's realm, the DataTransfer's
 * own when a page calls the DataTransfer's own methods.
 *
 * A CHANGE IS MADE, THEN COMMITTED. A verb that changes the store first
 * makes everything that can be refused (the converted arguments, room in
 * the items, the new item), then commits with stores and frees that
 * cannot fail: a verb refused for want of memory leaves the store, its
 * `types` and its `files` as they were. The store holds nothing but engine
 * memory, so the script heap is its bound.
 *
 * TYPES. setData, getData and clearData take a format as Chrome
 * normalizes it: its ASCII whitespace trimmed, ASCII-lowercased, "text"
 * and anything starting "text/plain;" read as "text/plain", "url" as
 * "text/uri-list". The item list's add keeps the type it is given as
 * written, and a File item's type is the File's, so an item a script added
 * as "Text/HTML" is no format's (Chrome's answer). */

static JSClassID transfer_slot, item_list_slot, item_slot;

/* A DataTransferItem's record: its item. */
typedef struct {
    JSValue owner;              /* its DataTransfer */
    bool file;
    /* The type string, engine memory; its length. */
    char *type;
    size_t type_length;
    /* A text item's string, a file item's File. */
    JSValue data;
} DTItem;

typedef struct {
    /* The items, in order: each a DataTransferItem. */
    JSValue *items;
    uint32_t count, cap;
    JSValue list, files, types;
} DTStore;

static DTStore *store_of(JSValueConst value)
{
    return JS_GetOpaque(value, os64_js_class_id(&transfer_slot));
}

static DTItem *item_of(JSValueConst value)
{
    return JS_GetOpaque(value, os64_js_class_id(&item_slot));
}

bool d_data_transfer_is(JSValueConst value)
{
    return store_of(value) != NULL;
}

static void transfer_finalize(JSRuntime *rt, JSValue value)
{
    DTStore *s = store_of(value);
    if (s == NULL) return;
    for (uint32_t i = 0; i < s->count; i++) JS_FreeValueRT(rt, s->items[i]);
    js_free_rt(rt, s->items);
    JS_FreeValueRT(rt, s->list);
    JS_FreeValueRT(rt, s->files);
    JS_FreeValueRT(rt, s->types);
    js_free_rt(rt, s);
}

static void transfer_mark(JSRuntime *rt, JSValueConst value, JS_MarkFunc *mark)
{
    DTStore *s = store_of(value);
    if (s == NULL) return;
    for (uint32_t i = 0; i < s->count; i++) JS_MarkValue(rt, s->items[i], mark);
    JS_MarkValue(rt, s->list, mark);
    JS_MarkValue(rt, s->files, mark);
    JS_MarkValue(rt, s->types, mark);
}

static void item_finalize(JSRuntime *rt, JSValue value)
{
    DTItem *item = item_of(value);
    if (item == NULL) return;
    JS_FreeValueRT(rt, item->owner);
    JS_FreeValueRT(rt, item->data);
    js_free_rt(rt, item->type);
    js_free_rt(rt, item);
}

static void item_mark(JSRuntime *rt, JSValueConst value, JS_MarkFunc *mark)
{
    DTItem *item = item_of(value);
    if (item == NULL) return;
    JS_MarkValue(rt, item->owner, mark);
    JS_MarkValue(rt, item->data, mark);
}

/* The item list's record: its DataTransfer. */
static JSValue *list_owner(JSValueConst value)
{
    return JS_GetOpaque(value, os64_js_class_id(&item_list_slot));
}

static void list_finalize(JSRuntime *rt, JSValue value)
{
    JSValue *owner = list_owner(value);
    if (owner == NULL) return;
    JS_FreeValueRT(rt, *owner);
    js_free_rt(rt, owner);
}

static void list_mark(JSRuntime *rt, JSValueConst value, JS_MarkFunc *mark)
{
    JSValue *owner = list_owner(value);
    if (owner != NULL) JS_MarkValue(rt, *owner, mark);
}

/* The store changed: `types` is a new array at its next read. */
static void store_changed(JSContext *ctx, DTStore *s)
{
    JS_FreeValue(ctx, s->types);
    s->types = JS_UNDEFINED;
}

static void store_remove(JSContext *ctx, DTStore *s, uint32_t at)
{
    JS_FreeValue(ctx, s->items[at]);
    os64_memmove(&s->items[at], &s->items[at + 1], sizeof(*s->items) * (s->count - at - 1));
    s->count--;
    store_changed(ctx, s);
}

/* The text item of type `type`, compared as written, or -1. */
static int64_t store_find_text(const DTStore *s, const char *type, size_t length)
{
    for (uint32_t i = 0; i < s->count; i++) {
        const DTItem *item = item_of(s->items[i]);
        if (!item->file && item->type_length == length && os64_memcmp(item->type, type, length) == 0) return i;
    }
    return -1;
}

/* An item for `owner`'s store `s`, taking `type` and `data`, with room
 * made in the store for one more: its DataTransferItem, made in this
 * realm and not yet in the store, or an exception (both freed) and the
 * store as it was. */
static JSValue store_make(JSContext *ctx, JSValueConst owner, DTStore *s, bool file, char *type, size_t length,
                          JSValue data)
{
    if (s->count == s->cap) {
        uint32_t cap = s->cap != 0 ? s->cap * 2 : 4;
        JSValue *grown = cap > s->cap ? js_realloc(ctx, s->items, sizeof(*grown) * cap) : NULL;
        if (grown == NULL) {
            /* js_realloc threw; a count that cannot double is the same want. */
            if (cap <= s->cap) JS_ThrowOutOfMemory(ctx);
            js_free(ctx, type);
            JS_FreeValue(ctx, data);
            return JS_EXCEPTION;
        }
        s->items = grown;
        s->cap = cap;
    }
    JSValue made = JS_NewObjectClass(ctx, (int)os64_js_class_id(&item_slot));
    DTItem *item = !JS_IsException(made) ? js_malloc(ctx, sizeof(*item)) : NULL;
    if (item == NULL) {
        JS_FreeValue(ctx, made);
        js_free(ctx, type);
        JS_FreeValue(ctx, data);
        return JS_EXCEPTION;
    }
    *item = (DTItem){JS_DupValue(ctx, owner), file, type, length, data};
    JS_SetOpaque(made, item);
    return made;
}

/* `made`, from store_make and nothing between, put last in `s`: it
 * allocates nothing, so it cannot fail. */
static void store_push(JSContext *ctx, DTStore *s, JSValueConst made)
{
    s->items[s->count++] = JS_DupValue(ctx, made);
    store_changed(ctx, s);
}

/* An item appended to `owner`'s store `s`: its DataTransferItem, or an
 * exception and the store as it was (store_make's). */
static JSValue store_append(JSContext *ctx, JSValueConst owner, DTStore *s, bool file, char *type, size_t length,
                            JSValue data)
{
    JSValue made = store_make(ctx, owner, s, file, type, length, data);
    if (!JS_IsException(made)) store_push(ctx, s, made);
    return made;
}

/* A format argument as Chrome's getData, setData and clearData take it
 * (TYPES): engine memory, *url set when it was "url", or NULL with an
 * exception pending. */
static char *format_of(JSContext *ctx, JSValueConst value, size_t *length, bool *url)
{
    size_t n;
    const char *text = JS_ToCStringLen(ctx, &n, value);
    if (text == NULL) return NULL;
    size_t first = 0;
    while (first < n && (text[first] == ' ' || (text[first] >= '\t' && text[first] <= '\r'))) first++;
    while (n > first && (text[n - 1] == ' ' || (text[n - 1] >= '\t' && text[n - 1] <= '\r'))) n--;
    n -= first;
    char *folded = js_malloc(ctx, n + 1);
    if (folded != NULL) {
        for (size_t i = 0; i < n; i++) {
            char c = text[first + i];
            folded[i] = c >= 'A' && c <= 'Z' ? (char)(c + ('a' - 'A')) : c;
        }
        folded[n] = '\0';
    }
    JS_FreeCString(ctx, text);
    if (folded == NULL) return NULL;
    bool is_url = n == 3 && os64_memcmp(folded, "url", 3) == 0;
    if (url != NULL) *url = is_url;
    const char *alias = (n == 4 && os64_memcmp(folded, "text", 4) == 0) ||
                                (n >= 11 && os64_memcmp(folded, "text/plain;", 11) == 0)
                            ? "text/plain"
                        : is_url ? "text/uri-list"
                                 : NULL;
    if (alias != NULL) {
        size_t m = os64_strlen(alias);
        char *swapped = js_realloc(ctx, folded, m + 1);
        if (swapped == NULL) {
            js_free(ctx, folded);
            return NULL;
        }
        os64_memcpy(swapped, alias, m + 1);
        folded = swapped;
        n = m;
    }
    *length = n;
    return folded;
}

/* getData("url"): text/uri-list's first URL as Chrome reads it, the first
 * line, its ASCII whitespace trimmed, that is neither empty nor a comment
 * and parses as an absolute URL, serialized; "" for none. */
static JSValue first_url(os64_dom_t *dom, JSContext *ctx, JSValueConst list)
{
    size_t n;
    const char *text = JS_ToCStringLen(ctx, &n, list);
    if (text == NULL) return JS_EXCEPTION;
    char *parsed = d_alloc(dom, OS64_DOM_URL_MAX);
    if (parsed == NULL) {
        JS_FreeCString(ctx, text);
        return d_error(ctx, "QuotaExceededError", "DataTransfer quota exceeded");
    }
    JSValue result = JS_UNDEFINED;
    for (size_t start = 0; start <= n && JS_IsUndefined(result); start++) {
        size_t end = start;
        while (end < n && text[end] != '\n') end++;
        size_t a = start, b = end;
        while (a < b && (text[a] == ' ' || (text[a] >= '\t' && text[a] <= '\r'))) a++;
        while (b > a && (text[b - 1] == ' ' || (text[b - 1] >= '\t' && text[b - 1] <= '\r'))) b--;
        start = end;
        if (b == a || text[a] == '#') continue;
        DString line = {d_alloc(dom, b - a + 1), b - a};
        if (line.data == NULL) {
            result = d_error(ctx, "QuotaExceededError", "DataTransfer quota exceeded");
            break;
        }
        os64_memcpy(line.data, text + a, b - a);
        line.data[b - a] = '\0';
        int found = d_url_parse_absolute(dom, ctx, &line, parsed);
        d_string_free(dom, &line);
        if (found < 0) result = JS_EXCEPTION;
        else if (found > 0) result = JS_NewString(ctx, parsed);
    }
    d_free(dom, parsed);
    JS_FreeCString(ctx, text);
    return JS_IsUndefined(result) ? JS_NewString(ctx, "") : result;
}

enum {
    T_DROP_EFFECT, T_EFFECT_ALLOWED, T_ITEMS, T_TYPES, T_FILES, T_GET_DATA, T_SET_DATA, T_CLEAR_DATA,
    T_SET_DRAG_IMAGE,
};

/* `text` defined as element `at` of `array`, -1 with an exception pending
 * when the string could not be made: the string is made and checked first,
 * as JS_DefinePropertyValue would keep an exception as the value. */
static int define_text(JSContext *ctx, JSValueConst array, uint32_t at, const char *text, size_t length)
{
    JSValue value = JS_NewStringLen(ctx, text, length);
    if (JS_IsException(value)) return -1;
    return JS_DefinePropertyValueUint32(ctx, array, at, value, JS_PROP_ENUMERABLE);
}

/* `types`: each text item's type in the list's order, then "Files" when a
 * File is among them; a frozen array (its elements and length unwritable,
 * the array closed: what Object.freeze leaves, without calling it), the
 * same one until the store changes. */
static JSValue store_types(JSContext *ctx, DTStore *s)
{
    if (!JS_IsUndefined(s->types)) return JS_DupValue(ctx, s->types);
    JSValue array = JS_NewArray(ctx);
    if (JS_IsException(array)) return array;
    uint32_t at = 0;
    bool files = false;
    for (uint32_t i = 0; i < s->count; i++) {
        const DTItem *item = item_of(s->items[i]);
        if (item->file) {
            files = true;
            continue;
        }
        if (define_text(ctx, array, at++, item->type, item->type_length) < 0) {
            JS_FreeValue(ctx, array);
            return JS_EXCEPTION;
        }
    }
    if ((files && define_text(ctx, array, at++, "Files", 5) < 0) ||
        JS_DefinePropertyValueStr(ctx, array, "length", JS_NewUint32(ctx, at), 0) < 0 ||
        JS_PreventExtensions(ctx, array) < 0) {
        JS_FreeValue(ctx, array);
        return JS_EXCEPTION;
    }
    s->types = JS_DupValue(ctx, array);
    return array;
}

static JSValue transfer_member(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv, int magic,
                               JSValue *data)
{
    os64_dom_t *dom = d_callback(ctx, data, OS64_JS_ABI_ID);
    if (dom == NULL) return JS_EXCEPTION;
    DTStore *s = store_of(self);
    if (s == NULL) return d_throw_receiver(ctx, "Expected a DataTransfer");
    bool set = (magic & D_SET) != 0;
    magic &= ~D_SET;
    switch (magic) {
    case T_DROP_EFFECT: case T_EFFECT_ALLOWED: {
        /* Chrome converts the value and keeps nothing for a store no drag
         * owns. */
        if (!set) return JS_NewString(ctx, "none");
        JSValue text = JS_ToString(ctx, argc > 0 ? argv[0] : JS_UNDEFINED);
        if (JS_IsException(text)) return text;
        JS_FreeValue(ctx, text);
        return JS_UNDEFINED;
    }
    case T_ITEMS: return JS_DupValue(ctx, s->list);
    case T_FILES: return JS_DupValue(ctx, s->files);
    case T_TYPES: return store_types(ctx, s);
    case T_SET_DRAG_IMAGE: {
        if (argc < 3) return JS_ThrowTypeError(ctx, "setDragImage needs an element and a hot spot");
        const DValue *image = JS_GetOpaque(argv[0], dom->node_class);
        if (image == NULL || image->node == NULL || image->node->kind != OS64_HTML_ELEMENT)
            return JS_ThrowTypeError(ctx, "setDragImage's image is an Element");
        int32_t x, y;
        if (JS_ToInt32(ctx, &x, argv[1]) < 0 || JS_ToInt32(ctx, &y, argv[2]) < 0) return JS_EXCEPTION;
        return JS_UNDEFINED;
    }
    default: break;
    }
    /* getData(format), setData(format, data), clearData(format?). */
    if ((magic == T_GET_DATA && argc < 1) || (magic == T_SET_DATA && argc < 2))
        return JS_ThrowTypeError(ctx, magic == T_GET_DATA ? "getData needs a format" : "setData needs a format and data");
    if (magic == T_CLEAR_DATA && (argc < 1 || JS_IsUndefined(argv[0]))) {
        for (uint32_t i = s->count; i-- > 0;)
            if (!item_of(s->items[i])->file) store_remove(ctx, s, i);
        return JS_UNDEFINED;
    }
    /* The arguments converted in their order, before the store is read:
     * a conversion may run the page's script, which may change it. */
    size_t length;
    bool url;
    char *format = format_of(ctx, argv[0], &length, &url);
    if (format == NULL) return JS_EXCEPTION;
    JSValue text = JS_UNDEFINED;
    if (magic == T_SET_DATA) {
        text = JS_ToString(ctx, argv[1]);
        if (JS_IsException(text)) {
            js_free(ctx, format);
            return text;
        }
    }
    int64_t at = store_find_text(s, format, length);
    if (magic == T_GET_DATA) {
        js_free(ctx, format);
        if (at < 0) return JS_NewString(ctx, "");
        JSValue found = item_of(s->items[at])->data;
        return url ? first_url(dom, ctx, found) : JS_DupValue(ctx, found);
    }
    if (magic == T_CLEAR_DATA) {
        if (at >= 0) store_remove(ctx, s, (uint32_t)at);
        js_free(ctx, format);
        return JS_UNDEFINED;
    }
    /* The new item is made before the old one goes, so a setData refused
     * for want of memory leaves the old one in place. */
    JSValue made = store_make(ctx, self, s, false, format, length, text);
    if (JS_IsException(made)) return made;
    if (at >= 0) store_remove(ctx, s, (uint32_t)at);
    store_push(ctx, s, made);
    JS_FreeValue(ctx, made);
    return JS_UNDEFINED;
}

/* The item list's DataTransfer and its store; NULL after a TypeError when
 * `self` is no item list. */
static DTStore *list_store(JSContext *ctx, JSValueConst self, JSValue *owner)
{
    JSValue *held = list_owner(self);
    if (held == NULL) {
        d_throw_receiver(ctx, "Expected a DataTransferItemList");
        return NULL;
    }
    *owner = *held;
    return store_of(*held);
}

enum { L_LENGTH, L_ADD, L_REMOVE, L_CLEAR };

static JSValue list_member(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv, int magic,
                           JSValue *data)
{
    os64_dom_t *dom = d_callback(ctx, data, OS64_JS_ABI_ID);
    if (dom == NULL) return JS_EXCEPTION;
    JSValue owner;
    DTStore *s = list_store(ctx, self, &owner);
    if (s == NULL) return JS_EXCEPTION;
    switch (magic) {
    case L_LENGTH: return JS_NewUint32(ctx, s->count);
    case L_CLEAR:
        while (s->count > 0) store_remove(ctx, s, s->count - 1);
        return JS_UNDEFINED;
    case L_REMOVE: {
        if (argc < 1) return JS_ThrowTypeError(ctx, "remove needs an index");
        uint32_t index;
        if (JS_ToUint32(ctx, &index, argv[0]) < 0) return JS_EXCEPTION;
        if (index < s->count) store_remove(ctx, s, index);
        return JS_UNDEFINED;
    }
    default: break;
    }
    /* add(File) with one argument, add(DOMString data, DOMString type)
     * with two or more, as WebIDL's overload resolution chooses by the
     * argument count; either type is kept as written (TYPES). */
    if (argc < 1) return JS_ThrowTypeError(ctx, "add needs an argument");
    if (argc == 1) {
        const char *name;
        int64_t modified;
        const uint8_t *bytes;
        size_t size;
        const char *type;
        if (!d_blob_file(argv[0], &name, &modified) || !d_blob_get(argv[0], &bytes, &size, &type))
            return JS_ThrowTypeError(ctx, "add's one argument is a File");
        size_t n = type != NULL ? os64_strlen(type) : 0;
        char *copy = js_malloc(ctx, n + 1);
        if (copy == NULL) return JS_EXCEPTION;
        if (n != 0) os64_memcpy(copy, type, n);
        copy[n] = '\0';
        return store_append(ctx, owner, s, true, copy, n, JS_DupValue(ctx, argv[0]));
    }
    JSValue text = JS_ToString(ctx, argv[0]);
    if (JS_IsException(text)) return text;
    size_t n;
    const char *type = JS_ToCStringLen(ctx, &n, argv[1]);
    char *copy = type != NULL ? js_malloc(ctx, n + 1) : NULL;
    if (copy == NULL) {
        if (type != NULL) JS_FreeCString(ctx, type);
        JS_FreeValue(ctx, text);
        return JS_EXCEPTION;
    }
    os64_memcpy(copy, type, n);
    copy[n] = '\0';
    JS_FreeCString(ctx, type);
    if (store_find_text(s, copy, n) >= 0) {
        char message[160];
        os64_snprintf(message, sizeof(message), "An item already exists for type '%.100s'.", copy);
        js_free(ctx, copy);
        JS_FreeValue(ctx, text);
        return d_error(ctx, "NotSupportedError", message);
    }
    return store_append(ctx, owner, s, false, copy, n, text);
}

/* The item list's indices, live and read-only (WebIDL's indexed getter
 * with no setter), each index's DataTransferItem the item's own. */
static int list_own_property(JSContext *ctx, JSPropertyDescriptor *desc, JSValueConst object, JSAtom atom)
{
    uint32_t index;
    int numeric = d_index_key(ctx, atom, &index);
    if (numeric <= 0) return numeric;
    JSValue owner;
    DTStore *s = list_store(ctx, object, &owner);
    if (s == NULL) return -1;
    if (index >= s->count) return 0;
    if (desc == NULL) return 1;
    desc->flags = JS_PROP_ENUMERABLE | JS_PROP_CONFIGURABLE;
    desc->value = JS_DupValue(ctx, s->items[index]);
    desc->getter = JS_UNDEFINED;
    desc->setter = JS_UNDEFINED;
    return 1;
}

static int list_own_names(JSContext *ctx, JSPropertyEnum **table, uint32_t *length, JSValueConst object)
{
    JSValue owner;
    DTStore *s = list_store(ctx, object, &owner);
    return s == NULL ? -1 : d_index_names(ctx, s->count, table, length);
}

static int list_define(JSContext *ctx, JSValueConst object, JSAtom atom, JSValueConst value, JSValueConst getter,
                       JSValueConst setter, int flags)
{
    os64_dom_t *dom = d_binding(ctx);
    if (dom == NULL) return -1;
    uint32_t index;
    int numeric = d_index_key(ctx, atom, &index);
    if (numeric < 0) return -1;
    return JS_DefineProperty(ctx, numeric ? dom->index_guard->value : object, atom, value, getter, setter,
                             flags | JS_PROP_NO_EXOTIC);
}

static int list_delete(JSContext *ctx, JSValueConst object, JSAtom atom)
{
    uint32_t index;
    int numeric = d_index_key(ctx, atom, &index);
    if (numeric <= 0) return numeric < 0 ? -1 : 1;
    int present = list_own_property(ctx, NULL, object, atom);
    return present < 0 ? -1 : !present;
}

static int list_prevent_extensions(JSContext *ctx, JSValueConst object)
{
    JSValue owner;
    return list_store(ctx, object, &owner) != NULL ? 0 : -1;
}

static JSClassExoticMethods list_exotic = {
    .get_own_property = list_own_property, .get_own_property_names = list_own_names,
    .define_own_property = list_define, .delete_property = list_delete,
    .prevent_extensions = list_prevent_extensions,
};

enum { I_KIND, I_TYPE, I_GET_AS_STRING, I_GET_AS_FILE, I_ENTRY, I_HANDLE };

static JSValue item_member(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv, int magic,
                           JSValue *data)
{
    os64_dom_t *dom = d_callback(ctx, data, OS64_JS_ABI_ID);
    if (dom == NULL) return JS_EXCEPTION;
    const DTItem *item = item_of(self);
    if (item == NULL) return d_throw_receiver(ctx, "Expected a DataTransferItem");
    switch (magic) {
    case I_KIND: return JS_NewString(ctx, item->file ? "file" : "string");
    case I_TYPE: return JS_NewStringLen(ctx, item->type, item->type_length);
    case I_GET_AS_FILE: return item->file ? JS_DupValue(ctx, item->data) : JS_NULL;
    case I_ENTRY: return JS_NULL;
    case I_HANDLE: {
        /* A handle comes only from a drop: none here. */
        JSValue functions[2], promise = JS_NewPromiseCapability(ctx, functions);
        if (JS_IsException(promise)) return promise;
        JSValue null = JS_NULL, settled = JS_Call(ctx, functions[0], JS_UNDEFINED, 1, &null);
        JS_FreeValue(ctx, functions[0]);
        JS_FreeValue(ctx, functions[1]);
        if (JS_IsException(settled)) {
            JS_FreeValue(ctx, promise);
            return settled;
        }
        JS_FreeValue(ctx, settled);
        return promise;
    }
    default: break;
    }
    /* getAsString(callback): FunctionStringCallback?, null or a function;
     * a text item's string given to it in a task of its own. */
    if (argc < 1) return JS_ThrowTypeError(ctx, "getAsString needs a callback");
    if (JS_IsNull(argv[0]) || JS_IsUndefined(argv[0])) return JS_UNDEFINED;
    if (!JS_IsFunction(ctx, argv[0])) return JS_ThrowTypeError(ctx, "getAsString's callback is a function");
    if (item->file) return JS_UNDEFINED;
    return d_timer_page(dom, ctx, argv[0], item->data).is == D_OWNER_THROWN ? JS_EXCEPTION : JS_UNDEFINED;
}

static JSValue transfer_constructor(JSContext *ctx, JSValueConst new_target, int argc, JSValueConst *argv)
{
    (void)argc; (void)argv;
    os64_dom_t *dom = d_binding(ctx);
    if (dom == NULL) return JS_EXCEPTION;
    JSValue prototype = JS_GetPropertyStr(ctx, new_target, "prototype");
    if (JS_IsException(prototype)) return prototype;
    JSClassID id = os64_js_class_id(&transfer_slot);
    JSValue object = JS_IsObject(prototype) ? JS_NewObjectProtoClass(ctx, prototype, id) : JS_NewObjectClass(ctx, (int)id);
    JS_FreeValue(ctx, prototype);
    if (JS_IsException(object)) return object;
    DTStore *s = js_mallocz(ctx, sizeof(*s));
    if (s == NULL) {
        JS_FreeValue(ctx, object);
        return JS_EXCEPTION;
    }
    s->list = s->files = s->types = JS_UNDEFINED;
    JS_SetOpaque(object, s);
    JSValue list = JS_NewObjectClass(ctx, (int)os64_js_class_id(&item_list_slot));
    JSValue *owner = !JS_IsException(list) ? js_malloc(ctx, sizeof(*owner)) : NULL;
    if (owner == NULL) {
        JS_FreeValue(ctx, list);
        JS_FreeValue(ctx, object);
        return JS_EXCEPTION;
    }
    *owner = JS_DupValue(ctx, object);
    JS_SetOpaque(list, owner);
    s->list = list;
    JSValue files = d_file_list_of(dom, ctx, object);
    if (JS_IsException(files)) {
        JS_FreeValue(ctx, object);
        return JS_EXCEPTION;
    }
    s->files = files;
    return object;
}

uint32_t d_data_transfer_file_count(JSValueConst owner)
{
    const DTStore *s = store_of(owner);
    uint32_t count = 0;
    for (uint32_t i = 0; s != NULL && i < s->count; i++) count += item_of(s->items[i])->file;
    return count;
}

JSValue d_data_transfer_file(JSContext *ctx, JSValueConst owner, uint32_t index)
{
    const DTStore *s = store_of(owner);
    for (uint32_t i = 0; s != NULL && i < s->count; i++) {
        const DTItem *item = item_of(s->items[i]);
        if (item->file && index-- == 0) return JS_DupValue(ctx, item->data);
    }
    return JS_NULL;
}

JSValue d_data_transfer_entry(JSContext *ctx, JSValueConst owner, uint32_t index, bool *file, const char **type,
                              size_t *type_length)
{
    const DTStore *s = store_of(owner);
    if (s == NULL || index >= s->count) return JS_UNDEFINED;
    const DTItem *item = item_of(s->items[index]);
    *file = item->file;
    *type = item->type;
    *type_length = item->type_length;
    return JS_DupValue(ctx, item->data);
}

int d_data_transfer_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global)
{
    static const JSClassDef list_class = {.class_name = "DataTransferItemList", .finalizer = list_finalize,
                                          .gc_mark = list_mark, .exotic = &list_exotic};
    static const JSClassDef item_class = {.class_name = "DataTransferItem", .finalizer = item_finalize,
                                          .gc_mark = item_mark};
    JSValue list_proto, item_proto;
    if (d_interface_class(dom, ctx, global, os64_js_class_id(&item_list_slot), &list_class, &list_proto) < 0 ||
        d_accessor(dom, ctx, list_proto, "length", list_member, L_LENGTH, false) < 0 ||
        d_method(dom, ctx, list_proto, "add", list_member, 1, L_ADD) < 0 ||
        d_method(dom, ctx, list_proto, "remove", list_member, 1, L_REMOVE) < 0 ||
        d_method(dom, ctx, list_proto, "clear", list_member, 0, L_CLEAR) < 0 ||
        d_iterable(ctx, list_proto, false) < 0)
        return -1;
    if (d_interface_class(dom, ctx, global, os64_js_class_id(&item_slot), &item_class, &item_proto) < 0 ||
        d_accessor(dom, ctx, item_proto, "kind", item_member, I_KIND, false) < 0 ||
        d_accessor(dom, ctx, item_proto, "type", item_member, I_TYPE, false) < 0 ||
        d_method(dom, ctx, item_proto, "getAsString", item_member, 1, I_GET_AS_STRING) < 0 ||
        d_method(dom, ctx, item_proto, "getAsFile", item_member, 0, I_GET_AS_FILE) < 0 ||
        d_method(dom, ctx, item_proto, "webkitGetAsEntry", item_member, 0, I_ENTRY) < 0 ||
        (d_secure_context(dom) &&
         d_method(dom, ctx, item_proto, "getAsFileSystemHandle", item_member, 0, I_HANDLE) < 0))
        return -1;
    static const JSClassDef transfer_class = {.class_name = "DataTransfer", .finalizer = transfer_finalize,
                                              .gc_mark = transfer_mark};
    JSClassID id = os64_js_class_id(&transfer_slot);
    if (!JS_IsRegisteredClass(dom->engine, id) && JS_NewClass(dom->engine, id, &transfer_class) < 0) return -1;
    DValue *proto = d_retain(dom, ctx, JS_NewObject(ctx));
    if (proto == NULL) return -1;
    JS_SetClassProto(ctx, id, JS_DupValue(ctx, proto->value));
    static const struct { const char *name; int magic, argc; bool method, writable; } kMembers[] = {
        {"dropEffect", T_DROP_EFFECT, 0, false, true}, {"effectAllowed", T_EFFECT_ALLOWED, 0, false, true},
        {"items", T_ITEMS, 0, false, false}, {"setDragImage", T_SET_DRAG_IMAGE, 3, true, false},
        {"types", T_TYPES, 0, false, false}, {"getData", T_GET_DATA, 1, true, false},
        {"setData", T_SET_DATA, 2, true, false}, {"clearData", T_CLEAR_DATA, 0, true, false},
        {"files", T_FILES, 0, false, false},
    };
    for (size_t i = 0; i < sizeof(kMembers) / sizeof(kMembers[0]); i++)
        if ((kMembers[i].method
                 ? d_method(dom, ctx, proto->value, kMembers[i].name, transfer_member, kMembers[i].argc, kMembers[i].magic)
                 : d_accessor(dom, ctx, proto->value, kMembers[i].name, transfer_member, kMembers[i].magic,
                              kMembers[i].writable)) < 0)
            return -1;
    JSValue interface = d_interface_new(ctx, "DataTransfer", 0, transfer_constructor, proto->value, JS_UNDEFINED);
    if (JS_IsException(interface)) return -1;
    return JS_DefinePropertyValueStr(ctx, global, "DataTransfer", interface, JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE) < 0
        ? -1 : 0;
}
