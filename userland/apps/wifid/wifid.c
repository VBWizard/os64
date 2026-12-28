#include "../../common/wpa2.h"
#include "os64/io.h"
#include "os64/proc.h"
#include "os64/procfs.h"
#include "os64/syscall.h"
#include "os64/wifi_station.h"
#include "os64/str.h"

_Static_assert(WPA2_MAX_EAPOL == OS64_WIFI_EAPOL_MAX, "EAPOL receive size");
_Static_assert(WPA2_MAX_REPLY == OS64_WIFI_REPLY_MAX, "EAPOL transmit size");
_Static_assert(WPA2_MAX_RSN_IE == OS64_WIFI_RSNE_MAX, "RSNE size");

static void clear(void *buffer, size_t length)
{
    volatile uint8_t *byte = buffer;
    while (length-- != 0)
        *byte++ = 0;
}

static int64_t station(unsigned operation, void *data)
{
    return (int64_t)os64_syscall2(SYSCALL_WIFI_STATION, operation, (uintptr_t)data);
}

static size_t read_passphrase(uint8_t passphrase[63])
{
    int64_t input = os64_tty_handle();
    if (input < 0)
        return 0;
    if (os64_tty_set_raw(true) < 0) {
        os64_close(input);
        return 0;
    }

    size_t length = 0, overflow = 0;
    uint8_t byte = 0;
    bool submitted = false;
    os64_puts("WPA2 passphrase (input hidden, Ctrl+C cancels): ");
    while (os64_read(input, &byte, 1) == 1) {
        if (byte == '\r' || byte == '\n') {
            if (overflow == 0 && length >= 8) {
                submitted = true;
                break;
            }
            clear(passphrase, 63);
            length = overflow = 0;
            os64_puts("\nEnter 8 to 63 characters. WPA2 passphrase: ");
        } else if (byte == 3 || byte == 4) {
            break;
        } else if (byte == 8 || byte == 127) {
            if (overflow != 0)
                --overflow;
            else if (length != 0)
                passphrase[--length] = 0;
        } else if (byte >= 32 && byte <= 126) {
            if (length < 63)
                passphrase[length++] = byte;
            else if (overflow != SIZE_MAX)
                ++overflow;
        }
    }
    clear(&byte, sizeof(byte));
    int32_t cooked = os64_tty_set_raw(false);
    os64_close(input);
    os64_puts("\n");
    if (!submitted || cooked != 0) {
        clear(passphrase, 63);
        return 0;
    }
    return length;
}

static bool get_nonce(uint8_t nonce[WPA2_NONCE_BYTES])
{
    int64_t random = os64_open("/dev/random", "r");
    if (random < 0)
        return false;
    size_t filled = 0;
    while (filled < WPA2_NONCE_BYTES) {
        int64_t got = os64_read(random, nonce + filled, WPA2_NONCE_BYTES - filled);
        if (got <= 0)
            break;
        filled += got;
    }
    os64_close(random);
    return filled == WPA2_NONCE_BYTES;
}

static bool run_station(uint8_t passphrase[63], size_t length,
                        uint8_t nonce[WPA2_NONCE_BYTES], wpa2_session_t *session)
{
    if (station(OS64_WIFI_START, NULL) != 0)
        return false;

    os64_puts("Waiting for Wi-Fi association. Results appear on VT1 and in /sys/net/wifi.\n");
    os64_wifi_event_t event;
    os64_wifi_commit_t pending = {0};
    uint64_t generation = 0;
    bool install_keys = false, commit_keys = false;
    uint8_t profile_pmk[32] = {0}, profile_ssid[OS64_WIFI_SSID_MAX];
    size_t profile_length = 0;
    bool success = false;
    for (;;) {
        if (pending.reply.length != 0) {
            int64_t sent = commit_keys ? station(OS64_WIFI_COMMIT_KEYS, &pending) :
                                         station(OS64_WIFI_SEND, &pending.reply);
            // A departure can revoke this generation while its reply is queued.
            // READ reports terminal failure or delivers the next association.
            if (sent == 0) {
                os64_sleep(10);
                continue;
            }
            pending.reply.length = 0;
            clear(&pending.keys, sizeof(pending.keys));
            commit_keys = false;
        }

        int64_t received = station(OS64_WIFI_READ, &event);
        if (received < 0)
            break;
        if (received == 0) {
            os64_sleep(10);
            continue;
        }
        if (event.kind == OS64_WIFI_EXCHANGED || event.kind == OS64_WIFI_KEYS_VERIFIED) {
            success = true;
            os64_puts(event.kind == OS64_WIFI_KEYS_VERIFIED ?
                      "Both CCMP keys acknowledged. The authorization diagnostic has ended.\n" :
                      "WPA2 exchange complete. The data port is closed.\n");
            break;
        }
        if (event.kind == OS64_WIFI_ENDED)
            break;

        if ((event.kind == OS64_WIFI_ASSOCIATED || event.kind == OS64_WIFI_ASSOCIATED_KEYS) &&
            event.generation > generation && event.ssid_length <= sizeof(event.ssid) &&
            event.length <= OS64_WIFI_RSNE_MAX) {
            generation = event.generation;
            install_keys = event.kind == OS64_WIFI_ASSOCIATED_KEYS;
            bool ready;
            if (profile_length) {
                ready = event.ssid_length == profile_length &&
                        os64_memcmp(event.ssid, profile_ssid, profile_length) == 0 && get_nonce(nonce) &&
                        wpa2_start_pmk(session, profile_pmk, event.bssid, event.station, nonce, event.data, event.length);
            } else {
                ready = wpa2_start(session, event.ssid, event.ssid_length, passphrase, length,
                                   event.bssid, event.station, nonce, event.data, event.length);
                if (ready) {
                    profile_length = event.ssid_length;
                    os64_memcpy(profile_ssid, event.ssid, profile_length);
                    os64_memcpy(profile_pmk, session->pmk, sizeof(profile_pmk));
                }
                clear(passphrase, 63);
            }
            clear(nonce, WPA2_NONCE_BYTES);
            if (!ready)
                break;
        } else if (event.kind == OS64_WIFI_EAPOL && generation != 0 &&
                   generation == event.generation && event.length <= sizeof(event.data)) {
            wpa2_action_t action;
            wpa2_result_t result = wpa2_receive(session, event.data, event.length, &action);
            if (result != WPA2_IGNORE) {
                commit_keys = install_keys && (result == WPA2_SEND_MESSAGE_4_WITH_KEYS || result == WPA2_INSTALL_GROUP);
                if (commit_keys) {
                    _Static_assert(WPA2_KEY_BYTES == OS64_WIFI_CCMP_KEY_BYTES, "CCMP key size");
                    os64_memcpy(pending.keys.pairwise, action.keys.pairwise, sizeof(pending.keys.pairwise));
                    os64_memcpy(pending.keys.group, action.keys.group, sizeof(pending.keys.group));
                    os64_memcpy(pending.keys.group_rsc, action.keys.group_rsc, sizeof(pending.keys.group_rsc));
                    pending.keys.group_id = action.keys.group_id;
                }
                pending.reply.generation = generation;
                pending.reply.length = action.length;
                os64_memcpy(pending.reply.data, action.frame, action.length);
            }
            wpa2_clear_action(&action);
        }
    }
    clear(profile_pmk, sizeof(profile_pmk));
    clear(&pending, sizeof(pending));
    return success;
}

int main(void)
{
    // Check ownership before the prompt so a shell-launched copy acquires
    // neither a passphrase nor control of the station.
    os64_wifi_event_t event;
    if (station(OS64_WIFI_READ, &event) != 0)
        return 1;

    uint8_t passphrase[63] = {0}, nonce[WPA2_NONCE_BYTES] = {0};
    wpa2_session_t session = {0};
    size_t length = read_passphrase(passphrase);
    bool ran = length != 0 && get_nonce(nonce) && run_station(passphrase, length, nonce, &session);
    clear(passphrase, sizeof(passphrase));
    clear(nonce, sizeof(nonce));
    wpa2_clear(&session);
    if (!ran)
        os64_puts("WPA2 handshake stopped. Check /sys/net/wifi for the driver result.\n");
    return ran ? 0 : 1;
}
