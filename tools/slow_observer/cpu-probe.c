// Main-thread CPU accounting with a continuously busy sibling.
// Use the production observer, including its sole-thread startup check.
#include "slow_observer.c"

static uint8_t mark;
static uint64_t beats;
static bool done;

static uint64_t batch(uint64_t n)
{
    for (unsigned i = 0; i < 4096; ++i)
        n = n * 1664525 + 1013904223;
    return n;
}

static int64_t sibling(void *arg)
{
    (void)arg;
    uint64_t total = 0;
    while (!__atomic_load_n(&done, __ATOMIC_ACQUIRE)) {
        total = batch(total);
        __atomic_store_n(&beats, total, __ATOMIC_RELEASE);
    }
    return 0;
}

// Even a clock that stops or advances very slowly must end the probe.
// Bound consecutive stalled batches as well as total arithmetic work.
static bool busy(int64_t start, uint64_t *checksum)
{
    int64_t previous = start;
    unsigned stalled = 0;
    for (unsigned i = 0; i < 524288; ++i) {
        *checksum = batch(*checksum);
        int64_t now = os64_micros();
        if (now < previous) return false;
        if (now - start >= 450000) return true;
        stalled = now == previous ? stalled + 1 : 0;
        if (stalled >= 4096) return false;
        previous = now;
    }
    return false;
}

// A clock or workload failure aborts the run. A missing or inconclusive
// CPU split disqualifies that interval and leaves the next trial usable.
static int measure(yonder_slow_observer_t *o, bool park)
{
    yonder_slow_samples_t m;
    uint64_t pre = __atomic_load_n(&beats, __ATOMIC_ACQUIRE);
    int64_t start = os64_micros();
    if (start < 0) return -1;
    yonder_slow_observer_begin(o, start);
    uint64_t checks = 0;
    bool ran = park ? os64_sleep(450) >= 0 : busy(start, &checks);
    int64_t end = os64_micros();
    if (!ran || end < start) {
        yonder_slow_observer_end(o, 0, NULL);
        return -1;
    }
    yonder_slow_observer_end(o, end, &m);
    int64_t after = os64_micros();
    if (after < end) return -1;
    bool progressed = pre != __atomic_load_n(&beats, __ATOMIC_ACQUIRE);
    yonder_slow_cpu_t c = m.cpu;
    uint64_t wall = c.to_us - c.from_us;
    os64_printf("tid=%lu %s elapsed=%ld samples=%u maxgap=%lu endcost=%ld valid=%u reads=%lu"
                " wall=%lu charged=%lu off=%lu sibling=%u checksum=%lu\n",
                o->tid, park ? "sleep" : "busy", end - start, m.count, m.largest_gap_us, after - end,
                (unsigned)c.valid, c.read_us, wall, c.runtime_us, c.runtime_us <= wall ? wall - c.runtime_us : 0,
                (unsigned)progressed, checks);
    if (!m.available || m.count < 2 || !progressed || end - start < 425000) return 0;
    if (!o->tid) return !c.valid;
    return c.valid && wall > 200000 && (park ? c.runtime_us < wall / 10 : c.runtime_us > wall / 2);
}

int main(void)
{
    const char *failure = NULL;
    int32_t handle = -1;
    unsigned nbusy = 0, npark = 0;
    bool control = false;
    os64_printf("slowcpu 450 ms intervals, times in us. tid=0 disables CPU reads. Use CPU fields when valid=1.\n");
    yonder_slow_observer_t *o = yonder_slow_observer_start(&mark);
    if (!o || !o->tid) {
        failure = o ? "main thread identity unavailable" : "observer startup";
        goto cleanup;
    }
    handle = (int32_t)os64_thread_named(sibling, NULL, "busy-sibling");
    if (handle < 0) {
        failure = "sibling startup";
        goto cleanup;
    }
    os64_sleep(80);
    for (unsigned i = 0; i < 3; ++i) {
        int b = measure(o, false);
        int p = b < 0 ? -1 : measure(o, true);
        if (b < 0 || p < 0) {
            failure = "clock stalled, work limit reached or sleep interrupted";
            goto cleanup;
        }
        nbusy += b;
        npark += p;
    }
    yonder_slow_observer_stop(o);
    // Starting with the sibling present must disable both status reads.
    o = yonder_slow_observer_start(&mark);
    if (!o || o->tid) {
        failure = o ? "accepted ambiguous main thread identity" : "control observer startup";
        goto cleanup;
    }
    int b = measure(o, false);
    int p = b < 0 ? -1 : measure(o, true);
    if (b < 0 || p < 0) failure = "control workload or clock failure";
    control = b == 1 && p == 1;

cleanup:
    yonder_slow_observer_stop(o);
    if (handle >= 0) {
        __atomic_store_n(&done, true, __ATOMIC_RELEASE);
        int64_t joined;
        do joined = os64_thread_join(handle, NULL);
        while (joined == OS64_INTERRUPTED);
        if (joined < 0 && !failure) failure = "sibling join";
        os64_close(handle);
    }
    bool ok = !failure && nbusy >= 2 && npark >= 2 && control;
    os64_printf("%s busy=%u/3 sleep=%u/3 control=%u%s%s\n", ok ? "PASS" : "FAIL",
                nbusy, npark, (unsigned)control, failure ? " " : "", failure ? failure : "");
    return !ok;
}
