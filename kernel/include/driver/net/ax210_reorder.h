#ifndef AX210_REORDER_H
#define AX210_REORDER_H

#include "driver/net/ax210_fw.h"

#define AX210_BA_WINDOW 64u
#define AX210_BA_HOLE_US 100000u

// One receive agreement. The network worker owns the window and calls
// deliver synchronously, before recycling a slot. A slot holds the copied
// descriptors of one MPDU, including up to eight hardware-split pieces.
typedef struct {
    uint64_t since, pn;
    uint16_t used, lengths[8];
    uint8_t count;
    bool complete;
    uint8_t bytes[5120];
} ax210_ba_slot_t;

typedef struct {
    uint16_t head;
    unsigned pending;
    void (*deliver)(ax210_fw_span_t);
    ax210_ba_slot_t slots[AX210_BA_WINDOW];
} ax210_reorder_t;

void ax210_reorder_start(ax210_reorder_t *w, unsigned ssn, void (*deliver)(ax210_fw_span_t));
bool ax210_reorder_push(ax210_reorder_t *w, uint64_t now, unsigned sn, unsigned nssn,
                        uint64_t pn, unsigned index, bool last, ax210_fw_span_t frame);
void ax210_reorder_release(ax210_reorder_t *w, unsigned nssn);
// End a live agreement by delivering complete MPDUs across any remaining gaps.
void ax210_reorder_flush(ax210_reorder_t *w);
void ax210_reorder_expire(ax210_reorder_t *w, uint64_t now);

#endif
