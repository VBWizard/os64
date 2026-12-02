// test_media_player_fed_host.c — libmedia's PLAYER over a fed media, on the
// host (tools/test_media_player_fed_host.sh builds it over the pinned
// FFmpeg with the player, the output and the cores as os64 builds them).
//
// What it holds: a player that is playing keeps its clock moving. Each case
// plays the fed fixture (tools/pages/sync-fed-720p and -a48, ten seconds)
// to its end while a caller asks for a picture at every 60 Hz blank, as
// yonder does, and samples the clock against the wall: no stretch of wall
// may pass with the clock standing still (THE STALL, longer than a few
// display frames), the end must come the media's length after the start,
// no buffering may be entered, and every picture made is counted shown,
// dropped or skipped.
//
// The cases are the ones a page makes: muted (a mute takes a picture
// media's voice away, its clock monotonic); with the sound refused (no
// device: the voice plays on and the clock goes monotonic too); muted
// with the rest of the media fed while it plays, in thirds, as mse-basic
// feeds it; muted on a plane asked for once it plays, as yonder asks; and
// the REJOINS (os64/media_clock.h), on the test's device, a sink that starts
// late: unmuted while playing; the device another program's, then free; and
// unmuted, muted and unmuted again inside the sink's start-up; and unmuted
// while another voice of the program's is sounding. A rejoin must join the
// ear without holding or stepping the clock, and what sound it let go is
// counted and at most a second each time (beside another voice, twice the
// ring and the delay); beside another voice it must leave that voice's sound
// in the device, unflushed and unbroken.

#include <math.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "os64/audio.h"
#include "os64/syscall_numbers.h"   // OS64_ERR_TIMEOUT
#include "os64/media.h"
#include "os64/media_clock.h"
#include "os64/media_fed.h"
#include "os64/media_output.h"
#include "os64/media_player.h"

// ---------------------------------------------------------------- libos64 on the host

int64_t os64_micros(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (int64_t)t.tv_sec * 1000000 + t.tv_nsec / 1000;
}

int64_t os64_sleep(uint64_t ms)
{
    usleep((useconds_t)(ms * 1000));
    return 0;
}

// THE DEVICE, a model of /dev/audio, /dev/audiopos and /dev/audioctl. Off,
// it refuses to open, as a machine with no sound does. On, it opens from
// `available_at`, and once written after an open it pulls nothing for
// `start_us` (a sink that starts late, as headphones do) and then pulls at
// the rate from a ring of RING frames; `heard` trails what it took by
// `delay_us`, and while it has been written and not yet started it says it
// is playing, as such a sink does. A flush empties the ring and starts the
// counts again (and is counted); a sink already pulling goes on pulling.
#define DEV_AUDIO 9001
#define DEV_POS 9002
#define DEV_CTL 9003
#define RING 16384u
static struct {
    pthread_mutex_t m;
    bool on, open, paused;
    int64_t available_at, start_us, first_write, last;
    uint32_t delay_us, generation, flushes;
    uint64_t accepted, taken, carry;     // carry: the pull's fraction, in rate * microseconds
} s_dev = {.m = PTHREAD_MUTEX_INITIALIZER};

int64_t os64_micros(void);

// Under the lock: the sink's pull up to `now`.
static void dev_pull_locked(int64_t now)
{
    if (s_dev.first_write == 0 || s_dev.paused || now < s_dev.first_write + s_dev.start_us) {
        s_dev.last = now;
        return;
    }
    int64_t from = s_dev.last > s_dev.first_write + s_dev.start_us ? s_dev.last : s_dev.first_write + s_dev.start_us;
    if (now > from) {
        uint64_t units = (uint64_t)(now - from) * OS64_AUDIO_RATE + s_dev.carry;
        uint64_t frames = units / 1000000u;
        s_dev.carry = units % 1000000u;
        s_dev.taken += frames;
        if (s_dev.taken > s_dev.accepted) {
            s_dev.taken = s_dev.accepted;
            s_dev.carry = 0;
        }
    }
    s_dev.last = now;
}

int64_t os64_open(const char *path, const char *mode)
{
    (void)mode;
    pthread_mutex_lock(&s_dev.m);
    int64_t h = -1;
    if (s_dev.on && os64_micros() >= s_dev.available_at) {
        if (strcmp(path, "/dev/audio") == 0 && !s_dev.open) {
            s_dev.open = true;
            s_dev.generation++;
            s_dev.accepted = s_dev.taken = s_dev.carry = 0;
            s_dev.first_write = 0;
            h = DEV_AUDIO;
        } else if (strcmp(path, "/dev/audiopos") == 0) {
            h = DEV_POS;
        } else if (strcmp(path, "/dev/audioctl") == 0) {
            h = DEV_CTL;
        }
    }
    pthread_mutex_unlock(&s_dev.m);
    return h;
}

int64_t os64_write_for(int32_t h, const void *b, size_t n, uint64_t ms)
{
    (void)b;
    if (h != DEV_AUDIO)
        return -1;
    int64_t until = os64_micros() + (int64_t)ms * 1000;
    for (;;) {
        pthread_mutex_lock(&s_dev.m);
        int64_t now = os64_micros();
        dev_pull_locked(now);
        uint64_t room = RING - (s_dev.accepted - s_dev.taken);
        uint64_t frames = n / OS64_AUDIO_FRAME_BYTES;
        if (frames > room) frames = room;
        if (frames > 0) {
            if (s_dev.first_write == 0) s_dev.first_write = s_dev.last = now;
            s_dev.accepted += frames;
            pthread_mutex_unlock(&s_dev.m);
            return (int64_t)(frames * OS64_AUDIO_FRAME_BYTES);
        }
        pthread_mutex_unlock(&s_dev.m);
        if (now >= until)
            return OS64_ERR_TIMEOUT;
        usleep(2000);
    }
}

int64_t os64_write(int32_t h, const void *b, size_t n)
{
    if (h == DEV_CTL) {
        pthread_mutex_lock(&s_dev.m);
        dev_pull_locked(os64_micros());
        if (n >= 5 && memcmp(b, "pause", 5) == 0) s_dev.paused = true;
        if (n >= 6 && memcmp(b, "resume", 6) == 0) s_dev.paused = false;
        if (n >= 5 && memcmp(b, "flush", 5) == 0) {
            s_dev.flushes++;
            s_dev.generation++;
            s_dev.accepted = s_dev.taken = s_dev.carry = 0;
        }
        pthread_mutex_unlock(&s_dev.m);
        return (int64_t)n;
    }
    return os64_write_for(h, b, n, 0);
}

int64_t os64_read(int32_t h, void *out, uint64_t cap)
{
    if (h != DEV_POS)
        return read(h, out, cap);
    if (cap < sizeof(os64_audio_position_t))
        return -1;
    pthread_mutex_lock(&s_dev.m);
    int64_t now = os64_micros();
    dev_pull_locked(now);
    uint64_t delay = (uint64_t)s_dev.delay_us * OS64_AUDIO_RATE / 1000000u;
    uint32_t state = s_dev.first_write == 0 ? OS64_AUDIO_WAITING
                   : s_dev.paused ? OS64_AUDIO_PAUSED
                   : s_dev.taken >= s_dev.accepted && now >= s_dev.first_write + s_dev.start_us ? OS64_AUDIO_STARVED
                   : OS64_AUDIO_PLAYING;
    os64_audio_position_t pos = {.size = sizeof(pos), .generation = s_dev.generation, .state = state,
                                 .rate = OS64_AUDIO_RATE, .accepted = s_dev.accepted, .taken = s_dev.taken,
                                 .heard = s_dev.taken > delay ? s_dev.taken - delay : 0, .micros = (uint64_t)now,
                                 .delay_us = s_dev.delay_us};
    pthread_mutex_unlock(&s_dev.m);
    memcpy(out, &pos, sizeof(pos));
    return (int64_t)sizeof(pos);
}

int64_t os64_close(int32_t h)
{
    if (h == DEV_AUDIO) {
        pthread_mutex_lock(&s_dev.m);
        s_dev.open = false;
        pthread_mutex_unlock(&s_dev.m);
        return 0;
    }
    // Anything else is a handle of this test's own making (a thread's slot,
    // a bell), which a close ends nothing of.
    return 0;
}

// Threads: a handle is a slot in this table.
#define THREADS_MAX 256
static pthread_t s_threads[THREADS_MAX];
static int s_thread_count;
typedef struct { int64_t (*fn)(void *); void *arg; } start_t;
static void *thread_start(void *x)
{
    start_t s = *(start_t *)x;
    free(x);
    return (void *)(intptr_t)s.fn(s.arg);
}
int64_t os64_thread_named(int64_t (*fn)(void *), void *arg, const char *name)
{
    (void)name;
    pthread_t t;
    start_t *s = malloc(sizeof(*s));
    s->fn = fn;
    s->arg = arg;
    if (pthread_create(&t, NULL, thread_start, s) != 0) return -1;
    int h = __atomic_fetch_add(&s_thread_count, 1, __ATOMIC_RELAXED);
    if (h >= THREADS_MAX) { printf("more than %d threads\n", THREADS_MAX); exit(2); }
    s_threads[h] = t;
    return h + 1;     // the handle names the slot; 0 is no handle
}
int64_t os64_thread_join(int32_t handle, int64_t *retval)
{
    void *r;
    if (handle < 1 || handle > THREADS_MAX || pthread_join(s_threads[handle - 1], &r) != 0) return -1;
    if (retval) *retval = (int64_t)(intptr_t)r;
    return 0;
}

// Bells: a flag under a mutex, and a condition to wait on.
typedef struct { pthread_mutex_t m; pthread_cond_t c; bool rung, used; } bell_t;
static bell_t s_bells[64];
static pthread_mutex_t s_bells_lock = PTHREAD_MUTEX_INITIALIZER;
#include "os64/bell.h"
int64_t os64_bell_make(os64_bell_t *b)
{
    pthread_mutex_lock(&s_bells_lock);
    for (int i = 0; i < 64; i++)
        if (!s_bells[i].used) {
            s_bells[i].used = true;
            s_bells[i].rung = false;
            pthread_mutex_init(&s_bells[i].m, NULL);
            pthread_cond_init(&s_bells[i].c, NULL);
            b->handle = i;
            pthread_mutex_unlock(&s_bells_lock);
            return 0;
        }
    pthread_mutex_unlock(&s_bells_lock);
    b->handle = -1;
    return -1;
}
int64_t os64_bell_ring(os64_bell_t *b)
{
    if (b == NULL || b->handle < 0) return -1;
    bell_t *x = &s_bells[b->handle];
    pthread_mutex_lock(&x->m);
    x->rung = true;
    pthread_cond_broadcast(&x->c);
    pthread_mutex_unlock(&x->m);
    return 0;
}
int64_t os64_bell_wait(os64_bell_t *b, uint64_t ms)
{
    if (b == NULL || b->handle < 0) { os64_sleep(ms); return -1; }
    bell_t *x = &s_bells[b->handle];
    struct timespec t;
    clock_gettime(CLOCK_REALTIME, &t);
    t.tv_sec += (time_t)(ms / 1000);
    t.tv_nsec += (long)(ms % 1000) * 1000000;
    if (t.tv_nsec >= 1000000000) { t.tv_sec++; t.tv_nsec -= 1000000000; }
    pthread_mutex_lock(&x->m);
    while (!x->rung)
        if (pthread_cond_timedwait(&x->c, &x->m, &t) != 0) break;
    bool rung = x->rung;
    x->rung = false;
    pthread_mutex_unlock(&x->m);
    return rung ? 0 : -1;
}
void os64_bell_close(os64_bell_t *b)
{
    if (b == NULL || b->handle < 0) return;
    os64_bell_ring(b);
    pthread_mutex_lock(&s_bells_lock);
    s_bells[b->handle].used = false;
    pthread_mutex_unlock(&s_bells_lock);
    b->handle = -1;
}

// The GUI: one plane at a time, made when planes are on (else every call is
// refused), its surface the plane's size, and its frame waits answered as
// the kernel answers them: a poke at once, a frame at each 60 Hz blank while
// the plane is placed (from PLACE_AFTER_US after it is made, as a page's
// publish places it), the patience before that.
#include "os64/gui.h"
#define PLACE_AFTER_US 100000
static struct {
    pthread_mutex_t m;
    pthread_cond_t c;
    bool on;                // planes are made
    bool made, poked;
    int64_t made_at;
    uint32_t *pixels;
    uint32_t w, h;
    uint64_t frames, waits_patience;
} s_gui = {.m = PTHREAD_MUTEX_INITIALIZER, .c = PTHREAD_COND_INITIALIZER};

#define PERIOD_NS 16666667ull
uint64_t os64_syscall_host(uint64_t n, uint64_t a, uint64_t b, uint64_t c, uint64_t d)
{
    (void)a;
    pthread_mutex_lock(&s_gui.m);
    uint64_t r = (uint64_t)-1;
    if (!s_gui.on) {
        pthread_mutex_unlock(&s_gui.m);
        return r;
    }
    switch (n) {
    case SYSCALL_GUI_PLANE_CREATE:
        if (!s_gui.made) {
            s_gui.made = true;
            s_gui.made_at = os64_micros();
            s_gui.w = (uint32_t)b;
            s_gui.h = (uint32_t)c;
            s_gui.pixels = calloc((size_t)s_gui.w * s_gui.h, 4);
            r = 1;
        }
        break;
    case SYSCALL_GUI_PLANE_SURFACE: {
        os64_gui_plane_surface_t *out = (os64_gui_plane_surface_t *)(uintptr_t)c;
        *out = (os64_gui_plane_surface_t){s_gui.pixels, s_gui.w, s_gui.w, s_gui.h, 0};
        r = 0;
        break;
    }
    case SYSCALL_GUI_PLANE_PUBLISH:
        r = 0;
        break;
    case SYSCALL_GUI_PLANE_DESTROY:
        free(s_gui.pixels);
        s_gui.pixels = NULL;
        s_gui.made = false;
        r = 0;
        break;
    case SYSCALL_GUI_PLANE_POKE:
        s_gui.poked = true;
        pthread_cond_broadcast(&s_gui.c);
        r = 0;
        break;
    case SYSCALL_GUI_PLANE_FRAME_WAIT: {
        os64_gui_plane_frame_t *out = (os64_gui_plane_frame_t *)(uintptr_t)d;
        int64_t now = os64_micros(), patience_end = now + (int64_t)c * 1000;
        int64_t period = (int64_t)(PERIOD_NS / 1000);
        for (;;) {
            now = os64_micros();
            bool placed = s_gui.made && now >= s_gui.made_at + PLACE_AFTER_US;
            if (s_gui.poked) {
                s_gui.poked = false;
                *out = (os64_gui_plane_frame_t){.why = OS64_GUI_PLANE_POKED, .placed = placed};
                break;
            }
            int64_t blank = (now / period + 1) * period;
            int64_t until = placed ? blank : s_gui.made_at + PLACE_AFTER_US;
            if (until > patience_end && c != OS64_GUI_PLANE_WAIT_FOREVER) until = patience_end;
            if (now >= until) {
                if (placed && now >= blank - 100) {
                    s_gui.frames++;
                    *out = (os64_gui_plane_frame_t){.why = OS64_GUI_PLANE_FRAME, .period_ns = (uint32_t)PERIOD_NS,
                                                    .number = (uint64_t)(blank / period), .blank_us = (uint64_t)blank,
                                                    .placed = 1};
                } else {
                    s_gui.waits_patience++;
                    *out = (os64_gui_plane_frame_t){.why = OS64_GUI_PLANE_PATIENCE, .placed = placed};
                }
                break;
            }
            struct timespec t;
            clock_gettime(CLOCK_REALTIME, &t);
            int64_t wait_ns = (until - now) * 1000;
            t.tv_sec += (time_t)(wait_ns / 1000000000);
            t.tv_nsec += (long)(wait_ns % 1000000000);
            if (t.tv_nsec >= 1000000000) { t.tv_sec++; t.tv_nsec -= 1000000000; }
            pthread_cond_timedwait(&s_gui.c, &s_gui.m, &t);
        }
        r = 0;
        break;
    }
    default:
        break;
    }
    pthread_mutex_unlock(&s_gui.m);
    return r;
}

// ---------------------------------------------------------------- the checks

static unsigned s_checks, s_failed;
#define CHECK(ok, ...)                                                   \
    do {                                                                 \
        s_checks++;                                                      \
        if (!(ok)) {                                                     \
            s_failed++;                                                  \
            printf("FAIL: ");                                            \
            printf(__VA_ARGS__);                                         \
            printf("\n");                                                \
        }                                                                \
    } while (0)

// ---------------------------------------------------------------- the fixture

typedef struct {
    uint8_t *data;
    size_t size;
    long init[2];
    int count;
    long frag[8][2];
} rendition_t;

static void *slurp(const char *path, size_t *size)
{
    FILE *f = fopen(path, "rb");
    if (!f) { printf("cannot read %s\n", path); exit(2); }
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *d = malloc((size_t)n + 1);
    if (fread(d, 1, (size_t)n, f) != (size_t)n) exit(2);
    fclose(f);
    d[n] = 0;
    *size = (size_t)n;
    return d;
}

static void load(const char *dir, const char *name, rendition_t *r)
{
    char path[512];
    snprintf(path, sizeof(path), "%s/%s.mp4", dir, name);
    r->data = slurp(path, &r->size);
    snprintf(path, sizeof(path), "%s/%s.json", dir, name);
    size_t n;
    char *j = slurp(path, &n);
    char *p = strstr(j, "\"init\"");
    if (!p || sscanf(strchr(p, '[') + 1, "%ld , %ld", &r->init[0], &r->init[1]) != 2) exit(2);
    p = strchr(strstr(j, "\"fragments\""), '[') + 1;
    r->count = 0;
    while ((p = strchr(p, '[')) != NULL && r->count < 8) {
        if (sscanf(p + 1, "%ld , %ld", &r->frag[r->count][0], &r->frag[r->count][1]) != 2) break;
        r->count++;
        p++;
    }
    free(j);
}

static rendition_t s_720, s_a48;

static void append(os64_media_fed_t *fed, os64_media_fed_buffer_t *b, const rendition_t *r, long off, long len)
{
    CHECK(os64_media_fed_take(fed, b, r->data + off, (size_t)len), "take %ld bytes", len);
    os64_media_fed_result_t res;
    os64_media_fed_parse(fed, b, &res);
    CHECK(res.status == OS64_MEDIA_FED_DONE, "parse: %s", res.message);
}

// ---------------------------------------------------------------- a play

static bool s_finished;
static void finished(void *ctx) { (void)ctx; __atomic_store_n(&s_finished, true, __ATOMIC_RELEASE); }

#define STALL_US 100000     // six display frames with the clock standing still

typedef struct {
    const char *name;
    bool muted;
    int before;             // fragments appended before play (each kind); the rest fed while it plays
    bool plane;             // a plane asked for once it plays, as yonder asks
    // THE DEVICE (above): none, refused; else the sink's late start and its
    // delay. `unmute_us` after it starts playing, a muted media is unmuted,
    // and its voice joins on that device.
    bool device;
    int64_t start_us;
    uint32_t delay_us;
    int64_t unmute_us;
    int64_t mute_us, unmute2_us;    // then muted again, and unmuted again (0: not)
    int64_t free_us;                // the device refuses until this long after the start (another
                                    // program's), then comes free (0: free from the start)
    bool other;                     // another voice of the program's sounding from before the play to the end
    int64_t sync;                   // frames added to every heard report (gplay's sync dial)
} play_case_t;

// THE OTHER VOICE: a sound of the program's own with no clock (an <audio>
// beside the video, a page's beep), its queue kept full of an unbroken
// timeline by a filler, so the device always holds its sound.
#define OTHER_FRAMES 9600u
static struct {
    os64_lock_t lock;
    os64_media_queue_t queue;
    int16_t storage[OTHER_FRAMES * 2];
    os64_media_output_voice_t voice;
    int64_t next;                   // the timeline's next frame
    bool stop;
} s_other;

static void *other_filler(void *x)
{
    (void)x;
    static int16_t tone[960 * 2];
    for (uint32_t i = 0; i < 960; i++)
        tone[2 * i] = tone[2 * i + 1] = (int16_t)(i % 96 < 48 ? 3000 : -3000);
    for (;;) {
        os64_lock_acquire(&s_other.lock);
        bool stop = s_other.stop;
        while (!stop) {
            uint32_t room = os64_media_queue_room(&s_other.queue);
            if (room == 0)
                break;
            uint32_t n = room < 960 ? room : 960;
            uint32_t got = os64_media_queue_push(&s_other.queue, s_other.queue.generation, tone, n, s_other.next);
            if (got == 0)
                break;
            s_other.next += got;
        }
        os64_lock_release(&s_other.lock);
        if (stop)
            return NULL;
        os64_sleep(5);
    }
}

// yonder's plane helper: the ask waits for the plane to be made.
static void *plane_ask(void *x)
{
    (void)os64_media_player_plane((os64_media_player_t *)x, 1);
    return NULL;
}

// The rest of the fragments, fed as mse-basic feeds them: each kind's
// fragment in thirds, the picture's then the sound's, a page's turn apart,
// then the end.
typedef struct {
    os64_media_fed_t *fed;
    os64_media_fed_buffer_t *v, *a;
    int from;
} feed_t;

static void *feeder(void *x)
{
    feed_t *f = x;
    for (int i = f->from; i < s_720.count; i++) {
        const rendition_t *r[2] = {&s_720, &s_a48};
        os64_media_fed_buffer_t *b[2] = {f->v, f->a};
        for (int k = 0; k < 2; k++) {
            long off = r[k]->frag[i][0], len = r[k]->frag[i][1], cut1 = len / 3, cut2 = 2 * len / 3;
            long at[4] = {0, cut1, cut2, len};
            for (int p = 0; p < 3; p++) {
                (void)os64_media_fed_evict(f->fed, b[k], (size_t)(at[p + 1] - at[p]), NAN);
                append(f->fed, b[k], r[k], off + at[p], at[p + 1] - at[p]);
                os64_sleep(30);
            }
        }
    }
    os64_media_fed_end(f->fed);
    return NULL;
}

static void play(const play_case_t *pc)
{
    os64_media_fed_t *fed;
    os64_media_output_t *output;
    os64_media_player_t *player;
    s_finished = false;
    CHECK(os64_media_fed_create(&fed) == 0, "%s: the fed media", pc->name);
    os64_media_fed_buffer_t *v = os64_media_fed_add(fed, "video/mp4; codecs=\"avc1.640020\"");
    os64_media_fed_buffer_t *a = os64_media_fed_add(fed, "audio/mp4; codecs=\"mp4a.40.2\"");
    append(fed, v, &s_720, s_720.init[0], s_720.init[1]);
    append(fed, a, &s_a48, s_a48.init[0], s_a48.init[1]);
    int before = pc->before > 0 ? pc->before : s_720.count;
    for (int i = 0; i < before; i++) append(fed, v, &s_720, s_720.frag[i][0], s_720.frag[i][1]);
    for (int i = 0; i < before; i++) append(fed, a, &s_a48, s_a48.frag[i][0], s_a48.frag[i][1]);
    if (before == s_720.count) os64_media_fed_end(fed);
    CHECK(os64_media_output_create(&output) == 0, "%s: the output", pc->name);
    os64_media_player_config_t cfg = {.fed = fed, .want = OS64_MEDIA_WANT_SOUND | OS64_MEDIA_WANT_PICTURE,
                                      .output = output, .refused = OS64_MEDIA_VOICE_PLAY_ON,
                                      .finished = finished, .ctx = NULL};
    pthread_t filling;
    if (pc->other) {
        memset(&s_other, 0, sizeof(s_other));
        os64_media_queue_init(&s_other.queue, s_other.storage, OTHER_FRAMES);
        s_other.voice = (os64_media_output_voice_t){.lock = &s_other.lock, .queue = &s_other.queue,
                                                    .refused = OS64_MEDIA_VOICE_WAIT, .wants = true, .runs = true,
                                                    .gain = 0.5, .position = -1};
        pthread_create(&filling, NULL, other_filler, NULL);
    }
    pthread_mutex_lock(&s_dev.m);
    s_dev.on = pc->device;
    s_dev.available_at = pc->free_us > 0 ? os64_micros() + pc->free_us : 0;
    s_dev.start_us = pc->start_us;
    s_dev.delay_us = pc->delay_us;
    s_dev.paused = false;
    pthread_mutex_unlock(&s_dev.m);
    // The other voice is heard before the media plays: the sink's late
    // start is behind it by the time the media is unmuted.
    int64_t other_at = -1, other_last = -1, other_still_since = -1, other_longest_still = 0;
    uint32_t flushes_at = 0;
    bool other_rewound = false, other_back = false;
    if (pc->other) {
        CHECK(os64_media_output_add(output, &s_other.voice) == 0, "%s: the other voice", pc->name);
        for (int i = 0; i < 300; i++) {
            os64_lock_acquire(&s_other.lock);
            bool sounding = s_other.voice.sounding;
            os64_lock_release(&s_other.lock);
            if (sounding) break;
            os64_sleep(10);
        }
        int64_t first = -2;
        for (int i = 0; i < 300; i++) {
            os64_lock_acquire(&s_other.lock);
            other_at = s_other.voice.position;
            os64_lock_release(&s_other.lock);
            if (first == -2) first = other_at;
            if (other_at > first) break;
            os64_sleep(10);
        }
        CHECK(other_at > first, "%s: the other voice is heard before the play", pc->name);
        pthread_mutex_lock(&s_dev.m);
        flushes_at = s_dev.flushes;
        pthread_mutex_unlock(&s_dev.m);
        other_last = other_at;
    }
    CHECK(os64_media_player_create(&cfg, &player) == 0, "%s: the player", pc->name);
    os64_media_player_size(player, 320, 180);
    os64_media_player_sync(player, pc->sync);
    if (pc->muted) os64_media_player_mute(player, true);
    pthread_mutex_lock(&s_gui.m);
    s_gui.on = pc->plane;
    s_gui.frames = s_gui.waits_patience = 0;
    pthread_mutex_unlock(&s_gui.m);
    pthread_t asking;
    bool asked = false;
    os64_media_player_play(player);
    feed_t feed = {fed, v, a, before};
    pthread_t feeding;
    bool fed_later = before < s_720.count;
    if (fed_later) pthread_create(&feeding, NULL, feeder, &feed);

    const int64_t period = 16667;
    int64_t began = os64_micros(), playing_at = -1, ended_at = -1;
    int64_t last_position = -1, still_since = -1, longest_still = 0, still_at = -1;
    // How far the clock fell behind the wall since it started playing: the
    // whole of every hold, however it was made of short ones.
    int64_t first_position = -1, behind = 0, behind_at = -1;
    bool unmuted = false, heard_after = false, muted_again = false, unmuted_again = false;
    // The decoded pictures the player held at most, and whether each count
    // of them came with at least a 720p picture's luma per picture.
    uint32_t most_held = 0;
    bool held_sized = true;
    os64_media_player_facts_t f;
    while (os64_micros() - began < 30000000) {
        os64_media_player_frame_t fr;
        int64_t now = os64_micros();
        (void)os64_media_player_frame(player, now + period, period, &fr);
        os64_media_player_facts(player, &f);
        if (f.pictures_held > most_held) most_held = f.pictures_held;
        held_sized &= f.pictures_bytes >= (uint64_t)f.pictures_held * 1280 * 720;
        if (f.state == OS64_MEDIA_PLAYER_FAILED) break;
        if (f.state == OS64_MEDIA_PLAYER_ENDED) { ended_at = now; break; }
        if (f.state == OS64_MEDIA_PLAYER_PLAYING && playing_at < 0) {
            playing_at = now;
            first_position = f.position;
        }
        if (pc->unmute_us > 0 && !unmuted && playing_at >= 0 && now - playing_at >= pc->unmute_us) {
            unmuted = true;
            os64_media_player_mute(player, false);
        }
        if (pc->mute_us > 0 && unmuted && !muted_again && now - playing_at >= pc->mute_us) {
            muted_again = true;
            os64_media_player_mute(player, true);
        }
        if (pc->unmute2_us > 0 && muted_again && !unmuted_again && now - playing_at >= pc->unmute2_us) {
            unmuted_again = true;
            os64_media_player_mute(player, false);
        }
        if ((unmuted || pc->free_us > 0) && f.clock_state == OS64_MEDIA_CLOCK_FOLLOWING)
            heard_after = true;
        if (pc->plane && !asked && playing_at >= 0 && now - playing_at >= 200000) {
            asked = true;
            os64_media_player_plane_want(player, true);
            pthread_create(&asking, NULL, plane_ask, player);
        }
        if (pc->other) {
            // The other voice's ear moves on and never back, never stands
            // still and is never let go.
            os64_lock_acquire(&s_other.lock);
            int64_t p = s_other.voice.position;
            other_rewound |= s_other.voice.rewind;
            os64_lock_release(&s_other.lock);
            other_back |= p < other_last;
            if (p == other_last) {
                if (other_still_since < 0) other_still_since = now;
                if (now - other_still_since > other_longest_still) other_longest_still = now - other_still_since;
            } else {
                other_still_since = -1;
            }
            other_last = p;
        }
        if (playing_at >= 0) {
            int64_t lag = (now - playing_at) - (f.position - first_position) * 1000000 / 48000;
            if (lag > behind) {
                behind = lag;
                behind_at = f.position;
            }
            // The clock stands still while the position does not move.
            if (f.position == last_position) {
                if (still_since < 0) still_since = now;
                if (now - still_since > longest_still) {
                    longest_still = now - still_since;
                    still_at = f.position;
                }
            } else {
                still_since = -1;
            }
            last_position = f.position;
        }
        os64_sleep(16);
    }
    os64_media_player_facts(player, &f);
    CHECK(f.failure == 0 && ended_at >= 0, "%s: ended (state %d, failure %d)", pc->name, f.state, f.failure);
    if (fed_later) pthread_join(feeding, NULL);
    if (asked) pthread_join(asking, NULL);
    if (pc->plane)
        CHECK(f.plane_state == OS64_MEDIA_PLANE_ON || f.plane_published > 0, "%s: the plane (state %d)", pc->name,
              f.plane_state);
    CHECK(longest_still <= STALL_US, "%s: the clock stood still %ld ms at %.3f s", pc->name,
          (long)(longest_still / 1000), (double)still_at / 48000);
    CHECK(behind <= STALL_US, "%s: the clock fell %ld ms behind the wall by %.3f s", pc->name,
          (long)(behind / 1000), (double)behind_at / 48000);
    double took = playing_at >= 0 && ended_at >= 0 ? (double)(ended_at - playing_at) / 1e6 : -1;
    // A refused device is tried again each OS64_MEDIA_OUTPUT_RETRY_MS, and
    // the voice's last frames go at the next try: the end may be that late
    // (DEBTS, a picture media with its sound refused).
    double ceiling = !pc->device && !pc->muted ? 10.0 + OS64_MEDIA_OUTPUT_RETRY_MS / 1000.0 + 0.1 : 10.4;
    CHECK(took > 9.7 && took < ceiling, "%s: played %.3f s of wall for ten seconds", pc->name, took);
    CHECK(f.buffers == 0, "%s: buffered %lu times", pc->name, (unsigned long)f.buffers);
    // Ten seconds at 60 pictures a second go through the player: what it
    // holds at once is its queues and what is shown, each counted with its
    // decoder buffers, never the run's pictures piling up.
    CHECK(most_held > 0 && most_held <= f.decoded_depth + f.ready_depth + 4 && held_sized,
          "%s: decoded pictures held at most %u (queues %u and %u), sized %d", pc->name, most_held, f.decoded_depth,
          f.ready_depth, held_sized);
    if (pc->unmute_us > 0 || pc->free_us > 0) {
        // The sound joined the ear, at a rejoin (never the start's hold),
        // and what it let go to do so was counted and bounded.
        pthread_mutex_lock(&s_dev.m);
        uint64_t accepted = s_dev.accepted, taken = s_dev.taken;
        pthread_mutex_unlock(&s_dev.m);
        CHECK(heard_after && taken > 0, "%s: the sound joined (followed the ear %d, %lu frames accepted, %lu taken)",
              pc->name, heard_after, (unsigned long)accepted, (unsigned long)taken);
        CHECK(f.clock.rejoins >= 1 && f.clock.held_ahead == 0 && f.clock.jumped_behind == 0,
              "%s: joined by a rejoin (%lu), never held ahead (%lu) or stepped (%lu)", pc->name,
              (unsigned long)f.clock.rejoins, (unsigned long)f.clock.held_ahead, (unsigned long)f.clock.jumped_behind);
        // A sink that starts late after the voice's first frames makes the
        // ear late: that sound is let go. Unmuted again inside the start-up,
        // the ear may reach the fresh frames within the bound, letting none.
        // Beside another voice the media is first heard behind the ring and
        // the delay, and its next frames go that far ahead again: twice
        // that, and a tenth of a second of rounds.
        bool late = pc->mute_us == 0;
        uint64_t bound = pc->other ? 2 * (RING + (uint64_t)pc->delay_us * 48000 / 1000000) + 4800 : 48000;
        CHECK((!late || (f.rejoins >= 1 && f.rejoin_dropped > 0)) && f.rejoin_dropped <= bound * f.rejoins,
              "%s: %lu rejoins let go %lu frames", pc->name, (unsigned long)f.rejoins,
              (unsigned long)f.rejoin_dropped);
        // One late join is one rejoin: the sound let go lands where the ear
        // will hear it on time, the sync dial counted, so no report after it
        // is late again.
        CHECK(!late || pc->other || (f.rejoins == 1 && f.clock.rejoins == 1),
              "%s: %lu rejoins for one late join (the clock joined %lu times)", pc->name, (unsigned long)f.rejoins,
              (unsigned long)f.clock.rejoins);
        printf("%s: rejoins %lu letting %lu frames go; clock joined %lu, late reports %lu\n", pc->name,
               (unsigned long)f.rejoins, (unsigned long)f.rejoin_dropped, (unsigned long)f.clock.rejoins,
               (unsigned long)f.clock.rejoins_late);
    }
    if (pc->other) {
        // The rejoin beside a sounding voice skipped its own queue: the
        // device was never flushed, and the other voice's sound went on.
        pthread_mutex_lock(&s_dev.m);
        uint32_t flushes = s_dev.flushes - flushes_at;
        pthread_mutex_unlock(&s_dev.m);
        os64_lock_acquire(&s_other.lock);
        uint64_t other_dropped = s_other.voice.dropped;
        int64_t other_position = s_other.voice.position;
        os64_lock_release(&s_other.lock);
        CHECK(flushes == 0, "%s: the device was flushed %u times under the other voice", pc->name, flushes);
        CHECK(other_dropped == 0 && !other_rewound && !other_back,
              "%s: the other voice let go %lu frames, rewound %d, went back %d", pc->name,
              (unsigned long)other_dropped, other_rewound, other_back);
        CHECK(other_longest_still <= STALL_US, "%s: the other voice stood still %ld ms", pc->name,
              (long)(other_longest_still / 1000));
        // Its ear kept the wall's pace: ten seconds and the run-in heard.
        CHECK(other_position - other_at >= 48000 * 97 / 10, "%s: the other voice heard %.3f s", pc->name,
              (double)(other_position - other_at) / 48000);
        printf("%s: the other voice heard %.3f s, flushes %u, longest still %ld ms\n", pc->name,
               (double)(other_position - other_at) / 48000, flushes, (long)(other_longest_still / 1000));
    }
    // Every picture the decoder made is counted shown, dropped or skipped,
    // but the first, which the open owes and shows uncounted. (The ones it
    // never made, skipping unused pictures while behind, are no picture of
    // the pace's: DEBTS § their count.)
    uint64_t counted = f.pace.shown + f.pace.dropped + f.pace.skipped;
    CHECK(counted + 1 == f.media.pictures_out, "%s: %lu pictures counted (%lu shown, %lu dropped, %lu skipped) of %lu made",
          pc->name, (unsigned long)counted, (unsigned long)f.pace.shown, (unsigned long)f.pace.dropped,
          (unsigned long)f.pace.skipped, (unsigned long)f.media.pictures_out);
    printf("%s: plane state %d, published %lu, frames %lu, waits ended by patience %lu\n", pc->name, f.plane_state,
           (unsigned long)f.plane_published, (unsigned long)s_gui.frames, (unsigned long)s_gui.waits_patience);
    printf("%s: %.3f s, %ld ms behind at most, longest still %ld ms, buffers %lu, shown %lu dropped %lu skipped %lu, resyncs %lu, "
           "clock %d\n", pc->name, took, (long)(behind / 1000), (long)(longest_still / 1000), (unsigned long)f.buffers,
           (unsigned long)f.pace.shown, (unsigned long)f.pace.dropped, (unsigned long)f.pace.skipped,
           (unsigned long)f.pace.resyncs, f.clock_state);

    os64_media_player_close(player);
    os64_media_fed_close(fed);
    for (int i = 0; i < 500 && !__atomic_load_n(&s_finished, __ATOMIC_ACQUIRE); i++) os64_sleep(10);
    if (pc->other) {
        os64_lock_acquire(&s_other.lock);
        s_other.voice.remove = true;
        s_other.stop = true;
        os64_lock_release(&s_other.lock);
        os64_media_output_ring(output);
        pthread_join(filling, NULL);
        bool gone = false;
        for (int i = 0; i < 300 && !gone; i++) {
            os64_lock_acquire(&s_other.lock);
            gone = s_other.voice.gone;
            os64_lock_release(&s_other.lock);
            if (!gone) os64_sleep(10);
        }
        CHECK(gone, "%s: the other voice let go", pc->name);
    }
    for (int i = 0; i < 100 && os64_media_output_destroy(output) != 0; i++) os64_sleep(10);
}

int main(int argc, char **argv)
{
    if (argc < 2) { printf("usage: %s <tools/pages>\n", argv[0]); return 2; }
    load(argv[1], "sync-fed-720p", &s_720);
    load(argv[1], "sync-fed-a48", &s_a48);
    static const play_case_t cases[] = {
        {"muted", true, 0, false, false, 0, 0, 0, 0, 0, 0, false, 0},
        {"refused", false, 0, false, false, 0, 0, 0, 0, 0, 0, false, 0},
        {"muted, fed while playing", true, 2, false, false, 0, 0, 0, 0, 0, 0, false, 0},
        {"muted, on a plane", true, 0, true, false, 0, 0, 0, 0, 0, 0, false, 0},
        // Unmuted mid-play on headphones that start late (a Bluetooth sink:
        // nothing pulled for 300 ms, then 150 ms beyond its pull): the
        // picture must not hold, and the sound joins when it is heard.
        {"unmuted on a late sink", true, 0, false, true, 300000, 150000, 3000000, 0, 0, 0, false, 0},
        // The device another program's for the first two seconds, then free:
        // the voice gains the device while the picture plays.
        {"the device comes free", false, 0, false, true, 300000, 150000, 0, 0, 0, 2000000, false, 0},
        // Unmuted, muted and unmuted again inside the sink's start-up.
        {"unmute, mute, unmute in the start-up", true, 0, false, true, 300000, 150000, 3000000, 3150000, 3250000, 0, false, 0},
        // Unmuted while another voice of the program's sounds: the device
        // holds a ring of its sound ahead of the media's first frames, so
        // the ear is late; the rejoin skips the media's queue past it and
        // leaves the other voice's sound playing.
        {"unmuted beside another voice", true, 0, false, true, 300000, 150000, 3000000, 0, 0, 0, true, 0},
        // Unmuted on the late sink with the sync dial at -200 ms: the sound
        // let go is reckoned on the media's own frames, not the dial's.
        {"unmuted on a late sink, the dial at -200 ms", true, 0, false, true, 300000, 150000, 3000000, 0, 0, 0, false,
         -9600},
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) play(&cases[i]);
    printf("media player fed: %u checks, %u failed\n", s_checks, s_failed);
    return s_failed == 0 ? 0 : 1;
}
