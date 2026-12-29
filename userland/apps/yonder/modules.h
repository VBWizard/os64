#ifndef YONDER_MODULES_H
#define YONDER_MODULES_H

// A WINDOW'S MODULE MAP (HTML § "fetch a module script graph"; MODERN_WEB.md
// § Slice 3): every module a document's module scripts reach, by its URL,
// each fetched once if it can be had, compiled as it lands, and found by
// that name when a module that imports it runs (libjs CONTRACT.md
// § Modules). The map is per realm (IFRAME.md F.7.20): a page's and each of
// its frames' documents has its own, which is its realm's loader and
// compiles in that realm, so the same URL in two of them is two modules. A
// graph is READY when its entry
// and everything it imports, all the way down, have been fetched and
// compiled; FAILED when any of them could
// not be fetched or was not JavaScript, and then nothing of it runs. A
// module whose compile threw, and an import that names no module, do not
// fail the graph: its run throws the compile's error or a TypeError, which
// the window hears as a script's error (HTML's error to rethrow).
//
// A specifier means what the window's import map says (importmap.h), which
// the map holds: every import, static or dynamic, resolves through it.
//
// A module is fetched as HTML fetches one: a CORS GET through its
// document's own request path (scripts.h's options.request, slice 2's
// fetch job), so its origin rules, cookies and redirects are a script's
// request's in that document, a frame's with the frame's origin. Its
// response must be ok and typed as JavaScript, and is read as UTF-8.
//
// WHAT ITS REQUEST SAYS is its asker's to say (yonder_module_ask_t): a
// script element's or a preload's own attributes, and for an import the
// importer's fetch options and base URL. A module keeps the options it was
// asked with, its answer's Referrer-Policy put in the policy's place, and
// hands them to what it imports. Two askers of one URL are one request, the
// first's.
//
// A FAILED MODULE MAY BE ASKED FOR AGAIN, as HTML's map keeps no failed
// fetch: by a script element, or by an import() made after it failed, each
// of which asks for everything it reaches that failed, once. import()s made
// together therefore share one request and its failure. A script waiting on
// a module when it fails hears `error`, unless the module was asked for
// again before the host next walked the script's graph
// (yonder_modules_graph): it then waits for the new answer. A failure that
// asking again could not change (a cap of the page's, no memory) is kept,
// and a module that was fetched is never fetched again.

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <dom/dom.h>
#include "os64/js_engine.h"

#include "bytecode.h"
#include "diag.h"
#include "importmap.h"

typedef struct yonder_modules yonder_modules_t;

// A module fetch's token carries this bit, so the page's request answers
// (yonder_scripts_answered) tell a module's from its scripts' own requests,
// whose tokens libdom counts up from 1.
#define YONDER_MODULE_TOKEN 0x80000000u

// The most modules one page's graphs may hold, its frames' with its own,
// and the most source bytes its maps keep for them (the loader answers
// from them: CONTRACT.md).
#define YONDER_MODULES_MAX 2048
#define YONDER_MODULES_BYTES_MAX ((size_t)48 * 1024 * 1024)

// WHAT A PAGE'S MAPS HOLD TOGETHER: kept by its root host and lent to the
// root's map and to every frame's, so the caps above bound the page
// whatever frames it holds, a module past either is refused before its
// slot or its source is stored, and the page's compiles are one record
// line. A map's own count and bytes are given back when it is dropped.
typedef struct {
    uint32_t count;             // the modules the maps hold
    size_t bytes;               // the source bytes they keep
    uint32_t compiled;          // the compiles, a frame's counted in
    uint32_t from_bytecode;     // of them, read from a kept blob
    uint32_t in_frames;         // of them, a frame's map's
    int64_t compile_us;
    uint64_t compile_bytes;
} yonder_modules_page_t;

// One request for a module, borrowed for the call: a CORS GET of `url`, its
// credentials the options', its referrer policy theirs or, where they say
// none, the document's as it is at the call, and its referrer: NULL for
// the document's own (HTML's "client", which an element asks as), "" for
// none, else the asking script's base URL.
typedef struct {
    const char *url;
    os64_dom_script_options_t options;
    const char *referrer;
} yonder_module_ask_t;

typedef struct {
    void *opaque;
    // The fetch `ask` describes for map token `token`, its answer through
    // yonder_modules_answered; 0 when it was not begun.
    uint64_t (*start)(void *opaque, const yonder_module_ask_t *ask, uint32_t token);
    void (*cancel)(void *opaque, uint64_t id);
    // A dynamic import's fetch, run to its end on this thread inside the
    // task that asked (the task's own budget stops it), `*response` the
    // host's until `release`; false for a network error.
    bool (*run)(void *opaque, const yonder_module_ask_t *ask, os64_dom_response_t *response);
    void (*release)(void *opaque, os64_dom_response_t *response);
    // The document's base URL as the tree stands (its first <base href>,
    // else its address): an inline module's base URL, taken when it is
    // prepared, and a classic inline script's when it imports. False when
    // it cannot be read or will not fit in `cap`.
    bool (*base)(void *opaque, char *out, size_t cap);
    // What a dynamic import() in the classic script the engine knows by
    // `name` is asked with, and what it resolves against
    // (os64_dom_script_imports). NULL: every such script is an inline one
    // that says nothing.
    os64_dom_imports_t (*script)(void *opaque, const char *name, os64_dom_script_options_t *options,
                                 const char **address);
    // A module compiled from the source whose body the cache holds: its
    // blob (libjs's, taken) to be kept where `where` says (BYTECODE_CACHE.md
    // § 9). NULL keeps nothing.
    void (*keep)(void *opaque, const yonder_bytecode_t *where, uint8_t *blob, size_t length);
    // A module's fetch as the loader received it, for the page's record
    // (diag.h, a `module` line): by its map token, the address asked for
    // and the one it came from, and its source as read, or `source` NULL
    // when the fetch failed or its answer was not a module. Borrowed for
    // the call. NULL keeps nothing.
    void (*kept)(void *opaque, uint32_t token, const char *url, const char *final, const char *source,
                 size_t length);
} yonder_modules_net_t;

// A map for a document, its record `diag` (borrowed; NULL keeps none), the
// page's totals `page` (borrowed, kept until the map is dropped), and
// `frame` whether the document is a frame's. NULL on no memory, or when
// `realm` refuses the map as its loader (it has evaluated script while the
// runtime runs: libjs CONTRACT.md § Realms). The modules compile in
// `realm`, whose runtime must outlive the map's handles:
// yonder_modules_drop lets them go before the runtime is destroyed.
yonder_modules_t *yonder_modules_new(os64_js_realm_t *realm, yonder_modules_page_t *page, bool frame,
                                     const yonder_modules_net_t *net, yonder_diag_t *diag);
// Every fetch still out cancelled, and the map refusing from now on, with
// no call into the engine, so it may be made with script on the stack: the
// document is gone, and nothing of its map runs or is fetched again.
// import.meta.resolve, which does neither, answers until the drop.
void yonder_modules_end(yonder_modules_t *m);
// The map ended, and every module handle let go and the page's totals
// given back its count and bytes: before the runtime is destroyed, and
// with it idle (a release while it runs is refused, and the runtime's
// destroy frees that handle instead). The map stays, empty and refusing,
// until freed.
void yonder_modules_drop(yonder_modules_t *m);
void yonder_modules_free(yonder_modules_t *m);

// An entry: a module script with `src`, its graph fetched from `url` (one
// already in the map is shared, as HTML's map shares it, and what failed of
// it asked for again), or an inline
// one, compiled from `source` (copied) under `name` (one of its own, since
// the engine finds modules by name), the document's base URL now its base
// URL and its import.meta.url, as HTML fixes an inline module script's when
// it is prepared: now, or at the next settle when a script is running.
// `options` are the element's (os64_dom_script_options). The
// entry's id, or -1 when the map is full or out of memory.
int32_t yonder_modules_entry_src(yonder_modules_t *m, const char *url, const os64_dom_script_options_t *options);
int32_t yonder_modules_entry_inline(yonder_modules_t *m, const char *source, size_t length, const char *name,
                                    const os64_dom_script_options_t *options);
// A preload's module, begun as a `src` entry's is unless the map has the
// module already, whatever became of it: the caller names its links over
// and over as the parse goes on, and a link that failed is not a new ask
// each time.
void yonder_modules_preload(yonder_modules_t *m, const char *url, const os64_dom_script_options_t *options);

// HTML's "register an import map", for a map that parsed: `parsed` (a
// parse result, importmap.h; consumed) merged into the window's map, which
// every resolution from now on reads. False when the map is dropped or
// memory ran out (what merged before it did stays).
bool yonder_modules_import_map(yonder_modules_t *m, yonder_import_map_t *parsed);

typedef enum { YONDER_GRAPH_FETCHING, YONDER_GRAPH_READY, YONDER_GRAPH_FAILED } yonder_graph_t;
// How `entry`'s graph stands; FAILED with what failed in `*why` (the map's,
// good until it is freed).
yonder_graph_t yonder_modules_graph(yonder_modules_t *m, int32_t entry, const char **why);

// The answer to module fetch `token` (YONDER_MODULE_TOKEN set), borrowed:
// the module is compiled, and its imports fetched. Runs no script.
// `bytecode`, its compiled form when the cache holds its body, is TAKEN:
// the module is read from its blob when the blob is for this module, and a
// compile of it kept where it says.
void yonder_modules_answered(yonder_modules_t *m, uint32_t token, const os64_dom_response_t *response,
                             yonder_bytecode_t *bytecode);

// A module whose source arrived while a script ran (an inline module a
// script connected, or document.write wrote) cannot be compiled until the
// runtime is between tasks; and a fetch a dynamic import() took over from
// a graph's has no answer to come, so the graphs waiting on it must be
// walked again. owed says either waits; settle compiles the modules
// (outside every task) and clears the walk owed, true when it did either,
// which is the caller's cue to walk its graphs.
bool yonder_modules_owed(const yonder_modules_t *m);
bool yonder_modules_settle(yonder_modules_t *m);

// `entry`'s graph, READY, run inside the task the caller has open
// (os64_js_module_run's outcome). HTML evaluates a module once, and a second
// script naming one that failed hears its error again, so one run already is
// OK or throws what it threw. An entry with no handle of the map's (its
// compile threw, or an import() loaded it) is imported by a one-line module
// run in its place.
os64_js_status_t yonder_modules_run(yonder_modules_t *m, int32_t entry, os64_js_outcome_t *outcome);

#endif
