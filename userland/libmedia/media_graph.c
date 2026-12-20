#include <os64/media_graph.h>
#include <os64/media_param.h>
#include <os64/media_channels.h>
#include <os64/media_buffer_source.h>
#include "media_dsp.h"
#include <math.h>

enum { NODES = OS64_GRAPH_NODES, EDGES = OS64_GRAPH_EDGES, EVENTS = 4096, POINTS = 262144,
       QUANTUM = OS64_GRAPH_FRAMES, CHANNELS = 32 };

typedef struct {
    os64_media_param_t timeline;
    bool control_rate;
} Param;

typedef struct {
    uint32_t id;
    os64_media_graph_kind_t kind;
    unsigned channels, count, mode, params, ports;
    bool discrete, muted, audible, started;
    Param param[5];
    MediaWave *wave;
    bool custom;
    uint16_t slot, tail;
    double phase, loop_start, loop_end, start_fraction;
    bool loop, feeds_compressor, varying;
    uint8_t width[QUANTUM];
    enum { LOOP_UNSET, LOOP_BELOW, LOOP_ABOVE, LOOP_ENTERED } loop_entry;
    MediaCompressor *compressor;
    os64_media_buffer_source_t voice;
    os64_media_buffer_region_t region;
    float samples[CHANNELS][QUANTUM];
} Node;

typedef struct { unsigned from, to, param, output, input; } Edge;
struct os64_media_graph {
    void *(*allocate)(size_t, size_t);
    void (*release)(void *);
    double rate;
    uint64_t rendered_until;
    unsigned size, edges, events, points, custom_waves;
    MediaWave *builtin[4];
    bool tail;
    Node *node[NODES];
    Edge edge[EDGES];
    bool dirty;
    unsigned order[NODES], incoming[EDGES], begin[NODES + 1];
    // Bit sets for transitive dependencies, used when rebuilding the order.
    uint64_t reach[NODES][NODES / 64];
};

typedef os64_media_graph_t Graph;
typedef os64_media_graph_change_t Change;
typedef os64_media_graph_result_t Result;

static Node *create(Graph *g, uint32_t id, unsigned kind)
{
    if (g->size == NODES) return NULL;
    Node *n = g->allocate(1, sizeof(*n));
    if (!n) return NULL;
    n->kind = kind;
    n->id = id;
    n->count = 2;
    n->ports = 1;
    n->channels = 1;
    n->params = kind == OS64_GRAPH_DESTINATION ? 0 : kind == OS64_GRAPH_BUFFER ? 2 : 1;
    n->param[0].timeline.initial = 1;
    n->param[0].control_rate = n->param[1].control_rate = kind == OS64_GRAPH_BUFFER;
    if (kind == OS64_GRAPH_OSCILLATOR) {
        n->params = 2;
        n->param[0].timeline.initial = 440;
    } else if (kind == OS64_GRAPH_COMPRESSOR) {
        n->compressor = g->allocate(1, sizeof(*n->compressor));
        if (!n->compressor) { g->release(n); return NULL; }
        n->params = 5;
        n->mode = 1;
        const float defaults[] = {-24, 30, 12, .003f, .25f};
        for (unsigned i = 0; i < n->params; ++i) {
            n->param[i].timeline.initial = defaults[i];
            n->param[i].control_rate = true;
        }
    }
    g->node[g->size++] = n;
    g->dirty = true;
    return n;
}

// Return admission under the edit lock. A sweep can free storage later
// because no renderer retains a node pointer across that lock.
static void uncharge(Graph *g, Node *n)
{
    for (unsigned i = 0; i < n->params; ++i) {
        os64_media_param_t *p = &n->param[i].timeline;
        g->events -= p->capacity;
        for (unsigned j = 0; j < p->count; ++j) {
            os64_media_event_t *e = &p->segments[j].event;
            if (e->kind == OS64_PARAM_CURVE) g->points -= e->points;
        }
    }
    if (n->custom) --g->custom_waves;
}

static void dispose(Graph *g, Node *n)
{
    for (unsigned i = 0; i < n->params; ++i) {
        os64_media_param_t *p = &n->param[i].timeline;
        for (unsigned j = 0; j < p->count; ++j) {
            os64_media_event_t *e = &p->segments[j].event;
            if (e->kind == OS64_PARAM_CURVE) g->release((void *)e->curve);
        }
        if (p->segments) g->release(p->segments);
    }
    if (n->compressor) g->release(n->compressor);
    if (n->custom) g->release(n->wave);
    g->release(n);
}

void os64_media_graph_dispose(Graph *g, os64_media_graph_sweep_t *w)
{
    while (w->count) dispose(g, w->detached[--w->count]);
}

static void sweep(Graph *g, os64_media_graph_sweep_t *w)
{
    unsigned end = 0;
    for (unsigned i = 0; i < NODES; ++i) w->retired[i] = false;
    // The render order may be stale. Follow outgoing audio and parameter
    // edges from each root, including processors still emitting delayed PCM.
    for (unsigned i = 0; i < g->size; ++i) {
        Node *n = g->node[i];
        w->first[i] = UINT16_MAX;
        bool root = !n->slot || w->hold[n->slot] || n->started || n->tail;
        w->remap[i] = root ? 0 : UINT16_MAX;
        if (root) w->queue[end++] = i;
    }
    for (unsigned i = 0; i < g->edges; ++i) {
        unsigned from = g->edge[i].from;
        w->next[i] = w->first[from];
        w->first[from] = i;
    }
    for (unsigned i = 0; i < end; ++i) {
        for (unsigned j = w->first[w->queue[i]]; j != UINT16_MAX; j = w->next[j]) {
            unsigned to = g->edge[j].to;
            if (w->remap[to] == UINT16_MAX) {
                w->remap[to] = 0;
                w->queue[end++] = to;
            }
        }
    }
    if (end == g->size) return;
    unsigned kept = 0;
    for (unsigned i = 0; i < g->size; ++i) {
        Node *n = g->node[i];
        if (w->remap[i] != UINT16_MAX) {
            w->remap[i] = kept;
            g->node[kept++] = n;
        } else {
            uncharge(g, n);
            w->retired[n->slot] = true;
            w->detached[w->count++] = n;
        }
    }
    g->size = kept;
    kept = 0;
    for (unsigned i = 0; i < g->edges; ++i) {
        Edge e = g->edge[i];
        e.from = w->remap[e.from];
        e.to = w->remap[e.to];
        if (e.from != UINT16_MAX && e.to != UINT16_MAX) g->edge[kept++] = e;
    }
    g->edges = kept;
    g->dirty = true;
}

static void destroy(Graph *g, unsigned index)
{
    Node *n = g->node[index];
    uncharge(g, n);
    dispose(g, n);
    --g->size;
    g->node[index] = g->node[g->size];
    unsigned kept = 0;
    for (unsigned i = 0; i < g->edges; ++i) {
        Edge e = g->edge[i];
        if (e.from == index || e.to == index) continue;
        if (e.from == g->size) e.from = index;
        if (e.to == g->size) e.to = index;
        g->edge[kept++] = e;
    }
    g->edges = kept;
    g->dirty = true;
}

Graph *os64_media_graph_new(double rate, uint32_t channels,
        void *(*allocate)(size_t, size_t), void (*release)(void *))
{
    if (!allocate || !release || !(rate >= 8000 && rate <= 96000) ||
        !channels || channels > CHANNELS) return NULL;
    Graph *g = allocate(1, sizeof(*g));
    if (!g) return NULL;
    g->allocate = allocate;
    g->release = release;
    g->rate = rate;
    Node *dest = create(g, 0, OS64_GRAPH_DESTINATION);
    if (!dest) { release(g); return NULL; }
    dest->count = channels;
    dest->mode = 2;
    return g;
}

void os64_media_graph_free(Graph *g)
{
    if (!g) return;
    while (g->size) destroy(g, g->size - 1);
    for (unsigned i = 0; i < 4; ++i) if (g->builtin[i]) g->release(g->builtin[i]);
    g->release(g);
}

static Result schedule(Graph *g, os64_media_param_t *p, const Change *cmd, double now)
{
    if (cmd->target < OS64_PARAM_SET || cmd->target > OS64_PARAM_HOLD) return OS64_GRAPH_INVALID;
    os64_media_event_t e = {.kind=cmd->target, .value=cmd->a, .time=cmd->b, .duration=cmd->c};
    float *copy = NULL;
    if (e.kind == OS64_PARAM_CURVE) {
        if (cmd->count < 2 || !cmd->data) return OS64_GRAPH_INVALID;
        if (cmd->count > POINTS - g->points) return OS64_GRAPH_FULL;
        copy = g->allocate(cmd->count, sizeof(float));
        if (!copy) return OS64_GRAPH_NOMEM;
        e.curve = copy;
        e.points = cmd->count;
        for (unsigned i = 0; i < e.points; ++i) copy[i] = cmd->data[i];
    }
    unsigned old = p->count;
    // A held target can replace the first future event with a set.
    // Remember that curve's ownership before its slot is overwritten.
    os64_media_event_t replaced = {0};
    if (e.kind == OS64_PARAM_HOLD) {
        for (unsigned i = 1; i < old; ++i) {
            if (p->segments[i - 1].event.kind == OS64_PARAM_TARGET &&
                p->segments[i - 1].event.time <= fmax(now, e.time) &&
                p->segments[i].event.time > fmax(now, e.time)) {
                replaced = p->segments[i].event;
                break;
            }
        }
    }
    os64_media_param_result_t result = os64_media_param_schedule(p, e, now);
    if (result == OS64_PARAM_FULL && g->events < EVENTS) {
        unsigned extra = p->capacity ? p->capacity : 4;
        if (extra > EVENTS - g->events) extra = EVENTS - g->events;
        os64_media_segment_t *list = g->allocate(p->capacity + extra, sizeof(*list));
        if (!list) {
            if (copy) g->release(copy);
            return OS64_GRAPH_NOMEM;
        }
        for (unsigned i = 0; i < old; ++i) list[i] = p->segments[i];
        if (p->segments) g->release(p->segments);
        p->segments = list;
        p->capacity += extra;
        g->events += extra;
        result = os64_media_param_schedule(p, e, now);
    }
    if (result != OS64_PARAM_OK) {
        if (copy) g->release(copy);
        return result == OS64_PARAM_FULL ? OS64_GRAPH_FULL :
               result == OS64_PARAM_OVERLAP ? OS64_GRAPH_OVERLAP : OS64_GRAPH_INVALID;
    }
    if (replaced.kind == OS64_PARAM_CURVE) {
        g->points -= replaced.points;
        g->release((void *)replaced.curve);
    }
    g->points += e.points;
    for (unsigned i = p->count; i < old; ++i) {
        os64_media_event_t *removed = &p->segments[i].event;
        if (removed->kind == OS64_PARAM_CURVE) {
            g->points -= removed->points;
            g->release((void *)removed->curve);
        }
    }
    return OS64_GRAPH_OK;
}

static unsigned find(Graph *g, uint32_t id)
{
    for (unsigned i = 0; i < g->size; ++i) if (g->node[i]->id == id) return i;
    return g->size;
}

static Result route(Graph *g, unsigned from, const Change *cmd)
{
    unsigned to = find(g, cmd->target);
    bool add = cmd->op == OS64_GRAPH_CONNECT;
    if (!from || cmd->param < 0 || (to == g->size && (add || cmd->target != -1)))
        return OS64_GRAPH_INVALID;
    Node *src = g->node[from], *dest = to < g->size ? g->node[to] : NULL;
    unsigned outputs = src->kind == OS64_GRAPH_SPLITTER ? src->ports : 1;
    unsigned inputs = dest && dest->kind == OS64_GRAPH_MERGER ? dest->ports : 1;
    if (cmd->a < (add ? 0 : -1) || cmd->b < (add ? 0 : -1) ||
        cmd->a >= outputs || cmd->b >= inputs) return OS64_GRAPH_INVALID;
    if (dest && ((unsigned)cmd->param > dest->params ||
        (!cmd->param && to && dest->kind != OS64_GRAPH_GAIN && !dest->compressor &&
         dest->kind != OS64_GRAPH_MERGER && dest->kind != OS64_GRAPH_SPLITTER))) return OS64_GRAPH_INVALID;
    unsigned kept = 0;
    for (unsigned i = 0; i < g->edges; ++i) {
        Edge e = g->edge[i];
        if (e.from == from && (cmd->a < 0 || cmd->a == e.output) &&
            (cmd->b < 0 || cmd->b == e.input) &&
            (!dest || (e.to == to && e.param == (unsigned)cmd->param))) {
            if (add) return OS64_GRAPH_OK;
        } else g->edge[kept++] = e;
    }
    if (add) {
        if (kept == EDGES) return OS64_GRAPH_FULL;
        g->edge[kept++] = (Edge){from, to, cmd->param, cmd->a, cmd->b};
    } else if (kept == g->edges && to != g->size) return OS64_GRAPH_MISSING;
    g->edges = kept;
    g->dirty = true;
    return OS64_GRAPH_OK;
}

static uint64_t frame(Graph *g, double t)
{
    return t >= (double)INT64_MAX / g->rate ? INT64_MAX : (uint64_t)ceil(t * g->rate);
}

// The caller holds the edit lock throughout. The new node has no edges.
// Install the wave last so a new shared table cannot outlive a failed edit.
static Result initialize(Graph *g, Node *n, const Change *c, double now)
{
    const os64_media_graph_init_t *init = c->init;
    if (init->slot >= NODES) return OS64_GRAPH_INVALID;
    n->slot = init->slot;
    Change channels = {.op=OS64_GRAPH_CHANNELS, .node=n->id, .a=init->channels,
                       .b=init->mode, .c=init->discrete};
    Result result = os64_media_graph_edit(g, &channels, now);
    if (result) return result;
    for (unsigned i = 0; i < n->params; ++i) {
        if (!(init->specified & (1u << i))) continue;
        Change set = {.op=OS64_GRAPH_AUTOMATE, .node=n->id, .target=OS64_PARAM_SET,
                      .param=i+1, .a=init->values[i]};
        result = os64_media_graph_edit(g, &set, now);
        if (result) return result;
    }
    if (n->kind == OS64_GRAPH_BUFFER) {
        Change loop = {.op=OS64_GRAPH_LOOP, .node=n->id, .a=init->loop,
                       .b=init->loop_start, .c=init->loop_end};
        return os64_media_graph_edit(g, &loop, now);
    }
    if (n->kind == OS64_GRAPH_OSCILLATOR) {
        Change wave = {.op=OS64_GRAPH_WAVE, .node=n->id, .target=init->shape,
                       .a=init->raw, .data=c->data, .count=c->count};
        return os64_media_graph_edit(g, &wave, now);
    }
    return OS64_GRAPH_OK;
}

Result os64_media_graph_edit(Graph *g, Change *c, double now)
{
    if (!g || !c || !isfinite(now) || now < 0 || !isfinite(c->a) ||
        !isfinite(c->b) || !isfinite(c->c)) return OS64_GRAPH_INVALID;
    if (c->op == OS64_GRAPH_SWEEP) {
        if (!c->sweep || c->sweep->count) return OS64_GRAPH_INVALID;
        sweep(g, c->sweep);
        return OS64_GRAPH_OK;
    }
    if (c->op == OS64_GRAPH_DRAINING) {
        c->result = g->tail;
        return OS64_GRAPH_OK;
    }
    unsigned index = find(g, c->node);
    if (c->op == OS64_GRAPH_CREATE) {
        if (index < g->size || c->node > INT32_MAX || c->target < 0 ||
            c->target > OS64_GRAPH_SPLITTER || c->target == OS64_GRAPH_DESTINATION) return OS64_GRAPH_INVALID;
        bool ports = c->target == OS64_GRAPH_MERGER || c->target == OS64_GRAPH_SPLITTER;
        if (ports && (c->a < 1 || c->a > CHANNELS)) return OS64_GRAPH_INVALID;
        if (g->size == NODES) return OS64_GRAPH_FULL;
        Node *made = create(g, c->node, c->target);
        if (!made) return OS64_GRAPH_NOMEM;
        if (ports) {
            made->ports = made->channels = c->a;
            made->mode = 2;
            made->discrete = c->target == OS64_GRAPH_SPLITTER;
            made->count = made->discrete ? made->ports : 1;
            made->params = 0;
        }
        if (c->init) {
            Result result = initialize(g, made, c, now);
            if (result) destroy(g, index);
            return result;
        }
        return OS64_GRAPH_OK;
    }
    if (index == g->size) return OS64_GRAPH_MISSING;
    Node *n = g->node[index];
    bool source = n->kind == OS64_GRAPH_BUFFER || n->kind == OS64_GRAPH_CONSTANT || n->kind == OS64_GRAPH_OSCILLATOR;
    switch (c->op) {
    case OS64_GRAPH_CHANNELS:
        if (c->a < 1 || c->a > CHANNELS || c->b < 0 || c->b > 2 ||
            (n->compressor && (c->a > 2 || c->b < 1)) ||
            (!index && (c->a != n->count || c->b != 2))) return OS64_GRAPH_INVALID;
        n->count = c->a;
        n->mode = c->b;
        n->discrete = c->c != 0;
        break;
    case OS64_GRAPH_CONNECT:
    case OS64_GRAPH_DISCONNECT:
        return route(g, index, c);
    case OS64_GRAPH_AUTOMATE:
    case OS64_GRAPH_RATE:
    case OS64_GRAPH_VALUE: {
        if (c->param < 1 || (unsigned)c->param > n->params) return OS64_GRAPH_INVALID;
        Param *p = &n->param[c->param - 1];
        if (c->op == OS64_GRAPH_AUTOMATE) return schedule(g, &p->timeline, c, now);
        if (c->op == OS64_GRAPH_VALUE) c->result = os64_media_param_value(&p->timeline, now);
        else p->control_rate = c->a || n->kind == OS64_GRAPH_BUFFER || n->compressor;
        break;
    }
    case OS64_GRAPH_LOOP:
        if (n->kind != OS64_GRAPH_BUFFER) return OS64_GRAPH_INVALID;
        n->loop = c->a != 0;
        n->loop_start = c->b;
        n->loop_end = c->c;
        break;
    case OS64_GRAPH_WAVE: {
        if (n->kind != OS64_GRAPH_OSCILLATOR || c->target < 0 || c->target > 4) return OS64_GRAPH_INVALID;
        bool custom = c->target == 4;
        if (custom && (!c->data || c->count < 4 || c->count % 2)) return OS64_GRAPH_INVALID;
        if (custom && !n->custom && g->custom_waves >= 8) return OS64_GRAPH_FULL;
        MediaWave *wave = custom ? NULL : g->builtin[c->target];
        if (!wave) {
            wave = media_wave_make(g->rate, c->target, custom ? c->data : NULL,
                                    c->count, !c->a, g->allocate);
            if (!wave) return OS64_GRAPH_NOMEM;
            if (!custom) g->builtin[c->target] = wave;
        }
        if (n->custom) { g->release(n->wave); --g->custom_waves; }
        if (custom) ++g->custom_waves;
        n->wave = wave;
        n->custom = custom;
        break;
    }
    case OS64_GRAPH_REDUCTION:
        if (!n->compressor) return OS64_GRAPH_INVALID;
        c->result = n->compressor->reduction;
        break;
    case OS64_GRAPH_ASSIGN:
    case OS64_GRAPH_START: {
        bool assign = c->op == OS64_GRAPH_ASSIGN;
        if (!source || n->started != assign || c->a < 0 || c->b < 0) return OS64_GRAPH_INVALID;
        if (assign && (n->kind != OS64_GRAPH_BUFFER || n->voice.length || !c->length))
            return OS64_GRAPH_INVALID;
        if (assign && n->voice.ended) break;
        if (n->kind == OS64_GRAPH_OSCILLATOR && !n->wave) return OS64_GRAPH_INVALID;
        double when = fmax(now, c->a);
        uint64_t start = assign ? n->voice.start_frame : frame(g, when);
        // An exact frame time such as 101 / 48000 can round down when
        // multiplied back. Avoid seeding a spurious phase at that boundary.
        if (!assign && n->kind != OS64_GRAPH_CONSTANT && start < INT64_MAX && when != start / g->rate)
            n->start_fraction = start - when * g->rate;
        uint64_t stop = assign ? n->voice.stop_frame : UINT64_MAX;
        if (n->kind == OS64_GRAPH_BUFFER && c->length) {
            double offset = fmin(c->length, c->b * c->rate);
            if (!os64_media_buffer_source_init(&n->voice, c->planes, c->channels, c->length,
                    c->rate, g->rate, start, offset)) return OS64_GRAPH_INVALID;
            n->voice.stop_frame = stop;
            n->region = (os64_media_buffer_region_t){offset, c->c * c->rate};
            n->channels = c->channels;
        } else {
            n->voice.start_frame = start;
            n->voice.stop_frame = UINT64_MAX;
        }
        n->started = true;
        break;
    }
    case OS64_GRAPH_STOP:
        if (!source || !n->started || c->a < 0) return OS64_GRAPH_INVALID;
        os64_media_buffer_source_stop(&n->voice, frame(g, c->a));
        break;
    case OS64_GRAPH_ENDED:
        c->result = n->voice.ended && now * g->rate >= n->voice.ended_frame;
        break;
    case OS64_GRAPH_RELEASE:
        if (!index) return OS64_GRAPH_INVALID;
        destroy(g, index);
        break;
    default: return OS64_GRAPH_INVALID;
    }
    return OS64_GRAPH_OK;
}

static bool reaches(const Graph *g, unsigned from, unsigned to)
{
    return (g->reach[from][to / 64] >> (to % 64)) & 1;
}

// Compute reachability on topology changes. A path to oneself marks a
// no-delay cycle. Removing just those vertices leaves a DAG, including
// downstream mixers with independent, still audible inputs.
static void order(Graph *g)
{
    unsigned size = g->size, words = (size + 63) / 64;
    unsigned positions[NODES] = {0};
    for (unsigned i = 0; i < size; ++i)
        for (unsigned w = 0; w < words; ++w) g->reach[i][w] = 0;
    for (unsigned i = 0; i < g->edges; ++i) {
        Edge e = g->edge[i];
        g->reach[e.from][e.to / 64] |= (uint64_t)1 << (e.to % 64);
        ++positions[e.to];
    }
    for (unsigned k = 0; k < size; ++k)
        for (unsigned i = 0; i < size; ++i)
            if (reaches(g, i, k))
                for (unsigned w = 0; w < words; ++w) g->reach[i][w] |= g->reach[k][w];
    g->begin[0] = 0;
    for (unsigned i = 0; i < size; ++i) {
        g->begin[i + 1] = g->begin[i] + positions[i];
        positions[i] = g->begin[i];
        g->node[i]->muted = reaches(g, i, i);
        g->node[i]->audible = reaches(g, i, 0);
        g->node[i]->feeds_compressor = false;
        for (unsigned k = 1; k < size; ++k)
            if (g->node[k]->compressor && reaches(g, i, k)) {
                g->node[i]->feeds_compressor = true;
                break;
            }
        unsigned j = 0;
        while (j < i && !reaches(g, i, g->order[j])) ++j;
        for (unsigned k = i; k > j; --k) g->order[k] = g->order[k - 1];
        g->order[j] = i;
    }
    for (unsigned i = 0; i < g->edges; ++i) g->incoming[positions[g->edge[i].to]++] = i;
    g->dirty = false;
}

uint64_t os64_media_graph_due(Graph *g, uint64_t through, bool *audible)
{
    if (g->dirty) order(g);
    uint64_t next = UINT64_MAX;
    *audible = false;
    for (unsigned i = 1; i < g->size; ++i) {
        Node *n = g->node[i];
        os64_media_buffer_source_t *v = &n->voice;
        if (n->tail) {
            next = 0;
            if (n->audible) *audible = true;
        }
        if (!n->started || v->ended) continue;
        uint64_t due = v->start_frame < v->stop_frame ? v->start_frame : v->stop_frame;
        if (due < next) next = due;
        if (v->start_frame <= through && v->start_frame < v->stop_frame &&
            n->audible && (n->kind != OS64_GRAPH_BUFFER || (v->length && n->region.duration != 0)))
            *audible = true;
    }
    return next;
}

// A lookahead transition can split a quantum. Track the per-frame
// maximum through automatic channel mixing until a fixed layout absorbs it.
static void input_layout(Graph *g, unsigned index, unsigned frames)
{
    Node *n = g->node[index];
    n->varying = false;
    if (n->mode == 2) {
        n->channels = n->count;
        return;
    }
    unsigned fixed = 1;
    for (unsigned j = g->begin[index]; j < g->begin[index + 1]; ++j) {
        Edge e = g->edge[g->incoming[j]];
        Node *in = g->node[e.from];
        if (e.param || in->muted || in->kind == OS64_GRAPH_SPLITTER) continue;
        if (in->varying) {
            for (unsigned i = 0; i < frames; ++i)
                if (!n->varying || in->width[i] > n->width[i]) n->width[i] = in->width[i];
            n->varying = true;
        } else if (in->channels > fixed) fixed = in->channels;
    }
    // The varying inputs alternate between mono and stereo. A wider fixed
    // input wins throughout, as does a clamp to one channel.
    if (fixed >= 2 || (n->mode == 1 && n->count == 1)) n->varying = false;
    n->channels = n->varying ? 2 : fixed;
    if (n->mode == 1 && n->channels > n->count) n->channels = n->count;
}

static void add(Graph *g, unsigned index, unsigned param, float **out, unsigned channels, unsigned frames)
{
    Node *n = g->node[index];
    for (unsigned j = g->begin[index]; j < g->begin[index + 1]; ++j) {
        Edge e = g->edge[g->incoming[j]];
        Node *in = g->node[e.from];
        if (e.param != param || in->muted) continue;
        unsigned width = in->kind == OS64_GRAPH_SPLITTER ? 1 : in->channels;
        unsigned count = n->kind == OS64_GRAPH_MERGER ? 1 : channels;
        bool variable_out = !param && n->varying;
        for (unsigned start = 0; start < frames; ) {
            unsigned from = in->varying ? in->width[start] : width;
            unsigned to = variable_out ? n->width[start] : count;
            unsigned end = frames;
            if (in->varying || variable_out) {
                end = start + 1;
                while (end < frames && (!in->varying || in->width[end] == from) &&
                       (!variable_out || n->width[end] == to)) ++end;
            }
            const float *planes[CHANNELS];
            float *dest[CHANNELS];
            for (unsigned c = 0; c < from; ++c) planes[c] = in->samples[c + e.output] + start;
            for (unsigned c = 0; c < to; ++c) dest[c] = out[c + e.input] + start;
            os64_media_channels_add(planes, from, dest, to, end - start,
                !param && n->discrete ? OS64_MEDIA_CHANNELS_DISCRETE : OS64_MEDIA_CHANNELS_SPEAKERS);
            start = end;
        }
    }
}

static unsigned parameter(Graph *g, unsigned index, unsigned slot, uint64_t first, unsigned length, float *out)
{
    Param *p = &g->node[index]->param[slot - 1];
    unsigned frames = p->control_rate ? 1 : length;
    os64_media_param_render(&p->timeline, first, frames, g->rate, out);
    add(g, index, slot, &out, 1, frames);
    Node *n = g->node[index];
    const float low[] = {-100, 0, 1, 0, 0}, high[] = {0, 40, 20, 1, 1};
    for (unsigned i = 0; i < frames; ++i) {
        if (!isfinite(out[i])) out[i] = p->timeline.initial;
        if (n->compressor)
            out[i] = fmax(low[slot - 1], fmin(high[slot - 1], out[i]));
        if (n->kind == OS64_GRAPH_OSCILLATOR) {
            float limit = slot == 1 ? g->rate / 2 : 153600;
            out[i] = fmax(-limit, fmin(limit, out[i]));
        }
    }
    return frames;
}

// Keep the duration cursor independent of wrapping. A delayed live block
// can skip an arbitrary number of loop periods without iterating over them.
static double wrap(double x, double lo, double hi)
{
    double offset = fmod(x - lo, hi - lo);
    if (offset < 0) offset += hi - lo;
    double result = lo + offset;
    return result < hi ? result : lo;
}

static void loop_block(Node *n, double hz, uint64_t first, unsigned frames, double step, float **out)
{
    os64_media_buffer_source_t *v = &n->voice;
    double lo = fmax(0, n->loop_start * hz), hi = fmin(v->length, n->loop_end * hz);
    if (!(lo >= 0 && hi > lo)) { lo = 0; hi = v->length; }
    uint64_t from = first > v->next_frame ? first : v->next_frame;
    uint64_t until = first + frames;
    if (v->stop_frame < until) until = v->stop_frame;
    double x = v->position + v->step * (v->next_frame - v->segment_frame);
    double skipped = step * (from - v->next_frame);
    double remaining = n->region.duration;
    bool bounded = remaining >= 0;
    // A non-looping segment keeps its duration anchor at the original
    // offset. Charge its playhead movement (including fractional onset)
    // before wrapping. Each loop block rebases the anchor below.
    if (bounded) {
        remaining -= fabs(x - n->region.offset);
        if (from > v->next_frame && remaining <= fabs(skipped)) {
            // The duration expired inside a constant-rate seek. Report
            // the first excluded frame even if the worker woke much later.
            uint64_t end = v->next_frame;
            if (remaining > 0) end += (uint64_t)ceil(remaining / fabs(step));
            v->ended = true;
            v->ended_frame = end < v->stop_frame ? end : v->stop_frame;
            return;
        }
        remaining -= fabs(skipped);
    }
    if (v->next_frame == v->start_frame) {
        // Clamp the requested offset in the initial playback direction.
        // Preserve fractional onset and late frames as elapsed playback.
        double offset = n->region.offset;
        double initial = step >= 0 ? fmin(offset, hi) : fmax(offset, lo);
        x = initial + (x - offset);
    }
    // Preserve the initial approach from either side. Once inside,
    // edits can put the playhead outside either end, even at zero rate.
    if (n->loop_entry == LOOP_UNSET && from < until)
        n->loop_entry = step < 0 ? LOOP_ABOVE : LOOP_BELOW;
    x += skipped;
    uint64_t at = from;
    for (; at < until && (!bounded || remaining > 0); ++at) {
        if ((n->loop_entry == LOOP_BELOW && x >= lo) || (n->loop_entry == LOOP_ABOVE && x < hi))
            n->loop_entry = LOOP_ENTERED;
        if (n->loop_entry == LOOP_ENTERED && (x >= hi || x < lo)) x = wrap(x, lo, hi);
        if (x >= 0 && x < v->length) {
            uint32_t i = (uint32_t)x;
            double fraction = x - i;
            // Interpolate across the seam into the loop, including at
            // the physical end of the buffer.
            uint32_t j = i + 1;
            if (j >= hi && x < hi) j = (uint32_t)wrap(j, lo, hi);
            for (unsigned c = 0; c < v->channels; ++c) {
                double a = v->planes[c][i], b = j < v->length ? v->planes[c][j] : 0;
                out[c][at - first] = a + fraction * (b - a);
            }
        }
        x += step;
        if (bounded) remaining -= fabs(step);
    }
    if ((bounded && remaining <= 0 && from <= first + frames) || v->stop_frame <= first + frames) {
        v->ended = true;
        v->ended_frame = at < v->stop_frame ? at : v->stop_frame;
    }
    if (at > v->next_frame) {
        // The next sample uses the bounds in effect at its own frame.
        v->position = n->region.offset = x;
        v->next_frame = v->segment_frame = at;
        v->step = step;
        if (bounded) n->region.duration = remaining;
    }
}

static float oscillator_hz(double rate, float frequency, float detune)
{
    double hz = frequency * pow(2, detune / 1200.0);
    return fmin(rate / 2, fmax(-rate / 2, hz));
}

static void source(Graph *g, unsigned index, uint64_t first, unsigned frames, float **out)
{
    Node *n = g->node[index];
    os64_media_buffer_source_t *v = &n->voice;
    if (!n->started || v->ended) return;
    if (n->kind == OS64_GRAPH_BUFFER && v->length) {
        float rate, detune;
        parameter(g, index, 1, first, frames, &rate);
        parameter(g, index, 2, first, frames, &detune);
        if (detune > 153600) detune = 153600;
        if (detune < -153600) detune = -153600;
        double step = rate * v->rate_ratio * pow(2, detune / 1200.0);
        // The first emitted sample falls after a fractional onset. Advance
        // the playhead by the elapsed fraction at the onset quantum's rate.
        if (n->start_fraction && v->start_frame < first + frames) {
            v->position += n->start_fraction * step;
            n->start_fraction = 0;
        }
        if (n->loop) {
            loop_block(n, v->rate_ratio * g->rate, first, frames, step, out);
            return;
        }
        // Switching looping off at a seam can leave the unwrapped
        // cursor beyond the physical buffer. Such a position cannot
        // serve as a bounded region's offset.
        if (n->region.offset < 0 || n->region.offset > v->length) {
            v->ended = true;
            v->ended_frame = v->next_frame < v->stop_frame ? v->next_frame : v->stop_frame;
            return;
        }
        const os64_media_buffer_region_t *r = n->region.duration >= 0 ? &n->region : NULL;
        while (!v->ended && v->next_frame != v->start_frame && v->next_frame < first) {
            uint64_t gap = first - v->next_frame;
            os64_media_buffer_source_render_region(v, v->next_frame, gap > UINT32_MAX ? UINT32_MAX : (uint32_t)gap,
                                                    rate, detune, r, NULL);
        }
        os64_media_buffer_source_render_region(v, first, frames, rate, detune, r, out);
        return;
    }
    uint64_t end = v->stop_frame;
    // A buffer assigned after start() can play if it arrives before
    // processing. An empty source ends on the first render even for a
    // future start, as tested by audiobuffersource-start-null-buffer.html.
    if (n->kind == OS64_GRAPH_BUFFER) end = first;
    if (end <= first + frames) { v->ended = true; v->ended_frame = end; }
    if (end <= first || v->start_frame >= first + frames) return;
    float values[QUANTUM];
    unsigned count = parameter(g, index, 1, first, frames, values);
    if (n->kind == OS64_GRAPH_OSCILLATOR) {
        // The skipped interval has constant pitch. Its value can differ
        // from the one at the start of this block.
        uint64_t from = g->rendered_until > v->start_frame ? g->rendered_until : v->start_frame;
        if (from < first) {
            float hz, cents;
            parameter(g, index, 1, from, 1, &hz);
            parameter(g, index, 2, from, 1, &cents);
            media_wave_advance(n->wave, &n->phase, oscillator_hz(g->rate, hz, cents),
                               first - from, n->start_fraction);
            n->start_fraction = 0;
        }
        float detune[QUANTUM];
        unsigned cents = parameter(g, index, 2, first, frames, detune);
        for (unsigned i = 0; i < frames; ++i) {
            if (first + i < v->start_frame || first + i >= end) continue;
            float frequency = oscillator_hz(g->rate, values[count == 1 ? 0 : i], detune[cents == 1 ? 0 : i]);
            if (n->start_fraction) {
                media_wave_advance(n->wave, &n->phase, frequency, 0, n->start_fraction);
                n->start_fraction = 0;
            }
            out[0][i] = media_wave_sample(n->wave, &n->phase, frequency);
        }
        return;
    }
    for (unsigned i = 0; i < frames; ++i)
        if (first + i >= v->start_frame && first + i < end)
            out[0][i] = values[count == 1 ? 0 : i];
}

static void render_block(Graph *g, uint64_t first, unsigned frames, float *const *planes)
{
    g->tail = false;
    for (unsigned k = 0; k < g->size; ++k) {
        unsigned index = g->order[k];
        if (!index && !planes) continue;
        Node *n = g->node[index];
        if (n->kind == OS64_GRAPH_GAIN || n->compressor || !index) input_layout(g, index, frames);
        if (n->kind == OS64_GRAPH_BUFFER && n->voice.length) n->channels = n->voice.channels;
        float *out[CHANNELS];
        unsigned storage = n->compressor ? 2 : n->channels;
        for (unsigned c = 0; c < storage; ++c) {
            out[c] = index ? n->samples[c] : planes[c];
            for (unsigned i = 0; i < frames; ++i) out[c][i] = 0;
        }
        if (!index || n->kind == OS64_GRAPH_MERGER || n->kind == OS64_GRAPH_SPLITTER) {
            if (!n->muted) add(g, index, 0, out, n->channels, frames);
        }
        else if (n->compressor) {
            if (n->muted && !n->tail) continue;
            if (!n->muted) add(g, index, 0, out, n->channels, frames);
            float values[5];
            for (unsigned j = 0; j < 5; ++j) parameter(g, index, j + 1, first, frames, &values[j]);
            if (first > g->rendered_until && n->compressor->initialized)
                media_compressor_idle(n->compressor, g->rate, g->rendered_until, first,
                                      &n->param[3].timeline, &n->param[4].timeline);
            if (!n->varying)
                for (unsigned i = 0; i < frames; ++i) n->width[i] = n->channels;
            media_compress(n->compressor, g->rate, values, out, n->width, frames);
            n->varying = false;
            n->channels = n->width[0];
            for (unsigned i = 1; i < frames; ++i)
                if (n->width[i] != n->width[0]) {
                    n->varying = true;
                    n->channels = 2;
                    break;
                }
            n->tail = n->compressor->pending;
            if (n->tail) g->tail = true;
        } else if (n->kind == OS64_GRAPH_GAIN) {
            if (n->muted) continue;
            add(g, index, 0, out, n->channels, frames);
            float gain[QUANTUM];
            unsigned count = parameter(g, index, 1, first, frames, gain);
            os64_media_channels_gain(out, n->channels, frames, gain, count);
        } else {
            source(g, index, first, frames, out);
            // source() needs storage for the buffer's planes even when a
            // silent block contributes one channel to a downstream mix.
            if (n->kind == OS64_GRAPH_BUFFER) {
                os64_media_buffer_source_t *v = &n->voice;
                bool playing = v->length && v->start_frame < first + frames &&
                               (!v->ended || v->ended_frame > first);
                n->channels = playing ? v->channels : 1;
            }
        }
    }
    g->rendered_until = first + frames;
}

// Skip a span only when the sources can advance directly and the
// compressors would receive silence. Otherwise render in graph order so
// parameter inputs, delay lines and source cursors share the same clock.
static uint64_t catch_up_from(Graph *g, uint64_t first)
{
    uint64_t cursor = g->rendered_until, work = first;
    for (unsigned i = 1; i < g->size && work > cursor; ++i) {
        Node *n = g->node[i];
        // Feed pending lookahead through downstream nodes. A fresh
        // compressor also needs its initial detector state before idle.
        if (n->tail || (n->compressor && !n->muted && !n->compressor->initialized)) return cursor;
        if (!n->started || n->voice.ended) continue;
        uint64_t start = n->voice.start_frame > cursor ? n->voice.start_frame : cursor;
        if (start >= work || start >= n->voice.stop_frame) continue;
        uint64_t boundary = start - (start - cursor) % QUANTUM;
        if (n->kind == OS64_GRAPH_CONSTANT && !n->feeds_compressor) continue;
        if (n->feeds_compressor || g->begin[i] != g->begin[i + 1]) {
            work = boundary;
            continue;
        }
        // Sample k-rate controls at the boundary even for a mid-block
        // onset. A direct buffer seek uses the rate at the landing frame.
        // Include the last frame before a change so a step right at
        // resume cannot affect the preceding quantum.
        double t = boundary / g->rate;
        double until = fmin(media_param_constant_until(&n->param[0].timeline, t),
                            media_param_constant_until(&n->param[1].timeline, t));
        if (until > work / g->rate) continue;
        uint64_t change = (uint64_t)(until * g->rate);
        uint64_t prior = change > start ? change - 1 : start;
        work = prior - (prior - cursor) % QUANTUM;
    }
    return work;
}

bool os64_media_graph_render_step(Graph *g, uint64_t first, float *const *planes)
{
    if (g->dirty) order(g);
    if (first > g->rendered_until) {
        uint64_t from = catch_up_from(g, first);
        if (from < first) {
            uint64_t gap = first - from;
            render_block(g, from, gap > QUANTUM ? QUANTUM : (unsigned)gap, NULL);
            if (gap > QUANTUM) return false;
        }
    }
    render_block(g, first, QUANTUM, planes);
    return true;
}

void os64_media_graph_render(Graph *g, uint64_t first, float *const *planes)
{
    while (!os64_media_graph_render_step(g, first, planes)) {}
}
