// dhcp.c — the lease negotiation, event-driven end to end.
//
// Shape of the machine: dhcp_start() fires the opening DISCOVER; from
// there everything happens in two callbacks — dhcp_rx (bound to UDP port
// 68) advances the state on OFFER/ACK/NAK, and dhcp_poll (a processSignals
// rider) resends when the wire goes quiet. No task, no blocking, no state
// outside s_dhcp — the whole client is a struct and two functions, which
// is the right weight for a protocol whose entire job is four packets.

#include <stdint.h>
#include <stdbool.h>
#include "kernel.h"          // kTicksSinceStart — the retry clock
#include "random.h"          // the transaction id
#include "serial_logging.h"
#include "BasicRenderer.h"   // printf — the lease announcement on glass
#include "CONFIG.h"
#include "driver/net/net_device.h"
#include "driver/net/arp.h"
#include "driver/net/net_wire.h"
#include "driver/net/ipv4.h"
#include "driver/net/udp.h"
#include "driver/net/dhcp.h"
#include "driver/net/dhcp_wire.h"
#include "memcmp.h"

dhcp_stats_t kDhcpStats;

#define DHCP_RETRY_TICKS   (2 * TICKS_PER_SECOND)   // 2s of patience per send
#define DHCP_MAX_ATTEMPTS  4                        // per phase, then give up

// Knet processes replies and retry timers and owns the Wi-Fi lease lifetime.
static struct
{
	net_device_t* dev;
	uint32_t xid;
	uint32_t offered_ip;        // yiaddr from the OFFER we're pursuing
	uint32_t server_id;         // option 54 — whom to REQUEST from
	uint64_t last_send_tick, lease_expires;
	uint8_t  attempts;
} s_dhcp;

// ── Packet building ─────────────────────────────────────────────────────────
// DISCOVER and REQUEST are the same 300 bytes with different options —
// one builder, one flag.
static void dhcp_send(uint8_t msg_type)
{
	uint8_t m[DHCP_PKT_LEN];
	// Wi-Fi accepts a unicast reply to yiaddr before it has an address.
	// Start with broadcast and allow unicast on a retry.
	bool broadcast = !net_uplink_explicit() || s_dhcp.attempts == 0;
	dhcp_build_question(m, s_dhcp.dev->mac, s_dhcp.xid, msg_type, broadcast);
	if (msg_type == DHCP_MSG_REQUEST)
	{
		uint16_t o = BOOTP_OPTIONS + 3;
		// REQUEST names what we want and who offered it — broadcast, so
		// every server that offered hears which one won (RFC 2131 §3.1:
		// the losers reclaim their offers on hearing it).
		m[o++] = DHCP_OPT_REQUESTED_IP; m[o++] = 4;
		net_write32(m + o, s_dhcp.offered_ip); o += 4;
		m[o++] = DHCP_OPT_SERVER_ID; m[o++] = 4;
		net_write32(m + o, s_dhcp.server_id); o += 4;
		m[o] = DHCP_OPT_END;
	}

	// From nobody, to everybody, per RFC — the placeholder static config
	// is deliberately NOT used as a source here (see the policy in dhcp.h).
	udp_send_from(s_dhcp.dev, 0, NET_IPV4(255, 255, 255, 255),
	              UDP_PORT_DHCP_CLIENT, UDP_PORT_DHCP_SERVER, m, sizeof(m));
	s_dhcp.last_send_tick = kTicksSinceStart;
	s_dhcp.attempts++;
	if (msg_type == DHCP_MSG_DISCOVER) kDhcpStats.discovers_sent++;
	else                               kDhcpStats.requests_sent++;
}

// ── Receive (UDP port 68 handler — RX context: quick, no sleeping) ──────────
static void dhcp_rx(net_device_t* dev, uint32_t src_ip, uint16_t src_port,
                    const void* data, uint16_t length, void* ctx)
{
	(void)src_ip; (void)ctx;
	const uint8_t* p = (const uint8_t*)data;

	// Believe nothing until it proves itself: a reply, to OUR question,
	// with the cookie. Everything else is counted noise (a busy LAN's
	// port 68 hears other machines' leases all day).
	bool explicit_uplink = net_uplink_explicit();
	if (length < BOOTP_OPTIONS || p[BOOTP_OP] != 2 ||
	    (explicit_uplink && (dev != s_dhcp.dev || !__atomic_load_n(&dev->link_up, __ATOMIC_ACQUIRE) ||
	     src_port != UDP_PORT_DHCP_SERVER ||
	     p[1] != 1 || p[2] != NET_MAC_LEN || memcmp(p + BOOTP_CHADDR, dev->mac, NET_MAC_LEN) != 0)) ||
	    net_read32(p + BOOTP_XID) != s_dhcp.xid ||
	    net_read32(p + BOOTP_COOKIE) != DHCP_MAGIC_COOKIE)
	{
		kDhcpStats.ignored++;
		return;
	}

	uint8_t olen = 0;
	const uint8_t* opt = dhcp_find_option(p, length, DHCP_OPT_MSG_TYPE, &olen);
	uint8_t msg = (opt && olen >= 1) ? opt[0] : 0;
	if (explicit_uplink && kDhcpStats.state == DHCP_REQUESTING && (msg == DHCP_MSG_ACK || msg == DHCP_MSG_NAK)) {
		opt = dhcp_find_option(p, length, DHCP_OPT_SERVER_ID, &olen);
		if (opt == NULL || olen != 4 || net_read32(opt) != s_dhcp.server_id ||
		    (msg == DHCP_MSG_ACK && net_read32(p + BOOTP_YIADDR) != s_dhcp.offered_ip)) {
			++kDhcpStats.ignored;
			return;
		}
	}

	if (msg == DHCP_MSG_OFFER && kDhcpStats.state == DHCP_SELECTING)
	{
		kDhcpStats.offers_received++;
		s_dhcp.offered_ip = net_read32(p + BOOTP_YIADDR);
		opt = dhcp_find_option(p, length, DHCP_OPT_SERVER_ID, &olen);
		s_dhcp.server_id = (opt && olen >= 4) ? net_read32(opt) : 0;
		if (s_dhcp.offered_ip == 0 || s_dhcp.server_id == 0 ||
		    (explicit_uplink && s_dhcp.offered_ip == ipv4_device_config(ipv4_static_wired()).address))
		{
			kDhcpStats.ignored++;   // an offer of nothing, or from no one
			return;
		}
		printd(DEBUG_NET, "dhcp: offered %u.%u.%u.%u by %u.%u.%u.%u\n",
		       NET_IPV4_OCTETS(s_dhcp.offered_ip), NET_IPV4_OCTETS(s_dhcp.server_id));
		// First reasonable offer wins (RFC lets clients collect and
		// choose; with one NIC on one segment, choosing is ceremony).
		kDhcpStats.state = DHCP_REQUESTING;
		s_dhcp.attempts = 0;
		dhcp_send(DHCP_MSG_REQUEST);
	}
	else if (msg == DHCP_MSG_ACK && kDhcpStats.state == DHCP_REQUESTING)
	{
		if (explicit_uplink) {
			opt = dhcp_find_option(p, length, DHCP_OPT_LEASE_TIME, &olen);
			if (opt == NULL || olen != 4 || net_read32(opt) == 0) {
				++kDhcpStats.ignored;
				return;
			}
			uint32_t seconds = net_read32(opt);
			s_dhcp.lease_expires = seconds == UINT32_MAX ? 0 :
			                       kTicksSinceStart + (uint64_t)seconds * TICKS_PER_SECOND;
		}
		kDhcpStats.acks_received++;

		// The lease is real — apply it. yiaddr again (the ACK restates
		// it), mask and router from options, defaults retained for
		// anything the server omitted (a mask-less lease keeps the /24
		// convention rather than inventing one from address class — 1993
		// called CIDR and classes stopped being real).
		kDhcpStats.lease_ip = net_read32(p + BOOTP_YIADDR);
		opt = dhcp_find_option(p, length, DHCP_OPT_SUBNET_MASK, &olen);
		kDhcpStats.lease_mask = (opt && olen >= 4) ? net_read32(opt) :
		                         explicit_uplink ? NET_IPV4(255, 255, 255, 0) : kNetIPv4Netmask;
		opt = dhcp_find_option(p, length, DHCP_OPT_ROUTER, &olen);
		kDhcpStats.lease_gateway = (opt && olen >= 4) ? net_read32(opt) : kNetIPv4Gateway;
		opt = dhcp_find_option(p, length, DHCP_OPT_LEASE_TIME, &olen);
		kDhcpStats.lease_seconds = (opt && olen >= 4) ? net_read32(opt) : 0;
		// The name server: kept, not used — the resolver lives in ring 3
		// and reads this back out of /sys/net/dhcp (dhcp.h). Option 6 may
		// list several; the first is the one every client tries first.
		opt = dhcp_find_option(p, length, DHCP_OPT_DNS, &olen);
		kDhcpStats.lease_dns = (opt && olen >= 4) ? net_read32(opt) : 0;
		kDhcpStats.lease_server = s_dhcp.server_id;

		kNetIPv4Netmask = kDhcpStats.lease_mask;
		kNetIPv4Gateway = kDhcpStats.lease_gateway;
		__atomic_store_n(&kNetIPv4Address, kDhcpStats.lease_ip, __ATOMIC_RELEASE);
		kDhcpStats.state = DHCP_BOUND;

		if (explicit_uplink) {
			printf("net: Wi-Fi DHCP lease acquired on %s\n", dev->name);
			return;
		}

		// The milestone line, on glass: the machine's address is now
		// something it ASKED THE NETWORK FOR. (Renewal when the lease
		// expires is the booked DEBT — see dhcp.h.)
		printf("net: DHCP lease %u.%u.%u.%u/%u.%u.%u.%u gw %u.%u.%u.%u from %u.%u.%u.%u (%u s)\n",
		       NET_IPV4_OCTETS(kNetIPv4Address), NET_IPV4_OCTETS(kNetIPv4Netmask),
		       NET_IPV4_OCTETS(kNetIPv4Gateway), NET_IPV4_OCTETS(kDhcpStats.lease_server),
		       kDhcpStats.lease_seconds);
	}
	else if (msg == DHCP_MSG_NAK && kDhcpStats.state == DHCP_REQUESTING)
	{
		// The server changed its mind (lease taken between OFFER and
		// REQUEST, usually). Start the conversation over.
		kDhcpStats.naks_received++;
		printd(DEBUG_NET, "dhcp: NAK — restarting discovery\n");
		kDhcpStats.state = DHCP_SELECTING;
		s_dhcp.attempts = 0;
		if (explicit_uplink)
			s_dhcp.xid = random_u32();
		dhcp_send(DHCP_MSG_DISCOVER);
	}
	else
		kDhcpStats.ignored++;   // right xid, wrong moment — stale reply
}

// ── The retry rider ─────────────────────────────────────────────────────────
void dhcp_poll(void)
{
	dhcp_state_t st = kDhcpStats.state;
	if (st != DHCP_SELECTING && st != DHCP_REQUESTING)
		return;   // the one-compare fast path (IDLE/BOUND/GAVE_UP)

	if (kTicksSinceStart - s_dhcp.last_send_tick < DHCP_RETRY_TICKS)
		return;

	if (s_dhcp.attempts >= DHCP_MAX_ATTEMPTS)
	{
		// Nobody answered. Keep the static convention defaults and say
		// so — a silent failure here would look exactly like a working
		// static config, which is the kind of lie this OS doesn't tell.
		kDhcpStats.state = DHCP_GAVE_UP;
		if (net_uplink_explicit()) {
			printf("net: Wi-Fi DHCP timed out\n");
			return;
		}
		printf("net: DHCP got no answer (%u tries) — using static %u.%u.%u.%u\n",
		       (uint32_t)s_dhcp.attempts, NET_IPV4_OCTETS(kNetIPv4Address));
		return;
	}
	dhcp_send(st == DHCP_SELECTING ? DHCP_MSG_DISCOVER : DHCP_MSG_REQUEST);
}

// ── Entry ───────────────────────────────────────────────────────────────────
bool dhcp_start(net_device_t* dev)
{
	if (dev == NULL || s_dhcp.dev != NULL)
		return false;
	// xid: a random half under a recognizable "o6" brand for pcap readers.
	// Uniqueness matters across REBOOTS — a server matching a stale xid
	// from our previous life could answer the wrong conversation — and the
	// tick count this used to carry was the same small number every boot.
	uint32_t xid = random_u32();
	s_dhcp.xid = net_uplink_explicit() ? xid : 0x6F360000 | (xid & 0xFFFF);

	if (udp_bind(UDP_PORT_DHCP_CLIENT, dhcp_rx, NULL) != 0)
	{
		// Port 68 taken means someone is already doing DHCP — refuse to
		// fight over the mailbox.
		printd(DEBUG_NET, "dhcp: port %u already bound — client not started\n",
		       UDP_PORT_DHCP_CLIENT);
		return false;
	}
	s_dhcp.dev = dev;
	kDhcpStats.state = DHCP_SELECTING;
	s_dhcp.attempts = 0;
	dhcp_send(DHCP_MSG_DISCOVER);
	printd(DEBUG_NET, "dhcp: DISCOVER sent (xid 0x%x)\n", s_dhcp.xid);
	return true;
}

bool dhcp_lease_expired(net_device_t *dev)
{
	return s_dhcp.dev == dev && kDhcpStats.state == DHCP_BOUND &&
	       s_dhcp.lease_expires != 0 && kTicksSinceStart >= s_dhcp.lease_expires;
}

void dhcp_stop_link(net_device_t *dev)
{
	if (s_dhcp.dev != dev)
		return;
	__atomic_store_n(&kNetIPv4Address, 0, __ATOMIC_RELEASE);
	kNetIPv4Netmask = kNetIPv4Gateway = 0;
	kDhcpStats.lease_ip = kDhcpStats.lease_mask = kDhcpStats.lease_gateway = 0;
	kDhcpStats.lease_server = kDhcpStats.lease_seconds = kDhcpStats.lease_dns = 0;
	if (kDhcpStats.state != DHCP_GAVE_UP)
		kDhcpStats.state = DHCP_IDLE;
	s_dhcp.dev = NULL;
	s_dhcp.lease_expires = 0;
	ipv4_discard_pending(dev);
	udp_unbind(UDP_PORT_DHCP_CLIENT);
	arp_cache_flush(dev);
}
