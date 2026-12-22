#ifndef OS64_MEDIA_GRAPH_H
#define OS64_MEDIA_GRAPH_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#pragma GCC visibility push(default)

#define OS64_GRAPH_FRAMES 128
#define OS64_GRAPH_NODES 512
#define OS64_GRAPH_EDGES 2048
typedef struct os64_media_graph os64_media_graph_t;

typedef enum {
    OS64_GRAPH_BUFFER, OS64_GRAPH_GAIN, OS64_GRAPH_CONSTANT,
    OS64_GRAPH_OSCILLATOR, OS64_GRAPH_COMPRESSOR, OS64_GRAPH_DESTINATION,
    OS64_GRAPH_MERGER, OS64_GRAPH_SPLITTER
} os64_media_graph_kind_t;

typedef enum {
    OS64_GRAPH_CREATE, OS64_GRAPH_CHANNELS, OS64_GRAPH_CONNECT, OS64_GRAPH_DISCONNECT,
    OS64_GRAPH_AUTOMATE, OS64_GRAPH_RATE, OS64_GRAPH_VALUE, OS64_GRAPH_START,
    OS64_GRAPH_STOP, OS64_GRAPH_ENDED, OS64_GRAPH_RELEASE, OS64_GRAPH_LOOP,
    OS64_GRAPH_WAVE, OS64_GRAPH_REDUCTION, OS64_GRAPH_ASSIGN,
    OS64_GRAPH_SWEEP, OS64_GRAPH_DRAINING
} os64_media_graph_op_t;

// Optional initial state committed in the same edit as node creation.
// The bit mask selects parameter values supplied by the constructor.
typedef struct {
    // Nonzero slots are unique within a binding and stable through compaction.
    // Direct clients using slot zero retain their nodes until explicit release.
    unsigned slot, channels, mode, shape, specified;
    bool discrete, loop, raw;
    double loop_start, loop_end, values[5];
} os64_media_graph_init_t;

// Window-owned sweep workspace. The provider disposes detached storage
// after dropping its render lock. The retired slot IDs survive disposal.
typedef struct {
    bool hold[OS64_GRAPH_NODES], retired[OS64_GRAPH_NODES];
    void *detached[OS64_GRAPH_NODES];
    unsigned count;
    uint16_t first[OS64_GRAPH_NODES], next[OS64_GRAPH_EDGES];
    uint16_t queue[OS64_GRAPH_NODES], remap[OS64_GRAPH_NODES];
} os64_media_graph_sweep_t;

void os64_media_graph_dispose(os64_media_graph_t *, os64_media_graph_sweep_t *);

// Node 0 is the destination. Parameter slots are one-based, with zero
// denoting an audio input. On disconnect, -1 selects all destinations.
// Curve and wave data are copied. Start and late assignment borrow planes until the source ends or is released.
typedef struct os64_media_graph_change {
    os64_media_graph_op_t op;
    uint32_t node;
    int32_t target, param;
    double a, b, c;
    const float *data;
    uint32_t count;
    const float *const *planes;
    uint32_t channels, length;
    float rate;
    double result;
    const os64_media_graph_init_t *init;
    os64_media_graph_sweep_t *sweep;
} os64_media_graph_change_t;

typedef enum {
    OS64_GRAPH_OK, OS64_GRAPH_INVALID, OS64_GRAPH_MISSING, OS64_GRAPH_OVERLAP, OS64_GRAPH_FULL, OS64_GRAPH_NOMEM
} os64_media_graph_result_t;

// The caller serializes edits, reads and rendering. Allocation and release
// occur on the control thread. A completed render writes one planar quantum.
os64_media_graph_t *os64_media_graph_new(double rate, uint32_t channels,
        void *(*allocate)(size_t, size_t), void (*release)(void *));
void os64_media_graph_free(os64_media_graph_t *);
os64_media_graph_result_t os64_media_graph_edit(os64_media_graph_t *,
        os64_media_graph_change_t *, double now);
// The live worker yields between catch-up blocks. False means the graph
// advanced through missed input and left the output planes untouched.
bool os64_media_graph_render_step(os64_media_graph_t *, uint64_t first, float *const *planes);
void os64_media_graph_render(os64_media_graph_t *, uint64_t first, float *const *planes);
// Earliest due source time, or UINT64_MAX. audible includes a connected
// source in the requested lead interval, independent of device admission.
uint64_t os64_media_graph_due(os64_media_graph_t *, uint64_t through, bool *audible);

#pragma GCC visibility pop
#endif
