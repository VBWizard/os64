// modules.c — a document's module map (modules.h).

#include "modules.h"

#include "importmap.h"
#include "os64/fmt.h"
#include "os64/io.h"
#include "os64/mem.h"
#include "os64/proc.h"
#include "os64/str.h"
#include "os64/url.h"
#include "script_job.h"
#include "scripts.h"
#include "way/origin.h"

typedef enum {
    MOD_FETCHING,
    // Its source in hand and not compiled by the map: it arrived while a
    // script ran (an inline module a script connected, or document.write
    // wrote), or an import() loaded it in part (Module.partial). The
    // compile waits for the runtime to be between tasks
    // (yonder_modules_settle).
    MOD_PENDING,
    MOD_COMPILED,           // in the engine under its name, unresolved until an entry runs
    // Fetched for the engine's loader (a dynamic import), which compiles it
    // itself: the map has no handle for it, and learns what it imports as
    // the loader is asked for those (engine_resolve).
    MOD_LOADED,
    // Fetched and typed, and its compile threw: HTML's "error to rethrow".
    // A graph that reaches it is complete; when its entry runs, the engine
    // asks the loader for it, compiles its source again and throws what
    // that compile throws, which the window hears as a script's error.
    MOD_BROKEN,
    // Not fetched, or not JavaScript: nothing runs. With `again`, a new ask
    // makes it FETCHING again (raise, engine_source).
    MOD_FAILED
} ModState;

// Module.asker: the document, as a script element's or a preload's ask.
#define ASKER_CLIENT (-1)

typedef struct {
    // The engine's name for it: the URL asked for (the map's key, as
    // HTML's map is keyed), or an inline module's own.
    char *name;
    // What its imports resolve against, its base URL: its URL after its
    // redirects, or an inline module's document's base URL when it was
    // prepared.
    char *base;
    char *meta;             // PENDING: the import.meta.url its compile will give it
    ModState state;
    // How it was asked for, and what it hands to its own imports: the
    // asker's, then with the policy its answer named. `asker` is the module
    // that imports it, whose base URL its request names, or ASKER_CLIENT.
    os64_dom_script_options_t options;
    int32_t asker;
    // The latest ask of the map's (yonder_modules.asks) that reached it: an
    // ask reaches a module once, so a graph asks once for what fails.
    uint32_t asked;
    // FAILED: whether asking again could succeed, and how many import()
    // calls had been made when it failed, each of which shares the failure.
    bool again;
    uint64_t failed_calls;
    // LOADED: one of its imports, or of theirs, could not be had, and the
    // engine asked for no import after it. `deps` lacks those, so a graph
    // that reaches the module has it compiled by the map, which reads them
    // all (reach).
    bool partial;
    uint64_t job;           // FETCHING
    char *source;           // the text the loader answers from (CONTRACT.md)
    size_t length;
    os64_js_module_t *handle;
    os64_js_module_t *importer; // no handle: the module last run in its place (importer_of)
    // Until it is compiled: its compiled form, when the cache holds its
    // body (yonder_modules_answered).
    yonder_bytecode_t *bytecode;
    int32_t *deps;          // the modules its static imports name
    uint32_t ndeps, depcap;
    // FAILED: one of this file's own strings, or `words`, the engine's. A
    // script that has not heard its failure yet holds it still when a second
    // fetch of the module fails with another, so neither is freed before the
    // map is: only a failure that is kept has the engine's words.
    const char *why;
    char *words;
    bool run;               // run as an entry
    uint32_t walk;          // the graph walk that last reached it
} Module;

struct yonder_modules {
    os64_js_realm_t *realm;         // the document's, NULL once dropped
    // The page's totals, the root host's (modules.h), NULL once dropped;
    // `frame` says the document is a frame's.
    yonder_modules_page_t *page;
    bool frame;
    yonder_modules_net_t net;
    yonder_diag_t *diag;
    Module *mods;
    uint32_t count, cap;
    size_t bytes;           // the sources kept
    uint32_t walk;
    bool ended;             // refusing: yonder_modules_end
    int32_t reading;        // the module whose requests are being read
    bool taken;             // a fetch the loader took over: graphs to walk again
    uint32_t asks;          // the script elements' and preloads' asks so far
    // What engine_resolve answered last, which engine_source is asked for
    // next when the engine has no such module: the module that imports it,
    // or ASKER_CLIENT for a classic script's import(), with that script's
    // options and referrer ("" for none), its own.
    int32_t from;
    bool imported;          // by an import statement, so `from` depends on it
    os64_dom_script_options_t from_options;
    char *from_referrer;
    // The modules PENDING, so that yonder_modules_owed, asked every pass of
    // the root's map and of every frame's, reads three fields and walks
    // nothing, and a settle with nothing to compile walks nothing. Every
    // write of a made slot's state goes through state_set, which keeps
    // it: a module enters PENDING when its compile is refused
    // because a script is running (try_compile), or when a graph reaches
    // one loaded in part (reach), and leaves when a settle's
    // compile ends it COMPILED, BROKEN or FAILED. A new slot is FETCHING.
    // The map's end and drop leave the count as it is, since an ended map
    // owes nothing. The host build compares it with a walk at every `owed`
    // (YONDER_MODULES_CHECK), so a write that skipped state_set traps at
    // the next ask wherever it is. Two writes have no mutant: LOADED is
    // never reached from PENDING (a PENDING module has its source, which
    // engine_source answers before it fetches), and FAILED is reached from
    // PENDING only by a settle's compile failing other than by a syntax
    // error, as out of memory, which no case can provoke.
    uint32_t pending;
    yonder_import_map_t *imports;   // the window's import map (importmap.h)
    bool mapped;            // an import map has been registered
};

static char *copy(const char *text)
{
    size_t n = os64_strlen(text) + 1;
    char *c = os64_malloc(n);
    if (c != NULL)
        os64_memcpy(c, text, n);
    return c;
}

static int32_t find(const yonder_modules_t *m, const char *name)
{
    for (uint32_t i = 0; i < m->count; i++)
        if (os64_streq(m->mods[i].name, name))
            return (int32_t)i;
    return -1;
}

// Module `i`'s state, the map's PENDING count kept with it.
static void state_set(yonder_modules_t *m, int32_t i, ModState state)
{
    Module *mod = &m->mods[i];
    if (mod->state == MOD_PENDING)
        m->pending--;
    if (state == MOD_PENDING)
        m->pending++;
    mod->state = state;
}

// A module the page's caps refuse, counted on the page's record as one
// FAILED line however many are refused, and given no line of its own by
// the map (a module script's entry still has its element's, as any failed
// module script does): a page past a cap may ask for thousands, and has
// by then filled the room plain lines share, which a FAILED line does not
// take.
static void refused(yonder_modules_t *m)
{
    char said[96];
    os64_snprintf(said, sizeof(said), "refused past the page's caps (%u modules, %lu MiB of source)",
                  (unsigned)YONDER_MODULES_MAX, (unsigned long)(YONDER_MODULES_BYTES_MAX >> 20));
    yonder_diag_failed(m->diag, "modules", said);
}

// A new slot named `name`, FETCHING with no fetch yet: its index, or -1 past
// YONDER_MODULES_MAX for the page (refused before anything is stored) or out
// of memory. Slots are named by index everywhere, since a new one may move
// the table.
static int32_t slot_new(yonder_modules_t *m, const char *name)
{
    if (m->ended)
        return -1;
    if (m->page->count >= YONDER_MODULES_MAX) {
        refused(m);
        return -1;
    }
    if (m->count == m->cap) {
        uint32_t cap = m->cap != 0 ? m->cap * 2 : 16;
        Module *mods = os64_realloc(m->mods, cap * sizeof(*mods));
        if (mods == NULL)
            return -1;
        m->mods = mods;
        m->cap = cap;
    }
    char *kept = copy(name);
    if (kept == NULL)
        return -1;
    Module *mod = &m->mods[m->count];
    os64_memset(mod, 0, sizeof(*mod));
    mod->name = kept;
    mod->state = MOD_FETCHING;
    mod->asker = ASKER_CLIENT;
    m->page->count++;
    return (int32_t)m->count++;
}

// What went wrong with the module, on the page's record under the script
// key the page's other scripts use, with where when `stack` says
// (yonder_scripts_failure: a module is compiled under its address, so a
// place in its own source is the line and column alone).
static void record(yonder_modules_t *m, int32_t i, const char *why, const char *stack)
{
    char key[OS64_DOM_URL_MAX + 16];
    os64_snprintf(key, sizeof(key), "script %s", m->mods[i].name);
    char placed[OS64_JS_MESSAGE_CAP + OS64_DOM_URL_MAX + 128];
    yonder_scripts_failure(NULL, m->mods[i].name, why, stack, placed, sizeof(placed));
    yonder_diag_failed(m->diag, key, placed);
}

// The module failed, `why` what a graph reaching it fails with (Module.why;
// kept, not copied): false when it had failed already.
static bool fail_unsaid(yonder_modules_t *m, int32_t i, const char *why)
{
    Module *mod = &m->mods[i];
    if (mod->state == MOD_FAILED)
        return false;
    state_set(m, i, MOD_FAILED);
    os64_js_import_call_t call;
    os64_js_realm_import_call(m->realm, &call);
    mod->failed_calls = call.calls;
    mod->again = false;
    mod->job = 0;
    yonder_bytecode_free(mod->bytecode);
    mod->bytecode = NULL;
    mod->why = why;
    return true;
}

// The module failed, said once on the record.
static void fail(yonder_modules_t *m, int32_t i, const char *why)
{
    if (fail_unsaid(m, i, why))
        record(m, i, why, "");
}

// What a fetch that never answered fails with.
static const char k_unfetched[] = "the module could not be fetched";

// The module failed in its fetch or by its answer, which another fetch may
// better.
static void fail_fetch(yonder_modules_t *m, int32_t i, const char *why)
{
    fail(m, i, why);
    m->mods[i].again = true;
}

// Module `i`'s request, as its slot says it was asked for.
static yonder_module_ask_t ask_of(const yonder_modules_t *m, int32_t i)
{
    const Module *mod = &m->mods[i];
    return (yonder_module_ask_t){mod->name, mod->options, mod->asker >= 0 ? m->mods[mod->asker].base : NULL};
}

// Module `i`, FETCHING, asked for with `options` by `asker`.
static void fetch_start(yonder_modules_t *m, int32_t i, os64_dom_script_options_t options, int32_t asker)
{
    m->mods[i].options = options;
    m->mods[i].asker = asker;
    const yonder_module_ask_t ask = ask_of(m, i);
    uint64_t job = m->net.start != NULL
        ? m->net.start(m->net.opaque, &ask, YONDER_MODULE_TOKEN | (uint32_t)(i + 1)) : 0;
    if (job == 0)
        fail_fetch(m, i, k_unfetched);
    else
        m->mods[i].job = job;
}

// Module `to` among the modules `from` imports: false on no memory.
static bool depend(yonder_modules_t *m, int32_t from, int32_t to)
{
    Module *mod = &m->mods[from];
    if (mod->ndeps == mod->depcap) {
        uint32_t cap = mod->depcap != 0 ? mod->depcap * 2 : 4;
        int32_t *deps = os64_realloc(mod->deps, cap * sizeof(*deps));
        if (deps == NULL)
            return false;
        mod->deps = deps;
        mod->depcap = cap;
    }
    mod->deps[mod->ndeps++] = to;
    return true;
}

// Ask `seq` reaches module `i`, which `asker` names with `options`: true
// when it had not and the module's imports are to be reached too. One that
// failed is fetched again, and reaches them when it compiles, as one loaded
// in part does. The engine holds no copy of that one, having let go of
// every module whose imports it could not resolve.
static bool reach(yonder_modules_t *m, int32_t i, uint32_t seq, os64_dom_script_options_t options, int32_t asker)
{
    Module *mod = &m->mods[i];
    if (mod->asked >= seq)
        return false;
    mod->asked = seq;
    if (mod->state == MOD_LOADED && mod->partial && (mod->meta = copy(mod->base)) != NULL) {
        mod->partial = false;
        mod->ndeps = 0;
        state_set(m, i, MOD_PENDING);
        return false;
    }
    if (mod->state != MOD_FAILED || !mod->again)
        return true;
    state_set(m, i, MOD_FETCHING);
    fetch_start(m, i, options, asker);
    return false;
}

// Ask `seq` for module `i`, already in the map, and everything it reaches.
// Iterative, as yonder_modules_graph is, and as bounded: an ask reaches each
// module once. With no memory for the walk what failed stays failed.
static void raise(yonder_modules_t *m, int32_t i, uint32_t seq, os64_dom_script_options_t options, int32_t asker)
{
    if (!reach(m, i, seq, options, asker) || m->mods[i].ndeps == 0)
        return;
    int32_t *stack = os64_malloc(m->count * sizeof(*stack));
    if (stack == NULL)
        return;
    uint32_t top = 0;
    stack[top++] = i;
    while (top > 0) {
        int32_t from = stack[--top];
        for (uint32_t d = 0; d < m->mods[from].ndeps; d++) {
            int32_t dep = m->mods[from].deps[d];
            if (reach(m, dep, seq, m->mods[from].options, from))
                stack[top++] = dep;
        }
    }
    os64_free(stack);
}

// Whether a header's name (not NUL-terminated) is `want`, in any case.
static bool header_named(const char *name, size_t length, const char *want)
{
    if (length != os64_strlen(want))
        return false;
    for (size_t i = 0; i < length; i++) {
        char a = name[i] >= 'A' && name[i] <= 'Z' ? (char)(name[i] + 32) : name[i];
        if (a != want[i])
            return false;
    }
    return true;
}

// Module `i`'s fetch handed to the page's record (net.kept), `source` its
// source as accept() read it or NULL; before anything takes the source.
static void kept(yonder_modules_t *m, int32_t i, const os64_dom_response_t *response, const char *source,
                 size_t length)
{
    if (m->net.kept == NULL)
        return;
    const char *final = response->url != NULL && response->url[0] != '\0' ? response->url : m->mods[i].name;
    m->net.kept(m->net.opaque, YONDER_MODULE_TOKEN | (uint32_t)(i + 1), m->mods[i].name, final, source, length);
}

// What a module past the page's source cap fails with (refuse).
static const char k_over[] = "the page's modules are more than yonder keeps";

// Module `i` past the page's source cap: failed, so a graph reaching it
// fails and its element hears `error`, and counted on the one `modules`
// line with no line of its own from the map (refused).
static void refuse(yonder_modules_t *m, int32_t i)
{
    refused(m);
    (void)fail_unsaid(m, i, k_over);
}

// The room the page's caps leave for one more module's source.
static size_t room(const yonder_modules_t *m)
{
    return YONDER_MODULES_BYTES_MAX - m->page->bytes;
}

// A response a module may be made from (HTML's "fetch a single module
// script"): ok, a 2xx status, typed as JavaScript, no longer than a script
// may be or than the page's caps leave `room` for (`why` is then k_over).
// Its text read as UTF-8 into `*source`, or `why` says what was wrong, and
// `again` whether another fetch may be answered better (fail_fetch).
static bool accept(const os64_dom_response_t *response, size_t room, char **source, size_t *length,
                   const char **why, bool *again)
{
    *source = NULL;
    *again = true;
    if (!response->ok) {
        *why = k_unfetched;
        return false;
    }
    if (response->status < 200 || response->status > 299) {
        *why = "the module's server did not answer it";
        return false;
    }
    bool typed = false;
    way_header_t h;
    for (size_t at = 0; way_header_next(response->headers, response->headers_length, &at, &h);) {
        if (header_named(h.name, h.name_len, "content-type"))
            typed = os64_dom_javascript_mime(h.value, h.value_len);
    }
    if (!typed) {
        *why = "the module is not typed as JavaScript";
        return false;
    }
    *again = false;
    if (response->has_body && response->body_length > SCRIPT_SOURCE_MAX) {
        *why = "the module is longer than a script may be";
        return false;
    }
    // Past the page's source cap: refused before its text is made.
    if (response->has_body && response->body_length > room) {
        *why = k_over;
        return false;
    }
    // A successful answer with no body (204, 205) is an empty module.
    *source = response->has_body ? yonder_script_decode(response->body, response->body_length, "utf-8", NULL, length)
                                 : yonder_script_decode((const uint8_t *)"", 0, "utf-8", NULL, length);
    if (*source == NULL) {
        *why = "no memory for the module's source";
        return false;
    }
    return true;
}

static void each_request(void *opaque, const char *specifier);

// The module's source compiled under its name with import.meta.url `url`,
// or read from its kept blob (BYTECODE_CACHE.md § 9), and its imports
// found or fetched. A compile from a body the cache holds is kept beside
// it. A runtime in a call (a script is running) cannot compile: the module
// waits, PENDING, for settle.
static void try_compile(yonder_modules_t *m, int32_t i, const char *url)
{
    os64_js_outcome_t out;
    os64_js_module_t *handle = NULL;
    yonder_bytecode_t *kept = m->mods[i].bytecode;
    os64_js_bytecode_t bc = {0};
    if (kept != NULL)
        bc = (os64_js_bytecode_t){.blob = kept->blob, .blob_length = kept->length, .keep = m->net.keep != NULL};
    int64_t began = os64_micros();
    os64_js_status_t status =
        kept != NULL ? os64_js_realm_module_compile_bytecode(m->realm, OS64_JS_ABI_ID, m->mods[i].source,
                                                             m->mods[i].length, m->mods[i].name, url, &bc, &handle,
                                                             &out)
                     : os64_js_realm_module_compile(m->realm, OS64_JS_ABI_ID, m->mods[i].source, m->mods[i].length,
                                                    m->mods[i].name, url, &handle, &out);
    int64_t ended = os64_micros();
    // What the page's compiles cost, its frames' with its own: one record
    // line and not one a module or a map, since a page of hundreds would
    // crowd the record's facts out. One read from its kept bytecode counts
    // its read's cost, and the line says how many were and how many were a
    // frame's. A module the engine's own loader compiles, a dynamic
    // import's, is not seen here.
    if (handle != NULL && began >= 0 && ended >= began) {
        yonder_modules_page_t *p = m->page;
        p->compiled++;
        p->compile_us += ended - began;
        p->compile_bytes += m->mods[i].length;
        p->from_bytecode += bc.from_blob;
        p->in_frames += m->frame;
        char took[160];
        size_t at = (size_t)os64_snprintf(took, sizeof(took), "%lu in %ld us, %lu bytes", (unsigned long)p->compiled,
                                          (long)p->compile_us, (unsigned long)p->compile_bytes);
        if (p->from_bytecode > 0 && at < sizeof(took))
            at += (size_t)os64_snprintf(took + at, sizeof(took) - at, ", %lu from bytecode",
                                        (unsigned long)p->from_bytecode);
        if (p->in_frames > 0 && at < sizeof(took))
            os64_snprintf(took + at, sizeof(took) - at, ", of them %lu in frames", (unsigned long)p->in_frames);
        yonder_diag_fact(m->diag, "modules compiled", took);
    }
    if (status == OS64_JS_BUSY) {
        if (m->mods[i].meta == NULL && (m->mods[i].meta = copy(url)) == NULL) {
            fail(m, i, "no memory for the module's address");
            return;
        }
        state_set(m, i, MOD_PENDING);
        return;
    }
    // Compiled or read, or refused: the compiled form is done with.
    if (bc.kept != NULL)
        m->net.keep(m->net.opaque, kept, bc.kept, bc.kept_length);
    yonder_bytecode_free(kept);
    m->mods[i].bytecode = NULL;
    if (handle == NULL && status == OS64_JS_EXCEPTION) {
        // A syntax error: the module's to rethrow when an entry runs.
        state_set(m, i, MOD_BROKEN);
        record(m, i, out.message[0] != '\0' ? out.message : "the module did not compile", out.stack_trace);
        return;
    }
    if (handle == NULL) {
        if (m->mods[i].words == NULL && out.message[0] != '\0')
            m->mods[i].words = copy(out.message);
        fail(m, i, m->mods[i].words != NULL ? m->mods[i].words : "the module did not compile");
        return;
    }
    m->mods[i].handle = handle;
    state_set(m, i, MOD_COMPILED);
    m->reading = i;
    os64_js_realm_module_requests(m->realm, OS64_JS_ABI_ID, handle, each_request, m, &out);
    m->reading = -1;
    if (out.status != OS64_JS_OK)
        fail(m, i, "the module's imports could not be read");
}

// The module's source, its own now (`source` is moved in), kept for the
// loader and compiled (try_compile).
static void compile(yonder_modules_t *m, int32_t i, char *source, size_t length, const char *url)
{
    if (length > room(m)) {
        os64_free(source);
        refuse(m, i);
        return;
    }
    m->mods[i].source = source;
    m->mods[i].length = length;
    m->bytes += length;
    m->page->bytes += length;
    try_compile(m, i, url);
}

// One of the reading module's static imports: resolved, found in the map
// or fetched, and named among its dependencies.
static void each_request(void *opaque, const char *specifier)
{
    yonder_modules_t *m = opaque;
    int32_t from = m->reading;
    if (from < 0 || m->mods[from].state != MOD_COMPILED)
        return;
    char *url;
    // HTML's "resolve a module specifier", through the window's import map.
    yonder_specifier_t resolved = yonder_import_map_resolve(m->imports, m->mods[from].base, specifier, &url);
    if (resolved != YONDER_SPECIFIER_OK) {
        // Not the graph's failure: the run resolves it again and throws a
        // TypeError, which the window hears (HTML's specifier error).
        char why[160];
        os64_snprintf(why, sizeof(why),
                      resolved == YONDER_SPECIFIER_BLOCKED ? "the import \"%.100s\" is blocked by the page's import map"
                      : resolved == YONDER_SPECIFIER_FAILED ? "the import \"%.100s\" could not be resolved"
                      : m->mapped ? "the import \"%.100s\" is a bare name no import map maps"
                      : "the import \"%.100s\" names no module (a bare name needs an import map)",
                      specifier);
        record(m, from, why, "");
        return;
    }
    // What the importer was asked with, its answer's policy in it, is what
    // it asks with; copied, since a new slot may move the table.
    const os64_dom_script_options_t options = m->mods[from].options;
    const uint32_t asked = m->mods[from].asked;
    int32_t dep = find(m, url);
    if (dep >= 0) {
        raise(m, dep, asked, options, from);
    } else {
        dep = slot_new(m, url);
        if (dep < 0) {
            // The importer fails, so its graph fails and its element hears
            // `error`. Past the page's count cap, slot_new counted the
            // import on the one `modules` line and the map gives the
            // importer no line of its own (refused).
            os64_free(url);
            if (m->page->count >= YONDER_MODULES_MAX)
                (void)fail_unsaid(m, from, "the page has more modules than yonder keeps");
            else
                fail(m, from, "no memory for the module's imports");
            return;
        }
        m->mods[dep].asked = asked;
        fetch_start(m, dep, options, from);
    }
    os64_free(url);
    if (!depend(m, from, dep))
        fail(m, from, "no memory for the module's imports");
}

// The name of the one-line module run in an entry's place (importer_of): no
// URL's, so no import finds it.
#define AGAIN_PREFIX "os64 again "

// THE ENGINE'S LOADER (libjs CONTRACT.md § Modules). resolve: a specifier
// as the module named `base` means it, and who asks for what it names kept
// for the source that may be asked for next. source: a module's text, from
// the map when it holds it (the engine unlists modules a failed run had not
// resolved, and asks again), else fetched now on this thread, which is how
// a dynamic import() of a module no graph reached arrives.
static char *engine_resolve(void *opaque, const char *base, const char *specifier)
{
    yonder_modules_t *m = opaque;
    if (m->ended)
        return NULL;
    os64_js_import_call_t call;
    os64_js_realm_import_call(m->realm, &call);
    os64_free(m->from_referrer);
    m->from_referrer = NULL;
    m->from = find(m, base);
    m->imported = m->from >= 0 && !call.own;
    m->from_options = OS64_DOM_SCRIPT_SAYS_NOTHING;
    char *url;
    if (m->from >= 0) {
        m->from_options = m->mods[m->from].options;
        (void)yonder_import_map_resolve(m->imports, m->mods[m->from].base, specifier, &url);
        // The map knows a LOADED module's imports from here alone.
        int32_t dep = url != NULL && m->imported && m->mods[m->from].state == MOD_LOADED ? find(m, url) : -1;
        if (dep >= 0 && !depend(m, m->from, dep)) {
            os64_free(url);
            url = NULL;
        }
        return url;
    }
    // Run again: the entry's own name, which is not a specifier of the page's.
    if (os64_strlen(base) >= sizeof(AGAIN_PREFIX) - 1 &&
        os64_memcmp(base, AGAIN_PREFIX, sizeof(AGAIN_PREFIX) - 1) == 0)
        return copy(specifier);
    // A classic script's dynamic import().
    const char *address = NULL;
    os64_dom_imports_t of = m->net.script != NULL
        ? m->net.script(m->net.opaque, base, &m->from_options, &address) : OS64_DOM_IMPORT_DOCUMENT;
    char document[OS64_DOM_URL_MAX];
    if (of == OS64_DOM_IMPORT_NONE) {
        address = "about:blank";
    } else if (of != OS64_DOM_IMPORT_ADDRESS) {
        if (m->net.base == NULL || !m->net.base(m->net.opaque, document, sizeof(document)))
            return NULL;
        address = document;
    }
    m->from_referrer = copy(of == OS64_DOM_IMPORT_NONE || of == OS64_DOM_IMPORT_TIMER ? "" : address);
    if (m->from_referrer == NULL)
        return NULL;
    (void)yonder_import_map_resolve(m->imports, address, specifier, &url);
    return url;
}

// Whether the script an import() in failed to resolve has no address of its
// own (os64_js_module_loader_t's baseless).
static bool engine_baseless(void *opaque, const char *base)
{
    yonder_modules_t *m = opaque;
    os64_dom_script_options_t options;
    const char *address;
    return !m->ended && m->net.script != NULL && find(m, base) < 0 &&
           m->net.script(m->net.opaque, base, &options, &address) == OS64_DOM_IMPORT_NONE;
}

// What import.meta.resolve answers in the module named `base`
// (os64_js_module_loader_t's meta): the specifier resolved as an import
// written there would be. A map that has ended still answers, as nothing is
// fetched, until yonder_modules_drop takes the loader away.
static char *engine_meta(void *opaque, const char *base, const char *specifier, char **why)
{
    yonder_modules_t *m = opaque;
    int32_t i = find(m, base);
    os64_js_outcome_t out;
    JSContext *context = os64_js_realm_context(m->realm, OS64_JS_ABI_ID, &out);
    if (i < 0 || context == NULL)
        return NULL;
    char *url;
    yonder_specifier_block_t block;
    if (yonder_import_map_resolve_by(m->imports, m->mods[i].base, specifier, &url, &block) == YONDER_SPECIFIER_OK)
        return url;
    // An empty specifier is worded as a relative one, as Chrome words it.
    const char *s = specifier;
    bool relative = s[0] == '\0' || s[0] == '/' ||
                    (s[0] == '.' && (s[1] == '/' || (s[1] == '.' && s[2] == '/')));
    const char *words = os64_js_words(context, block.asked != NULL
                                          ? block.null ? OS64_JS_WORDS_META_NULL : OS64_JS_WORDS_META_BACKTRACK
                                          : relative ? OS64_JS_WORDS_META_BASE : OS64_JS_WORDS_META_SPECIFIER);
    size_t room = os64_strlen(words) + os64_strlen(specifier) + 1;
    if (block.asked != NULL)
        room += os64_strlen(block.asked) + os64_strlen(block.key);
    *why = os64_malloc(room);
    if (*why != NULL && block.asked != NULL)
        os64_snprintf(*why, room, words, specifier, block.asked, block.key);
    else if (*why != NULL)
        os64_snprintf(*why, room, words, specifier);
    os64_free(block.asked);
    return NULL;
}

// The engine stops at an import of `from`'s that could not be had: `from`
// and every module it is loading `from` for are known in part. Each of
// those named the next among its imports before asking for it, and none is
// a module the engine has whole, which asks for no import again.
static void stopped_at(yonder_modules_t *m, int32_t from)
{
    if (m->mods[from].state != MOD_LOADED)
        return;
    m->mods[from].partial = true;
    for (bool more = true; more;) {
        more = false;
        for (uint32_t i = 0; i < m->count; i++) {
            Module *mod = &m->mods[i];
            for (uint32_t d = 0; mod->state == MOD_LOADED && !mod->partial && d < mod->ndeps; d++)
                if (m->mods[mod->deps[d]].partial)
                    more = mod->partial = true;
        }
    }
}

// engine_source's answer.
static bool source_of(yonder_modules_t *m, const char *name, const char **bytes, size_t *length)
{
    int32_t i = find(m, name);
    if (i >= 0 && m->mods[i].source != NULL) {
        // The engine compiles a LOADED one afresh, and names its imports
        // again as it does.
        if (m->mods[i].state == MOD_LOADED) {
            m->mods[i].ndeps = 0;
            m->mods[i].partial = false;
        }
        *bytes = m->mods[i].source;
        *length = m->mods[i].length;
        return true;
    }
    // A BROKEN module's source is answered above, and compiling it throws.
    // An import() made since a module failed asks for it again; one made
    // before shares the failure, and so does a graph's run, which none that
    // failed reaches.
    const bool made = i < 0, again = !made && m->mods[i].state == MOD_FAILED;
    if (again) {
        os64_js_import_call_t call;
        os64_js_realm_import_call(m->realm, &call);
        if (!m->mods[i].again || call.call <= m->mods[i].failed_calls)
            return false;
        state_set(m, i, MOD_FETCHING);
    }
    if (made && (i = slot_new(m, name)) < 0)
        return false;
    // A LOADED importer's dependency engine_resolve had no slot to name.
    if (made && m->imported && m->mods[m->from].state == MOD_LOADED && !depend(m, m->from, i)) {
        fail(m, i, "no memory for the module's imports");
        return false;
    }
    if (made || again) {
        m->mods[i].options = m->from_options;
        m->mods[i].asker = m->from;
    }
    // One a graph is fetching is asked for as the graph asked.
    yonder_module_ask_t ask = ask_of(m, i);
    if ((made || again) && m->from < 0)
        ask.referrer = m->from_referrer;
    // Not here yet: fetched now, its async fetch (if one is out) let go.
    // That fetch's answer never comes, and a graph waiting on it hears of
    // the module only by a walk: owed until the next settle.
    if (m->mods[i].job != 0) {
        if (m->net.cancel != NULL)
            m->net.cancel(m->net.opaque, m->mods[i].job);
        m->taken = true;
    }
    m->mods[i].job = 0;
    os64_dom_response_t response;
    if (m->net.run == NULL || !m->net.run(m->net.opaque, &ask, &response)) {
        const os64_dom_response_t none = {0};
        kept(m, i, &none, NULL, 0);
        fail_fetch(m, i, k_unfetched);
        return false;
    }
    char *source;
    size_t got;
    const char *why = NULL;
    bool better, ok = accept(&response, room(m), &source, &got, &why, &better);
    kept(m, i, &response, ok ? source : NULL, ok ? got : 0);
    if (ok)
        (void)way_policy_of_headers(response.headers, response.headers_length, &m->mods[i].options.policy);
    char *base = ok ? copy(response.url != NULL && response.url[0] != '\0' ? response.url : name) : NULL;
    if (m->net.release != NULL)
        m->net.release(m->net.opaque, &response);
    if (ok && base != NULL && got > room(m)) {
        ok = false;
        why = k_over;
    }
    if (!ok || base == NULL) {
        os64_free(source);
        os64_free(base);
        if (why == k_over)
            refuse(m, i);
        else if (!ok && better)
            fail_fetch(m, i, why);
        else
            fail(m, i, ok ? "no memory for the module's address" : why);
        return false;
    }
    m->mods[i].base = base;
    m->mods[i].source = source;
    m->mods[i].length = got;
    m->bytes += got;
    m->page->bytes += got;
    state_set(m, i, MOD_LOADED);
    *bytes = source;
    *length = got;
    return true;
}

static bool engine_source(void *opaque, const char *name, const char **bytes, size_t *length)
{
    yonder_modules_t *m = opaque;
    if (m->ended)
        return false;
    if (source_of(m, name, bytes, length))
        return true;
    if (m->imported)
        stopped_at(m, m->from);
    return false;
}

yonder_modules_t *yonder_modules_new(os64_js_realm_t *realm, yonder_modules_page_t *page, bool frame,
                                     const yonder_modules_net_t *net, yonder_diag_t *diag)
{
    if (realm == NULL || page == NULL || net == NULL)
        return NULL;
    yonder_modules_t *m = os64_calloc(1, sizeof(*m));
    if (m == NULL)
        return NULL;
    m->realm = realm;
    m->page = page;
    m->frame = frame;
    m->net = *net;
    m->diag = diag;
    m->reading = -1;
    m->imports = yonder_import_map_new();
    os64_js_outcome_t out;
    const os64_js_module_loader_t loader = {m, engine_resolve, engine_source, engine_baseless, engine_meta};
    if (m->imports == NULL || os64_js_realm_set_module_loader(realm, OS64_JS_ABI_ID, &loader, &out) != OS64_JS_OK) {
        yonder_import_map_free(m->imports);
        os64_free(m);
        return NULL;
    }
    return m;
}

void yonder_modules_end(yonder_modules_t *m)
{
    if (m == NULL || m->ended)
        return;
    m->ended = true;
    for (uint32_t i = 0; i < m->count; i++) {
        Module *mod = &m->mods[i];
        if (mod->job != 0 && m->net.cancel != NULL)
            m->net.cancel(m->net.opaque, mod->job);
        mod->job = 0;
    }
}

void yonder_modules_drop(yonder_modules_t *m)
{
    if (m == NULL || m->realm == NULL)
        return;
    yonder_modules_end(m);
    // The realm's loader let go: a retired realm takes NULL too (libjs's
    // finish has usually let it go already).
    os64_js_outcome_t out;
    (void)os64_js_realm_set_module_loader(m->realm, OS64_JS_ABI_ID, NULL, &out);
    for (uint32_t i = 0; i < m->count; i++) {
        (void)os64_js_realm_module_release(m->realm, OS64_JS_ABI_ID, m->mods[i].handle, &out);
        (void)os64_js_realm_module_release(m->realm, OS64_JS_ABI_ID, m->mods[i].importer, &out);
        m->mods[i].handle = m->mods[i].importer = NULL;
    }
    m->page->count -= m->count;
    m->page->bytes -= m->bytes;
    m->realm = NULL;
    m->page = NULL;
}

void yonder_modules_free(yonder_modules_t *m)
{
    if (m == NULL)
        return;
    for (uint32_t i = 0; i < m->count; i++) {
        os64_free(m->mods[i].name);
        os64_free(m->mods[i].base);
        os64_free(m->mods[i].meta);
        os64_free(m->mods[i].source);
        yonder_bytecode_free(m->mods[i].bytecode);
        os64_free(m->mods[i].deps);
        os64_free(m->mods[i].words);
    }
    os64_free(m->mods);
    os64_free(m->from_referrer);
    yonder_import_map_free(m->imports);
    os64_free(m);
}

bool yonder_modules_import_map(yonder_modules_t *m, yonder_import_map_t *parsed)
{
    if (m == NULL || m->ended) {
        yonder_import_map_free(parsed);
        return false;
    }
    m->mapped = true;
    return yonder_import_map_merge(m->imports, parsed);
}

int32_t yonder_modules_entry_src(yonder_modules_t *m, const char *url, const os64_dom_script_options_t *options)
{
    if (m == NULL || m->ended || url == NULL)
        return -1;
    const uint32_t seq = ++m->asks;
    int32_t i = find(m, url);
    if (i >= 0) {
        raise(m, i, seq, *options, ASKER_CLIENT);
        return i;
    }
    i = slot_new(m, url);
    if (i >= 0) {
        m->mods[i].asked = seq;
        fetch_start(m, i, *options, ASKER_CLIENT);
    }
    return i;
}

void yonder_modules_preload(yonder_modules_t *m, const char *url, const os64_dom_script_options_t *options)
{
    if (m != NULL && url != NULL && find(m, url) < 0)
        (void)yonder_modules_entry_src(m, url, options);
}

int32_t yonder_modules_entry_inline(yonder_modules_t *m, const char *source, size_t length, const char *name,
                                    const os64_dom_script_options_t *options)
{
    if (m == NULL || m->ended || source == NULL || name == NULL)
        return -1;
    int32_t i = slot_new(m, name);
    if (i < 0)
        return -1;
    m->mods[i].asked = ++m->asks;
    m->mods[i].options = *options;
    if (length > room(m)) {
        refuse(m, i);
        return i;
    }
    // Its base URL is the document's now, as HTML fixes a script's when it
    // is prepared, whatever <base> becomes before it compiles; and it is
    // the module's import.meta.url, as an inline module script's is.
    char base[OS64_DOM_URL_MAX];
    if (m->net.base == NULL || !m->net.base(m->net.opaque, base, sizeof(base)) ||
        (m->mods[i].base = copy(base)) == NULL) {
        fail(m, i, "the page's base URL could not be read");
        return i;
    }
    char *text = os64_malloc(length + 1);
    if (text == NULL) {
        fail(m, i, "no memory for the module's source");
        return i;
    }
    os64_memcpy(text, source, length);
    text[length] = '\0';
    compile(m, i, text, length, m->mods[i].base);
    return i;
}

yonder_graph_t yonder_modules_graph(yonder_modules_t *m, int32_t entry, const char **why)
{
    *why = NULL;
    if (m == NULL || entry < 0 || (uint32_t)entry >= m->count) {
        *why = "the module could not be begun";
        return YONDER_GRAPH_FAILED;
    }
    // Iterative: a chain of imports is as deep as a page makes it. Each
    // module is pushed once per walk, so `count` slots hold the stack.
    int32_t *stack = os64_malloc(m->count * sizeof(*stack));
    if (stack == NULL) {
        *why = "no memory to walk the module's imports";
        return YONDER_GRAPH_FAILED;
    }
    uint32_t walk = ++m->walk, top = 0;
    yonder_graph_t result = YONDER_GRAPH_READY;
    stack[top++] = entry;
    m->mods[entry].walk = walk;
    while (top > 0) {
        Module *mod = &m->mods[stack[--top]];
        if (mod->state == MOD_FAILED) {
            *why = mod->why;
            result = YONDER_GRAPH_FAILED;
            break;
        }
        if (mod->state == MOD_FETCHING || mod->state == MOD_PENDING) {
            result = YONDER_GRAPH_FETCHING;
            continue;               // a failure further on still outranks it
        }
        for (uint32_t d = 0; d < mod->ndeps; d++) {
            Module *dep = &m->mods[mod->deps[d]];
            if (dep->walk != walk) {
                dep->walk = walk;
                stack[top++] = mod->deps[d];
            }
        }
    }
    os64_free(stack);
    return result;
}

void yonder_modules_answered(yonder_modules_t *m, uint32_t token, const os64_dom_response_t *response,
                             yonder_bytecode_t *bytecode)
{
    uint32_t slot = (token & ~YONDER_MODULE_TOKEN) - 1;
    if (m == NULL || m->ended || (token & YONDER_MODULE_TOKEN) == 0 || response == NULL || slot >= m->count ||
        m->mods[slot].state != MOD_FETCHING || m->mods[slot].job == 0) {
        yonder_bytecode_free(bytecode);
        return;
    }
    m->mods[slot].job = 0;
    m->mods[slot].bytecode = bytecode;
    char *source;
    size_t length;
    const char *why = NULL;
    bool better, ok = accept(response, room(m), &source, &length, &why, &better);
    kept(m, (int32_t)slot, response, ok ? source : NULL, ok ? length : 0);
    if (!ok) {
        if (why == k_over)
            refuse(m, (int32_t)slot);
        else if (better)
            fail_fetch(m, (int32_t)slot, why);
        else
            fail(m, (int32_t)slot, why);
        return;
    }
    (void)way_policy_of_headers(response->headers, response->headers_length, &m->mods[slot].options.policy);
    char *base = copy(response->url != NULL && response->url[0] != '\0' ? response->url : m->mods[slot].name);
    if (base == NULL) {
        os64_free(source);
        fail(m, (int32_t)slot, "no memory for the module's address");
        return;
    }
    m->mods[slot].base = base;
    compile(m, (int32_t)slot, source, length, base);
}

bool yonder_modules_settle(yonder_modules_t *m)
{
    if (m == NULL || m->ended)
        return false;
    bool any = m->taken;
    m->taken = false;
    for (uint32_t i = 0; m->pending != 0 && i < m->count; i++)
        if (m->mods[i].state == MOD_PENDING) {
            try_compile(m, (int32_t)i, m->mods[i].meta);
            any = true;
        }
    return any;
}

bool yonder_modules_owed(const yonder_modules_t *m)
{
    if (m == NULL)
        return false;
#ifdef YONDER_MODULES_CHECK
    // The count against a walk of the map: a disagreement ends the run.
    uint32_t walked = 0;
    for (uint32_t i = 0; i < m->count; i++)
        walked += m->mods[i].state == MOD_PENDING;
    if (walked != m->pending) {
        os64_debug_log("yonder: the module map's PENDING count and its walk disagree");
        __builtin_trap();
    }
#endif
    return !m->ended && (m->taken || m->pending != 0);
}

// A one-line module importing `entry`, which has no handle of the map's, to
// run in its place. BROKEN: the engine throws what the entry's compile
// threw, as it does for a graph that reaches a broken module. LOADED: the
// engine has it already, by an import(), and evaluates it no second time;
// one that threw throws its error again. NULL on no memory.
static os64_js_module_t *importer_of(yonder_modules_t *m, int32_t entry)
{
    // As long as the entry's name, which a data: URL makes any length:
    // every byte of it escaped at worst, and the import around it.
    const char *target = m->mods[entry].name;
    size_t length = os64_strlen(target);
    char *source = os64_malloc(2 * length + 16), name[sizeof(AGAIN_PREFIX) + 12];
    os64_js_module_t *handle = NULL;
    if (source != NULL) {
        size_t at = 0;
        const char *head = "import '";
        while (*head != '\0')
            source[at++] = *head++;
        for (const char *p = target; *p != '\0'; p++) {
            if (*p == '\'' || *p == '\\')
                source[at++] = '\\';
            source[at++] = *p;
        }
        source[at++] = '\'';
        source[at++] = ';';
        source[at] = '\0';
        os64_snprintf(name, sizeof(name), AGAIN_PREFIX "%d", (int)entry);
        os64_js_outcome_t out;
        os64_js_realm_module_compile(m->realm, OS64_JS_ABI_ID, source, at, name, NULL, &handle, &out);
    }
    os64_free(source);
    return handle;
}

os64_js_status_t yonder_modules_run(yonder_modules_t *m, int32_t entry, os64_js_outcome_t *outcome)
{
    os64_memset(outcome, 0, sizeof(*outcome));
    if (m == NULL || m->ended || entry < 0 || (uint32_t)entry >= m->count) {
        outcome->status = OS64_JS_BAD_ARGUMENT;
        return outcome->status;
    }
    Module *mod = &m->mods[entry];
    os64_js_module_t *handle = mod->handle;
    // Run already, by another script: it is evaluated once, and one that
    // failed throws its failure for this script too. A run still waiting on a
    // top-level await is this script's as well: its failure is heard when it
    // comes, once for both.
    if (mod->run && os64_js_realm_module_state(m->realm, handle, NULL) != OS64_JS_MODULE_REJECTED)
        return OS64_JS_OK;
    if (handle == NULL) {
        os64_js_outcome_t out;
        (void)os64_js_realm_module_release(m->realm, OS64_JS_ABI_ID, mod->importer, &out);
        handle = mod->importer = importer_of(m, entry);
    }
    if (handle == NULL) {
        // The script's failure, not the runtime's (a sticky status would
        // retire the page's scripts for one module).
        outcome->status = OS64_JS_EXCEPTION;
        os64_strcopy(outcome->message, sizeof(outcome->message), "no memory to run the module");
        return outcome->status;
    }
    if (handle == mod->handle)
        mod->run = true;
    return os64_js_realm_module_run(m->realm, OS64_JS_ABI_ID, handle, outcome);
}
