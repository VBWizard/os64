// Exercise the Ethernet, ARP and IPv4 paths with two independently observed links.
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "driver/net/arp.h"
#include "driver/net/ethernet.h"
#include "driver/net/icmp.h"
#include "driver/net/ipv4.h"
#include "driver/net/net_checksum.h"
#include "driver/net/net_wire.h"

volatile uint64_t kTicksSinceStart;
net_device_t *kNetLoopback;
void printd(__uint128_t level, const char *fmt, ...) { (void)level; (void)fmt; }

static net_device_t *received;
void icmp_input(net_device_t *dev, uint32_t src, bool broadcast, const void *p, uint16_t n)
{
    (void)src; (void)p; (void)n;
    assert(!broadcast);
    received = dev;
}
void udp_input(net_device_t *d, uint32_t s, uint32_t dst, const void *p, uint16_t n)
{ (void)d; (void)s; (void)dst; (void)p; (void)n; assert(0); }
void tcp_input(net_device_t *d, uint32_t s, uint32_t dst, const void *p, uint16_t n)
{ (void)d; (void)s; (void)dst; (void)p; (void)n; assert(0); }

typedef struct {
    unsigned ipv4_frames;
    uint8_t destination_mac[NET_MAC_LEN];
    uint32_t source_ip;
} capture_t;

static int32_t capture(net_device_t *dev, const void *frame, uint16_t length)
{
    const uint8_t *p = frame;
    capture_t *out = dev->driver_data;
    assert(length >= ETH_HDR_LEN + IPV4_HDR_MIN);
    if (net_read16(p + 12) == ETH_TYPE_IPV4) {
        ++out->ipv4_frames;
        memcpy(out->destination_mac, p, NET_MAC_LEN);
        out->source_ip = net_read32(p + ETH_HDR_LEN + 12);
    } else {
        assert(net_read16(p + 12) == ETH_TYPE_ARP);
        assert(net_read32(p + ETH_HDR_LEN + 14) == ipv4_device_config(dev).address);
    }
    return 0;
}

static void receive_ip(net_device_t *dev, uint32_t dst, bool accepted)
{
    uint8_t frame[ETH_HDR_LEN + IPV4_HDR_MIN] = {0};
    uint8_t *p = frame + ETH_HDR_LEN;
    memcpy(frame, dev->mac, NET_MAC_LEN);
    net_write16(frame + 12, ETH_TYPE_IPV4);
    p[0] = 0x45;
    net_write16(p + 2, IPV4_HDR_MIN);
    p[8] = 64;
    p[9] = IPV4_PROTO_ICMP;
    net_write32(p + 12, NET_IPV4(192,0,2,1));
    net_write32(p + 16, dst);
    net_write16(p + 10, net_checksum(p, IPV4_HDR_MIN));
    received = NULL;
    net_device_rx(dev, frame, sizeof(frame));
    assert(received == (accepted ? dev : NULL));
}

static void learn(net_device_t *dev, uint32_t ip, const uint8_t *mac)
{
    uint8_t frame[ETH_HDR_LEN + ARP_PKT_LEN] = {0};
    uint8_t *arp = frame + ETH_HDR_LEN;
    memcpy(frame, dev->mac, NET_MAC_LEN);
    net_write16(frame + 12, ETH_TYPE_ARP);
    net_write16(arp, 1);
    net_write16(arp + 2, ETH_TYPE_IPV4);
    arp[4] = NET_MAC_LEN; arp[5] = 4;
    net_write16(arp + 6, ARP_OPER_REPLY);
    memcpy(arp + 8, mac, NET_MAC_LEN);
    net_write32(arp + 14, ip);
    net_device_rx(dev, frame, sizeof(frame));
}

int main(void)
{
    net_operations_t ops = { .transmit = capture };
    capture_t eth = {0}, radio = {0};
    net_device_t wire = { .name = "wired", .link_up = true, .ops = &ops, .mtu = 1500, .driver_data = &eth };
    net_device_t wifi = { .name = "wifi", .mac = {2}, .ops = &ops, .mtu = 1500, .driver_data = &radio };
    uint32_t wired_ip = NET_IPV4(192,0,2,10), peer = NET_IPV4(192,0,2,1);
    uint32_t remote = NET_IPV4(203,0,113,1);
    net_select_uplink(NULL);
    strcpy(kNetIPString, "192.0.2.10");
    strcpy(kNetGWString, "192.0.2.1");
    init_net_stack();
    assert(net_device_register(&wire) == 0);
    ipv4_configure_wired(&wire);
    assert(ipv4_route(peer) == &wire && !ipv4_route(remote));
    receive_ip(&wire, wired_ip, true);
    assert(net_device_register(&wifi) == 0);
    net_select_uplink(&wifi);
    wifi.link_up = true;
    kNetIPv4Address = NET_IPV4(198,51,100,10);
    kNetIPv4Gateway = NET_IPV4(198,51,100,1);
    kNetIPv4Netmask = NET_IPV4(255,255,255,0);
    assert(ipv4_route(peer) == &wire && ipv4_route(remote) == &wifi);
    receive_ip(&wire, kNetIPv4Address, false);
    receive_ip(&wifi, wired_ip, false);
    receive_ip(&wire, wired_ip, true);
    receive_ip(&wifi, kNetIPv4Address, true);

    // Overlapping connected networks can learn distinct MACs for the same IPv4 neighbor.
    kNetIPv4Address = NET_IPV4(192,0,2,20);
    kNetIPv4Gateway = peer;
    assert(ipv4_route(peer) == &wifi);
    const uint8_t payload[] = {1};
    assert(ipv4_send(&wire, remote, IPV4_PROTO_ICMP, payload, 1) == -2);
    assert(ipv4_send(&wifi, remote, IPV4_PROTO_ICMP, payload, 1) == -2);
    const uint8_t radio_mac[6] = {2,0,0,0,0,1}, wire_mac[6] = {2,0,0,0,0,2};
    learn(&wifi, peer, radio_mac);
    assert(!eth.ipv4_frames && radio.ipv4_frames == 1 && radio.source_ip == kNetIPv4Address);
    assert(!memcmp(radio.destination_mac, radio_mac, 6));
    ipv4_discard_pending(&wifi);
    arp_cache_flush(&wifi);
    kNetIPv4Address = 0; wifi.link_up = false;
    learn(&wire, peer, wire_mac);
    assert(eth.ipv4_frames == 1 && eth.source_ip == wired_ip && !memcmp(eth.destination_mac, wire_mac, 6));
    arp_cache_flush(&wifi);
    uint8_t mac[6];
    assert(arp_lookup(&wire, peer, mac) && !memcmp(mac, wire_mac, 6));
    assert(!arp_lookup(&wifi, peer, mac));
    assert(ipv4_route(peer) == &wire && !ipv4_route(remote));
    receive_ip(&wire, wired_ip, true);
    puts("Dual NIC: ingress ownership, routes, independent neighbors and Ethernet across Wi-Fi loss passed");
    return 0;
}
