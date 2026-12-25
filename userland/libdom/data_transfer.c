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
 * `files` (a FileList of the File items, which a file field takes:
 * `input.files = dt.files`). The rest is Chrome's answer for a store no
 * drag owns: dropEffect and effectAllowed read "none" and ignore what is
 * set, setDragImage does nothing.
 *
 * THE STORE is the DataTransfer object's own record, and only that object
 * holds and marks its engine values: each item's data (a string, or a
 * File), each item's DataTransferItem once one was asked for, and the
 * [SameObject] answers (`items`, `files`, the frozen `types` until the
 * store changes). The list, the FileList and every DataTransferItem hold
 * the DataTransfer object instead, so each value has one holder that marks
 * it and the engine collects the cycles. A DataTransferItem names its item
 * by a number no other item of the store is given: once the item has left
 * the list, the DataTransferItem's kind and type read "" and its getters
 * give nothing, as HTML's do for an item whose store no longer holds it. */

static JSClassID transfer_slot, item_list_slot, item_slot;

typedef struct {
    uint32_t id;
    bool file;
    /* The type string, ASCII-lowercased, engine memory; its length. */
    char *type;
    size_t type_length;
    /* A text item's string, a file item's File. */
    JSValue data;
    /* Its DataTransferItem, or undefined until one is asked for. */
    JSValue wrapper;
} DTItem;

typedef struct {
    DTItem *items;
    uint32_t count, cap, next_id;
    JSValue list, files, types;
} DTStore;

/* A DataTransferItemList's or DataTransferItem's record: its DataTransfer
 * and, for an item, the number of the item it stands for. */
typedef struct {
    JSValue owner;
    uint32_t id;
} DTRef;

static DTStore *store_of(JSValueConst value)
{
    return JS_GetOpaque(value, os64_js_class_id(&transfer_slot));
}

bool d_data_transfer_is(JSValueConst value)
{
    return store_of(value) != NULL;
}

static void item_clear(JSRuntime *rt, DTItem *item)
{
    js_free_rt(rt, item->type);
    JS_FreeValueRT(rt, item->data);
    JS_FreeValueRT(rt, item->wrapper);
}

static void transfer_finalize(JSRuntime *rt, JSValue value)
{
    DTStore *s = store_of(value);
    if (s == NULL) return;
    for (uint32_t i = 0; i < s->count; i++) item_clear(rt, &s->items[i]);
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
    for (uint32_t i = 0; i < s->count; i++) {
        JS_MarkValue(rt, s->items[i].data, mark);
        JS_MarkValue(rt, s->items[i].wrapper, mark);
    }
    JS_MarkValue(rt, s->list, mark);
    JS_MarkValue(rt, s->files, mark);
    JS_MarkValue(rt, s->types, mark);
}

static void ref_finalize(JSRuntime *rt, JSValue value)
{
    DTRef *r = JS_GetOpaque(value, JS_GetClassID(value));
    if (r == NULL) return;
    JS_FreeValueRT(rt, r->owner);
    js_free_rt(rt, r);
}

static void ref_mark(JSRuntime *rt, JSValueConst value, JS_MarkFunc *mark)
{
    DTRef *r = JS_GetOpaque(value, JS_GetClassID(value));
    if (r != NULL) JS_MarkValue(rt, r->owner, mark);
}

/* A new object of `slot`'s class in this realm, holding `owner`. */
static JSValue ref_new(JSContext *ctx, JSClassID *slot, JSValueConst owner, uint32_t id)
{
    JSValue object = JS_NewObjectClass(ctx, (int)os64_js_class_id(slot));
    if (JS_IsException(object)) return object;
    DTRef *r = js_malloc(ctx, sizeof(*r));
    if (r == NULL) {
        JS_FreeValue(ctx, object);
        return JS_EXCEPTION;
    }
    *r = (DTRef){JS_DupValue(ctx, owner), id};
    JS_SetOpaque(object, r);
    return object;
}

/* The store changed: `types` is a new array at its next read. */
static void store_changed(JSContext *ctx, DTStore *s)
{
    JS_FreeValue(ctx, s->types);
    s->types = JS_UNDEFINED;
}

static void store_remove(JSContext *ctx, DTStore *s, uint32_t at)
{
    item_clear(JS_GetRuntime(ctx), &s->items[at]);
    os64_memmove(&s->items[at], &s->items[at + 1], sizeof(*s->items) * (s->count - at - 1));
    s->count--;
    store_changed(ctx, s);
}

/* The text item of type `type`, or -1. */
static int64_t store_find_text(const DTStore *s, const char *type, size_t length)
{
    for (uint32_t i = 0; i < s->count; i++)
        if (!s->items[i].file && s->items[i].type_length == length && os64_memcmp(s->items[i].type, type, length) == 0)
            return i;
    return -1;
}

/* An item appended, taking `type` and `data`; false with an exception
 * pending (both freed) when the engine has no memory. */
static bool store_append(JSContext *ctx, DTStore *s, bool file, char *type, size_t length, JSValue data)
{
    if (s->count == s->cap) {
        uint32_t cap = s->cap != 0 ? s->cap * 2 : 4;
        DTItem *grown = cap > s->cap ? js_realloc(ctx, s->items, sizeof(*grown) * cap) : NULL;
        if (grown == NULL) {
            js_free(ctx, type);
            JS_FreeValue(ctx, data);
            return false;
        }
        s->items = grown;
        s->cap = cap;
    }
    s->items[s->count++] = (DTItem){s->next_id++, file, type, length, data, JS_UNDEFINED};
    store_changed(ctx, s);
    return true;
}

/* A format argument as HTML's getData, setData and clearData take it:
 * converted, ASCII-lowercased, "text" read as "text/plain" and "url" as
 * "text/uri-list" (*url set). Engine memory, or NULL with an exception
 * pending. */
static char *format_of(JSContext *ctx, JSValueConst value, size_t *length, bool *url)
{
    size_t n;
    const char *text = JS_ToCStringLen(ctx, &n, value);
    if (text == NULL) return NULL;
    char *folded = js_malloc(ctx, n + 1);
    if (folded != NULL) {
        for (size_t i = 0; i < n; i++)
            folded[i] = text[i] >= 'A' && text[i] <= 'Z' ? (char)(text[i] + ('a' - 'A')) : text[i];
        folded[n] = '\0';
    }
    JS_FreeCString(ctx, text);
    if (folded == NULL) return NULL;
    bool is_url = n == 3 && os64_memcmp(folded, "url", 3) == 0;
    if (url != NULL) *url = is_url;
    const char *alias = n == 4 && os64_memcmp(folded, "text", 4) == 0 ? "text/plain" : is_url ? "text/uri-list" : NULL;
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

/* text/uri-list's first URL (RFC 2483): the first line that is neither
 * empty nor a comment, its surrounding spaces taken off; "" for none. */
static JSValue first_url(JSContext *ctx, JSValueConst list)
{
    size_t n;
    const char *text = JS_ToCStringLen(ctx, &n, list);
    if (text == NULL) return JS_EXCEPTION;
    size_t start = 0;
    JSValue result = JS_UNDEFINED;
    while (start <= n && JS_IsUndefined(result)) {
        size_t end = start;
        while (end < n && text[end] != '\n') end++;
        size_t a = start, b = end;
        while (a < b && (text[a] == ' ' || text[a] == '\t' || text[a] == '\r')) a++;
        while (b > a && (text[b - 1] == ' ' || text[b - 1] == '\t' || text[b - 1] == '\r')) b--;
        if (b > a && text[a] != '#') result = JS_NewStringLen(ctx, text + a, b - a);
        start = end + 1;
    }
    JS_FreeCString(ctx, text);
    return JS_IsUndefined(result) ? JS_NewString(ctx, "") : result;
}

enum {
    T_DROP_EFFECT, T_EFFECT_ALLOWED, T_ITEMS, T_TYPES, T_FILES, T_GET_DATA, T_SET_DATA, T_CLEAR_DATA,
    T_SET_DRAG_IMAGE,
};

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
        if (s->items[i].file) {
            files = true;
            continue;
        }
        if (JS_DefinePropertyValueUint32(ctx, array, at++,
                                         JS_NewStringLen(ctx, s->items[i].type, s->items[i].type_length),
                                         JS_PROP_ENUMERABLE) < 0) {
            JS_FreeValue(ctx, array);
            return JS_EXCEPTION;
        }
    }
    if ((files && JS_DefinePropertyValueUint32(ctx, array, at++, JS_NewString(ctx, "Files"), JS_PROP_ENUMERABLE) < 0) ||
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
    JSValue text = JS_UNDEFINED;
    if (magic == T_SET_DATA) {
        text = JS_ToString(ctx, argv[1]);
        if (JS_IsException(text)) return text;
    }
    if (magic == T_CLEAR_DATA && (argc < 1 || JS_IsUndefined(argv[0]))) {
        for (uint32_t i = s->count; i-- > 0;)
            if (!s->items[i].file) store_remove(ctx, s, i);
        return JS_UNDEFINED;
    }
    size_t length;
    bool url;
    char *format = format_of(ctx, argv[0], &length, &url);
    if (format == NULL) {
        JS_FreeValue(ctx, text);
        return JS_EXCEPTION;
    }
    int64_t at = store_find_text(s, format, length);
    if (magic == T_GET_DATA) {
        js_free(ctx, format);
        if (at < 0) return JS_NewString(ctx, "");
        return url ? first_url(ctx, s->items[at].data) : JS_DupValue(ctx, s->items[at].data);
    }
    if (at >= 0) store_remove(ctx, s, (uint32_t)at);
    if (magic == T_CLEAR_DATA) {
        js_free(ctx, format);
        return JS_UNDEFINED;
    }
    return store_append(ctx, s, false, format, length, text) ? JS_UNDEFINED : JS_EXCEPTION;
}

/* The DataTransfer an item list or an item holds, and the store; NULL
 * after a TypeError when `self` is no object of `slot`'s class. */
static DTRef *ref_of(JSContext *ctx, JSValueConst self, JSClassID *slot, DTStore **store, const char *expected)
{
    DTRef *r = JS_GetOpaque(self, os64_js_class_id(slot));
    if (r == NULL) {
        d_throw_receiver(ctx, expected);
        return NULL;
    }
    *store = store_of(r->owner);
    return r;
}

/* The DataTransferItem for item `at`, made the first time it is asked
 * for. */
static JSValue item_wrapper(JSContext *ctx, JSValueConst owner, DTStore *s, uint32_t at)
{
    if (JS_IsUndefined(s->items[at].wrapper)) {
        JSValue made = ref_new(ctx, &item_slot, owner, s->items[at].id);
        if (JS_IsException(made)) return made;
        s->items[at].wrapper = made;
    }
    return JS_DupValue(ctx, s->items[at].wrapper);
}

enum { L_LENGTH, L_ADD, L_REMOVE, L_CLEAR };

static JSValue list_member(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv, int magic,
                           JSValue *data)
{
    os64_dom_t *dom = d_callback(ctx, data, OS64_JS_ABI_ID);
    if (dom == NULL) return JS_EXCEPTION;
    DTStore *s;
    DTRef *r = ref_of(ctx, self, &item_list_slot, &s, "Expected a DataTransferItemList");
    if (r == NULL) return JS_EXCEPTION;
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
     * argument count. */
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
        char *folded = js_malloc(ctx, n + 1);
        if (folded == NULL) return JS_EXCEPTION;
        for (size_t i = 0; i < n; i++)
            folded[i] = type[i] >= 'A' && type[i] <= 'Z' ? (char)(type[i] + ('a' - 'A')) : type[i];
        folded[n] = '\0';
        if (!store_append(ctx, s, true, folded, n, JS_DupValue(ctx, argv[0]))) return JS_EXCEPTION;
        return item_wrapper(ctx, r->owner, s, s->count - 1);
    }
    JSValue text = JS_ToString(ctx, argv[0]);
    if (JS_IsException(text)) return text;
    size_t n;
    const char *type = JS_ToCStringLen(ctx, &n, argv[1]);
    char *folded = type != NULL ? js_malloc(ctx, n + 1) : NULL;
    if (folded == NULL) {
        if (type != NULL) JS_FreeCString(ctx, type);
        JS_FreeValue(ctx, text);
        return JS_EXCEPTION;
    }
    for (size_t i = 0; i < n; i++)
        folded[i] = type[i] >= 'A' && type[i] <= 'Z' ? (char)(type[i] + ('a' - 'A')) : type[i];
    folded[n] = '\0';
    JS_FreeCString(ctx, type);
    if (store_find_text(s, folded, n) >= 0) {
        char message[160];
        os64_snprintf(message, sizeof(message), "An item already exists for type '%.100s'.", folded);
        js_free(ctx, folded);
        JS_FreeValue(ctx, text);
        return d_error(ctx, "NotSupportedError", message);
    }
    if (!store_append(ctx, s, false, folded, n, text)) return JS_EXCEPTION;
    return item_wrapper(ctx, r->owner, s, s->count - 1);
}

/* The item list's indices, live and read-only (WebIDL's indexed getter
 * with no setter), each index's DataTransferItem the same object while its
 * item stays. */
static DTStore *list_store(JSContext *ctx, JSValueConst object, JSValue *owner)
{
    DTRef *r = JS_GetOpaque(object, os64_js_class_id(&item_list_slot));
    if (r == NULL) {
        JS_ThrowTypeError(ctx, "Expected a DataTransferItemList");
        return NULL;
    }
    *owner = r->owner;
    return store_of(r->owner);
}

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
    JSValue value = item_wrapper(ctx, owner, s, index);
    if (JS_IsException(value)) return -1;
    desc->flags = JS_PROP_ENUMERABLE | JS_PROP_CONFIGURABLE;
    desc->value = value;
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
    DTStore *s;
    DTRef *r = ref_of(ctx, self, &item_slot, &s, "Expected a DataTransferItem");
    if (r == NULL) return JS_EXCEPTION;
    if (magic == I_GET_AS_STRING) {
        /* FunctionStringCallback?: null or a function, converted before
         * anything else is asked. */
        JSValueConst callback = argc > 0 ? argv[0] : JS_UNDEFINED;
        if (!JS_IsNull(callback) && !JS_IsUndefined(callback) && !JS_IsFunction(ctx, callback))
            return JS_ThrowTypeError(ctx, "getAsString's callback is a function");
        if (argc < 1) return JS_ThrowTypeError(ctx, "getAsString needs a callback");
        if (!JS_IsFunction(ctx, callback)) return JS_UNDEFINED;
    }
    const DTItem *item = NULL;
    for (uint32_t i = 0; i < s->count && item == NULL; i++)
        if (s->items[i].id == r->id) item = &s->items[i];
    switch (magic) {
    case I_KIND: return JS_NewString(ctx, item == NULL ? "" : item->file ? "file" : "string");
    case I_TYPE: return item == NULL ? JS_NewString(ctx, "") : JS_NewStringLen(ctx, item->type, item->type_length);
    case I_GET_AS_FILE: return item != NULL && item->file ? JS_DupValue(ctx, item->data) : JS_NULL;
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
    /* getAsString(callback): the text item's string, given to the callback
     * in a task of its own. */
    if (item == NULL || item->file) return JS_UNDEFINED;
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
    s->list = ref_new(ctx, &item_list_slot, object, 0);
    s->files = JS_IsException(s->list) ? JS_EXCEPTION : d_file_list_of(dom, ctx, object);
    if (JS_IsException(s->list) || JS_IsException(s->files)) {
        if (JS_IsException(s->list)) s->list = JS_UNDEFINED;
        if (JS_IsException(s->files)) s->files = JS_UNDEFINED;
        JS_FreeValue(ctx, object);
        return JS_EXCEPTION;
    }
    return object;
}

uint32_t d_data_transfer_file_count(JSValueConst owner)
{
    const DTStore *s = store_of(owner);
    uint32_t count = 0;
    for (uint32_t i = 0; s != NULL && i < s->count; i++) count += s->items[i].file;
    return count;
}

JSValue d_data_transfer_file(JSContext *ctx, JSValueConst owner, uint32_t index)
{
    const DTStore *s = store_of(owner);
    for (uint32_t i = 0; s != NULL && i < s->count; i++)
        if (s->items[i].file && index-- == 0) return JS_DupValue(ctx, s->items[i].data);
    return JS_NULL;
}

int d_data_transfer_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global)
{
    static const JSClassDef list_class = {.class_name = "DataTransferItemList", .finalizer = ref_finalize,
                                          .gc_mark = ref_mark, .exotic = &list_exotic};
    static const JSClassDef item_class = {.class_name = "DataTransferItem", .finalizer = ref_finalize,
                                          .gc_mark = ref_mark};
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
