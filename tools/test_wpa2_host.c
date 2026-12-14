#include "../userland/common/wpa2.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "test_wpa2_vectors.h"

static bool all_zero(const void *buffer, size_t length)
{
    const uint8_t *bytes = buffer;
    for (size_t i = 0; i < length; ++i)
        if (bytes[i] != 0)
            return false;
    return true;
}

static void start_session(wpa2_session_t *session, bool correct_password)
{
    const uint8_t ap[] = { 2, 0, 0, 0, 0, 0x10 };
    const uint8_t station[] = { 2, 0, 0, 0, 0, 5 };
    uint8_t nonce[WPA2_NONCE_BYTES];
    for (size_t i = 0; i < sizeof(nonce); ++i)
        nonce[i] = 0x40 + i;
    assert(wpa2_start(session, (const uint8_t *)"IEEE", 4,
                      (const uint8_t *)(correct_password ? "password" : "mismatch"), 8,
                      ap, station, nonce, beacon_rsn, sizeof(beacon_rsn)));
}

static void expect_ignored(wpa2_session_t *session, const uint8_t *frame, size_t length)
{
    wpa2_action_t action;
    memset(&action, 0xff, sizeof(action));
    assert(wpa2_receive(session, frame, length, &action) == WPA2_IGNORE);
    assert(all_zero(&action, sizeof(action)));
}

int main(void)
{
    wpa2_session_t session;
    wpa2_action_t action;
    start_session(&session, true);
    assert(memcmp(session.pmk, expected_pmk, sizeof(expected_pmk)) == 0);
    expect_ignored(&session, message3, sizeof(message3));
    assert(wpa2_receive(&session, message1, sizeof(message1), &action) == WPA2_SEND_MESSAGE_2);
    assert(action.length == sizeof(message2) && memcmp(action.frame, message2, action.length) == 0);
    assert(memcmp(session.ptk, expected_ptk, sizeof(expected_ptk)) == 0);
    assert(all_zero(session.pmk, sizeof(session.pmk)) && all_zero(&action.keys, sizeof(action.keys)));

    assert(wpa2_receive(&session, message1, sizeof(message1), &action) == WPA2_SEND_MESSAGE_2);
    assert(action.length == sizeof(message2) && memcmp(action.frame, message2, action.length) == 0);
    expect_ignored(&session, wrong_rsn, sizeof(wrong_rsn));
    expect_ignored(&session, invalid_wrap, sizeof(invalid_wrap));
    assert(session.state == WPA2_WAIT_MESSAGE_3 && session.replay == 1);

    for (size_t length = 0; length < sizeof(message3); ++length) {
        uint8_t *truncated = malloc(length == 0 ? 1 : length);
        assert(truncated != NULL);
        memcpy(truncated, message3, length);
        expect_ignored(&session, truncated, length);
        free(truncated);
    }
    uint8_t mutant[sizeof(message3)];
    memcpy(mutant, message3, sizeof(mutant));
    for (size_t offset = 0; offset < sizeof(mutant); ++offset) {
        for (unsigned value = 0; value <= UINT8_MAX; ++value) {
            if (value == message3[offset])
                continue;
            mutant[offset] = value;
            expect_ignored(&session, mutant, sizeof(mutant));
        }
        mutant[offset] = message3[offset];
    }

    assert(wpa2_receive(&session, message3, sizeof(message3), &action) == WPA2_SEND_MESSAGE_4_WITH_KEYS);
    assert(action.length == sizeof(message4) && memcmp(action.frame, message4, action.length) == 0);
    assert(action.keys.group_id == 2 && memcmp(action.keys.group, expected_gtk, sizeof(expected_gtk)) == 0);
    assert(memcmp(action.keys.pairwise, expected_ptk + 32, sizeof(action.keys.pairwise)) == 0);
    assert(memcmp(action.keys.group_rsc, expected_rsc, sizeof(expected_rsc)) == 0);
    assert(all_zero(session.ptk + 32, 16));
    assert(wpa2_receive(&session, message3, sizeof(message3), &action) == WPA2_RESEND_MESSAGE_4);
    assert(action.length == sizeof(message4) && memcmp(action.frame, message4, action.length) == 0);
    assert(all_zero(&action.keys, sizeof(action.keys)));
    assert(wpa2_receive(&session, message3_retry, sizeof(message3_retry), &action) == WPA2_RESEND_MESSAGE_4);
    assert(action.length == sizeof(message4_retry) && memcmp(action.frame, message4_retry, action.length) == 0);
    assert(all_zero(&action.keys, sizeof(action.keys)));
    expect_ignored(&session, message3, sizeof(message3));
    expect_ignored(&session, different_group, sizeof(different_group));
    expect_ignored(&session, message1, sizeof(message1));
    assert(session.replay == 3);

    uint8_t damaged[sizeof(group_message)];
    memcpy(damaged, group_message, sizeof(damaged));
    damaged[81] ^= 1;
    expect_ignored(&session, damaged, sizeof(damaged));
    assert(wpa2_receive(&session, group_message, sizeof(group_message), &action) == WPA2_INSTALL_GROUP);
    assert(action.keys.group_id == 1 && action.keys.group_rsc[0] == 9);
    for (unsigned i = 0; i < sizeof(action.keys.group); ++i)
        assert(action.keys.group[i] == i);
    assert(all_zero(action.keys.pairwise, sizeof(action.keys.pairwise)));
    assert(action.length == sizeof(group_response) && memcmp(action.frame, group_response, action.length) == 0);
    assert(wpa2_receive(&session, group_message, sizeof(group_message), &action) == WPA2_RESEND_GROUP_REPLY);
    assert(all_zero(&action.keys, sizeof(action.keys)));
    expect_ignored(&session, message3_retry, sizeof(message3_retry));
    start_session(&session, false);
    assert(wpa2_receive(&session, message1, sizeof(message1), &action) == WPA2_SEND_MESSAGE_2);
    assert(memcmp(action.frame, message2, sizeof(message2)) != 0);
    expect_ignored(&session, message3, sizeof(message3));
    assert(session.state == WPA2_WAIT_MESSAGE_3);
    wpa2_clear(&session);
    wpa2_clear_action(&action);
    assert(all_zero(&session, sizeof(session)) && all_zero(&action, sizeof(action)));
    puts("WPA2 known answers, malformed inputs, wrong credential, and replay checks passed");
}
