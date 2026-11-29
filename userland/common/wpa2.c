#include "wpa2.h"

#include <bearssl_block.h>
#include <bearssl_hmac.h>
#include <os64/wifi_rsn.h>
#include <os64/str.h>

enum {
    EAPOL_HEADER = 4,
    EAPOL_KEY = 3,
    RSN_DESCRIPTOR = 2,
    KEY_FIXED = 95,
    KEY_INFO = 1,
    KEY_LENGTH = 3,
    KEY_REPLAY = 5,
    KEY_NONCE = 13,
    KEY_RSC = 61,
    KEY_MIC = 77,
    KEY_DATA_LENGTH = 93,
    MESSAGE_1 = 0x008a,
    MESSAGE_2 = 0x010a,
    MESSAGE_3 = 0x13ca,
    MESSAGE_4 = 0x030a,
    GROUP_MESSAGE_1 = 0x1382,
    GROUP_MESSAGE_2 = 0x0302,
};

_Static_assert(WPA2_MAX_REPLY == EAPOL_HEADER + KEY_FIXED + sizeof(os64_wifi_psk_ccmp_rsn_ie),
               "buffer sized for message 2");

static void wipe(void *buffer, size_t length)
{
    volatile uint8_t *bytes = buffer;
    while (length-- != 0)
        *bytes++ = 0;
}

static bool same_bytes(const uint8_t *a, const uint8_t *b, size_t length)
{
    unsigned different = 0;
    for (size_t i = 0; i < length; ++i)
        different |= a[i] ^ b[i];
    return different == 0;
}

static uint16_t read_be16(const uint8_t *bytes)
{
    return (uint16_t)bytes[0] << 8 | bytes[1];
}

static void write_be16(uint8_t *bytes, uint16_t value)
{
    bytes[0] = value >> 8;
    bytes[1] = value;
}

static uint64_t replay_value(const uint8_t bytes[8])
{
    uint64_t value = 0;
    for (size_t i = 0; i < 8; ++i)
        value = value << 8 | bytes[i];
    return value;
}

static void derive_pmk(uint8_t pmk[32], const uint8_t *passphrase, size_t passphrase_len,
                       const uint8_t *ssid, size_t ssid_len)
{
    br_hmac_key_context key;
    br_hmac_context hmac;
    uint8_t digest[br_sha1_SIZE], block[br_sha1_SIZE];
    br_hmac_key_init(&key, &br_sha1_vtable, passphrase, passphrase_len);
    // WPA2-Personal uses PBKDF2-HMAC-SHA1 with 4096 rounds and the SSID as salt.
    for (unsigned i = 1; i <= 2; ++i) {
        const uint8_t count[4] = { 0, 0, 0, i };
        br_hmac_init(&hmac, &key, 0);
        br_hmac_update(&hmac, ssid, ssid_len);
        br_hmac_update(&hmac, count, sizeof(count));
        br_hmac_out(&hmac, digest);
        os64_memcpy(block, digest, sizeof(block));
        for (unsigned round = 1; round < 4096; ++round) {
            br_hmac_init(&hmac, &key, 0);
            br_hmac_update(&hmac, digest, sizeof(digest));
            br_hmac_out(&hmac, digest);
            for (size_t j = 0; j < sizeof(block); ++j)
                block[j] ^= digest[j];
        }
        os64_memcpy(pmk + (i - 1) * sizeof(block), block, i == 1 ? sizeof(block) : 32 - sizeof(block));
    }
    wipe(&key, sizeof(key));
    wipe(&hmac, sizeof(hmac));
    wipe(digest, sizeof(digest));
    wipe(block, sizeof(block));
}

static void sorted_pair(uint8_t *out, const uint8_t *a, const uint8_t *b, size_t length)
{
    bool a_first = os64_memcmp(a, b, length) < 0;
    os64_memcpy(out, a_first ? a : b, length);
    os64_memcpy(out + length, a_first ? b : a, length);
}

static void derive_ptk(wpa2_session_t *session)
{
    static const char label[] = "Pairwise key expansion";
    uint8_t context[12 + 2 * WPA2_NONCE_BYTES];
    sorted_pair(context, session->station, session->ap, 6);
    sorted_pair(context + 12, session->snonce, session->anonce, WPA2_NONCE_BYTES);
    br_hmac_key_context key;
    br_hmac_context hmac;
    uint8_t digest[br_sha1_SIZE];
    br_hmac_key_init(&key, &br_sha1_vtable, session->pmk, sizeof(session->pmk));
    for (uint8_t i = 0; i < 3; ++i) {
        br_hmac_init(&hmac, &key, 0);
        br_hmac_update(&hmac, label, sizeof(label)); // Label followed by NUL.
        br_hmac_update(&hmac, context, sizeof(context));
        br_hmac_update(&hmac, &i, 1);
        br_hmac_out(&hmac, digest);
        os64_memcpy(session->ptk + i * sizeof(digest), digest, i < 2 ? sizeof(digest) : WPA2_KEY_BYTES * 3 - 2 * sizeof(digest));
    }
    wipe(&key, sizeof(key));
    wipe(&hmac, sizeof(hmac));
    wipe(digest, sizeof(digest));
    wipe(context, sizeof(context));
    wipe(session->pmk, sizeof(session->pmk));
}

static void make_mic(const uint8_t kck[WPA2_KEY_BYTES], const uint8_t *frame, size_t length,
                     uint8_t mic[WPA2_KEY_BYTES])
{
    static const uint8_t zeros[WPA2_KEY_BYTES];
    const size_t mic_offset = EAPOL_HEADER + KEY_MIC;
    br_hmac_key_context key;
    br_hmac_context hmac;
    br_hmac_key_init(&key, &br_sha1_vtable, kck, WPA2_KEY_BYTES);
    br_hmac_init(&hmac, &key, WPA2_KEY_BYTES);
    br_hmac_update(&hmac, frame, mic_offset);
    br_hmac_update(&hmac, zeros, sizeof(zeros));
    br_hmac_update(&hmac, frame + mic_offset + sizeof(zeros), length - mic_offset - sizeof(zeros));
    br_hmac_out(&hmac, mic);
    wipe(&key, sizeof(key));
    wipe(&hmac, sizeof(hmac));
}

static void make_reply(const wpa2_session_t *session, const uint8_t *frame, uint16_t response,
                       wpa2_action_t *action)
{
    bool message_two = response == MESSAGE_2;
    size_t data_len = message_two ? sizeof(os64_wifi_psk_ccmp_rsn_ie) : 0;
    action->length = EAPOL_HEADER + KEY_FIXED + data_len;
    uint8_t *reply = action->frame;
    reply[0] = frame[0];
    reply[1] = EAPOL_KEY;
    write_be16(reply + 2, KEY_FIXED + data_len);
    uint8_t *key = reply + EAPOL_HEADER;
    key[0] = RSN_DESCRIPTOR;
    write_be16(key + KEY_INFO, response);
    os64_memcpy(key + KEY_REPLAY, frame + EAPOL_HEADER + KEY_REPLAY, 8);
    write_be16(key + KEY_DATA_LENGTH, data_len);
    if (message_two) {
        os64_memcpy(key + KEY_NONCE, session->snonce, WPA2_NONCE_BYTES);
        os64_memcpy(key + KEY_FIXED, os64_wifi_psk_ccmp_rsn_ie, data_len);
    }
    make_mic(session->ptk, reply, action->length, key + KEY_MIC);
}

// RFC 3394 unwrap. A zero CBC IV gives the single-block AES inverse.
static bool unwrap_key_data(const uint8_t kek[WPA2_KEY_BYTES], const uint8_t *data,
                            size_t length, uint8_t *plain)
{
    static const uint8_t expected_iv[8] = { 0xa6, 0xa6, 0xa6, 0xa6, 0xa6, 0xa6, 0xa6, 0xa6 };
    if (length < 24 || length % 8 != 0)
        return false;
    size_t blocks = length / 8 - 1;
    uint8_t a[8], block[16], iv[16];
    os64_memcpy(a, data, sizeof(a));
    os64_memcpy(plain, data + 8, length - 8);
    br_aes_ct64_cbcdec_keys aes;
    br_aes_ct64_cbcdec_init(&aes, kek, WPA2_KEY_BYTES);
    for (size_t round = 6; round-- > 0;) {
        for (size_t i = blocks; i-- > 0;) {
            uint64_t step = round * blocks + i + 1;
            for (size_t j = 0; j < 8; ++j)
                block[j] = a[j] ^ (uint8_t)(step >> (8 * (7 - j)));
            os64_memcpy(block + 8, plain + 8 * i, 8);
            os64_memset(iv, 0, sizeof(iv));
            br_aes_ct64_cbcdec_run(&aes, iv, block, sizeof(block));
            os64_memcpy(a, block, 8);
            os64_memcpy(plain + 8 * i, block + 8, 8);
        }
    }
    bool good = same_bytes(a, expected_iv, sizeof(a));
    wipe(a, sizeof(a));
    wipe(block, sizeof(block));
    wipe(iv, sizeof(iv));
    wipe(&aes, sizeof(aes));
    return good;
}

static bool get_group_key(const wpa2_session_t *session, const uint8_t *data, size_t length,
                          wpa2_keys_t *keys, bool require_rsn)
{
    static const uint8_t gtk_type[] = { 0, 0x0f, 0xac, 1 };
    bool rsn = false, gtk = false;
    while (length != 0) {
        // The encrypted stream may end with a vendor padding marker and zeros.
        if (data[0] == 221 && (length == 1 || data[1] == 0)) {
            for (size_t i = 1; i < length; ++i)
                if (data[i] != 0)
                    return false;
            break;
        }
        if (length < 2 || data[1] > length - 2)
            return false;
        size_t ie_len = (size_t)data[1] + 2;
        if (data[0] == 48) {
            if (rsn || ie_len != session->ap_rsn_len || os64_memcmp(data, session->ap_rsn, ie_len) != 0)
                return false;
            rsn = true;
        } else if (data[0] == 221 && ie_len >= 6 && os64_memcmp(data + 2, gtk_type, sizeof(gtk_type)) == 0) {
            if (gtk || ie_len != 8 + WPA2_KEY_BYTES || (data[6] & 0xf8u) != 0 || data[7] != 0)
                return false;
            keys->group_id = data[6] & 3u;
            os64_memcpy(keys->group, data + 8, sizeof(keys->group));
            gtk = true;
        }
        data += ie_len;
        length -= ie_len;
    }
    return gtk && (rsn || !require_rsn);
}

static wpa2_result_t process_message_one(wpa2_session_t *session, const uint8_t *frame,
                                         uint64_t replay, wpa2_action_t *action)
{
    static const uint8_t zero_nonce[WPA2_NONCE_BYTES];
    const uint8_t *nonce = frame + EAPOL_HEADER + KEY_NONCE;
    if (session->state == WPA2_KEYS_EMITTED || same_bytes(nonce, zero_nonce, sizeof(zero_nonce)) ||
        same_bytes(nonce, session->snonce, WPA2_NONCE_BYTES))
        return WPA2_IGNORE;
    if (session->state == WPA2_WAIT_MESSAGE_3 &&
        (replay < session->replay || !same_bytes(nonce, session->anonce, WPA2_NONCE_BYTES)))
        return WPA2_IGNORE;
    if (session->state == WPA2_WAIT_MESSAGE_1) {
        os64_memcpy(session->anonce, nonce, WPA2_NONCE_BYTES);
        derive_ptk(session);
        session->state = WPA2_WAIT_MESSAGE_3;
    }
    session->replay = replay;
    make_reply(session, frame, MESSAGE_2, action);
    return WPA2_SEND_MESSAGE_2;
}

static wpa2_result_t process_authenticated_key(wpa2_session_t *session, const uint8_t *frame,
                                           size_t length, uint64_t replay, wpa2_action_t *action)
{
    const uint8_t *key = frame + EAPOL_HEADER;
    bool group_update = read_be16(key + KEY_INFO) == GROUP_MESSAGE_1;
    bool repeat = session->state == WPA2_KEYS_EMITTED;
    if ((group_update && !repeat) || session->state == WPA2_WAIT_MESSAGE_1 || replay < session->replay ||
        (!repeat && replay == session->replay) || read_be16(key + KEY_LENGTH) != WPA2_KEY_BYTES ||
        (!group_update && !same_bytes(key + KEY_NONCE, session->anonce, WPA2_NONCE_BYTES)))
        return WPA2_IGNORE;
    uint8_t mic[WPA2_KEY_BYTES];
    make_mic(session->ptk, frame, length, mic);
    bool mic_ok = same_bytes(mic, key + KEY_MIC, sizeof(mic));
    wipe(mic, sizeof(mic));
    if (!mic_ok)
        return WPA2_IGNORE;

    uint8_t plain[WPA2_MAX_EAPOL - EAPOL_HEADER - KEY_FIXED - 8];
    size_t data_len = length - EAPOL_HEADER - KEY_FIXED;
    wpa2_keys_t keys = {0};
    bool valid = unwrap_key_data(session->ptk + WPA2_KEY_BYTES, key + KEY_FIXED, data_len, plain) &&
                 get_group_key(session, plain, data_len - 8, &keys, !group_update);
    wipe(plain, sizeof(plain));
    if (valid && group_update) {
        bool duplicate = false, reused = false;
        for (unsigned id = 0; id < 4; ++id) {
            if ((session->installed_groups & (1u << id)) &&
                same_bytes(keys.group, session->group[id], sizeof(keys.group))) {
                duplicate = id == keys.group_id;
                reused = id != keys.group_id;
                break;
            }
        }
        // A retransmission may advance EAPOL replay, but cannot lower the
        // firmware or host CCMP packet-number floor by reinstalling a GTK.
        if ((replay > session->replay || (duplicate && session->group_updated)) &&
            !reused) {
            session->replay = replay;
            session->group_updated = true;
            make_reply(session, frame, GROUP_MESSAGE_2, action);
            if (!duplicate) {
                os64_memcpy(keys.group_rsc, key + KEY_RSC, sizeof(keys.group_rsc));
                action->keys = keys;
                os64_memcpy(session->group[keys.group_id], keys.group, sizeof(keys.group));
                session->installed_groups |= 1u << keys.group_id;
                session->group_id = keys.group_id;
            }
            wipe(&keys, sizeof(keys));
            return duplicate ? WPA2_RESEND_GROUP_REPLY : WPA2_INSTALL_GROUP;
        }
        valid = false;
    }
    if (repeat && valid)
        valid = !session->group_updated && keys.group_id == session->group_id &&
                same_bytes(keys.group, session->group[keys.group_id], sizeof(keys.group));
    wpa2_result_t result = WPA2_IGNORE;
    if (valid) {
        session->replay = replay;
        make_reply(session, frame, MESSAGE_4, action);
        if (repeat) {
            result = WPA2_RESEND_MESSAGE_4;
        } else {
            os64_memcpy(keys.pairwise, session->ptk + 2 * WPA2_KEY_BYTES, sizeof(keys.pairwise));
            os64_memcpy(keys.group_rsc, key + KEY_RSC, sizeof(keys.group_rsc));
            action->keys = keys;
            os64_memcpy(session->group[keys.group_id], keys.group, sizeof(keys.group));
            session->installed_groups |= 1u << keys.group_id;
            session->group_id = keys.group_id;
            wipe(session->ptk + 2 * WPA2_KEY_BYTES, WPA2_KEY_BYTES);
            session->state = WPA2_KEYS_EMITTED;
            result = WPA2_SEND_MESSAGE_4_WITH_KEYS;
        }
    }
    wipe(&keys, sizeof(keys));
    return result;
}

bool wpa2_start(wpa2_session_t *session, const uint8_t *ssid, size_t ssid_len,
                const uint8_t *passphrase, size_t passphrase_len,
                const uint8_t ap[6], const uint8_t station[6],
                const uint8_t snonce[WPA2_NONCE_BYTES], const uint8_t *ap_rsn, size_t ap_rsn_len)
{
    wpa2_clear(session);
    if (ssid_len == 0 || ssid_len > 32 || passphrase_len < 8 || passphrase_len > 63)
        return false;
    for (size_t i = 0; i < passphrase_len; ++i)
        if (passphrase[i] < ' ' || passphrase[i] > '~')
            return false;
    uint8_t pmk[32];
    derive_pmk(pmk, passphrase, passphrase_len, ssid, ssid_len);
    bool started = wpa2_start_pmk(session, pmk, ap, station, snonce, ap_rsn, ap_rsn_len);
    wipe(pmk, sizeof(pmk));
    return started;
}

bool wpa2_start_pmk(wpa2_session_t *session, const uint8_t pmk[32],
                    const uint8_t ap[6], const uint8_t station[6], const uint8_t snonce[WPA2_NONCE_BYTES],
                    const uint8_t *ap_rsn, size_t ap_rsn_len)
{
    static const uint8_t zero_nonce[WPA2_NONCE_BYTES];
    wpa2_clear(session);
    if ((ap[0] & 1u) != 0 || (station[0] & 1u) != 0 || os64_memcmp(ap, station, 6) == 0 ||
        same_bytes(snonce, zero_nonce, sizeof(zero_nonce)) || ap_rsn_len < 4 || ap_rsn_len > sizeof(session->ap_rsn) ||
        ap_rsn[0] != 48 || (size_t)ap_rsn[1] + 2 != ap_rsn_len || ap_rsn[2] != 1 || ap_rsn[3] != 0)
        return false;
    os64_memcpy(session->pmk, pmk, sizeof(session->pmk));
    os64_memcpy(session->ap, ap, 6);
    os64_memcpy(session->station, station, 6);
    os64_memcpy(session->snonce, snonce, WPA2_NONCE_BYTES);
    os64_memcpy(session->ap_rsn, ap_rsn, ap_rsn_len);
    session->ap_rsn_len = ap_rsn_len;
    session->state = WPA2_WAIT_MESSAGE_1;
    return true;
}

wpa2_result_t wpa2_receive(wpa2_session_t *session, const uint8_t *frame,
                          size_t length, wpa2_action_t *action)
{
    wpa2_clear_action(action);
    if (session->state == WPA2_INACTIVE || length < EAPOL_HEADER + KEY_FIXED || length > WPA2_MAX_EAPOL ||
        frame[0] == 0 || frame[0] > 3 || frame[1] != EAPOL_KEY || read_be16(frame + 2) != length - EAPOL_HEADER)
        return WPA2_IGNORE;
    const uint8_t *key = frame + EAPOL_HEADER;
    if (key[0] != RSN_DESCRIPTOR || read_be16(key + KEY_DATA_LENGTH) != length - EAPOL_HEADER - KEY_FIXED)
        return WPA2_IGNORE;
    uint64_t replay = replay_value(key + KEY_REPLAY);
    switch (read_be16(key + KEY_INFO)) {
    case MESSAGE_1:
        return process_message_one(session, frame, replay, action);
    case MESSAGE_3:
    case GROUP_MESSAGE_1: // WPA2 group-key message 1, HMAC-SHA1 and wrapped GTK.
        return process_authenticated_key(session, frame, length, replay, action);
    default:
        return WPA2_IGNORE;
    }
}

void wpa2_clear(wpa2_session_t *session)
{
    wipe(session, sizeof(*session));
}

void wpa2_clear_action(wpa2_action_t *action)
{
    wipe(action, sizeof(*action));
}
