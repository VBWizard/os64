// What a decode holds, against what os64_image_decode_memory said it would:
// the production decoders over an allocator that counts. Each file is given
// as a word and a path (test_image_memory_host.py makes them):
//
//   whole     decodes within the figure, and one byte less is refused before
//             anything of the picture's size is allocated
//   exact     the same, where the figure is the peak and not over it
//   part      its pixels break off; what came is drawn within the figure
//   lies      the header is taken and the rest is not: no picture, and never
//             more than the figure on the way to finding out
//   wants     the same, and what stops it is the figure
//   refused   by its header, with nothing of the picture's size allocated
//   under     a header within the format's limits, its figure alone asked
//
// A figure is also held to the peak from above, so one cannot be made safe by
// being made useless.
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "image/image.h"
#include "os64/slurp.h"

typedef union { size_t size; max_align_t alignment; } block_t;
static size_t s_held, s_peak;

void *os64_malloc(size_t n)
{
    block_t *b = malloc(sizeof(*b) + n);
    if (b == NULL) return NULL;
    b->size = n;
    s_held += n;
    if (s_held > s_peak) s_peak = s_held;
    return b + 1;
}
void os64_free(void *p)
{
    if (p == NULL) return;
    block_t *b = (block_t *)p - 1;
    assert(s_held >= b->size);
    s_held -= b->size;
    free(b);
}
int os64_memcmp(const void *a, const void *b, size_t n) { return memcmp(a, b, n); }
void *os64_memcpy(void *d, const void *s, size_t n) { return memcpy(d, s, n); }
void *os64_memmove(void *d, const void *s, size_t n) { return memmove(d, s, n); }
void *os64_memset(void *d, int c, size_t n) { return memset(d, c, n); }
int64_t os64_sleep(uint64_t ms) { (void)ms; abort(); }
os64_slurp_status_t os64_slurp(const char *p, size_t c, uint8_t **o, size_t *n)
{ (void)p; (void)c; (void)o; (void)n; abort(); }

// What reading a header may take: libjpeg's state, tables and markers.
#define HEADER_STATE (64u * 1024u)
// The rows, tables and state a figure allows beyond a small picture's own.
#define SLACK (2u * 1024u * 1024u)

static int s_failed, s_asked;
static void ok(bool good, const char *path, const char *what)
{
    s_asked++;
    if (good) return;
    const char *name = strrchr(path, '/');
    printf("FAIL %s: %s\n", name != NULL ? name + 1 : path, what);
    s_failed++;
}

static os64_image_status_t within(const uint8_t *data, size_t len, size_t memory, os64_image_told_t *told)
{
    os64_image_t image;
    s_peak = s_held;
    os64_image_status_t status = os64_image_decode_within(data, len, memory, &image, told);
    assert((status == OS64_IMAGE_OK) == (image.pixels != NULL));
    os64_image_free(&image);
    assert(s_held == 0);
    return status;
}

static void file(const char *kind, const char *path)
{
    FILE *f = fopen(path, "rb");
    assert(f != NULL && fseek(f, 0, SEEK_END) == 0);
    size_t len = (size_t)ftell(f);
    rewind(f);
    uint8_t *data = malloc(len != 0 ? len : 1);
    assert(data != NULL && fread(data, 1, len, f) == len);
    fclose(f);

    bool whole = !strcmp(kind, "whole") || !strcmp(kind, "exact");
    size_t memory = 1;
    s_peak = 0;
    os64_image_status_t status = os64_image_decode_memory(data, len, &memory);
    ok(s_held == 0 && s_peak <= HEADER_STATE, path, "asking takes no picture's memory");
    os64_image_told_t told;
    if (!strcmp(kind, "refused")) {
        ok(status != OS64_IMAGE_OK && memory == 0, path, "refused by its header");
        ok(within(data, len, SIZE_MAX, &told) == status, path, "and by the decode with the same word");
        ok(s_peak <= HEADER_STATE, path, "before the picture is allocated");
        free(data);
        return;
    }
    ok(status == OS64_IMAGE_OK && memory != 0, path, "its header has a figure");
    printf("%-34s %-8s input %9zu  figure %10zu", strrchr(path, '/') + 1, kind, len, memory);
    if (!strcmp(kind, "under") || status != OS64_IMAGE_OK) {
        printf("\n");
        free(data);
        return;
    }
    status = within(data, len, memory, &told);
    os64_image_status_t over = status;
    size_t peak = s_peak;
    printf("  peak %10zu\n", peak);
    ok(peak <= memory, path, "the decode stays within the figure");
    if (whole || !strcmp(kind, "part")) ok(status == OS64_IMAGE_OK, path, "it is a picture");
    else ok(status != OS64_IMAGE_OK, path, "it is no picture");
    if (whole) ok(told.why == NULL, path, "a whole one");
    if (!strcmp(kind, "part")) ok(told.why != NULL, path, "that breaks off");
    if (!strcmp(kind, "exact")) ok(peak == memory, path, "the figure is the peak");
    ok(within(data, len, memory - 1, &told) == OS64_IMAGE_LIMIT, path, "one byte less is refused");
    ok(s_peak <= HEADER_STATE, path, "before the picture is allocated");
    if (!strcmp(kind, "wants")) ok(over == OS64_IMAGE_LIMIT, path, "refused for its memory");
    // Not WebP, whose tables are given room by the picture's area, and not
    // an ICO, which has one figure whatever it holds.
    if (whole && memcmp(data, "RIFF", 4) != 0 && data[0] != 0)
        ok(memory <= peak + peak / 4 + SLACK, path, "the figure is near the peak");
    free(data);
}

int main(int argc, char **argv)
{
    assert(argc % 2 == 1);
    for (int i = 1; i < argc; i += 2)
        file(argv[i], argv[i + 1]);
    printf("image memory: %d checks over %d files, %d failed\n", s_asked, argc / 2, s_failed);
    return s_failed != 0;
}
