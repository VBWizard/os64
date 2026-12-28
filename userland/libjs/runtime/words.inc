/* THE WORDS OF AN ERROR libjs AND ITS HOSTS THROW, by the engine's error
 * dialect (JS_GetErrorDialect, which a page's agent chooses): a page under
 * the Chrome agent reads what Chrome 159 says, any other a sentence of
 * ours. Each is a format taking the one string js_engine.h names, and the
 * two columns take the same one. The error's class is the thrower's and
 * the same under every dialect. */
static const char *const kWords[OS64_JS_WORDS][2] = {
    [OS64_JS_WORDS_IMPORT_FETCH] = {
        "the module '%s' could not be loaded",
        "Failed to fetch dynamically imported module: %s"},
    [OS64_JS_WORDS_IMPORT_SPECIFIER] = {
        "cannot resolve module specifier '%s'",
        "Failed to resolve module specifier '%s'"},
    [OS64_JS_WORDS_STATIC_SPECIFIER] = {
        "cannot resolve module specifier '%s'",
        "Failed to resolve module specifier \"%s\". Relative references must start with either \"/\", "
        "\"./\", or \"../\"."},
    [OS64_JS_WORDS_IMPORT_NO_BASE] = {
        "cannot resolve module specifier '%s' from a script of another site",
        "Failed to resolve module specifier '%s'. The base URL is about:blank because import() is called "
        "from a CORS-cross-origin script."},
};

JS_PUBLIC const char *os64_js_words(JSContext *context, os64_js_words_t which)
{
    return which < OS64_JS_WORDS ? kWords[which][JS_GetErrorDialect(context) == JS_ERROR_DIALECT_V8] : "%s";
}

/* A TypeError with those words about `about`, whole however long `about`
 * is: the engine's own throw cuts its text at 255 bytes, and a page reads
 * a module's address back out of these. */
static void words_throw(JSContext *context, os64_js_words_t which, const char *about)
{
    const char *words = os64_js_words(context, which);
    JS_ThrowTypeError(context, words, about);
    size_t length = os64_strlen(words) + os64_strlen(about);
    if (length < 256) return;
    JSValue error = JS_GetException(context);
    char *whole = js_malloc(context, length);
    if (whole != NULL) {
        os64_snprintf(whole, length, words, about);
        if (JS_IsObject(error))
            JS_DefinePropertyValueStr(context, error, "message", JS_NewString(context, whole),
                                      JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE);
        js_free(context, whole);
    }
    JS_FreeValue(context, JS_GetException(context));
    JS_Throw(context, error);
}
