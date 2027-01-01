#include <os64/media_param.h>
#include <assert.h>
#include <math.h>
#include <stdio.h>

static void automation(void)
{
    os64_media_segment_t list[10];
    os64_media_param_t p = {list, 0, 10, 1};
#define SCHEDULE(...) os64_media_param_schedule(&p, (os64_media_event_t){__VA_ARGS__}, 0)
#define ADD(...) assert(SCHEDULE(__VA_ARGS__) == OS64_PARAM_OK)
#define AT(t) os64_media_param_value(&p, t)
    float samples[128];
    ADD(OS64_PARAM_LINEAR, .time=256./48000, .value=0);
    for (unsigned q = 0; q < 2; ++q) {
        os64_media_param_render(&p, q * 128, 128, 48000, samples);
        for (unsigned i = 0; i < 128; ++i) assert(samples[i] == 1 - (q * 128 + i) / 256.f);
    }
    ADD(OS64_PARAM_HOLD, .time=192./48000);
    assert(AT(128./48000) == .5 && AT(1) == .25);
    ADD(OS64_PARAM_CANCEL, .time=0);
    ADD(OS64_PARAM_SET, .time=1, .value=4);
    ADD(OS64_PARAM_SET, .time=1, .value=2);
    ADD(OS64_PARAM_EXPONENTIAL, .time=3, .value=8);
    assert(AT(.999) == 1 && AT(1) == 2 && AT(2) == 4);
    ADD(OS64_PARAM_HOLD, .time=2);
    assert(fabs(AT(1.5) - sqrt(8)) < 1e-6 && AT(4) == 4);
    ADD(OS64_PARAM_TARGET, .time=4, .duration=2, .value=0);
    ADD(OS64_PARAM_SET, .time=3, .value=3);
    assert(fabs(AT(6) - 3/exp(1)) < 1e-6);
    ADD(OS64_PARAM_HOLD, .time=6);
    assert(AT(10) == AT(6));
    ADD(OS64_PARAM_CANCEL, .time=0);
    float curve[] = {2, 4, -2};
    ADD(OS64_PARAM_CURVE, .time=0, .duration=1, .curve=curve, .points=2);
    ADD(OS64_PARAM_SET, .time=1, .value=9);
    ADD(OS64_PARAM_CANCEL, .time=1);
    assert(p.count == 0 && AT(.5) == 1 && AT(1) == 1);
    ADD(OS64_PARAM_CURVE, .time=0, .duration=1, .curve=curve, .points=2);
    ADD(OS64_PARAM_CANCEL, .time=1.01);
    assert(p.count == 1 && AT(.5) == 3 && AT(1) == 4);
    ADD(OS64_PARAM_CANCEL, .time=0);
    ADD(OS64_PARAM_CURVE, .time=1, .duration=2, .curve=curve, .points=3);
    assert(SCHEDULE(OS64_PARAM_SET, .time=2) == OS64_PARAM_OVERLAP);
    assert(SCHEDULE(OS64_PARAM_CURVE, .time=.5, .duration=1, .curve=curve, .points=3) == OS64_PARAM_OVERLAP);
    ADD(OS64_PARAM_LINEAR, .time=4, .value=0);
    assert(AT(1.5) == 3 && AT(2.5) == 1 && AT(3.5) == -1);
    ADD(OS64_PARAM_HOLD, .time=2.5);
    assert(AT(2) == 4 && AT(4) == 1);
    ADD(OS64_PARAM_CANCEL, .time=2);
    assert(p.count == 0);
    ADD(OS64_PARAM_CURVE, .time=1, .duration=2, .curve=curve, .points=3);
    ADD(OS64_PARAM_HOLD, .time=1);
    assert(p.count == 0 && AT(2) == 1);
    ADD(OS64_PARAM_TARGET, .time=0, .value=3);
    assert(AT(0) == 3);
    assert(SCHEDULE(OS64_PARAM_EXPONENTIAL, .time=1) == OS64_PARAM_INVALID);
    assert(SCHEDULE(OS64_PARAM_SET, .time=NAN) == OS64_PARAM_INVALID);
    assert(SCHEDULE(OS64_PARAM_SET, .time=-1) == OS64_PARAM_INVALID);
    p.capacity = 1;
    assert(SCHEDULE(OS64_PARAM_HOLD, .time=1) == OS64_PARAM_FULL);
    assert(AT(2) == 3 && p.count == 1);
    ADD(OS64_PARAM_CANCEL, .time=0);
    assert(SCHEDULE(OS64_PARAM_LINEAR, .time=1, .value=2) == OS64_PARAM_FULL && p.count == 0);
#undef AT
#undef ADD
#undef SCHEDULE
}

#include <os64/media_graph.h>
#include <stdlib.h>
#define EDIT(...) os64_media_graph_edit(g, &(os64_media_graph_change_t){__VA_ARGS__}, 0)
#define OK(...) assert(EDIT(__VA_ARGS__) == OS64_GRAPH_OK)

static void graph(void)
{
    os64_media_graph_t *g = os64_media_graph_new(48000, 2, calloc, free);
    assert(g);
    float in[256], left[128], right[128];
    for (unsigned i = 0; i < 256; ++i) in[i] = 1;
    const float *inputs[] = {in};
    float *outputs[] = {left, right};
    OK(OS64_GRAPH_CREATE, 1, OS64_GRAPH_GAIN);
    OK(OS64_GRAPH_CREATE, 2, OS64_GRAPH_GAIN);
    OK(OS64_GRAPH_CREATE, 3, OS64_GRAPH_BUFFER);
    OK(OS64_GRAPH_START, 3, .a=64./48000, .c=-1, .planes=inputs, .channels=1, .length=256, .rate=48000);
    OK(OS64_GRAPH_CONNECT, 3, 1);
    OK(OS64_GRAPH_CONNECT, 3, 1);
    OK(OS64_GRAPH_CONNECT, 3, 2);
    OK(OS64_GRAPH_CONNECT, 1, 0);
    OK(OS64_GRAPH_CONNECT, 2, 0);
    OK(OS64_GRAPH_AUTOMATE, 1, OS64_PARAM_LINEAR, 1, 0, 256./48000);
    bool audible;
    assert(os64_media_graph_due(g, 63, &audible) == 64 && !audible);
    assert(os64_media_graph_due(g, 64, &audible) == 64 && audible);
    for (unsigned q = 0; q < 2; ++q) {
        os64_media_graph_render(g, q * 128, outputs);
        for (unsigned i = 0; i < 128; ++i) {
            unsigned t = q * 128 + i;
            assert(left[i] == (t < 64 ? 0 : 2 - t / 256.f) && right[i] == left[i]);
        }
    }
    OK(OS64_GRAPH_DISCONNECT, 3, 1);
    assert(EDIT(OS64_GRAPH_DISCONNECT, 3, 1) == OS64_GRAPH_MISSING);
    OK(OS64_GRAPH_CREATE, 4, OS64_GRAPH_CONSTANT);
    OK(OS64_GRAPH_START, 4);
    OK(OS64_GRAPH_CONNECT, 4, 2, 1);
    OK(OS64_GRAPH_CONNECT, 1, 1);
    OK(OS64_GRAPH_CONNECT, 1, 2);
    os64_media_graph_render(g, 256, outputs);
    for (unsigned i = 0; i < 128; ++i) assert(left[i] == (i < 64 ? 2 : 0));
    OK(OS64_GRAPH_RELEASE, 3);
    OK(OS64_GRAPH_CONNECT, 4, 2);
    OK(OS64_GRAPH_CONNECT, 2, 1);
    os64_media_graph_render(g, 384, outputs);
    for (unsigned i = 0; i < 128; ++i) assert(left[i] == 0);
    OK(OS64_GRAPH_DISCONNECT, 2, 1);
    OK(OS64_GRAPH_AUTOMATE, 2, OS64_PARAM_TARGET, 1, 1, 0, 1);
    OK(OS64_GRAPH_AUTOMATE, 2, OS64_PARAM_CURVE, 1, 0, 2, 1, .data=in, .count=2);
    OK(OS64_GRAPH_AUTOMATE, 2, OS64_PARAM_HOLD, 1, 0, 1);
    os64_media_graph_render(g, 512, outputs);
    assert(left[0] == 2 && right[127] == 2);
    os64_media_graph_free(g);
}

static void buffer_and_gain(void)
{
    // Match the first graph in tools/pages/web-audio-offline.html.
    os64_media_graph_t *g = os64_media_graph_new(44100, 1, calloc, free);
    assert(g);
    float pcm[240], block[128];
    for (unsigned i = 0; i < 240; ++i) pcm[i] = 1;
    const float *planes[] = {pcm};
    float *out[] = {block};
    OK(OS64_GRAPH_CREATE, 1, OS64_GRAPH_BUFFER);
    OK(OS64_GRAPH_CREATE, 2, OS64_GRAPH_GAIN);
    OK(OS64_GRAPH_CONNECT, 1, 2);
    OK(OS64_GRAPH_CONNECT, 2, 0);
    OK(OS64_GRAPH_AUTOMATE, 2, OS64_PARAM_SET, 1, 1);
    OK(OS64_GRAPH_AUTOMATE, 2, OS64_PARAM_LINEAR, 1, 0, 256./44100);
    OK(OS64_GRAPH_START, 1, .a=16./44100, .c=-1, .planes=planes, .channels=1, .length=240, .rate=44100);
    for (unsigned q = 0; q < 3; ++q) {
        os64_media_graph_render(g, q * 128, out);
        for (unsigned i = 0; i < 128; ++i) {
            unsigned t = q * 128 + i;
            assert(block[i] == (t < 16 || t >= 256 ? 0 : 1 - t / 256.f));
        }
    }
    os64_media_graph_free(g);
}

static void looping(void)
{
    os64_media_graph_t *g = os64_media_graph_new(48000, 1, calloc, free);
    assert(g);
    float pcm[] = {0, 1, 2, 3}, block[128];
    const float *planes[] = {pcm};
    float *out[] = {block};
    OK(OS64_GRAPH_CREATE, 1, OS64_GRAPH_BUFFER);
    OK(OS64_GRAPH_CONNECT, 1, 0);
    OK(OS64_GRAPH_LOOP, 1, .a=1, .b=1./48000, .c=4./48000);
    OK(OS64_GRAPH_AUTOMATE, 1, OS64_PARAM_SET, 1, .5);
    OK(OS64_GRAPH_START, 1, .a=125./48000, .c=-1, .planes=planes, .channels=1, .length=4, .rate=48000);
    OK(OS64_GRAPH_STOP, 1, .a=136./48000);
    const float expected[] = {0, .5, 1, 1.5, 2, 2.5, 3, 2, 1, 1.5, 2};
    for (unsigned q = 0; q < 2; ++q) {
        os64_media_graph_render(g, q * 128, out);
        for (unsigned i = 0; i < 128; ++i) {
            unsigned t = q * 128 + i;
            assert(block[i] == (t >= 125 && t < 136 ? expected[t - 125] : 0));
        }
    }
    bool audible;
    assert(os64_media_graph_due(g, UINT64_MAX, &audible) == UINT64_MAX && !audible);
    os64_media_graph_free(g);
}

static void loop_offset(double rate, unsigned offset, double start, unsigned first, float a, float b, float c)
{
    os64_media_graph_t *g = os64_media_graph_new(48000, 1, calloc, free);
    assert(g);
    float pcm[1024], block[128];
    for (unsigned i = 0; i < 1024; ++i) pcm[i] = i;
    const float *in[] = {pcm};
    float *out[] = {block};
    OK(OS64_GRAPH_CREATE, 1, OS64_GRAPH_BUFFER);
    OK(OS64_GRAPH_CONNECT, 1, 0);
    OK(OS64_GRAPH_LOOP, 1, .a=1, .b=128./48000, .c=512./48000);
    OK(OS64_GRAPH_AUTOMATE, 1, OS64_PARAM_SET, 1, rate);
    OK(OS64_GRAPH_START, 1, .a=start/48000, .b=offset/48000., .c=3./48000,
       .planes=in, .channels=1, .length=1024, .rate=48000);
    os64_media_graph_render(g, first, out);
    assert(block[0] == a && block[1] == b && block[2] == c);
    if (rate != 0) assert(block[3] == 0);
    os64_media_graph_free(g);
}

static void bounded_loop(double rate, unsigned frames)
{
    os64_media_graph_t *g = os64_media_graph_new(48000, 1, calloc, free);
    assert(g);
    float pcm[1024], block[128];
    for (unsigned i=0; i<1024; ++i) pcm[i]=1;
    const float *in[]={pcm};
    float *out[]={block};
    OK(OS64_GRAPH_CREATE, 1, OS64_GRAPH_BUFFER);
    OK(OS64_GRAPH_CONNECT, 1, 0);
    OK(OS64_GRAPH_AUTOMATE, 1, OS64_PARAM_SET, 1, rate);
    OK(OS64_GRAPH_START, 1, .b=32./48000, .c=256./48000, .planes=in, .channels=1, .length=1024, .rate=48000);
    for (unsigned first=0; first<=frames; first+=128) {
        if (first && first<frames)
            OK(OS64_GRAPH_LOOP, 1, .a=(first/128)%2, .b=32./48000, .c=64./48000);
        os64_media_graph_render(g, first, out);
        for (unsigned i=0; i<128; ++i) assert(block[i]==(first+i<frames));
        if (first+128==frames) {
            os64_media_graph_change_t e={OS64_GRAPH_ENDED, 1};
            assert(os64_media_graph_edit(g,&e,(frames-1)/48000.)==OS64_GRAPH_OK && !e.result);
            assert(os64_media_graph_edit(g,&e,frames/48000.)==OS64_GRAPH_OK && e.result);
        }
    }
    os64_media_graph_free(g);
}

static float second_note(uint64_t onset, bool skip, bool automate, float *meter)
{
    os64_media_graph_t *g = os64_media_graph_new(48000, 1, calloc, free);
    assert(g);
    float block[128], *out[]={block};
    OK(OS64_GRAPH_CREATE, 1, OS64_GRAPH_COMPRESSOR);
    OK(OS64_GRAPH_CONNECT, 1, 0);
    if (automate) OK(OS64_GRAPH_AUTOMATE, 1, OS64_PARAM_SET, 5, .8, .125);
    for (unsigned i=2; i<=3; ++i) {
        OK(OS64_GRAPH_CREATE, i, OS64_GRAPH_CONSTANT);
        OK(OS64_GRAPH_CONNECT, i, 1);
        OK(OS64_GRAPH_START, i, .a=i==2 ? 0 : onset/48000.);
    }
    OK(OS64_GRAPH_STOP, 2, .a=.1);
    for (unsigned first=0; first<5120; first+=128) os64_media_graph_render(g,first,out);
    bool audible;
    assert(os64_media_graph_due(g,5120,&audible)==onset && !audible);
    if (!skip)
        for (uint64_t first=5120; first<onset; first+=128) os64_media_graph_render(g,first,out);
    for (unsigned i=0; i<3; ++i) os64_media_graph_render(g,onset+i*128,out);
    os64_media_graph_change_t c={OS64_GRAPH_REDUCTION,1};
    assert(os64_media_graph_edit(g,&c,0)==OS64_GRAPH_OK);
    *meter=c.result;
    os64_media_graph_free(g);
    return block[32]; // The 288-frame lookahead ends 32 frames into the third block.
}

static void idle_release(void)
{
    const unsigned onset[] = {5248, 9600, 48000};
    float a, b, continuous=0;
    for (unsigned i=0; i<3; ++i) {
        continuous=second_note(onset[i],false,i==1,&a);
        float sparse=second_note(onset[i],true,i==1,&b);
        assert(continuous>0 && fabs(continuous-sparse)<1e-5 && fabs(a-b)<1e-4);
    }
    float late=second_note(48000ULL*86400,true,false,&b);
    assert(fabs(continuous-late)<1e-5 && isfinite(b));
}

enum pitch_case { STEADY, RAMP, K_RATE_DETUNE, MODULATED, K_RATE_ONSET, NEGATIVE_STEP };

static os64_media_graph_t *oscillator(unsigned start, enum pitch_case mode)
{
    os64_media_graph_t *g = os64_media_graph_new(48000, 1, calloc, free);
    assert(g);
    OK(OS64_GRAPH_CREATE, 1, OS64_GRAPH_OSCILLATOR);
    OK(OS64_GRAPH_WAVE, 1);
    OK(OS64_GRAPH_CONNECT, 1, 0);
    if (mode == K_RATE_ONSET) {
        OK(OS64_GRAPH_RATE, 1, .param=1, .a=1);
        OK(OS64_GRAPH_AUTOMATE, 1, OS64_PARAM_SET, 1, 330, 91./48000);
    } else if (mode == NEGATIVE_STEP) {
        OK(OS64_GRAPH_AUTOMATE, 1, OS64_PARAM_SET, 1, -330, 0);
        OK(OS64_GRAPH_AUTOMATE, 1, OS64_PARAM_SET, 1, 880, 256./48000);
    } else if (mode == RAMP || mode == K_RATE_DETUNE) {
        OK(OS64_GRAPH_AUTOMATE, 1, OS64_PARAM_SET, 1, -330, 0);
        OK(OS64_GRAPH_AUTOMATE, 1, OS64_PARAM_LINEAR, 1, 880, 384./48000);
        OK(OS64_GRAPH_AUTOMATE, 1, OS64_PARAM_SET, 2, 1200, 160./48000);
        OK(OS64_GRAPH_AUTOMATE, 1, OS64_PARAM_LINEAR, 2, -600, 320./48000);
    }
    if (mode == K_RATE_DETUNE) OK(OS64_GRAPH_RATE, 1, .param=2, .a=1);
    if (mode == MODULATED) {
        OK(OS64_GRAPH_CREATE, 2, OS64_GRAPH_CONSTANT);
        OK(OS64_GRAPH_AUTOMATE, 2, OS64_PARAM_SET, 1, 123, 0);
        OK(OS64_GRAPH_CONNECT, 2, 1, 1);
        OK(OS64_GRAPH_START, 2, .a=148./48000);
        OK(OS64_GRAPH_STOP, 2, .a=271./48000);
    }
    OK(OS64_GRAPH_START, 1, .a=start/48000.);
    return g;
}

static void oscillator_gap(unsigned start, unsigned resume, enum pitch_case mode, bool late_start)
{
    os64_media_graph_t *g = oscillator(start, mode);
    float block[128], *out[] = {block}, expected[128];
    for (unsigned first = 0; first < resume + 128; first += 128) {
        os64_media_graph_render(g, first, out);
        for (unsigned i = 0; i < 128; ++i)
            if (first+i >= resume && first+i < resume+128) expected[first+i-resume] = block[i];
    }
    os64_media_graph_free(g);
    g = oscillator(start, mode);
    if (!late_start) os64_media_graph_render(g, 0, out);
    os64_media_graph_render(g, resume, out);
    for (unsigned i = 0; i < 128; ++i) assert(block[i] == expected[i]);
    if (mode == STEADY) {
        // The Float32 table increment at 440 Hz repeats its phase after
        // 2^34 frames. A long held note should still take one visit.
        uint64_t later = (UINT64_C(1) << 34) + resume;
        assert(os64_media_graph_render_step(g, later, out));
        for (unsigned i = 0; i < 128; ++i) assert(block[i] == expected[i]);
    }
    os64_media_graph_free(g);
}

// Use continuous rendering as the reference for a fixed graph. Dropping
// device output can change which frames are heard, but the surviving
// samples and the source's completion time must agree.
enum buffer_case { STEP, FREEZE, REVERSE, LINEAR, EXPONENTIAL, TARGET, CURVE,
                   RATE_INPUT, DETUNE_INPUT, RESAMPLED, COMPRESSED, BUFFER_CASES };

static os64_media_graph_t *buffer_graph(enum buffer_case mode, bool loop, bool bounded,
                                         const float **planes)
{
    os64_media_graph_t *g = os64_media_graph_new(48000, 1, calloc, free);
    assert(g);
    OK(OS64_GRAPH_CREATE, 1, OS64_GRAPH_BUFFER);
    OK(OS64_GRAPH_AUTOMATE, 1, OS64_PARAM_SET, 1, 1);
    switch (mode) {
    case STEP:
        OK(OS64_GRAPH_AUTOMATE, 1, OS64_PARAM_SET, 1, 2, 256./48000);
        break;
    case FREEZE:
        OK(OS64_GRAPH_AUTOMATE, 1, OS64_PARAM_SET, 1, 0, 129./48000);
        OK(OS64_GRAPH_AUTOMATE, 1, OS64_PARAM_SET, 1, 1, 511./48000);
        break;
    case REVERSE:
        OK(OS64_GRAPH_AUTOMATE, 1, OS64_PARAM_SET, 1, -.5, 255./48000);
        OK(OS64_GRAPH_AUTOMATE, 1, OS64_PARAM_SET, 1, 1, 512./48000);
        break;
    case LINEAR:
        OK(OS64_GRAPH_AUTOMATE, 1, OS64_PARAM_LINEAR, 1, 2, 512./48000);
        break;
    case EXPONENTIAL:
        OK(OS64_GRAPH_AUTOMATE, 1, OS64_PARAM_EXPONENTIAL, 1, .25, 512./48000);
        break;
    case TARGET:
        OK(OS64_GRAPH_AUTOMATE, 1, OS64_PARAM_TARGET, 2, 1200, 128./48000, 96./48000);
        break;
    case CURVE: {
        float curve[] = {0, 1200, -600, 0};
        OK(OS64_GRAPH_AUTOMATE, 1, OS64_PARAM_CURVE, 2, 0, 64./48000, 480./48000, curve, 4);
        break;
    }
    case RATE_INPUT:
    case DETUNE_INPUT:
        OK(OS64_GRAPH_CREATE, 2, OS64_GRAPH_CONSTANT);
        OK(OS64_GRAPH_CREATE, 3, OS64_GRAPH_GAIN);
        OK(OS64_GRAPH_AUTOMATE, 3, OS64_PARAM_SET, 1, mode == RATE_INPUT ? .5 : 1200);
        OK(OS64_GRAPH_CONNECT, 2, 3);
        OK(OS64_GRAPH_CONNECT, 3, 1, mode == RATE_INPUT ? 1 : 2);
        OK(OS64_GRAPH_START, 2, .a=124./48000);
        OK(OS64_GRAPH_STOP, 2, .a=370./48000);
        break;
    case RESAMPLED: break;
    case COMPRESSED:
        OK(OS64_GRAPH_CREATE, 2, OS64_GRAPH_COMPRESSOR);
        OK(OS64_GRAPH_CONNECT, 2, 0);
        break;
    default: abort();
    }
    OK(OS64_GRAPH_CONNECT, 1, mode == COMPRESSED ? 2 : 0);
    if (loop) OK(OS64_GRAPH_LOOP, 1, .a=1, .b=64./48000, .c=320./48000);
    OK(OS64_GRAPH_START, 1, .a=bounded ? (mode == COMPRESSED ? 291.5 : 91.5)/48000 : 0,
       .c=bounded ? 400./48000 : -1, .planes=planes, .channels=1, .length=1024,
       .rate=mode == RESAMPLED ? 44100 : 48000);
    return g;
}

static unsigned ended_by(os64_media_graph_t *g, unsigned limit)
{
    os64_media_graph_change_t e = {OS64_GRAPH_ENDED, 1};
    unsigned low = 0, high = limit + 1;
    while (low < high) {
        unsigned mid = (low + high) / 2;
        assert(os64_media_graph_edit(g, &e, (mid + .25)/48000) == OS64_GRAPH_OK);
        if (e.result) high = mid;
        else low = mid + 1;
    }
    return low;
}

static float reduction(os64_media_graph_t *g)
{
    os64_media_graph_change_t meter = {OS64_GRAPH_REDUCTION, 2};
    assert(os64_media_graph_edit(g, &meter, 0) == OS64_GRAPH_OK);
    return meter.result;
}

static void buffer_gaps(void)
{
    enum { Q = OS64_GRAPH_FRAMES, BLOCKS = 10 };
    float pcm[1024], expected[BLOCKS][Q], block[Q], *out[] = {block};
    const float *in[] = {pcm};
    unsigned errors = 0, trials = 0;
    for (unsigned mode = 0; mode < BUFFER_CASES; ++mode)
    for (unsigned loop = 0; loop <= 1; ++loop)
    for (unsigned bounded = 0; bounded <= 1; ++bounded) {
        for (unsigned i = 0; i < 1024; ++i) pcm[i] = mode == COMPRESSED ? i / 1024.f : i;
        os64_media_graph_t *g = buffer_graph(mode, loop, bounded, in);
        unsigned end[BLOCKS];
        float meter[BLOCKS] = {0};
        uint64_t due[BLOCKS];
        bool audible[BLOCKS];
        for (unsigned q = 0; q < BLOCKS; ++q) {
            float *ref[] = {expected[q]};
            os64_media_graph_render(g, q*Q, ref);
            end[q] = ended_by(g, (q+1)*Q);
            if (mode == COMPRESSED) meter[q] = reduction(g);
            due[q] = os64_media_graph_due(g, (q+1)*Q, &audible[q]);
        }
        if (mode == STEP && !bounded) assert(expected[2][0] == 256);
        os64_media_graph_free(g);
        // Try every contiguous gap that leaves two or more blocks to
        // check. Include a late first render and gaps after playback began.
        unsigned before = errors;
        for (unsigned resume = 1; resume < BLOCKS-1; ++resume)
        for (unsigned missed = 1; missed <= resume; ++missed) {
            unsigned skip = resume - missed;
            ++trials;
            g = buffer_graph(mode, loop, bounded, in);
            for (unsigned q = 0; q < skip; ++q) os64_media_graph_render(g, q*Q, out);
            for (unsigned q = resume; q < BLOCKS; ++q) {
                unsigned yields = 0;
                block[0] = -1;
                while (!os64_media_graph_render_step(g, q*Q, out)) {
                    ++yields;
                    assert(yields <= missed && block[0] == -1);
                }
                bool active;
                uint64_t next = os64_media_graph_due(g, (q+1)*Q, &active);
                unsigned ended = ended_by(g, (q+1)*Q);
                unsigned i = 0;
                while (i < Q && fabs(block[i] - expected[q][i]) <= 1e-5) ++i;
                float db = mode == COMPRESSED ? reduction(g) : 0;
                if (i == Q && ended == end[q] && next == due[q] && active == audible[q] &&
                    fabs(db - meter[q]) <= 1e-4) continue;
                if (errors++ == before) {
                    fprintf(stderr, "mode %u loop %u bounded %u gap [%u,%u) block %u",
                            mode, loop, bounded, skip*Q, resume*Q, q);
                    if (i < Q) fprintf(stderr, " frame %u got %g expected %g", q*Q+i, block[i], expected[q][i]);
                    if (ended != end[q]) fprintf(stderr, " ended %u expected %u", ended, end[q]);
                    if (next != due[q] || active != audible[q]) fprintf(stderr, " scheduling mismatch");
                    if (db != meter[q]) fprintf(stderr, " meter %g expected %g", db, meter[q]);
                    fputc('\n', stderr);
                }
                break;
            }
            os64_media_graph_free(g);
        }
    }
    fprintf(stderr, "Web Audio late wakes: %u mismatches in %u trials\n", errors, trials);
    assert(!errors);
}

static unsigned allocations, fail_at, outstanding;
static void *limited(size_t n, size_t size)
{
    if (++allocations == fail_at) return NULL;
    void *p = calloc(n, size);
    if (p) ++outstanding;
    return p;
}
static void counted_free(void *p)
{
    assert(p && outstanding);
    --outstanding;
    free(p);
}

static void construction(void)
{
    os64_media_graph_t *g = os64_media_graph_new(48000, 1, limited, counted_free);
    assert(g && outstanding == 2);
    os64_media_graph_init_t init = {.channels=2, .mode=1, .specified=31};
    // Node, state and each of the five automation lists.
    for (unsigned i = 1; i <= 7; ++i) {
        fail_at = allocations + i;
        assert(EDIT(OS64_GRAPH_CREATE, 1, OS64_GRAPH_COMPRESSOR, .init=&init) == OS64_GRAPH_NOMEM);
        assert(outstanding == 2);
    }
    fail_at = allocations + 4;
    assert(EDIT(OS64_GRAPH_CREATE, 1, OS64_GRAPH_OSCILLATOR, .init=&init) == OS64_GRAPH_NOMEM);
    assert(outstanding == 2);
    OK(OS64_GRAPH_CREATE, 1, OS64_GRAPH_COMPRESSOR, .init=&init);
    OK(OS64_GRAPH_RELEASE, 1);
    assert(outstanding == 2);
    os64_media_graph_free(g);
    assert(!outstanding);
}

static unsigned collect_graph(os64_media_graph_t *g, os64_media_graph_sweep_t *w)
{
    OK(OS64_GRAPH_SWEEP, .sweep=w);
    unsigned count = w->count;
    os64_media_graph_dispose(g,w);
    return count;
}

static void branches(void)
{
    os64_media_graph_t *g = os64_media_graph_new(48000, 2, limited, counted_free);
    os64_media_graph_sweep_t w = {0};
    os64_media_graph_init_t init = {.channels=2};
    for (unsigned i=1; i<=7; ++i) {
        init.slot=i;
        OK(OS64_GRAPH_CREATE, 100+i, i<3 ? OS64_GRAPH_CONSTANT : OS64_GRAPH_GAIN, .init=&init);
    }
    OK(OS64_GRAPH_CONNECT, 101, 104);
    OK(OS64_GRAPH_CONNECT, 102, 104);
    OK(OS64_GRAPH_CONNECT, 104, 105, 1);
    OK(OS64_GRAPH_CONNECT, 104, 0);
    OK(OS64_GRAPH_CONNECT, 106, 107);
    OK(OS64_GRAPH_CONNECT, 107, 106);
    OK(OS64_GRAPH_CONNECT, 107, 0);
    OK(OS64_GRAPH_START, 101);
    OK(OS64_GRAPH_STOP, 101, .a=1./48000);
    w.hold[2] = true;
    assert(collect_graph(g,&w)==3 && w.retired[3] && w.retired[6] && w.retired[7]);
    float a[128], b[128], *out[]={a,b};
    os64_media_graph_render(g,0,out);
    assert(a[0]==1 && b[0]==1);
    OK(OS64_GRAPH_RELEASE, 101);
    assert(collect_graph(g,&w)==0);
    OK(OS64_GRAPH_START, 102, .a=256./48000);
    w.hold[2]=false;
    assert(collect_graph(g,&w)==0);
    os64_media_graph_render(g,256,out);
    assert(a[0]==1 && b[0]==1);
    OK(OS64_GRAPH_DISCONNECT, 102, 104);
    assert(collect_graph(g,&w)==2 && w.retired[4] && w.retired[5]);
    os64_media_graph_free(g);
    assert(!outstanding);
}

static void tail_samples(float *pcm, bool collect, unsigned width)
{
    os64_media_graph_t *g = os64_media_graph_new(48000, 2, limited, counted_free);
    os64_media_graph_sweep_t w = {0};
    os64_media_graph_init_t init = {.channels=2, .mode=1};
    float a[128]={.125f}, b[128]={-.25f};
    const float *in[]={a,b};
    for (unsigned i=1; i<=3; ++i) {
        init.slot=i;
        OK(OS64_GRAPH_CREATE, i, i==1 ? OS64_GRAPH_BUFFER : OS64_GRAPH_COMPRESSOR, .init=&init);
    }
    OK(OS64_GRAPH_CONNECT, 1, 2);
    OK(OS64_GRAPH_CONNECT, 2, 3);
    OK(OS64_GRAPH_CONNECT, 3, 0);
    OK(OS64_GRAPH_START, 1, .c=-1, .planes=in, .channels=width, .length=1, .rate=48000);
    for (unsigned q=0; q<6; ++q) {
        float *out[]={pcm+q*256,pcm+q*256+128};
        os64_media_graph_render(g,q*128,out);
        if (!q) OK(OS64_GRAPH_RELEASE, 1);
        if (collect) collect_graph(g,&w);
    }
    assert(pcm[4*256+64]>0 && (width==1 ? pcm[4*256+192]>0 : pcm[4*256+192]<0));
    if (collect) assert(outstanding==2);
    os64_media_graph_free(g);
    assert(!outstanding);
}

static void tails(void)
{
    float a[1536], b[1536];
    for (unsigned width=1; width<=2; ++width) {
        tail_samples(a,false,width);
        tail_samples(b,true,width);
        for (unsigned i=0; i<1536; ++i) assert(a[i]==b[i]);
    }
}

static void moved_loop(double rate, unsigned offset, unsigned lo, unsigned hi,
                       unsigned next_lo, unsigned next_hi, unsigned expected)
{
    os64_media_graph_t *g = os64_media_graph_new(48000, 1, calloc, free);
    float data[1024], block[128], *out[] = {block};
    for (unsigned i = 0; i < 1024; ++i) data[i] = i;
    const float *planes[] = {data};
    OK(OS64_GRAPH_CREATE, 1, OS64_GRAPH_BUFFER);
    OK(OS64_GRAPH_CONNECT, 1, 0);
    OK(OS64_GRAPH_AUTOMATE, 1, OS64_PARAM_SET, 1, rate);
    OK(OS64_GRAPH_LOOP, 1, .a=1, .b=lo/48000., .c=hi/48000.);
    OK(OS64_GRAPH_START, 1, .b=offset/48000., .c=-1, .planes=planes, .channels=1, .length=1024, .rate=48000);
    os64_media_graph_render(g, 0, out);
    OK(OS64_GRAPH_LOOP, 1, .a=1, .b=next_lo/48000., .c=next_hi/48000.);
    os64_media_graph_render(g, 128, out);
    for (unsigned i = 0; i < 128; ++i) assert(block[i] == expected + rate*i);
    os64_media_graph_free(g);
}

// Disable at a reverse seam where the next unwrapped position is -1.
// The bounded source must finish instead of retaining an invalid offset.
static void disable_at_seam(void)
{
    os64_media_graph_t *g = os64_media_graph_new(48000, 1, calloc, free);
    float pcm[128] = {1}, block[128], *out[] = {block};
    const float *planes[] = {pcm};
    OK(OS64_GRAPH_CREATE, 1, OS64_GRAPH_BUFFER);
    OK(OS64_GRAPH_CONNECT, 1, 0);
    OK(OS64_GRAPH_AUTOMATE, 1, OS64_PARAM_SET, 1, -1);
    OK(OS64_GRAPH_LOOP, 1, .a=1);
    OK(OS64_GRAPH_START, 1, .b=127./48000, .c=1, .planes=planes, .channels=1, .length=128, .rate=48000);
    os64_media_graph_render(g, 0, out);
    assert(block[127] == 1);
    OK(OS64_GRAPH_LOOP, 1, .a=0);
    os64_media_graph_render(g, 128, out);
    assert(ended_by(g, 256) == 128);
    for (unsigned i = 0; i < 128; ++i) assert(block[i] == 0);
    os64_media_graph_free(g);
}

static void fractional_oscillator(float frequency, unsigned first)
{
    os64_media_graph_t *g = os64_media_graph_new(48000, 1, calloc, free);
    float block[128], *out[] = {block};
    OK(OS64_GRAPH_CREATE, 1, OS64_GRAPH_OSCILLATOR);
    OK(OS64_GRAPH_WAVE, 1);
    OK(OS64_GRAPH_CONNECT, 1, 0);
    OK(OS64_GRAPH_AUTOMATE, 1, OS64_PARAM_SET, 1, frequency);
    OK(OS64_GRAPH_START, 1, .a=.5/48000);
    for (unsigned q = 0; q < 2; ++q) {
        os64_media_graph_render(g, first, out);
        for (unsigned i = 0; i < 128; ++i) {
            double angle = (first+i-.5) * frequency * (2*acos(-1.)/48000);
            assert(fabs(block[i] - (first+i ? sin(angle) : 0)) < 1e-5);
        }
        first += 128;
    }
    os64_media_graph_free(g);
}

// A silent stereo input changes the layout for one block. Through a
// discrete output, the second channel is present just for the delayed
// stereo interval. A speaker output duplicates mono on both sides of it.
static void compressor_layout(bool discrete, unsigned stages, unsigned rate)
{
    os64_media_graph_t *g = os64_media_graph_new(rate, 2, calloc, free);
    float zero[128] = {0}, left[128], right[128], *out[] = {left, right};
    const float *planes[] = {zero, zero};
    OK(OS64_GRAPH_CREATE, 1, OS64_GRAPH_CONSTANT);
    OK(OS64_GRAPH_START, 1);
    OK(OS64_GRAPH_CREATE, 2, OS64_GRAPH_BUFFER);
    OK(OS64_GRAPH_START, 2, .a=512./rate, .c=-1, .planes=planes, .channels=2, .length=128, .rate=rate);
    for (unsigned i = 0; i < stages; ++i) {
        OK(OS64_GRAPH_CREATE, 3+2*i, OS64_GRAPH_COMPRESSOR);
        OK(OS64_GRAPH_CREATE, 4+2*i, OS64_GRAPH_GAIN);
        OK(OS64_GRAPH_CONNECT, 3+2*i, 4+2*i);
        if (i) OK(OS64_GRAPH_CONNECT, 2+2*i, 3+2*i);
    }
    OK(OS64_GRAPH_CONNECT, 1, 3);
    OK(OS64_GRAPH_CONNECT, 2, 3);
    OK(OS64_GRAPH_CONNECT, 2+2*stages, 0);
    OK(OS64_GRAPH_CHANNELS, 0, .a=2, .b=2, .c=discrete);
    for (unsigned first = 0; first < 1536; first += 128) {
        os64_media_graph_render(g, first, out);
        for (unsigned i = 0; i < 128; ++i) {
            int input = (int)(first + i) - (int)(.006*rate)*(int)stages;
            if (input >= 0) assert(left[i] > 0);
            bool stereo = input >= 512 && input < 640;
            assert(right[i] == (discrete && !stereo ? 0 : left[i]));
        }
    }
    os64_media_graph_free(g);
}

int main(void)
{
    moved_loop(1, 128, 128, 512, 384, 512, 384);
    moved_loop(-1, 511, 128, 512, 128, 256, 255);
    moved_loop(1, 0, 384, 512, 512, 768, 128);
    moved_loop(-1, 895, 128, 512, 128, 384, 767);
    moved_loop(1, 384, 128, 512, 384, 768, 512);
    disable_at_seam();
    fractional_oscillator(12000, 0);
    fractional_oscillator(-12000, 384);
    for (unsigned i = 1; i <= 2; ++i) {
        compressor_layout(false, i, 48000);
        compressor_layout(true, i, 48000);
        compressor_layout(false, i, 44100);
        compressor_layout(true, i, 44100);
    }
    construction();
    branches();
    tails();
    automation();
    graph();
    buffer_and_gain();
    looping();
    loop_offset(1, 768, 0, 0, 128, 129, 130);
    loop_offset(-1, 64, 0, 0, 128, 511, 510);
    loop_offset(0, 768, 0, 0, 128, 128, 128);
    loop_offset(-1, 768, 0, 0, 768, 767, 766);
    loop_offset(1, 768, 127.5, 128, 128.5, 129.5, 130.5);
    loop_offset(1, 768, 127, 128, 129, 130, 0);
    loop_offset(-1, 128, 127.5, 128, 319.5, 510.5, 509.5);
    bounded_loop(1,256);
    bounded_loop(.5,512);
    buffer_gaps();
    idle_release();
    oscillator_gap(0, 256, STEADY, false);
    oscillator_gap(167, 293, STEADY, true);
    oscillator_gap(0, 256, NEGATIVE_STEP, false);
    oscillator_gap(165, 411, RAMP, true);
    oscillator_gap(0, 384, K_RATE_DETUNE, false);
    oscillator_gap(0, 293, MODULATED, false);
    oscillator_gap(101, 256, K_RATE_ONSET, true);
    puts("Web Audio graph checks passed");
}
