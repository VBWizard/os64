#pragma once

#include <freetype/freetype.h>

/* Internal bridge. On success the caller releases the synthesized stream
 * with ftport_woff2_done before destroying its scratch engine. */
FT_Error ftport_woff2(FT_Memory memory, const FT_Byte *bytes, FT_ULong length,
                      FT_Stream *out);
void ftport_woff2_done(FT_Stream stream);
