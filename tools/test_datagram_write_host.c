// Task-context datagram writes share the Wi-Fi mailbox with TCP ACKs.
#include <assert.h>
#include <stdio.h>
#include "driver/net/icmp.h"
#include "driver/net/icmp_conn.h"
#include "driver/net/udp.h"
#include "driver/net/udp_conn.h"

static unsigned calls, sleeps, busy;
static int result;

void nap(uint64_t ms)
{
    assert(ms == 10);
    ++sleeps;
}

static int submit(void)
{
    ++calls;
    return calls <= busy ? NET_TX_BUSY : result;
}

int32_t udp_send(net_device_t *dev, uint32_t ip, uint16_t src, uint16_t dst,
                 const void *data, uint16_t len)
{
    (void)dev; (void)ip; (void)src; (void)dst;
    assert(data && len == 1);
    return submit();
}

int32_t icmp_send_echo(net_device_t *dev, uint32_t ip, uint16_t id, uint16_t sequence,
                       const void *data, uint16_t len)
{
    (void)dev; (void)ip; (void)id;
    assert(sequence == 7 && data && len == 1);
    return submit();
}

static long write_one(bool ping)
{
    icmp_conn_t echo = { .next_sequence = 7 };
    udp_conn_t udp = {0};
    char byte = 0;
    calls = sleeps = 0;
    return ping ? icmp_conn_write(&echo, &byte, 1) : udp_conn_write(&udp, &byte, 1);
}

int main(void)
{
    for (unsigned ping = 0; ping <= 1; ++ping) {
        busy = 3;
        result = 0;
        assert(write_one(ping) == 1 && calls == 4 && sleeps == 3);
        busy = 60;
        assert(write_one(ping) == (ping ? ICMP_CONN_ERR_TIMEOUT : UDP_CONN_ERR_TIMEOUT));
        assert(calls == 50 && sleeps == 50);
        busy = 0;
        result = -1;
        assert(write_one(ping) == -1 && calls == 1 && sleeps == 0);
    }
    puts("UDP and ICMP writes retry queue pressure, bound the wait, and preserve hard failures");
}
