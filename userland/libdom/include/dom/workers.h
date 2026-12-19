#ifndef OS64_DOM_WORKERS_H
#define OS64_DOM_WORKERS_H

#include <dom/dom.h>

#pragma GCC visibility push(default)

/* A PAGE'S DEDICATED WORKERS (WORKERS.md; its § W1, as built, is this
 * header's record). A worker is a thread of the host's with a runtime of
 * its own, whose binding is made here with no document. */

/* A DEDICATED WORKER'S BINDING (WORKERS.md § The binding), made on the
 * worker's thread in its own runtime, which holds no other binding: no
 * document, no cluster, the browser's job and report policy. `options` are
 * the page's with `modern` set (a worker is a Modern Web surface) and `url`
 * the worker script's final URL, the global's base. A worker has no
 * document, so the hooks that answer for one are not called: alert,
 * script_connected, script_ran, activate, write, timing, screen, zoom,
 * readiness, referrer, last_modified and focus. The other hooks (the
 * clocks, broken, refused, failed, entropy) are called on the worker's
 * thread, with host_opaque; memory and the blob store are read there. The
 * global gets the worker floor (events, timers) and the modern rows
 * exposed to workers. `name` is the worker's (`new Worker`'s option),
 * `name_length` bytes, copied. */
typedef struct {
    const os64_dom_options_t *options;
    const char *name;
    size_t name_length;
} os64_dom_worker_settings_t;
os64_dom_t *os64_dom_create_worker(os64_js_runtime_t *, const os64_dom_worker_settings_t *, os64_js_outcome_t *);

/* Whether the worker's script has called close(): the host runs no task
 * of it after the one that called. False for a window's binding. */
bool os64_dom_worker_closed(const os64_dom_t *);

#pragma GCC visibility pop

#endif
