#ifndef YONDER_SLOW_OBSERVER_H
#define YONDER_SLOW_OBSERVER_H

#include <stdbool.h>
#include <stdint.h>

enum { YONDER_SLOW_THRESHOLD_US = 100000 };

// The CPU interval has its own endpoints. The first snapshot is after
// threshold crossing and the second after freezing the task's elapsed time.
// The offsets are open midpoints relative to task start. Widths and total
// read time describe the measurement cost. System time includes the causes.
typedef struct {
    bool valid, have_syscall, have_fault;
    uint64_t from_us, to_us, first_open_us, last_open_us, read_us;
    uint64_t runtime_us, user_us, system_us, syscall_us, fault_us;
} yonder_slow_cpu_t;

// The marker byte follows libjs's unknown, engine, collector and native
// codes. A Window join uses the next value.
enum { YONDER_SLOW_JOIN = 4, YONDER_SLOW_CATEGORIES = 5 };

typedef struct {
    bool available;
    uint32_t count;
    uint64_t first_us, last_us, largest_gap_us;   // offsets from start and widest interval
    uint64_t category_us[YONDER_SLOW_CATEGORIES], unsampled_us;
    yonder_slow_cpu_t cpu;
} yonder_slow_samples_t;

typedef struct yonder_slow_observer yonder_slow_observer_t;

// Start while the Window is single-threaded and a diagnostics directory
// is enabled. The marker is process-lifetime storage, read and written
// atomically. NULL on startup failure is safe for begin, end and stop.
yonder_slow_observer_t *yonder_slow_observer_start(uint8_t *marker);
void yonder_slow_observer_stop(yonder_slow_observer_t *o);

// Window thread. Begin and end bracket one outer dispatch on the
// os64_micros clock. A NULL result discards the selection.
void yonder_slow_observer_begin(yonder_slow_observer_t *o, uint64_t start_us);
void yonder_slow_observer_end(yonder_slow_observer_t *o, uint64_t end_us, yonder_slow_samples_t *out);

#endif
