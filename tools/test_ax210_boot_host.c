#include <assert.h>
#include <stdio.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <pthread.h>

#include "driver/net/ax210.h"
#include "driver/net/ax210_boot.h"
#include "driver/net/ax210_scan.h"
#include "driver/net/dhcp_wire.h"
#include "driver/net/dhcp.h"
#include "driver/net/udp.h"
#include "driver/net/ipv4.h"
#include "driver/net/net_checksum.h"
#include "driver/system/pci.h"
#include "knet.h"
#include "memory/paging.h"
#include "smp_core.h"

#define TEST_BAR 0xdc800000u
#define TEST_MEM 2u
#define TEST_MASTER 4u
#define TEST_EXP_CAP 0x40u
#define TEST_PENDING (1u << 21)
#define TEST_PM_CAP 0xc8u
#define TEST_MSI_CAP 0xd0u
#define TEST_MSIX_CAP 0x80u
#define TEST_MSIX_ENABLE (1u << 31)
#define TEST_RADIO_ENABLED (1u << 27)

static _Alignas(PAGE_SIZE) uint32_t registers[3 * PAGE_SIZE / 4];
static uint32_t config[256 / 4];
static uint64_t now_us;
static void *allocations[4];
static const char *ax210_probe_report(void)
{
    static char snapshot[AX210_REPORT_SIZE];
    ax210_copy_report(snapshot, sizeof(snapshot));
    return snapshot;
}

static unsigned alloc_count, free_count;
static bool msix;
static bool scan_prepare, scan_passive;
static bool assoc_prepare, assoc_bind, assoc_queue, assoc_auth, assoc_join;
static bool wpa2_probe, wpa2_handshake, wpa2_keys, wpa2_rx, wpa2_traffic, wpa2_live;
static unsigned station_wakes;
static unsigned radio_session = 1;
static bool lifecycle, dual_band, high_absent, high_fallback, high_delayed;
static bool auto_reconnect, auto_timeout, single_stream_ap;
static bool rx_ba, reject_rx_ba, timeout_rx_ba, two_stream, large_ampdu;
static bool tx_timeout, ba_window, rx_debug, phy_test, zero_basic;
static bool retry_rank, retry_missing, retry_incompatible;
static bool wide_join, ht40_join, retry_qos, setup_fault, tx_burst, radio_irq, radio_backstop;
static unsigned rx_rearms;
static void (*on_rx_delivery)(net_device_t *);
static bool indoor_denied, country_refresh, passive_client, no_20mhz, late_country;
static unsigned high_profile_index = 42;
static uint8_t high_channel = 149;
static uint8_t station_channel = 1;
static uint8_t ap_suffix = 0xee;

static task_t station_owner, unrelated_task;
static unsigned irq_wakes;
static pci_device_t board = {
    .busNo = 3, .vendor = 0x8086, .device = 0x2725, .subvendor = 0x8086,
    .subdevice = 0x0024, .revisionID = 0x1a, .baseAdd = { TEST_BAR | 4 },
};

uint16_t kPCIDeviceCount = 1, kPCIFunctionCount;
pci_device_t *kPCIDeviceHeaders = &board, *kPCIDeviceFunctions;
pt_entry_t kKernelPML4v;
uint64_t kHHDMOffset;
__uint128_t kDebugLevel = DEBUG_NET;
uint64_t kCPUCyclesPerSecond = 3000000000ull;
cpu_t kCPUs[MAX_CPUS];
doorbell_t kNetDoorbell;

void paging_map_pages(pt_entry_t *pml4, uint64_t vaddr, uint64_t paddr,
                      uint64_t pages, uint64_t flags)
{
    assert(pml4 == (pt_entry_t *)kKernelPML4v && vaddr == (uintptr_t)registers);
    assert(paddr == TEST_BAR && pages == (msix ? 3u : 2u));
    assert(flags == (PAGE_PRESENT | PAGE_WRITE | PAGE_PCD | PAGE_NO_EXECUTE));
}

uint32_t readPCIRegister(uint8_t bus, uint8_t device, uint8_t function, uint16_t offset)
{
    assert(bus == 3 && device == 0 && function == 0 && offset < sizeof(config));
    return config[offset / 4];
}

void writePCIRegister(uint8_t bus, uint8_t device, uint8_t function,
                      uint16_t offset, uint32_t value)
{
    assert(bus == 3 && device == 0 && function == 0 && offset < sizeof(config));
    if (offset == 4) {
        assert((value & 0xffff0000u) == 0);
        if ((value & TEST_MASTER) != 0)
            assert(registers[0x128 / 4] == 13944 && alloc_count == 3 && free_count == 0);
    }
    config[offset / 4] = value;
}

uint8_t pci_find_capability(uint8_t bus, uint8_t device, uint8_t function, uint8_t id)
{
    assert(bus == 3 && device == 0 && function == 0);
    switch (id) {
    case 0x01: return TEST_PM_CAP;
    case 0x10: return TEST_EXP_CAP;
    case PCI_CAP_MSI: return TEST_MSI_CAP;
    case PCI_CAP_MSIX: return TEST_MSIX_CAP;
    default: return 0;
    }
}

pci_msix_result_t pci_msix_enable_one(uint8_t bus, uint8_t device, uint8_t function,
                                      const uint32_t bars[6], uint8_t vector, uint8_t apic_id)
{
    assert(msix && bus == 3 && device == 0 && function == 0 && bars[0] == (TEST_BAR | 4));
    assert(vector == AX210_MSIX_VECTOR && apic_id == 2);
    assert(config[4 / 4] == (TEST_MEM | PCI_COMMAND_INTX_DISABLE));
    assert(registers[0x2804 / 4] == UINT32_MAX && registers[0x280c / 4] == UINT32_MAX);
    const uint8_t *mmio = (const uint8_t *)registers;
    assert(mmio[0x2880] == 0x80 && mmio[0x2881] == 0x80);
    assert(mmio[0x2890 + 0x10] == 0x80 && mmio[0x2890 + 0x29] == 0x80);
    assert(mmio[0x2890 + 0x17] == 0x80);
    config[TEST_MSIX_CAP / 4] |= TEST_MSIX_ENABLE;
    return (pci_msix_result_t) { .took = true, .cap = TEST_MSIX_CAP, .entries = 16,
                                 .offset = 0x2000, .data = vector, .control_after = 0x800f };
}

void doorbell_ring(doorbell_t *db)
{
    assert(db == &kNetDoorbell);
    ++irq_wakes;
}

bool doorbell_raise(doorbell_t *db)
{
    assert(db == &kNetDoorbell);
    ++rx_rearms;
    return true;
}

static net_device_t *live_device;
static udp_rx_handler_t live_udp;
static unsigned tcp_disconnects;
volatile uint64_t kTicksSinceStart;
uint32_t kNetIPv4Address, kNetIPv4Netmask, kNetIPv4Gateway;

bool net_uplink_explicit(void) { return wpa2_live; }
net_device_t *ipv4_static_wired(void) { return NULL; }
ipv4_config_t ipv4_device_config(net_device_t *dev) { (void)dev; return (ipv4_config_t){0}; }
void ipv4_discard_pending(net_device_t *dev) { assert(dev == live_device); }
void arp_cache_flush(net_device_t *dev) { assert(dev == live_device); }

int32_t net_device_register(net_device_t *dev)
{
    assert(wpa2_live && live_device == NULL);
    live_device = dev;
    return 0;
}

void net_select_uplink(net_device_t *dev)
{
    assert(wpa2_live && dev == live_device);
}

void tcp_disconnect_device(net_device_t *dev)
{
    assert(dev == live_device && !dev->link_up);
    ++tcp_disconnects;
}

int32_t udp_bind(uint16_t port, udp_rx_handler_t handler, void *ctx)
{
    assert(port == 68 && ctx == NULL && live_udp == NULL);
    live_udp = handler;
    return 0;
}

void udp_unbind(uint16_t port)
{
    assert(port == 68 && live_udp != NULL);
    live_udp = NULL;
}

int32_t udp_send_from(net_device_t *dev, uint32_t src, uint32_t dst, uint16_t sport,
                      uint16_t dport, const void *data, uint16_t length)
{
    assert(dev == live_device && dev->link_up && src == 0 && dst == UINT32_MAX);
    assert(sport == 68 && dport == 67 && length == DHCP_PKT_LEN);
    uint8_t frame[14 + AX210_DISCOVER_BYTES] = {0};
    memset(frame, 0xff, 6);
    memcpy(frame + 6, dev->mac, 6);
    net_write16(frame + 12, 0x0800);
    ax210_make_discover(frame + 14, dev->mac, 0);
    memcpy(frame + 14 + 28, data, length);
    return dev->ops->transmit(dev, frame, sizeof(frame));
}

void net_device_rx(net_device_t *dev, const void *frame, uint16_t length)
{
    const uint8_t *p = frame;
    assert(dev == live_device && dev->link_up && length == 14 + AX210_DISCOVER_BYTES);
    assert(net_read16(p + 12) == 0x0800 && live_udp != NULL);
    if (on_rx_delivery) {
        on_rx_delivery(dev);
        return;
    }
    live_udp(dev, net_read32(p + 26), net_read16(p + 34), p + 42, length - 42, NULL);
}

uint32_t random_u32(void)
{
    return 0x16c30ab7u + radio_session - 1;
}

uint64_t micros_now(void)
{
    return now_us;
}

uint64_t allocate_memory_try(uint64_t length)
{
    assert(length % PAGE_SIZE == 0 && alloc_count < 4);
    void *memory = aligned_alloc(PAGE_SIZE, length);
    assert(memory != NULL);
    memset(memory, 0, length);
    allocations[alloc_count++] = memory;
    return (uintptr_t)memory - kHHDMOffset;
}

uint64_t free_memory(uint64_t address)
{
    assert((config[4 / 4] & TEST_MASTER) == 0);
    assert((config[(TEST_EXP_CAP + 8) / 4] & TEST_PENDING) == 0);
    assert((config[TEST_MSIX_CAP / 4] & TEST_MSIX_ENABLE) == 0);
    void *memory = (void *)(address + kHHDMOffset);
    for (unsigned i = 0; i < alloc_count; ++i) {
        if (allocations[i] == memory) {
            allocations[i] = NULL;
            free(memory);
            ++free_count;
            return 0;
        }
    }
    abort();
}

static char tx_timeout_log[384];
void printd(__uint128_t level, const char *fmt, ...)
{
    if ((level & kDebugLevel) && strncmp(fmt, "ax210: TX timeout ", 18) == 0) {
        va_list args;
        va_start(args, fmt);
        vsnprintf(tx_timeout_log, sizeof(tx_timeout_log), fmt, args);
        va_end(args);
    }
}

static void advance(uint64_t microseconds)
{
    now_us += microseconds;
    kTicksSinceStart = now_us / (1000000 / TICKS_PER_SECOND);
    ax210_service();
    if (wpa2_live)
        dhcp_poll();
}

static void post_msix(uint32_t fh, uint32_t hw)
{
    assert((config[TEST_MSIX_CAP / 4] & TEST_MSIX_ENABLE) != 0);
    registers[0x2800 / 4] = fh;
    registers[0x2808 / 4] = hw;
    registers[0x2810 / 4] = 0;
    ax210_isr();
    assert(registers[0x2810 / 4] == 1);
    assert(registers[0x2800 / 4] == fh && registers[0x2808 / 4] == hw);
    // Model the W1C effects of the ISR's MMIO writes.
    registers[0x2800 / 4] = 0;
    registers[0x2808 / 4] = 0;
}

static void test_alive_bounds(void)
{
    uint8_t notification[AX210_BOOT_PAGE] = {0};
    ax210_notification_t packet;
    ax210_alive_t info;
    assert(ax210_decode_rx(notification, 7, &packet) == AX210_RX_MALFORMED);
    assert(ax210_decode_rx(notification, sizeof(notification), &packet) == AX210_RX_EMPTY);
    notification[0] = 148;
    notification[4] = 1;
    notification[8] = 0xfe;
    notification[9] = 0xca;
    assert(ax210_decode_rx(notification, 151, &packet) == AX210_RX_MALFORMED);
    assert(ax210_decode_rx(notification, 152, &packet) == AX210_RX_PACKET);
    assert(ax210_decode_alive(&packet, &info) && info.status == 0xcafe);
    --packet.payload.length;
    assert(!ax210_decode_alive(&packet, &info));
}

static void put32(uint8_t *p, uint32_t value)
{
    for (unsigned i = 0; i < 4; ++i)
        p[i] = value >> (8u * i);
}

static void test_channel_profiles(void)
{
    uint8_t nvm[28 + 110 * 4] = {0};
    put32(nvm + 8, 2);
    put32(nvm + 24, 110);
    const unsigned indices[] = {14, 15, 16, 17, 42, 43, 44, 45, 46};
    const uint8_t channels[] = {36, 40, 44, 48, 149, 153, 157, 161, 165};
    for (unsigned i = 0; i < sizeof(channels); ++i) {
        assert(ax210_channel_number(14 + i) == channels[i]);
        assert(ax210_channel_bit(channels[i]) == (1u << (14 + i)));
        put32(nvm + 28 + indices[i] * 4, 0x109);
    }
    ax210_nvm_info_t info;
    ax210_notification_t packet = { .payload = { nvm, sizeof(nvm) } };
    assert(ax210_decode_nvm_info(&packet, &info));
    const unsigned all = 0x1ffu << 14;
    assert(info.scan_5g == all && info.active_20_5g == all);
    put32(nvm + 28 + 14 * 4, 0x129); // Indoor only.
    put32(nvm + 28 + 15 * 4, 0x719); // Radar.
    put32(nvm + 28 + 16 * 4, 0x701); // Passive.
    put32(nvm + 28 + 17 * 4, 9);     // No 20 MHz.
    put32(nvm + 28 + 42 * 4, 0);
    put32(nvm + 28 + 88 * 4, 0x709); // 6 GHz channel 149.
    put32(nvm + 28 + 18 * 4, 0x109); // DFS channel 52.
    assert(ax210_decode_nvm_info(&packet, &info));
    assert(info.scan_5g == (all & ~(0x12u << 14)));
    assert(info.active_20_5g == (all & ~(0x1eu << 14)) && info.indoor_5g == (1u << 14));
    assert(info.wide_5g.mhz40 == (1u << 16) && info.wide_5g.mhz80 == (1u << 16));
    uint8_t mcc[20 + 110 * 4] = {0};
    put32(mcc + 16, 110);
    memcpy(mcc + 20, nvm + 28, 110 * 4);
    ax210_mcc_info_t profile;
    packet.payload = (ax210_fw_span_t){mcc, sizeof(mcc)};
    assert(ax210_decode_mcc(&packet, &profile));
    assert(profile.wide_5g.mhz40 == info.wide_5g.mhz40 && profile.wide_5g.mhz80 == info.wide_5g.mhz80);
    assert(profile.scan_5g == info.scan_5g && profile.active_20_5g == info.active_20_5g &&
           profile.indoor_5g == info.indoor_5g);
    put32(nvm + 8, 1);
    packet.payload = (ax210_fw_span_t){nvm, sizeof(nvm)};
    assert(ax210_decode_nvm_info(&packet, &info) && !info.scan_5g && !info.active_20_5g);
    assert(!ax210_channel_bit(52) && !ax210_channel_bit(0) && !ax210_channel_number(23));
}

static uint8_t *post_packet(ax210_boot_dma_t *dma, uint8_t group, uint8_t op,
                            uint8_t queue, uint8_t index, unsigned payload_bytes)
{
    uint16_t cursor = dma->completion_head;
    assert(cursor < AX210_RX_COUNT);
    uint16_t token = dma->rx_free[cursor].token;
    uint8_t *p = (uint8_t *)allocations[1] + token * PAGE_SIZE;
    memset(p, 0, payload_bytes + 8);
    put32(p, payload_bytes + 4);
    p[4] = op;
    p[5] = group;
    p[6] = index;
    p[7] = queue;
    dma->rx_used[cursor] = (ax210_rx_completion_t){ .token = token };
    dma->completion_head = (cursor + 1) % AX210_RX_COUNT;
    registers[0x08 / 4] = 0;
    if (msix)
        post_msix(1, 0);
    return p + 8;
}

static void check_command(ax210_boot_dma_t *dma, uint8_t index, uint8_t group,
                          uint8_t opcode, const void *data, size_t length)
{
    const ax210_command_tfd_t *tfd = &dma->command_ring[index];
    const ax210_command_packet_t *packet = &dma->command_payloads[index];
    if (8 + length > 64) {
        assert(tfd->count == 2 && tfd->length == 20);
        assert(tfd->length2 == 8 + length - 20 && tfd->address2 == tfd->address + 20);
    } else {
        assert(tfd->count == 1 && tfd->length == 8 + length);
    }
    assert(tfd->address + kHHDMOffset == (uintptr_t)packet);
    assert(packet->queue == 0 && packet->index == index);
    assert(packet->group == group && packet->opcode == opcode);
    assert(packet->length == length && packet->version == 0);
    assert(memcmp(packet->payload, data, length) == 0);
    assert(registers[0x460 / 4] == (uint32_t)index + 1);
}

static void check_rlc_command(ax210_boot_dma_t *dma, uint8_t index, uint32_t expected_chains)
{
    const ax210_command_packet_t *rlc = &dma->command_payloads[index];
    const uint32_t rlc_payload[] = { 0, expected_chains, 0, 0, 0, 0, 0, 0 };
    assert(rlc->group == 5 && rlc->opcode == 8 && rlc->version == 2 && rlc->index == index);
    assert(rlc->length == sizeof(rlc_payload) && dma->command_ring[index].length == 40);
    assert(memcmp(rlc->payload, rlc_payload, sizeof(rlc_payload)) == 0);
    assert(registers[0x460 / 4] == (uint32_t)index + 1);
}

static size_t make_beacon(uint8_t *payload, bool padded)
{
    const uint8_t ies[] = {
        0, 4, 'L', 'a', 'b', '\n',
        1, 3, 0x82, 0x84, 0x8c,
        50, 2, 0x18, 0x6c,
        48, 20, 1, 0, 0, 0x0f, 0xac, 4,
        1, 0, 0, 0x0f, 0xac, 4,
        1, 0, 0, 0x0f, 0xac, 2,
        0x80, 0,
        5, 4, 0, 2, 0, 0,
    };
    size_t pad = padded ? 2 : 0;
    size_t mpdu = 36 + pad + sizeof(ies);
    memset(payload, 0, 64 + mpdu);
    payload[0] = mpdu;
    payload[3] = padded ? 0x20 : 0;
    payload[12] = 3;
    payload[40] = 50;
    payload[41] = 47;
    payload[42] = station_channel;
    uint8_t *frame = payload + 64;
    frame[0] = 0x80;
    frame[16] = 0x02;
    frame[21] = ap_suffix;
    frame[32 + pad] = 100;
    frame[34 + pad] = 0x31;
    frame[35 + pad] = 0x04;
    memcpy(frame + 36 + pad, ies, sizeof(ies));
    if (station_channel > 14) {
        frame[36 + pad + 8] = 0x98;
        frame[36 + pad + 9] = 0xb0;
    }
    return 64 + mpdu;
}

// Supplemental IEs from a two-stream 80 MHz AP on primary channel 44.
// Keep the TIM last so the DTIM update in the association fixture still applies.
static const uint8_t wide_ies[] = {
        221, 24, 0, 0x50, 0xf2, 2, 1, 1, 0, 0,
        0x62, 0x32, 47, 0, 0x23, 0xa4, 0, 0, 0x03, 0xa4, 0, 0, 0x42, 0x43, 94, 0,
        45, 26, 0x62, 0, 0, 0xff, 0xf0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
        61, 22, 44, 5, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
        191, 12, 0, 0, 0, 0, 0xfa, 0xff, 0, 0, 0xf5, 0xff, 0, 0,
        192, 5, 1, 42, 0, 0xfc, 0xff,
    };

static size_t add_wide_ap(uint8_t *frame, size_t length)
{
    memmove(frame + length - 6 + sizeof(wide_ies), frame + length - 6, 6);
    memcpy(frame + length - 6, wide_ies, sizeof(wide_ies));
    size_t bytes = length + sizeof(wide_ies);
    if (single_stream_ap)
        frame[bytes - 6 - 7 - 4] = 0xfd; // Disable stream 2 in the beacon VHT TX map.
    frame[0] = bytes - 64;
    frame[1] = (bytes - 64) >> 8;
    return bytes;
}

static void test_phy_advertisements(void)
{
    uint8_t wire[384];
    size_t base = make_beacon(wire, true);
    size_t length = add_wide_ap(wire, base);
    wire[42] = 44;
    ax210_fw_span_t span = { wire, length };
    uint32_t channel = ax210_channel_bit(44);
    ax210_beacon_t ap;
    assert(ax210_decode_beacon(span, channel, &ap));
    assert(ap.phy.present == 31 && ap.phy.invalid == 0);
    assert(ap.phy.ac[0].aifsn_acm == 3 && ap.phy.ac[2].txop == 94 && ap.phy.ac[3].txop == 47);
    assert(ap.phy.ht_rx_mcs[0] == 0xff && ap.phy.ht_rx_mcs[1] == 0xf0);
    assert(ap.phy.vht_rx_mcs == 0xfffa && ap.phy.vht_tx_mcs == 0xfff5);
    assert(strcmp(ax210_ap_width(&ap), "80") == 0);
    uint32_t block = 15u << AX210_CHANNEL_2G_COUNT;
    ax210_station_phy_t phy = ax210_select_phy(&ap.phy, 44, 0xf, block, block);
    assert(phy.qos && phy.mode == 2 && phy.width == 2 && phy.control_position == 4);
    assert(ap.phy.vht_basic_mcs == 0xfffc && !ap.phy.unsupported_vht_basic);
    // The VHT operation ends just before the six-byte TIM.
    wire[length - 8] = 0xf0;
    assert(ax210_decode_beacon(span, channel, &ap));
    assert(ap.phy.vht_basic_mcs == 0xfff0 && ap.phy.unsupported_vht_basic);
    assert(ax210_select_phy(&ap.phy, 44, 0xf, block, block).width == 1);
    wire[length - 8] = 0xfd; // One stream requires MCS 8.
    assert(ax210_decode_beacon(span, channel, &ap) && ap.phy.unsupported_vht_basic);
    wire[length - 8] = wire[length - 7] = 0;
    assert(ax210_decode_beacon(span, channel, &ap));
    assert(ap.phy.vht_basic_mcs == 0 && !ap.phy.unsupported_vht_basic);
    assert(ax210_select_phy(&ap.phy, 44, 0xf, block, block).width == 2);
    ap.phy.vht_tx_mcs |= 3;
    assert(ax210_select_phy(&ap.phy, 44, 0xf, block, block).width == 1);
    assert(ax210_decode_beacon(span, channel, &ap));
    assert(ax210_select_phy(&ap.phy, 44, 0xf, block, block ^ ax210_channel_bit(36)).width == 1);
    assert(ax210_select_phy(&ap.phy, 44, 0xf, block ^ ax210_channel_bit(48), block).width == 0);
    assert(ax210_select_phy(&ap.phy, 44, 7, block, block).mode == 1);
    ap.phy.ac[0].aifsn_acm |= 16;
    assert(!ax210_select_phy(&ap.phy, 44, 0xf, block, block).qos);
    ap.phy.ac[0].aifsn_acm &= 15;
    ap.phy.center1 = 50;
    assert(strcmp(ax210_ap_width(&ap), "160") == 0);
    ap.phy.center1 = 155;
    assert(strcmp(ax210_ap_width(&ap), "80+80") == 0);
    ap.phy.vht_width = 3;
    assert(strcmp(ax210_ap_width(&ap), "80+80") == 0);
    ap.phy.center1 = 0;
    ap.phy.center0 = 50;
    ap.phy.vht_width = 2;
    assert(strcmp(ax210_ap_width(&ap), "160") == 0);
    ap.phy.center0 = 155;
    assert(strcmp(ax210_ap_width(&ap), "unknown") == 0);
    ap.phy.vht_width = 0;
    assert(strcmp(ax210_ap_width(&ap), "40") == 0);
    ap.phy.ht_operation = 0;
    assert(strcmp(ax210_ap_width(&ap), "20") == 0);
    ap.phy.ht_primary = 48;
    assert(strcmp(ax210_ap_width(&ap), "unknown") == 0);

    uint8_t *wmm = wire + base - 6;
    wmm[10] = wmm[14]; // Duplicate AC index loses WMM, preserves the legacy network.
    assert(ax210_decode_beacon(span, channel, &ap));
    assert(ap.phy.invalid == AX210_AP_WMM && !(ap.phy.present & AX210_AP_WMM) && ap.wpa2_psk_ccmp);
    // Duplicate the VHT operation with a short payload. Neither copy may supply a width.
    wire[length] = 192;
    wire[length + 1] = 0;
    wire[0] += 2;
    span.length += 2;
    assert(ax210_decode_beacon(span, channel, &ap));
    assert((ap.phy.invalid & AX210_AP_VHT_OP) && strcmp(ax210_ap_width(&ap), "unknown") == 0);
}

static void test_beacon_bounds(void)
{
    uint8_t seed[192];
    size_t length = make_beacon(seed, true);
    ax210_beacon_t beacon;
    assert(ax210_decode_beacon((ax210_fw_span_t){ seed, length }, 1, &beacon));
    assert(beacon.signal_dbm == -47 && beacon.channel == 1 && beacon.privacy && beacon.rsn);
    assert(beacon.ssid_length == 4 && memcmp(beacon.ssid, "Lab\n", 4) == 0);
    assert(beacon.legacy_rates == 0x853 && beacon.basic_rates == 0x013);
    assert(beacon.beacon_interval == 100 && beacon.dtim_period == 2 && beacon.capabilities == 0x431);
    assert(beacon.rsn_valid && beacon.wpa2_psk_ccmp && beacon.pmf_capable && !beacon.pmf_required);
    uint8_t assoc_body[AX210_ASSOC_BODY_MAX];
    ax210_beacon_t full_rates = beacon;
    full_rates.ssid_length = sizeof(full_rates.ssid);
    full_rates.legacy_rates = 0xfff;
    assert(ax210_encode_assoc_body(&full_rates, (ax210_station_phy_t){0}, assoc_body) == 76);
    assert(assoc_body[38] == 1 && assoc_body[39] == 8);
    assert(assoc_body[48] == 50 && assoc_body[49] == 4 && assoc_body[54] == 48);
    assert(!ax210_decode_beacon((ax210_fw_span_t){ seed, length }, 2, &beacon));
    seed[64 + 34 + 2] |= 2; // Both ESS and IBSS set.
    assert(!ax210_decode_beacon((ax210_fw_span_t){ seed, length }, 1, &beacon));
    seed[64 + 34 + 2] &= ~2u;
    uint8_t *ies = seed + 64 + 36 + 2;
    uint8_t *rsn = ies + 17;
    rsn[17] = 8; // SAE without a PSK selector.
    assert(ax210_decode_beacon((ax210_fw_span_t){ seed, length }, 1, &beacon));
    assert(beacon.rsn_valid && !beacon.wpa2_psk_ccmp);
    rsn[17] = 2;
    rsn[18] = 0xc0;
    assert(ax210_decode_beacon((ax210_fw_span_t){ seed, length }, 1, &beacon) && beacon.pmf_required);
    rsn[18] = 0x80;
    rsn[6] = 20; // Pairwise count runs past this element.
    assert(ax210_decode_beacon((ax210_fw_span_t){ seed, length }, 1, &beacon) && !beacon.rsn_valid);
    rsn[6] = 1;
    ies[8] = 0xff; // A required rate or membership selector outside this station's legacy set.
    assert(ax210_decode_beacon((ax210_fw_span_t){ seed, length }, 1, &beacon));
    assert(beacon.unsupported_basic_rate);
    ies[8] = 0x82;
    // Exactly sized allocations make sanitizer bounds catch reads past the view.
    for (size_t n = 1; n < length; ++n) {
        uint8_t *truncated = malloc(n);
        assert(truncated != NULL);
        memcpy(truncated, seed, n);
        assert(!ax210_decode_beacon((ax210_fw_span_t){ truncated, n }, 1, &beacon));
        free(truncated);
    }
    uint8_t *mutated = malloc(length);
    assert(mutated != NULL);
    memcpy(mutated, seed, length);
    for (size_t byte = 0; byte < length; ++byte) {
        for (unsigned value = 0; value <= 255; ++value) {
            mutated[byte] = value;
            if (ax210_decode_beacon((ax210_fw_span_t){ mutated, length }, 1, &beacon))
                assert(beacon.ssid_length <= 32 && beacon.channel == 1);
        }
        mutated[byte] = seed[byte];
    }
    free(mutated);
}

static uint8_t *post_eapol_key(ax210_boot_dma_t *dma, const uint8_t station[6], const uint8_t bssid[6], bool qos)
{
    const uint8_t snap[] = { 0xaa, 0xaa, 3, 0, 0, 0, 0x88, 0x8e };
    unsigned header = qos ? 28 : 24;
    unsigned frame_bytes = header + sizeof(snap) + 4 + 95;
    uint8_t *payload = post_packet(dma, 0, 0xc1, 0xc0, 0, 64 + frame_bytes);
    payload[0] = frame_bytes;
    payload[3] = qos ? 0x20 : 0;
    payload[12] = 3;
    payload[42] = station_channel;
    uint8_t *frame = payload + 64;
    frame[0] = qos ? 0x88 : 0x08;
    frame[1] = 2;
    memcpy(frame + 4, station, 6);
    memcpy(frame + 10, bssid, 6);
    memcpy(frame + 16, bssid, 6);
    memcpy(frame + header, snap, sizeof(snap));
    uint8_t *eapol = frame + header + sizeof(snap);
    eapol[0] = 2;
    eapol[1] = 3;
    eapol[3] = 95;
    eapol[4] = 2;
    eapol[6] = 0x8a;
    eapol[8] = 16;
    eapol[17] = 1; // Nonzero authenticator nonce.
    return eapol;
}

static void inject_tx_completion(ax210_boot_dma_t *dma, unsigned queue, unsigned next)
{
    uint8_t *status = post_packet(dma, 0, 0x1c, queue, next - 1, 48);
    status[0] = 1;
    status[36] = queue;
    status[40] = 1;
    if (queue == 2)
        put32(status + 4, ht40_join ? 0x4a07 : 0x5307);
    put32(status + 44, (uint16_t)next);
    advance(10000);
}

static void inject_eapol_tx_completion(ax210_boot_dma_t *dma, unsigned next)
{
    inject_tx_completion(dma, 1, next);
}

static void check_station_tx(ax210_boot_dma_t *dma, unsigned index, const os64_wifi_reply_t *reply)
{
    const uint8_t snap[] = { 0xaa, 0xaa, 3, 0, 0, 0, 0x88, 0x8e };
    const ax210_command_tfd_t *ring = (const void *)((const uint8_t *)dma + sizeof(*dma) + PAGE_SIZE);
    const ax210_command_tfd_t *descriptor = &ring[index];
    const uint8_t *command = (void *)(uintptr_t)(descriptor->address + kHHDMOffset);
    const uint8_t *body = (void *)(uintptr_t)(descriptor->address3 + kHHDMOffset);
    assert(descriptor->count == 3 && descriptor->length3 == sizeof(snap) + reply->length);
    assert(command[0] == 0x1c && command[2] == index && command[3] == 1);
    assert(command[32] == 0x08 && command[33] == 0x01);
    assert(memcmp(body, snap, sizeof(snap)) == 0);
    assert(memcmp(body + sizeof(snap), reply->data, reply->length) == 0);
}

static uint8_t *post_circular(ax210_boot_dma_t *dma, unsigned token, unsigned bytes)
{
    unsigned index = dma->completion_head & (AX210_RX_COUNT - 1);
    uint8_t *buffer = (uint8_t *)allocations[1] + token * PAGE_SIZE;
    memset(buffer, 0, bytes + 8);
    put32(buffer, bytes + 4);
    buffer[4] = bytes ? 0xc1 : 0xf7;
    buffer[7] = 0x80;
    dma->rx_used[index] = (ax210_rx_completion_t){ .token = token };
    dma->completion_head = (index + 1) & (AX210_RX_COUNT - 1);
    return buffer + 8;
}

static void post_protected(ax210_boot_dma_t *dma, uint64_t pn, int key, bool qos, bool mic,
                           const uint8_t station[6], const uint8_t peer[6])
{
    unsigned index = dma->completion_head;
    unsigned header = qos ? 26 : 24, pad = qos ? 2 : 0;
    unsigned bytes = header + 8 + pad + 8;
    uint8_t *payload = post_circular(dma, dma->rx_free[index].token, 64 + bytes);
    payload[0] = bytes;
    payload[3] = qos ? 0x20 : 0;
    payload[12] = mic ? 0x43 : 3;
    payload[13] = 0x0a;
    payload[42] = station_channel;
    uint8_t *frame = payload + 64;
    frame[0] = qos ? 0x88 : 0x08;
    frame[1] = 0x42;
    memcpy(frame + 4, station, 6);
    if (key)
        frame[4] = 0xff;
    memcpy(frame + 10, peer, 6);
    memcpy(frame + 16, peer, 6);
    frame[24] = qos ? 5 : (uint8_t)pn;
    uint8_t *iv = frame + header;
    iv[0] = pn;
    iv[1] = pn >> 8;
    iv[3] = 0x20 | (key << 6);
    for (unsigned i = 0; i < 4; ++i)
        iv[4 + i] = pn >> (16 + 8 * i);
    const uint8_t snap[] = { 0xaa, 0xaa, 3, 0, 0, 0, 8, 0 };
    memcpy(iv + 8 + pad, snap, sizeof(snap));
}

static uint8_t *post_dhcp_reply(ax210_boot_dma_t *dma, const uint8_t sta[6], const uint8_t peer[6],
                             uint64_t pn, uint32_t xid, uint8_t type, bool group)
{
    unsigned index = dma->completion_head;
    bool qos = wide_join && !group;
    unsigned header = qos ? 26 : 24;
    unsigned pad = qos ? 2 : 0;
    unsigned bytes = header + 8 + pad + 8 + AX210_DISCOVER_BYTES;
    uint8_t *p = post_circular(dma, dma->rx_free[index].token, 64 + bytes);
    p[0] = bytes;
    p[1] = bytes >> 8;
    p[3] = qos ? 0x20 : 0;
    if (qos)
        put32(p + 36, ht40_join ? 0x0a07 : 0x1307); // HT40 or VHT80, NSS1 MCS7.
    p[12] = 0x43;
    p[13] = 0x0a;
    p[42] = station_channel;
    uint8_t *frame = p + 64;
    frame[0] = qos ? 0x88 : 8;
    frame[1] = 0x42;
    if (group)
        memset(frame + 4, 0xff, 6);
    else
        memcpy(frame + 4, sta, 6);
    memcpy(frame + 10, peer, 6);
    memcpy(frame + 16, peer, 6);
    if (qos)
        frame[24] = 5;
    uint8_t *iv = frame + header;
    iv[0] = pn;
    iv[1] = pn >> 8;
    iv[3] = group ? 0xa0 : 0x20;
    for (unsigned i = 0; i < 4; ++i)
        iv[4 + i] = pn >> (16 + 8 * i);
    const uint8_t snap[] = { 0xaa, 0xaa, 3, 0, 0, 0, 8, 0 };
    memcpy(iv + 8 + pad, snap, sizeof(snap));
    uint8_t *ip = iv + 16 + pad;
    ax210_make_discover(ip, sta, xid);
    net_write32(ip + 12, NET_IPV4(192, 0, 2, 1));
    net_write32(ip + 16, group ? UINT32_MAX : NET_IPV4(192, 0, 2, 2));
    net_write16(ip + 10, 0);
    net_write16(ip + 10, net_checksum(ip, 20));
    uint8_t *udp = ip + 20;
    net_write16(udp, 67);
    net_write16(udp + 2, 68);
    net_write16(udp + 6, 0);
    uint8_t *bootp = udp + 8;
    bootp[0] = 2;
    net_write32(bootp + BOOTP_YIADDR, NET_IPV4(192, 0, 2, 2));
    bootp[BOOTP_OPTIONS + 2] = type;
    const uint8_t options[] = { DHCP_OPT_SERVER_ID, 4, 192, 0, 2, 1,
                                DHCP_OPT_ROUTER, 4, 192, 0, 2, 1,
                                DHCP_OPT_DNS, 4, 192, 0, 2, 1,
                                DHCP_OPT_LEASE_TIME, 4, 0, 0, lifecycle && radio_session == 1 ? 4 : 0, 10, DHCP_OPT_END };
    memcpy(bootp + BOOTP_OPTIONS + 3, options, sizeof(options));
    return p;
}

static void run_protected_probe(ax210_boot_dma_t *dma, const char *scenario,
                                const uint8_t sta[6], const uint8_t bssid[6], unsigned index)
{
    advance(1);
    const ax210_command_tfd_t *ring = (const void *)((const uint8_t *)dma + sizeof(*dma) + PAGE_SIZE);
    const ax210_command_tfd_t *desc = &ring[index];
    assert(desc->count == 3 && desc->length3 == 8 + AX210_DISCOVER_BYTES);
    const uint8_t *cmd = (const void *)(uintptr_t)(desc->address + kHHDMOffset);
    assert(cmd[33] == 0x41 && cmd[6] == 1 && cmd[7] == 0);
    assert(memcmp(cmd + 36, bssid, 6) == 0 && memcmp(cmd + 42, sta, 6) == 0);
    const uint8_t broadcast[] = { 0xff, 0xff, 0xff, 0xff, 0xff, 0xff };
    assert(memcmp(cmd + 48, broadcast, 6) == 0);
    const uint8_t *body = (const void *)(uintptr_t)(desc->address3 + kHHDMOffset);
    const uint8_t *ip = body + 8;
    assert(net_read16(body + 6) == 0x0800 && net_checksum(ip, 20) == 0);
    assert(net_read16(ip + 20) == 68 && net_read16(ip + 22) == 67);
    assert(net_read32(ip + 28 + BOOTP_XID) == random_u32());

    post_dhcp_reply(dma, sta, bssid, 1, random_u32() + 1, DHCP_MSG_OFFER, false);
    advance(1);
    inject_eapol_tx_completion(dma, index + 1);
    ++station_wakes; // The probe completion is additional to the WPA2 fixture.
    assert(!ax210_shutdown_waiting());
    if (strcmp(scenario, "wpa2-traffic-no-offer") == 0) {
        for (unsigned attempt = 1; attempt <= 2; ++attempt) {
            advance(2000000);
            assert(ring[index + attempt].count == 3);
            assert(ring[index + attempt].address != desc->address);
            inject_eapol_tx_completion(dma, index + attempt + 1);
            ++station_wakes;
        }
        advance(2000000);
        assert(ax210_shutdown_waiting());
        return;
    }
    post_dhcp_reply(dma, sta, bssid, 1, random_u32(), DHCP_MSG_OFFER, false); // Replay of the accepted PN.
    advance(1);
    assert(!ax210_shutdown_waiting());
    post_dhcp_reply(dma, sta, bssid, 2, random_u32(), DHCP_MSG_OFFER, false);
    advance(1);
    assert(ax210_shutdown_waiting());
}

// Exercise the owner mailbox, both firmware key operations, and the encrypted
// acknowledgement through the same single-flight data queue used by DHCP.
static void rotate_group(ax210_boot_dma_t *dma, unsigned *cursor, unsigned command,
                         const uint8_t sta[6], const uint8_t peer[6])
{
    for (unsigned attempt = 0; attempt < 3; ++attempt) {
        unsigned bytes = 24 + 8 + 8 + 99 + 8;
        uint8_t *desc = post_packet(dma, 0, 0xc1, 0x80, 0, 64 + bytes);
        desc[0] = bytes;
        desc[12] = 0x43;
        desc[13] = 0x0a;
        desc[42] = station_channel;
        uint8_t *frame = desc + 64;
        frame[0] = 8;
        frame[1] = 0x42;
        memcpy(frame + 4, sta, 6);
        memcpy(frame + 10, peer, 6);
        memcpy(frame + 16, peer, 6);
        frame[24] = attempt + 1;
        frame[27] = 0x20;
        const uint8_t snap[] = {0xaa, 0xaa, 3, 0, 0, 0, 0x88, 0x8e};
        memcpy(frame + 32, snap, 8);
        uint8_t *key = frame + 40;
        key[0] = 2;
        key[1] = 3;
        key[3] = 95;
        key[4] = 2;
        key[5] = 0x13;
        key[6] = 0x82;
        ++station_wakes;
        advance(1);
        os64_wifi_event_t event;
        assert(ax210_station_read(&station_owner, &event) == 1 && event.kind == OS64_WIFI_EAPOL);
        assert(event.generation == radio_session && event.length == 99 && event.data[6] == 0x82);
        os64_wifi_reply_t reply = { .generation = event.generation, .length = 99,
            .data = {2, 3, 0, 95, 2, 3, 2} };
        os64_wifi_keys_t keys = { .group_id = 1, .group = { 0xab }, .group_rsc = { 0x12 } };
        if (attempt == 2)
            keys.group[0] = 0xcd;
        assert(ax210_station_send(&station_owner, &reply, attempt == 1 ? NULL : &keys) == 1);
        ++station_wakes;
        advance(1);
        if (attempt == 2) {
            const uint8_t remove[80] = { [0]=3, [4]=1, [8]=1, [12]=0x42 };
            check_command(dma, command, 5, 0x18, remove, sizeof(remove));
            post_packet(dma, 5, 0x18, 0, command++, 0);
            ++station_wakes;
            advance(1);
        }
        if (attempt != 1) {
            uint8_t add[80] = { [0]=1, [4]=1, [8]=1, [12]=0x42, [64]=0x12 };
            add[16] = keys.group[0];
            check_command(dma, command, 5, 0x18, add, sizeof(add));
            post_packet(dma, 5, 0x18, 0, command++, 0);
            ++station_wakes;
            advance(1);
        }
        const ax210_command_tfd_t *ring = (const void *)((uint8_t *)dma + sizeof(*dma) + PAGE_SIZE);
        const ax210_command_tfd_t *entry = &ring[*cursor % 256];
        const uint8_t *tx = (void *)(uintptr_t)(entry->address + kHHDMOffset);
        const uint8_t *llc = (void *)(uintptr_t)(entry->address3 + kHHDMOffset);
        assert(tx[33] == 0x41 && memcmp(llc, snap, sizeof(snap)) == 0);
        assert(memcmp(llc + 8, reply.data, 99) == 0);
        inject_eapol_tx_completion(dma, ++*cursor);
        ++station_wakes;
        assert(kDhcpStats.state == DHCP_BOUND && live_device->link_up);
    }
}

// Supply the next protected frame while the worker is delivering this one.
static ax210_boot_dma_t *batch_dma;
static uint8_t batch_bssid[6];
static unsigned batch_delivered;

static void *send_batch_reply(void *context)
{
    net_device_t *dev = context;
    uint8_t reply[60] = {0};
    memcpy(reply + 6, dev->mac, 6);
    net_write16(reply + 12, 0x0800);
    assert(dev->ops->transmit(dev, reply, sizeof(reply)) == 0);
    return NULL;
}

static void reply_during_drain(net_device_t *dev)
{
    unsigned rings = irq_wakes;
    if (batch_delivered == 0) {
        // An independent writer can enqueue while knet owns the RX turn.
        pthread_t producer;
        assert(pthread_create(&producer, NULL, send_batch_reply, dev) == 0);
        assert(pthread_join(producer, NULL) == 0);
    } else {
        send_batch_reply(dev);
    }
    assert(irq_wakes == rings);
    if (++batch_delivered < 17)
        post_dhcp_reply(batch_dma, dev->mac, batch_bssid, 100 + batch_delivered,
                        random_u32(), DHCP_MSG_ACK, false);
}

static void check_worker_batch(ax210_boot_dma_t *dma, const uint8_t bssid[6], unsigned *index)
{
    batch_dma = dma;
    memcpy(batch_bssid, bssid, 6);
    on_rx_delivery = reply_during_drain;
    unsigned rearms = rx_rearms;
    unsigned rings = irq_wakes;
    post_dhcp_reply(dma, live_device->mac, bssid, 100, random_u32(), DHCP_MSG_ACK, false);
    post_msix(1, 0);
    ++station_wakes;
    assert(irq_wakes == rings + 1);
    advance(1);
    assert(batch_delivered == 16 && rx_rearms == rearms + 1);
    const ax210_command_tfd_t *ring = (const void *)((const uint8_t *)dma + sizeof(*dma) + PAGE_SIZE);
    const uint8_t *cmd = (const void *)(uintptr_t)(ring[*index % 256].address + kHHDMOffset);
    assert(cmd[6] == 0 && cmd[20] == 0 && cmd[21] == 0); // Automatic also with DEBUG_NET off.
    *index += 16;
    assert(registers[0x460 / 4] == (0x10000u | (uint16_t)*index));
    advance(1);
    assert(batch_delivered == 17 && rx_rearms == rearms + 1);
    on_rx_delivery = NULL;
    inject_eapol_tx_completion(dma, *index);
    ++station_wakes;
    ++*index;
    assert(registers[0x460 / 4] == (0x10000u | (uint16_t)*index));
    inject_eapol_tx_completion(dma, *index);
    ++station_wakes;

    // After the worker's final check, an independent producer must wake it
    // immediately. No RX completion or timer is supplied to rescue the send.
    rings = irq_wakes;
    pthread_t producer;
    assert(pthread_create(&producer, NULL, send_batch_reply, live_device) == 0);
    assert(pthread_join(producer, NULL) == 0);
    assert(irq_wakes == rings + 1);
    ++station_wakes;
    advance(0);
    ++*index;
    assert(registers[0x460 / 4] == (0x10000u | (uint16_t)*index));
    inject_eapol_tx_completion(dma, *index);
    ++station_wakes;
}

// Populate the TFD array before the optional RA/TID diagnostics in BA_NOTIF v5.
static uint8_t *post_ba_progress(ax210_boot_dma_t *dma, unsigned queue, unsigned cursor)
{
    uint8_t *p = post_packet(dma, 0, 0xc5, 0x80, 0, 44);
    p[28] = p[30] = 1;
    p[32] = queue;
    p[34] = cursor;
    p[35] = cursor >> 8;
    ++station_wakes;
    return p;
}

static void check_ba_window(ax210_boot_dma_t *dma, const uint8_t frame[60], unsigned *index)
{
    unsigned first = *index;
    uint64_t frames = live_device->tx_frames, bytes = live_device->tx_bytes;
    for (unsigned i = 0; i < 17; ++i)
        assert(live_device->ops->transmit(live_device, frame, 60) == 0);
    ++station_wakes;
    advance(1);
    assert(registers[0x460 / 4] == (0x20000u | (uint16_t)(first + 16)));

    post_ba_progress(dma, 1, first + 16);
    post_ba_progress(dma, 2, first + 16)[4] = 1;  // Another station.
    post_ba_progress(dma, 2, first + 16)[37] = 3; // Another TID.
    post_ba_progress(dma, 2, first + 16)[28] = 2; // Truncated arrays.
    post_ba_progress(dma, 2, first + 17);          // Beyond posted descriptors.
    uint8_t *status = post_packet(dma, 0, 0x1c, 2, 0, 52);
    status[0] = status[36] = 2;
    put32(status + 48, (uint16_t)(first + 16));
    ++station_wakes;
    advance(1);
    assert(live_device->link_up && live_device->tx_frames == frames);

    // First progress wraps the 16-bit cursor and lets the waiting frame post.
    kDebugLevel = 0;
    post_ba_progress(dma, 2, first + 4);
    advance(1);
    assert(live_device->tx_frames == frames + 4);
    assert(registers[0x460 / 4] == (0x20000u | (uint16_t)(first + 17)));
    kDebugLevel = DEBUG_NET;
    post_ba_progress(dma, 2, first + 4); // Duplicate.
    post_ba_progress(dma, 2, first + 1); // Stale.
    uint8_t *multi = post_packet(dma, 0, 0xc5, 0x80, 0, 52);
    ++station_wakes;
    multi[28] = 2;
    multi[30] = 1;
    multi[32] = 1; // Unrelated TFD queue followed by our data queue.
    multi[40] = 2;
    multi[42] = first + 16;
    multi[43] = (first + 16) >> 8;
    advance(1);
    assert(live_device->tx_frames == frames + 16);
    post_ba_progress(dma, 2, first + 17);
    advance(1);
    advance(1000001);
    assert(live_device->link_up && live_device->tx_frames == frames + 17);
    assert(live_device->tx_bytes == bytes + 17 * 60);
    assert(strstr(ax210_probe_report(), "ba_reclaimed: 13\n"));
    *index += 17;
}

static unsigned debug_rx_delivered;

static void count_debug_rx(net_device_t *dev)
{
    assert(dev == live_device);
    ++debug_rx_delivered;
}

static uint8_t *post_split(ax210_boot_dma_t *dma, const uint8_t sta[6], const uint8_t bssid[6],
                           uint64_t pn, uint8_t info)
{
    uint8_t *p = post_dhcp_reply(dma, sta, bssid, pn, random_u32(), DHCP_MSG_ACK, false);
    p[3] |= 0x40;
    p[4] = info;
    p[64 + 22] = 0xd0;
    p[64 + 23] = 0x12;
    p[64 + 24] |= 0x80;
    return p;
}

static void check_split_rx(ax210_boot_dma_t *dma, const uint8_t sta[6], const uint8_t bssid[6], uint64_t pn)
{
    unsigned start = debug_rx_delivered;
    post_split(dma, sta, bssid, pn + 20, 0x81); // Orphan cannot advance the PN.
    uint8_t *sample = post_split(dma, sta, bssid, pn, 0);
    put32(sample + 36, 0x5303); // VHT80 MCS3
    sample[5] |= 1u << 5;
    post_msix(1, 0);
    ++station_wakes;
    advance(1);
    assert(debug_rx_delivered == start + 1);
    const char *report = ax210_probe_report();
    assert(strstr(report, "ampdu=1 legacy=0 other=0") && strstr(report, "mhz80=1 other_width=0"));
    assert(strstr(report, "rx_vht_mcs: 0=0 1=0 2=0 3=1 4=0 5=0 6=0 7=0\n"));
    assert(strstr(report, "rx_ht_mcs: 0=0 1=0 2=0 3=0 4=0 5=0 6=0 7="));

    // A copied header may have the QoS aggregation bit cleared by hardware.
    post_split(dma, sta, bssid, pn, 1)[64 + 24] &= ~0x80u;
    post_split(dma, sta, bssid, pn, 0x82);
    post_split(dma, sta, bssid, pn, 0x83); // Past the last descriptor.
    post_split(dma, sta, bssid, pn, 0);    // Repeated aggregate.
    post_split(dma, sta, bssid, pn, 0x81);
    post_msix(1, 0);
    ++station_wakes;
    advance(1);
    assert(debug_rx_delivered == start + 3);

    post_split(dma, sta, bssid, pn + 1, 0);
    post_split(dma, sta, bssid, pn + 1, 0x82); // Gap.
    post_split(dma, sta, bssid, pn + 2, 0);
    post_split(dma, sta, bssid, pn + 2, 0x81)[64 + 23] ^= 1; // Different sequence.
    post_split(dma, sta, bssid, pn + 3, 0);
    post_split(dma, sta, bssid, pn + 3, 0x81)[64 + 24] ^= 1; // Different TID.
    post_split(dma, sta, bssid, pn + 4, 0);
    post_split(dma, sta, bssid, pn + 5, 0x81); // Different PN.
    post_dhcp_reply(dma, sta, bssid, pn + 5, random_u32(), DHCP_MSG_ACK, false);
    post_split(dma, sta, bssid, pn + 5, 0x81); // Cannot extend an ordinary frame.
    post_split(dma, sta, bssid, pn + 6, 0)[12] &= ~0x40u;
    post_split(dma, sta, bssid, pn + 6, 0x81);
    post_msix(1, 0);
    ++station_wakes;
    advance(1);
    assert(debug_rx_delivered == start + 8);
    assert(strstr(ax210_probe_report(), "rx_amsdu: split_accepted=7 split_invalid=9 split_first=5 split_last=1\n"));

    kDebugLevel = 0;
    post_split(dma, sta, bssid, pn + 7, 0);
    post_split(dma, sta, bssid, pn + 7, 0x81);
    post_split(dma, sta, bssid, pn + 8, 0)[64 + 26 + 3] |= 0x40; // Wrong key.
    post_split(dma, sta, bssid, pn + 8, 0x81);
    post_msix(1, 0);
    ++station_wakes;
    advance(1);
    assert(debug_rx_delivered == start + 10);
    kDebugLevel = DEBUG_NET;
    assert(strstr(ax210_probe_report(), "rx_amsdu: split_accepted=7 split_invalid=9 split_first=5 split_last=1\n"));
}

static void check_rx_diagnostics(ax210_boot_dma_t *dma, const uint8_t sta[6], const uint8_t bssid[6])
{
    const uint64_t pn = 0xeeeeeeee0000ull;
    const char *row = strstr(ax210_probe_report(), "rx_unicast: decoded=");
    unsigned long decoded;
    assert(row && sscanf(row, "rx_unicast: decoded=%lu", &decoded) == 1);
    on_rx_delivery = count_debug_rx;
    // Malformed frames have higher PNs than the valid one that follows.
    uint8_t *p = post_dhcp_reply(dma, sta, bssid, pn + 1, random_u32(), DHCP_MSG_ACK, false);
    p[12] &= ~0x40u; // MIC not verified.
    p = post_dhcp_reply(dma, sta, bssid, pn + 2, random_u32(), DHCP_MSG_ACK, false);
    p[3] |= 0x40;
    net_write16(p + 64 + 26 + 8 + 2 + 6, 0x888e); // Split EAPOL stays unsupported.
    p[64 + 1] |= 8; // Marked but rejected before decode.
    p = post_dhcp_reply(dma, sta, bssid, pn + 3, random_u32(), DHCP_MSG_ACK, false);
    p[64 + 24] |= 0x80; // QoS A-MSDU flag.
    p = post_dhcp_reply(dma, sta, bssid, pn + 4, random_u32(), DHCP_MSG_ACK, false);
    p[64 + 1] |= 0x04; // More fragments.
    p = post_dhcp_reply(dma, sta, bssid, pn + 5, random_u32(), DHCP_MSG_ACK, false);
    p[64 + 26 + 8 + 2] = 0; // Invalid SNAP header after firmware padding.
    p = post_dhcp_reply(dma, sta, bssid, pn + 6, random_u32(), DHCP_MSG_ACK, false);
    p[64 + 26 + 3] |= 0x40; // Unicast key ID 1.
    p = post_dhcp_reply(dma, sta, bssid, pn + 7, random_u32(), DHCP_MSG_ACK, false);
    p[64 + 4] ^= 2; // Different unicast destination.
    unsigned fragment = dma->completion_head;
    post_dhcp_reply(dma, sta, bssid, pn + 8, random_u32(), DHCP_MSG_ACK, false);
    dma->rx_used[fragment].flags = 1;
    post_dhcp_reply(dma, sta, bssid, pn + 9, random_u32(), DHCP_MSG_ACK, false);
    p = post_dhcp_reply(dma, sta, bssid, pn, random_u32(), DHCP_MSG_ACK, false);
    p[64 + 1] |= 8; // First copy seen by the host, delivered despite the Retry bit.
    p = post_dhcp_reply(dma, sta, bssid, pn, random_u32(), DHCP_MSG_ACK, false);
    p[64 + 1] |= 8; // Retry of the same PN.
    post_dhcp_reply(dma, sta, bssid, pn - 1, random_u32(), DHCP_MSG_ACK, false);
    p = post_dhcp_reply(dma, sta, bssid, pn + 10, random_u32(), DHCP_MSG_ACK, false);
    p[12] &= ~1u;
    p = post_dhcp_reply(dma, sta, bssid, pn + 11, random_u32(), DHCP_MSG_ACK, false);
    p[12] &= ~2u;
    post_msix(1, 0);
    ++station_wakes;
    advance(1);
    assert(debug_rx_delivered == 1);
    char expected[320];
    snprintf(expected, sizeof(expected), "rx_unicast: decoded=%lu decrypt_drop=1 fw_amsdu_drop=1 "
             "air_amsdu_drop=1 header_drop=1 llc_drop=1 key_drop=1 pn_equal=1 pn_older=1 retry_bit=3 retry_decoded=2\n"
             "rx_dma_fragment_buffers: 2\nrx_mpdu_errors: bad_crc=1 overrun=1\n", decoded + 4);
    assert(strstr(ax210_probe_report(), expected));

    kDebugLevel = 0;
    assert(!strstr(ax210_probe_report(), "rx_unicast:"));
    assert(!strstr(ax210_probe_report(), "rx_rates:") && !strstr(ax210_probe_report(), "rx_addba:"));
    post_dhcp_reply(dma, sta, bssid, pn + 1, random_u32(), DHCP_MSG_ACK, false);
    post_msix(1, 0);
    ++station_wakes;
    advance(1);
    assert(debug_rx_delivered == 2);
    kDebugLevel = DEBUG_NET;
    assert(strstr(ax210_probe_report(), expected));
    check_split_rx(dma, sta, bssid, pn + 12);
    on_rx_delivery = NULL;
}

static void post_ba_action(ax210_boot_dma_t *dma, const uint8_t sta[6], const uint8_t peer[6], bool stop)
{
    uint8_t *p = post_packet(dma, 0, 0xc1, 0x80, 0, 64 + 33);
    p[0] = 33;
    p[12] = 3;
    p[42] = 44;
    p[64] = 0xd0;
    memcpy(p + 68, sta, 6);
    memcpy(p + 74, peer, 6);
    memcpy(p + 80, peer, 6);
    if (stop)
        memcpy(p + 88, (uint8_t[]){3, 2, 0, 8, 1, 0}, 6);
    else
        memcpy(p + 88, (uint8_t[]){3, 0, 27, 3, 16, 0, 0, 0xf0, 0xff}, 9);
    ++station_wakes;
}

static void post_ordered_ack(ax210_boot_dma_t *dma, const uint8_t sta[6], const uint8_t peer[6],
                              uint64_t pn, unsigned sn, unsigned nssn)
{
    uint8_t *p = post_dhcp_reply(dma, sta, peer, pn, random_u32(), DHCP_MSG_ACK, false);
    p[5] = sn == 2 || sn == 4 ? 96 : 32;
    if (two_stream)
        put32(p + 36, 0x5313);
    put32(p + 16, (4u << 24) | (sn << 12) | nssn);
    p[64 + 22] = sn << 4;
    p[64 + 23] = sn >> 4;
    p[64 + 24] = 0;
    post_msix(1, 0);
    ++station_wakes;
}

static void check_ack_merge(ax210_boot_dma_t *dma, unsigned *index, const ax210_command_tfd_t *ring)
{
    uint8_t frame[60] = {2};
    memcpy(frame + 6, live_device->mac, 6);
    net_write16(frame + 12, 0x0800);
    frame[14] = 0x45;
    net_write16(frame + 16, 40);
    frame[23] = 6;
    frame[46] = 0x50;
    frame[47] = 0x10;
    frame[48] = 0x80;
    if (rx_ba)
        assert(ax210_control_command("ack merge", 9) == 0);
    for (unsigned i = 1; i <= 16; ++i) {
        net_write32(frame + 42, i == 9 ? 8 : i);
        frame[35] = i == 11 ? 1 : 0; // Different source port.
        frame[47] = i == 12 ? 0x11 : 0x10;
        frame[48] = i == 13 ? 0 : 0x80;
        frame[17] = i == 14 ? 41 : 40;
        frame[46] = i == 15 ? 0x60 : 0x50;
        if (rx_ba && i == 16)
            assert(ax210_control_command("ack normal", 10) == 0);
        assert(live_device->ops->transmit(live_device, frame, sizeof(frame)) == 0);
    }
    ++station_wakes;
    advance(1);
    const unsigned expected[] = {1, 2, 3, 7, 8, 8, 10, 11, 12, 13, 14, 15, 16};
    unsigned frames = sizeof(expected) / sizeof(expected[0]);
    assert(registers[0x460 / 4] == (0x20000u | (uint16_t)(*index + frames)));
    for (unsigned i = 0; i < frames; ++i) {
        const uint8_t *cmd = (const void *)(uintptr_t)(ring[(*index + i) % 256].address + kHHDMOffset);
        assert(net_read32(cmd + 96) == expected[i]);
    }
    *index += frames;
    inject_tx_completion(dma, 2, *index);
    ++station_wakes;
    if (rx_ba)
        assert(strstr(ax210_probe_report(), "ack_merge=0 acks_replaced=3"));
}

static void check_rx_ba(ax210_boot_dma_t *dma, const uint8_t sta[6], const uint8_t peer[6],
                        unsigned *cursor, unsigned *command, unsigned *index, const ax210_command_tfd_t *ring)
{
    assert(strstr(ax210_probe_report(), "rx_policy: ack_merge=0"));
    advance(1);
    post_ba_action(dma, sta, peer, false);
    advance(1);
    const uint32_t alloc[] = {0, 1, 0, (64u << 16) | 4095u};
    check_command(dma, *command, 5, 0x16, alloc, sizeof(alloc));
    put32(post_packet(dma, 5, 0x16, 0, *command - 1, 4), 4);
    ++station_wakes;
    advance(1);
    const char *before_alloc = auto_reconnect && radio_session == 2 ?
                               "rx_policy: ack_merge=0 ba_starts=1" : "rx_policy: ack_merge=0 ba_starts=0";
    assert(strstr(ax210_probe_report(), before_alloc));
    if (timeout_rx_ba || auto_timeout) {
        advance(1000001);
        if (rx_ba)
            assert(strstr(ax210_probe_report(), "phy_test: requested=auto"));
        return;
    }
    put32(post_packet(dma, 5, 0x16, 0, (*command)++, 4), reject_rx_ba ? UINT32_MAX : 4);
    ++station_wakes;
    advance(1);
    const ax210_command_tfd_t *mgmt = (const void *)((const uint8_t *)dma + sizeof(*dma) + PAGE_SIZE);
    const uint8_t *cmd = (const void *)(uintptr_t)(mgmt[*cursor].address + kHHDMOffset);
    assert(memcmp(cmd + 56, (uint8_t[]){3, 1, 27, reject_rx_ba ? 37 : 0, 0, 2,
                                       reject_rx_ba ? 0 : 16, 0, 0}, 9) == 0);
    inject_tx_completion(dma, 1, ++*cursor);
    ++station_wakes;
    advance(1);
    if (reject_rx_ba) {
        assert(strstr(ax210_probe_report(), "rx_ba: starts=0 rejected=1"));
        assert(strstr(ax210_probe_report(), "rx_policy: ack_merge=0"));
        return;
    }
    if (!rx_ba) {
        assert(strstr(ax210_probe_report(), "rx_policy: ack_merge=1"));
        check_ack_merge(dma, index, ring);
        advance(1);
        if (auto_reconnect && radio_session == 1)
            return; // Leave the agreement active across the simulated channel change.
    }
    on_rx_delivery = count_debug_rx;
    unsigned start = debug_rx_delivered;
    post_ordered_ack(dma, sta, peer, 2, 0, 4095);
    advance(1);
    assert(debug_rx_delivered == start);
    post_ordered_ack(dma, sta, peer, 1, 4095, 1);
    advance(1);
    assert(debug_rx_delivered == start + 2);
    post_ordered_ack(dma, sta, peer, 2, 0, 1);
    post_ordered_ack(dma, sta, peer, 4, 2, 1);
    put32(post_packet(dma, 0, 0xc3, 0x80, 0, 4), (3u << 16) | 5);
    ++station_wakes;
    advance(1);
    assert(debug_rx_delivered == start + 2);
    put32(post_packet(dma, 0, 0xc2, 0x80, 0, 8) + 4, (4u << 24) | 3);
    ++station_wakes;
    advance(1);
    assert(debug_rx_delivered == start + 3);
    post_ordered_ack(dma, sta, peer, 5, 4, 3);
    advance(1);
    advance(100001);
    assert(debug_rx_delivered == start + 4);
    if (rx_ba)
        assert(strstr(ax210_probe_report(), "ampdu_runs=2 ampdu_desc=5"));
    if (rx_ba && two_stream)
        assert(strstr(ax210_probe_report(), "rx_trial: nss2=4 "));
    // SN 5 is missing. SN 6 must wait until firmware retires the agreement.
    post_ordered_ack(dma, sta, peer, 7, 6, 5);
    advance(1);
    assert(debug_rx_delivered == start + 4);
    post_ba_action(dma, sta, peer, true);
    advance(1);
    const uint32_t remove[] = {2, 1, 0, 0};
    check_command(dma, *command, 5, 0x16, remove, sizeof(remove));
    assert(debug_rx_delivered == start + 4);
    put32(post_packet(dma, 5, 0x16, 0, (*command)++, 4), 0);
    ++station_wakes;
    advance(1);
    assert(debug_rx_delivered == start + 5);
    advance(100001);
    assert(debug_rx_delivered == start + 5);
    on_rx_delivery = NULL;
    assert(strstr(ax210_probe_report(), "rx_policy: ack_merge=0"));
    if (!auto_reconnect)
        assert(strstr(ax210_probe_report(), "rx_ba: starts=1 rejected=0 stops=1 ordered=5 ignored=1 releases=1"));
}

static void announce_channel_change(ax210_boot_dma_t *dma)
{
    // The selected AP announces a move to DFS channel 52.
    uint8_t beacon[192];
    size_t bytes = make_beacon(beacon, false);
    memcpy(beacon + bytes, (uint8_t[]){37, 3, 1, 52, 1}, 5);
    beacon[0] += 5;
    memcpy(post_packet(dma, 0, 0xc1, 0x80, 0, bytes + 5), beacon, bytes + 5);
    ++station_wakes;
    advance(1);
}

static void run_live_dhcp(ax210_boot_dma_t *dma, const uint8_t sta[6], const uint8_t bssid[6],
                           unsigned index, unsigned command, bool firmware_fault)
{
    const uint64_t floor = 0x456789abcdefull;
    uint64_t initial_tx = live_device->tx_frames;
    unsigned management_next = index;
    unsigned queue = wide_join ? 2 : 1;
    if (wide_join)
        index = 65532;
    advance(1);
    assert(live_device != NULL && live_device->link_up && kDhcpStats.state == DHCP_SELECTING);
    assert(kNetIPv4Address == 0 && memcmp(sta, live_device->mac, 6) == 0);
    inject_tx_completion(dma, queue, ++index);
    ++station_wakes;
    post_dhcp_reply(dma, sta, bssid, floor + 1, random_u32() + 1, DHCP_MSG_OFFER, true);
    advance(1);
    assert(kDhcpStats.state == DHCP_SELECTING);
    post_dhcp_reply(dma, sta, bssid, floor + 2, random_u32(), DHCP_MSG_OFFER, true);
    advance(1);
    assert(kDhcpStats.state == DHCP_REQUESTING && kNetIPv4Address == 0);
    inject_tx_completion(dma, queue, ++index);
    ++station_wakes;
    bool quiet_profile = lifecycle && radio_session == 2;
    if (quiet_profile)
        kDebugLevel = 0;
    post_dhcp_reply(dma, sta, bssid, floor + 3, random_u32(), DHCP_MSG_ACK, !wide_join);
    advance(1);
    assert(kDhcpStats.state == DHCP_BOUND && kNetIPv4Address == NET_IPV4(192, 0, 2, 2));
    assert(kNetIPv4Netmask == NET_IPV4(255, 255, 255, 0));
    assert(kNetIPv4Gateway == NET_IPV4(192, 0, 2, 1) && kDhcpStats.lease_dns == kNetIPv4Gateway);
    assert(strstr(ax210_probe_report(), "phase: station-dhcp-bound") != NULL);

    assert(strstr(ax210_probe_report(), station_channel == 1 ? "band: 2.4 GHz\n" : "band: 5 GHz\n"));
    const char *profile_report = ax210_probe_report();
    if (auto_reconnect) {
        assert(!kDebugLevel && !kWifiPhyTest);
        assert(strstr(profile_report, "rx_policy: ack_merge=0"));
        const char *stats = strstr(profile_report, "station_rx: completed=");
        assert(stats && !strstr(stats + 1, "station_rx:"));
        assert(strstr(profile_report, large_ampdu ? "rx_profile: rx_two=1 ampdu_64k=1" :
                                                  "rx_profile: rx_two=0 ampdu_64k=0"));
        if (large_ampdu) {
            const ax210_command_tfd_t *ring = (const void *)((const uint8_t *)dma + sizeof(*dma) +
                                                           PAGE_SIZE + 256 * 256 + 17 * PAGE_SIZE);
            check_rx_ba(dma, sta, bssid, &management_next, &command, &index, ring);
            if (auto_timeout)
                return;
        }
        announce_channel_change(dma);
        assert(!live_device->link_up && strstr(ax210_probe_report(), "rx_policy: ack_merge=0"));
        return;
    }
    if (zero_basic)
        assert(strstr(profile_report, "ap_vht_basic: present=1 map=0x0000 unsupported=0\n"));
    if (phy_test) {
        const char *confirmed[] = {
            "mode=HT width_mhz=40 qos_queue=2", "mode=legacy width_mhz=20 qos_queue=0",
            "mode=legacy width_mhz=20 qos_queue=2", "mode=HT width_mhz=20 qos_queue=2",
            "mode=HT width_mhz=20 qos_queue=2", "mode=HT width_mhz=20 qos_queue=2",
            "mode=HT width_mhz=40 qos_queue=2", "mode=HT width_mhz=40 qos_queue=2",
        };
        assert(strstr(profile_report, confirmed[radio_session - 1]));
        assert(strstr(profile_report, "ap_vht_basic: present=1 map=0xfffc unsupported=0\n"));
        if (radio_session == 6)
            assert(strstr(profile_report, "phy_test: requested=ht20-phy\n"));
        if (radio_session == 7)
            assert(strstr(profile_report, "phy_test: requested=ht40\n"));
        assert(strstr(profile_report, (two_stream || radio_session == 5) ? "rx_chain_count: 2\n" : "rx_chain_count: 1\n"));
        if (radio_session < 8) {
            const char *next[] = {"phy legacy", "phy wmm", "phy ht20", "phy ht20-rx2", "phy ht20-phy", "phy ht40", "phy auto"};
            const char *cmd = next[radio_session - 1];
            kDebugLevel = 0;
            assert(ax210_control_command(cmd, strlen(cmd)) < 0);
            kDebugLevel = DEBUG_NET;
            assert(ax210_control_command("phy ht80", 8) < 0);
            assert(ax210_control_command(cmd, strlen(cmd)) == 0);
            assert(ax210_control_command(cmd, strlen(cmd)) == 0);
            ++station_wakes;
            advance(1);
            assert(!live_device->link_up && kNetIPv4Address == 0 && ax210_shutdown_waiting());
        } else {
            advance(10000001);
            assert(!live_device->link_up && ax210_shutdown_waiting());
        }
        return;
    }
    if (setup_fault && radio_session == 2) {
        assert(strstr(profile_report, "generation: 2\n"));
        assert(strstr(profile_report, "fault_context: generation=1 stage=peer-update last_command=01:18"));
        assert(strstr(profile_report, "channel=44 width_mhz=80"));
        assert(strstr(profile_report, "fault_fw: lmac=0x00000051/81"));
    }
    assert(strstr(profile_report, "ap_advertised:") && (strstr(profile_report, "ap_rates:") != NULL) == !quiet_profile);
    assert((strstr(profile_report, "wide_profile_5g:") != NULL) == !quiet_profile);
    if (quiet_profile)
        kDebugLevel = DEBUG_NET;
    if (station_channel == 44)
        assert(strstr(ax210_probe_report(), "ap_advertised: wmm_params=1 ht=1 vht=1 width_mhz=80 invalid=0x00"));
    if (passive_client) {
        assert(strstr(ax210_probe_report(), "nvm_active20=0x000 nvm_width20=0x000 mcc_active20=0x000"));
        assert(strstr(ax210_probe_report(), (wide_join || phy_test) ? "mcc_width20=0x00f" : no_20mhz ? "mcc_width20=0x000" : "mcc_width20=0x004"));
        assert(strstr(ax210_probe_report(), indoor_denied ? "profile_5g: indoor=0" : "profile_5g: indoor=1"));
    }
    if (dual_band) {
        const char *reason = indoor_denied || no_20mhz ? "2.4 GHz eligible" :
                             high_absent ? "no eligible 5 GHz AP after scanning" :
                             high_fallback && station_channel == 1 ? "5 GHz join retries exhausted" : "preferred 5 GHz";
        assert(strstr(ax210_probe_report(), reason));
    }

    // After the lease, transmit enough frames to cross the scheduler ring.
    uint8_t frame[60] = { 255, 255, 255, 255, 255, 255 };
    memcpy(frame + 6, sta, 6);
    net_write16(frame + 12, 0x0806);
    if (ba_window) {
        check_ba_window(dma, frame, &index);
        initial_tx += 17;
    }
    unsigned long reads_before;
    const char *radio_before = strstr(ax210_probe_report(), "radio_switch:");
    assert(radio_before && sscanf(radio_before, "radio_switch: reads=%lu", &reads_before) == 1);
    bool tlc_ready = !(lifecycle && radio_session == 2);
    assert(strstr(ax210_probe_report(), tlc_ready ? "firmware_rate_table: configured" : "firmware_rate_table: unconfigured"));
    const char *rate_before = strstr(ax210_probe_report(), "requested=auto posted_54=");
    unsigned long fast_before;
    assert(rate_before && sscanf(rate_before, "requested=auto posted_54=%lu", &fast_before) == 1);
    assert(ax210_control_command("rate 540", 8) < 0);
    if (!phy_test && !rx_ba)
        assert(ax210_control_command("phy legacy", 10) < 0);
    const ax210_command_tfd_t *data_ring = (const void *)((const uint8_t *)dma + sizeof(*dma) + PAGE_SIZE);
    if (wide_join) {
        assert(strstr(profile_report, ht40_join ? "last_unicast_rx_rate_flags=0x00000a07" : "last_unicast_rx_rate_flags=0x00001307"));
        assert(strstr(profile_report, ht40_join ? "station_data: mode=HT width_mhz=40 qos_queue=2 management_queue=1" :
                                                 "station_data: mode=VHT width_mhz=80 qos_queue=2 management_queue=1"));
        data_ring = (const void *)((const uint8_t *)data_ring + 256 * 256 + 17 * PAGE_SIZE);
    } else
        assert(strstr(profile_report, "station_data: mode=legacy width_mhz=20 qos_queue=0"));
    for (unsigned i = 0; i < 260; ++i) {
        if (i == 1)
            assert(ax210_control_command("rate 54", 7) == 0);
        if (i == 4)
            assert(ax210_control_command("rate basic", 10) == 0);
        if (i == 5)
            assert(ax210_control_command("rate auto", 9) == 0);
        frame[0] = (i == 3 || i == 7) ? 0xff : 0x02;
        net_write16(frame + 12, (i == 2 || i == 6) ? 0x0806 : 0x0800);
        assert(live_device->ops->transmit(live_device, frame, sizeof(frame)) == 0);
        ++station_wakes;
        advance(1);
        const uint8_t *cmd = (const void *)(uintptr_t)(data_ring[index % 256].address + kHHDMOffset);
        if (wide_join) {
            assert(cmd[3] == 2 && cmd[32] == 0x88 && cmd[33] == 0x41 && cmd[4] == 80);
            assert(cmd[8] == 0 && cmd[9] == 0x2d && cmd[56] == 0 && cmd[57] == 0);
            const ax210_command_tfd_t *entry = &data_ring[index % 256];
            assert(entry->length2 == 40 && entry->address3 == entry->address + 60);
            assert(entry->length3 == 54 && memcmp(cmd + 66, frame + 12, 48) == 0);
            if (i == 0) {
                inject_tx_completion(dma, 1, index + 1);
                ++station_wakes;
                assert(live_device->tx_frames == initial_tx + 2);
            }
        }
        bool delegated = tlc_ready && (i == 0 || i == 5 || i >= 8);
        assert(cmd[6] == (delegated ? 0 : 1) && cmd[7] == 0);
        assert(cmd[20] == (station_channel > 14 && i == 1 ? 7 : 0));
        assert(cmd[21] == (delegated ? 0 : station_channel > 14 ? 0x41 : 0x40));
        // The hardware cursor advances through 256 while the DMA slots wrap.
        assert(registers[0x460 / 4] == (queue << 16 | (uint16_t)(index + 1)));
        inject_tx_completion(dma, queue, ++index);
        ++station_wakes;
        assert(live_device->tx_frames == initial_tx + 3 + i);
    }
    assert(live_device->tx_frames == initial_tx + 262);
    const char *rate_report = ax210_probe_report();
    if (wide_join)
        assert(strstr(rate_report, ht40_join ? "ht_tx_success: 262 vht_tx_success: 0" : "ht_tx_success: 0 vht_tx_success: 262"));
    const char *rate_after = strstr(rate_report, "requested=auto posted_54=");
    unsigned long fast_after;
    assert(rate_after && sscanf(rate_after, "requested=auto posted_54=%lu", &fast_after) == 1);
    assert(fast_after == fast_before + (station_channel > 14));
    unsigned long reads, cycles, peak;
    const char *radio = strstr(rate_report, "radio_switch:");
    assert(radio && sscanf(radio, "radio_switch: reads=%lu cycles=%lu max_cycles=%lu", &reads, &cycles, &peak) == 3);
    // TX completion advances the fixture clock by 10 ms per frame: 2.6 s here.
    assert(reads >= reads_before + 2 && reads <= reads_before + 3);
    assert(peak > 0 && cycles >= peak);
    if (tx_burst) {
        const ax210_command_tfd_t *ring = (const void *)((const uint8_t *)dma + sizeof(*dma) + PAGE_SIZE);
        // The first producer rings before park; followers share its wake.
        // Submit bursts across both descriptor and hardware cursor wraps.
        for (unsigned batch = 0; batch < 1024; ++batch) {
            unsigned rings = irq_wakes;
            for (unsigned i = 0; i < 64; ++i) {
                frame[14] = (uint8_t)(index + i);
                assert(live_device->ops->transmit(live_device, frame, sizeof(frame)) == 0);
                assert(irq_wakes == rings + 1);
            }
            ++station_wakes;
            assert(live_device->ops->transmit(live_device, frame, sizeof(frame)) == NET_TX_BUSY);
            advance(1);
            for (unsigned group = 0; group < 4; ++group) {
                assert(registers[0x460 / 4] == (0x10000u | (uint16_t)(index + 16)));
                for (unsigned slot = 0; slot < 16; ++slot) {
                    const ax210_command_tfd_t *entry = &ring[(index + slot) % 256];
                    const uint8_t *body = (void *)(uintptr_t)(entry->address3 + kHHDMOffset);
                    assert(body[8] == (uint8_t)(index + slot));
                }
                // An old cursor cannot release freshly posted DMA slots.
                if (batch == 0 && group == 0) {
                    inject_eapol_tx_completion(dma, index);
                    ++station_wakes;
                    assert(live_device->tx_frames == initial_tx + 262);
                }
                // Completions can arrive together before one worker wake.
                for (unsigned slot = 0; slot < 16; ++slot) {
                    uint8_t *reply = post_packet(dma, 0, 0x1c, 1, index & 255, 48);
                    reply[0] = reply[36] = reply[40] = 1;
                    put32(reply + 4, 0x4107); // Successful 54 Mbit/s delivery.
                    put32(reply + 44, (uint16_t)++index);
                    ++station_wakes;
                }
                advance(10);
            }
        }
        assert(live_device->tx_frames == initial_tx + 262 + 65536);
        assert(strstr(ax210_probe_report(), "mailbox_full=1024 radio_failed=0"));
        uint64_t bytes_before = live_device->tx_bytes;
        unsigned long reports_before;
        const char *feedback = strstr(ax210_probe_report(), "tx_feedback:");
        assert(feedback && sscanf(feedback, "tx_feedback: reports=%lu", &reports_before) == 1);
        for (unsigned i = 0; i < 4; ++i) {
            assert(live_device->ops->transmit(live_device, frame, sizeof(frame) - i) == 0);
        }
        ++station_wakes;
        advance(1);
        uint8_t *completion = post_packet(dma, 0, 0x1c, 1, index & 255, 48);
        completion[0] = completion[36] = 1;
        completion[40] = 0x83; // First frame failed, following three already ACKed.
        completion[3] = 3;
        put32(completion + 4, 0x4107);
        index += 4;
        put32(completion + 44, (uint16_t)index);
        ++station_wakes;
        advance(1);
        assert(live_device->tx_bytes == bytes_before + 59 + 58 + 57);
        assert(strstr(ax210_probe_report(), "mailbox_full=1024 radio_failed=1"));
        feedback = strstr(ax210_probe_report(), "tx_feedback:");
        unsigned long reports, no_ack;
        unsigned rate;
        assert(feedback && sscanf(feedback, "tx_feedback: reports=%lu no_ack_attempts=%lu last_rate_flags=0x%x",
                                  &reports, &no_ack, &rate) == 3);
        assert(reports == reports_before + 1 && no_ack == 3 && rate == 0x4107);
        assert(strstr(feedback, " 54=65536\n")); // Failed status did not add a success.
        unsigned long delegated;
        const char *posts = strstr(feedback, "firmware_rate_posts:");
        assert(posts && sscanf(posts, "firmware_rate_posts: %lu", &delegated) == 1);
        assert(delegated == 254 + 65536 + 4);

        char debug_snapshot[1024];
        assert(strlen(feedback) < sizeof(debug_snapshot));
        strcpy(debug_snapshot, feedback);
        kDebugLevel = 0;
        const char *quiet = ax210_probe_report();
        assert(strstr(quiet, "phase: station-dhcp-bound") && strstr(quiet, "requested=auto"));
        assert(!strstr(quiet, "tx_feedback:") && !strstr(quiet, "radio_switch:") &&
               !strstr(quiet, "irq_fh:") && !strstr(quiet, "irq_hw:"));
        post_msix(0, 1u << 7);
        ++station_wakes;
        advance(1);
        check_worker_batch(dma, bssid, &index);
        kDebugLevel = DEBUG_NET;
        feedback = strstr(ax210_probe_report(), "tx_feedback:");
        assert(feedback && strcmp(feedback, debug_snapshot) == 0);
    }
    if (two_stream && rx_ba) {
        assert(strstr(ax210_probe_report(), "rx_chain_count: 2"));
        check_ack_merge(dma, &index, data_ring);
    } else if (!rx_ba)
        assert(ax210_control_command("ack merge", 9) < 0);
    if (rx_debug)
        check_rx_diagnostics(dma, sta, bssid);
    if (wide_join) {
        uint8_t *action = post_packet(dma, 0, 0xc1, 0x80, 0, 64 + 33);
        action[0] = 33;
        action[12] = 3;
        action[42] = 44;
        action[64] = 0xd0;
        memcpy(action + 68, sta, 6);
        memcpy(action + 74, bssid, 6);
        memcpy(action + 80, bssid, 6);
        memcpy(action + 88, (uint8_t[]){3, 0, 52, 15, 16, 0, 0, 0xc0, 0xab}, 9);
        if (rx_debug) {
            uint8_t *again = post_packet(dma, 0, 0xc1, 0x80, 0, 64 + 33);
            memcpy(again, action, 64 + 33);
            ++station_wakes;
        }
        ++station_wakes;
        advance(1);
        const ax210_command_tfd_t *mgmt = (const void *)((const uint8_t *)dma + sizeof(*dma) + PAGE_SIZE);
        const uint8_t *cmd = (const void *)(uintptr_t)(mgmt[management_next].address + kHHDMOffset);
        assert(cmd[32] == 0xd0 && cmd[3] == 1 && cmd[4] == 33);
        assert(memcmp(cmd + 56, (uint8_t[]){3, 1, 52, 37, 0, 14, 0, 0, 0}, 9) == 0);
        if (rx_debug)
            assert(strstr(ax210_probe_report(), "rx_addba: requests=2 declines_posted=1 busy=1 tids=0x0008 "
                          "last_tid=3 immediate=1 amsdu=1 window=64 ssn=2748\n"));
        inject_tx_completion(dma, 1, ++management_next);
        ++station_wakes;
        if (rx_ba || (large_ampdu && !ht40_join)) {
            check_rx_ba(dma, sta, bssid, &management_next, &command, &index, data_ring);
        } else {
            // A VHT reply cannot upgrade a single-stream offer. An HT reply
            // retains the offered receive chains without the VHT agreement.
            assert(strstr(ax210_probe_report(), ht40_join ? "rx_two=1 ampdu_64k=0" : "rx_two=0 ampdu_64k=0"));
            advance(1);
            post_ba_action(dma, sta, bssid, false);
            advance(1);
            cmd = (const void *)(uintptr_t)(mgmt[management_next].address + kHHDMOffset);
            assert(memcmp(cmd + 56, (uint8_t[]){3, 1, 27, 37, 0, 2, 0, 0, 0}, 9) == 0);
            inject_tx_completion(dma, 1, ++management_next);
            ++station_wakes;
            advance(1);
            assert(strstr(ax210_probe_report(), "rx_policy: ack_merge=0 ba_starts=0"));
        }
        if (timeout_rx_ba)
            return;
        rotate_group(dma, &management_next, command, sta, bssid);
    }
    if (lifecycle && radio_session == 1) {
        rotate_group(dma, &index, command, sta, bssid);
        // The AP remains present without user traffic, then sends a departure.
        uint8_t beacon[192];
        size_t bytes = make_beacon(beacon, false);
        for (unsigned i = 0; i < 60; ++i) {
            uint8_t *p = post_packet(dma, 0, 0xc1, 0x80, 0, bytes);
            memcpy(p, beacon, bytes);
            ++station_wakes;
            advance(10000000);
            assert(live_device->link_up && kDhcpStats.state == DHCP_BOUND);
        }
        uint8_t *p = post_packet(dma, 0, 0xc1, 0x80, 0, 64 + 26);
        p[0] = 26;
        p[12] = 3;
        p[42] = station_channel;
        p[64] = 0xa0;
        memcpy(p + 68, sta, 6);
        memcpy(p + 74, bssid, 6);
        memcpy(p + 80, bssid, 6);
        p[88] = 1;
        ++station_wakes;
        advance(1);
    } else if (lifecycle) {
        uint8_t *notice = post_packet(dma, 0, 0xa2, 0x80, 0, 20);
        put32(notice + 4, 21);
        ++station_wakes;
        advance(1);
    } else if (tx_timeout) {
        assert(live_device->ops->transmit(live_device, frame, sizeof(frame)) == 0);
        ++station_wakes;
        advance(1);
        // A completion on the management queue cannot release the data descriptor.
        inject_tx_completion(dma, 1, index + 1);
        ++station_wakes;
        post_packet(dma, 0, 0xc5, 0x80, 0, 0);
        ++station_wakes;
        advance(1);
        assert(live_device->link_up && !tx_timeout_log[0]);
        advance(1000000);
        char expected[256];
        unsigned first = (uint16_t)index;
        unsigned next = (uint16_t)(index + 1);
        snprintf(expected, sizeof(expected), "queue=2 first=%u next=%u pending=1 frame_bytes=60 ignored=1 "
                 "last_ignored_queue=1 last_ignored_cursor=%u ba_notices=1 rx_since_post=2 rx_backlog=0", first, next, next);
        assert(strstr(tx_timeout_log, expected));
    } else if (country_refresh) {
        announce_channel_change(dma);
    } else if (radio_irq || radio_backstop) {
        // A benign edge samples the enabled level and starts a fresh backstop.
        post_msix(0, 1u << 7);
        ++station_wakes;
        advance(1);
        assert(live_device->link_up);
        unsigned long after_edge;
        const char *radio = strstr(ax210_probe_report(), "radio_switch:");
        assert(radio && sscanf(radio, "radio_switch: reads=%lu", &after_edge) == 1);
        assert(after_edge == reads + 1);
        registers[0x24 / 4] &= ~TEST_RADIO_ENABLED;
        if (radio_irq) {
            post_msix(1, 1u << 7);
            ++station_wakes;
        } else {
            advance(999999);
            assert(live_device->link_up);
        }
        advance(1);
    } else if (firmware_fault) {
        assert(live_device->ops->transmit(live_device, frame, sizeof(frame)) == 0);
        ++station_wakes;
        advance(1);
        post_msix(1, 1u << 25);
        ++station_wakes;
        advance(1);
        assert(!live_device->link_up && (config[4 / 4] & TEST_MASTER) != 0);
        registers[0x41c / 4] = 0x51;
        advance(2);
        assert(registers[0x40c / 4] == 0x804000 + 24);
    } else {
        advance(10000000);
    }
    assert(kNetIPv4Address == 0 && kDhcpStats.lease_dns == 0 && !live_device->link_up);
    assert(live_udp == NULL && tcp_disconnects == radio_session - (unsigned)(high_fallback || retry_qos) && ax210_shutdown_waiting());
}

static void run_circular_rx(ax210_boot_dma_t *dma, const char *scenario,
                            const uint8_t sta[6], const uint8_t bssid[6])
{
    if (strcmp(scenario, "wpa2-rx-duplicate") == 0) {
        uint16_t token = dma->rx_free[dma->completion_head].token;
        post_circular(dma, token, 0);
        post_circular(dma, token, 0);
        advance(1);
        return;
    }
    const uint64_t group_floor = 0x456789abcdefull;
    post_protected(dma, 1, 0, false, true, sta, bssid);
    post_protected(dma, 1, 0, false, true, sta, bssid); // Replay.
    post_protected(dma, 2, 0, false, false, sta, bssid); // Bad MIC.
    unsigned first_fragment = dma->completion_head;
    post_protected(dma, 9, 0, false, true, sta, bssid);
    dma->rx_used[first_fragment].flags = 1;
    post_protected(dma, 10, 0, false, true, sta, bssid); // Final part of the DMA fragment chain.
    post_protected(dma, 1, 0, true, true, sta, bssid); // Independent TID.
    post_protected(dma, group_floor, 2, false, true, sta, bssid); // GTK initial floor.
    post_protected(dma, group_floor + 1, 2, false, true, sta, bssid);
    post_protected(dma, group_floor + 2, 1, false, true, sta, bssid); // Wrong GTK ID.
    advance(1);
    for (unsigned i = 0; i < 2 * AX210_RX_COUNT; ++i) {
        unsigned read = dma->completion_head;
        if (i == AX210_RX_COUNT)
            post_protected(dma, 2, 0, false, true, sta, bssid);
        else
            post_circular(dma, dma->rx_free[read].token, 0);
        if ((i + 1) % 8 == 0) {
            advance(1);
            assert(!ax210_shutdown_waiting());
        }
    }
    advance(25000000);
}

static void run_wpa2_station(ax210_boot_dma_t *dma, unsigned index, unsigned command, const char *scenario,
                              const uint8_t sta[6], const uint8_t bssid[6])
{
    os64_wifi_event_t event;
    assert(ax210_station_read(&unrelated_task, &event) < 0);
    assert(ax210_station_read(&station_owner, &event) == 1 && event.kind == (wpa2_keys ? OS64_WIFI_ASSOCIATED_KEYS : OS64_WIFI_ASSOCIATED));
    assert(event.generation == radio_session && event.ssid_length == 4 && memcmp(event.ssid, "Lab\n", 4) == 0);
    assert(event.length == 22 && event.data[0] == 48 && event.data[1] == 20);
    assert(memcmp(event.station, sta, 6) == 0 && memcmp(event.bssid, bssid, 6) == 0);
    uint64_t generation = event.generation;
    assert(ax210_station_read(&station_owner, &event) == 1 && event.kind == OS64_WIFI_EAPOL);
    assert(event.generation == generation && event.length == 99 && event.data[6] == 0x8a);
    assert(ax210_station_read(&station_owner, &event) == 0);

    os64_wifi_reply_t reply = {
        .generation = generation + 1,
        .length = OS64_WIFI_REPLY_MAX,
        .data = { 2, 3, 0, 117, 2, 1, 0x0a, [98] = 22 },
    };
    assert(ax210_station_send(&station_owner, &reply, NULL) < 0);
    reply.generation = generation - 1;
    assert(ax210_station_send(&station_owner, &reply, NULL) < 0);
    reply.generation = generation;
    assert(ax210_station_send(&unrelated_task, &reply, NULL) < 0);
    assert(ax210_station_send(&station_owner, &reply, NULL) == 1);
    ++station_wakes;
    assert(ax210_station_send(&station_owner, &reply, NULL) == 0);
    if (strcmp(scenario, "wpa2-handshake-owner-exit") == 0) {
        ax210_station_departed(&station_owner);
        ++station_wakes;
        assert(ax210_station_send(&station_owner, &reply, NULL) < 0);
        assert(ax210_station_read(&station_owner, &event) < 0);
        advance(1);
        assert(registers[0x460 / 4] != (1u << 16 | (index + 1)));
        return;
    }

    advance(1);
    assert(registers[0x460 / 4] == (1u << 16 | (index + 1)));
    check_station_tx(dma, index, &reply);
    inject_eapol_tx_completion(dma, index + 1);
    uint8_t *key = post_eapol_key(dma, sta, bssid, true);
    key[5] = 0x13;
    key[6] = 0xca;
    advance(1);
    assert(ax210_station_read(&station_owner, &event) == 1 && event.kind == OS64_WIFI_EAPOL);
    assert(event.generation == generation && event.data[5] == 0x13 && event.data[6] == 0xca);
    reply.length = 99;
    reply.data[3] = 95;
    reply.data[5] = 3;
    reply.data[98] = 0;
    const os64_wifi_keys_t keys = {
        .pairwise = { 0xa9, 0xb8 }, .group = { 0x44, 0x55 },
        .group_id = 2, .group_rsc = { 0xef, 0xcd, 0xab, 0x89, 0x67, 0x45 },
    };
    if (wpa2_keys) {
        assert(ax210_station_send(&station_owner, &reply, NULL) < 0);
        assert(ax210_station_send(&unrelated_task, &reply, &keys) < 0);
        ++reply.generation;
        assert(ax210_station_send(&station_owner, &reply, &keys) < 0);
        --reply.generation;
    }
    assert(ax210_station_send(&station_owner, &reply, wpa2_keys ? &keys : NULL) == 1);
    ++station_wakes;
    if (wpa2_keys)
        assert(ax210_station_send(&station_owner, &reply, &keys) < 0);
    advance(1);
    check_station_tx(dma, index + 1, &reply);
    if (wpa2_keys)
        assert(dma->command_ring[command].count == 0); // M4 is still in flight.
    inject_eapol_tx_completion(dma, index + 2);
    if (!wpa2_keys)
        return;

    uint8_t pairwise[80] = { [0] = 1, [4] = 1, [12] = 2, [16] = 0xa9, [17] = 0xb8 };
    uint8_t group[80] = { [0] = 1, [4] = 1, [8] = 2, [12] = 0x42, [16] = 0x44, [17] = 0x55,
                          [64] = 0xef, [65] = 0xcd, [66] = 0xab, [67] = 0x89, [68] = 0x67, [69] = 0x45 };
    const uint8_t wiped[80] = {0};
    check_command(dma, command, 5, 0x18, pairwise, sizeof(pairwise));
    assert(!ax210_shutdown_waiting() && dma->command_ring[command + 1].count == 0);
    assert(strstr(ax210_probe_report(), "data_port=closed") != NULL);
    post_packet(dma, 5, 0x18, 0, command + 1, 0);
    advance(1);
    assert(dma->command_ring[command + 1].count == 0);
    post_packet(dma, 5, 0x18, 0, command, 0);
    advance(1);
    assert(memcmp(dma->command_payloads[command].payload, wiped, sizeof(wiped)) == 0);
    check_command(dma, command + 1, 5, 0x18, group, sizeof(group));
    assert(strstr(ax210_probe_report(), "data_port=closed") != NULL);
    if (strcmp(scenario, "wpa2-keys-owner-exit") == 0) {
        ax210_station_departed(&station_owner);
        ++station_wakes;
        advance(1);
        return;
    }
    bool rejected = strcmp(scenario, "wpa2-keys-reject") == 0;
    post_packet(dma, rejected ? 0x45 : 5, 0x18, 0, command + 1, 0);
    advance(1);
    assert(memcmp(dma->command_payloads[command + 1].payload, wiped, sizeof(wiped)) == 0);
    if (!rejected) {
        assert(strstr(ax210_probe_report(), "phase: station-authorized\n") != NULL);
        assert(strstr(ax210_probe_report(), "pairwise_ack=1 group_ack=1 port_opened=1 data_port=open") != NULL);
        if (wpa2_live) {
            run_live_dhcp(dma, sta, bssid, index + 2, command + 2, strcmp(scenario, "wifi-dhcp-fault") == 0);
            ++station_wakes; // First DHCP Discover entered the TX mailbox.
        } else if (wpa2_traffic)
            run_protected_probe(dma, scenario, sta, bssid, index + 2);
        else if (wpa2_rx)
            run_circular_rx(dma, scenario, sta, bssid);
        else
            advance(3000000);
        assert(strstr(ax210_probe_report(), "data_port=closed") != NULL);
    }
}

// Keep the target absent on the first pass. Traffic across the two passes
// consumes more than a bootstrap window before the target finally appears.
static void busy_scan_pass(ax210_boot_dma_t *dma, const uint8_t *beacon, size_t bytes)
{
    for (unsigned i = 0; i < AX210_RX_COUNT / 2; ++i) {
        uint8_t *p = post_packet(dma, 0, 0xc1, 0x80, 0, bytes);
        memcpy(p, beacon, bytes);
        p[64 + 21] = 1 + (i % 16);
        p[64 + 36 + 2] = 'X'; // Different SSID.
        ++station_wakes;
        advance(3000);
        assert(!ax210_shutdown_waiting());
    }
}

static void run_passive_scan(ax210_boot_dma_t *dma, const char *scenario)
{
    const ax210_command_tfd_t *tfd = &dma->command_ring[6];
    const uint8_t *cmd = (const uint8_t *)dma + sizeof(*dma);
    assert(tfd->count == 2 && tfd->length == 20 && tfd->length2 == 1928);
    assert(tfd->address + kHHDMOffset == (uintptr_t)cmd && tfd->address2 == tfd->address + 20);
    assert(cmd[0] == 0x0d && cmd[1] == 1 && cmd[2] == 6 && cmd[3] == 0);
    assert(cmd[4] == 0x94 && cmd[5] == 7);
    const uint8_t *scan = cmd + 8;
    assert(scan[8] == 2 && scan[9] == 8 && scan[45] == (dual_band ? 2 : 1));
    assert(scan[40] == 220 && scan[41] == 220);
    assert(scan[52] == 1 && scan[53] == 1 && scan[54] == 1 && scan[586] == 1);
    if (dual_band)
        assert(scan[60] == high_channel && scan[61] == 0 && scan[62] == 1);
    for (size_t i = 596; i < AX210_SCAN_REQUEST_BYTES; ++i)
        assert(scan[i] == 0);
    assert(registers[0x460 / 4] == 7 && registers[0x1c80 / 4] == (wpa2_live ? 0 : AX210_RX_COUNT - 8));

    post_packet(dma, 1, 0x0d, 0, 6, 0);
    advance(1);
    if (strcmp(scenario, "scan-passive-timeout") == 0) {
        advance(5000000);
        return;
    }
    if (strcmp(scenario, "scan-passive-rfkill") == 0) {
        registers[0x24 / 4] &= ~TEST_RADIO_ENABLED;
        advance(1);
        return;
    }

    uint8_t beacon[384];
    size_t bytes = make_beacon(beacon, false);
    if (station_channel == 44)
        bytes = add_wide_ap(beacon, bytes);
    if (zero_basic)
        beacon[bytes - 8] = beacon[bytes - 7] = 0;
    bool busy = strcmp(scenario, "wifi-dhcp-busy-scan") == 0;
    bool retry = busy || strcmp(scenario, "assoc-bind-retry") == 0;
    if (busy) {
        busy_scan_pass(dma, beacon, bytes);
        station_wakes += 2; // Retry adds three notifications and sends one fewer target beacon.
    }
    bool missing = strcmp(scenario, "assoc-bind-missing") == 0;
    for (unsigned i = 0; !retry && i < 2; ++i) {
        uint8_t *payload = post_packet(dma, 0, 0xc1, 0x80, 0, bytes);
        memcpy(payload, beacon, bytes);
        if (i == 1 && (retry_rank || retry_missing || retry_incompatible)) {
            // EE fails setup. On the next scan DD can outrank it, replace
            // it entirely, or be the sole compatible 5 GHz candidate.
            if (radio_session == 1 || retry_rank) {
                payload[64 + 21] = 0xdd;
                payload[40] = payload[41] = radio_session == 1 ? 55 : 39;
            } else if (retry_incompatible) {
                payload[64 + 21] = 0xee;
                payload[40] = payload[41] = 35;
                payload[64 + 34] &= ~0x10u; // No privacy capability.
            }
        }
    }
    if (dual_band && !high_absent) {
        // Two radios advertise the same network. The 2.4 GHz signal is stronger.
        uint8_t *other = post_packet(dma, 0, 0xc1, 0x80, 0, bytes);
        memcpy(other, beacon, bytes);
        other[42] = station_channel == 1 ? high_channel : 1;
        other[40] = other[41] = other[42] == 1 ? 20 : 60;
        other[64 + 21] = station_channel == 1 ? 0xee : 0xec;
        if (other[42] == high_channel) {
            other[64 + 36 + 8] = 0x98;
            other[64 + 36 + 9] = 0xb0;
        }
        ++station_wakes;
    }
    // A neighboring BSSID on the same channel advertises a zero-length SSID.
    const size_t ssid_data = 64 + 36 + 2;
    const size_t ssid_bytes = beacon[ssid_data - 1];
    uint8_t *hidden = post_packet(dma, 0, 0xc1, 0x80, 0, bytes - ssid_bytes);
    memcpy(hidden, beacon, ssid_data);
    hidden[0] -= ssid_bytes;
    hidden[64 + 21] = 0xeb;
    hidden[ssid_data - 1] = 0;
    memcpy(hidden + ssid_data, beacon + ssid_data + ssid_bytes, bytes - ssid_data - ssid_bytes);
    post_packet(dma, 0, 0xc1, 0x80, 0, 8); // Shorter than the RX descriptor.
    uint8_t *stale = post_packet(dma, 0, 0x0f, 0x80, 0, 16);
    stale[0] = 1;
    stale[6] = 1;
    advance(10000);
    assert(!ax210_shutdown_waiting());
    uint8_t index = 7;
    if (late_country) {
        // The firmware discovers its country after the first complete survey.
        uint8_t *first = post_packet(dma, 0, 0x0f, 0x80, 0, 16);
        first[6] = 1;
        advance(1);
        assert(cmd[2] == index && scan[0] == 1);
        post_packet(dma, 1, 0x0d, 0, index++, 0);
        advance(1);
        station_wakes += 2;
    }
    if (country_refresh) {
        uint8_t *notice = post_packet(dma, 0, 0xc9, 0xc0, 7, 4);
        put32(notice, 0x00055553);
        ++station_wakes;
        advance(1);
    }
    uint8_t *done = post_packet(dma, 0, 0x0f, 0x80, 0, 16);
    done[0] = late_country ? 1 : 0;
    done[6] = 1;
    advance(10000);
    if (country_refresh) {
        const uint32_t refresh[7] = { 0x00055553 };
        check_command(dma, index, 1, 0xc8, refresh, sizeof(refresh));
        uint8_t *profile = post_packet(dma, 1, 0xc8, 0, index++, 20 + 43 * 4);
        put32(profile + 4, 0x5553);
        put32(profile + 16, 43);
        put32(profile + 20, 0x109);
        put32(profile + 20 + high_profile_index * 4, no_20mhz ? 0x21 : passive_client ? 0x121 : 0x109);
        if (wide_join || phy_test) {
            put32(profile + 4, 0x01105553); // Country and v2 40/80 permission.
            for (unsigned i = 14; i <= 17; ++i)
                put32(profile + 20 + i * 4, 0x721);
        }
        ++station_wakes;
        advance(1);
    }
    for (uint8_t uid = 1; uid <= (missing || high_absent ? 2 : retry ? 1 : 0); ++uid) {
        assert(!ax210_shutdown_waiting() && registers[0x460 / 4] == (uint32_t)index + 1);
        assert(cmd[2] == index && scan[0] == uid && scan[1] == 0);
        uint8_t *old = post_packet(dma, 0, 0x0f, 0x80, 0, 16);
        old[6] = 1;
        if (high_absent)
            station_wakes += 3;
        post_packet(dma, 1, 0x0d, 0, index++, 0);
        advance(10000);
        assert(!ax210_shutdown_waiting() && registers[0x460 / 4] == index);
        if (busy)
            busy_scan_pass(dma, beacon, bytes);
        if (retry) {
            uint8_t *payload = post_packet(dma, 0, 0xc1, 0x80, 0, bytes);
            memcpy(payload, beacon, bytes);
        }
        done = post_packet(dma, 0, 0x0f, 0x80, 0, 16);
        done[0] = uid;
        done[6] = 1;
        advance(10000);
    }
    if (!assoc_prepare || missing ||
        strcmp(scenario, "assoc-auth-channel-denied") == 0)
        return;

    const uint32_t phy[] = { 0, 1, station_channel, station_channel == 1, 0, 0, 0, 0 };
    check_command(dma, index, 1, 8, phy, sizeof(phy));
    bool mcc_notice = strncmp(scenario, "assoc-auth-notice", 17) == 0;
    if (mcc_notice) {
        bool conflict = strcmp(scenario, "assoc-auth-notice-conflict") == 0;
        uint8_t *notice = post_packet(dma, 0, 0xc9, 0xc0, 7, 4);
        put32(notice, conflict ? 0x00054341 : 0x00055553);
        advance(10000);
        if (conflict)
            return;
        assert(registers[0x460 / 4] == (uint32_t)index + 1 && !ax210_shutdown_waiting());
    }
    // PHY_CONTEXT is a legacy opcode sent with a wide host command header.
    post_packet(dma, 0, 8, 0, index++, 0);
    advance(10000);

    check_rlc_command(dma, index, 0x1406);
    if (strcmp(scenario, "assoc-prepare-timeout") == 0) {
        advance(1000000);
        return;
    }
    post_packet(dma, 5, 8, 0, index++, 0);
    advance(10000);
    if (!assoc_bind)
        return;

    const ax210_command_tfd_t *mac_tfd = &dma->command_ring[index];
    const ax210_command_packet_t *mac = &dma->command_payloads[index];
    assert(mac_tfd->count == 2 && mac_tfd->length == 20 && mac_tfd->length2 == 136);
    assert(mac_tfd->address + kHHDMOffset == (uintptr_t)mac && mac_tfd->address2 == mac_tfd->address + 20);
    assert(mac->group == 1 && mac->opcode == 0x28 && mac->version == 0 && mac->index == index && mac->length == 148);
    uint8_t expected_mac[148] = {0};
    put32(expected_mac + 4, 1);
    put32(expected_mac + 8, 5);
    memcpy(expected_mac + 16, "\x02\x11\x22\x33\x44\x55", 6);
    memcpy(expected_mac + 24, "\x02\x00\x00\x00\x00\xee", 6);
    expected_mac[29] = ap_suffix;
    put32(expected_mac + 32, station_channel == 1 ? 3 : 0);
    put32(expected_mac + 36, station_channel == 1 ? 1 : 0x15);
    put32(expected_mac + 44, station_channel == 1 ? 32 : 0);
    put32(expected_mac + 48, 16);
    put32(expected_mac + 52, wpa2_live ? 0x46 : 0x44);
    put32(expected_mac + 116, 100);
    put32(expected_mac + 124, 200);
    put32(expected_mac + 132, 10);
    assert(memcmp(mac->payload, expected_mac, sizeof(expected_mac)) == 0);
    post_packet(dma, 0, 0x28, 0, index++, 0);
    advance(10000);

    const uint32_t binding[] = { 0, 1, 0, UINT32_MAX, UINT32_MAX, 0, 0 };
    check_command(dma, index, 1, 0x2b, binding, sizeof(binding));
    uint8_t *status = post_packet(dma, 0, 0x2b, 0, index, 4);
    put32(status, strcmp(scenario, "assoc-bind-rejected") == 0 ? 1 : 0);
    advance(10000);
    if (!assoc_queue)
        return;

    uint8_t peer[48] = { [2] = 0xff, [3] = 0xff }; // All aggregation TIDs disabled at ADD.
    memcpy(peer + 8, "\x02\x00\x00\x00\x00\xee", 6);
    peer[13] = ap_suffix;
    put32(peer + 24, 0x3c000000u);
    check_command(dma, ++index, 1, 0x18, peer, sizeof(peer));
    bool reject_peer = strcmp(scenario, "assoc-queue-peer-rejected") == 0;
    status = post_packet(dma, 1, 0x18, 0, index, 4);
    put32(status, reject_peer ? 2 : 1);
    advance(10000);
    if (reject_peer)
        return;

    uint8_t queue[36] = {0};
    put32(queue + 4, 1);
    queue[8] = 15;
    put32(queue + 16, 5);
    const size_t ring_bytes = 256 * 256;
    const uint8_t *tx_ring = (const uint8_t *)dma + sizeof(*dma) + PAGE_SIZE;
    const uint64_t ring_addr = (uintptr_t)tx_ring - kHHDMOffset;
    const uint64_t bc_addr = ring_addr + ring_bytes;
    memcpy(queue + 20, &bc_addr, sizeof(bc_addr));
    memcpy(queue + 28, &ring_addr, sizeof(ring_addr));
    check_command(dma, ++index, 5, 0x17, queue, sizeof(queue));
    for (size_t i = 0; i < ring_bytes + 2048; ++i)
        assert(tx_ring[i] == 0);
    status = post_packet(dma, 5, 0x17, 0, index, 8);
    bool invalid_queue = strcmp(scenario, "assoc-queue-invalid") == 0;
    status[0] = invalid_queue ? 0 : 1;
    status[2] = 1; // AX210 reply on the P5.
    status[6] = invalid_queue ? 0xcd : 0;
    status[7] = invalid_queue ? 0xab : 0;
    advance(10000);
    if (!assoc_auth) {
        assert(registers[0x460 / 4] == 13);
        return;
    }

    uint8_t auth_index = index + 1;
    if (mcc_notice) {
        const uint32_t refresh[7] = { 0x00055553 };
        check_command(dma, auth_index, 1, 0xc8, refresh, sizeof(refresh));
        uint8_t *profile = post_packet(dma, 1, 0xc8, 0, auth_index++, 20 + 14 * 4);
        put32(profile + 4, 0x5553);
        put32(profile + 16, 14);
        bool denied = strcmp(scenario, "assoc-auth-notice-denied") == 0;
        put32(profile + 20, denied ? 9 : 0x109);
        advance(10000);
        if (denied) {
            assert(registers[0x460 / 4] == auth_index);
            return;
        }
    }
    const uint32_t clear_stats = 1;
    check_command(dma, auth_index, 1, 0x9c, &clear_stats, sizeof(clear_stats));
    post_packet(dma, 1, 0x9c, 0, auth_index++, 0);
    advance(10000);
    const uint32_t protect[] = { 0, 1, 0, assoc_join ? 1600 : 900, 0, 0 };
    check_command(dma, auth_index, 3, 5, protect, sizeof(protect));
    uint8_t *event = post_packet(dma, 3, 0xfb, 0xc0, 0, 16);
    put32(event + 4, 1);
    put32(event + 8, 1);
    advance(10000);
    assert(registers[0x460 / 4] == (uint32_t)auth_index + 1);
    post_packet(dma, 3, 5, 0, auth_index, 0);
    advance(10000);

    const ax210_command_tfd_t *auth_tfd = (const ax210_command_tfd_t *)tx_ring;
    const uint8_t *auth = tx_ring + ring_bytes + 2048;
    const uint64_t auth_phys = bc_addr + 2048;
    const uint8_t station[] = { 0x02, 0x11, 0x22, 0x33, 0x44, 0x55 };
    const uint8_t bssid[] = { 0x02, 0, 0, 0, 0, ap_suffix };
    assert(auth_tfd->count == 3 && auth_tfd->length == 20 && auth_tfd->address == auth_phys);
    assert(auth_tfd->length2 == 36 && auth_tfd->address2 == auth_phys + 20);
    assert(auth_tfd->length3 == 6 && auth_tfd->address3 == auth_phys + 56);
    assert(tx_ring[ring_bytes] == 30 && tx_ring[ring_bytes + 1] == 0);
    assert(auth[0] == 0x1c && auth[1] == 0 && auth[2] == 0 && auth[3] == 1);
    assert(auth[4] == 30 && auth[6] == 3 && auth[20] == 0 && auth[21] == (station_channel == 1 ? 0x40 : 0x41) && auth[32] == 0xb0);
    assert(memcmp(auth + 36, bssid, 6) == 0 && memcmp(auth + 42, station, 6) == 0);
    assert(memcmp(auth + 48, bssid, 6) == 0 && auth[58] == 1);
    assert(registers[0x460 / 4] == 0x10001u && !ax210_shutdown_waiting());

    if (wpa2_live) {
        uint8_t *during_auth = post_packet(dma, 0, 0xc1, 0xc0, 0, bytes);
        memcpy(during_auth, beacon, bytes);
        uint8_t *departure = post_packet(dma, 0, 0xc1, 0xc0, 0, 64 + 26);
        departure[0] = 26;
        departure[12] = 3;
        departure[42] = station_channel;
        uint8_t *deauth = departure + 64;
        deauth[0] = 0xc0;
        memcpy(deauth + 4, station, 6);
        memcpy(deauth + 10, bssid, 6);
        memcpy(deauth + 16, bssid, 6);
        deauth[24] = 7;
        station_wakes += 2;
        advance(1);
    }
    uint8_t *reply = post_packet(dma, 0, 0xc1, 0xc0, 0, 64 + 32);
    reply[0] = 32;
    reply[3] = 0x20; // This frame has two alignment bytes before the body.
    reply[12] = 3;
    reply[42] = station_channel;
    uint8_t *frame = reply + 64;
    frame[0] = 0xb0;
    memcpy(frame + 4, station, 6);
    memcpy(frame + 10, bssid, 6);
    memcpy(frame + 16, bssid, 6);
    frame[28] = 2;
    bool wrong_peer = strcmp(scenario, "assoc-auth-wrong-peer") == 0;
    bool auth_retry = strcmp(scenario, "assoc-join-retry") == 0;
    bool auth_exhausted = strcmp(scenario, "assoc-join-no-reply") == 0;
    bool delayed_retry = (high_delayed || strcmp(scenario, "wifi-dhcp-auth-retry") == 0);
    bool delayed_exhausted = ((high_fallback && radio_session == 1) || strcmp(scenario, "wifi-dhcp-auth-no-reply") == 0);
    if (wrong_peer || auth_retry || auth_exhausted || delayed_retry || delayed_exhausted)
        frame[15] ^= 1u;
    advance(10000);
    assert(!ax210_shutdown_waiting());

    uint8_t *tx = post_packet(dma, 0, 0x1c, 0, 0, 48);
    tx[0] = 1;
    tx[36] = 1;
    tx[40] = 1;
    tx[44] = 1;
    advance(10000);
    if (wrong_peer) {
        advance(700000);
        return;
    }
    if (!assoc_join)
        return;

    unsigned auth_slots = 1;
    if (auth_retry || auth_exhausted) {
        unsigned attempts = auth_exhausted ? 3 : 2;
        for (unsigned slot = 1; slot < attempts; ++slot) {
            advance(300000);
            assert(registers[0x460 / 4] == (0x10000u | (slot + 1)) && !ax210_shutdown_waiting());
            const uint8_t *retry_cmd = auth + slot * ((56 + AX210_ASSOC_BODY_MAX + 3) & ~3u);
            assert(retry_cmd[2] == slot && retry_cmd[32] == 0xb0 && retry_cmd[54] == slot * 16);
            assert(auth_tfd[slot].length3 == 6 && retry_cmd[58] == 1);
            if (auth_retry) {
                uint8_t *late = post_packet(dma, 0, 0x1c, 0, 0, 48);
                memcpy(late, tx, 48);
                uint8_t *matched = post_packet(dma, 0, 0xc1, 0xc0, 0, 64 + 32);
                memcpy(matched, reply, 64 + 32);
                matched[64 + 15] = bssid[5];
                advance(10000);
                assert(registers[0x460 / 4] == (0x10000u | (slot + 1)) && !ax210_shutdown_waiting());
            }
            uint8_t *new_tx = post_packet(dma, 0, 0x1c, 0, 0, 48);
            memcpy(new_tx, tx, 48);
            new_tx[44] = slot + 1;
            advance(10000);
        }
        if (auth_exhausted) {
            advance(300000);
            return;
        }
        auth_slots = attempts;
    }
    if (delayed_retry || delayed_exhausted) {
        uint8_t auth_reply[64 + 32];
        memcpy(auth_reply, reply, sizeof(auth_reply));
        auth_reply[64 + 15] = bssid[5];
        for (unsigned round = 1; round <= (delayed_retry ? 1u : 3u); ++round) {
            for (unsigned attempt = 2; attempt <= 3; ++attempt) {
                advance(300000);
                ++auth_slots;
                assert(registers[0x460 / 4] == (0x10000u | auth_slots));
                uint8_t *completion = post_packet(dma, 0, 0x1c, 0, 0, 48);
                completion[0] = completion[36] = completion[40] = 1;
                completion[44] = auth_slots;
                ++station_wakes;
                advance(1);
            }
            advance(300000);
            if (round == 3)
                return;
            uint64_t retry_at = now_us + 16000000;
            assert(strstr(ax210_probe_report(), "phase: station-auth-retry-wait\n"));
            assert(!ax210_shutdown_waiting());
            advance(800000);
            // The old session expires during the pause. A late reply and a
            // full RX ring of unrelated notifications must leave the join waiting.
            uint8_t *ended = post_packet(dma, 3, 0xfb, 0xc0, 0, 16);
            ended[4] = 1;
            memcpy(post_packet(dma, 0, 0xc1, 0xc0, 0, sizeof(auth_reply)), auth_reply, sizeof(auth_reply));
            station_wakes += 2;
            advance(1);
            for (unsigned i = 0; i < AX210_RX_COUNT; ++i) {
                post_packet(dma, 0, 0xf7, 0x80, 0, 0);
                ++station_wakes;
                advance(1);
            }
            advance(retry_at - now_us - 1);
            assert(registers[0x460 / 4] == (0x10000u | auth_slots));
            advance(1);
            assert(strstr(ax210_probe_report(), "phase: station-auth-retrying\n"));
            check_command(dma, ++auth_index, 3, 5, protect, sizeof(protect));
            post_packet(dma, 3, 5, 0, auth_index, 0);
            ++station_wakes;
            advance(1);
            event = post_packet(dma, 3, 0xfb, 0xc0, 0, 16);
            event[4] = event[8] = 1;
            ++station_wakes;
            advance(1);
            ++auth_slots;
            assert(registers[0x460 / 4] == (0x10000u | auth_slots));
            uint8_t *completion = post_packet(dma, 0, 0x1c, 0, 0, 48);
            completion[0] = completion[36] = completion[40] = 1;
            completion[44] = auth_slots;
            ++station_wakes;
            advance(1);
        }
        // The successful reply in round two follows its matching TX completion.
        memcpy(post_packet(dma, 0, 0xc1, 0xc0, 0, sizeof(auth_reply)), auth_reply, sizeof(auth_reply));
        ++station_wakes;
        advance(1);
    }

    const ax210_command_tfd_t *assoc_tfd = auth_tfd + auth_slots;
    const uint8_t *assoc = auth + auth_slots * ((56 + AX210_ASSOC_BODY_MAX + 3) & ~3u);
    uint8_t expected_body[AX210_ASSOC_BODY_MAX] = {
        0x31, 0x04, 10, 0, 0, 4, 'L', 'a', 'b', '\n', 1, 5, 2, 4, 12, 24, 108,
        48, 20, 1, 0, 0, 0x0f, 0xac, 4, 1, 0, 0, 0x0f, 0xac, 4, 1, 0, 0, 0x0f, 0xac, 2, 0, 0,
    };
    size_t body_bytes = 39;
    if (station_channel > 14) {
        expected_body[0] = 0x11;
        expected_body[1] = 0;
        expected_body[11] = 4;
        memcpy(expected_body + 12, (uint8_t[]){12, 24, 48, 108}, 4);
        memmove(expected_body + 16, expected_body + 17, body_bytes - 17);
        --body_bytes;
    }
    if (wpa2_live && station_channel == 44 && !((retry_qos || phy_test) && radio_session == 2)) {
        uint8_t ht[28] = {45, 26, 0, 0, 0, 0xff, [17] = 1};
        bool allow_wide = !phy_test || radio_session == 1 || radio_session >= 7;
        ht[2] = wide_join && allow_wide ? 2 : 0;
        if (two_stream) {
            ht[2] = 14;
            ht[4] = large_ampdu ? 3 : 0;
            ht[6] = 0xff;
            ht[17] = 3;
        }
        if (!phy_test || radio_session != 3) {
            memcpy(expected_body + body_bytes, ht, sizeof(ht));
            body_bytes += sizeof(ht);
        }
        if (wide_join && allow_wide && !(phy_test && radio_session == 7)) {
            const uint8_t vht[] = {191, 12, 0, 0, large_ampdu ? 128 : 0, large_ampdu ? 1 : 0, two_stream ? 0xf0 : 0xfc, 0xff, 0, 0, 0xfc, 0xff, 0, 0};
            memcpy(expected_body + body_bytes, vht, sizeof(vht));
            body_bytes += sizeof(vht);
        }
        const uint8_t wmm[] = {221, 7, 0, 0x50, 0xf2, 2, 0, 1, 0};
        memcpy(expected_body + body_bytes, wmm, sizeof(wmm));
        body_bytes += sizeof(wmm);
    }
    assert(assoc_tfd->count == 3 && assoc_tfd->length == 20 && assoc_tfd->length2 == 36);
    assert(assoc_tfd->address + kHHDMOffset == (uintptr_t)assoc);
    assert(assoc_tfd->length3 == body_bytes && assoc_tfd->address3 == assoc_tfd->address + 56);
    assert(tx_ring[ring_bytes + 2 * auth_slots] == 24 + body_bytes);
    assert(assoc[0] == 0x1c && assoc[2] == auth_slots && assoc[3] == 1 && assoc[32] == 0 && assoc[54] == 16 * auth_slots);
    assert(memcmp(assoc + 36, bssid, 6) == 0 && memcmp(assoc + 42, station, 6) == 0);
    assert(memcmp(assoc + 48, bssid, 6) == 0 && memcmp(assoc + 56, expected_body, body_bytes) == 0);
    assert(registers[0x460 / 4] == (0x10000u | (auth_slots + 1)) && !ax210_shutdown_waiting());

    tx = post_packet(dma, 0, 0x1c, 0, 0, 48);
    tx[0] = 1;
    tx[36] = 1;
    tx[40] = 1;
    tx[44] = auth_slots + 1;
    advance(10000);
    assert(!ax210_shutdown_waiting());
    size_t reply_ies = 0;
    if (wide_join || retry_qos || phy_test)
        reply_ies = ht40_join ? 26 + 28 + 24 : sizeof(wide_ies); // WMM and both HT IEs precede the VHT pair.
    unsigned response_bytes = 30 + reply_ies;
    reply = post_packet(dma, 0, 0xc1, 0xc0, 0, 64 + response_bytes);
    reply[0] = response_bytes;
    memcpy(reply + 64 + 30, wide_ies, reply_ies);
    if (zero_basic) {
        assert(reply_ies == sizeof(wide_ies));
        reply[64 + response_bytes - 2] = reply[64 + response_bytes - 1] = 0;
    }
    reply[12] = 3;
    reply[42] = station_channel;
    frame = reply + 64;
    frame[0] = 0x10;
    memcpy(frame + 4, station, 6);
    memcpy(frame + 10, bssid, 6);
    memcpy(frame + 16, bssid, 6);
    bool rejected = strcmp(scenario, "assoc-join-rejected") == 0;
    frame[26] = rejected ? 17 : 0;
    frame[28] = 42;
    frame[29] = 0xc0;
    advance(10000);
    if (rejected)
        return;
    bool eapol_missing = strcmp(scenario, "wpa2-probe-missing") == 0;
    if (wpa2_probe && !eapol_missing) {
        post_eapol_key(dma, station, bssid, false);
        advance(10000);
    }

    uint8_t update_index = auth_index + 1;
    bool ht20_control = phy_test && radio_session >= 4 && radio_session <= 6;
    if (wide_join && !(phy_test && radio_session == 3) && !ht20_control) {
        const uint32_t wide_phy[] = {0, 2, 44, ht40_join ? 0x100 : 0x40200, 0, 0, 0, 0};
        check_command(dma, update_index, 1, 8, wide_phy, sizeof(wide_phy));
        post_packet(dma, 0, 8, 0, update_index++, 0);
        ++station_wakes;
        advance(1);
        check_rlc_command(dma, update_index, two_stream ? 0x2806 : 0x1406);
        post_packet(dma, 5, 8, 0, update_index++, 0);
        ++station_wakes;
        advance(1);
        put32(peer + 20, (ht40_join ? 1u : 2u) << 26);
    } else if (ht20_control) {
        if (radio_session == 6) {
            const uint32_t same_phy[] = {0, 2, 44, 0, 0, 0, 0, 0};
            check_command(dma, update_index, 1, 8, same_phy, sizeof(same_phy));
            post_packet(dma, 0, 8, 0, update_index++, 0);
            ++station_wakes;
            advance(1);
        }
        check_rlc_command(dma, update_index, radio_session == 5 ? 0x2806 : 0x1406);
        post_packet(dma, 5, 8, 0, update_index++, 0);
        ++station_wakes;
        advance(1);
    }
    memset(peer + 8, 0, 6);
    peer[0] = 1;
    check_command(dma, update_index, 1, 0x18, peer, sizeof(peer));
    if (setup_fault && radio_session == 1) {
        post_msix(1, 1u << 25);
        ++station_wakes;
        advance(1);
        registers[0x41c / 4] = 0x51;
        advance(2);
        assert(registers[0x40c / 4] == 0x804000 + 24);
        return;
    }
    status = post_packet(dma, 1, 0x18, 0, update_index++, 4);
    put32(status, 1);
    advance(10000);

    uint8_t *fresh = post_packet(dma, 0, 0xc1, 0xc0, 0, bytes);
    memcpy(fresh, beacon, bytes);
    put32(fresh + 44, 12345);
    put32(fresh + 64 + 24, 54321);
    fresh[bytes - 4] = 1; // DTIM is one beacon interval away.
    advance(10000);
    mac = &dma->command_payloads[update_index];
    assert(mac->opcode == 0x28 && mac->group == 1 && mac->length == sizeof(expected_mac));
    put32(expected_mac + 4, 2);
    put32(expected_mac + 52, 0x44);
    if (wide_join) {
        put32(expected_mac + 56, phy_test && radio_session == 3 ? 1 : 3);
        const uint8_t edca[32] = {
            15, 0, 255, 3, 3, 2, 0, 0, 15, 0, 255, 3, 3, 4, 0, 0,
            7, 0, 15, 0, 2, 8, 0xc0, 0x0b, 3, 0, 7, 0, 2, 16, 0xe0, 5,
        };
        memcpy(expected_mac + 60, edca, sizeof(edca));
    }
    put32(expected_mac + 100, 1);
    put32(expected_mac + 104, 12345 + 102400);
    put32(expected_mac + 108, 54321 + 102400);
    put32(expected_mac + 136, 42);
    put32(expected_mac + 140, 12345);
    assert(memcmp(mac->payload, expected_mac, sizeof(expected_mac)) == 0);
    post_packet(dma, 1, 0x28, 0, update_index, 0);
    advance(10000);
    if (wpa2_live) {
        if (wide_join) {
            uint64_t data_ring = bc_addr + 17 * PAGE_SIZE;
            uint64_t data_bc = data_ring + ring_bytes;
            queue[8] = 0;
            memcpy(queue + 20, &data_bc, 8);
            memcpy(queue + 28, &data_ring, 8);
            check_command(dma, ++update_index, 5, 0x17, queue, sizeof(queue));
            uint8_t *assigned = post_packet(dma, 5, 0x17, 0, update_index, 8);
            assigned[0] = retry_qos && radio_session == 1 ? 1 : 2;
            put32(assigned + 4, 65532);
            ++station_wakes;
            advance(1);
            if (retry_qos && radio_session == 1)
                return;
        }
        // Check the v4 table as firmware sees it, including the zero aggregation fields.
        uint8_t tlc[28] = { [6] = 1, [10] = station_channel > 14 ? 0x50 : 0x53,
                            [11] = station_channel > 14 ? 0x09 : 0x08 };
        if (wide_join) {
            tlc[4] = tlc[5] = ht40_join ? 1 : 2;
            tlc[12] = 0xff;
            if ((phy_test && radio_session == 3) || ht20_control) {
                tlc[4] = 0;
                tlc[5] = ht20_control;
                tlc[12] = ht20_control ? 0xff : 0;
            }
        }
        check_command(dma, ++update_index, 5, 0x0f, tlc, sizeof(tlc));
        post_packet(dma, 5, 0x0f, 0, update_index - 1, 0); // Stale command slot.
        ++station_wakes;
        advance(1);
        check_command(dma, update_index, 5, 0x0f, tlc, sizeof(tlc));
        post_packet(dma, lifecycle && radio_session == 2 ? 0x45 : 5, 0x0f, 0, update_index, 0);
        ++station_wakes;
        advance(1);
        const uint32_t enable = 1;
        check_command(dma, ++update_index, 1, 0x77, &enable, sizeof(enable));
        post_packet(dma, 0, 0x77, 0, update_index, 0);
        ++station_wakes;
        advance(1);
        uint8_t power[40] = { [4] = 1, [6] = 25 };
        check_command(dma, ++update_index, 1, 0xa9, power, sizeof(power));
        post_packet(dma, 0, 0xa9, 0, update_index, 0);
        ++station_wakes;
        advance(1);
    }
    if (wpa2_handshake) {
        run_wpa2_station(dma, auth_slots + 1, update_index + 1, scenario, station, bssid);
    } else if (wpa2_probe) {
        assert(!ax210_shutdown_waiting() && (config[4 / 4] & TEST_MASTER) != 0);
        uint8_t *eapol = post_eapol_key(dma, station, bssid, true);
        if (eapol_missing)
            eapol[4 + 94] = 1; // Declared key data exceeds the actual frame.
        uint8_t other_bssid[6];
        memcpy(other_bssid, bssid, sizeof(other_bssid));
        other_bssid[5] ^= 1u;
        post_eapol_key(dma, station, other_bssid, false);
        advance(10000);
        assert(!ax210_shutdown_waiting() && registers[0x460 / 4] == (uint32_t)update_index + 1);
        advance(6000000);
    }
}

static void run_init_commands(ax210_boot_dma_t *dma, const char *scenario)
{
    bool p5_pnvm = strcmp(scenario, "p5-pnvm") == 0;
    bool bad_pnvm = strcmp(scenario, "bad-pnvm") == 0;
    uint8_t *pnvm = post_packet(dma, 0x0c, 0xfe, 0xc0, 2, bad_pnvm ? 3 : 4);
    put32(pnvm, p5_pnvm ? 0x00020001 : 0);
    advance(10000);
    if (bad_pnvm) {
        assert(registers[0x460 / 4] == 0);
        return;
    }
    const uint32_t nvm_flag = 2, zero = 0;
    check_command(dma, 0, 2, 3, &nvm_flag, sizeof(nvm_flag));

    bool reject = strcmp(scenario, "command-reject") == 0;
    if (strcmp(scenario, "stale-reply") == 0) {
        post_packet(dma, 2, 3, 0, 1, 0);
        advance(10000);
        assert(registers[0x460 / 4] == 1);
    }
    post_packet(dma, reject ? 0x42 : 2, 3, 0, 0, 0);
    advance(10000);
    if (reject) {
        assert(registers[0x460 / 4] == 1);
        return;
    }
    check_command(dma, 1, 0x0c, 0, &zero, sizeof(zero));

    bool early = strcmp(scenario, "early-init") == 0;
    if (early) {
        post_packet(dma, 0, 4, 0x80, 0, 0);
        advance(10000);
        assert(registers[0x460 / 4] == 2);
    }
    post_packet(dma, 0x0c, 0, 0, 1, 0);
    advance(10000);
    if (!early) {
        assert(registers[0x460 / 4] == 2);
        post_packet(dma, 0, 4, 0x80, 0, 0);
        advance(10000);
    }
    check_command(dma, 2, 0x0c, 2, &zero, sizeof(zero));

    // Strap is empty in this fixture. The address comes from OTP.
    registers[0x380 / 4] = 0x02112233;
    registers[0x384 / 4] = 0x4455;
    uint8_t *nvm = post_packet(dma, 0x0c, 2, 0, 2, 468);
    put32(nvm + 4, 0x102);
    nvm[7] = 1;
    put32(nvm + 8, 0x1f);
    put32(nvm + 12, 3);
    put32(nvm + 16, 3);
    put32(nvm + 20, 1);
    put32(nvm + 24, 110);
    put32(nvm + 28, assoc_auth ? 0x109 : 9); // Valid and active, plus 20 MHz for TX.
    if (dual_band)
        put32(nvm + 28 + high_profile_index * 4, passive_client ? 0x21 : (indoor_denied || high_delayed) ? 0x129 : 0x109);
    if (wide_join || phy_test)
        for (unsigned i = 14; i <= 17; ++i)
            put32(nvm + 28 + 4 * i, 0x621);
    advance(10000);

    const uint32_t coex[] = { 1, 1u << 4 };
    check_command(dma, 3, 1, 0x9b, coex, sizeof(coex));
    assert(!ax210_shutdown_waiting() && free_count == 0);
    if (strcmp(scenario, "coex-timeout") == 0) {
        advance(1000000);
        return;
    }
    if (strcmp(scenario, "coex-reject") == 0) {
        post_packet(dma, 0x41, 0x9b, 0, 3, 0);
    } else {
        // Firmware can reply with a legacy or a long-group header.
        post_packet(dma, p5_pnvm ? 0 : 1, 0x9b, 0, 3, 0);
    }
    advance(10000);

    if (!scan_prepare)
        return;

    const uint32_t mcc_request[7] = { 0x00105a5a };
    check_command(dma, 4, 1, 0xc8, mcc_request, sizeof(mcc_request));
    bool bad_mcc = strcmp(scenario, "scan-bad-mcc") == 0;
    bool no_channels = strcmp(scenario, "scan-no-channel") == 0;
    unsigned channels = dual_band ? 43 : 14;
    uint8_t *mcc = post_packet(dma, 1, 0xc8, 0, 4, 20 + channels * 4);
    if (dual_band)
        put32(mcc + 20 + high_profile_index * 4, country_refresh ? 0x101 : 0x109);
    bool wrong_country = strcmp(scenario, "assoc-auth-country-denied") == 0;
    put32(mcc + 4, wrong_country ? 0x4341 : assoc_auth ? 0x3030 : 0x5553);
    put32(mcc + 16, bad_mcc ? UINT32_MAX : channels);
    bool no_tx_width = strcmp(scenario, "assoc-auth-channel-denied") == 0;
    put32(mcc + 20 + (no_channels ? 1 : 0) * 4, assoc_auth && !no_tx_width ? 0x109 : 9);
    advance(10000);
    if (bad_mcc || no_channels || wrong_country) {
        assert(registers[0x460 / 4] == 5);
        return;
    }

    const uint32_t scan_config[] = { 0, 3, 3 };
    check_command(dma, 5, 1, 0x0c, scan_config, sizeof(scan_config));
    post_packet(dma, 1, 0x0c, 0, 5, 0);
    advance(10000);
    if (scan_passive)
        run_passive_scan(dma, scenario);
}

static void run_firmware(const char *scenario)
{
    registers[0x24 / 4] |= 1u;
    advance(1);
    assert((config[4 / 4] & TEST_MASTER) == 0 && alloc_count == 3);
    if (strcmp(scenario, "early-stop") == 0) {
        ax210_shutdown_begin();
        assert(ax210_shutdown_safe());
        advance(2);
        assert(free_count == 3 && (config[4 / 4] & TEST_MASTER) == 0);
        return;
    }
    advance(1);
    assert((config[4 / 4] & TEST_MASTER) == 0);
    advance(1);
    assert((config[4 / 4] & TEST_MASTER) != 0);
    assert(strstr(ax210_probe_report(), "phase: waiting-alive") != NULL);
    if (msix) {
        assert(strstr(ax210_probe_report(), "interrupt_mode: msix\n") != NULL);
        assert(registers[0x2804 / 4] == ~(uint32_t)0x002b0003);
        assert(registers[0x280c / 4] == ~(uint32_t)0x22000081);
    }

    uint64_t context = registers[0x118 / 4] | (uint64_t)registers[0x11c / 4] << 32;
    assert((uintptr_t)allocations[0] == context + kHHDMOffset);
    ax210_boot_dma_t *dma = allocations[0];
    assert(dma->context.scratch == context + offsetof(ax210_boot_dma_t, scratch));
    assert(dma->context.transfer_ring_size == 5 && dma->context.completion_ring_size == 9);
    assert(dma->scratch.mac == 0x420 && dma->scratch.size_dwords == 415);
    assert(dma->scratch.umac[0] && dma->scratch.lmac[0] && dma->scratch.paging[0]);
    assert(dma->scratch.umac[16] == 0 && dma->scratch.lmac[15] == 0 && dma->scratch.paging[23] == 0);
    assert(dma->rx_free[0].address + kHHDMOffset == (uintptr_t)allocations[1]);
    assert(dma->rx_free[AX210_RX_COUNT - 1].token == AX210_RX_COUNT - 1);
    assert(registers[0x444 / 4] == 0x03d05c44 && registers[0x44c / 4] == 1);
    assert(registers[0x1c80 / 4] == 0);
    registers[0x08 / 4] = 1;
    registers[0x10 / 4] = 0;
    if (msix) {
        advance(10000);
        assert(registers[0x1c80 / 4] == 0); // A legacy cause cannot start MSI-X RX.
        post_msix(0, 1);
    }
    advance(10000);
    assert(registers[0x1c80 / 4] == 8);

    bool interrupt = strcmp(scenario, "shutdown") == 0;
    bool msix_fault = strcmp(scenario, "msix-fault") == 0;
    bool bad_mcc = strcmp(scenario, "scan-bad-mcc") == 0;
    bool no_channels = strcmp(scenario, "scan-no-channel") == 0;
    bool scan_timeout = strcmp(scenario, "scan-passive-timeout") == 0;
    bool scan_rfkill = strcmp(scenario, "scan-passive-rfkill") == 0;
    bool bad_token = strcmp(scenario, "bad-token") == 0;
    bool unsafe = strcmp(scenario, "unsafe-stop") == 0;
    bool auth_rounds_exhausted = ((high_fallback && radio_session == 1) || strcmp(scenario, "wifi-dhcp-auth-no-reply") == 0);
    if (msix_fault) {
        post_msix(1u << 21, 0); // FH error while the loader owns DMA.
        advance(1);
        assert(dma->completion_head == 0 && registers[0x460 / 4] == 0);
    } else if (interrupt) {
        ax210_shutdown_begin();
        advance(1);
    } else {
        uint8_t *notify = post_packet(dma, 0, 1, 0x80, 0, 144);
        put32(notify, 0xcafe);
        put32(notify + 4, 77);
        put32(notify + 8, 0xf92b5fed);
        put32(notify + 20, 0x400000);
        put32(notify + 108, 0x804000);
        put32(notify + 116, 0x510d0);
        dma->rx_used[0].token = bad_token ? AX210_RX_COUNT : 0;
        advance(10000);
        if (!bad_token) {
            assert(alloc_count == 4 && dma->scratch.pnvm_address == 0);
            advance(2);
            assert(dma->scratch.pnvm_address + kHHDMOffset == (uintptr_t)allocations[3]);
            assert(dma->scratch.pnvm_bytes == 13704);
            assert(registers[0x444 / 4] == 0x03d05c04 && registers[0x44c / 4] == (1u << 20));
            if (unsafe) {
                ax210_shutdown_begin();
                advance(1);
            } else {
                run_init_commands(dma, scenario);
            }
        }
    }
    assert(ax210_shutdown_waiting() && !ax210_shutdown_safe() && free_count == 0);
    if (msix) {
        assert((config[TEST_MSIX_CAP / 4] & TEST_MSIX_ENABLE) == 0);
        assert(registers[0x2804 / 4] == UINT32_MAX && registers[0x280c / 4] == UINT32_MAX);
        registers[0x2810 / 4] = 0;
        ax210_isr();
        assert(registers[0x2810 / 4] == 0);
        unsigned expected_wakes = scan_prepare ? (bad_mcc || no_channels ? 9 : 10) : 8;
        if (scan_passive)
            expected_wakes = scan_timeout || scan_rfkill ? 11 : 17;
        if (assoc_bind) {
            if (strcmp(scenario, "assoc-bind-missing") == 0 || strcmp(scenario, "assoc-bind-retry") == 0)
                expected_wakes += 6;
            else
                expected_wakes += 4;
        }
        else if (assoc_prepare)
            expected_wakes += strcmp(scenario, "assoc-prepare-timeout") == 0 ? 1 : 2;
        if (assoc_queue)
            expected_wakes += strcmp(scenario, "assoc-queue-peer-rejected") == 0 ? 1 : 2;
        if (assoc_auth) {
            if (strcmp(scenario, "assoc-auth-country-denied") == 0)
                expected_wakes = 9;
            else if (strcmp(scenario, "assoc-auth-channel-denied") == 0)
                expected_wakes = 17;
            else if (strcmp(scenario, "assoc-auth-notice-conflict") == 0)
                expected_wakes = 18;
            else if (strcmp(scenario, "assoc-auth-notice-denied") == 0)
                expected_wakes += 2;
            else if (strcmp(scenario, "assoc-auth-notice") == 0)
                expected_wakes += 7;
            else
                expected_wakes += 5;
        }
        if (assoc_join && !auth_rounds_exhausted) {
            if (strcmp(scenario, "assoc-join-rejected") == 0 || strcmp(scenario, "assoc-join-no-reply") == 0)
                expected_wakes += 2;
            else if (strcmp(scenario, "assoc-join-retry") == 0)
                expected_wakes += 8;
            else
                expected_wakes += 5;
        }
        if (retry_qos && radio_session == 1)
            expected_wakes += station_wakes + 1 - (setup_fault ? 3 : 0); // Peer fault precedes the DTIM and MAC update.
        else if (auth_rounds_exhausted)
            expected_wakes += station_wakes;
        else if (wpa2_keys)
            expected_wakes += station_wakes + (strcmp(scenario, "wpa2-keys-owner-exit") == 0 ? 6 : 7);
        else if (wpa2_handshake)
            expected_wakes += station_wakes + (strcmp(scenario, "wpa2-handshake") == 0 ? 4 : 1);
        else if (wpa2_probe)
            expected_wakes += strcmp(scenario, "wpa2-probe-missing") == 0 ? 2 : 3;
        assert(irq_wakes == (msix_fault ? 2u : expected_wakes));
    }
    if (unsafe) {
        advance(150000);
        assert(!ax210_shutdown_waiting() && !ax210_shutdown_safe() && free_count == 0);
        assert(strstr(ax210_probe_report(), "phase: unsafe-stop") != NULL);
        // The simulated controller cannot DMA after this process exits.
        for (unsigned i = 0; i < alloc_count; ++i)
            free(allocations[i]);
        return;
    }
    registers[0x20 / 4] |= 1u << 8; // Device acknowledged Stop Master.
    advance(1);
    assert((config[4 / 4] & TEST_MASTER) == 0 && free_count == 0);
    advance(4999);
    assert(free_count == 0 && ax210_shutdown_waiting());
    advance(1);
    assert(free_count == alloc_count && ax210_shutdown_safe());
    const char *report = ax210_probe_report();
    if (interrupt)
        assert(strstr(report, "phase: stopped") != NULL);
    else if (msix_fault) {
        assert(strstr(report, "phase: failed\nreason: device fault during firmware initialization") != NULL);
        assert(strstr(report, "msix: irqs=2 rx_irqs=0\n") != NULL);
    }
    else if (bad_token)
        assert(strstr(report, "invalid RX completion token") != NULL);
    else if (strcmp(scenario, "bad-pnvm") == 0)
        assert(strstr(report, "invalid PNVM_INIT_COMPLETE notification") != NULL);
    else if (strcmp(scenario, "command-reject") == 0 || strcmp(scenario, "coex-reject") == 0)
        assert(strstr(report, "firmware rejected the current command") != NULL);
    else if (strcmp(scenario, "coex-timeout") == 0)
        assert(strstr(report, "timed out waiting for BT_CONFIG reply") != NULL);
    else if (bad_mcc)
        assert(strstr(report, "invalid MCC_UPDATE channel profile") != NULL);
    else if (no_channels)
        assert(strstr(report, "firmware supplied no eligible scan channels") != NULL);
    else if (scan_timeout)
        assert(strstr(report, "timed out waiting for passive scan completion") != NULL);
    else if (scan_rfkill)
        assert(strstr(report, "radio switch disabled during passive scan") != NULL);
    else if (auth_rounds_exhausted) {
        assert(strstr(report, high_fallback ? "phase: reconnecting" : "phase: failed"));
        assert(strstr(report, "reason: timed out waiting for the AP authentication reply"));
        assert(strstr(report, "station_auth_rx: attempts=9 auth_mpdus=1 unmatched=1") != NULL);
        assert(strstr(report, "auth_round: 3\n") != NULL);
        assert(strstr(report, "station_assoc: sent=0") != NULL);
    } else if (wpa2_live) {
        if (retry_qos && radio_session == 1) {
            assert(strstr(report, "phase: reconnecting"));
            assert(strstr(report, setup_fault ? "device fault during Wi-Fi association setup" :
                                         "invalid or shared QoS transmit queue"));
        } else if (radio_irq || radio_backstop) {
            assert(strstr(report, "radio switch disabled on the connected station"));
        } else if (strcmp(scenario, "wifi-dhcp-fault") == 0) {
            assert(strstr(report, "AX210 firmware fault on the authorized Wi-Fi link") != NULL);
            assert(strstr(report, "fault_irq: hw=0x02000000 fh=0x00000001") != NULL);
            assert(strstr(report, "tx_pending=60") != NULL);
            assert(strstr(report, "fault_fw: lmac=0x00000051/81") != NULL);
            assert(strstr(report, "umac=0x00000051/81") != NULL);
        } else if (tx_timeout) {
            assert(strstr(report, "timed out waiting for Wi-Fi TX completion"));
        } else if (timeout_rx_ba || (auto_timeout && radio_session == 1)) {
            assert(strstr(report, "timed out waiting for receive Block Ack configuration"));
        } else if (phy_test && radio_session < 8) {
            assert(strstr(report, "phase: reconnecting") && strstr(report, "changing the diagnostic association profile"));
        } else if (phy_test) {
            assert(strstr(report, "Wi-Fi DHCP lease expired"));
        } else if (country_refresh) {
            assert(strstr(report, "AP announced a channel change"));
        } else if (lifecycle && radio_session == 1) {
            assert(strstr(report, "phase: reconnecting") && strstr(report, "link_departure_reason: 1"));
        } else if (lifecycle) {
            assert(strstr(report, "lost associated AP beacons"));
        } else {
            assert(strstr(report, "Wi-Fi DHCP lease expired") != NULL);
        }
        if (strcmp(scenario, "wifi-dhcp-busy-scan") == 0) {
            assert(strstr(report, "scan_attempts: 2\n"));
            assert(strstr(report, "wraps=1 unicast="));
        }
        if (!auto_reconnect)
            assert(strstr(report, retry_qos && radio_session == 1 ? "unicast=0 group=0" : wide_join ? "group=2" : "group=3"));
        if (high_delayed || strcmp(scenario, "wifi-dhcp-auth-retry") == 0) {
            assert(strstr(report, "auth_round: 2\n") != NULL);
            assert(strstr(report, "station_auth_rx: attempts=4 auth_mpdus=2 unmatched=1") != NULL);
            assert(strstr(report, "auth_radio: rx=4 peer_beacons=1 peer_departures=1 reason=7") != NULL);
        } else {
            assert(strstr(report, "auth_radio: rx=3 peer_beacons=1 peer_departures=1 reason=7") != NULL);
        }
    } else if (wpa2_traffic) {
        bool success = strcmp(scenario, "wpa2-traffic") == 0;
        assert(strstr(report, success ? "phase: station-traffic-verified" : "no matching protected DHCP offer") != NULL);
        assert(strstr(report, success ? "tx_ack=1 tx_status=0x01 offer=unicast" :
                                        "discover=3 tx_ack=3 tx_status=0x01 offer=none") != NULL);
    } else if (wpa2_rx) {
        if (strcmp(scenario, "wpa2-rx-duplicate") == 0) {
            assert(strstr(report, "circular RX completion named a host-owned buffer") != NULL);
        } else {
            assert(strstr(report, "phase: station-rx-observed") != NULL);
            assert(strstr(report, "wraps=2 unicast=3 group=1 replay=2") != NULL);
        }
        assert(strstr(report, "data_port=closed") != NULL);
    } else if (wpa2_keys) {
        bool success = strcmp(scenario, "wpa2-keys") == 0;
        bool owner_exit = strcmp(scenario, "wpa2-keys-owner-exit") == 0;
        assert(strstr(report, success ? "phase: station-keys-verified" : "phase: failed") != NULL);
        assert(strstr(report, success ? "pairwise_ack=1 group_ack=1 port_opened=1 data_port=closed" :
                                        "pairwise_ack=1 group_ack=0 port_opened=0 data_port=closed") != NULL);
        if (owner_exit) {
            assert(strstr(report, "station service exited during the handshake") != NULL);
        } else {
            os64_wifi_event_t event;
            assert(ax210_station_read(&station_owner, &event) == 1);
            assert(event.kind == (success ? OS64_WIFI_KEYS_VERIFIED : OS64_WIFI_ENDED));
            if (!success)
                assert(strstr(report, "firmware rejected the group CCMP key command") != NULL);
        }
    } else if (wpa2_handshake) {
        if (strcmp(scenario, "wpa2-handshake-owner-exit") == 0)
            assert(strstr(report, "station service exited during the handshake") != NULL);
        else {
            assert(strstr(report, "phase: station-wpa2-exchanged\n") != NULL);
            assert(strstr(report, "message2_tx=1 message4_tx=1") != NULL);
            os64_wifi_event_t event;
            assert(ax210_station_read(&station_owner, &event) == 1 && event.kind == OS64_WIFI_EXCHANGED);
        }
    } else if (wpa2_probe) {
        assert(strstr(report, "station_assoc: sent=1 tx_seen=1 tx_status=0x01 reply=1 status=0 aid=42 beacon=1 peer=1 mac=1") != NULL);
        if (strcmp(scenario, "wpa2-probe-missing") == 0) {
            assert(strstr(report, "timed out waiting for WPA2 message 1") != NULL);
            assert(strstr(report, "station_eapol: key_frames=0 message1=0") != NULL);
        } else {
            assert(strstr(report, "phase: station-eapol-ready\n") != NULL);
            assert(strstr(report, "station_eapol: key_frames=2 message1=2") != NULL);
        }
    } else if (assoc_join) {
        if (strcmp(scenario, "assoc-join-no-reply") == 0) {
            assert(strstr(report, "timed out waiting for the AP authentication reply") != NULL);
            assert(strstr(report, "station_auth_rx: attempts=3 auth_mpdus=1 unmatched=1") != NULL);
            assert(strstr(report, "station_assoc: sent=0") != NULL);
        } else if (strcmp(scenario, "assoc-join-rejected") == 0) {
            assert(strstr(report, "sent=1 tx_seen=1 tx_status=0x01 reply=1 status=0") != NULL);
            assert(strstr(report, "reason: AP rejected association") != NULL);
            assert(strstr(report, "station_assoc: sent=1 tx_seen=1 tx_status=0x01 reply=1 status=17 aid=0 beacon=0 peer=0 mac=0") != NULL);
        } else {
            assert(strstr(report, "phase: station-associated\n") != NULL);
            assert(strstr(report, "station_assoc: sent=1 tx_seen=1 tx_status=0x01 reply=1 status=0 aid=42 beacon=1 peer=1 mac=1") != NULL);
            if (strcmp(scenario, "assoc-join-retry") == 0)
                assert(strstr(report, "station_auth_rx: attempts=2 auth_mpdus=2 unmatched=1") != NULL);
        }
    } else if (assoc_auth) {
        if (strcmp(scenario, "assoc-auth-country-denied") == 0) {
            assert(strstr(report, "firmware channel profile conflicts with the configured country") != NULL);
            assert(strstr(report, "sent=0 tx_seen=0") != NULL);
        } else if (strcmp(scenario, "assoc-auth-channel-denied") == 0) {
            assert(strstr(report, "no eligible 20 MHz transmit channels") != NULL);
            assert(strstr(report, "country=0x5553 tx_20_2g=0x0000 session=0 sent=0 tx_seen=0") != NULL);
        } else if (strcmp(scenario, "assoc-auth-notice-conflict") == 0) {
            assert(strstr(report, "firmware country notification conflicts with the configured country") != NULL);
            assert(strstr(report, "station_mcc_notice: country=0x4341 source=5 refreshed=0") != NULL);
            assert(strstr(report, "sent=0 tx_seen=0") != NULL);
        } else if (strcmp(scenario, "assoc-auth-notice-denied") == 0) {
            assert(strstr(report, "the refreshed firmware profile disallows the selected transmit channel") != NULL);
            assert(strstr(report, "sent=0 tx_seen=0") != NULL);
        } else if (strcmp(scenario, "assoc-auth-wrong-peer") == 0) {
            assert(strstr(report, "timed out waiting for the AP authentication reply") != NULL);
            assert(strstr(report, "sent=1 tx_seen=1 tx_status=0x01 reply=0") != NULL);
        } else {
            assert(strstr(report, "phase: station-authenticated\n") != NULL);
            assert(strstr(report, "sent=1 tx_seen=1 tx_status=0x01 reply=1 status=0") != NULL);
            if (strcmp(scenario, "assoc-auth-notice") == 0)
                assert(strstr(report, "station_mcc_notice: country=0x5553 source=5 refreshed=1") != NULL);
        }
    } else if (assoc_queue) {
        if (strcmp(scenario, "assoc-queue-peer-rejected") == 0) {
            assert(strstr(report, "firmware rejected the AP peer") != NULL);
            assert(strstr(report, "station_queue: peer=0 queue=0\n") != NULL);
        } else if (strcmp(scenario, "assoc-queue-invalid") == 0) {
            assert(strstr(report, "SCD_QUEUE_CONFIG returned an invalid queue ID") != NULL);
            assert(strstr(report, "station_queue: peer=1 queue=0\n") != NULL);
            assert(strstr(report, "station_queue_reply: bytes=8 id=0 flags=0x0001 write=0 reserved=0xabcd\n") != NULL);
        } else {
            assert(strstr(report, "phase: station-queue-ready\n") != NULL);
            assert(strstr(report, "station_queue: peer=1 queue=1\n") != NULL);
            assert(strstr(report, "station_queue_reply: bytes=8 id=1 flags=0x0001 write=0 reserved=0x0000\n") != NULL);
            assert(strstr(report, "replies=13 ") != NULL);
        }
    } else if (assoc_bind) {
        if (strcmp(scenario, "assoc-bind-missing") == 0) {
            assert(strstr(report, "configured SSID was absent from three passive scans") != NULL);
            assert(strstr(report, "scan_attempts: 3\n") != NULL);
            assert(strstr(report, "channel=0 phy=0 rlc=0 mac=0 binding=0\n") != NULL);
        } else if (strcmp(scenario, "assoc-bind-rejected") == 0) {
            assert(strstr(report, "firmware rejected the station binding") != NULL);
            assert(strstr(report, "channel=1 phy=1 rlc=1 mac=1 binding=0\n") != NULL);
        } else {
            assert(strstr(report, "phase: station-bound\n") != NULL);
            assert(strstr(report, "channel=1 phy=1 rlc=1 mac=1 binding=1\n") != NULL);
            bool retried = strcmp(scenario, "assoc-bind-retry") == 0;
            assert(strstr(report, retried ? "scan_attempts: 2\n" : "scan_attempts: 1\n") != NULL);
            assert(strstr(report, retried ? "replies=12 " : "replies=11 ") != NULL);
        }
    } else if (assoc_prepare) {
        if (strcmp(scenario, "assoc-prepare-timeout") == 0) {
            assert(strstr(report, "timed out waiting for RLC_CONFIG reply") != NULL);
            assert(strstr(report, "station_prepare: channel=1 phy=1 rlc=0 mac=0 binding=0\n") != NULL);
        } else {
            assert(strstr(report, "phase: station-phy-ready\n") != NULL);
            assert(strstr(report, "station_prepare: channel=1 phy=1 rlc=1 mac=0 binding=0\n") != NULL);
            assert(strstr(report, "replies=9 ") != NULL);
        }
    } else if (scan_passive) {
        assert(strstr(report, "phase: scan-complete\n") != NULL);
        assert(strstr(report, "replies=7") != NULL);
        assert(strstr(report, "scan: status=1 bss=2 dropped=0 mpdus=4 beacons=3\n") != NULL);
        assert(strstr(report, "channel=1 signal_dbm=-47 security=rsn ssid=\"Lab\\x0a\"") != NULL);
        assert(strstr(report, "bss: 02:00:00:00:00:eb channel=1 signal_dbm=-47 security=rsn ssid=\"\"") != NULL);
        assert(strstr(report, "rates=0x853 basic=0x013 wpa2_psk_ccmp=1 pmf=optional assoc_check=compatible") != NULL);
        assert(strstr(report, "firmware_active_2g: 0x0001") != NULL);
    } else if (scan_prepare) {
        assert(strstr(report, "phase: scan-configured") != NULL);
        assert(strstr(report, "replies=6") != NULL);
        assert(strstr(report, "scan_config: ack=1 mcc=0x5553 status=0") != NULL);
        assert(strstr(report, "nvm_2g=0x0001 mcc_2g=0x0001 eligible_2g=0x0001") != NULL);
        assert(strstr(report, "PCI bus mastering disabled") != NULL);
    } else {
        assert(strstr(report, "phase: nvm-ready") != NULL);
        assert(strstr(report, "status=0xcafe lmac=77.f92b5fed") != NULL);
        assert(strstr(report, "pnvm_match=ce1a5094") != NULL);
        if (strcmp(scenario, "p5-pnvm") == 0)
            assert(strstr(report, "pnvm: bytes=13704 status=0x00020001\n") != NULL);
        assert(strstr(report, "replies=4") != NULL);
        assert(strstr(report, "bt_config=1") != NULL);
        if (msix)
            assert(strstr(report, "msix: irqs=8 rx_irqs=7\n") != NULL);
        assert(strstr(report, "channels=110 valid=1") != NULL);
        assert(strstr(report, "mac: 02:11:22:33:44:55") != NULL);
    }
}

int main(int argc, char **argv)
{
    assert(argc == 2);
    test_alive_bounds();
    test_phy_advertisements();
    test_channel_profiles();
    bool d3 = strcmp(argv[1], "d3") == 0;
    bool pending = strcmp(argv[1], "pending") == 0;
    bool timeout = strcmp(argv[1], "clock-timeout") == 0;
    high_absent = strcmp(argv[1], "wifi-dhcp-5g-absent") == 0;
    high_fallback = strcmp(argv[1], "wifi-dhcp-5g-fallback") == 0;
    high_delayed = strcmp(argv[1], "wifi-dhcp-5g") == 0;
    indoor_denied = strcmp(argv[1], "wifi-dhcp-5g-indoor-denied") == 0 ||
                    strcmp(argv[1], "wifi-dhcp-passive-client-outdoor") == 0;
    country_refresh = strcmp(argv[1], "wifi-dhcp-5g-refresh") == 0;
    passive_client = strncmp(argv[1], "wifi-dhcp-passive-client", 24) == 0;
    radio_irq = strcmp(argv[1], "wifi-dhcp-rfkill-irq") == 0;
    radio_backstop = strcmp(argv[1], "wifi-dhcp-rfkill-backstop") == 0;
    zero_basic = strcmp(argv[1], "wifi-dhcp-passive-client-vht-zero") == 0;
    wide_join = zero_basic || strcmp(argv[1], "wifi-dhcp-passive-client-vht") == 0;
    retry_qos = strcmp(argv[1], "wifi-dhcp-passive-client-vht-retry") == 0;
    setup_fault = strcmp(argv[1], "wifi-dhcp-passive-client-vht-fault") == 0;
    retry_rank = strcmp(argv[1], "wifi-dhcp-passive-client-vht-rank") == 0;
    retry_missing = strcmp(argv[1], "wifi-dhcp-passive-client-vht-missing") == 0;
    retry_incompatible = strcmp(argv[1], "wifi-dhcp-passive-client-vht-incompatible") == 0;
    retry_qos |= setup_fault || retry_rank || retry_missing || retry_incompatible;
    ht40_join = strcmp(argv[1], "wifi-dhcp-passive-client-ht40") == 0;
    tx_timeout = strcmp(argv[1], "wifi-dhcp-passive-client-ht40-tx-timeout") == 0;
    ba_window = strcmp(argv[1], "wifi-dhcp-passive-client-ht40-ba") == 0;
    rx_debug = strcmp(argv[1], "wifi-dhcp-passive-client-ht40-rx-debug") == 0;
    phy_test = strcmp(argv[1], "wifi-dhcp-passive-client-phy-test") == 0;
    reject_rx_ba = strcmp(argv[1], "wifi-dhcp-passive-client-rx-ba-reject") == 0;
    timeout_rx_ba = strcmp(argv[1], "wifi-dhcp-passive-client-rx-ba-timeout") == 0;
    large_ampdu = strcmp(argv[1], "wifi-dhcp-passive-client-rx-64k") == 0;
    two_stream = large_ampdu || strcmp(argv[1], "wifi-dhcp-passive-client-rx-ba2") == 0;
    rx_ba = two_stream || timeout_rx_ba || reject_rx_ba || strcmp(argv[1], "wifi-dhcp-passive-client-rx-ba") == 0;
    auto_timeout = strcmp(argv[1], "wifi-dhcp-passive-client-vht-timeout") == 0;
    auto_reconnect = auto_timeout || strcmp(argv[1], "wifi-dhcp-passive-client-vht-reconnect") == 0;
    single_stream_ap = strcmp(argv[1], "wifi-dhcp-passive-client-vht-single") == 0;
    kWifiCompat = strcmp(argv[1], "wifi-dhcp-passive-client-vht-compat") == 0;
    reject_rx_ba |= strcmp(argv[1], "wifi-dhcp-passive-client-vht-reject") == 0;
    wide_join |= rx_ba || auto_reconnect || single_stream_ap || kWifiCompat || reject_rx_ba;
    kWifiPhyTest = phy_test || rx_ba;
    ht40_join |= tx_timeout || ba_window || rx_debug || phy_test;
    wide_join |= retry_qos || ht40_join;
    // The HT40 fixtures advertise VHT80 in the beacon and narrow it in the reply.
    if (wide_join && !rx_ba && !single_stream_ap && !kWifiCompat)
        two_stream = large_ampdu = true;
    tx_burst = strcmp(argv[1], "wifi-dhcp-passive-client-tx-burst") == 0;
    no_20mhz = strcmp(argv[1], "wifi-dhcp-passive-client-no-width") == 0;
    late_country = strcmp(argv[1], "wifi-dhcp-passive-client-late-country") == 0;
    if (passive_client) {
        high_profile_index = 16;
        high_channel = 44;
        country_refresh = true;
    }
    kWifiIndoor = high_delayed || (passive_client && !indoor_denied);
    dual_band = high_absent || high_fallback || high_delayed || indoor_denied || country_refresh;
    station_channel = !no_20mhz && !indoor_denied && (high_fallback || high_delayed || country_refresh) ? high_channel : 1;
    lifecycle = strcmp(argv[1], "wifi-dhcp-reconnect") == 0;
    wpa2_traffic = strncmp(argv[1], "wpa2-traffic", 12) == 0;
    wpa2_live = strncmp(argv[1], "wifi-dhcp", 9) == 0;
    wpa2_rx = wpa2_live || wpa2_traffic || strncmp(argv[1], "wpa2-rx", 7) == 0;
    wpa2_keys = wpa2_rx || strncmp(argv[1], "wpa2-keys", 9) == 0;
    wpa2_handshake = wpa2_keys || strncmp(argv[1], "wpa2-handshake", 14) == 0;
    wpa2_probe = wpa2_handshake || strncmp(argv[1], "wpa2-probe", 10) == 0;
    assoc_join = wpa2_probe || strncmp(argv[1], "assoc-join", 10) == 0;
    assoc_auth = assoc_join || strncmp(argv[1], "assoc-auth", 10) == 0;
    assoc_queue = assoc_auth || strncmp(argv[1], "assoc-queue", 11) == 0;
    assoc_bind = assoc_queue || strncmp(argv[1], "assoc-bind", 10) == 0;
    assoc_prepare = assoc_bind || strncmp(argv[1], "assoc-prepare", 13) == 0;
    scan_prepare = assoc_prepare || strncmp(argv[1], "scan-", 5) == 0;
    scan_passive = assoc_prepare || strncmp(argv[1], "scan-passive", 12) == 0;
    if (strcmp(argv[1], "scan-passive") == 0)
        test_beacon_bounds();
    msix = scan_prepare || strncmp(argv[1], "msix", 4) == 0;
    kCPUs[BSP_CPU].apic.id = 2;
    kHHDMOffset = (uintptr_t)registers - TEST_BAR;
    config[4 / 4] = 0xffff0000u | TEST_MEM | TEST_MASTER;
    config[0x10 / 4] = TEST_BAR | 4;
    config[TEST_MSI_CAP / 4] = 1u << 16;
    config[TEST_MSIX_CAP / 4] = TEST_MSIX_ENABLE | (15u << 16);
    config[TEST_MSIX_CAP / 4 + 1] = 0x2000;
    config[(TEST_PM_CAP + 4) / 4] = d3 ? 3 : 0;
    config[(TEST_EXP_CAP + 8) / 4] = pending ? TEST_PENDING : 0;
    registers[0x28 / 4] = 0x420;
    registers[0x9c / 4] = 0x10d000;
    if (scan_passive)
        registers[0x24 / 4] |= TEST_RADIO_ENABLED;
    strcpy(kWifiMode, wpa2_live ? "dhcp" : wpa2_traffic ? "wpa2-traffic" : wpa2_rx ? "wpa2-rx" : wpa2_keys ? "wpa2-keys" : wpa2_handshake ? "wpa2-handshake" : wpa2_probe ? "wpa2-probe" : assoc_join ? "assoc-join" : assoc_auth ? "assoc-auth" : assoc_queue ? "assoc-queue" : assoc_bind ? "assoc-bind" : assoc_prepare ? "assoc-prepare" :
           scan_passive ? "scan-passive" : scan_prepare ? "scan-prepare" : msix ? "probe-msix" : "probe");
    if (assoc_bind)
        strcpy(kWifiSSID, strcmp(argv[1], "assoc-bind-missing") == 0 ? "other" : "Lab\n");
    if (assoc_auth)
        strcpy(kWifiCountry, "US");

    if (auto_reconnect)
        kDebugLevel = 0;
    ax210_probe();
    if (rx_ba) {
        const char *profile = large_ampdu ? "phy rx-64k" : two_stream ? "phy rx-ba2" : "phy rx-ba";
        assert(ax210_control_command(profile, strlen(profile)) == 0);
        ++station_wakes;
    }
    assert(strcmp(ax210_probe_report(), "phase: disabled\n") != 0);
    assert((config[4 / 4] & (TEST_MEM | TEST_MASTER)) == 0);
    if (wpa2_handshake) {
        assert(ax210_station_wants_service());
        advance(30000000);
        assert(alloc_count == 0 && (config[4 / 4] & TEST_MEM) == 0);
        assert(ax210_station_start(&unrelated_task) < 0);
        ax210_station_bind(&station_owner);
        assert(ax210_station_owns(&station_owner) && !ax210_station_owns(&unrelated_task));
        if (strcmp(argv[1], "wpa2-handshake-cancel") == 0) {
            ax210_station_departed(&station_owner);
            advance(1);
            assert(alloc_count == 0 && (config[4 / 4] & (TEST_MEM | TEST_MASTER)) == 0);
            assert(strstr(ax210_probe_report(), "station service ended before firmware startup") != NULL);
            ax210_shutdown_begin();
            assert(ax210_shutdown_safe());
            puts("AX210 bootstrap wpa2-handshake-cancel passed");
            return 0;
        }
        assert(ax210_station_start(&station_owner) == 0);
        ++station_wakes;
        assert(ax210_station_start(&station_owner) < 0);
    }
    advance(0);
    if (d3) {
        advance(9999);
        assert(config[(TEST_PM_CAP + 4) / 4] == 0);
        assert((config[4 / 4] & TEST_MEM) == 0);
        advance(1);
    }
    assert((config[4 / 4] & (TEST_MEM | TEST_MASTER)) == TEST_MEM);
    assert(config[TEST_MSI_CAP / 4] == 0);
    assert(config[TEST_MSIX_CAP / 4] == (15u << 16));
    advance(0);
    if (pending) {
        advance(100000);
        assert(registers[0x20 / 4] == 0);
        assert(strstr(ax210_probe_report(), "PCI transactions did not drain") != NULL);
    } else {
        advance(0);
        assert((registers[0x20 / 4] & (1u << 7)) != 0);
        advance(4999);
        assert(registers[0x24 / 4] == (scan_passive ? TEST_RADIO_ENABLED : 0));
        advance(1);
        assert((registers[0x24 / 4] & (1u << 2)) != 0);
        if (timeout) {
            advance(25000);
            assert(strstr(ax210_probe_report(), "MAC clock did not become ready") != NULL);
        } else {
            run_firmware(argv[1]);
        }
    }
    assert((config[4 / 4] & TEST_MASTER) == 0);
    while ((phy_test && radio_session < 8) || ((lifecycle || retry_qos || auto_reconnect) && radio_session < 2) ||
           ((high_fallback || retry_missing) && radio_session < 3)) {
        assert(alloc_count == free_count && alloc_count == 4);
        assert((!live_device || !live_device->link_up) && ax210_station_owns(&station_owner));
        advance(1999999);
        assert(ax210_shutdown_safe());
        // Model cleared device registers after software reset. Keep the real
        // driver, registered net_device, mailbox owner and DHCP client alive.
        alloc_count = free_count = irq_wakes = station_wakes = 0;
        ++radio_session;
        if (auto_timeout)
            two_stream = large_ampdu = false;
        if (retry_qos) {
            wide_join = radio_session != 2;
            if (retry_missing || retry_incompatible)
                ap_suffix = 0xdd;
        }
        if (phy_test) {
            wide_join = radio_session != 2;
            two_stream = large_ampdu = radio_session == 8; // Back to automatic selection.
        }
        if (high_fallback) {
            station_channel = radio_session == 2 ? 1 : 149;
            ap_suffix = radio_session == 2 ? 0xec : 0xee;
        }
        memset(registers, 0, sizeof(registers));
        registers[0x28 / 4] = 0x420;
        registers[0x9c / 4] = 0x10d000;
        registers[0x24 / 4] = TEST_RADIO_ENABLED;
        advance(1); // backoff expired
        advance(0); // PCI setup
        advance(0); // drain
        advance(0); // ownership
        advance(5000);
        run_firmware(argv[1]);
        assert(kDhcpStats.state == DHCP_IDLE && tcp_disconnects == radio_session - (unsigned)(high_fallback || retry_qos));
    }
    if (lifecycle || high_fallback || retry_qos || phy_test || auto_reconnect) {
        ax210_shutdown_begin();
        advance(32000000);
        assert(ax210_shutdown_safe() && free_count == alloc_count);
    }
    printf("AX210 bootstrap %s passed\n", argv[1]);
    return 0;
}
