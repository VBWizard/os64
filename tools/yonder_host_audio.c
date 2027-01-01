// Offline page tests run the real worker. Mixer access fails the test.
#include "media.h"
#include <os64/media_output.h>
#include <stdlib.h>

os64_media_output_t *yonder_media_shared_output(void) { abort(); }
int os64_media_output_add(os64_media_output_t *o, os64_media_output_voice_t *v)
{
    (void)o; (void)v;
    abort();
}
void os64_media_output_ring(os64_media_output_t *o) { (void)o; abort(); }
