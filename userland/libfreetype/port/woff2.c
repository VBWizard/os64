/* Compile the reconstruction code independently of sfnt.c. That keeps
 * compressed inputs out of ordinary face opens on the window thread. */
#ifndef FT2_BUILD_LIBRARY
#define FT2_BUILD_LIBRARY
#endif
#include <ft2build.h>
#include "woff2.h"
#define FT_CONFIG_OPTION_USE_BROTLI
#include "../upstream/src/sfnt/woff2tags.c"
#include "../upstream/src/sfnt/sfwoff2.c"

FT_Error ftport_woff2(FT_Memory memory, const FT_Byte *bytes, FT_ULong length,
                      FT_Stream *out)
{
    FT_StreamRec input = {0};
    TT_FaceRec face = {0};
    FT_Int index = 0;
    FT_Long count = 0;

    /* The reader swaps the external stream for an owned memory stream.
     * No driver or glyph slot is needed to reconstruct the tables. */
    FT_Stream_OpenMemory(&input, bytes, length);
    input.memory = memory;
    face.root.stream = &input;
    face.root.face_flags = FT_FACE_FLAG_EXTERNAL_STREAM;
    FT_Error error = woff2_open_font(&input, &face, &index, &count);
    *out = error ? NULL : face.root.stream;
    return error;
}

void ftport_woff2_done(FT_Stream stream)
{
    FT_Stream_Free(stream, 0);
}
