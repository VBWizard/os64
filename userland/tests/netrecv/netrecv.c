// One inbound TCP transfer for tools/tcpsource.py. The host connects to
// the address under test, so a wired shell can measure the wireless NIC.
// A numbered 64 KiB block lets us check order and contents without a file.
#include "os64/os64.h"

#define BLOCK_BYTES 65536u
#define TRANSFER_US 120000000

static uint64_t expected[BLOCK_BYTES / sizeof(uint64_t)];
static uint64_t received[BLOCK_BYTES / sizeof(uint64_t)];

static unsigned number(const char *text, unsigned limit)
{
    unsigned value = 0;
    for (; *text; ++text) {
        if (*text < '0' || *text > '9')
            return 0;
        value = value * 10 + (*text - '0');
        if (value > limit)
            return 0;
    }
    return value;
}

static int receive(int32_t stream, unsigned mib)
{
    // The first word of each block is its index. The other bytes cycle
    // through 0..255, in the same order as the sender's template.
    for (size_t i = 0; i < BLOCK_BYTES; ++i)
        ((uint8_t *)expected)[i] = (uint8_t)i;
    uint8_t greeting[] = {'R', 'X', 1, (uint8_t)mib};
    int64_t start = os64_micros();
    if (start < 0 || os64_write(stream, greeting, sizeof(greeting)) != sizeof(greeting))
        return 1;
    for (unsigned block = 0; block < mib * 16; ++block) {
        size_t filled = 0;
        while (filled < BLOCK_BYTES) {
            int64_t now = os64_micros();
            if (now < start || now - start >= TRANSFER_US) {
                os64_puts("netrecv: transfer deadline expired\n");
                return 1;
            }
            uint64_t left_ms = (TRANSFER_US - (now - start) + 999) / 1000;
            int64_t n = os64_read_for(stream, (uint8_t *)received + filled, BLOCK_BYTES - filled,
                                      left_ms < 10000 ? left_ms : 10000);
            if (n <= 0) {
                os64_printf("netrecv: short transfer at byte %u (read %ld)\n",
                            block * BLOCK_BYTES + (unsigned)filled, (long)n);
                return 1;
            }
            filled += (size_t)n;
        }
        expected[0] = block;
        for (size_t i = 0; i < BLOCK_BYTES / sizeof(uint64_t); ++i) {
            if (received[i] != expected[i]) {
                os64_printf("netrecv: mismatch in block %u at word %lu\n", block, (unsigned long)i);
                return 1;
            }
        }
    }
    int64_t elapsed = os64_micros() - start;
    if (elapsed <= 0 || elapsed > TRANSFER_US || os64_write(stream, "K", 1) != 1)
        return 1;
    os64_printf("netrecv: verified %u bytes in %ld us\n", mib * 1048576u, (long)elapsed);
    return 0;
}

int main(int argc, char **argv)
{
    unsigned port = argc == 3 ? number(argv[1], 65535) : 0;
    unsigned mib = argc == 3 ? number(argv[2], 128) : 0;
    if (port < 1024 || !mib) {
        os64_hprintf(OS64_STDERR, "usage: netrecv PORT(1024..65535) MiB(1..128)\n");
        return 2;
    }
    os64_netdest_t local = {.port = (uint16_t)port, .protocol = OS64_NET_TCP};
    int64_t listener = os64_net_announce(&local);
    if (listener < 0) {
        os64_hprintf(OS64_STDERR, "netrecv: cannot listen on %u\n", port);
        return 1;
    }
    os64_printf("netrecv: ready on %u for %u MiB\n", port, mib);
    os64_netconn_t conn;
    int64_t n = os64_read_for((int32_t)listener, &conn, sizeof(conn), 30000);
    os64_close((int32_t)listener);
    if (n != sizeof(conn)) {
        os64_puts("netrecv: no connection\n");
        return 1;
    }
    int rc = receive(conn.handle, mib);
    os64_close(conn.handle);
    return rc;
}
