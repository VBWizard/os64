// png.c — bounded decoding for the PNG datastream and its zlib payload.
//
// The input is untrusted, and there are two doors. os64_png_decode answers
// for a file: a first pass validates chunk framing and ordering to IEND
// before allocating from dimensions in IHDR, and anything not as the format
// says refuses the picture. os64_png_decode_told answers for a web page's
// picture, by the rule the other browsers follow (PNG_FORMS.md): up to the
// first IDAT the file must hold, and from there on a fault ends the pixels
// and not the picture.
//
// Before the pixels a wrong CRC is fatal in a critical chunk, and an
// ancillary chunk with one is discarded without trusting its contents (its
// type is still read, so a page's fdAT is out of place whatever its CRC).
// Both doors feed IDAT directly to libgzip's zlib door: compressed data
// is never copied into a second whole-file buffer, and decoded data is held
// one scanline at a time (png_raster_t).

#include "png/png.h"

#include "gzip/zlib.h"
#include "os64/crc32.h"
#include "os64/mem.h"
#include "os64/str.h"

#include <stdbool.h>

#define PNG_SIGNATURE_SIZE 8u
#define PNG_CHUNK_OVERHEAD 12u

#define PNG_CHUNK(a, b, c, d) \
    (((uint32_t)(a) << 24) | ((uint32_t)(b) << 16) | \
     ((uint32_t)(c) << 8) | (uint32_t)(d))

#define PNG_IHDR PNG_CHUNK('I', 'H', 'D', 'R')
#define PNG_PLTE PNG_CHUNK('P', 'L', 'T', 'E')
#define PNG_IDAT PNG_CHUNK('I', 'D', 'A', 'T')
#define PNG_IEND PNG_CHUNK('I', 'E', 'N', 'D')
#define PNG_tRNS PNG_CHUNK('t', 'R', 'N', 'S')
#define PNG_fcTL PNG_CHUNK('f', 'c', 'T', 'L')
#define PNG_fdAT PNG_CHUNK('f', 'd', 'A', 'T')

// What a broken stream costs a picture that is shown for what came of it:
// the rows whose bytes are among the last this many inflated (draw_told).
#define PNG_BROKEN_TAIL 32768u

typedef struct {
    uint8_t x, y, dx, dy;
} png_grid_t;

typedef struct {
    png_grid_t grid;
    uint32_t width, height;
    size_t row_size; // Includes the filter byte.
} png_pass_t;

typedef struct {
    png_pass_t passes[7];
    unsigned pass_count;
    uint32_t width;
    uint32_t height;
    uint32_t rows;           // of every pass together
    size_t max_row_size;
    uint64_t filtered_size;
    uint8_t bit_depth;
    uint8_t color_type;
    uint8_t channels;
    uint8_t filter_bpp;
    uint16_t palette_count;
    uint32_t palette[256];
    bool has_transparent_gray;
    bool has_transparent_rgb;
    uint16_t transparent_gray;
    uint16_t transparent_red;
    uint16_t transparent_green;
    uint16_t transparent_blue;
} png_info_t;

typedef enum {
    CHUNKS_BEFORE_IDAT,
    CHUNKS_IN_IDAT,
    CHUNKS_AFTER_IDAT
} png_chunk_phase_t;

static const uint8_t kPngSignature[PNG_SIGNATURE_SIZE] = {
    137, 80, 78, 71, 13, 10, 26, 10
};

static uint16_t read_be16(const uint8_t *bytes)
{
    return (uint16_t)((uint16_t)bytes[0] << 8 | bytes[1]);
}

static uint32_t read_be32(const uint8_t *bytes)
{
    return (uint32_t)bytes[0] << 24 | (uint32_t)bytes[1] << 16 |
           (uint32_t)bytes[2] << 8 | (uint32_t)bytes[3];
}

static bool bytes_equal(const uint8_t *left, const uint8_t *right,
                        size_t length)
{
    for (size_t i = 0; i < length; i++)
        if (left[i] != right[i])
            return false;
    return true;
}

static bool chunk_type_letters_valid(const uint8_t *name)
{
    for (size_t i = 0; i < 4; i++) {
        uint8_t c = name[i];
        if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z')))
            return false;
    }
    return true;
}

static bool depth_valid(uint8_t color_type, uint8_t depth)
{
    switch (color_type) {
        case 0: return depth == 1 || depth == 2 || depth == 4 ||
                       depth == 8 || depth == 16;
        case 2: return depth == 8 || depth == 16;
        case 3: return depth == 1 || depth == 2 || depth == 4 || depth == 8;
        case 4: return depth == 8 || depth == 16;
        case 6: return depth == 8 || depth == 16;
    }
    return false;
}

static uint8_t color_channels(uint8_t color_type)
{
    switch (color_type) {
        case 0: return 1;
        case 2: return 3;
        case 3: return 1;
        case 4: return 2;
        case 6: return 4;
    }
    return 0;
}

// Each Adam7 pass filters and packs its own reduced image. A pass with
// no columns or rows contributes no bytes, including filter bytes.
static void add_pass(png_info_t *info, png_grid_t grid)
{
    if (info->width <= grid.x || info->height <= grid.y)
        return;
    png_pass_t *pass = &info->passes[info->pass_count++];
    pass->grid = grid;
    pass->width = 1u + (info->width - 1u - grid.x) / grid.dx;
    pass->height = 1u + (info->height - 1u - grid.y) / grid.dy;
    uint64_t row_bits = (uint64_t)pass->width * info->channels * info->bit_depth;
    pass->row_size = 1u + (size_t)((row_bits + 7u) / 8u);
    if (pass->row_size > info->max_row_size)
        info->max_row_size = pass->row_size;
    info->filtered_size += (uint64_t)pass->row_size * pass->height;
    info->rows += pass->height;
}

static os64_png_status_t parse_ihdr(const uint8_t *chunk, uint32_t length,
                                    uint32_t side_max, png_info_t *info)
{
    if (length != 13)
        return OS64_PNG_MALFORMED;

    info->width = read_be32(chunk);
    info->height = read_be32(chunk + 4);
    info->bit_depth = chunk[8];
    info->color_type = chunk[9];
    uint8_t compression = chunk[10];
    uint8_t filter = chunk[11];
    uint8_t interlace = chunk[12];

    if (info->width == 0 || info->height == 0)
        return OS64_PNG_MALFORMED;
    if (info->width > side_max || info->height > side_max)
        return OS64_PNG_LIMIT;
    if (!depth_valid(info->color_type, info->bit_depth))
        return OS64_PNG_MALFORMED;
    if (compression != 0 || filter != 0 || interlace > 1)
        return OS64_PNG_MALFORMED;

    info->channels = color_channels(info->color_type);
    info->filter_bpp = (uint8_t)((info->channels * info->bit_depth + 7u) / 8u);
    if (interlace == 0) {
        add_pass(info, (png_grid_t){0, 0, 1, 1});
    } else {
        static const png_grid_t adam7[] = {
            {0, 0, 8, 8}, {4, 0, 8, 8}, {0, 4, 4, 8}, {2, 0, 4, 4},
            {0, 2, 2, 4}, {1, 0, 2, 2}, {0, 1, 1, 2}
        };
        for (unsigned i = 0; i < sizeof(adam7) / sizeof(adam7[0]); i++)
            add_pass(info, adam7[i]);
    }
    return OS64_PNG_OK;
}

static os64_png_status_t parse_palette(const uint8_t *chunk, uint32_t length,
                                       png_info_t *info)
{
    if (info->color_type == 0 || info->color_type == 4 || length == 0 ||
        length > 256u * 3u || length % 3u != 0)
        return OS64_PNG_MALFORMED;

    uint16_t count = (uint16_t)(length / 3u);
    if (info->color_type == 3 && count > (1u << info->bit_depth))
        return OS64_PNG_MALFORMED;

    info->palette_count = count;
    for (uint16_t i = 0; i < count; i++) {
        const uint8_t *entry = chunk + (size_t)i * 3u;
        info->palette[i] = 0xff000000u | (uint32_t)entry[0] << 16 |
                           (uint32_t)entry[1] << 8 | entry[2];
    }
    return OS64_PNG_OK;
}

static os64_png_status_t parse_transparency(const uint8_t *chunk,
                                            uint32_t length,
                                            png_info_t *info)
{
    if (info->color_type == 0) {
        if (length != 2)
            return OS64_PNG_MALFORMED;
        info->transparent_gray = read_be16(chunk);
        uint32_t max = (1u << info->bit_depth) - 1u;
        if (info->bit_depth == 16)
            max = 65535u;
        if (info->transparent_gray > max)
            return OS64_PNG_MALFORMED;
        info->has_transparent_gray = true;
        return OS64_PNG_OK;
    }
    if (info->color_type == 2) {
        if (length != 6)
            return OS64_PNG_MALFORMED;
        info->transparent_red = read_be16(chunk);
        info->transparent_green = read_be16(chunk + 2);
        info->transparent_blue = read_be16(chunk + 4);
        uint32_t max = info->bit_depth == 16 ? 65535u : 255u;
        if (info->transparent_red > max || info->transparent_green > max ||
            info->transparent_blue > max)
            return OS64_PNG_MALFORMED;
        info->has_transparent_rgb = true;
        return OS64_PNG_OK;
    }
    if (info->color_type == 3) {
        if (info->palette_count == 0 || length == 0 ||
            length > info->palette_count)
            return OS64_PNG_MALFORMED;
        for (uint32_t i = 0; i < length; i++)
            info->palette[i] = (info->palette[i] & 0x00ffffffu) |
                               (uint32_t)chunk[i] << 24;
        return OS64_PNG_OK;
    }
    return OS64_PNG_MALFORMED; // tRNS is forbidden for alpha-bearing types.
}

static os64_png_status_t parse_chunks(const uint8_t *data, size_t length,
                                      png_info_t *info)
{
    if (length < PNG_SIGNATURE_SIZE ||
        !bytes_equal(data, kPngSignature, PNG_SIGNATURE_SIZE))
        return OS64_PNG_NOT_PNG;

    os64_memset(info, 0, sizeof(*info));
    size_t offset = PNG_SIGNATURE_SIZE;
    png_chunk_phase_t phase = CHUNKS_BEFORE_IDAT;
    bool seen_ihdr = false;
    bool seen_plte = false;
    bool seen_trns = false;
    bool seen_idat = false;
    bool unsupported = false;

    while (offset < length) {
        if (length - offset < PNG_CHUNK_OVERHEAD)
            return OS64_PNG_MALFORMED;
        uint32_t chunk_length = read_be32(data + offset);
        const uint8_t *type_bytes = data + offset + 4u;
        if (chunk_length > 0x7fffffffu ||
            !chunk_type_letters_valid(type_bytes) ||
            (size_t)chunk_length > length - offset - PNG_CHUNK_OVERHEAD)
            return OS64_PNG_MALFORMED;

        uint32_t type = read_be32(type_bytes);
        const uint8_t *chunk = data + offset + 8u;
        uint32_t wanted_crc = read_be32(chunk + chunk_length);
        uint32_t crc = os64_crc32_begin();
        crc = os64_crc32_update(crc, type_bytes, 4);
        crc = os64_crc32_update(crc, chunk, chunk_length);
        bool crc_matches = os64_crc32_end(crc) == wanted_crc;
        bool ancillary = (type_bytes[0] & 0x20u) != 0;
        if (!crc_matches && !ancillary)
            return OS64_PNG_CHECKSUM;

        if (!seen_ihdr && type != PNG_IHDR)
            return OS64_PNG_MALFORMED;

        os64_png_status_t status = OS64_PNG_OK;
        if (!crc_matches) {
            // Recovery is safe only by treating the entire ancillary chunk as
            // unknown. Its position still ends a consecutive IDAT sequence.
            if (phase == CHUNKS_IN_IDAT)
                phase = CHUNKS_AFTER_IDAT;
        } else if (type == PNG_IHDR) {
            if (seen_ihdr || offset != PNG_SIGNATURE_SIZE)
                return OS64_PNG_MALFORMED;
            seen_ihdr = true;
            status = parse_ihdr(chunk, chunk_length, OS64_PNG_DIM_MAX, info);
        } else if (type == PNG_PLTE) {
            if (seen_plte || phase != CHUNKS_BEFORE_IDAT)
                return OS64_PNG_MALFORMED;
            seen_plte = true;
            status = parse_palette(chunk, chunk_length, info);
        } else if (type == PNG_tRNS) {
            if (seen_trns || phase != CHUNKS_BEFORE_IDAT)
                return OS64_PNG_MALFORMED;
            seen_trns = true;
            status = parse_transparency(chunk, chunk_length, info);
        } else if (type == PNG_IDAT) {
            if (phase == CHUNKS_AFTER_IDAT ||
                (info->color_type == 3 && !seen_plte))
                return OS64_PNG_MALFORMED;
            phase = CHUNKS_IN_IDAT;
            seen_idat = true;
        } else if (type == PNG_IEND) {
            if (!seen_idat || chunk_length != 0)
                return OS64_PNG_MALFORMED;
            // IEND ends the image, and bytes that follow it are not the
            // image's: an image server pads a file to a size of its
            // choosing, and a decoder that refused the padding refused a
            // picture every other decoder shows. Nothing after IEND is read.
            return unsupported ? OS64_PNG_UNSUPPORTED : OS64_PNG_OK;
        } else {
            if ((type_bytes[0] & 0x20u) == 0)
                unsupported = true;
            if (phase == CHUNKS_IN_IDAT)
                phase = CHUNKS_AFTER_IDAT;
        }
        if (status != OS64_PNG_OK)
            return status;

        offset += (size_t)chunk_length + PNG_CHUNK_OVERHEAD;
    }
    return OS64_PNG_MALFORMED; // no IEND
}

static uint8_t paeth_predictor(uint8_t left, uint8_t up, uint8_t upper_left)
{
    int32_t p = (int32_t)left + up - upper_left;
    int32_t pa = p - left;
    int32_t pb = p - up;
    int32_t pc = p - upper_left;
    if (pa < 0) pa = -pa;
    if (pb < 0) pb = -pb;
    if (pc < 0) pc = -pc;
    if (pa <= pb && pa <= pc) return left;
    if (pb <= pc) return up;
    return upper_left;
}

static bool reverse_filter(uint8_t *row, const uint8_t *previous,
                           size_t length, uint8_t bpp, uint8_t filter)
{
    for (size_t i = 0; i < length; i++) {
        uint8_t left = i >= bpp ? row[i - bpp] : 0;
        uint8_t up = previous == NULL ? 0 : previous[i];
        uint8_t upper_left = previous != NULL && i >= bpp
                           ? previous[i - bpp] : 0;
        switch (filter) {
            case 0: break;
            case 1: row[i] = (uint8_t)(row[i] + left); break;
            case 2: row[i] = (uint8_t)(row[i] + up); break;
            case 3:
                row[i] = (uint8_t)(row[i] +
                                   ((uint32_t)left + up) / 2u);
                break;
            case 4:
                row[i] = (uint8_t)(row[i] +
                                   paeth_predictor(left, up, upper_left));
                break;
            default: return false;
        }
    }
    return true;
}

static uint16_t row_sample(const uint8_t *row, uint64_t sample,
                           uint8_t depth)
{
    if (depth == 8)
        return row[sample];
    if (depth == 16)
        return read_be16(row + sample * 2u);
    uint64_t bit = sample * depth;
    uint8_t shift = (uint8_t)(8u - depth - (bit & 7u));
    return (uint16_t)((row[bit >> 3] >> shift) & ((1u << depth) - 1u));
}

static uint8_t sample_to_byte(uint16_t sample, uint8_t depth)
{
    if (depth == 8)
        return (uint8_t)sample;
    if (depth == 16)
        return (uint8_t)(sample >> 8);
    uint32_t max = (1u << depth) - 1u;
    return (uint8_t)(((uint32_t)sample * 255u + max / 2u) / max);
}

static bool convert_row(const png_info_t *info, const png_pass_t *pass,
                        const uint8_t *row, uint32_t *pixels)
{
    uint64_t sample = 0;
    for (uint32_t x = 0; x < pass->width; x++) {
        uint16_t red, green, blue, alpha = 255;
        if (info->color_type == 0) {
            uint16_t gray = row_sample(row, sample++, info->bit_depth);
            red = green = blue = sample_to_byte(gray, info->bit_depth);
            if (info->has_transparent_gray && gray == info->transparent_gray)
                alpha = 0;
        } else if (info->color_type == 2) {
            uint16_t r = row_sample(row, sample++, info->bit_depth);
            uint16_t g = row_sample(row, sample++, info->bit_depth);
            uint16_t b = row_sample(row, sample++, info->bit_depth);
            red = sample_to_byte(r, info->bit_depth);
            green = sample_to_byte(g, info->bit_depth);
            blue = sample_to_byte(b, info->bit_depth);
            if (info->has_transparent_rgb && r == info->transparent_red &&
                g == info->transparent_green && b == info->transparent_blue)
                alpha = 0;
        } else if (info->color_type == 3) {
            uint16_t index = row_sample(row, sample++, info->bit_depth);
            if (index >= info->palette_count)
                return false;
            pixels[x * pass->grid.dx] = info->palette[index];
            continue;
        } else if (info->color_type == 4) {
            uint16_t gray = row_sample(row, sample++, info->bit_depth);
            uint16_t a = row_sample(row, sample++, info->bit_depth);
            red = green = blue = sample_to_byte(gray, info->bit_depth);
            alpha = sample_to_byte(a, info->bit_depth);
        } else {
            uint16_t r = row_sample(row, sample++, info->bit_depth);
            uint16_t g = row_sample(row, sample++, info->bit_depth);
            uint16_t b = row_sample(row, sample++, info->bit_depth);
            uint16_t a = row_sample(row, sample++, info->bit_depth);
            red = sample_to_byte(r, info->bit_depth);
            green = sample_to_byte(g, info->bit_depth);
            blue = sample_to_byte(b, info->bit_depth);
            alpha = sample_to_byte(a, info->bit_depth);
        }
        pixels[x * pass->grid.dx] = (uint32_t)alpha << 24 | (uint32_t)red << 16 |
                    (uint32_t)green << 8 | blue;
    }
    return true;
}

static os64_png_status_t map_zlib_status(os64_zlib_status_t status)
{
    switch (status) {
        case OS64_ZLIB_TRUNCATED: return OS64_PNG_MALFORMED;
        case OS64_ZLIB_MALFORMED: return OS64_PNG_MALFORMED;
        // PNG forbids zlib preset dictionaries: a malformed PNG, not a valid
        // variant awaiting support.
        case OS64_ZLIB_UNSUPPORTED: return OS64_PNG_MALFORMED;
        case OS64_ZLIB_LIMIT:
            // This cap is IHDR's exact filtered raster size. Exceeding it means
            // the stream contradicts the raster, not that a resource cap fired.
            return OS64_PNG_MALFORMED;
        case OS64_ZLIB_CHECKSUM: return OS64_PNG_CHECKSUM;
        case OS64_ZLIB_BAD_ARGUMENT: return OS64_PNG_BAD_ARGUMENT;
        case OS64_ZLIB_NEED_INPUT:
        case OS64_ZLIB_NEED_OUTPUT:
        case OS64_ZLIB_DONE:
            break;
    }
    return OS64_PNG_MALFORMED;
}

// The pixels as the inflated bytes reach them, one row at a time.
typedef struct {
    const png_info_t *info;
    uint32_t *pixels;
    uint8_t *previous, *current;  // One row each, the filter byte first.
    unsigned pass;                // info->pass_count once every row is in.
    uint32_t row;                 // Within the pass.
    size_t have;                  // Bytes of this row so far.
    uint32_t rows;                // Whole rows drawn, of every pass.
    bool blocks;                  // fill_blocks after each row.
} png_raster_t;

static png_raster_t raster_begin(const png_info_t *info, uint32_t *pixels,
                                 uint8_t *rows, bool blocks)
{
    return (png_raster_t){.info = info, .pixels = pixels, .previous = rows,
                          .current = rows + info->max_row_size, .blocks = blocks};
}

// The bytes the row under way still needs; 0 when there is no row left.
static size_t raster_room(const png_raster_t *r)
{
    return r->pass < r->info->pass_count
         ? r->info->passes[r->pass].row_size - r->have : 0;
}

// An interlaced picture some of whose passes never come: each pixel of a
// pass stands for the block of the picture nothing finer has reached, until
// a later pass draws over it.
static void fill_blocks(const png_raster_t *r, const png_pass_t *pass, uint32_t y)
{
    uint32_t width = r->info->width, height = r->info->height;
    uint32_t wide = pass->grid.x != 0 ? pass->grid.dx - pass->grid.x : pass->grid.dx;
    uint32_t high = pass->grid.y != 0 ? pass->grid.dy - pass->grid.y : pass->grid.dy;
    const uint32_t *from = r->pixels + (size_t)y * width;
    for (uint32_t x = pass->grid.x; x < width; x += pass->grid.dx) {
        uint32_t pixel = from[x];
        for (uint32_t v = y; v < height && v < y + high; v++)
            for (uint32_t u = x; u < width && u < x + wide; u++)
                r->pixels[(size_t)v * width + u] = pixel;
    }
}

// `count` more bytes are in the current row. A row they complete is
// unfiltered and drawn. False when it cannot be: its filter is none of the
// five, or an index is past the palette.
static bool raster_took(png_raster_t *r, size_t count)
{
    r->have += count;
    if (count == 0 || raster_room(r) != 0)
        return true;
    const png_info_t *info = r->info;
    const png_pass_t *pass = &info->passes[r->pass];
    const uint8_t *prior = r->row == 0 ? NULL : r->previous + 1u;
    uint32_t y = pass->grid.y + r->row * pass->grid.dy;
    if (!reverse_filter(r->current + 1u, prior, pass->row_size - 1u,
                        info->filter_bpp, r->current[0]) ||
        !convert_row(info, pass, r->current + 1u,
                     r->pixels + (size_t)y * info->width + pass->grid.x))
        return false;
    if (r->blocks)
        fill_blocks(r, pass, y);
    uint8_t *swap = r->previous;
    r->previous = r->current;
    r->current = swap;
    r->have = 0;
    r->rows++;
    if (++r->row == pass->height) {
        r->row = 0;
        r->pass++;
    }
    return true;
}

static os64_png_status_t decode_idat(const uint8_t *data, size_t length,
                                     const png_info_t *info, uint32_t *pixels,
                                     uint8_t *rows,
                                     os64_zlib_t *zlib)
{
    png_raster_t raster = raster_begin(info, pixels, rows, false);
    bool zlib_done = false;

    size_t offset = PNG_SIGNATURE_SIZE;
    while (offset < length) {
        uint32_t chunk_length = read_be32(data + offset);
        uint32_t type = read_be32(data + offset + 4u);
        const uint8_t *input = data + offset + 8u;
        size_t input_length = chunk_length;

        if (type == PNG_IDAT) {
            while (input_length != 0) {
                // Bytes after the zlib stream's checksum.
                if (zlib_done)
                    return OS64_PNG_MALFORMED;

                size_t output_length = raster_room(&raster);
                uint8_t *output = raster.current + raster.have;
                size_t offered_output = output_length;
                os64_zlib_status_t zst = os64_zlib_process(
                    zlib, &input, &input_length, &output, &output_length,
                    false);
                if (!raster_took(&raster, offered_output - output_length))
                    return OS64_PNG_MALFORMED;

                if (zst == OS64_ZLIB_DONE) {
                    if (raster_room(&raster) != 0 ||
                        os64_zlib_output_size(zlib) != info->filtered_size)
                        return OS64_PNG_MALFORMED;
                    zlib_done = true;
                } else if (zst == OS64_ZLIB_NEED_INPUT) {
                    if (input_length != 0)
                        return OS64_PNG_MALFORMED;
                } else if (zst == OS64_ZLIB_NEED_OUTPUT) {
                    // A complete row is consumed above. With rows remaining,
                    // the next pass offers a fresh row; with none remaining,
                    // the inflater's exact output limit distinguishes the
                    // end marker from one forbidden extra decoded byte.
                    if (raster.have != 0)
                        return OS64_PNG_MALFORMED;
                } else {
                    return map_zlib_status(zst);
                }
            }
        }

        if (type == PNG_IEND)
            break;
        offset += (size_t)chunk_length + PNG_CHUNK_OVERHEAD;
    }

    return zlib_done ? OS64_PNG_OK : OS64_PNG_MALFORMED;
}

// What a decode allocates: the picture, two rows and the inflater.
typedef struct {
    uint32_t *pixels;
    uint8_t *rows;
    os64_zlib_t *zlib;
} png_work_t;

// The sizes of the first two.
static os64_png_status_t work_size(const png_info_t *info, uint64_t pixel_cap,
                                   size_t *pixels, size_t *rows)
{
    if (pixel_cap == 0)
        pixel_cap = OS64_PNG_PIXEL_CAP_DEFAULT;
    uint64_t pixel_count = (uint64_t)info->width * info->height;
    if (pixel_count > pixel_cap)
        return OS64_PNG_LIMIT;
    *pixels = (size_t)pixel_count * sizeof(uint32_t);
    *rows = info->max_row_size * 2u;
    return OS64_PNG_OK;
}

static os64_png_status_t work_begin(const png_info_t *info, uint64_t pixel_cap,
                                    png_work_t *work)
{
    size_t pixels, rows;
    os64_png_status_t status = work_size(info, pixel_cap, &pixels, &rows);
    if (status != OS64_PNG_OK)
        return status;

    work->pixels = os64_malloc(pixels);
    work->rows = os64_malloc(rows);
    work->zlib = os64_zlib_create(info->filtered_size);
    if (work->pixels == NULL || work->rows == NULL || work->zlib == NULL) {
        os64_free(work->pixels);
        os64_free(work->rows);
        os64_zlib_destroy(work->zlib);
        return OS64_PNG_NO_MEMORY;
    }
    return OS64_PNG_OK;
}

static bool out_begin(const uint8_t *data, os64_png_image_t *out)
{
    if (out == NULL)
        return false;
    out->width = 0;
    out->height = 0;
    out->pixels = NULL;
    return data != NULL;
}

os64_png_status_t os64_png_decode(const uint8_t *data, size_t length,
                                  uint64_t pixel_cap,
                                  os64_png_image_t *out)
{
    if (!out_begin(data, out))
        return OS64_PNG_BAD_ARGUMENT;

    png_info_t info;
    os64_png_status_t status = parse_chunks(data, length, &info);
    if (status != OS64_PNG_OK)
        return status;

    png_work_t work;
    status = work_begin(&info, pixel_cap, &work);
    if (status != OS64_PNG_OK)
        return status;

    status = decode_idat(data, length, &info, work.pixels, work.rows, work.zlib);
    os64_zlib_destroy(work.zlib);
    os64_free(work.rows);
    if (status != OS64_PNG_OK) {
        os64_free(work.pixels);
        return status;
    }

    *out = (os64_png_image_t){info.width, info.height, work.pixels};
    return OS64_PNG_OK;
}

// ── a web page's picture ────────────────────────────────────────────────────

// A page's palette and its transparency, taken for what they hold: odd bytes
// at the end are dropped, and an index past the last entry draws the last,
// which filling the table says once for every pixel. No palette at all
// draws clear.
static void told_palette(const uint8_t *plte, uint32_t plte_length,
                         const uint8_t *trns, uint32_t trns_length, png_info_t *info)
{
    uint32_t count = plte_length / 3u < 256u ? plte_length / 3u : 256u;
    for (uint32_t i = 0; i < count; i++)
        info->palette[i] = (i < trns_length ? (uint32_t)trns[i] : 255u) << 24 |
                           (uint32_t)plte[i * 3u] << 16 |
                           (uint32_t)plte[i * 3u + 1u] << 8 | plte[i * 3u + 2u];
    for (uint32_t i = count; i < 256u; i++)
        info->palette[i] = count == 0 ? 0 : info->palette[count - 1u];
    info->palette_count = 256;
}

// The one colour of a gray or an RGB picture that is clear. Below 16 bits
// the high byte of each number says nothing, as other browsers read it.
static void told_clear_colour(const uint8_t *trns, png_info_t *info)
{
    uint16_t mask = info->bit_depth == 16 ? 0xffffu : 0xffu;
    if (info->color_type == 0) {
        info->transparent_gray = read_be16(trns) & mask;
        info->has_transparent_gray = true;
    } else {
        info->transparent_red = read_be16(trns) & mask;
        info->transparent_green = read_be16(trns + 2) & mask;
        info->transparent_blue = read_be16(trns + 4) & mask;
        info->has_transparent_rgb = true;
    }
}

// An animation's frame control that comes before the pixels describes the
// picture itself, so it has to cover it; one that does not is an error to a
// page in the browsers that play animations, though the pixels are whole.
// `sequence` numbers them from 0.
static bool told_frame_control_valid(const uint8_t *chunk, uint32_t length,
                                     uint32_t sequence, const png_info_t *info)
{
    return length == 26 && read_be32(chunk) == sequence &&
           read_be32(chunk + 4) == info->width && read_be32(chunk + 8) == info->height &&
           read_be32(chunk + 12) == 0 && read_be32(chunk + 16) == 0 &&
           chunk[24] <= 2 && chunk[25] <= 1;
}

static os64_png_status_t told_refused(os64_png_told_t *told, os64_png_status_t status,
                                      const char *why)
{
    told->why = why;
    return status;
}

// Everything before the first IDAT, which has to hold. *at is that IDAT.
static os64_png_status_t parse_told(const uint8_t *data, size_t length,
                                    png_info_t *info, size_t *at, os64_png_told_t *told)
{
    os64_memset(info, 0, sizeof(*info));
    if (length < PNG_SIGNATURE_SIZE ||
        !bytes_equal(data, kPngSignature, PNG_SIGNATURE_SIZE))
        return told_refused(told, OS64_PNG_NOT_PNG, "signature");

    const uint8_t *plte = NULL, *trns = NULL;
    uint32_t plte_length = 0, trns_length = 0, frame_controls = 0;
    size_t offset = PNG_SIGNATURE_SIZE;
    for (;;) {
        if (length - offset < 8u)
            return told_refused(told, OS64_PNG_MALFORMED, "truncated");
        uint32_t chunk_length = read_be32(data + offset);
        uint32_t type = read_be32(data + offset + 4u);
        const uint8_t *chunk = data + offset + 8u;
        if (!told->header && type != PNG_IHDR)
            return told_refused(told, OS64_PNG_MALFORMED, "chunk order");
        if (type == PNG_IDAT)
            break;
        size_t left = length - offset - 8u;
        if (left < 4u || chunk_length > left - 4u)
            return told_refused(told, OS64_PNG_MALFORMED, "truncated");

        uint32_t crc = os64_crc32_begin();
        crc = os64_crc32_update(crc, data + offset + 4u, 4u + (size_t)chunk_length);
        bool crc_matches = os64_crc32_end(crc) == read_be32(chunk + chunk_length);
        bool ancillary = (data[offset + 4u] & 0x20u) != 0;
        offset += (size_t)chunk_length + PNG_CHUNK_OVERHEAD;
        if (!crc_matches && !ancillary)
            return told_refused(told, OS64_PNG_CHECKSUM, "crc");

        if (type == PNG_IHDR) {
            if (told->header)
                return told_refused(told, OS64_PNG_MALFORMED, "chunk order");
            os64_png_status_t status = parse_ihdr(chunk, chunk_length,
                                                  OS64_PNG_TOLD_DIM_MAX, info);
            if (chunk_length == 13) {
                told->header = true;
                told->width = info->width;
                told->height = info->height;
                told->bit_depth = info->bit_depth;
                told->color_type = info->color_type;
                told->interlaced = chunk[12] != 0;
            }
            if (status != OS64_PNG_OK)
                return told_refused(told, status, status == OS64_PNG_LIMIT ? "size" : "header");
            told->rows = info->rows;
        } else if (type == PNG_PLTE) {
            if (plte != NULL)
                return told_refused(told, OS64_PNG_MALFORMED, "chunk order");
            if (chunk_length < 3u || chunk_length > 256u * 3u + 2u)
                return told_refused(told, OS64_PNG_MALFORMED, "palette");
            plte = chunk;
            plte_length = chunk_length;
        } else if (type == PNG_IEND) {
            return told_refused(told, OS64_PNG_MALFORMED, "chunk order");
        } else if (!ancillary) {
            return told_refused(told, OS64_PNG_UNSUPPORTED, "unknown chunk");
        } else if (type == PNG_fdAT) {
            return told_refused(told, OS64_PNG_MALFORMED, "animation");
        } else if (!crc_matches) {
            continue;
        } else if (type == PNG_fcTL) {
            if (!told_frame_control_valid(chunk, chunk_length, frame_controls++, info))
                return told_refused(told, OS64_PNG_MALFORMED, "animation");
        } else if (type == PNG_tRNS && trns == NULL &&
                   ((info->color_type == 0 && chunk_length >= 2u) ||
                    (info->color_type == 2 && chunk_length >= 6u) ||
                    (info->color_type == 3 && plte != NULL &&
                     chunk_length != 0 && chunk_length <= 256u))) {
            trns = chunk;
            trns_length = chunk_length;
        }
    }

    if (info->color_type == 3)
        told_palette(plte, plte_length, trns, trns_length, info);
    else if (trns != NULL)
        told_clear_colour(trns, info);
    *at = offset;
    return OS64_PNG_OK;
}

// The rows the first `bytes` inflated bytes hold whole.
static uint32_t rows_in(const png_info_t *info, uint64_t bytes)
{
    uint32_t rows = 0;
    for (unsigned i = 0; i < info->pass_count; i++) {
        const png_pass_t *pass = &info->passes[i];
        uint64_t whole = bytes / pass->row_size;
        if (whole < pass->height)
            return rows + (uint32_t)whole;
        rows += pass->height;
        bytes -= (uint64_t)pass->row_size * pass->height;
    }
    return rows;
}

// Draw rows from the IDATs at `at` until `most` are in. IDATs are read while
// they follow one another, and nothing after the bytes of the last row is
// looked at. Returns NULL with every row in, or the word for what ended them,
// with *keep the rows a page is shown.
//
// Every whole row before the file's end, before a stream that ends early and
// before a row with no such filter is kept. Where the stream itself is
// broken, or a chunk's CRC says its bytes are, or something else stands
// where the next IDAT should, the other browsers have not yet drawn the rows
// among the last PNG_BROKEN_TAIL bytes, and a page sees that in the pixels
// it reads back.
static const char *draw_told(const uint8_t *data, size_t length, size_t at,
                             png_raster_t *raster, uint32_t most,
                             os64_zlib_t *zlib, uint32_t *keep)
{
    const png_info_t *info = raster->info;
    const char *broken;
    while (raster->rows < most) {
        if (length - at < 8u) {
            *keep = raster->rows;
            return "truncated";
        }
        if (read_be32(data + at + 4u) != PNG_IDAT) {
            broken = "zlib truncated";
            goto lose_tail;
        }
        uint32_t chunk_length = read_be32(data + at);
        const uint8_t *chunk = data + at + 8u, *input = chunk;
        size_t left = length - at - 8u;
        size_t input_length = chunk_length < left ? chunk_length : left;
        os64_zlib_status_t zst;
        do {
            size_t room = raster_room(raster), output_length = room;
            uint8_t *output = raster->current + raster->have;
            zst = os64_zlib_process(zlib, &input, &input_length, &output,
                                    &output_length, false);
            if (!raster_took(raster, room - output_length)) {
                *keep = raster->rows;
                return "filter";
            }
        } while (zst == OS64_ZLIB_NEED_OUTPUT && raster->rows < most);
        if (raster->rows >= most)
            break;
        // A stream that came to its end has given all it holds, and its
        // checksum says nothing of the rows that are missing.
        if (zst == OS64_ZLIB_DONE || zst == OS64_ZLIB_CHECKSUM) {
            *keep = raster->rows;
            return "too few rows";
        }
        if (zst != OS64_ZLIB_NEED_INPUT) {
            broken = "deflate";
            goto lose_tail;
        }
        if (left < 4u || chunk_length > left - 4u) {
            *keep = raster->rows;
            return "truncated";
        }
        uint32_t crc = os64_crc32_begin();
        crc = os64_crc32_update(crc, data + at + 4u, 4u + (size_t)chunk_length);
        if (os64_crc32_end(crc) != read_be32(chunk + chunk_length)) {
            broken = "crc";
            goto lose_tail;
        }
        at += (size_t)chunk_length + PNG_CHUNK_OVERHEAD;
    }
    *keep = raster->rows;
    return NULL;

lose_tail:;
    uint64_t made = os64_zlib_output_size(zlib);
    *keep = rows_in(info, made > PNG_BROKEN_TAIL ? made - PNG_BROKEN_TAIL : 0);
    return broken;
}

os64_png_status_t os64_png_decode_told(const uint8_t *data, size_t length,
                                       uint64_t pixel_cap,
                                       os64_png_image_t *out,
                                       os64_png_told_t *told)
{
    os64_png_told_t unread;
    if (told == NULL)
        told = &unread;
    *told = (os64_png_told_t){0};
    if (!out_begin(data, out))
        return OS64_PNG_BAD_ARGUMENT;

    png_info_t info;
    size_t at = 0;
    os64_png_status_t status = parse_told(data, length, &info, &at, told);
    if (status != OS64_PNG_OK)
        return status;

    png_work_t work;
    status = work_begin(&info, pixel_cap, &work);
    if (status != OS64_PNG_OK) {
        told->why = status == OS64_PNG_LIMIT ? "size" : "memory";
        return status;
    }

    uint32_t keep = 0;
    png_raster_t raster = raster_begin(&info, work.pixels, work.rows, false);
    told->why = draw_told(data, length, at, &raster, info.rows, work.zlib, &keep);
    if (told->why != NULL) {
        // The rows that are not shown are clear. In a picture drawn row
        // after row they are the end of it; an interlaced one's are all over
        // it, under blocks of what did come, so it is drawn again from
        // clear, as far as it is kept.
        size_t from = told->interlaced ? 0 : (size_t)keep * info.width;
        os64_memset(work.pixels + from, 0,
                    ((size_t)info.width * info.height - from) * sizeof(*work.pixels));
        if (told->interlaced && keep != 0) {
            os64_zlib_reset(work.zlib, info.filtered_size);
            raster = raster_begin(&info, work.pixels, work.rows, true);
            uint32_t again;
            (void)draw_told(data, length, at, &raster, keep, work.zlib, &again);
        }
    }
    told->rows_shown = keep;
    os64_zlib_destroy(work.zlib);
    os64_free(work.rows);
    *out = (os64_png_image_t){info.width, info.height, work.pixels};
    return OS64_PNG_OK;
}

// IHDR is the first chunk of any file parse_told takes, and the one its
// sizes come from: a second is refused there.
os64_png_status_t os64_png_told_memory(const uint8_t *data, size_t length,
                                       uint64_t pixel_cap, size_t *bytes)
{
    if (bytes == NULL)
        return OS64_PNG_BAD_ARGUMENT;
    *bytes = 0;
    if (data == NULL)
        return OS64_PNG_BAD_ARGUMENT;
    if (length < PNG_SIGNATURE_SIZE ||
        !bytes_equal(data, kPngSignature, PNG_SIGNATURE_SIZE))
        return OS64_PNG_NOT_PNG;
    const uint8_t *chunk = data + PNG_SIGNATURE_SIZE;
    if (length - PNG_SIGNATURE_SIZE < PNG_CHUNK_OVERHEAD + 13u ||
        read_be32(chunk) != 13u || read_be32(chunk + 4) != PNG_IHDR)
        return OS64_PNG_MALFORMED;
    png_info_t info;
    os64_memset(&info, 0, sizeof(info));
    os64_png_status_t status = parse_ihdr(chunk + 8, 13, OS64_PNG_TOLD_DIM_MAX, &info);
    size_t pixels, rows;
    if (status == OS64_PNG_OK)
        status = work_size(&info, pixel_cap, &pixels, &rows);
    if (status == OS64_PNG_OK)
        *bytes = pixels + rows + os64_zlib_memory();
    return status;
}

// The longest row is one of 16-bit RGBA, with its filter byte.
size_t os64_png_told_memory_most(uint64_t pixel_cap)
{
    return (size_t)pixel_cap * sizeof(uint32_t) + 2u * ((size_t)OS64_PNG_TOLD_DIM_MAX * 8u + 1u) +
           os64_zlib_memory();
}

void os64_png_free(os64_png_image_t *image)
{
    if (image == NULL)
        return;
    os64_free(image->pixels);
    image->width = 0;
    image->height = 0;
    image->pixels = NULL;
}

const char *os64_png_status_name(os64_png_status_t status)
{
    switch (status) {
        case OS64_PNG_OK: return "ok";
        case OS64_PNG_NOT_PNG: return "not a PNG";
        case OS64_PNG_MALFORMED: return "malformed PNG";
        case OS64_PNG_UNSUPPORTED: return "unsupported PNG variant";
        case OS64_PNG_CHECKSUM: return "PNG checksum mismatch";
        case OS64_PNG_NO_MEMORY: return "out of memory";
        case OS64_PNG_LIMIT: return "decoded image exceeds limit";
        case OS64_PNG_BAD_ARGUMENT: return "bad argument";
    }
    return "unknown";
}
