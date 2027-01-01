/* backend.c — os64's font backend, implemented on the pinned FreeType.
 *
 * `os64_freetype_backend_v1()` exposes the font operation table; geometry has
 * its own versioned getter in geometry.c. Both hide upstream details, so no
 * FreeType type, constant or version-specific struct reaches a consumer. The
 * contract those functions implement is F0's — `os64/font_backend.h` for the
 * declarations, FONT_CONTRACTS.md for the semantics — and this file's job is
 * to make FreeType answer to it, including where the two disagree about who
 * owns what.
 *
 * THE THREE PLACES FREETYPE AND THE CONTRACT DISAGREE, because each shapes
 * code here that would otherwise look like needless work:
 *
 *   FREE WITH A SIZE. The contract's `free` callback is handed the size that
 *   was requested; FreeType's is handed a pointer alone. So each engine block
 *   carries a header with its own size (`block_header`), and the size the
 *   caller sees on the way out is the one it saw on the way in.
 *
 *   OWNED MASKS. FreeType renders into ONE glyph slot per face and overwrites
 *   it on the next load; the contract promises a glyph that outlives its face
 *   and is released on its own schedule. So a render COPIES the coverage into
 *   a block of its own. That is the whole difference between a slot and a
 *   cache entry, and it is why the contract can say what it says.
 *
 *   UTF-8 NAMES. FreeType flattens a face's name-table strings to ASCII,
 *   turning every character it cannot spell into a literal `?`. The contract
 *   asks for UTF-8 with U+FFFD for what cannot be decoded, which a settings
 *   application can show. So the names are read from the name table directly
 *   (`face_name`) and FreeType's flattened copy is only the fallback.
 *
 * No path here opens a file, touches a surface, or makes a system call.
 */

#include <os64/font_backend.h>

#include <ft2build.h>
#include <freetype/freetype.h>
#include <freetype/ftsystem.h>
#include <freetype/ftoutln.h>
#include <freetype/ftbbox.h>
#include <freetype/ftmm.h>
#include <freetype/ftmodapi.h>
#include <freetype/ftsnames.h>
#include <freetype/tttables.h>
#include <freetype/tttags.h>
#include <freetype/ttnameid.h>
#include "woff2.h"

/* 26.6: the unit the contract measures in. Spelled here so the conversions
 * below read as arithmetic rather than as a magic 64. */
#define FIXED_ONE  ( (os64_font_pos_t)OS64_FONT_UNIT )


/* ── the engine ────────────────────────────────────────────────────────── */

struct os64_font_engine
{
    os64_font_memory_t  memory;      /* the caller's, copied at create */
    size_t              cap;
    size_t              live_bytes;
    size_t              peak_bytes;
    uint32_t            live_faces;
    uint32_t            live_glyphs;
    os64_font_status_t  allocation_failure; /* reset before allocating operations */

    /* Lives HERE, not on a stack or in FreeType: the library holds this by
     * pointer for its whole life. Upstream gives the struct no typedef of
     * its own — only `FT_Memory`, which is a pointer to it. */
    struct FT_MemoryRec_  ft_memory;
    FT_Library          library;
};

struct os64_font_face
{
    os64_font_engine_t     *engine;
    FT_Face                 ft;
    FT_Int32                load_flags;
    FT_Kerning_Mode         kern_mode;
    os64_font_face_info_t   info;    /* answered from here; open computed it */
};

struct os64_font_glyph
{
    os64_font_engine_t  *engine;
    uint8_t             *coverage;   /* NULL for a zero-area glyph */
    size_t               coverage_bytes;
    uint32_t             width, height, stride;
    int32_t              left, top;
    os64_font_pos_t      advance_x;
    os64_font_rect_t     ink;
};


/* ── allocation, accounting and the block header ───────────────────────── */
/*
 * Engine-owned storage, including Brotli scratch, counts toward engine_stats
 * and the cap. The independent WOFF2 result is caller-owned and separately
 * bounded by OS64_FONT_FILE_MAX. The header costs 16 bytes per block: enough
 * to record the size the caller must be given back at free, and exactly the
 * alignment `max_align_t` wants on x86-64, so a caller that returns aligned
 * storage still hands aligned storage to FreeType.
 */

typedef struct
{
    size_t    size;      /* the total this block cost, header included */
    uint64_t  padding;   /* keeps the payload 16-byte aligned */
} block_header;

#define BLOCK_OVERHEAD  ( sizeof( block_header ) )

_Static_assert( BLOCK_OVERHEAD == 16,
                "the block header must keep the payload max_align_t-aligned" );


static void *engine_alloc( os64_font_engine_t *engine, size_t bytes )
{
    size_t        total;
    block_header *header;

    if ( bytes == 0 || bytes > SIZE_MAX - BLOCK_OVERHEAD )
    {
        engine->allocation_failure = OS64_FONT_LIMIT;
        return NULL;
    }

    total = bytes + BLOCK_OVERHEAD;

    /* Record cap refusals separately: FreeType collapses both failure sources
     * into Out_Of_Memory, but callers need LIMIT to recover cache space. */
    if ( total > engine->cap || engine->live_bytes > engine->cap - total )
    {
        engine->allocation_failure = OS64_FONT_LIMIT;
        return NULL;
    }

    header = engine->memory.alloc( engine->memory.context, total );
    if ( header == NULL )
    {
        engine->allocation_failure = OS64_FONT_NO_MEMORY;
        return NULL;
    }

    header->size = total;
    engine->live_bytes += total;
    if ( engine->live_bytes > engine->peak_bytes )
        engine->peak_bytes = engine->live_bytes;

    return (uint8_t *)header + BLOCK_OVERHEAD;
}


static void engine_free( os64_font_engine_t *engine, void *payload )
{
    block_header *header;
    size_t        total;

    if ( payload == NULL )
        return;

    header = (block_header *)( (uint8_t *)payload - BLOCK_OVERHEAD );
    total  = header->size;

    engine->live_bytes -= total;
    engine->memory.free( engine->memory.context, header, total );
}


static size_t engine_block_size( const void *payload )
{
    const block_header *header =
        (const block_header *)( (const uint8_t *)payload - BLOCK_OVERHEAD );

    return header->size - BLOCK_OVERHEAD;
}


/* FreeType's three memory callbacks. `memory->user` is the engine, which is
 * how per-engine accounting survives a library that has no other way to carry
 * context. */

static void *ft_alloc( FT_Memory memory, long size )
{
    if ( size <= 0 )
        return NULL;
    return engine_alloc( (os64_font_engine_t *)memory->user, (size_t)size );
}


static void ft_free( FT_Memory memory, void *block )
{
    engine_free( (os64_font_engine_t *)memory->user, block );
}


static void *ft_realloc( FT_Memory memory, long cur_size, long new_size,
                         void *block )
{
    os64_font_engine_t *engine = (os64_font_engine_t *)memory->user;
    void               *fresh;
    size_t              keep;

    (void)cur_size;   /* the block's own header is the authority on its size */

    if ( new_size <= 0 )
    {
        engine_free( engine, block );
        return NULL;
    }
    if ( block == NULL )
        return engine_alloc( engine, (size_t)new_size );

    fresh = engine_alloc( engine, (size_t)new_size );
    if ( fresh == NULL )
        return NULL;      /* THE OLD BLOCK IS STILL THE CALLER'S, untouched */

    keep = engine_block_size( block );
    if ( keep > (size_t)new_size )
        keep = (size_t)new_size;

    __builtin_memcpy( fresh, block, keep );
    engine_free( engine, block );
    return fresh;
}


/* ── translating FreeType's failures ───────────────────────────────────── */
/*
 * The distinction the contract cares about is WHOSE fault it is, and
 * FreeType's error space answers that if it is read carefully. A format no
 * driver claims is something os64 chose not to support; a format a driver
 * claimed and then could not parse is a broken file.
 */

static os64_font_status_t status_for( const os64_font_engine_t *engine,
                                       FT_Error error )
{
    switch ( error )
    {
    case FT_Err_Ok:
        return OS64_FONT_OK;

    case FT_Err_Out_Of_Memory:
        return engine->allocation_failure == OS64_FONT_LIMIT
                   ? OS64_FONT_LIMIT : OS64_FONT_NO_MEMORY;

    case FT_Err_Unknown_File_Format:
    case FT_Err_Unimplemented_Feature:
    case FT_Err_Invalid_Pixel_Size:
        return OS64_FONT_UNSUPPORTED;

    case FT_Err_Invalid_Argument:
    case FT_Err_Invalid_Face_Handle:
    case FT_Err_Invalid_Size_Handle:
    case FT_Err_Invalid_Slot_Handle:
    case FT_Err_Invalid_Library_Handle:
        return OS64_FONT_BAD_ARGUMENT;

    case FT_Err_Invalid_Glyph_Index:
    case FT_Err_Invalid_Character_Code:
        return OS64_FONT_MISSING;

    case FT_Err_Cannot_Open_Resource:
    case FT_Err_Invalid_File_Format:
    case FT_Err_Invalid_Version:
    case FT_Err_Invalid_Table:
    case FT_Err_Invalid_Offset:
    case FT_Err_Table_Missing:
    case FT_Err_Invalid_Stream_Operation:
    case FT_Err_Invalid_Stream_Seek:
    case FT_Err_Invalid_Stream_Skip:
    case FT_Err_Invalid_Stream_Read:
    case FT_Err_Invalid_Frame_Operation:
    case FT_Err_Invalid_Frame_Read:
    case FT_Err_Invalid_Composite:
    case FT_Err_Invalid_Outline:
    case FT_Err_Too_Many_Hints:
        return OS64_FONT_MALFORMED;

    default:
        /* Deliberately not a catch-all for the cases above: a status of
         * ENGINE_ERROR means "upstream refused and os64 has no better word
         * for it", which is a lead rather than a shrug. */
        return OS64_FONT_ENGINE_ERROR;
    }
}


/* ── names ─────────────────────────────────────────────────────────────── */
/*
 * Read the face's own name table rather than FreeType's ASCII flattening of
 * it, so a family called "Kožená" reaches a settings list as its own name
 * instead of as "Ko?en?". Only Unicode-encoded entries are decoded; a face
 * whose names exist solely in a legacy platform encoding falls back to
 * FreeType's copy, which is ASCII and honest about it.
 */

#define REPLACEMENT  0xFFFDu     /* U+FFFD, what undecodable input becomes */

static int name_is_unicode( const FT_SfntName *name )
{
    if ( name->platform_id == TT_PLATFORM_APPLE_UNICODE )
        return 1;
    if ( name->platform_id == TT_PLATFORM_MICROSOFT )
        return name->encoding_id == TT_MS_ID_UNICODE_CS ||
               name->encoding_id == TT_MS_ID_UCS_4;
    return 0;
}


/* Append one scalar as UTF-8. Returns 0 when it did not fit, which is how
 * truncation stays on a scalar boundary: a partial sequence is never
 * written, so the result is always decodable. */
static int utf8_append( char *out, size_t cap, size_t *used, uint32_t scalar )
{
    size_t need = scalar < 0x80u     ? 1
                : scalar < 0x800u    ? 2
                : scalar < 0x10000u  ? 3
                :                      4;

    if ( *used + need + 1 > cap )      /* +1: the NUL always has its place */
        return 0;

    switch ( need )
    {
    case 1:
        out[( *used )++] = (char)scalar;
        break;
    case 2:
        out[( *used )++] = (char)( 0xC0u | ( scalar >> 6 ) );
        out[( *used )++] = (char)( 0x80u | ( scalar & 0x3Fu ) );
        break;
    case 3:
        out[( *used )++] = (char)( 0xE0u | ( scalar >> 12 ) );
        out[( *used )++] = (char)( 0x80u | ( ( scalar >> 6 ) & 0x3Fu ) );
        out[( *used )++] = (char)( 0x80u | ( scalar & 0x3Fu ) );
        break;
    default:
        out[( *used )++] = (char)( 0xF0u | ( scalar >> 18 ) );
        out[( *used )++] = (char)( 0x80u | ( ( scalar >> 12 ) & 0x3Fu ) );
        out[( *used )++] = (char)( 0x80u | ( ( scalar >> 6 ) & 0x3Fu ) );
        out[( *used )++] = (char)( 0x80u | ( scalar & 0x3Fu ) );
        break;
    }
    return 1;
}


/* UTF-16BE (the name table's encoding) to UTF-8. An unpaired surrogate is
 * data somebody wrote wrong, not a reason to refuse the font, so it becomes
 * U+FFFD and the walk continues. */
static int utf16be_to_utf8( const FT_Byte *in, FT_UInt in_len,
                            char *out, size_t cap )
{
    size_t  used      = 0;
    int     truncated = 0;
    FT_UInt i         = 0;

    while ( i + 1 < in_len )
    {
        uint32_t unit = (uint32_t)( in[i] << 8 | in[i + 1] );
        uint32_t scalar;


        i += 2;

        if ( unit >= 0xD800u && unit <= 0xDBFFu )
        {
            uint32_t low = ( i + 1 < in_len )
                         ? (uint32_t)( in[i] << 8 | in[i + 1] )
                         : 0;


            if ( low >= 0xDC00u && low <= 0xDFFFu )
            {
                scalar = 0x10000u + ( ( unit - 0xD800u ) << 10 )
                                  + ( low - 0xDC00u );
                i += 2;
            }
            else
                scalar = REPLACEMENT;
        }
        else if ( unit >= 0xDC00u && unit <= 0xDFFFu )
            scalar = REPLACEMENT;
        else
            scalar = unit;

        if ( scalar == 0 )             /* an embedded NUL ends the string */
        {
            out[used] = '\0';
            return 0;
        }

        if ( !utf8_append( out, cap, &used, scalar ) )
        {
            truncated = 1;
            break;
        }
    }

    /* An odd trailing byte is a malformed entry; say so rather than dropping
     * it silently. */
    if ( !truncated && i + 1 == in_len && in_len % 2 == 1 )
    {
        if ( !utf8_append( out, cap, &used, REPLACEMENT ) )
            truncated = 1;
    }

    out[used] = '\0';
    return truncated;
}


/* ASCII already IS UTF-8, so FreeType's flattened name needs copying and
 * nothing else — except for the bytes above 0x7F it should never produce.
 * Those become U+FFFD rather than an invalid UTF-8 sequence. */
static int ascii_to_utf8( const char *in, char *out, size_t cap )
{
    size_t used = 0;

    for ( ; in != NULL && *in != '\0'; in++ )
    {
        unsigned char c = (unsigned char)*in;


        if ( !utf8_append( out, cap, &used,
                           c < 0x80u ? (uint32_t)c : REPLACEMENT ) )
        {
            out[used] = '\0';
            return 1;
        }
    }
    out[used] = '\0';
    return 0;
}


/* Score a candidate name entry. Higher wins; zero means "not usable". The
 * shape of the preference is upstream's own: a typographic family name (16)
 * describes the family a person means, while the legacy family name (1) was
 * bent for four-style menus in 1990s applications. Microsoft en-US and
 * Unicode-platform language zero are deterministic preferences, not an
 * inference about a font designer's language or the encoding of its label. */
static unsigned name_score( const FT_SfntName *name,
                            FT_UShort preferred, FT_UShort legacy )
{
    unsigned score;

    if ( !name_is_unicode( name ) || name->string == NULL ||
         name->string_len == 0 )
        return 0;

    if ( name->name_id == preferred )
        score = 200;
    else if ( name->name_id == legacy )
        score = 100;
    else
        return 0;

    if ( name->platform_id == TT_PLATFORM_MICROSOFT )
        score += 20;

    if ( ( name->platform_id == TT_PLATFORM_MICROSOFT &&
           name->language_id == TT_MS_LANGID_ENGLISH_UNITED_STATES ) ||
         ( name->platform_id == TT_PLATFORM_APPLE_UNICODE &&
           name->language_id == TT_MAC_LANGID_ENGLISH ) )
        score += 10;

    return score;
}


static int face_name( FT_Face ft, FT_UShort preferred, FT_UShort legacy,
                      const char *fallback, char *out, size_t cap )
{
    FT_SfntName best       = { 0, 0, 0, 0, NULL, 0 };
    unsigned    best_score = 0;
    FT_UInt     count      = FT_Get_Sfnt_Name_Count( ft );

    for ( FT_UInt i = 0; i < count; i++ )
    {
        FT_SfntName name;
        unsigned    score;


        if ( FT_Get_Sfnt_Name( ft, i, &name ) != FT_Err_Ok )
            continue;

        score = name_score( &name, preferred, legacy );
        if ( score > best_score )
        {
            best_score = score;
            best       = name;
        }
    }

    if ( best_score > 0 )
        return utf16be_to_utf8( best.string, best.string_len, out, cap );

    /* No Unicode name entry. FreeType's flattened copy is all there is, and
     * an absent name stays empty so a settings list can show the file name
     * instead of inventing one. */
    return ascii_to_utf8( fallback, out, cap );
}


/* ── charmap selection ─────────────────────────────────────────────────── */
/* Full-repertoire formats outrank BMP maps regardless of their platform.
 * Unicode-platform IDs also describe BMP and variation-selector maps, so
 * platform alone cannot establish coverage or selectability. */

static int select_unicode_charmap( FT_Face ft )
{
    FT_CharMap best     = NULL;
    unsigned   best_rank = 0;

    for ( FT_Int i = 0; i < ft->num_charmaps; i++ )
    {
        FT_CharMap map = ft->charmaps[i];
        unsigned   rank;


        if ( map->encoding != FT_ENCODING_UNICODE )
            continue;
        FT_Long format = FT_Get_CMap_Format( map );
        if ( format == 14 )             /* variation selectors, not a base map */
            continue;

        if ( map->platform_id == TT_PLATFORM_MICROSOFT &&
             map->encoding_id == TT_MS_ID_UCS_4 )
            rank = 40;
        else if ( map->platform_id == TT_PLATFORM_APPLE_UNICODE )
            rank = 30;
        else if ( map->platform_id == TT_PLATFORM_MICROSOFT &&
                  map->encoding_id == TT_MS_ID_UNICODE_CS )
            rank = 20;
        else
            rank = 10;

        if ( format == 8 || format == 10 || format == 12 || format == 13 )
            rank += 100;

        if ( rank > best_rank )
        {
            best_rank = rank;
            best      = map;
        }
    }

    if ( best == NULL )
        return 0;

    return FT_Set_Charmap( ft, best ) == FT_Err_Ok;
}


/* ── engine operations ─────────────────────────────────────────────────── */

static os64_font_status_t engine_create( const os64_font_engine_options_t *options,
                                         os64_font_engine_t **out )
{
    /* Zeroed whole: this is copied into the real engine below, so a field
     * left unset here would be read before it was ever written. */
    os64_font_engine_t  bootstrap = { 0 };
    os64_font_engine_t *engine;
    size_t              cap;
    FT_Error            error;

    if ( out == NULL )
        return OS64_FONT_BAD_ARGUMENT;
    *out = NULL;

    if ( options == NULL || options->memory.alloc == NULL ||
         options->memory.free == NULL )
        return OS64_FONT_BAD_ARGUMENT;

    cap = options->memory_cap;
    if ( cap == 0 )
        cap = OS64_FONT_MEMORY_DEFAULT;
    else if ( cap > OS64_FONT_MEMORY_MAX )
        return OS64_FONT_BAD_ARGUMENT;

    /* The engine's own block has to be accounted for by an engine that does
     * not exist yet, so accounting starts on the stack and moves in. */
    bootstrap.memory = options->memory;
    bootstrap.cap    = cap;

    engine = engine_alloc( &bootstrap, sizeof( *engine ) );
    if ( engine == NULL )
        return bootstrap.allocation_failure;

    *engine = bootstrap;

    engine->ft_memory.user    = engine;
    engine->ft_memory.alloc   = ft_alloc;
    engine->ft_memory.free    = ft_free;
    engine->ft_memory.realloc = ft_realloc;

    /* FT_New_Library rather than FT_Init_FreeType: the latter builds an
     * FT_Memory from a process-wide heap, which is the one thing this
     * backend must not have. The modules come from os64_ftmodule.h. */
    error = FT_New_Library( &engine->ft_memory, &engine->library );
    if ( error != FT_Err_Ok )
    {
        os64_font_status_t status = status_for( engine, error );
        engine_free( &bootstrap, engine );
        return status;
    }

    /* The void module installer continues after allocation failures. Reject
     * that incomplete engine instead of silently losing a driver or renderer. */
    FT_Add_Default_Modules( engine->library );
    if ( engine->allocation_failure != OS64_FONT_OK )
    {
        os64_font_status_t status = engine->allocation_failure;
        FT_Done_Library( engine->library );
        engine_free( &bootstrap, engine );
        return status;
    }

    *out = engine;
    return OS64_FONT_OK;
}


static os64_font_status_t engine_destroy( os64_font_engine_t *engine )
{
    os64_font_engine_t bootstrap;

    if ( engine == NULL )
        return OS64_FONT_OK;

    /* A live child holds a pointer into this engine's accounting, so tearing
     * the engine down under it would leave that child valid-looking and
     * lethal. Refusing changes nothing, which is what BUSY promises. */
    if ( engine->live_faces != 0 || engine->live_glyphs != 0 )
        return OS64_FONT_BUSY;

    FT_Done_Library( engine->library );

    /* The engine's own block is the last thing accounted for, so free it
     * through a copy: `engine_free` writes to the engine it is given. */
    bootstrap = *engine;
    engine_free( &bootstrap, engine );
    return OS64_FONT_OK;
}


static os64_font_status_t engine_stats( os64_font_engine_t *engine,
                                        os64_font_engine_stats_t *out )
{
    if ( out != NULL )
    {
        out->live_bytes  = 0;
        out->peak_bytes  = 0;
        out->live_faces  = 0;
        out->live_glyphs = 0;
    }
    if ( engine == NULL || out == NULL )
        return OS64_FONT_BAD_ARGUMENT;

    out->live_bytes  = engine->live_bytes;
    out->peak_bytes  = engine->peak_bytes;
    out->live_faces  = engine->live_faces;
    out->live_glyphs = engine->live_glyphs;
    return OS64_FONT_OK;
}


/* ── face operations ───────────────────────────────────────────────────── */

static int has_table( FT_Face ft, FT_ULong tag )
{
    FT_ULong length = 0;

    return FT_Load_Sfnt_Table( ft, tag, 0, NULL, &length ) == FT_Err_Ok;
}


/* The face's average advance and the width of its glyphs' box, at its size
 * (os64_font_face_info_t): OS/2's xAvgCharWidth and head's bounding box,
 * scaled as FreeType scales every horizontal metric. A face without an
 * average answers its '0''s advance, unhinted, or else its widest advance,
 * and a box of 0, which says the average is not its own; a face with an
 * average and no box answers its widest advance for the box. */
static void face_widths( FT_Face ft, os64_font_face_t *face )
{
    FT_Fixed  scale = ft->size->metrics.x_scale;
    FT_Pos    widest = ft->size->metrics.max_advance;
    TT_OS2   *os2 = (TT_OS2 *)FT_Get_Sfnt_Table( ft, FT_SFNT_OS2 );
    FT_Pos    avg = 0, box = 0;
    int       own;

    if ( os2 != NULL && os2->version != 0xFFFFU && os2->xAvgCharWidth > 0 )
        avg = FT_MulFix( os2->xAvgCharWidth, scale );
    own = avg > 0;
    if ( avg <= 0 )
    {
        FT_UInt  zero = FT_Get_Char_Index( ft, '0' );

        if ( zero != 0 &&
             FT_Load_Glyph( ft, zero, FT_LOAD_NO_BITMAP | FT_LOAD_NO_HINTING ) == FT_Err_Ok )
            avg = ft->glyph->advance.x;
    }
    if ( ft->bbox.xMax > ft->bbox.xMin )
        box = FT_MulFix( ft->bbox.xMax - ft->bbox.xMin, scale );
    face->info.avg_advance = (os64_font_pos_t)( avg > 0 ? avg : ( widest > 0 ? widest : 0 ) );
    face->info.max_extent  = (os64_font_pos_t)( !own ? 0 : box > 0 ? box : ( widest > 0 ? widest : 0 ) );
}


/* The GX driver inspects fvar during FT_New_Memory_Face. Classify the
 * directory before dispatch, including on the legacy static-only path.
 * Static files retain the driver's directory tolerance. */
typedef struct {
    const uint8_t *p;
    size_t len;
} axis_table;

static uint16_t axis_u16( const uint8_t *p )
{
    return (uint16_t)( p[0] << 8 | p[1] );
}

static uint32_t axis_u32( const uint8_t *p )
{
    return (uint32_t)axis_u16( p ) << 16 | axis_u16( p + 2 );
}

static int axis_tag_valid( uint32_t tag )
{
    for ( unsigned i = 0; i < 4; ++i, tag >>= 8 )
        if ( (tag & 255) < 32 || (tag & 255) > 126 )
            return 0;
    return 1;
}

static os64_font_status_t check_avar( axis_table t, unsigned axes )
{
    if ( !t.p )
        return OS64_FONT_OK;
    if ( t.len < 8 || axis_u16( t.p + 6 ) != axes )
        return OS64_FONT_MALFORMED;
    if ( axis_u32( t.p ) != 0x10000 )
        return OS64_FONT_UNSUPPORTED;
    size_t at = 8;
    for ( unsigned i = 0; i < axes; ++i )
    {
        if ( t.len - at < 2 )
            return OS64_FONT_MALFORMED;
        unsigned count = axis_u16( t.p + at );
        at += 2;
        /* An axis with no map pairs keeps default normalization. */
        if ( !count )
            continue;
        if ( count < 3 || count > (t.len - at) / 4 )
            return OS64_FONT_MALFORMED;
        int from = -16385, to = -16385, zero = 0;
        for ( unsigned j = 0; j < count; ++j, at += 4 )
        {
            int x = (int16_t)axis_u16( t.p + at );
            int y = (int16_t)axis_u16( t.p + at + 2 );
            if ( x <= from || y < to || (!j && (x != -16384 || y != -16384)) )
                return OS64_FONT_MALFORMED;
            zero |= x == 0 && y == 0;
            from = x;
            to = y;
        }
        if ( !zero || from != 16384 || to != 16384 )
            return OS64_FONT_MALFORMED;
    }
    return OS64_FONT_OK;
}

static os64_font_status_t check_gvar( axis_table t, unsigned axes, unsigned glyphs )
{
    if ( !t.p )
        return OS64_FONT_UNSUPPORTED;
    if ( t.len < 20 || axis_u16( t.p + 4 ) != axes ||
         !glyphs || axis_u16( t.p + 12 ) != glyphs )
        return OS64_FONT_MALFORMED;
    if ( axis_u32( t.p ) != 0x10000 )
        return OS64_FONT_UNSUPPORTED;
    unsigned tuples = axis_u16( t.p + 6 );
    size_t shared = axis_u32( t.p + 8 ), data = axis_u32( t.p + 16 );
    unsigned stride = (axis_u16( t.p + 14 ) & 1) ? 4 : 2;
    size_t end = 20 + (glyphs + 1) * stride;
    if ( tuples > 4095 || data < end || data > t.len ||
         ( tuples && (shared < end || shared > t.len || tuples * axes * 2 > t.len - shared) ) )
        return OS64_FONT_MALFORMED;
    size_t previous = 0;
    for ( unsigned i = 0; i <= glyphs; ++i )
    {
        const uint8_t *p = t.p + 20 + i * stride;
        size_t offset = stride == 4 ? axis_u32( p ) : 2u * axis_u16( p );
        if ( offset < previous || offset > t.len - data )
            return OS64_FONT_MALFORMED;
        previous = offset;
    }
    return OS64_FONT_OK;
}

static os64_font_status_t inspect_axes( const uint8_t *bytes, size_t length,
                                       os64_font_instance_t *instance )
{
    if ( length < 12 )
        return OS64_FONT_OK;
    unsigned count = axis_u16( bytes + 4 );
    int variable = 0;
    for ( unsigned i = 0; i < count && i < (length - 12) / 16; ++i )
    {
        uint32_t tag = axis_u32( bytes + 12 + 16 * i );
        if ( tag == TTAG_CFF2 || tag == FT_MAKE_TAG( 'V','A','R','C' ) )
            return OS64_FONT_UNSUPPORTED;
        variable |= tag == TTAG_fvar;
    }
    if ( !variable )
        return OS64_FONT_OK;
    if ( !instance || (axis_u32( bytes ) != 0x10000 && axis_u32( bytes ) != TTAG_true) )
        return OS64_FONT_UNSUPPORTED;
    if ( count > 4095 )
        return OS64_FONT_LIMIT;
    size_t end = 12 + 16 * count;
    if ( end > length )
        return OS64_FONT_MALFORMED;

    axis_table f = {0}, g = {0}, a = {0}, maxp = {0};
    int glyf = 0, loca = 0;
    uint32_t previous = 0;
    for ( unsigned i = 0; i < count; ++i )
    {
        const uint8_t *e = bytes + 12 + 16 * i;
        uint32_t tag = axis_u32( e );
        size_t off = axis_u32( e + 8 ), len = axis_u32( e + 12 );
        /* SFNT directory order makes duplicate detection linear. */
        if ( tag <= previous || off < end || off > length || len > length - off )
            return OS64_FONT_MALFORMED;
        previous = tag;
        axis_table t = { bytes + off, len };
        switch ( tag )
        {
        case TTAG_fvar: f = t; break;
        case TTAG_gvar: g = t; break;
        case TTAG_avar: a = t; break;
        case TTAG_maxp: maxp = t; break;
        case TTAG_glyf: glyf = 1; break;
        case TTAG_loca: loca = len != 0; break;
        case TTAG_CFF: return OS64_FONT_UNSUPPORTED;
        }
    }
    if ( !glyf || !loca || maxp.len < 6 || f.len < 16 )
        return OS64_FONT_MALFORMED;
    if ( axis_u32( f.p ) != 0x10000 )
        return OS64_FONT_UNSUPPORTED;
    unsigned off = axis_u16( f.p + 4 ), n = axis_u16( f.p + 8 );
    unsigned named = axis_u16( f.p + 12 ), size = axis_u16( f.p + 14 );
    if ( n > OS64_FONT_AXES_MAX || named > 256 )
        return OS64_FONT_LIMIT;
    if ( !n || off < 16 || axis_u16( f.p + 10 ) != 20 ||
         (size != 4 + 4*n && size != 6 + 4*n) ||
         off + 20*n + named*size > f.len )
        return OS64_FONT_MALFORMED;
    instance->count = n;
    for ( unsigned i = 0; i < n; ++i )
    {
        const uint8_t *p = f.p + off + 20*i;
        os64_font_axis_t *axis = &instance->axes[i];
        axis->tag = axis_u32( p );
        axis->minimum = (int32_t)axis_u32( p + 4 );
        axis->def = (int32_t)axis_u32( p + 8 );
        axis->maximum = (int32_t)axis_u32( p + 12 );
        if ( !axis_tag_valid( axis->tag ) || axis->minimum > axis->def ||
             axis->def > axis->maximum )
            return OS64_FONT_MALFORMED;
        for ( unsigned j = 0; j < i; ++j )
            if ( instance->axes[j].tag == axis->tag )
                return OS64_FONT_MALFORMED;
    }
    os64_font_status_t st = check_gvar( g, n, axis_u16( maxp.p + 4 ) );
    return st == OS64_FONT_OK ? check_avar( a, n ) : st;
}

static os64_font_status_t select_instance( os64_font_engine_t *engine, FT_Face face,
                                           const os64_font_setting_t *settings, size_t count,
                                           os64_font_instance_t *instance )
{
    FT_MM_Var *mm = NULL;
    FT_Fixed design[OS64_FONT_AXES_MAX], blend[OS64_FONT_AXES_MAX];
    unsigned n = instance->count;
    FT_Error error = FT_Get_MM_Var( face, &mm );
    if ( error )
        return status_for( engine, error );
    int valid = mm->num_axis == n;
    for ( unsigned i = 0; valid && i < n; ++i )
    {
        os64_font_axis_t *a = &instance->axes[i];
        FT_Var_Axis *axis = &mm->axis[i];
        valid = axis->tag == a->tag && axis->minimum == a->minimum &&
                axis->def == a->def && axis->maximum == a->maximum;
        int32_t value = a->def;
        for ( size_t j = 0; j < count; ++j )
            if ( settings[j].tag == a->tag )
                value = settings[j].value;
        a->value = value < a->minimum ? a->minimum : value > a->maximum ? a->maximum : value;
        design[i] = a->value;
    }
    FT_Done_MM_Var( engine->library, mm );
    if ( !valid )
        return OS64_FONT_MALFORMED;
    error = FT_Set_Var_Design_Coordinates( face, n, design );
    if ( !error ) error = FT_Get_Var_Design_Coordinates( face, n, design );
    if ( !error ) error = FT_Get_Var_Blend_Coordinates( face, n, blend );
    if ( error )
        return status_for( engine, error );
    for ( unsigned i = 0; i < n; ++i )
    {
        if ( design[i] != instance->axes[i].value || blend[i] < -65536 || blend[i] > 65536 )
            return OS64_FONT_MALFORMED;
        instance->axes[i].normalized = (int32_t)blend[i];
    }
    return OS64_FONT_OK;
}


static os64_font_status_t open_face( os64_font_engine_t *engine,
                                     const uint8_t *bytes, size_t length,
                                     const os64_font_face_options_t *options,
                                     const os64_font_setting_t *settings, size_t count,
                                     os64_font_instance_t *instance, os64_font_face_t **out )
{
    os64_font_face_t   *face;
    FT_Face             ft = NULL;
    FT_Error            error;
    os64_font_status_t  status;
    os64_font_pos_t     ascent, descent, line_height;
    int                 cut;

    if ( out == NULL )
        return OS64_FONT_BAD_ARGUMENT;
    *out = NULL;

    if ( engine == NULL || bytes == NULL || options == NULL )
        return OS64_FONT_BAD_ARGUMENT;
    if ( options->pixel_height == 0 ||
         options->pixel_height > OS64_FONT_PIXEL_MAX )
        return OS64_FONT_BAD_ARGUMENT;
    if ( options->hint != OS64_FONT_HINT_NORMAL &&
         options->hint != OS64_FONT_HINT_NONE )
        return OS64_FONT_BAD_ARGUMENT;
    if ( length == 0 )
        return OS64_FONT_BAD_ARGUMENT;

    /* Cheap refusals before any parse: a 40 MiB "font" should cost a
     * comparison, not a walk through somebody's tables. */
    if ( length > OS64_FONT_FILE_MAX )
        return OS64_FONT_LIMIT;
    if ( engine->live_faces >= OS64_FONT_FACE_MAX )
        return OS64_FONT_LIMIT;

    /* A one-face TTC is still a collection; face count is not its format. */
    if ( length >= 4 && __builtin_memcmp( bytes, "ttcf", 4 ) == 0 )
        return OS64_FONT_UNSUPPORTED;

    status = inspect_axes( bytes, length, instance );
    if ( status != OS64_FONT_OK )
        return status;

    engine->allocation_failure = OS64_FONT_OK;
    face = engine_alloc( engine, sizeof( *face ) );
    if ( face == NULL )
        return engine->allocation_failure;

    error = FT_New_Memory_Face( engine->library, bytes, (FT_Long)length, 0, &ft );
    if ( error != FT_Err_Ok )
    {
        status = status_for( engine, error );
        goto fail;
    }

    /* Verify that the driver saw the same kind of face as the directory. */
    int variable = instance && instance->count;
    if ( !FT_IS_SFNT( ft ) || ft->num_faces > 1 ||
         !!has_table( ft, TTAG_fvar ) != variable ||
         !!FT_HAS_MULTIPLE_MASTERS( ft ) != variable ||
         has_table( ft, TTAG_CFF2 ) || !FT_IS_SCALABLE( ft ) )
    {
        status = OS64_FONT_UNSUPPORTED;
        goto fail;
    }
    if ( variable )
    {
        status = select_instance( engine, ft, settings, count, instance );
        if ( status != OS64_FONT_OK || engine->allocation_failure != OS64_FONT_OK )
            goto fail;
    }

    /* Without a Unicode map there is no way to answer the only lookup this
     * contract has. Falling back to a symbol map would answer a DIFFERENT
     * question with the same glyph indices. */
    if ( !select_unicode_charmap( ft ) )
    {
        status = OS64_FONT_UNSUPPORTED;
        goto fail;
    }

    error = FT_Set_Pixel_Sizes( ft, 0, options->pixel_height );
    if ( error != FT_Err_Ok )
    {
        status = status_for( engine, error );
        goto fail;
    }

    /* The driver caches even a failed first HVAR/VVAR read and can
     * return a successful glyph load. Trigger it while the face is
     * private so a memory refusal discards the cached fallback too. */
    if ( variable && (has_table( ft, TTAG_HVAR ) || has_table( ft, TTAG_VVAR )) )
    {
        error = FT_Load_Glyph( ft, 0, FT_LOAD_NO_HINTING | FT_LOAD_NO_BITMAP | FT_LOAD_NO_AUTOHINT );
        if ( error || engine->allocation_failure != OS64_FONT_OK )
        {
            status = status_for( engine, error );
            goto fail;
        }
    }

    face->engine = engine;
    face->ft     = ft;

    /* FT_LOAD_NO_BITMAP even though embedded bitmap support is compiled out:
     * the flag says what this backend wants of a font, and it keeps saying it
     * if that option is ever turned back on. */
    if ( options->hint == OS64_FONT_HINT_NONE )
        face->load_flags = FT_LOAD_NO_BITMAP | FT_LOAD_NO_HINTING |
                           FT_LOAD_NO_AUTOHINT | FT_LOAD_TARGET_NORMAL;
    else
        face->load_flags = FT_LOAD_NO_BITMAP | FT_LOAD_TARGET_NORMAL;

    /* KERNING IS REPORTED UNROUNDED, in both hinting modes.
     *
     * `FT_KERNING_DEFAULT` would grid-fit it to whole pixels and, below
     * 25ppem, scale it down by a heuristic from the days when FreeType's
     * callers drew at integer positions. Both throw information away that
     * the caller cannot get back: at 32 pixels Source Sans 3 tucks "AV" by
     * about seven hundredths of an em, which rounds to nothing at all — and
     * a line of text whose every small kern rounded to zero is a line that
     * silently lost its spacing.
     *
     * 26.6 exists precisely so the fraction survives the trip. Where to round
     * is a decision about a SURFACE, and this backend does not have one. */
    face->kern_mode = FT_KERNING_UNFITTED;

    ascent  = (os64_font_pos_t)ft->size->metrics.ascender;
    descent = (os64_font_pos_t)-ft->size->metrics.descender;
    if ( ascent < 0 )
        ascent = 0;
    if ( descent < 0 )
        descent = 0;

    /* A face whose declared line height is less than its own ascent plus
     * descent would make consecutive lines overlap. The contract's floor is
     * applied here so no consumer has to know that some fonts do this. */
    line_height = (os64_font_pos_t)ft->size->metrics.height;
    if ( line_height < ascent + descent )
        line_height = ascent + descent;

    face->info.glyph_count = (uint32_t)( ft->num_glyphs < 0 ? 0 : ft->num_glyphs );
    face->info.flags       = 0;
    face->info.ascent      = ascent;
    face->info.descent     = descent;
    face->info.line_height = line_height;
    face_widths( ft, face );

    if ( FT_IS_FIXED_WIDTH( ft ) )
        face->info.flags |= OS64_FONT_FACE_FIXED_WIDTH;

    /* Both names are read before either verdict is used: a truncated style
     * must set the flag even when the family fitted. */
    cut  = face_name( ft, TT_NAME_ID_TYPOGRAPHIC_FAMILY, TT_NAME_ID_FONT_FAMILY,
                      ft->family_name, face->info.family,
                      sizeof( face->info.family ) );
    cut |= face_name( ft, TT_NAME_ID_TYPOGRAPHIC_SUBFAMILY,
                      TT_NAME_ID_FONT_SUBFAMILY, ft->style_name,
                      face->info.style, sizeof( face->info.style ) );
    if ( cut )
        face->info.flags |= OS64_FONT_FACE_NAME_TRUNCATED;

    /* Name strings are loaded lazily. FreeType can suppress a failed read
     * allocation and return an empty record, which is not a usable fallback
     * decision: callers must be able to retry after recovering memory. */
    if ( engine->allocation_failure != OS64_FONT_OK )
    {
        status = engine->allocation_failure;
        goto fail;
    }

    engine->live_faces++;
    *out = face;
    return OS64_FONT_OK;

fail:
    if ( ft != NULL )
        FT_Done_Face( ft );
    engine_free( engine, face );
    return engine->allocation_failure != OS64_FONT_OK ? engine->allocation_failure : status;
}


static os64_font_status_t face_open( os64_font_engine_t *engine,
                                     const uint8_t *bytes, size_t length,
                                     const os64_font_face_options_t *options,
                                     os64_font_face_t **out )
{
    return open_face( engine, bytes, length, options, NULL, 0, NULL, out );
}

static os64_font_status_t face_open_instance( os64_font_engine_t *engine,
                                     const uint8_t *bytes, size_t length,
                                     const os64_font_face_options_t *options,
                                     const os64_font_setting_t *settings, size_t count,
                                     os64_font_instance_t *instance, os64_font_face_t **out )
{
    if ( out ) *out = NULL;
    if ( instance ) *instance = (os64_font_instance_t){0};
    if ( !instance || !out || (count && !settings) )
        return OS64_FONT_BAD_ARGUMENT;
    if ( count > OS64_FONT_AXES_MAX )
        return OS64_FONT_LIMIT;
    for ( size_t i = 0; i < count; ++i )
    {
        if ( !axis_tag_valid( settings[i].tag ) )
            return OS64_FONT_BAD_ARGUMENT;
        for ( size_t j = 0; j < i; ++j )
            if ( settings[i].tag == settings[j].tag )
                return OS64_FONT_BAD_ARGUMENT;
    }
    os64_font_status_t status = open_face( engine, bytes, length, options, settings, count, instance, out );
    if ( status != OS64_FONT_OK )
        *instance = (os64_font_instance_t){0};
    return status;
}


static void face_close( os64_font_face_t *face )
{
    os64_font_engine_t *engine;

    if ( face == NULL )
        return;

    engine = face->engine;
    FT_Done_Face( face->ft );
    engine->live_faces--;
    engine_free( engine, face );
}


static os64_font_status_t face_info( os64_font_face_t *face,
                                     os64_font_face_info_t *out )
{
    if ( out != NULL )
        __builtin_memset( out, 0, sizeof( *out ) );
    if ( face == NULL || out == NULL )
        return OS64_FONT_BAD_ARGUMENT;

    *out = face->info;
    return OS64_FONT_OK;
}


static os64_font_status_t lookup( os64_font_face_t *face, uint32_t scalar,
                                  uint32_t *glyph_index )
{
    FT_UInt index;

    if ( glyph_index != NULL )
        *glyph_index = 0;
    if ( face == NULL || glyph_index == NULL )
        return OS64_FONT_BAD_ARGUMENT;

    /* A surrogate is half of a UTF-16 encoding and never a scalar value;
     * anything above U+10FFFF is not Unicode at all. Both are the caller
     * having decoded badly, which is a different problem from a font that
     * simply lacks the character. */
    if ( scalar > 0x10FFFFu || ( scalar >= 0xD800u && scalar <= 0xDFFFu ) )
        return OS64_FONT_BAD_ARGUMENT;

    index = FT_Get_Char_Index( face->ft, scalar );
    if ( index == 0 )
        return OS64_FONT_MISSING;

    *glyph_index = (uint32_t)index;
    return OS64_FONT_OK;
}


static int glyph_index_ok( const os64_font_face_t *face, uint32_t index )
{
    return index != 0 && index < face->info.glyph_count;
}


static os64_font_status_t pair_adjust( os64_font_face_t *face, uint32_t left,
                                       uint32_t right, os64_font_pos_t *delta_x )
{
    FT_Vector kerning;
    FT_Error  error;
    os64_font_engine_t *engine;

    if ( delta_x != NULL )
        *delta_x = 0;
    if ( face == NULL || delta_x == NULL )
        return OS64_FONT_BAD_ARGUMENT;
    if ( !glyph_index_ok( face, left ) || !glyph_index_ok( face, right ) )
        return OS64_FONT_BAD_ARGUMENT;

    /* Upstream picks between the legacy `kern` table and GPOS pair values and
     * never sums them, which is the precedence the contract asks for. It is
     * pair kerning and nothing more: no contextual positioning is implied by
     * a non-zero answer here. */
    engine = face->engine;
    engine->allocation_failure = OS64_FONT_OK;
    error = FT_Get_Kerning( face->ft, left, right, face->kern_mode, &kerning );
    if ( error != FT_Err_Ok )
        return status_for( engine, error );

    if ( kerning.x < INT32_MIN || kerning.x > INT32_MAX )
        return OS64_FONT_LIMIT;

    *delta_x = (os64_font_pos_t)kerning.x;
    return OS64_FONT_OK;
}


/* ── rendering ─────────────────────────────────────────────────────────── */

static os64_font_status_t render( os64_font_face_t *face, uint32_t glyph_index,
                                  os64_font_glyph_t **out )
{
    os64_font_engine_t *engine;
    os64_font_glyph_t  *glyph;
    FT_GlyphSlot        slot;
    FT_Error            error;
    uint32_t            width, height;
    size_t              bytes;
    int64_t             left, top;

    if ( out == NULL )
        return OS64_FONT_BAD_ARGUMENT;
    *out = NULL;

    if ( face == NULL || !glyph_index_ok( face, glyph_index ) )
        return OS64_FONT_BAD_ARGUMENT;

    engine = face->engine;
    engine->allocation_failure = OS64_FONT_OK;

    /* The autofitter measures a face, a script at a time, at the first glyph
     * of the script it hints, and keeps the measurements on the face. A glyph
     * it cannot load while measuring is left out and the measuring carries
     * on, so an allocation refused in the middle leaves measurements taken
     * from part of the face, and every later glyph hinted by them. A refused
     * load therefore gives up what the face holds, and the next load
     * measures again. base/ftmm.c discards them the same way when a face's
     * coordinates change. */
    error = FT_Load_Glyph( face->ft, glyph_index, face->load_flags );
    if ( engine->allocation_failure != OS64_FONT_OK )
    {
        if ( face->ft->autohint.finalizer != NULL )
        {
            face->ft->autohint.finalizer( face->ft->autohint.data );
            face->ft->autohint.data = NULL;
        }
        return engine->allocation_failure;
    }
    if ( error != FT_Err_Ok )
        return status_for( engine, error );

    slot = face->ft->glyph;

    /* A glyph that arrived as an image rather than an outline is a colour or
     * bitmap glyph this configuration cannot render. Reporting it as an empty
     * glyph would draw a blank where a character exists. */
    if ( slot->format != FT_GLYPH_FORMAT_OUTLINE )
        return OS64_FONT_UNSUPPORTED;

    if ( slot->advance.x < 0 || slot->advance.x > INT32_MAX )
        return OS64_FONT_LIMIT;

    error = FT_Render_Glyph( slot, FT_RENDER_MODE_NORMAL );
    if ( error != FT_Err_Ok )
        return status_for( engine, error );

    if ( slot->bitmap.pixel_mode != FT_PIXEL_MODE_GRAY ||
         slot->bitmap.num_grays != 256 )
        return OS64_FONT_UNSUPPORTED;

    width  = slot->bitmap.width;
    height = slot->bitmap.rows;

    if ( width > OS64_FONT_MASK_DIM_MAX || height > OS64_FONT_MASK_DIM_MAX )
        return OS64_FONT_LIMIT;

    /* The bearings are FreeType's, turned the way os64 surfaces face: its
     * `bitmap_top` counts UP from the baseline to the mask's first row, and
     * everything downstream of here counts DOWN. Widened first because the
     * sum below can leave the range that either end is stored in. */
    left = (int64_t)slot->bitmap_left;
    top  = -(int64_t)slot->bitmap_top;

    if ( left < INT32_MIN || left > INT32_MAX ||
         top < INT32_MIN || top > INT32_MAX )
        return OS64_FONT_LIMIT;

    /* The ink rectangle is those bearings and dimensions in 26.6, so its
     * corners have to survive the multiply as well as the add. */
    if ( ( left + width ) * FIXED_ONE > INT32_MAX ||
         ( left * FIXED_ONE ) < INT32_MIN ||
         ( top + height ) * FIXED_ONE > INT32_MAX ||
         ( top * FIXED_ONE ) < INT32_MIN )
        return OS64_FONT_LIMIT;

    glyph = engine_alloc( engine, sizeof( *glyph ) );
    if ( glyph == NULL )
        return engine->allocation_failure;

    glyph->engine         = engine;
    glyph->coverage       = NULL;
    glyph->coverage_bytes = 0;
    glyph->advance_x      = (os64_font_pos_t)slot->advance.x;

    if ( width == 0 || height == 0 )
    {
        /* A space has an advance and no ink. Every geometric field is zero,
         * including the bearings, so a caller cannot accidentally place a
         * mask that is not there. */
        glyph->width  = 0;
        glyph->height = 0;
        glyph->stride = 0;
        glyph->left   = 0;
        glyph->top    = 0;
        glyph->ink.x0 = glyph->ink.y0 = glyph->ink.x1 = glyph->ink.y1 = 0;

        engine->live_glyphs++;
        *out = glyph;
        return OS64_FONT_OK;
    }

    bytes = (size_t)width * (size_t)height;

    glyph->coverage = engine_alloc( engine, bytes );
    if ( glyph->coverage == NULL )
    {
        engine_free( engine, glyph );
        return engine->allocation_failure;
    }
    glyph->coverage_bytes = bytes;

    /* Copy row by row rather than wholesale: upstream's pitch is a signed
     * stride that can run the rows BACKWARD through memory, and it is not
     * required to equal the width. FreeType's buffer starts at the lowest
     * address, so a negative pitch places the top row at the far end. The
     * contract's output is tightly packed and top row first. */
    for ( uint32_t row = 0; row < height; row++ )
    {
        const uint8_t *src = slot->bitmap.pitch >= 0
            ? slot->bitmap.buffer + (size_t)row * (size_t)slot->bitmap.pitch
            : slot->bitmap.buffer
                  + (size_t)( height - 1 - row )
                      * (size_t)( -(int64_t)slot->bitmap.pitch );


        __builtin_memcpy( glyph->coverage + (size_t)row * (size_t)width,
                          src, width );
    }

    glyph->width  = width;
    glyph->height = height;
    glyph->stride = width;
    glyph->left   = (int32_t)left;
    glyph->top    = (int32_t)top;
    glyph->ink.x0 = (os64_font_pos_t)( left * FIXED_ONE );
    glyph->ink.y0 = (os64_font_pos_t)( top * FIXED_ONE );
    glyph->ink.x1 = (os64_font_pos_t)( ( left + width ) * FIXED_ONE );
    glyph->ink.y1 = (os64_font_pos_t)( ( top + height ) * FIXED_ONE );

    engine->live_glyphs++;
    *out = glyph;
    return OS64_FONT_OK;
}


static os64_font_status_t glyph_view( os64_font_glyph_t *glyph,
                                      os64_font_glyph_view_t *out )
{
    if ( out != NULL )
        __builtin_memset( out, 0, sizeof( *out ) );
    if ( glyph == NULL || out == NULL )
        return OS64_FONT_BAD_ARGUMENT;

    out->advance_x = glyph->advance_x;
    out->ink       = glyph->ink;
    out->width     = glyph->width;
    out->height    = glyph->height;
    out->stride    = glyph->stride;
    out->left      = glyph->left;
    out->top       = glyph->top;
    out->coverage  = glyph->coverage;
    return OS64_FONT_OK;
}


static void glyph_release( os64_font_glyph_t *glyph )
{
    os64_font_engine_t *engine;

    if ( glyph == NULL )
        return;

    engine = glyph->engine;
    engine_free( engine, glyph->coverage );
    engine->live_glyphs--;
    engine_free( engine, glyph );
}


/* Export curves before rasterization so transformed/stroked text shares the
 * geometry backend instead of stretching a hinted glyph bitmap. */
typedef struct {
    os64_font_outline_emit_t emit;
    void *context;
    size_t count,limit;
    bool open;
    os64_font_status_t status;
} OutlineVisit;
static int outline_emit(OutlineVisit *v,os64_geometry_command_t command)
{
    if(v->status!=OS64_FONT_OK)return 1;
    if(v->count==v->limit){v->status=OS64_FONT_LIMIT;return 1;}
    ++v->count;
    if(v->emit)v->status=v->emit(v->context,&command);
    return v->status!=OS64_FONT_OK;
}
static os64_geometry_point_t outline_point(const FT_Vector *p)
{ return (os64_geometry_point_t){p->x/64.0,-p->y/64.0}; }
static int outline_move(const FT_Vector *p,void *opaque)
{
    OutlineVisit *v=opaque;
    if(v->open&&outline_emit(v,(os64_geometry_command_t){.verb=OS64_GEOMETRY_CLOSE}))return 1;
    v->open=true;
    return outline_emit(v,(os64_geometry_command_t){.verb=OS64_GEOMETRY_MOVE,.p={outline_point(p)}});
}
static int outline_line(const FT_Vector *p,void *opaque)
{ return outline_emit(opaque,(os64_geometry_command_t){.verb=OS64_GEOMETRY_LINE,.p={outline_point(p)}}); }
static int outline_quad(const FT_Vector *a,const FT_Vector *b,void *opaque)
{ return outline_emit(opaque,(os64_geometry_command_t){.verb=OS64_GEOMETRY_QUADRATIC,.p={outline_point(a),outline_point(b)}}); }
static int outline_cubic(const FT_Vector *a,const FT_Vector *b,const FT_Vector *c,void *opaque)
{ return outline_emit(opaque,(os64_geometry_command_t){.verb=OS64_GEOMETRY_CUBIC,.p={outline_point(a),outline_point(b),outline_point(c)}}); }
static os64_font_status_t outline(os64_font_face_t *face,uint32_t index,size_t limit,
    os64_font_outline_emit_t emit,void *opaque,os64_geometry_bounds_t *bounds)
{
    if(bounds)*bounds=(os64_geometry_bounds_t){.empty=true};
    if(!face||!bounds||!glyph_index_ok(face,index))return OS64_FONT_BAD_ARGUMENT;
    face->engine->allocation_failure=OS64_FONT_OK;
    FT_Error error=FT_Load_Glyph(face->ft,index,FT_LOAD_NO_HINTING|FT_LOAD_NO_BITMAP|FT_LOAD_NO_AUTOHINT);
    if(face->engine->allocation_failure)return face->engine->allocation_failure;
    if(error)return status_for(face->engine,error);
    if(face->ft->glyph->format!=FT_GLYPH_FORMAT_OUTLINE)return OS64_FONT_UNSUPPORTED;
    FT_Outline *shape=&face->ft->glyph->outline;
    if(!shape->n_points)return OS64_FONT_OK;
    FT_BBox box;
    error=FT_Outline_Get_BBox(shape,&box);
    if(error)return status_for(face->engine,error);
    OutlineVisit visit={.emit=emit,.context=opaque,.limit=limit};
    const FT_Outline_Funcs functions={outline_move,outline_line,outline_quad,outline_cubic,0,0};
    error=FT_Outline_Decompose(shape,&functions,&visit);
    if(!error&&visit.open)outline_emit(&visit,(os64_geometry_command_t){.verb=OS64_GEOMETRY_CLOSE});
    if(visit.status!=OS64_FONT_OK)return visit.status;
    if(error)return status_for(face->engine,error);
    *bounds=(os64_geometry_bounds_t){false,box.xMin/64.0,-box.yMax/64.0,box.xMax/64.0,-box.yMin/64.0};
    return OS64_FONT_OK;
}

static os64_font_status_t unwrap_woff2( os64_font_engine_t *engine,
                                        const uint8_t *bytes, size_t length,
                                        uint8_t **out, size_t *size )
{
    FT_Stream stream;
    FT_Error error;
    os64_font_status_t status;

    if ( out ) *out = NULL;
    if ( size ) *size = 0;
    if ( !engine || !bytes || !out || !size )
        return OS64_FONT_BAD_ARGUMENT;
    if ( length > OS64_FONT_FILE_MAX )
        return OS64_FONT_LIMIT;
    if ( length < 48 )
        return OS64_FONT_MALFORMED;

    engine->allocation_failure = OS64_FONT_OK;
    error = ftport_woff2( &engine->ft_memory, bytes, length, &stream );
    /* A decoder refusal can surface as a generic stream error. Preserve
     * the allocator's distinction between budget and callback failure. */
    status = engine->allocation_failure;
    if ( status == OS64_FONT_OK )
        status = error == FT_Err_Array_Too_Large ? OS64_FONT_LIMIT
                                                 : status_for( engine, error );
    if ( !stream )
        return status;

    if ( status == OS64_FONT_OK )
    {
        if ( stream->size > OS64_FONT_FILE_MAX )
            status = OS64_FONT_LIMIT;
        else if ( stream->size < 12 )
            status = OS64_FONT_MALFORMED;
        else
        {
            *out = engine->memory.alloc( engine->memory.context, stream->size );
            if ( !*out )
                status = OS64_FONT_NO_MEMORY;
            else
            {
                __builtin_memcpy( *out, stream->base, stream->size );
                *size = stream->size;
            }
        }
    }
    ftport_woff2_done( stream );
    return status;
}


/* ── the font table and its exported getter ────────────────────────── */

static const os64_font_backend_t backend = {
    .revision      = OS64_FONT_BACKEND_REVISION,
    .struct_size   = sizeof( os64_font_backend_t ),
    .engine_create = engine_create,
    .engine_destroy = engine_destroy,
    .engine_stats  = engine_stats,
    .face_open     = face_open,
    .face_close    = face_close,
    .face_info     = face_info,
    .lookup        = lookup,
    .pair_adjust   = pair_adjust,
    .render        = render,
    .glyph_view    = glyph_view,
    .glyph_release = glyph_release,
    .outline       = outline,
    .unwrap_woff2  = unwrap_woff2,
    .face_open_instance = face_open_instance,
};


__attribute__(( visibility( "default" ) ))
const os64_font_backend_t *os64_freetype_backend_v1( void )
{
    return &backend;
}
