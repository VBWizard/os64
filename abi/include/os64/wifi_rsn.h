#ifndef OS64_WIFI_RSN_H
#define OS64_WIFI_RSN_H

#include <stdint.h>

/* The RSNE in the association request and WPA2 message 2 must agree. */
static const uint8_t os64_wifi_psk_ccmp_rsn_ie[] = {
    48, 20, 1, 0, 0, 0x0f, 0xac, 4, 1, 0, 0, 0x0f, 0xac, 4,
    1, 0, 0, 0x0f, 0xac, 2, 0, 0,
};

#endif
