#ifndef DHCP_WIRE_H
#define DHCP_WIRE_H

#include <stdbool.h>
#include "driver/net/net_wire.h"
#include "memcpy.h"
#include "memset.h"

// BOOTP fixed-field offsets (RFC 951 layout, inherited whole by DHCP).
#define BOOTP_OP      0     // 1 = BOOTREQUEST (client), 2 = BOOTREPLY (server)
#define BOOTP_XID     4     // transaction id — matches answers to questions
#define BOOTP_FLAGS   10    // bit 15 = BROADCAST ("shout the reply")
#define BOOTP_YIADDR  16    // "your address" — the offer itself
#define BOOTP_CHADDR  28    // client hardware address (16 bytes, 6 used)
#define BOOTP_COOKIE  236   // 0x63825363 marks "options follow" (RFC 1497)
#define BOOTP_OPTIONS 240
#define DHCP_PKT_LEN  300   // padded so 1985's relay agents don't drop us

// Option tags we speak.
#define DHCP_OPT_PAD          0
#define DHCP_OPT_SUBNET_MASK  1
#define DHCP_OPT_ROUTER       3
#define DHCP_OPT_DNS          6     // "Domain Name Server", RFC 2132 §3.8 — a list; we keep the first
#define DHCP_OPT_REQUESTED_IP 50
#define DHCP_OPT_LEASE_TIME   51
#define DHCP_OPT_MSG_TYPE     53
#define DHCP_OPT_SERVER_ID    54
#define DHCP_OPT_END          255

// Option 53 message types.
#define DHCP_MSG_DISCOVER 1
#define DHCP_MSG_OFFER    2
#define DHCP_MSG_REQUEST  3
#define DHCP_MSG_ACK      5
#define DHCP_MSG_NAK      6

#define DHCP_MAGIC_COOKIE 0x63825363u

static inline void dhcp_build_question(uint8_t packet[DHCP_PKT_LEN], const uint8_t mac[6],
                                       uint32_t xid, uint8_t type, bool broadcast)
{
    memset(packet, 0, DHCP_PKT_LEN);
    packet[BOOTP_OP] = 1;
    packet[1] = 1;
    packet[2] = 6;
    net_write32(packet + BOOTP_XID, xid);
    net_write16(packet + BOOTP_FLAGS, broadcast ? 0x8000 : 0);
    memcpy(packet + BOOTP_CHADDR, mac, 6);
    net_write32(packet + BOOTP_COOKIE, DHCP_MAGIC_COOKIE);
    packet[BOOTP_OPTIONS] = DHCP_OPT_MSG_TYPE;
    packet[BOOTP_OPTIONS + 1] = 1;
    packet[BOOTP_OPTIONS + 2] = type;
    packet[BOOTP_OPTIONS + 3] = DHCP_OPT_END;
}

// ── Option walking ──────────────────────────────────────────────────────────
// Find `tag` in the options field; returns pointer to its payload and sets
// *out_len, or NULL. The format is TLV with two exceptions (PAD is a bare
// byte, END stops the world) — 1980s minimalism that still parses in ten
// lines.
static inline const uint8_t* dhcp_find_option(const uint8_t* pkt, uint16_t length,
                                       uint8_t tag, uint8_t* out_len)
{
	uint16_t off = BOOTP_OPTIONS;
	while (off + 1 < length)
	{
		uint8_t t = pkt[off];
		if (t == DHCP_OPT_PAD) { off++; continue; }
		if (t == DHCP_OPT_END) break;
		uint8_t olen = pkt[off + 1];
		if ((uint32_t)off + 2 + olen > length)
			break;   // truncated option — stop believing the packet
		if (t == tag)
		{
			*out_len = olen;
			return pkt + off + 2;
		}
		off += (uint16_t)(2 + olen);
	}
	return NULL;
}

#endif
