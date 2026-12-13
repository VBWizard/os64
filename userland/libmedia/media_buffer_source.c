#include <os64/media_buffer_source.h>
#include <math.h>
#include <stddef.h>

bool os64_media_buffer_source_init(os64_media_buffer_source_t *s,
        const float *const *planes, uint32_t channels, uint32_t length,
        double buffer_rate, double context_rate, uint64_t start_frame, double offset)
{
    if (!s || !planes || !length || channels == 0 || channels > 32 ||
        !(buffer_rate >= 8000 && buffer_rate <= 96000) ||
        !(context_rate >= 8000 && context_rate <= 96000) ||
        !isfinite(offset) || offset < 0) return false;
    for (uint32_t c = 0; c < channels; ++c)
        if (!planes[c]) return false;
    *s = (os64_media_buffer_source_t){
        .planes = planes, .channels = channels, .length = length,
        .rate_ratio = buffer_rate / context_rate, .start_frame = start_frame,
        .next_frame = start_frame, .stop_frame = UINT64_MAX,
        .segment_frame = start_frame, .position = offset > length ? length : offset
    };
    return true;
}

void os64_media_buffer_source_stop(os64_media_buffer_source_t *s, uint64_t frame)
{
    if (!s || s->ended) return;
    // A replacement stop cannot undo a block already consumed by the graph.
    if (s->next_frame > s->start_frame && frame < s->next_frame) frame = s->next_frame;
    s->stop_frame = frame;
}

// Anchor the cursor at each rate change. Repeated additions of a fractional
// increment can otherwise insert a sample at the end of a long clip.
static double position_at(const os64_media_buffer_source_t *s, uint64_t frame)
{
    return s->position + (double)(frame - s->segment_frame) * s->step;
}

static bool outside(const os64_media_buffer_source_t *s, uint64_t frame, const os64_media_buffer_region_t *region)
{
    double position = position_at(s, frame);
    if (region && position - region->offset >= region->duration) return true;
    // A reverse start at exactly duration begins with a silent sample at
    // the exclusive upper edge and proceeds into the buffer.
    return position < 0 || (s->step < 0 ? position > s->length : position >= s->length);
}

static int end(os64_media_buffer_source_t *s, uint64_t frame)
{
    s->ended = true;
    s->ended_frame = frame;
    s->planes = NULL;
    return 1;
}

// Find the natural end even for an onset delivered late or a skipped block.
// A constant signed rate makes the in-bounds interval contiguous.
static uint64_t end_between(const os64_media_buffer_source_t *s, uint64_t lo, uint64_t hi,
                            const os64_media_buffer_region_t *region)
{
    while (lo < hi) {
        uint64_t mid = lo + (hi - lo) / 2;
        if (outside(s, mid, region)) hi = mid;
        else lo = mid + 1;
    }
    return lo;
}

int os64_media_buffer_source_render_region(os64_media_buffer_source_t *s,
        uint64_t first, uint32_t count, double rate, double detune,
        const os64_media_buffer_region_t *region, float *const *output)
{
    if (!s || !isfinite(rate) || !isfinite(detune) || count > UINT64_MAX - first) return -1;
    if (region && (!isfinite(region->offset) || region->offset < 0 || region->offset > s->length ||
                   !(region->duration >= 0))) return -1;
    if (s->ended) return 0;
    if (!s->planes) return -1;
    if (!count) return 0;
    if (s->next_frame != s->start_frame && first != s->next_frame) return -1;
    if (output)
        for (uint32_t c = 0; c < s->channels; ++c)
            if (!output[c]) return -1;
    double step = rate * s->rate_ratio;
    if (detune && step) step *= pow(2.0, detune / 1200.0);
    if (!isfinite(step)) return -1;
    uint64_t until = first + count;
    if (s->stop_frame <= s->start_frame && s->stop_frame <= until)
        return end(s, s->stop_frame);
    if (region && region->duration == 0 && until >= s->start_frame) return end(s, s->start_frame);
    if (until <= s->start_frame) return 0;

    uint64_t begin = s->next_frame;
    if (s->step != step) {
        s->position = position_at(s, begin);
        s->segment_frame = begin;
        s->step = step;
    }
    uint64_t limit = until < s->stop_frame ? until : s->stop_frame;
    if (limit < begin) return end(s, begin);
    bool natural = outside(s, limit, region);
    if (natural) limit = end_between(s, begin, limit, region);
    if (output) {
        for (uint64_t frame = begin > first ? begin : first; frame < limit; ++frame) {
            double position = position_at(s, frame);
            if (position == s->length) continue;
            uint32_t i = (uint32_t)position;
            double fraction = position - i;
            for (uint32_t c = 0; c < s->channels; ++c) {
                const float *plane = s->planes[c];
                double sample = plane[i];
                // Use silence beyond the end for the fractional tail.
                if (fraction) {
                    double next = i + 1 < s->length ? plane[i + 1] : 0;
                    sample += (next - sample) * fraction;
                }
                output[c][frame - first] += (float)sample;
            }
        }
    }
    s->next_frame = until;
    if (natural || limit == s->stop_frame) return end(s, limit);
    return 0;
}

int os64_media_buffer_source_render(os64_media_buffer_source_t *s,
        uint64_t first, uint32_t count, double rate, double detune, float *const *output)
{
    return os64_media_buffer_source_render_region(s, first, count, rate, detune, NULL, output);
}
