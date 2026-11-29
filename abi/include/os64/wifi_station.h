#ifndef OS64_ABI_WIFI_STATION_H
#define OS64_ABI_WIFI_STATION_H

#include <stdint.h>

#define OS64_WIFI_SSID_MAX 32u
#define OS64_WIFI_RSNE_MAX 257u
#define OS64_WIFI_EAPOL_MAX 1024u
#define OS64_WIFI_REPLY_MAX 121u
#define OS64_WIFI_CCMP_KEY_BYTES 16u
#define OS64_WIFI_CCMP_PN_BYTES 6u

enum {
    OS64_WIFI_START,
    OS64_WIFI_READ,
    OS64_WIFI_SEND,
    OS64_WIFI_COMMIT_KEYS,
};

enum {
    OS64_WIFI_ASSOCIATED = 1,
    OS64_WIFI_EAPOL,
    OS64_WIFI_ENDED,
    OS64_WIFI_EXCHANGED,
    OS64_WIFI_ASSOCIATED_KEYS,
    OS64_WIFI_KEYS_VERIFIED,
};

typedef struct {
    uint64_t generation;
    uint16_t kind, length;
    uint16_t ssid_length;
    uint8_t station[6], bssid[6], ssid[OS64_WIFI_SSID_MAX];
    uint8_t data[OS64_WIFI_EAPOL_MAX], reserved[6];
} os64_wifi_event_t;

typedef struct {
    uint64_t generation;
    uint16_t length;
    uint8_t data[OS64_WIFI_REPLY_MAX], reserved[5];
} os64_wifi_reply_t;

// Key material accompanies the reply that commits a pairwise or group exchange.
typedef struct {
    uint8_t pairwise[OS64_WIFI_CCMP_KEY_BYTES], group[OS64_WIFI_CCMP_KEY_BYTES];
    uint8_t group_rsc[OS64_WIFI_CCMP_PN_BYTES], group_id, reserved;
} os64_wifi_keys_t;

typedef struct {
    os64_wifi_reply_t reply;
    os64_wifi_keys_t keys;
} os64_wifi_commit_t;

#endif
