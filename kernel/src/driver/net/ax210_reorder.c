#include "driver/net/ax210_reorder.h"
#include "memcpy.h"

#define SN_MASK 4095u
#define SN_HALF 2048u

static ax210_ba_slot_t *slot(ax210_reorder_t *w, unsigned sn)
{
    return &w->slots[sn % AX210_BA_WINDOW];
}

void ax210_reorder_start(ax210_reorder_t *w, unsigned ssn, void (*deliver)(ax210_fw_span_t))
{
    w->head = ssn & SN_MASK;
    w->pending = 0;
    w->deliver = deliver;
    for (unsigned i = 0; i < AX210_BA_WINDOW; ++i)
        w->slots[i].count = 0;
}

static void advance_one(ax210_reorder_t *w)
{
    ax210_ba_slot_t *s = slot(w, w->head);
    w->head = (w->head + 1) & SN_MASK;
    if (!s->count)
        return;
    if (s->complete) {
        size_t offset = 0;
        for (unsigned i = 0; i < s->count; ++i) {
            w->deliver((ax210_fw_span_t){s->bytes + offset, s->lengths[i]});
            offset += s->lengths[i];
        }
    }
    s->count = 0;
    --w->pending;
}

// Lift the lower edge across a hole on a firmware release, window slide
// or timeout. Half-range comparison rejects backward 12-bit cursors.
static void slide(ax210_reorder_t *w, unsigned next)
{
    unsigned distance = (next - w->head) & SN_MASK;
    if (distance >= SN_HALF)
        return;
    for (unsigned i = 0; i < distance && w->pending; ++i)
        advance_one(w);
    w->head = next & SN_MASK;
}

void ax210_reorder_release(ax210_reorder_t *w, unsigned nssn)
{
    slide(w, nssn);
    while (w->pending && slot(w, w->head)->count && slot(w, w->head)->complete)
        advance_one(w);
}

bool ax210_reorder_push(ax210_reorder_t *w, uint64_t now, unsigned sn, unsigned nssn,
                        uint64_t pn, unsigned index, bool last, ax210_fw_span_t frame)
{
    unsigned distance = (sn - w->head) & SN_MASK;
    if (distance >= SN_HALF || !frame.length || frame.length > sizeof(w->slots[0].bytes))
        return false;
    if (distance >= AX210_BA_WINDOW)
        slide(w, sn + 1 - AX210_BA_WINDOW);
    ax210_ba_slot_t *s = slot(w, sn);
    if (!s->count) {
        if (index)
            return false;
        s->since = now;
        s->pn = pn;
        s->used = 0;
        s->complete = false;
        ++w->pending;
    } else if (s->complete || index != s->count || s->pn != pn ||
               index >= sizeof(s->lengths) / sizeof(s->lengths[0]) ||
               frame.length > sizeof(s->bytes) - s->used) {
        return false;
    }
    memcpy(s->bytes + s->used, frame.data, frame.length);
    s->lengths[s->count++] = frame.length;
    s->used += frame.length;
    s->complete = last;
    // Firmware may advance NSSN on the first piece of a split MPDU.
    // Wait for its end before consuming the release cursor.
    if (last)
        ax210_reorder_release(w, nssn);
    return true;
}

void ax210_reorder_flush(ax210_reorder_t *w)
{
    // All pending slots lie within one window, including across sequence wrap.
    slide(w, w->head + AX210_BA_WINDOW);
}

void ax210_reorder_expire(ax210_reorder_t *w, uint64_t now)
{
    if (!w->pending)
        return;
    unsigned distance = 0;
    for (unsigned i = 0; i < AX210_BA_WINDOW; ++i) {
        ax210_ba_slot_t *s = slot(w, w->head + i);
        if (s->count && now - s->since >= AX210_BA_HOLE_US)
            distance = i + 1;
    }
    if (distance)
        ax210_reorder_release(w, w->head + distance);
}
