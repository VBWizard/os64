#include "driver/net/ax210_reorder.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static ax210_reorder_t window;
static uint8_t received[256];
static unsigned delivered;

static void collect(ax210_fw_span_t data)
{
    assert(data.length == 1 && delivered < sizeof(received));
    received[delivered++] = data.data[0];
}

static bool push(unsigned sn, unsigned nssn, uint64_t pn, unsigned index, bool last, uint8_t value)
{
    return ax210_reorder_push(&window, 7, sn, nssn, pn, index, last, (ax210_fw_span_t){&value, 1});
}

int main(void)
{
    ax210_reorder_start(&window, 4095, collect);
    assert(push(0, 4095, 2, 0, true, 2));
    assert(!push(0, 4095, 2, 0, true, 77));
    assert(delivered == 0);
    assert(push(4095, 1, 1, 0, true, 1));
    assert(delivered == 2 && received[0] == 1 && received[1] == 2 && window.head == 1);
    assert(!push(4095, 1, 1, 0, true, 99));
    ax210_reorder_release(&window, 4095);
    assert(window.head == 1);
    assert(push(1, 2, 3, 0, false, 3));
    assert(!push(1, 2, 3, 2, true, 77));
    assert(!push(1, 2, 4, 1, true, 77));
    assert(delivered == 2);
    assert(push(1, 2, 3, 1, true, 4));
    assert(delivered == 4 && received[2] == 3 && received[3] == 4);

    assert(push(3, 2, 4, 0, true, 5));
    ax210_reorder_expire(&window, AX210_BA_HOLE_US + 6);
    assert(delivered == 4);
    ax210_reorder_expire(&window, AX210_BA_HOLE_US + 7);
    assert(delivered == 5 && received[4] == 5 && window.head == 4);
    assert(push(5, 4, 5, 0, false, 88));
    assert(push(6, 4, 6, 0, true, 6));
    ax210_reorder_release(&window, 6);
    assert(delivered == 6 && received[5] == 6);

    for (unsigned i = 63; i; --i)
        assert(push(7 + i, 7, i + 7, 0, true, i + 7));
    assert(push(7, 71, 7, 0, true, 7));
    assert(delivered == 70 && window.pending == 0);
    for (unsigned i = 0; i < delivered; ++i)
        assert(received[i] == i + 1);
    assert(push(72, 71, 72, 0, true, 71));
    assert(push(136, 73, 136, 0, true, 72));
    assert(delivered == 71 && received[70] == 71);
    ax210_reorder_start(&window, 123, collect);
    ax210_reorder_release(&window, 138);
    assert(window.pending == 0 && delivered == 71);
    assert(!push(138, 139, 139, 1, true, 77));
    uint8_t large[4096] = {0};
    assert(ax210_reorder_push(&window, 0, 138, 139, 9, 0, false, (ax210_fw_span_t){large, sizeof(large)}));
    assert(!ax210_reorder_push(&window, 0, 138, 139, 9, 1, true, (ax210_fw_span_t){large, sizeof(large)}));
    ax210_reorder_expire(&window, AX210_BA_HOLE_US);
    assert(delivered == 71 && window.pending == 0);
    // Stop across wrap with a hole, an incomplete MPDU, a complete split
    // MPDU and a frame at the upper edge of the window.
    ax210_reorder_start(&window, 4093, collect);
    assert(push(60, 4093, 5, 0, true, 75));
    assert(push(0, 4093, 4, 0, false, 73));
    assert(push(0, 4093, 4, 1, true, 74));
    assert(push(4095, 4093, 3, 0, false, 99));
    assert(push(4094, 4093, 2, 0, true, 72));
    assert(delivered == 71 && window.pending == 4);
    ax210_reorder_flush(&window);
    assert(delivered == 75 && window.pending == 0);
    assert(memcmp(received + 71, (uint8_t[]){72, 73, 74, 75}, 4) == 0);
    ax210_reorder_expire(&window, AX210_BA_HOLE_US + 7);
    assert(delivered == 75);
    puts("AX210 receive ordering passed");
}
