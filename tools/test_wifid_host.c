#include <assert.h>
#include <string.h>
#define OS64_HOST_SYSCALL_HOOK
#define main wifid_main
#include "../userland/apps/wifid/wifid.c"
#undef main
#include "test_wpa2_vectors.h"

static unsigned step, nonce_reads;
int64_t os64_open(const char *path, const char *mode)
{
    assert(strcmp(path, "/dev/random") == 0 && strcmp(mode, "r") == 0);
    return 7;
}
int64_t os64_read(int32_t fd, void *out, size_t n)
{
    assert(fd == 7 && n == WPA2_NONCE_BYTES);
    memset(out, 0xab, n);
    ++nonce_reads;
    return n;
}
int64_t os64_close(int32_t fd) { assert(fd == 7); return 0; }

int64_t os64_puts(const char *s) { (void)s; return 0; }
int64_t os64_sleep(uint64_t ms) { (void)ms; return 0; }
uint64_t os64_host_syscall(uint64_t number, uint64_t op, uint64_t ptr,
                          uint64_t a2, uint64_t a3, uint64_t a4, uint64_t a5)
{
    (void)a2; (void)a3; (void)a4; (void)a5;
    assert(number == SYSCALL_WIFI_STATION);
    if (step == 0) {
        assert(op == OS64_WIFI_START);
        ++step;
        return 0;
    }
    if (step == 3) {
        const os64_wifi_reply_t *reply = (void *)ptr;
        assert(op == OS64_WIFI_SEND && reply->generation == 2 && reply->length == sizeof(message2));
        assert(memcmp(reply->data, message2, sizeof(message2)) == 0);
        ++step;
        return 1;
    }
    if (step == 5) {
        const os64_wifi_commit_t *commit = (void *)ptr;
        assert(op == OS64_WIFI_COMMIT_KEYS && commit->reply.generation == 2);
        assert(commit->reply.length == sizeof(message4));
        assert(memcmp(commit->reply.data, message4, sizeof(message4)) == 0);
        assert(memcmp(commit->keys.pairwise, expected_ptk + 32, 16) == 0);
        assert(memcmp(commit->keys.group, expected_gtk, 16) == 0);
        assert(memcmp(commit->keys.group_rsc, expected_rsc, sizeof(expected_rsc)) == 0);
        assert(commit->keys.group_id == 2 && commit->keys.reserved == 0);
        ++step;
        return 1;
    }
    if (step == 7 || step == 9) {
        const os64_wifi_reply_t *reply = (void *)ptr;
        assert(reply->generation == 2 && reply->length == sizeof(group_response));
        assert(memcmp(reply->data, group_response, sizeof(group_response)) == 0);
        if (step == 7) {
            const os64_wifi_commit_t *commit = (void *)ptr;
            assert(op == OS64_WIFI_COMMIT_KEYS && commit->keys.group_id == 1);
        } else {
            assert(op == OS64_WIFI_SEND);
        }
        ++step;
        return 1;
    }
    if (step == 13) {
        const os64_wifi_reply_t *reply = (void *)ptr;
        assert(op == OS64_WIFI_SEND && reply->generation == 3 && reply->length == sizeof(message2));
        for (unsigned i = 0; i < WPA2_NONCE_BYTES; ++i)
            assert(reply->data[17 + i] == 0xab);
        ++step;
        return 1;
    }
    assert(op == OS64_WIFI_READ);
    os64_wifi_event_t *event = (void *)ptr;
    *event = (os64_wifi_event_t){ .generation = 2 };
    if (step == 1 || step == 10) {
        event->generation = step == 1 ? 2 : 3;
        event->kind = OS64_WIFI_ASSOCIATED_KEYS;
        event->ssid_length = 4;
        event->length = sizeof(beacon_rsn);
        memcpy(event->ssid, "IEEE", 4);
        memcpy(event->data, beacon_rsn, sizeof(beacon_rsn));
        event->bssid[0] = event->station[0] = 2;
        event->bssid[5] = 0x10;
        event->station[5] = 5;
    } else if (step == 6 || step == 8) {
        event->kind = OS64_WIFI_EAPOL;
        event->length = sizeof(group_message);
        memcpy(event->data, group_message, event->length);
    } else if (step == 11 || step == 12) {
        // The old M1 must not cause an extra send on the new association.
        event->generation = step == 11 ? 2 : 3;
        event->kind = OS64_WIFI_EAPOL;
        event->length = sizeof(message1);
        memcpy(event->data, message1, event->length);
    } else if (step == 2 || step == 4) {
        event->kind = OS64_WIFI_EAPOL;
        event->length = step == 2 ? sizeof(message1) : sizeof(message3);
        memcpy(event->data, step == 2 ? message1 : message3, event->length);
    } else {
        assert(step == 14);
        event->kind = OS64_WIFI_KEYS_VERIFIED;
    }
    ++step;
    return 1;
}

int main(void)
{
    uint8_t password[63] = "password";
    uint8_t nonce[WPA2_NONCE_BYTES];
    for (unsigned i = 0; i < sizeof(nonce); ++i)
        nonce[i] = 0x40 + i;
    wpa2_session_t session = {0};
    assert(run_station(password, 8, nonce, &session));
    assert(step == 15 && nonce_reads == 1);
    for (unsigned i = 0; i < sizeof(password); ++i)
        assert(password[i] == 0);
    wpa2_clear(&session);
}
