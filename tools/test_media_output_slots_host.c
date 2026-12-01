// Drive the output thread's membership round with preloaded, clocked sounds.
// No threads run here; an attempt to wait on a held lock fails the test.
#include <assert.h>
#include <stdio.h>
#include "../userland/libmedia/media_output.c"

void os64_yield(void) { assert(0 && "contended voice lock"); }

int main(void)
{
    enum { COUNT = 58, LIMIT = OS64_MEDIA_OUTPUT_VOICES };
    static os64_media_output_voice_t voices[COUNT];
    static os64_media_queue_t queues[COUNT];
    static os64_media_clock_t clocks[COUNT];
    static os64_lock_t locks[COUNT];
    os64_media_output_t output = {0};
    round_t members[LIMIT];
    for (unsigned i = 0; i < COUNT; i++) {
        voices[i].queue = &queues[i];
        voices[i].clock = &clocks[i];
        voices[i].lock = &locks[i];
        voices[i].wants = true;
        voices[i].priv.next = output.voices;
        output.voices = &voices[i];
    }
    assert(members_locked(&output, members) == LIMIT);
    assert(!voices[0].priv.mixed);
    // Make the first clip buffer while the other slots hold preloads. Then
    // keep it playing as its three overlapping copies ask for their starts.
    voices[0].starting = true;
    assert(members_locked(&output, members) == LIMIT && voices[0].priv.mixed);
    voices[0].starting = false;
    voices[0].runs = true;
    for (unsigned i = 1; i < 4; i++) voices[i].starting = true;
    assert(members_locked(&output, members) == LIMIT);
    for (unsigned i = 0; i < 4; i++) assert(voices[i].priv.mixed);
    // With a full active mix, a further start waits until someone pauses.
    for (unsigned i = 0; i < LIMIT; i++) members[i].v->runs = true;
    voices[4].starting = true;
    assert(members_locked(&output, members) == LIMIT && !voices[4].priv.mixed);
    voices[0].runs = false;
    assert(members_locked(&output, members) == LIMIT && voices[4].priv.mixed && !voices[0].priv.mixed);
    puts("PASS buffered starts, overlapping voices and a full active mix with 58 preloads");
}
