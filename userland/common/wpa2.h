#ifndef OS64_WIFID_WPA2_H
#define OS64_WIFID_WPA2_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define WPA2_NONCE_BYTES 32u
#define WPA2_KEY_BYTES 16u
#define WPA2_MAX_RSN_IE 257u
#define WPA2_MAX_EAPOL 1024u
#define WPA2_MAX_REPLY 121u

typedef struct {
    uint8_t pairwise[WPA2_KEY_BYTES];
    uint8_t group[WPA2_KEY_BYTES];
    uint8_t group_id;
    uint8_t group_rsc[6];
} wpa2_keys_t;

typedef enum {
    WPA2_INACTIVE,
    WPA2_WAIT_MESSAGE_1,
    WPA2_WAIT_MESSAGE_3,
    WPA2_KEYS_EMITTED,
} wpa2_state_t;

typedef struct {
    wpa2_state_t state;
    uint8_t ap[6], station[6];
    uint8_t pmk[32], ptk[48], snonce[WPA2_NONCE_BYTES], anonce[WPA2_NONCE_BYTES];
    uint8_t ap_rsn[WPA2_MAX_RSN_IE];
    size_t ap_rsn_len;
    uint64_t replay;
    bool group_updated;
    uint8_t group[4][WPA2_KEY_BYTES], group_id, installed_groups;
} wpa2_session_t;

typedef enum {
    WPA2_IGNORE,
    WPA2_SEND_MESSAGE_2,
    WPA2_SEND_MESSAGE_4_WITH_KEYS,
    WPA2_RESEND_MESSAGE_4,
    WPA2_INSTALL_GROUP,
    WPA2_RESEND_GROUP_REPLY,
} wpa2_result_t;

typedef struct {
    uint8_t frame[WPA2_MAX_REPLY];
    size_t length;
    wpa2_keys_t keys;
} wpa2_action_t;

/* One session per association. The caller supplies a fresh nonce from OS
 * entropy and the selected AP's complete beacon RSNE. */
bool wpa2_start(wpa2_session_t *session, const uint8_t *ssid, size_t ssid_len,
                const uint8_t *passphrase, size_t passphrase_len,
                const uint8_t ap[6], const uint8_t station[6],
                const uint8_t snonce[WPA2_NONCE_BYTES], const uint8_t *ap_rsn, size_t ap_rsn_len);

bool wpa2_start_pmk(wpa2_session_t *session, const uint8_t pmk[32],
                    const uint8_t ap[6], const uint8_t station[6], const uint8_t snonce[WPA2_NONCE_BYTES],
                    const uint8_t *ap_rsn, size_t ap_rsn_len);

/* Install actions carry fresh keys. Retransmissions carry only a signed reply. */
wpa2_result_t wpa2_receive(wpa2_session_t *session, const uint8_t *frame,
                          size_t length, wpa2_action_t *action);

void wpa2_clear(wpa2_session_t *session);
void wpa2_clear_action(wpa2_action_t *action);

#endif
