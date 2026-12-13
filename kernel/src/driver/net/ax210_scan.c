#include "driver/net/ax210_scan.h"
#include "driver/net/dhcp_wire.h"
#include "driver/net/net_checksum.h"
#include "memcmp.h"
#include "memcpy.h"
#include "memset.h"
#include <os64/wifi_rsn.h>

// API 77's SCAN_REQ_UMAC v15 has the v14 through v17 layout. The probe
// area is zero-filled because the command requests a receive-only pass.
typedef struct __attribute__((packed)) {
    uint32_t uid, priority;
    uint16_t flags;
    uint8_t reserved, mac_id, active_dwell[2], adaptive[6];
    uint32_t max_away[2], suspend[2], scan_priority;
    uint8_t passive_dwell[2], fragments[2];
    uint8_t channel_flags, channel_count, aps_override[2];
    struct {
        uint32_t flags;
        uint8_t number, band, iterations, interval;
    } channels[67];
    struct {
        uint16_t interval;
        uint8_t iterations, reserved;
    } schedule[2];
    uint16_t initial_delay, reserved2;
    uint8_t probe_parameters[1344];
} ax210_scan_request_t;

_Static_assert(sizeof(ax210_scan_request_t) == AX210_SCAN_REQUEST_BYTES, "AX210 scan request size");
_Static_assert(offsetof(ax210_scan_request_t, channels) == 48, "AX210 scan channel offset");
_Static_assert(offsetof(ax210_scan_request_t, schedule) == 584, "AX210 scan schedule offset");
_Static_assert(offsetof(ax210_scan_request_t, probe_parameters) == 596, "AX210 scan probe offset");
_Static_assert(sizeof(ax210_boot_dma_t) % AX210_BOOT_PAGE == 0, "AX210 scan command page");

#define AX210_SCAN_FORCE_PASSIVE (1u << 11)
#define AX210_SCAN_PASS_ALL      (1u << 1)
#define AX210_SCAN_CHANNEL_ORDER (1u << 5)
#define AX210_SCAN_PASSIVE_DWELL 220u
#define AX210_SCAN_FIRST_TB     20u
#define AX210_SCAN_HEADER_BYTES  8u
#define AX210_MPDU_DESC_BYTES   64u

bool ax210_gen3_passive_scan(ax210_boot_dma_t *dma, uint64_t control_phys,
                             uint8_t index, uint32_t channels, uint32_t uid)
{
    const unsigned channel_mask = (1u << AX210_CHANNEL_COUNT) - 1;
    if (channels == 0 || (channels & ~channel_mask) != 0)
        return false;

    uint8_t *buffer = (uint8_t *)dma + sizeof(*dma);
    memset(buffer, 0, AX210_SCAN_HEADER_BYTES + sizeof(ax210_scan_request_t));
    buffer[0] = 0x0d; // SCAN_REQ_UMAC in the long group, on command queue zero.
    buffer[1] = 1;
    buffer[2] = index;
    buffer[4] = AX210_SCAN_REQUEST_BYTES & 0xff;
    buffer[5] = AX210_SCAN_REQUEST_BYTES >> 8;
    // As in iwx, the wide header revision is zero. The TLV declares the
    // request layout revision separately.
    ax210_scan_request_t *request = (ax210_scan_request_t *)(buffer + AX210_SCAN_HEADER_BYTES);
    request->uid = uid;
    request->priority = request->scan_priority = 6;
    request->flags = AX210_SCAN_FORCE_PASSIVE | AX210_SCAN_PASS_ALL;
    request->active_dwell[0] = request->active_dwell[1] = 10;
    // Leave time for two nominal 100 TU beacon intervals per channel.
    request->passive_dwell[0] = request->passive_dwell[1] = AX210_SCAN_PASSIVE_DWELL;
    request->channel_flags = AX210_SCAN_CHANNEL_ORDER;
    request->schedule[0].iterations = 1;
    for (uint8_t i = 0; i < AX210_CHANNEL_COUNT; ++i) {
        if ((channels & (1u << i)) == 0)
            continue;
        uint8_t slot = request->channel_count++;
        request->channels[slot].number = ax210_channel_number(i);
        request->channels[slot].band = i < AX210_CHANNEL_2G_COUNT ? 1 : 0;
        request->channels[slot].iterations = 1;
    }
    uint64_t command_phys = control_phys + sizeof(*dma);
    dma->command_ring[index] = (ax210_command_tfd_t) {
        .count = 2,
        .length = AX210_SCAN_FIRST_TB,
        .address = command_phys,
        .length2 = AX210_SCAN_HEADER_BYTES + sizeof(*request) - AX210_SCAN_FIRST_TB,
        .address2 = command_phys + AX210_SCAN_FIRST_TB,
    };
    return true;
}

static uint16_t read16(const uint8_t *p)
{
    return p[0] | (uint16_t)p[1] << 8;
}

// 500 kb/s units. Bits 0–3 are CCK and bits 4–11 are legacy OFDM.
static const uint8_t legacy_rates[] = { 2, 4, 11, 22, 12, 18, 24, 36, 48, 72, 96, 108 };

static void decode_rates(ax210_beacon_t *bss, const uint8_t *rates, size_t count)
{
    for (size_t i = 0; i < count; ++i) {
        const uint8_t rate = rates[i] & 0x7fu;
        const bool basic = (rates[i] & 0x80u) != 0;
        size_t bit = 0;
        while (bit < sizeof(legacy_rates) && legacy_rates[bit] != rate)
            ++bit;
        if (bit == sizeof(legacy_rates)) {
            bss->unsupported_basic_rate |= basic;
            continue;
        }
        bss->legacy_rates |= 1u << bit;
        if (basic)
            bss->basic_rates |= 1u << bit;
    }
}

static bool rsn_suite(const uint8_t *selector, uint8_t type)
{
    return selector[0] == 0 && selector[1] == 0x0f && selector[2] == 0xac && selector[3] == type;
}

static bool rsn_suite_list(ax210_fw_span_t *remaining, uint8_t type, bool *found)
{
    if (remaining->length < 2)
        return false;
    size_t count = read16(remaining->data);
    if (count == 0 || count > (remaining->length - 2) / 4)
        return false;
    *found = false;
    for (size_t i = 0; i < count; ++i)
        *found |= rsn_suite(remaining->data + 2 + i * 4, type);
    size_t bytes = 2 + count * 4;
    remaining->data += bytes;
    remaining->length -= bytes;
    return true;
}

static void decode_rsn(ax210_beacon_t *bss, ax210_fw_span_t element)
{
    if (element.length < 6 || read16(element.data) != 1)
        return;
    bool group_ccmp = rsn_suite(element.data + 2, 4);
    element.data += 6;
    element.length -= 6;
    bool pairwise_ccmp, psk;
    if (!rsn_suite_list(&element, 4, &pairwise_ccmp) || !rsn_suite_list(&element, 2, &psk))
        return;
    uint16_t caps = 0;
    if (element.length != 0) {
        if (element.length < 2)
            return;
        caps = read16(element.data);
        element.data += 2;
        element.length -= 2;
    }
    if (element.length != 0) {
        if (element.length < 2)
            return;
        size_t pmkids = read16(element.data);
        if (pmkids > (element.length - 2) / 16)
            return;
        size_t tail = element.length - 2 - pmkids * 16;
        if (tail != 0 && tail != 4) // The optional Group Management Cipher selector.
            return;
    }
    bool pmf_required = (caps & (1u << 6)) != 0;
    bool pmf_capable = (caps & (1u << 7)) != 0;
    if (pmf_required && !pmf_capable)
        return;
    bss->pmf_capable = pmf_capable;
    bss->pmf_required = pmf_required;
    bss->wpa2_psk_ccmp = group_ccmp && pairwise_ccmp && psk;
    bss->rsn_valid = true;
}

static ax210_fw_span_t decode_mpdu(ax210_fw_span_t payload, size_t body_bytes, size_t *pad)
{
    if (payload.length < AX210_MPDU_DESC_BYTES)
        return (ax210_fw_span_t){0};
    const uint8_t *desc = payload.data;
    unsigned length = read16(desc);
    // The descriptor length includes the two optional alignment bytes.
    *pad = (desc[3] & 0x20u) != 0 ? 2 : 0;
    if ((read16(desc + 12) & 3u) != 3 || length < 24 + *pad + body_bytes ||
        length > payload.length - AX210_MPDU_DESC_BYTES)
        return (ax210_fw_span_t){0};
    return (ax210_fw_span_t){ desc + AX210_MPDU_DESC_BYTES, length };
}

// A short or conflicting optional element retires just that feature for
// this beacon. The legacy association can still use its own validated IEs.
static void decode_phy_ie(ax210_ap_phy_t *phy, unsigned id, const uint8_t *p, size_t n)
{
    unsigned bit, length;
    switch (id) {
    case 45:  bit = AX210_AP_HT_CAP;  length = 26; break;
    case 61:  bit = AX210_AP_HT_OP;   length = 22; break;
    case 191: bit = AX210_AP_VHT_CAP; length = 12; break;
    case 192: bit = AX210_AP_VHT_OP;  length = 5; break;
    case 221: {
        // Wi-Fi Alliance WMM Parameter, version 1. Other vendor IEs may coexist.
        static const uint8_t wmm[] = { 0x00, 0x50, 0xf2, 2, 1, 1 };
        if (n < sizeof(wmm) || memcmp(p, wmm, sizeof(wmm)) != 0)
            return;
        bit = AX210_AP_WMM;
        length = 24;
        break;
    }
    default: return;
    }
    if (n != length || ((phy->present | phy->invalid) & bit)) {
        phy->invalid |= bit;
        phy->present &= ~bit;
        return;
    }
    if (bit == AX210_AP_WMM) {
        unsigned seen = 0;
        for (unsigned i = 0; i < 4; ++i) {
            const uint8_t *record = p + 8 + i * 4;
            unsigned ac = (record[0] >> 5) & 3u;
            if ((seen & (1u << ac)) || !(record[0] & 15u) ||
                (record[1] & 15u) > (record[1] >> 4)) {
                phy->invalid |= bit;
                return;
            }
            seen |= 1u << ac;
            phy->ac[ac].aifsn_acm = record[0] & 31u;
            phy->ac[ac].ecw = record[1];
            phy->ac[ac].txop = read16(record + 2);
        }
    } else if (bit == AX210_AP_HT_CAP) {
        phy->ht_capabilities = read16(p);
        memcpy(phy->ht_rx_mcs, p + 3, sizeof(phy->ht_rx_mcs));
    } else if (bit == AX210_AP_HT_OP) {
        for (unsigned i = 7; i < 22; ++i)
            phy->unsupported_ht_basic |= p[i] != 0;
        phy->ht_primary = p[0];
        phy->ht_operation = p[1];
        phy->ht_protection = p[2] & 3;
    } else if (bit == AX210_AP_VHT_CAP) {
        phy->vht_rx_mcs = read16(p + 4);
        phy->vht_tx_mcs = read16(p + 8);
    } else {
        uint16_t basic = read16(p + 3);
        phy->vht_basic_mcs = basic;
        // Some APs leave this map zero even though that would require
        // eight streams (Linux mac80211 mlme.c, VHT basic MCS check).
        // For nonzero maps our TX stream covers MCS 0-7 or no
        // requirement. The separate RX and TX capability maps still apply.
        phy->unsupported_vht_basic = basic != 0 && basic != 0xfffc && basic != 0xffff;
        phy->vht_width = p[0];
        phy->center0 = p[1];
        phy->center1 = p[2];
    }
    phy->present |= bit;
}

const char *ax210_ap_width(const ax210_beacon_t *ap)
{
    const ax210_ap_phy_t *phy = &ap->phy;
    if (!(phy->present & AX210_AP_HT_OP) || phy->ht_primary != ap->channel)
        return "unknown";
    if (ap->channel > AX210_CHANNEL_2G_COUNT && (phy->invalid & AX210_AP_VHT_OP))
        return "unknown";
    if (ap->channel > AX210_CHANNEL_2G_COUNT && (phy->present & AX210_AP_VHT_OP)) {
        unsigned offset = ap->channel > phy->center0 ? ap->channel - phy->center0 :
                                                      phy->center0 - ap->channel;
        bool primary_in_80 = offset == 2 || offset == 6;
        unsigned separation = phy->center0 > phy->center1 ? phy->center0 - phy->center1 :
                                                             phy->center1 - phy->center0;
        switch (phy->vht_width) {
        case 0: break; // Use the HT Operation element for 20/40 MHz.
        case 1:
            if (!phy->center0 || !primary_in_80)
                return "unknown";
            if (!phy->center1)
                return "80";
            if (separation == 8)
                return "160";
            return separation > 16 ? "80+80" : "unknown";
        case 2: return (primary_in_80 || offset == 10 || offset == 14) && !phy->center1 ? "160" : "unknown";
        case 3: return primary_in_80 && phy->center1 && separation > 16 ? "80+80" : "unknown";
        default: return "unknown";
        }
    }
    unsigned secondary = phy->ht_operation & 3u;
    if (secondary == 2)
        return "unknown";
    return (phy->ht_operation & 4u) && secondary ? "40" : "20";
}

bool ax210_decode_beacon(ax210_fw_span_t payload, uint32_t channels, ax210_beacon_t *beacon)
{
    const size_t fixed = 36; // 24-byte management header plus 12-byte beacon fields.
    size_t pad;
    ax210_fw_span_t mpdu = decode_mpdu(payload, 12, &pad);
    if (mpdu.data == NULL)
        return false;
    const uint8_t *desc = payload.data;
    uint8_t channel = desc[42];
    if (!(channels & ax210_channel_bit(channel)))
        return false;

    const uint8_t *frame = mpdu.data;
    if (frame[0] != 0x80 || (frame[1] & 0xc7u) != 0 || (frame[16] & 1u) != 0 ||
        (frame[22] & 0x0fu) != 0)
        return false; // Unprotected infrastructure beacon with a unicast BSSID.
    unsigned bssid_nonzero = 0;
    for (size_t i = 0; i < 6; ++i)
        bssid_nonzero |= frame[16 + i];
    if (bssid_nonzero == 0)
        return false;

    if ((read16(frame + pad + 34) & 3u) != 1u)
        return false;
    size_t length = mpdu.length - pad;
    int energy_a = desc[40] ? -(int)desc[40] : -256;
    int energy_b = desc[41] ? -(int)desc[41] : -256;
    ax210_beacon_t result = {
        .channel = channel, .signal_dbm = energy_a > energy_b ? energy_a : energy_b,
        .privacy = (read16(frame + pad + 34) & 0x10u) != 0,
        .beacon_interval = read16(frame + pad + 32), .capabilities = read16(frame + pad + 34),
    };
    memcpy(&result.arrival_gp2, desc + 44, sizeof(result.arrival_gp2));
    memcpy(&result.tsf, frame + pad + 24, sizeof(result.tsf));
    memcpy(result.bssid, frame + 16, sizeof(result.bssid));
    bool ssid_seen = false, rates_seen = false, extended_rates_seen = false;
    for (size_t cursor = fixed; cursor < length;) {
        if (length - cursor < 2)
            return false;
        const uint8_t *ie = frame + pad + cursor;
        size_t n = ie[1];
        if (n > length - cursor - 2)
            return false;
        if (ie[0] == 0) {
            if (ssid_seen || n > sizeof(result.ssid))
                return false;
            ssid_seen = true;
            result.ssid_length = n;
            memcpy(result.ssid, ie + 2, n);
        } else if (ie[0] == 1) {
            if (rates_seen || n == 0 || n > 8)
                return false;
            rates_seen = true;
            decode_rates(&result, ie + 2, n);
        } else if (ie[0] == 50) {
            if (extended_rates_seen || n == 0)
                return false;
            extended_rates_seen = true;
            decode_rates(&result, ie + 2, n);
        } else if ((ie[0] == 37 && n == 3) || (ie[0] == 60 && n == 4)) {
            // CSA and Extended CSA carry the new primary channel before the count.
            const uint8_t *announcement = ie + 2;
            result.channel_switch |= announcement[n - 2] != channel;
        } else if (ie[0] == 5 && n >= 4) {
            result.dtim_count = ie[2];
            result.dtim_period = ie[3];
        } else if (ie[0] == 48) {
            if (result.rsn)
                return false;
            result.rsn = true;
            decode_rsn(&result, (ax210_fw_span_t){ ie + 2, n });
            if (result.rsn_valid) {
                result.rsne_length = n + 2;
                memcpy(result.rsne, ie, result.rsne_length);
            }
        } else {
            decode_phy_ie(&result.phy, ie[0], ie + 2, n);
        }
        cursor += n + 2;
    }
    if (!ssid_seen)
        return false;
    if (!rates_seen)
        result.legacy_rates = result.basic_rates = 0;
    if (channel > AX210_CHANNEL_2G_COUNT) {
        result.unsupported_basic_rate |= (result.basic_rates & 15u) != 0;
        result.legacy_rates &= 0xff0u;
        result.basic_rates &= 0xff0u;
        // The ERP preamble and slot capability bits apply on 2.4 GHz.
        result.capabilities &= ~((1u << 5) | (1u << 10));
    }
    *beacon = result;
    return true;
}

static const uint8_t *station_reply(ax210_fw_span_t payload, const ax210_beacon_t *peer,
                                    const uint8_t station[6], uint8_t subtype)
{
    size_t pad;
    ax210_fw_span_t mpdu = decode_mpdu(payload, 6, &pad);
    if (mpdu.data == NULL || payload.data[42] != peer->channel)
        return NULL;
    const uint8_t *frame = mpdu.data;
    if (frame[0] != subtype || (frame[1] & 0xc7u) != 0 || (frame[22] & 0x0fu) != 0 ||
        memcmp(frame + 4, station, 6) != 0 || memcmp(frame + 10, peer->bssid, 6) != 0 ||
        memcmp(frame + 16, peer->bssid, 6) != 0)
        return NULL;
    return frame + 24 + pad;
}

bool ax210_decode_auth_reply(ax210_fw_span_t payload, const ax210_beacon_t *peer,
                             const uint8_t station[6], uint16_t *status)
{
    const uint8_t *auth = station_reply(payload, peer, station, 0xb0);
    if (auth == NULL || read16(auth) != 0 || read16(auth + 2) != 2)
        return false;
    *status = read16(auth + 4);
    return true;
}

bool ax210_is_auth_mpdu(ax210_fw_span_t payload)
{
    return payload.length > AX210_MPDU_DESC_BYTES && payload.data[AX210_MPDU_DESC_BYTES] == 0xb0;
}

// Start with one spatial stream. The 5 GHz blocks below are the non-DFS
// bonded channels in our scan set. Each constituent needs local permission.
ax210_station_phy_t ax210_select_phy(const ax210_ap_phy_t *ap, unsigned channel,
                                     unsigned sku, uint32_t allowed40, uint32_t allowed80)
{
    ax210_station_phy_t phy = {0};
    if (!(ap->present & AX210_AP_WMM) || (ap->ac[0].aifsn_acm & 16u))
        return phy;
    phy.qos = true;
    unsigned ht = AX210_AP_HT_CAP | AX210_AP_HT_OP;
    if (!(sku & 4u) || (ap->present & ht) != ht || ap->ht_primary != channel ||
        ap->unsupported_ht_basic || ap->ht_rx_mcs[0] != 0xff)
        return phy;
    phy.mode = 1;
    phy.mcs = 0xff;
    unsigned base = channel >= 149 ? 149 : 36;
    if (channel < base || channel > base + 12 || (channel - base) % 4)
        return phy;
    unsigned slot = (channel - base) / 4;
    unsigned secondary = slot & 1 ? 3 : 1;
    uint32_t pair = ax210_channel_bit(channel) | ax210_channel_bit(base + (slot ^ 1u) * 4);
    if (!(ap->ht_capabilities & 2u) || (ap->ht_operation & 7u) != (4u | secondary) ||
        (allowed40 & pair) != pair)
        return phy;
    phy.width = 1;
    phy.control_position = slot & 1 ? 4 : 0;
    unsigned vht = AX210_AP_VHT_CAP | AX210_AP_VHT_OP;
    uint32_t block = 0;
    for (unsigned i = 0; i < 4; ++i)
        block |= ax210_channel_bit(base + 4 * i);
    if (!(sku & 8u) || (ap->present & vht) != vht || ap->unsupported_vht_basic ||
        (ap->vht_rx_mcs & 3u) == 3 || (ap->vht_tx_mcs & 3u) == 3 ||
        ap->vht_width != 1 || ap->center0 != base + 6 || ap->center1 ||
        (allowed80 & block) != block)
        return phy;
    static const uint8_t positions[] = {1, 0, 4, 5};
    phy.mode = 2;
    phy.width = 2;
    phy.control_position = positions[slot];
    return phy;
}

size_t ax210_encode_assoc_body(const ax210_beacon_t *peer, ax210_station_phy_t phy, uint8_t body[AX210_ASSOC_BODY_MAX])
{
    uint16_t capabilities = 0x11u | (peer->capabilities & ((1u << 5) | (1u << 10)));
    body[0] = capabilities;
    body[1] = capabilities >> 8;
    body[2] = AX210_STATION_LISTEN_INTERVAL;
    body[3] = 0;
    body[4] = 0; // SSID.
    body[5] = peer->ssid_length;
    memcpy(body + 6, peer->ssid, peer->ssid_length);
    uint8_t rates[sizeof(legacy_rates)];
    size_t count = 0;
    for (size_t i = 0; i < sizeof(legacy_rates); ++i)
        if ((peer->legacy_rates & (1u << i)) != 0)
            rates[count++] = legacy_rates[i];
    uint8_t *ie = body + 6 + peer->ssid_length;
    size_t first = count > 8 ? 8 : count;
    *ie++ = 1; // Supported Rates fits up to eight rates.
    *ie++ = first;
    memcpy(ie, rates, first);
    ie += first;
    if (count > first) {
        *ie++ = 50;
        *ie++ = count - first;
        memcpy(ie, rates + first, count - first);
        ie += count - first;
    }
    memcpy(ie, os64_wifi_psk_ccmp_rsn_ie, sizeof(os64_wifi_psk_ccmp_rsn_ie));
    ie += sizeof(os64_wifi_psk_ccmp_rsn_ie);
    if (phy.mode) {
        uint8_t ht[28] = {45, 26, 0, 0, 0, 0xff, [17] = 1};
        ht[2] = phy.width ? 2 : 0;
        ht[4] = phy.ampdu_64k ? 3 : 0; // HT A-MPDU exponent, 2^(13 + exponent) - 1 bytes.
        if (phy.rx_two) {
            ht[2] |= 0x0c; // Disable static spatial multiplexing power save.
            ht[6] = 0xff; // Receive HT MCS 8–15.
            ht[17] = 3; // TX differs from RX, one transmit stream.
        }
        memcpy(ie, ht, sizeof(ht));
        ie += sizeof(ht);
    }
    if (phy.mode == 2) {
        uint8_t vht[] = {191, 12, 0, 0, 0, 0, phy.rx_two ? 0xf0 : 0xfc, 0xff, 0, 0, 0xfc, 0xff, 0, 0};
        if (phy.ampdu_64k) {
            // VHT capability bits 23–25 carry the same exponent.
            vht[4] = 0x80;
            vht[5] = 1;
        }
        memcpy(ie, vht, sizeof(vht));
        ie += sizeof(vht);
    }
    if (phy.qos) {
        const uint8_t wmm[] = {221, 7, 0, 0x50, 0xf2, 2, 0, 1, 0};
        memcpy(ie, wmm, sizeof(wmm));
        ie += sizeof(wmm);
    }
    return ie - body;
}

bool ax210_decode_assoc_reply(ax210_fw_span_t payload, const ax210_beacon_t *peer,
                              const uint8_t station[6], uint16_t *status, uint16_t *aid, ax210_ap_phy_t *phy)
{
    const uint8_t *assoc = station_reply(payload, peer, station, 0x10);
    if (assoc == NULL)
        return false;
    *phy = (ax210_ap_phy_t){0};
    const uint8_t *end = payload.data + AX210_MPDU_DESC_BYTES + read16(payload.data);
    for (const uint8_t *ie = assoc + 6; ie < end;) {
        if (end - ie < 2 || end - ie - 2 < ie[1])
            return false;
        decode_phy_ie(phy, ie[0], ie + 2, ie[1]);
        ie += 2 + ie[1];
    }
    *status = read16(assoc + 2);
    *aid = *status == 0 ? read16(assoc + 4) & 0x3fffu : 0;
    return true;
}

bool ax210_peer_ends_rx_ba(ax210_fw_span_t payload, const ax210_beacon_t *peer, const uint8_t station[6])
{
    // DELBA from the originator for our TID-zero receive agreement.
    const uint8_t *a = station_reply(payload, peer, station, 0xd0);
    return a && a[0] == 3 && a[1] == 2 && (read16(a + 2) & 0xf800u) == 0x0800u;
}

bool ax210_decode_addba(ax210_fw_span_t payload, const ax210_beacon_t *peer,
                        const uint8_t station[6], ax210_addba_t *request)
{
    const uint8_t *action = station_reply(payload, peer, station, 0xd0);
    if (!action || action[0] != 3 || action[1] != 0 ||
        payload.data + AX210_MPDU_DESC_BYTES + read16(payload.data) - action < 9)
        return false;
    // The default refusal echoes the dialog token, TID and BA policy.
    request->parameters = read16(action + 3);
    request->start_sequence = read16(action + 7) >> 4;
    memcpy(request->decline, (uint8_t[]){3, 1, action[2], 37, 0, action[3] & 0x3e, 0, 0, 0}, 9);
    return true;
}

bool ax210_decode_eapol_key(ax210_fw_span_t payload, const ax210_beacon_t *peer,
                            const uint8_t station[6], bool *message_one, ax210_fw_span_t *eapol_frame)
{
    static const uint8_t snap[] = { 0xaa, 0xaa, 3, 0, 0, 0, 0x88, 0x8e };
    const size_t eapol_header = 4;
    const size_t key_header = 95;
    size_t pad;
    ax210_fw_span_t mpdu = decode_mpdu(payload, sizeof(snap) + eapol_header + key_header, &pad);
    if (mpdu.data == NULL || payload.data[42] != peer->channel)
        return false;
    const uint8_t *frame = mpdu.data;
    bool qos = frame[0] == 0x88;
    if ((!qos && frame[0] != 0x08) || (frame[1] & 0xc7u) != 2 || (frame[22] & 0x0fu) != 0 ||
        memcmp(frame + 4, station, 6) != 0 || memcmp(frame + 10, peer->bssid, 6) != 0 ||
        memcmp(frame + 16, peer->bssid, 6) != 0)
        return false;
    size_t data_offset = 24 + (qos ? 2 : 0) + pad;
    if (mpdu.length < data_offset + sizeof(snap) + eapol_header + key_header ||
        (qos && (frame[24] & 0x80u) != 0) || memcmp(frame + data_offset, snap, sizeof(snap)) != 0)
        return false;

    const uint8_t *eapol = frame + data_offset + sizeof(snap);
    size_t body_bytes = (size_t)eapol[2] << 8 | eapol[3];
    if (eapol[0] == 0 || eapol[0] > 3 || eapol[1] != 3 || body_bytes < key_header ||
        body_bytes != mpdu.length - data_offset - sizeof(snap) - eapol_header)
        return false;
    const uint8_t *key = eapol + eapol_header;
    size_t key_data_bytes = (size_t)key[93] << 8 | key[94];
    if (key[0] != 2 || key_data_bytes != body_bytes - key_header)
        return false;

    // Message 1 proposes a pairwise key and carries the AP nonce. The
    // receive probe recognizes its shape without authenticating it.
    uint8_t nonce_bits = 0;
    for (size_t i = 13; i < 45; ++i)
        nonce_bits |= key[i];
    *eapol_frame = (ax210_fw_span_t){ eapol, eapol_header + body_bytes };
    *message_one = key[1] == 0 && key[2] == 0x8a && nonce_bits != 0;
    return true;
}

ax210_ccmp_result_t ax210_decode_ccmp_rx(ax210_fw_span_t payload, const ax210_beacon_t *peer,
                         const uint8_t station[6], ax210_ccmp_rx_t *rx)
{
    const uint16_t cipher_mask = 7u << 8;
    const uint16_t ccmp = 2u << 8;
    const uint16_t decrypted = (1u << 11) | (1u << 6);
    size_t pad;
    ax210_fw_span_t mpdu = decode_mpdu(payload, 8, &pad);
    if (mpdu.data == NULL || payload.data[42] != peer->channel)
        return AX210_CCMP_OTHER;

    const uint8_t *frame = mpdu.data;
    bool qos = frame[0] == 0x88;
    bool group = (frame[4] & 1u) != 0;
    size_t header = qos ? 26 : 24;
    if ((!qos && frame[0] != 0x08) || (frame[1] & 0x43u) != 0x42 ||
        memcmp(frame + 10, peer->bssid, 6) != 0 || (!group && memcmp(frame + 4, station, 6) != 0))
        return AX210_CCMP_OTHER;
    rx->group = group;
    rx->retry = (frame[1] & 8u) != 0;
    if ((read16(payload.data + 12) & (cipher_mask | decrypted)) != (ccmp | decrypted))
        return AX210_CCMP_DECRYPT;
    // RX_MPDU v3 supplies one descriptor per hardware-split MSDU. The
    // copied QoS header can still carry the over-the-air aggregate bit.
    bool split = (payload.data[3] & 0x40u) != 0;
    uint8_t index = split ? payload.data[4] & 0x7fu : 0;
    if (split && (!qos || group))
        return AX210_CCMP_FW_AMSDU;
    if ((frame[1] & 0x84u) || (frame[22] & 15u) || (frame[16] & 1u) ||
        mpdu.length < header + 8 + pad + 8)
        return AX210_CCMP_HEADER;
    if (qos && !split && (frame[24] & 0x80u))
        return AX210_CCMP_AIR_AMSDU;

    // Gen3 retains the CCMP header and puts optional padding after it.
    const uint8_t *iv = frame + header;
    if (iv[2] != 0 || (iv[3] & 0x3fu) != 0x20u)
        return AX210_CCMP_HEADER;
    const uint8_t *llc = iv + 8 + pad;
    static const uint8_t snap[] = { 0xaa, 0xaa, 3, 0, 0, 0 };
    if (memcmp(llc, snap, sizeof(snap)) != 0)
        return AX210_CCMP_LLC;
    // Keep the supplicant on the ordinary, unsplit EAPOL path.
    if (split && net_read16(llc + 6) != 0x0800 && net_read16(llc + 6) != 0x0806)
        return AX210_CCMP_FW_AMSDU;
    *rx = (ax210_ccmp_rx_t) {
        .sequence = read16(frame + 22) >> 4,
        .split = split, .subframe = index, .last_subframe = split && (payload.data[4] & 0x80u),
        .ethertype = net_read16(llc + 6),
        .network = { llc + 8, mpdu.length - (size_t)(llc + 8 - frame) },
        .pn = iv[0] | (uint64_t)iv[1] << 8 | (uint64_t)iv[4] << 16 |
              (uint64_t)iv[5] << 24 | (uint64_t)iv[6] << 32 | (uint64_t)iv[7] << 40,
        .tid = qos ? frame[24] & 15u : AX210_RX_TID_COUNT - 1,
        .key_id = iv[3] >> 6, .group = group, .retry = (frame[1] & 8u) != 0,
    };
    memcpy(rx->destination, frame + 4, 6);
    memcpy(rx->source, frame + 16, 6);
    return rx->pn ? AX210_CCMP_OK : AX210_CCMP_HEADER;
}

bool ax210_decode_departure(ax210_fw_span_t payload, const ax210_beacon_t *peer,
                            const uint8_t station[6], uint16_t *reason)
{
    static const uint8_t broadcast[] = { 255, 255, 255, 255, 255, 255 };
    size_t pad;
    ax210_fw_span_t mpdu = decode_mpdu(payload, 2, &pad);
    const uint8_t *frame = mpdu.data;
    if (frame == NULL || payload.data[42] != peer->channel ||
        (frame[0] != 0xa0 && frame[0] != 0xc0) || (frame[1] & 0xc7u) != 0 ||
        (frame[22] & 15u) != 0 || memcmp(frame + 10, peer->bssid, 6) != 0 ||
        memcmp(frame + 16, peer->bssid, 6) != 0 ||
        (memcmp(frame + 4, station, 6) != 0 && memcmp(frame + 4, broadcast, 6) != 0))
        return false;
    *reason = read16(frame + 24 + pad);
    return true;
}

enum { IPV4_HEADER = 20, UDP_HEADER = 8, DHCP_SERVER = 67, DHCP_CLIENT = 68 };

_Static_assert(AX210_DISCOVER_BYTES == IPV4_HEADER + UDP_HEADER + DHCP_PKT_LEN,
               "DHCP discover packet size");

static uint16_t probe_udp_checksum(const uint8_t *ip, const uint8_t *udp, uint16_t length)
{
    const uint8_t pseudo_tail[] = { 0, 17, length >> 8, length };
    uint32_t sum = net_checksum_add(0, ip + 12, 8);
    sum = net_checksum_add(sum, pseudo_tail, sizeof(pseudo_tail));
    return net_checksum_fold(net_checksum_add(sum, udp, length));
}

void ax210_make_discover(uint8_t out[AX210_DISCOVER_BYTES], const uint8_t mac[6], uint32_t xid)
{
    memset(out, 0, IPV4_HEADER + UDP_HEADER);
    out[0] = 0x45;
    out[8] = 64;
    out[9] = 17;
    net_write16(out + 2, AX210_DISCOVER_BYTES);
    net_write16(out + 6, 0x4000);
    net_write32(out + 16, UINT32_MAX);
    net_write16(out + 10, net_checksum(out, IPV4_HEADER));
    uint8_t *udp = out + IPV4_HEADER;
    net_write16(udp, DHCP_CLIENT);
    net_write16(udp + 2, DHCP_SERVER);
    net_write16(udp + 4, UDP_HEADER + DHCP_PKT_LEN);
    dhcp_build_question(udp + UDP_HEADER, mac, xid, DHCP_MSG_DISCOVER, false);
    uint16_t checksum = probe_udp_checksum(out, udp, UDP_HEADER + DHCP_PKT_LEN);
    net_write16(udp + 6, checksum ? checksum : UINT16_MAX);
}

bool ax210_match_offer(ax210_fw_span_t packet, const uint8_t station[6], uint32_t xid)
{
    const uint8_t *ip = packet.data;
    if (packet.length < IPV4_HEADER || (ip[0] >> 4) != 4 || ip[9] != 17 ||
        (net_read16(ip + 6) & 0xbfffu) != 0)
        return false;
    unsigned header = (ip[0] & 0x0fu) * 4;
    unsigned length = net_read16(ip + 2);
    if (header < IPV4_HEADER || length > packet.length ||
        length < header + UDP_HEADER + BOOTP_OPTIONS || net_checksum(ip, header) != 0)
        return false;
    const uint8_t *udp = ip + header;
    uint16_t udp_length = net_read16(udp + 4);
    if (net_read16(udp) != DHCP_SERVER || net_read16(udp + 2) != DHCP_CLIENT ||
        udp_length != length - header ||
        (net_read16(udp + 6) != 0 && probe_udp_checksum(ip, udp, udp_length) != 0))
        return false;
    const uint8_t *bootp = udp + UDP_HEADER;
    uint32_t offered = net_read32(bootp + BOOTP_YIADDR);
    uint32_t destination = net_read32(ip + 16);
    if (bootp[0] != 2 || bootp[1] != 1 || bootp[2] != 6 || !offered ||
        (destination != offered && destination != UINT32_MAX) ||
        net_read32(bootp + BOOTP_XID) != xid || net_read32(bootp + BOOTP_COOKIE) != DHCP_MAGIC_COOKIE ||
        memcmp(bootp + BOOTP_CHADDR, station, 6) != 0)
        return false;
    uint8_t bytes;
    unsigned bootp_length = udp_length - UDP_HEADER;
    const uint8_t *type = dhcp_find_option(bootp, bootp_length, DHCP_OPT_MSG_TYPE, &bytes);
    if (type == NULL || bytes != 1 || type[0] != DHCP_MSG_OFFER)
        return false;
    const uint8_t *server = dhcp_find_option(bootp, bootp_length, DHCP_OPT_SERVER_ID, &bytes);
    return server != NULL && bytes == 4 && net_read32(server) != 0;
}

bool ax210_scan_complete(ax210_fw_span_t payload, uint32_t uid, uint8_t *status)
{
    uint32_t reported_uid;
    if (payload.length != 16)
        return false;
    memcpy(&reported_uid, payload.data, sizeof(reported_uid));
    if (reported_uid != uid)
        return false;
    *status = payload.data[6];
    return true;
}
