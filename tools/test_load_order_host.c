// What a document does between the end of its parse and its `load`
// (userland/apps/yonder/load_order.c) on the host: a small document, its
// queued tasks, its scripts and what each of them queues, driven by the
// machine's answers alone, the order it gives held to Chrome's
// (docs/design/pending/LOAD_ORDER.md § 5); then a random walk of such
// documents held to the rules every one must keep. Run by
// tools/test_load_order_host.sh.

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "load_order.h"

static int failures, checks;

static void check(int ok, const char *what)
{
    checks++;
    if (!ok) {
        failures++;
        printf("FAIL: %s\n", what);
    }
}

static uint64_t s_number;
static uint64_t take(void)
{
    return ++s_number;
}

// ── The document ───────────────────────────────────────────────────────

#define TASKS_MAX 256
#define SCRIPTS_MAX 8

typedef struct {
    char name;
    bool inline_module;
    int out;                    // steps until its source is in hand
    int queues;                 // tasks it queues as it runs
} script_t;

typedef struct {
    load_order_t order;
    struct { uint64_t number; char name; int queues; } tasks[TASKS_MAX];
    int ntasks;
    script_t deferred[SCRIPTS_MAX], async[SCRIPTS_MAX];
    int ndeferred, nasync;
    uint32_t async_runs;
    int listeners_queue;        // tasks DOMContentLoaded's listener queues
    int held;                   // steps something else holds the load for
    char log[512];
    int logged;
} doc_t;

static void say(doc_t *d, char c)
{
    if (d->logged + 1 < (int)sizeof(d->log))
        d->log[d->logged++] = c;
    d->log[d->logged] = '\0';
}

static void queue(doc_t *d, char name, int queues)
{
    if (d->ntasks == TASKS_MAX)
        return;
    d->tasks[d->ntasks].number = take();
    d->tasks[d->ntasks].name = name;
    d->tasks[d->ntasks++].queues = queues;
}

static load_facts_t facts_of(const doc_t *d)
{
    load_facts_t f = {.first = d->ntasks > 0 ? d->tasks[0].number : UINT64_MAX, .async_runs = d->async_runs};
    if (d->ndeferred > 0)
        f.deferred = d->deferred[0].out > 0 ? LOAD_SCRIPT_OUT
                     : d->deferred[0].inline_module ? LOAD_SCRIPT_READY_INLINE : LOAD_SCRIPT_READY;
    for (int i = 0; i < d->nasync && f.async != LOAD_SCRIPT_READY; i++)
        f.async = d->async[i].out > 0 ? LOAD_SCRIPT_OUT : LOAD_SCRIPT_READY;
    return f;
}

static void task_run(doc_t *d)
{
    char name = d->tasks[0].name;
    int queues = d->tasks[0].queues;
    memmove(d->tasks, d->tasks + 1, (size_t)--d->ntasks * sizeof(d->tasks[0]));
    say(d, name);
    // A chain queues itself for ever; any other task's children queue none.
    for (int i = 0; i < queues; i++)
        queue(d, name, queues == 1 ? 1 : 0);
}

static void script_run(doc_t *d, script_t *list, int *n, int at)
{
    script_t s = list[at];
    memmove(list + at, list + at + 1, (size_t)(--*n - at) * sizeof(list[0]));
    say(d, s.name);
    for (int i = 0; i < s.queues; i++)
        queue(d, (char)(s.name - 'A' + 'a'), 0);
}

// One turn: what the order says, or any task when it says nothing. The
// time passes for what is out. False once `load` has fired.
static bool step(doc_t *d)
{
    load_facts_t f = facts_of(d);
    load_order_t before = d->order;
    load_act_t would = load_order_peek(&d->order, &f);
    check(memcmp(&before, &d->order, sizeof(before)) == 0, "peek moves nothing");
    load_act_t act = load_order_next(&d->order, &f, take);
    check(act == would, "peek says what next does");
    switch (act) {
    case LOAD_DOES_NOTHING:
        if (d->ntasks > 0)
            task_run(d);
        break;
    case LOAD_DOES_TASK: check(d->ntasks > 0, "a task asked for is there"); task_run(d); break;
    case LOAD_DOES_INTERACTIVE: say(d, 'I'); break;
    case LOAD_DOES_DEFERRED: script_run(d, d->deferred, &d->ndeferred, 0); break;
    case LOAD_DOES_LISTENERS:
        say(d, 'D');
        for (int i = 0; i < d->listeners_queue; i++)
            queue(d, 'd', 0);
        break;
    case LOAD_DOES_ASYNC: {
        int at = 0;
        while (at < d->nasync && d->async[at].out > 0)
            at++;
        check(at < d->nasync, "an async script asked for is in hand");
        d->async_runs++;
        script_run(d, d->async, &d->nasync, at);
        break;
    }
    case LOAD_DOES_LOAD:
        if (d->held > 0)
            break;
        say(d, 'L');
        d->order = (load_order_t){0};
        return false;
    }
    for (int i = 0; i < d->ndeferred; i++)
        d->deferred[i].out -= d->deferred[i].out > 0;
    for (int i = 0; i < d->nasync; i++)
        d->async[i].out -= d->async[i].out > 0;
    d->held -= d->held > 0;
    return true;
}

// The document to its load and then its tasks, at most `most` of them.
static const char *run(doc_t *d, bool queued, int most)
{
    load_order_parsed(&d->order, queued, take);
    int turns = 0;
    while (step(d))
        if (++turns > 1000) {
            check(0, "a load that ends");
            break;
        }
    for (; d->ntasks > 0 && most > 0; most--)
        task_run(d);
    return d->log;
}

static void is(doc_t *d, bool queued, const char *want, const char *what)
{
    const char *got = run(d, queued, 8);
    check(strcmp(got, want) == 0, what);
    if (strcmp(got, want) != 0)
        printf("  got %s, wanted %s\n", got, want);
}

// ── The cases ──────────────────────────────────────────────────────────

static void cases(void)
{
    doc_t d = {0};
    is(&d, true, "IDL", "a plain page");
    d = (doc_t){0};
    is(&d, false, "IDL", "a plain frame");

    d = (doc_t){0};
    queue(&d, 'm', 0);
    queue(&d, 'n', 0);
    is(&d, true, "mnIDL", "the page's: what was queued runs first, still loading");
    d = (doc_t){0};
    queue(&d, 'm', 0);
    queue(&d, 'n', 0);
    is(&d, false, "IDLmn", "a frame's whose parser did not wait: after the load");
    d = (doc_t){0};
    queue(&d, 'm', 1);
    is(&d, true, "mIDLmmmmmmmm", "a task that queues itself for ever holds nothing");

    d = (doc_t){.ndeferred = 2, .deferred = {{'J', false, 0, 1}, {'K', false, 0, 1}}};
    is(&d, true, "IJKDLjk", "deferred scripts, interactive, what they queue after the load");
    d = (doc_t){.ndeferred = 2, .deferred = {{'J', false, 0, 1}, {'K', false, 0, 0}}};
    queue(&d, 'm', 0);
    is(&d, false, "IJKDLmj", "a frame's: no task between them");
    d = (doc_t){.ndeferred = 2, .deferred = {{'J', false, 0, 0}, {'K', false, 6, 0}}};
    queue(&d, 'm', 0);
    queue(&d, 'n', 0);
    is(&d, false, "IJmnKDL", "tasks run while the next one's source is out");

    d = (doc_t){.ndeferred = 2, .deferred = {{'J', false, 0, 0}, {'M', true, 0, 1}}};
    queue(&d, 'm', 0);
    is(&d, false, "IJmMDLm", "a frame's inline module: what was queued before the end runs first");
    d = (doc_t){.ndeferred = 2, .deferred = {{'M', true, 0, 1}, {'N', true, 0, 0}}};
    queue(&d, 'm', 0);
    is(&d, false, "ImMNDLm", "two modules have one number: the first's task waits for the load");
    d = (doc_t){.ndeferred = 1, .deferred = {{'M', true, 0, 1}}};
    is(&d, true, "IMDLm", "the page's inline module");

    d = (doc_t){.listeners_queue = 1};
    is(&d, true, "IDLd", "what DOMContentLoaded's listener queues waits for the load");

    d = (doc_t){.nasync = 1, .async = {{'A', false, 0, 0}}};
    is(&d, true, "IDAL", "an async script in hand: after DOMContentLoaded, before the load");
    d = (doc_t){.nasync = 1, .async = {{'A', false, 0, 2}}};
    is(&d, true, "IDAaaL", "what it queues comes before the load");
    d = (doc_t){.nasync = 1, .async = {{'A', false, 0, 0}}, .listeners_queue = 1};
    queue(&d, 'm', 0);
    is(&d, false, "IDmdAL", "what was queued by then runs before it");
    d = (doc_t){.nasync = 2, .async = {{'A', false, 0, 0}, {'B', false, 0, 0}}};
    queue(&d, 'm', 1);
    is(&d, false, "IDmABmLmmmmmmmm", "a chain runs once before the scripts, and once before the load");
    d = (doc_t){.nasync = 1, .async = {{'A', false, 8, 1}}, .listeners_queue = 1};
    queue(&d, 'm', 0);
    is(&d, true, "mIDdAaL", "one still out: tasks run, it runs as it lands, and then its own");
    d = (doc_t){.nasync = 1, .async = {{'A', false, 3, 0}}};
    queue(&d, 'm', 0);
    queue(&d, 'n', 0);
    is(&d, false, "IDmAnL", "one that lands with tasks still queued goes ahead of them");
    d = (doc_t){.nasync = 2, .async = {{'A', false, 9, 0}, {'B', false, 5, 0}}};
    is(&d, true, "IDBAL", "two that land apart run as they land");
    d = (doc_t){.nasync = 2, .async = {{'A', false, 0, 1}, {'B', false, 9, 0}}};
    is(&d, true, "IDAaBL", "one in hand and one out");

    d = (doc_t){.held = 12, .listeners_queue = 1};
    load_order_parsed(&d.order, true, take);
    for (int i = 0; i < 4; i++)
        (void)step(&d);
    check(strcmp(d.log, "ID") == 0, "a load held by something else: no task of the order's own");

    // A script connected while the load is held holds it too.
    d = (doc_t){.held = 6};
    load_order_parsed(&d.order, true, take);
    for (int i = 0; i < 4; i++)
        (void)step(&d);
    d.async[d.nasync++] = (script_t){'A', false, 4, 1};
    while (step(&d))
        ;
    check(strcmp(d.log, "IDAaL") == 0, "a script connected while the load is held is waited for");

    // DOMContentLoaded fired by somebody else, the load owed.
    d = (doc_t){.nasync = 1, .async = {{'A', false, 2, 1}}, .async_runs = 3};
    load_order_listened(&d.order, 3);
    while (step(&d))
        ;
    check(strcmp(d.log, "AaL") == 0, "a written document's load waits for its async script");
    d = (doc_t){.async_runs = 3};
    queue(&d, 'm', 0);
    load_order_listened(&d.order, 3);
    check(!step(&d) && strcmp(d.log, "L") == 0, "with none, its load is next, whatever ran before");

    load_order_t none = {0};
    load_facts_t f = {.first = 1};
    check(load_order_next(&none, &f, take) == LOAD_DOES_NOTHING, "a document still parsing has nothing to do");
}

// ── Any document ───────────────────────────────────────────────────────
//
// Each keeps these: every script and event once; interactive, the deferred
// scripts in order, DOMContentLoaded, the async ones, `load`, in that
// order; a load that ends though a task of its queues itself for ever.

static int at_of(const char *log, char c)
{
    const char *p = strchr(log, c);
    return p != NULL ? (int)(p - log) : -1;
}

static void walk(unsigned seed)
{
    srand(seed);
    doc_t d = {.ndeferred = rand() % 4, .nasync = rand() % 4, .listeners_queue = rand() % 3, .held = rand() % 9};
    int nd = d.ndeferred, na = d.nasync;
    for (int i = 0; i < nd; i++)
        d.deferred[i] = (script_t){(char)('P' + i), rand() % 3 == 0, rand() % 2 ? rand() % 12 : 0, rand() % 3};
    for (int i = 0; i < nd; i++)
        if (d.deferred[i].inline_module)
            d.deferred[i].out = 0;
    for (int i = 0; i < na; i++)
        d.async[i] = (script_t){(char)('W' + i), false, rand() % 2 ? rand() % 20 : 0, rand() % 3};
    for (int i = rand() % 4; i > 0; i--)
        queue(&d, (char)('e' + i), rand() % 2);
    const char *log = run(&d, rand() % 2, 0);
    int interactive = at_of(log, 'I'), listeners = at_of(log, 'D'), load = at_of(log, 'L');
    bool ok = interactive >= 0 && listeners > interactive && load == (int)strlen(log) - 1 &&
              strchr(log + interactive + 1, 'I') == NULL && strchr(log + listeners + 1, 'D') == NULL;
    int last = interactive;
    for (int i = 0; ok && i < nd; i++) {
        int at = at_of(log, (char)('P' + i));
        ok = at > last && at < listeners;
        last = at;
    }
    for (int i = 0; ok && i < na; i++) {
        int at = at_of(log, (char)('W' + i));
        ok = at > listeners && at < load;
    }
    check(ok, "any document keeps the order");
    if (!ok)
        printf("  seed %u: %s\n", seed, log);
}

int main(void)
{
    cases();
    for (unsigned seed = 1; seed <= 4000; seed++)
        walk(seed);
    printf("load_order: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
