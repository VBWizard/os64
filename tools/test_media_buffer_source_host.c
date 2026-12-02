#include <stdio.h>
#include <stdlib.h>
#include "buffer_source_checks.h"

#define CHECK(expr) do { if (!(expr)) { fprintf(stderr, "failed at line %d: %s\n", __LINE__, #expr); exit(1); } } while (0)

int main(void)
{
    float left[] = {2, 4, 6, 8}, right[] = {1, 3, 5, 7};
    const float *pcm[] = {left, right};
    float a[12] = {0}, b[12] = {0};
    float *out[] = {a, b};
    os64_media_buffer_source_t voice;
    CHECK(!os64_media_buffer_source_init(&voice, pcm, 2, 4, NAN, 48000, 3, 0));
    CHECK(os64_media_buffer_source_init(&voice, pcm, 2, 4, 24000, 48000, 3, .5));
    CHECK(os64_media_buffer_source_render(&voice, 0, 10, 1, 1200, out) == 1);
    CHECK(voice.ended_frame == 7 && a[2] == 0 && a[3] == 3 && b[3] == 2);
    CHECK(a[5] == 7 && b[5] == 6 && a[6] == 4 && b[6] == 3.5 && a[7] == 0);

    CHECK(os64_media_buffer_source_init(&voice, pcm, 2, 4, 48000, 48000, 0, 4));
    float *reverse[] = {a, b};
    CHECK(os64_media_buffer_source_render(&voice, 0, 3, -1, 0, reverse) == 0);
    CHECK(a[0] == 0 && a[1] == 8 && a[2] == 6);
    CHECK(os64_media_buffer_source_render(&voice, 3, 20, 0, 0, NULL) == 0);
    CHECK(os64_media_buffer_source_render(&voice, 23, 2, -1, 0, NULL) == 1);
    CHECK(voice.ended_frame == 25);

    CHECK(os64_media_buffer_source_init(&voice, pcm, 2, 4, 48000, 48000, 50, 0));
    os64_media_buffer_source_stop(&voice, 20);
    os64_media_buffer_source_stop(&voice, 30);
    CHECK(os64_media_buffer_source_render(&voice, 0, 29, 1, 0, NULL) == 0);
    CHECK(os64_media_buffer_source_render(&voice, 29, 1, 1, 0, NULL) == 1 && voice.ended_frame == 30);
    CHECK(os64_media_buffer_source_init(&voice, pcm, 2, 4, 48000, 48000, 50, 0));
    CHECK(os64_media_buffer_source_render(&voice, 1000000000, 128, 1, 0, NULL) == 1 && voice.ended_frame == 54);

    CHECK(os64_media_buffer_source_init(&voice, pcm, 2, 4, 48000, 48000, 0, 1));
    float *bad[] = {a, NULL};
    CHECK(os64_media_buffer_source_render(&voice, 0, 1, 1, 0, bad) == -1);
    CHECK(os64_media_buffer_source_render(&voice, 0, 1, 1, NAN, out) == -1);
    CHECK(os64_media_buffer_source_render(&voice, UINT64_MAX, 1, 1, 0, NULL) == -1);
    CHECK(os64_media_buffer_source_render(&voice, 0, 1, 1, 0, NULL) == 0);
    CHECK(os64_media_buffer_source_render(&voice, 2, 1, 1, 0, NULL) == -1);
    CHECK(os64_media_buffer_source_render(&voice, 1, 127, 1, 0, NULL) == 1 && voice.ended_frame == 3);

    CHECK(os64_media_buffer_source_init(&voice, pcm, 2, 4, 44100, 48000, 100, 0));
    CHECK(os64_media_buffer_source_render(&voice, 100, 2, .5, 0, NULL) == 0);
    os64_media_buffer_source_stop(&voice, 99);
    CHECK(os64_media_buffer_source_render(&voice, 102, 1, .5, 0, NULL) == 1);
    CHECK(voice.ended_frame == 102 && voice.planes == NULL);

    static float clip[SOURCE_CLIP];
    for (unsigned i = 0; i < SOURCE_CLIP; ++i) clip[i] = (float)((int)(i % 93) - 46) / 64;
    CHECK(source_pairs(clip) == 0);
    puts("PASS: source boundaries, rate changes, 360 paired starts and all mixed samples");
    return 0;
}
