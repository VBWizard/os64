#ifndef AX210_SCAN_H
#define AX210_SCAN_H

#include "driver/net/ax210_boot.h"
#include "driver/net/ax210.h"
#include "os64/wifi_station.h"

#define AX210_SCAN_REQUEST_BYTES 1940u
#define AX210_SCAN_RESULT_MAX 24u
#define AX210_ASSOC_BODY_MAX (4u + 2u + AX210_SSID_MAX + 16u + 22u + 9u + 28u + 14u)
#define AX210_STATION_LISTEN_INTERVAL 10u

// Advertised by the AP. Association, local RF capabilities and the country
// profile determine which of these settings a station may actually use.
enum {
    AX210_AP_WMM = 1, AX210_AP_HT_CAP = 2, AX210_AP_HT_OP = 4,
    AX210_AP_VHT_CAP = 8, AX210_AP_VHT_OP = 16,
};

typedef struct {
    uint8_t present, invalid;
    bool unsupported_ht_basic, unsupported_vht_basic;
    uint8_t ht_primary, ht_operation, ht_protection, ht_rx_mcs[2];
    uint16_t ht_capabilities, vht_rx_mcs, vht_tx_mcs, vht_basic_mcs;
    uint8_t vht_width, center0, center1;
    struct {
        uint8_t aifsn_acm, ecw;
        uint16_t txop;
    } ac[4]; // Indexed by WMM access category (BE, BK, VI, VO).
} ax210_ap_phy_t;

typedef struct {
    uint8_t bssid[6], channel, ssid_length, ssid[AX210_SSID_MAX], dtim_period, dtim_count;
    uint8_t rsne[OS64_WIFI_RSNE_MAX];
    uint16_t rsne_length;
    uint32_t arrival_gp2;
    uint64_t tsf;
    int16_t signal_dbm;
    uint16_t legacy_rates, basic_rates, beacon_interval, capabilities;
    bool privacy, rsn, rsn_valid, wpa2_psk_ccmp, pmf_capable, pmf_required;
    bool unsupported_basic_rate, channel_switch;
    ax210_ap_phy_t phy;
} ax210_beacon_t;

// One AP discovery pass, using the command page following the boot DMA area.
bool ax210_gen3_passive_scan(ax210_boot_dma_t *dma, uint64_t control_phys,
                             uint8_t index, uint32_t channels, uint32_t uid);
bool ax210_decode_beacon(ax210_fw_span_t payload, uint32_t channels, ax210_beacon_t *beacon);
const char *ax210_ap_width(const ax210_beacon_t *ap);
bool ax210_decode_auth_reply(ax210_fw_span_t payload, const ax210_beacon_t *peer,
                             const uint8_t station[6], uint16_t *status);
bool ax210_is_auth_mpdu(ax210_fw_span_t payload);
typedef struct {
    bool qos, rx_two, ampdu_64k;
    uint8_t mode, width, control_position, mcs;
} ax210_station_phy_t;

ax210_station_phy_t ax210_select_phy(const ax210_ap_phy_t *ap, unsigned channel,
                                     unsigned sku, uint32_t allowed40, uint32_t allowed80);
size_t ax210_encode_assoc_body(const ax210_beacon_t *peer, ax210_station_phy_t phy, uint8_t body[AX210_ASSOC_BODY_MAX]);
bool ax210_decode_assoc_reply(ax210_fw_span_t payload, const ax210_beacon_t *peer,
                              const uint8_t station[6], uint16_t *status, uint16_t *aid, ax210_ap_phy_t *phy);
typedef struct {
    uint8_t decline[9];
    uint16_t parameters, start_sequence;
} ax210_addba_t;

bool ax210_peer_ends_rx_ba(ax210_fw_span_t payload, const ax210_beacon_t *peer, const uint8_t station[6]);
bool ax210_decode_addba(ax210_fw_span_t payload, const ax210_beacon_t *peer,
                        const uint8_t station[6], ax210_addba_t *request);
bool ax210_decode_eapol_key(ax210_fw_span_t payload, const ax210_beacon_t *peer,
                            const uint8_t station[6], bool *message_one, ax210_fw_span_t *eapol_frame);
#define AX210_RX_TID_COUNT 17u  // 16 QoS TIDs and the non-QoS data sequence.

typedef struct {
    uint64_t pn;
    ax210_fw_span_t network;
    uint8_t destination[6], source[6];
    uint16_t ethertype, sequence;
    uint8_t key_id, tid, subframe; // The first split descriptor and ordinary data both have index 0.
    bool group, retry, split, last_subframe;
} ax210_ccmp_rx_t;

typedef enum {
    AX210_CCMP_OTHER, AX210_CCMP_DECRYPT, AX210_CCMP_FW_AMSDU, AX210_CCMP_AIR_AMSDU,
    AX210_CCMP_HEADER, AX210_CCMP_LLC, AX210_CCMP_OK,
} ax210_ccmp_result_t;

ax210_ccmp_result_t ax210_decode_ccmp_rx(ax210_fw_span_t payload, const ax210_beacon_t *peer,
                         const uint8_t station[6], ax210_ccmp_rx_t *frame);
#define AX210_DISCOVER_BYTES 328u
void ax210_make_discover(uint8_t out[AX210_DISCOVER_BYTES], const uint8_t mac[6],
                         uint32_t xid);
bool ax210_match_offer(ax210_fw_span_t packet, const uint8_t station[6], uint32_t xid);
bool ax210_decode_departure(ax210_fw_span_t payload, const ax210_beacon_t *peer,
                            const uint8_t station[6], uint16_t *reason);
bool ax210_scan_complete(ax210_fw_span_t payload, uint32_t uid, uint8_t *status);

#endif
