#include "driver/net/ax210_boot.h"
#include "memcpy.h"

#define AX210_SCRATCH_4K_RX      (1u << 16)
#define AX210_SCRATCH_REPLY_RX  (1u << 17)
#define AX210_SCRATCH_256B_TX   (3u << 18)

void ax210_gen3_set_rings(ax210_boot_dma_t *dma, uint64_t control_phys, uint64_t rx_phys,
                         uint16_t mac_revision)
{
    uint64_t info = control_phys + offsetof(ax210_boot_dma_t, peripheral_info);
    dma->context.peripheral_info = info;
    // The firmware accesses these dummy tail slots in the info page.
    dma->context.transfer_tail = info + AX210_BOOT_PAGE / 2;
    dma->context.completion_tail = info + 3 * AX210_BOOT_PAGE / 4;
    dma->context.completion_head = control_phys + offsetof(ax210_boot_dma_t, completion_head);
    dma->context.transfer_ring = control_phys + offsetof(ax210_boot_dma_t, command_ring);
    dma->context.completion_ring = control_phys + offsetof(ax210_boot_dma_t, rx_used);
    dma->context.transfer_ring_size = 8 - 3; // log2(256) - 3 for the TFD ring.
    dma->context.completion_ring_size = 9;  // log2(512) for the RX ring.
    dma->context.scratch = control_phys + offsetof(ax210_boot_dma_t, scratch);
    dma->context.scratch_size = sizeof(dma->scratch);
    dma->scratch.mac = mac_revision;
    dma->scratch.size_dwords = sizeof(dma->scratch) / 4;
    dma->scratch.flags = AX210_SCRATCH_4K_RX | AX210_SCRATCH_REPLY_RX | AX210_SCRATCH_256B_TX;
    dma->scratch.rx_free_ring = control_phys + offsetof(ax210_boot_dma_t, rx_free);
    for (unsigned i = 0; i < AX210_RX_COUNT; ++i) {
        dma->rx_free[i].token = i;
        dma->rx_free[i].address = rx_phys + i * AX210_BOOT_PAGE;
    }
}

bool ax210_gen3_command(ax210_boot_dma_t *dma, uint64_t control_phys, uint8_t index,
                        uint8_t group, uint8_t opcode, uint8_t version,
                        const void *payload, size_t length)
{
    ax210_command_packet_t *packet = &dma->command_payloads[index];
    if (length > sizeof(packet->payload))
        return false;
    *packet = (ax210_command_packet_t) {
        .opcode = opcode, .group = group, .index = index, .length = length, .version = version,
    };
    memcpy(packet->payload, payload, length);
    size_t bytes = offsetof(ax210_command_packet_t, payload) + length;
    uint64_t address = control_phys + offsetof(ax210_boot_dma_t, command_payloads)
                       + index * sizeof(ax210_command_packet_t);
    dma->command_ring[index] = (ax210_command_tfd_t) {
        .count = 1,
        .length = bytes,
        .address = address,
    };
    // Preserve the boot commands' inline layout. Larger commands use the
    // firmware's standard 20-byte first transfer buffer and a second TB.
    if (bytes > 64) {
        dma->command_ring[index].count = 2;
        dma->command_ring[index].length = 20;
        dma->command_ring[index].length2 = bytes - 20;
        dma->command_ring[index].address2 = address + 20;
    }
    return true;
}

static uint16_t read16(const uint8_t *p)
{
    return p[0] | (uint16_t)p[1] << 8;
}

static uint32_t read32(const uint8_t *p)
{
    return read16(p) | (uint32_t)read16(p + 2) << 16;
}

ax210_rx_result_t ax210_decode_rx(const uint8_t *buffer, size_t capacity, ax210_notification_t *packet)
{
    if (capacity < 8)
        return AX210_RX_MALFORMED;
    uint32_t flags = read32(buffer);
    if (flags == 0x55550000 || (flags == 0 && read32(buffer + 4) == 0))
        return AX210_RX_EMPTY;
    uint32_t length = flags & 0x3fff; // Includes the four-byte command header.
    if (length < 4 || length > capacity - 4)
        return AX210_RX_MALFORMED;

    *packet = (ax210_notification_t) {
        .opcode = buffer[4], .group = buffer[5] & ~0x40u,
        .index = buffer[6], .queue = buffer[7], .failed = (buffer[5] & 0x40u) != 0,
        .payload = { buffer + 8, length - 4 },
    };
    return AX210_RX_PACKET;
}

bool ax210_decode_alive(const ax210_notification_t *packet, ax210_alive_t *alive)
{
    // The pinned image advertises ALIVE v6, which carries three SKU words.
    if (packet->payload.length != 144)
        return false;
    const uint8_t *payload = packet->payload.data;
    *alive = (ax210_alive_t) {
        .status = read16(payload),
        .flags = read16(payload + 2),
        .lmac_major = read32(payload + 4), .lmac_minor = read32(payload + 8),
        .lmac_error_table = read32(payload + 20), .umac_error_table = read32(payload + 108),
        .umac_major = read32(payload + 100), .umac_minor = read32(payload + 104),
        .sku = { read32(payload + 116), read32(payload + 120), read32(payload + 124) },
    };
    return true;
}

bool ax210_decode_pnvm_status(const ax210_notification_t *packet, uint32_t *status)
{
    if (packet->payload.length != 4)
        return false;
    *status = read32(packet->payload.data);
    return true;
}

#define AX210_CHANNEL_VALID  (1u << 0)
#define AX210_CHANNEL_ACTIVE (1u << 3)
#define AX210_CHANNEL_RADAR  (1u << 4)
#define AX210_CHANNEL_INDOOR (1u << 5)
#define AX210_CHANNEL_20MHZ  (1u << 8)
#define AX210_CHANNEL_40MHZ  (1u << 9)
#define AX210_CHANNEL_80MHZ  (1u << 10)
#define AX210_TX_20_FLAGS (AX210_CHANNEL_VALID | AX210_CHANNEL_ACTIVE | AX210_CHANNEL_20MHZ)

static uint16_t channels_2g(const uint8_t *profile, uint32_t channels, uint32_t required, uint32_t excluded)
{
    // Both firmware channel tables start with channels 1 through 14.
    uint16_t mask = 0;
    for (uint32_t i = 0; i < channels && i < AX210_CHANNEL_2G_COUNT; ++i)
        mask |= (uint16_t)((read32(profile + i * 4) & (required | excluded)) == required) << i;
    return mask;
}

// Both UHB profiles include DFS channels between 48 and 149 and reuse
// channel numbers for 6 GHz after the 5 GHz entries.
static const struct { uint8_t number, profile_index; } high_band[] = {
    {36, 14}, {40, 15}, {44, 16}, {48, 17},
    {149, 42}, {153, 43}, {157, 44}, {161, 45}, {165, 46}
};
_Static_assert(sizeof(high_band) / sizeof(high_band[0]) + AX210_CHANNEL_2G_COUNT == AX210_CHANNEL_COUNT,
               "channel bitmap slots");

uint8_t ax210_channel_number(unsigned slot)
{
    if (slot < AX210_CHANNEL_2G_COUNT)
        return slot + 1;
    return slot < AX210_CHANNEL_COUNT ? high_band[slot - AX210_CHANNEL_2G_COUNT].number : 0;
}

uint32_t ax210_channel_bit(uint8_t channel)
{
    if (channel && channel <= AX210_CHANNEL_2G_COUNT)
        return 1u << (channel - 1);
    for (unsigned i = 0; i < sizeof(high_band) / sizeof(high_band[0]); ++i)
        if (high_band[i].number == channel)
            return 1u << (AX210_CHANNEL_2G_COUNT + i);
    return 0;
}

static void channels_5g(const uint8_t *profile, unsigned length, uint32_t *scan,
                        uint32_t *active_20, uint32_t *width_20, uint32_t *indoor,
                        ax210_wide_channels_t *wide)
{
    for (unsigned i = 0; i < sizeof(high_band) / sizeof(high_band[0]); ++i) {
        unsigned ix = high_band[i].profile_index;
        if (ix >= length)
            break;
        uint32_t flags = read32(profile + 4 * ix);
        if (!(flags & AX210_CHANNEL_VALID) || (flags & AX210_CHANNEL_RADAR))
            continue;
        uint32_t bit = 1u << (AX210_CHANNEL_2G_COUNT + i);
        *scan |= bit;
        if (flags & AX210_CHANNEL_40MHZ)
            wide->mhz40 |= bit;
        if (flags & AX210_CHANNEL_80MHZ)
            wide->mhz80 |= bit;
        if (flags & AX210_CHANNEL_INDOOR)
            *indoor |= bit;
        if (flags & AX210_CHANNEL_20MHZ)
            *width_20 |= bit;
        if ((flags & AX210_TX_20_FLAGS) == AX210_TX_20_FLAGS)
            *active_20 |= bit;
    }
}

bool ax210_decode_nvm_info(const ax210_notification_t *packet, ax210_nvm_info_t *info)
{
    // NVM_GET_INFO v4 has 110 fixed channel entries following the header.
    if (packet->payload.length != 28 + AX210_CHANNEL_PROFILE_MAX * 4)
        return false;
    const uint8_t *p = packet->payload.data;
    uint32_t channels = read32(p + 24);
    if (channels > AX210_CHANNEL_PROFILE_MAX)
        return false;
    uint16_t valid_channels = 0;
    for (uint32_t i = 0; i < channels; ++i)
        valid_channels += (read32(p + 28 + i * 4) & 1u) != 0;
    *info = (ax210_nvm_info_t) {
        .flags = read32(p), .version = read16(p + 4), .hw_addresses = p[7],
        .sku_flags = read32(p + 8), .tx_chains = read32(p + 12), .rx_chains = read32(p + 16),
        .lar_enabled = read32(p + 20), .channels = channels, .valid_channels = valid_channels,
        .channels_2g = channels_2g(p + 28, channels, AX210_CHANNEL_VALID, 0),
        .active_2g = channels_2g(p + 28, channels, AX210_CHANNEL_VALID | AX210_CHANNEL_ACTIVE, 0),
        .tx_20_2g = channels_2g(p + 28, channels, AX210_TX_20_FLAGS, AX210_CHANNEL_RADAR | AX210_CHANNEL_INDOOR),
    };
    if (info->sku_flags & (1u << 1))
        channels_5g(p + 28, channels, &info->scan_5g, &info->active_20_5g,
                    &info->width_20_5g, &info->indoor_5g, &info->wide_5g);
    return true;
}

bool ax210_decode_mcc(const ax210_notification_t *packet, ax210_mcc_info_t *info)
{
    // API 77 advertises notification v6 and uses the 11ax v4 wire header.
    const size_t header = 20;
    if (packet->payload.length < header)
        return false;
    const uint8_t *p = packet->payload.data;
    uint32_t channels = read32(p + 16);
    if (channels > AX210_CHANNEL_PROFILE_MAX || packet->payload.length != header + channels * 4)
        return false;
    *info = (ax210_mcc_info_t) {
        .status = read32(p), .mcc = read16(p + 4), .capabilities = read16(p + 6),
        .geo_info = read16(p + 10), .channels = channels,
        .channels_2g = channels_2g(p + header, channels, AX210_CHANNEL_VALID, 0),
        .active_2g = channels_2g(p + header, channels, AX210_CHANNEL_VALID | AX210_CHANNEL_ACTIVE, 0),
        .tx_20_2g = channels_2g(p + header, channels, AX210_TX_20_FLAGS, AX210_CHANNEL_RADAR | AX210_CHANNEL_INDOOR),
    };
    channels_5g(p + header, channels, &info->scan_5g, &info->active_20_5g,
                &info->width_20_5g, &info->indoor_5g, &info->wide_5g);
    return true;
}
