// test_png_told_host.c: libpng's door for a web page's pictures
// (os64_png_decode_told), on the host under the sanitizers. Driven by
// test_png_told_host.py, whose model says what each answer should be.
//
//   dump FILE...   one line a file: the plain door's status, the told door's,
//                  its word, the header it read, the rows, the pixels as RGBA
//   sweep FILE...  every cut of the file and every byte of it changed: any
//                  answer is allowed, but not a read past the bytes (each run
//                  is given a block of exactly its length), a leak, pixels
//                  beside a refusal, a refusal without a word, a picture that
//                  shows what the memory held before, or one the plain door
//                  shows and this one shows otherwise
//   refuse FILE    every allocation refused in turn: NO_MEMORY and no leak
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "png/png.h"

static size_t s_live, s_calls, s_fail_at;
static int s_held = 0x5a;       // what every byte of new memory holds

void *os64_malloc(size_t n)
{
    if (++s_calls == s_fail_at)
        return NULL;
    void *p = malloc(n);
    s_live += p != NULL;
    if (p != NULL)
        memset(p, s_held, n);
    return p;
}
void os64_free(void *p)
{
    s_live -= p != NULL;
    free(p);
}
void *os64_memset(void *p, int v, size_t n) { return memset(p, v, n); }

static uint8_t *slurp(const char *name, size_t *length)
{
    FILE *f = fopen(name, "rb");
    if (f == NULL) {
        perror(name);
        exit(2);
    }
    fseek(f, 0, SEEK_END);
    *length = (size_t)ftell(f);
    rewind(f);
    uint8_t *bytes = malloc(*length + 1);
    if (fread(bytes, 1, *length, f) != *length)
        exit(2);
    fclose(f);
    return bytes;
}

static void fail(const char *name, const char *what, size_t at)
{
    fprintf(stderr, "FAIL: %s: %s (at %zu)\n", name, what, at);
    exit(1);
}

static void dump(const char *name)
{
    size_t length;
    uint8_t *bytes = slurp(name, &length);
    os64_png_image_t image;
    os64_png_status_t plain = os64_png_decode(bytes, length, 0, &image);
    os64_png_free(&image);
    os64_png_told_t t;
    s_calls = 0;
    os64_png_status_t status = os64_png_decode_told(bytes, length, 0, &image, &t);
    size_t calls = s_calls;
    printf("%s\t%s\t%s\t%s\t", name, os64_png_status_name(plain), os64_png_status_name(status), t.why ? t.why : "");
    if (t.header)
        printf("%ux%u %u %u %d", t.width, t.height, t.bit_depth, t.color_type, t.interlaced);
    printf("\t%u/%u\t%zu\t%ux%u ", t.rows_shown, t.rows, calls, image.width, image.height);
    for (size_t i = 0; i < (size_t)image.width * image.height; i++) {
        uint32_t p = image.pixels[i];
        printf("%02x%02x%02x%02x", p >> 16 & 255, p >> 8 & 255, p & 255, p >> 24);
    }
    putchar('\n');
    os64_png_free(&image);
    free(bytes);
}

static void once(const char *name, const uint8_t *bytes, size_t length, size_t at)
{
    uint8_t *exact = malloc(length ? length : 1);
    memcpy(exact, bytes, length);
    os64_png_image_t plain, image;
    os64_png_told_t t;
    // A cap, so that a changed size costs the sweep no time.
    os64_png_status_t was = os64_png_decode(exact, length, 1u << 18, &plain);
    os64_png_status_t status = os64_png_decode_told(exact, length, 1u << 18, &image, &t);
    size_t pixels = (size_t)image.width * image.height;
    if (status != OS64_PNG_OK) {
        if (image.pixels != NULL || pixels != 0)
            fail(name, "a refusal left a picture behind", at);
        if (t.why == NULL)
            fail(name, "a refusal without a word", at);
        if (was == OS64_PNG_OK && strcmp(t.why, "animation") != 0)
            fail(name, "refused a picture the plain door shows", at);
    } else {
        // Decoded again into memory that held something else: a pixel nobody
        // wrote is one that differs.
        os64_png_image_t again;
        s_held ^= 0xff;
        if (os64_png_decode_told(exact, length, 1u << 18, &again, NULL) != OS64_PNG_OK ||
            memcmp(image.pixels, again.pixels, pixels * 4) != 0)
            fail(name, "a pixel that nobody wrote", at);
        os64_png_free(&again);
        if (t.rows_shown > t.rows || (t.why == NULL) != (t.rows_shown == t.rows))
            fail(name, "the word and the rows disagree", at);
        if (was == OS64_PNG_OK && (t.why != NULL || image.width != plain.width || image.height != plain.height ||
                                   memcmp(image.pixels, plain.pixels, pixels * 4) != 0))
            fail(name, "not the picture the plain door shows", at);
    }
    os64_png_free(&plain);
    os64_png_free(&image);
    if (s_live != 0)
        fail(name, "memory not given back", at);
    free(exact);
}

static size_t sweep(const char *name)
{
    static const uint8_t flips[] = {0x80, 0x01, 0x20, 0xff};
    size_t length, runs = 0;
    uint8_t *bytes = slurp(name, &length);
    for (size_t n = 0; n <= length; n++, runs++)
        once(name, bytes, n, n);
    for (size_t i = 0; i < length; i++)
        for (size_t f = 0; f < sizeof(flips); f++, runs++) {
            bytes[i] ^= flips[f];
            once(name, bytes, length, i);
            bytes[i] ^= flips[f];
        }
    free(bytes);
    return runs;
}

static void refuse(const char *name)
{
    size_t length;
    uint8_t *bytes = slurp(name, &length);
    os64_png_image_t image;
    os64_png_told_t t;
    for (size_t at = 1;; at++) {
        s_calls = 0;
        s_fail_at = at;
        os64_png_status_t status = os64_png_decode_told(bytes, length, 0, &image, &t);
        os64_png_free(&image);
        if (s_live != 0)
            fail(name, "memory not given back", at);
        if (s_calls < at) {
            printf("%zu allocations, each refused in turn\n", at - 1);
            break;
        }
        if (status != OS64_PNG_NO_MEMORY || t.why == NULL || strcmp(t.why, "memory") != 0)
            fail(name, "a refused allocation is not NO_MEMORY", at);
    }
    free(bytes);
}

int main(int argc, char **argv)
{
    if (argc < 3)
        return 2;
    size_t runs = 0;
    for (int i = 2; i < argc; i++) {
        if (strcmp(argv[1], "dump") == 0)
            dump(argv[i]);
        else if (strcmp(argv[1], "sweep") == 0)
            runs += sweep(argv[i]);
        else
            refuse(argv[i]);
    }
    if (runs != 0)
        printf("%zu runs\n", runs);
    // The door's own refusals of its arguments, and a caller that wants no words.
    os64_png_image_t image = {1, 1, (uint32_t *)&image};
    if (os64_png_decode_told(NULL, 0, 0, &image, NULL) != OS64_PNG_BAD_ARGUMENT || image.pixels != NULL ||
        os64_png_decode_told((const uint8_t *)"", 0, 0, NULL, NULL) != OS64_PNG_BAD_ARGUMENT ||
        os64_png_decode_told((const uint8_t *)"", 0, 0, &image, NULL) != OS64_PNG_NOT_PNG)
        fail("arguments", "not refused as such", 0);
    return 0;
}
