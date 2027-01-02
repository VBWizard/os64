// test_ico_host.c: libimage's ICO decoder on the host, through the public
// image dispatcher, with the real libpng for the pictures that are PNGs.
//
//   show FILE [WANT]   the picture's size and four of its pixels, in the words
//                      of tools/ico_captures/chrome.txt, or `error` and which
//   hostile FILE       every prefix of the file, as it is and with a directory
//                      that says no sizes, and the file with each byte of its
//                      directory and first picture's header replaced: any
//                      answer is allowed, a read outside the file (the
//                      sanitizer's to say), a leak, pixels beside a refusal or
//                      an allocation past the cap is not
//   sweep FILE         every allocation refused in turn: the answer is NO_MEMORY
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "image/image.h"
#include "jpeg/jpeg.h"
#include "webp/webp.h"
#include "os64/slurp.h"

// What one decode may ask for at once: 1024 x 1024 pixels of four bytes.
#define LARGEST (4u * 1024u * 1024u)

static size_t s_live, s_calls, s_fail_at, s_largest;

void *os64_malloc(size_t n)
{
    s_calls++;
    if (n > s_largest)
        s_largest = n;
    if (s_fail_at != 0 && s_calls == s_fail_at)
        return NULL;
    void *p = malloc(n);
    if (p != NULL)
        s_live++;
    return p;
}
void os64_free(void *p)
{
    if (p == NULL)
        return;
    if (s_live == 0)
        abort();
    s_live--;
    free(p);
}
int os64_memcmp(const void *a, const void *b, size_t n) { return memcmp(a, b, n); }
void *os64_memcpy(void *d, const void *s, size_t n) { return memcpy(d, s, n); }
void *os64_memset(void *d, int c, size_t n) { return memset(d, c, n); }
void *os64_memmove(void *d, const void *s, size_t n) { return memmove(d, s, n); }

// The other formats' codecs: no file here is one of theirs.
os64_jpeg_status_t os64_jpeg_decode(const uint8_t *p, size_t n, uint64_t c, size_t m, os64_jpeg_image_t *o)
{ (void)p; (void)n; (void)c; (void)m; (void)o; abort(); }
os64_webp_status_t os64_webp_decode(const uint8_t *p, size_t n, uint64_t c, size_t m, os64_webp_image_t *o)
{ (void)p; (void)n; (void)c; (void)m; (void)o; abort(); }
os64_jpeg_status_t os64_jpeg_memory(const uint8_t *p, size_t n, uint64_t c, size_t *b)
{ (void)p; (void)n; (void)c; (void)b; abort(); }
os64_webp_status_t os64_webp_memory(const uint8_t *p, size_t n, uint64_t c, size_t *b)
{ (void)p; (void)n; (void)c; (void)b; abort(); }
os64_slurp_status_t os64_slurp(const char *p, size_t c, uint8_t **o, size_t *n)
{ (void)p; (void)c; (void)o; (void)n; abort(); }

static void die(const char *file, const char *what, size_t at)
{
    fprintf(stderr, "FAIL: %s: %s (at %zu)\n", file, what, at);
    exit(1);
}

// One decode of `len` bytes in a block of exactly that length, so a read past
// them is the sanitizer's to report, and the books after it. `page` takes a
// web page's door in place of the plain one.
static os64_image_status_t decode_by(bool page, const char *file, const uint8_t *bytes, size_t len, size_t at)
{
    uint8_t *exact = malloc(len != 0 ? len : 1);
    if (exact == NULL)
        abort();
    memcpy(exact, bytes, len);
    os64_image_t img;
    os64_image_told_t told;
    s_calls = s_largest = 0;
    os64_image_status_t status = page ? os64_image_decode_told(exact, len, 0, &img, &told)
                                      : os64_image_decode(exact, len, &img);
    if (page && (status == OS64_IMAGE_OK ? told.why != NULL && told.rows_shown >= told.rows
                                         : told.rows_shown != 0))
        die(file, "the rows told do not fit the answer", at);
    if (status == OS64_IMAGE_OK) {
        volatile uint32_t sum = 0;          // every pixel is there to read
        for (size_t i = 0; i < (size_t)img.width * img.height; i++)
            sum += img.pixels[i];
    } else if (img.pixels != NULL || img.width != 0 || img.height != 0) {
        die(file, "a refusal left a picture behind", at);
    }
    os64_image_free(&img);
    if (s_live != 0)
        die(file, "memory not given back", at);
    if (s_largest > LARGEST)
        die(file, "an allocation past the cap", at);
    free(exact);
    return status;
}

// Both doors. What the plain one shows, a page is shown.
static os64_image_status_t decode(const char *file, const uint8_t *bytes, size_t len, size_t at)
{
    os64_image_status_t page = decode_by(true, file, bytes, len, at);
    os64_image_status_t status = decode_by(false, file, bytes, len, at);
    if (status == OS64_IMAGE_OK && page != OS64_IMAGE_OK)
        die(file, "a page is refused what the plain door shows", at);
    return status;
}

// A canvas keeps colours multiplied by their alpha, which is how the captured
// values were read: the same rounding here.
static void pixel(const char *name, uint32_t argb)
{
    unsigned a = argb >> 24, c[3] = {argb >> 16 & 255, argb >> 8 & 255, argb & 255};
    for (int i = 0; i < 3; i++) {
        unsigned kept = (c[i] * a + 127) / 255;
        c[i] = a != 0 ? (kept * 255 + a / 2) / a : 0;
    }
    printf(" | %s %u,%u,%u,%u", name, c[0], c[1], c[2], a);
}

static int show(bool page, const uint8_t *bytes, size_t len, uint32_t want)
{
    os64_image_t img;
    os64_image_told_t told = {0};
    os64_image_status_t status = page ? os64_image_decode_told(bytes, len, want, &img, &told)
                                      : os64_image_decode_near(bytes, len, want, &img);
    if (status != OS64_IMAGE_OK) {
        printf("error (%s%s%s)\n", os64_image_status_name(status), told.why ? ": " : "", told.why ? told.why : "");
        return 0;
    }
    size_t w = img.width, h = img.height;
    printf("%zux%zu", w, h);
    pixel("tl", img.pixels[0]);
    pixel("tr", img.pixels[w - 1]);
    pixel("bl", img.pixels[(h - 1) * w]);
    pixel("mid", img.pixels[h / 2 * w + w / 2]);
    printf("\n");
    os64_image_free(&img);
    return 0;
}

static int hostile(const char *file, uint8_t *bytes, size_t len)
{
    static const uint8_t values[] = {0, 1, 2, 0x7f, 0x80, 0xff};
    size_t runs = 0;
    for (size_t n = 0; n <= len; n++, runs++)
        decode(file, bytes, n, n);
    size_t count = len >= 6 ? (size_t)bytes[4] | (size_t)bytes[5] << 8 : 0;
    size_t head = len >= 6 ? 6 + 16 * count + 40 : len;
    if (head > len)
        head = len;
    // A cut file's entry says more bytes than are left and is refused for it.
    // One that says none goes on to the picture's own header and rows.
    uint8_t *silent = malloc(len);
    if (silent == NULL)
        abort();
    memcpy(silent, bytes, len);
    for (size_t i = 0; i < count && 6 + 16 * i + 16 <= len; i++)
        memset(silent + 6 + 16 * i + 8, 0, 4);
    for (size_t n = 0; n <= len; n++, runs++)
        decode(file, silent, n, n);
    free(silent);
    for (size_t i = 4; i < head; i++) {
        uint8_t was = bytes[i];
        for (size_t v = 0; v < sizeof(values); v++, runs++) {
            bytes[i] = values[v];
            decode(file, bytes, len, i);
        }
        bytes[i] = was;
    }
    printf("%zu decodes\n", runs);
    return 0;
}

static int sweep(const char *file, const uint8_t *bytes, size_t len)
{
    if (decode(file, bytes, len, 0) != OS64_IMAGE_OK)
        die(file, "does not decode, so nothing to sweep", 0);
    size_t calls = s_calls;
    if (calls == 0)
        die(file, "decoded with no allocation", 0);
    for (size_t n = 1; n <= calls; n++) {
        s_fail_at = n;
        if (decode(file, bytes, len, n) != OS64_IMAGE_NO_MEMORY)
            die(file, "a refused allocation was not NO_MEMORY", n);
    }
    printf("%zu allocations\n", calls);
    return 0;
}

int main(int argc, char **argv)
{
    if (argc < 3)
        return 2;
    FILE *f = fopen(argv[2], "rb");
    if (f == NULL)
        return 2;
    static uint8_t bytes[1 << 20];
    size_t len = fread(bytes, 1, sizeof(bytes), f);
    if (!feof(f))
        return 2;
    fclose(f);
    if (strcmp(argv[1], "show") == 0 || strcmp(argv[1], "page") == 0)
        return show(argv[1][0] == 'p', bytes, len, argc > 3 ? (uint32_t)atoi(argv[3]) : 0);
    if (strcmp(argv[1], "hostile") == 0)
        return hostile(argv[2], bytes, len);
    if (strcmp(argv[1], "sweep") == 0)
        return sweep(argv[2], bytes, len);
    return 2;
}
