// tcp.c — the state machine, the arithmetic, and the timer.
//
// Read this file in four passes, in this order:
//   1. the seq_* helpers — everything else is built on them
//   2. tcp_send_segment / tcp_ack — how a segment is put on the wire, and
//      tcp_ack_in_order — when an acknowledgement may wait
//   3. tcp_input — the state machine: every arriving segment, judged
//   4. tcp_poll — the clock: retransmission, the acknowledgement's
//      deadline, connect timeout, TIME_WAIT
// The blocking read/write/dial at the bottom are ordinary os64 handle
// plumbing (pipe.c's park-and-sweep recipe again); the protocol is above.

#include <stdint.h>
#include <stdbool.h>
#include "kernel.h"          // kTicksSinceStart — every TCP timer rides it
#include "random.h"          // the ISS and the ephemeral port's starting point
#include "serial_logging.h"
#include "memcpy.h"
#include "spinlock.h"
#include "CONFIG.h"
#include "memory/kmalloc.h"
#include "panic.h"          // the tombstone queue's invariant, when it breaks
#include "smp_core.h"
#include "signals.h"
#include "scheduler.h"
#include "time.h"
#include "os64/net.h"        // OS64_NET_ERR_* — dial's why-it-failed vocabulary (abi)
#include "driver/net/net_device.h"
#include "driver/net/net_wire.h"
#include "driver/net/net_checksum.h"
#include "driver/net/ethernet.h"
#include "driver/net/ipv4.h"
#include "driver/net/loopback.h"
#include "driver/net/tcp.h"
#include "driver/net/tcp_options.h"

tcp_stats_t kTcpStats;

// Exported (tcp.h) so /sys/net/tcp can walk what tcp_poll walks.
tcp_conn_t* kTcpConnList = NULL;
spinlock_t kTcpListLock;
// The announced ports (tcp.h § the listener), and the closed rows waiting
// for tcp_poll to free them once nobody is inside and the morgue linger has
// passed. Both under kTcpListLock.
tcp_listener_t* kTcpListenerList = NULL;
static tcp_listener_t* s_closed_listeners;
// The dynamic range, 49152..65535 — same as UDP's (RFC 6335).
#define TCP_EPHEMERAL_BASE   49152u
#define TCP_EPHEMERAL_COUNT  16384u

// The next port to try, walked in order from a RANDOM start chosen at the
// first dial (RFC 6056's simplest recommendation): a sequence that began
// at 49152 on every boot told a remote observer exactly which port the
// next connection would use, which is half of what an off-path attacker
// needs to guess a four-tuple. Zero until the first draw.
static uint16_t s_next_ephemeral;

// One bit per ephemeral port (2KB): which of them a listed connection holds.
// Guarded by kTcpListLock like the list itself — set when a dial's draw
// claims the port, cleared when the reaper unlists the connection — so the
// draw asks "is this port spoken for?" in one bit test instead of walking
// the whole connection list per candidate.
static uint64_t s_ephemeral_used[TCP_EPHEMERAL_COUNT / 64];

// ── 1. SEQUENCE ARITHMETIC ──────────────────────────────────────────────────
// TCP sequence numbers are 32 bits and they WRAP — after 4GB the stream's
// numbering returns to where it started. So "is a newer than b" can never
// be a plain comparison: at the wrap boundary, 0xFFFFFFFF and 0x00000001
// are two apart, but `>` says one is four billion larger.
//
// The fix is the one everybody uses and few write down: subtract, then
// read the result as SIGNED. Unsigned subtraction wraps in exactly the way
// that makes the difference correct modulo 2^32, and the signed cast asks
// "which way is shorter?" — valid as long as the two numbers are within
// 2^31 of each other, which for a real connection they always are. Every
// comparison in this file goes through these four functions; a bare `<`
// on a sequence number is a bug, and this comment exists so a future
// reader knows that on sight.
static inline bool seq_lt(uint32_t a, uint32_t b)  { return (int32_t)(a - b) <  0; }
static inline bool seq_leq(uint32_t a, uint32_t b) { return (int32_t)(a - b) <= 0; }
static inline bool seq_gt(uint32_t a, uint32_t b)  { return (int32_t)(a - b) >  0; }
static inline bool seq_geq(uint32_t a, uint32_t b) { return (int32_t)(a - b) >= 0; }

// Is anything we submitted still waiting for its acknowledgement? This is
// the retransmit timer's ARMED test, asked of the sequence space rather
// than of the ring's byte count because a SYN and a FIN each occupy a
// sequence number while carrying no bytes: judged by byte count, a bare
// SYN or FIN was never armed, so a lost one was never resent — every dial
// into a black hole sat out its full deadline on ONE packet, and a lost
// FIN left the peer holding open a conversation we had already forgotten.
// It is asked of snd_max, the submission high-water mark: moving the
// output cursor back for recovery acknowledges nothing and stops no timer.
static inline bool tcp_unacked(const tcp_conn_t* c) { return seq_gt(c->snd_max, c->snd_una); }

static inline uint32_t tcp_bytes_in_flight(const tcp_conn_t* c)
{
	uint32_t span = c->snd_max - c->snd_una;
	uint32_t units = ((c->state == TCP_SYN_SENT || c->state == TCP_SYN_RECEIVED) ? 1 : 0) +
	                 (c->snd_fin_sent && seq_leq(c->snd_una, c->snd_fin_seq) ? 1 : 0);
	return span > units ? span - units : 0;
}

// A listener-owned conn stops being one: struck from the accept queue if it
// was there, its promise released from the backlog, and DETACHED — nobody
// owns it now, so the reaper may take it. Caller holds c->lock; the
// listener's lock nests inside it (the order everywhere: list, conn,
// listener). Both writers of c->listener = NULL hold l->lock, and a caller
// that read it under c->lock alone re-checks here.
static void tcp_listener_disown(tcp_conn_t* c)
{
	tcp_listener_t* l = c->listener;
	if (l == NULL)
		return;
	spinlock_acquire(&l->lock);
	if (c->listener == l)
	{
		tcp_conn_t** pp = &l->queue_head;
		tcp_conn_t* prev = NULL;
		while (*pp != NULL && *pp != c)
		{
			prev = *pp;
			pp = &(*pp)->accept_next;
		}
		if (*pp == c)
		{
			*pp = c->accept_next;
			if (l->queue_tail == c)
				l->queue_tail = prev;
			c->accept_next = NULL;
		}
		if (l->pending > 0)
			l->pending--;
		c->listener = NULL;
		c->detached = true;
	}
	spinlock_release(&l->lock);
}

static void tcp_abort(tcp_conn_t* c)
{
	c->reset = true;
	c->state = TCP_CLOSED;
	c->send_timer = TCP_TIMER_IDLE;
	c->rtt_timing = false;
	c->ack_owed = false;   // nothing is owed to a peer we are done with
	c->ack_delayed = false;
	tcp_listener_disown(c); // a death before accept releases the backlog slot
}

void tcp_disconnect_device(net_device_t *dev)
{
	uint64_t flags = spinlock_acquire_irqsave(&kTcpListLock);
	for (tcp_conn_t *c = kTcpConnList; c != NULL; c = c->next) {
		if (c->dev != dev)
			continue;
		spinlock_acquire(&c->lock);
		if (c->state != TCP_CLOSED)
			tcp_abort(c);
		spinlock_release(&c->lock);
	}
	spinlock_release_irqrestore(&kTcpListLock, flags);
}

// The initial sequence number. RFC 793 specified a clock-based ISN, and
// Robert Morris showed in 1985 that a PREDICTABLE ISN lets an attacker
// forge a connection blind (the technique behind the 1994 Mitnick attack);
// RFC 6528 now requires unpredictability, and the entropy pool (random.h,
// RANDOM.md) supplies it: every dial draws a fresh 32-bit ISS.
//
// That draw also covers the job the tick counter could not: two
// incarnations of one four-tuple must be DISTINGUISHABLE. A refused dial
// gives its port back at once, so a redial can wear the same tuple within
// the same 10ms tick, and the acceptance rules in tcp_input judge a
// straggler from the first attempt by whether it acknowledges this one's
// ISS. Tick alone gave both the same ISS (Codex, PR #46); a per-dial serial
// answered that until the pool existed, and a random ISS answers it with
// odds of one in four billion, which is what RFC 6528's construction
// promises too. Called under kTcpListLock, which every dial holds here.
static uint32_t tcp_initial_seq(void)
{
	return random_u32();
}

// ── 2. SEGMENT CONSTRUCTION ─────────────────────────────────────────────────
// How much of the ring this peer may fill: its free space, capped at the
// most the peer can ever be TOLD at its shift (tcp_options.h). A peer that
// sent no shift is bounded by the 64KB its field can carry, whatever the
// ring holds behind it — the bytes past that edge were never inside a
// window it was given, so a segment landing there is not ours to keep.
// This is the bound for accepting and holding data. It is NOT rounded to
// the shift's unit: the peer may send exactly what it was told, and what
// it was told was a rounded-down value of THIS number, so rounding here
// too could trim a byte the peer was promised.
static uint32_t tcp_rcv_room(tcp_conn_t* c)
{
	uint32_t free_space = TCP_RCV_BUF - c->rcv_count;
	uint32_t ceiling = tcp_window_ceiling(c->rcv_wscale);
	return free_space < ceiling ? free_space : ceiling;
}

// How much room we still have for their bytes, AS THE PEER WILL READ IT —
// this IS the flow control the peer obeys. Advertising 0 stops them; we
// owe an update when drained. The value is the room above rounded down to
// what the field can say at our shift, because the silly-window floor
// below has to judge the number on the wire, not the ring's count: 1465
// free bytes at shift 5 is a field of 45 units, 1440 bytes, and a peer
// keeping its half of the rule waits for a full segment. Judged on the
// ring, that would have cleared zero_window while the wire still said
// "less than one segment", and nothing would have said more.
// tcp_send_segment writes it through the same shift, so the field is
// exact; a SYN carries it unscaled and clamped, which is what the shift
// is at that moment anyway.
static uint32_t tcp_window(tcp_conn_t* c)
{
	uint32_t free_space = tcp_window_told(tcp_rcv_room(c), c->rcv_wscale);

	// SILLY WINDOW SYNDROME, RECEIVER SIDE (RFC 1122 4.2.3.3), and the
	// single most expensive line in this file until 2026-08-16.
	//
	// A window smaller than one segment is worse than no window at all. A
	// correct sender will not split a segment to squeeze into it (that is
	// its half of the same rule), so it waits — and we, seeing a NON-ZERO
	// window, never considered ourselves stalled and never sent the update
	// that would have freed it. Both sides waited politely until the
	// sender's persist timer fired.
	//
	// The P5 measured the cost exactly (with the 8KB buffer of the time):
	// six segments would fill it, the window would land on 873 bytes, and
	// then FIVE SECONDS of silence
	// before the sender probed again. ~7.3KB per 5s = the 1.7 KB/s that
	// made a 100BASE-TX link perform like a 1993 modem.
	//
	// Rounding a useless window down to zero is what makes it honest: zero
	// means "stop, I will tell you when", which is a promise the code below
	// actually keeps. 873 meant "go ahead" while nothing could.
	if (free_space < TCP_MSS)
		return 0;

	return free_space;
}

// The address this end speaks from (tcp.h, local_ip): a loopback
// conversation's 127/8 address, or its interface address.
static uint32_t tcp_local_ip(const tcp_conn_t* c)
{
	return c->local_ip != 0 ? c->local_ip : ipv4_device_config(c->dev).address;
}

// Build and transmit one segment. `syn_options` adds the MSS and window
// scale options, which only ever ride a SYN (that is the one moment both
// sides are allowed to state their limits).
// The disposition is decided with submission. Driver drops remain TCP's
// responsibility like network loss; PARKED/DROPPED stop a bulk output pass.
// INVALID is a packet IPv4 cannot construct and terminates the connection.
static ipv4_tx_t tcp_send_segment(tcp_conn_t* c, uint32_t seq, uint8_t flags,
                                  const void* data, uint16_t data_len, bool syn_options)
{
	uint8_t seg[TCP_HDR_MIN + TCP_SYN_OPTIONS_LEN + TCP_MSS];
	// The option space is the SYN exchange's: our MSS, and our window shift
	// when we may offer one (syn_offers_wscale — always on a dial's SYN,
	// and on a SYN-ACK only to a peer whose SYN offered its own).
	uint16_t opts_len = syn_options ? (c->syn_offers_wscale ? TCP_SYN_OPTIONS_LEN
	                                                        : TCP_SYN_OPTIONS_MSS_LEN) : 0;
	uint16_t hdr_len = TCP_HDR_MIN + opts_len;

	net_write16(seg + 0, c->local_port);
	net_write16(seg + 2, c->peer_port);
	net_write32(seg + 4, seq);
	net_write32(seg + 8, (flags & TCP_ACK) ? c->rcv_nxt : 0);
	// Data offset is in 32-bit WORDS, in the high nibble — the header can
	// be 20 to 60 bytes, and this is how the receiver finds the payload.
	seg[12] = (uint8_t)((hdr_len / 4) << 4);
	seg[13] = flags;
	// A SYN's window field is never scaled (RFC 7323 §2.2): the shift is
	// being negotiated in that very segment, so the field is read raw.
	uint32_t win = tcp_window(c);
	net_write16(seg + 14, tcp_window_field(win, (flags & TCP_SYN) ? 0 : c->rcv_wscale));
	c->zero_window = (win == 0);
	net_write16(seg + 16, 0);   // checksum, computed below
	net_write16(seg + 18, 0);   // urgent pointer: never used here (URG is a
	                            // 1981 idea that modern stacks treat as a
	                            // security footgun and applications ignore)

	if (opts_len == TCP_SYN_OPTIONS_LEN)
		tcp_syn_options_write(seg + TCP_HDR_MIN, TCP_MSS, TCP_RCV_WSCALE);
	else if (opts_len == TCP_SYN_OPTIONS_MSS_LEN)
		tcp_syn_options_write_mss(seg + TCP_HDR_MIN, TCP_MSS);
	if (data_len)
		memcpy(seg + hdr_len, (void*)data, data_len);

	uint16_t total = (uint16_t)(hdr_len + data_len);

	// The checksum covers a PSEUDO-HEADER (addresses, protocol, length)
	// plus the whole segment — same anti-misdelivery insurance as UDP's,
	// except here it is MANDATORY: TCP has no "sender skipped it" option.
	uint32_t local_ip = tcp_local_ip(c);
	uint8_t pseudo[12];
	net_write32(pseudo + 0, local_ip);
	net_write32(pseudo + 4, c->peer_ip);
	pseudo[8] = 0;
	pseudo[9] = IPV4_PROTO_TCP;
	net_write16(pseudo + 10, total);
	uint32_t sum = net_checksum_add(0, pseudo, sizeof(pseudo));
	sum = net_checksum_add(sum, seg, total);
	net_write16(seg + 16, net_checksum_fold(sum));

	ipv4_tx_t how = IPV4_TX_DROPPED;
	ipv4_send_from_ex(c->dev, local_ip, c->peer_ip, IPV4_PROTO_TCP, seg, total, &how);
	if (how == IPV4_TX_INVALID)
		tcp_abort(c);
	else
	{
		// TCP attempts include local drops and retransmissions. Device
		// counters report accepted frames; neither promises peer receipt.
		kTcpStats.segments_out++;
		c->tx_bytes += data_len;
		if (how == IPV4_TX_DROPPED)
			kTcpStats.tx_local_drops++;
		// Every segment past the handshake carries rcv_nxt as of now, so
		// whatever bare ACK the hold withheld has just been paid — unless
		// the driver dropped this one. Data and FIN have a timer to try
		// again; a bare ACK does not, so a debt the driver ate stays
		// owed, and the next incoming segment pays it. A delayed ACK is
		// paid the same way; when the driver ate the segment that would
		// have carried it, its deadline stands.
		if ((flags & TCP_ACK) && how != IPV4_TX_DROPPED)
		{
			c->ack_owed = false;
			c->ack_delayed = false;
		}
	}
	return how;
}

// A PARKED unit sets the ARP hold (tcp.h arp_hold): the waiting room keeps
// one frame per neighbour and a later one replaces it, so output pauses
// rather than overwrite its own segment. A SENT unit clears it: the
// neighbour has answered. A DROPPED one says nothing about the neighbour.
// Every submission reports here, probes and bare ACKs included, because
// any frame to the neighbour tells the same story.
static void tcp_note_parked(tcp_conn_t* c, ipv4_tx_t how)
{
	if (how == IPV4_TX_PARKED)
		c->arp_hold = true;
	else if (how == IPV4_TX_SENT)
		c->arp_hold = false;
}

// A bare acknowledgement advertises receive progress and the current window.
// During persist, use the oldest unacknowledged sequence as BSD does.
// Under the ARP hold with a unit still out it is not sent: a frame to an
// unresolved neighbour would replace the parked data segment. The parked
// frame's own ACK field is stale by whatever arrived after it was built,
// so the debt is remembered (ack_owed) and paid by tcp_input the moment
// the hold is moot, or by the next segment that goes, whichever is first.
// A bare ACK the driver drops is owed the same way: it has no timer of its
// own, and remembering it costs a bit, so the peer's next segment pays it
// instead of the peer's own timeout.
// A delayed acknowledgement ends here whichever way this goes: the ACK is
// on the wire, or it is owed.
static void tcp_ack(tcp_conn_t* c)
{
	c->ack_delayed = false;
	if (c->arp_hold && tcp_unacked(c))
	{
		c->ack_owed = true;
		return;
	}
	ipv4_tx_t how = tcp_send_segment(c, c->send_timer == TCP_TIMER_PERSIST ? c->snd_una : c->snd_max,
	                                 TCP_ACK, NULL, 0, false);
	tcp_note_parked(c, how);
	if (how == IPV4_TX_DROPPED)
		c->ack_owed = true;
}

// ── THE RECEIVER'S ACKNOWLEDGEMENT ──────────────────────────────────────────
//
// An ACK for every data segment is half the frames of a download, and on a
// shared medium each one is a channel access of its own. So in-order data
// is acknowledged at every second segment (RFC 1122 §4.2.3.2, RFC 5681
// §4.2): the first arms a deadline, the second sends one ACK for both, and
// a segment of ours going the other way carries the number for free.
//
// The delay is only safe where nobody is waiting on the ACK itself, and
// each case below is one where somebody is:
//
//   - THE SENDER PUSHED. PSH says its buffer is empty behind this segment,
//     so it has no second segment queued to end the wait. A sender running
//     Nagle's algorithm is then holding its next small write for exactly
//     this ACK, and delaying it turns a request and its reply into one
//     exchange per deadline. This is what keeps a short exchange short.
//   - THERE WAS A HOLE in what had arrived, which this segment fills or
//     begins to fill (RFC 5681 §4.2). The sender is recovering a loss and
//     counts our ACKs to do it: three duplicates cue its fast retransmit,
//     and the ACK that follows a filled hole tells it how much the fill
//     released.
//   - THE SEGMENT REACHED BACK over bytes already taken: a retransmission,
//     from a sender that has not heard from us.
//   - THE SEGMENT ENDED A SILENCE (TCP_ACK_SILENCE_TICKS; a connection's
//     first data ends one too). A sender resending after its timeout is
//     down to one segment and can send nothing more until this ACK; when
//     the segments behind the lost one were lost with it there is no hole
//     to say so, and the silence is the sign. A sender restarting after an
//     idle spell is in slow start, where each ACK is what lets it grow.
//   - THE RING HAS LESS THAN TWO SEGMENTS OF ROOM LEFT. A sender close to
//     the edge it was told holds back a segment that does not fit, and
//     waits for an ACK to move the edge; and under one segment of room
//     (tcp_window's zero, which is also where a segment taken only in part
//     ends up) it must hear it is to stop, from the segment that marks the
//     reopening as owed.
//
// A segment ahead of a hole, a duplicate and a FIN are acknowledged where
// they are handled, at once.
static void tcp_ack_in_order(tcp_conn_t* c, bool now)
{
	if (now || c->ack_delayed || tcp_window(c) < 2 * TCP_MSS)
	{
		tcp_ack(c);
		return;
	}
	c->ack_delayed = true;
	c->ack_delay_deadline = kTicksSinceStart + TCP_ACK_DELAY_TICKS;
	kTcpStats.ack_delays++;
}

// ── 2a. THE SENDER: the ring, the window, the clock ─────────────────────────
//
// Everything that must survive loss — SYN, data, FIN — is described by the
// ring and its sequence marks (tcp.h: snd_una, snd_nxt, snd_max, and the
// ring's end), and is put on the wire by tcp_output, which sends from the
// cursor as far as the two windows allow. The peer's window is flow
// control — its buffer, and ignoring it is how a helpful server sends an
// RST. The congestion window is the network's, and it is the half Van
// Jacobson added in 1988 after the ARPAnet spent 1986 retransmitting
// itself into the ground: start small, double per round trip until loss
// says stop, then grow by one segment per round trip. Send only what BOTH
// allow.
//
// Retransmission is always from the ring's head — the oldest unacked byte
// — because that is the byte the peer is waiting for: a hole anywhere
// else is behind it in sequence and delivers the moment the head does.
// There are two cues, and they resend different amounts. The timer
// (tcp_poll) is the slow one — nothing heard for a whole RTO — and it
// says nothing about what else was lost, so the cursor goes back to the
// head and everything outstanding is sent again, in order, under slow
// start. Three duplicate acks (tcp_input) is the fast one, and the reason
// a loss under a working connection costs one round trip and not a
// timeout: every segment that lands past the hole makes the peer repeat
// where it is, three repeats cannot be reordering, and the head alone is
// resent. A persist probe is neither: it offers one unit past a shut
// window and has its own ACK eligibility (probe_seq). TCP_SENDER.md holds
// the timer and recovery invariants.

// One clean round-trip sample, in ticks — Jacobson/Karels 1988, in the
// paper's own integer form (RFC 6298 §2.3 says the same in reals):
// err = r - srtt; srtt += err/8; rttvar += (|err| - rttvar)/4; timer =
// srtt + 4·rttvar. With srtt kept ×8 and rttvar ×4 the divisions are
// shifts of the stored values and the 4· is free. A sample of zero ticks
// is real on a virtual wire — the ack came back inside one tick — and the
// floor is what keeps the timer honest there.
static void tcp_rtt_sample(tcp_conn_t* c, uint32_t r)
{
	if (c->rtt_samples == 0)
	{
		c->srtt_x8   = r << 3;
		c->rttvar_x4 = r << 1;       // rttvar = r/2, ×4
	}
	else
	{
		int32_t err = (int32_t)r - (int32_t)(c->srtt_x8 >> 3);
		c->srtt_x8 = (uint32_t)((int32_t)c->srtt_x8 + err);
		if (err < 0)
			err = -err;
		err -= (int32_t)(c->rttvar_x4 >> 2);
		c->rttvar_x4 = (uint32_t)((int32_t)c->rttvar_x4 + err);
	}
	uint32_t rto = (c->srtt_x8 >> 3) + (c->rttvar_x4 > 1 ? c->rttvar_x4 : 1);  // G = one tick
	if (rto < TCP_RTO_MIN_TICKS)
		rto = TCP_RTO_MIN_TICKS;
	if (rto > TCP_RTO_MAX_TICKS)
		rto = TCP_RTO_MAX_TICKS;
	c->rto = rto;
	c->rto_backed_off = false;
	c->rtt_samples++;
	kTcpStats.rtt_samples++;
	printd(DEBUG_NET, "tcp: rtt %u ticks -> srtt_x8 %u rttvar_x4 %u rto %u ticks\n",
	       r, c->srtt_x8, c->rttvar_x4, c->rto);
}

// A fresh attempt into an idle sender or an advancing ACK starts the RTO.
// Fast retransmission also restarts it; adding a tail to a flight does not.
static void tcp_rto_arm(tcp_conn_t* c)
{
	if (!c->rto_backed_off)
		c->rto_ticks = c->rto;
	c->send_timer = TCP_TIMER_RETRANSMIT;
	c->send_deadline = kTicksSinceStart + c->rto_ticks;
}

static uint32_t tcp_persist_interval(const tcp_conn_t* c)
{
	uint32_t next = c->persist_ticks ? c->persist_ticks * 2 :
	                (c->rto > TCP_PERSIST_MIN_TICKS ? c->rto : TCP_PERSIST_MIN_TICKS);
	return next > TCP_RTO_MAX_TICKS ? TCP_RTO_MAX_TICKS : next;
}

// Start the round-trip stopwatch on a segment ending at `seq_end`, if none
// is running: one segment is timed at a time, and the ack that reaches
// seq_end stops it. A retransmission of ANYTHING cancels it (Karn's rule,
// tcp_retransmit_head) — the ack could be for either copy.
static void tcp_rtt_start(tcp_conn_t* c, uint32_t seq_end)
{
	if (c->rtt_timing)
		return;
	c->rtt_timing = true;
	c->rtt_seq = seq_end;
	c->snd_sent_at = kTicksSinceStart;
}

// The ring's bytes, `off` past its head, copied out contiguous — a
// segment's payload may wrap the ring's end.
static void tcp_snd_copy_out(const tcp_conn_t* c, uint32_t off, uint8_t* dst, uint32_t len)
{
	uint32_t at = (c->snd_head + off) % TCP_SND_BUF;
	uint32_t first = TCP_SND_BUF - at;
	if (first > len)
		first = len;
	memcpy(dst, c->snd_buf + at, first);
	if (len > first)
		memcpy(dst + first, c->snd_buf, len - first);
}

// Send the ring's bytes [off, off+len) as one segment, the FIN riding it
// if the caller says so. Output and recovery each check whether its sequence
// unit fits the current peer window. The ACK bit rides data: there is something to
// acknowledge once the handshake is done.
// `push` marks the segment that carries the last byte queued: the peer's
// receiver need not wait for another before it acknowledges (ours does not,
// tcp_ack_in_order).
static ipv4_tx_t tcp_send_data_segment(tcp_conn_t* c, uint32_t off, uint32_t len, bool fin, bool push)
{
	uint8_t payload[TCP_MSS];
	tcp_snd_copy_out(c, off, payload, len);
	uint8_t flags = TCP_ACK;
	if (fin)
		flags |= TCP_FIN;
	if (push)
		flags |= TCP_PSH;
	return tcp_send_segment(c, c->snd_una + off, flags, payload, (uint16_t)len, false);
}

// The opening SYN: no ACK bit (there is nothing yet to acknowledge, and a
// listener answers a SYN+ACK it never asked for with RST), the MSS option,
// and one sequence number consumed — that is what makes a SYN
// acknowledgeable at all, and why the handshake's numbers are always off
// by one from what you first expect. It is submitted under the same loss
// policy as data and FIN: a SYN the driver dropped is on the books and
// the timer resends it. Caller holds c->lock.
static void tcp_send_syn(tcp_conn_t* c)
{
	if (tcp_send_segment(c, c->snd_nxt, TCP_SYN, NULL, 0, true) == IPV4_TX_INVALID)
		return;
	c->snd_nxt++;
	c->snd_max = c->snd_nxt;
	tcp_rto_arm(c);
	tcp_rtt_start(c, c->snd_max);
}

// The passive side's half of the handshake: our SYN acknowledging theirs.
// It consumes a sequence number and arms the same timer a SYN does, so a
// lost SYN-ACK is resent by the clock like anything else.
static void tcp_send_syn_ack(tcp_conn_t* c)
{
	if (tcp_send_segment(c, c->snd_nxt, TCP_SYN | TCP_ACK, NULL, 0, true) == IPV4_TX_INVALID)
		return;
	c->snd_nxt++;
	c->snd_max = c->snd_nxt;
	tcp_rto_arm(c);
	tcp_rtt_start(c, c->snd_max);
}

// May this connection put data on the wire? Established, or closing in a
// way that still owes the peer bytes already written (our FIN goes out
// behind them). SYN_SENT has only the SYN to send and TIME_WAIT/CLOSED
// have nothing; a stripped conn has no ring at all.
static bool tcp_may_send_data(const tcp_conn_t* c)
{
	return !c->stripped &&
	       (c->state == TCP_ESTABLISHED || c->state == TCP_CLOSE_WAIT ||
	        c->state == TCP_FIN_WAIT_1 || c->state == TCP_CLOSING ||
	        c->state == TCP_LAST_ACK);
}

// Select the timer from protocol state. Probe responses do not restart the
// persist deadline: answered and unanswered probes follow the same cadence.
static void tcp_send_clock(tcp_conn_t* c, bool restart)
{
	if (c->state == TCP_CLOSED || c->state == TCP_TIME_WAIT)
	{
		c->send_timer = TCP_TIMER_IDLE;
		return;
	}
	bool pending = c->snd_count || (c->snd_fin && seq_leq(c->snd_una, c->snd_fin_seq));
	if (c->state != TCP_SYN_SENT && c->snd_wnd == 0 && pending)
	{
		if (c->send_timer != TCP_TIMER_PERSIST)
		{
			c->persist_ticks = 0;   // a fresh wait starts at the floor, not the last doubling
			c->persist_ticks = tcp_persist_interval(c);
			c->send_deadline = kTicksSinceStart + c->persist_ticks;
			c->send_timer = TCP_TIMER_PERSIST;
			c->snd_nxt = c->snd_una;
			c->rtt_timing = false;
			if (c->fast_recovery)
				c->cwnd = c->ssthresh;
			c->fast_recovery = false;
			c->dup_acks = 0;
			c->limited_bytes = 0;
		}
		return;
	}
	if (c->send_timer == TCP_TIMER_PERSIST)
	{
		c->send_timer = TCP_TIMER_IDLE;
		c->persist_ticks = 0;
	}
	if (!tcp_unacked(c))
		c->send_timer = TCP_TIMER_IDLE;
	else if (restart || c->send_timer != TCP_TIMER_RETRANSMIT)
		tcp_rto_arm(c);
}

// A probe offers one sequence unit without extending the normal flight.
// Remember its position so an accepted probe may advance the ACK boundary.
static void tcp_probe(tcp_conn_t* c)
{
	if (!tcp_may_send_data(c))
		return;
	ipv4_tx_t how;
	if (c->snd_count)
		how = tcp_send_data_segment(c, 0, 1, false, c->snd_count == 1);
	else if (c->snd_fin && c->snd_una == c->snd_fin_seq)
		how = tcp_send_segment(c, c->snd_una, TCP_FIN | TCP_ACK, NULL, 0, false);
	else
		return;
	if (how == IPV4_TX_INVALID)
		return;
	tcp_note_parked(c, how);
	c->probe_pending = true;
	c->probe_seq = c->snd_una;
	c->rtt_timing = false;
	kTcpStats.window_probes++;
	printd(DEBUG_NET, "tcp: zero-window probe to %u.%u.%u.%u:%u (%u bytes waiting%s, after %u ticks)\n",
	       NET_IPV4_OCTETS(c->peer_ip), c->peer_port, c->snd_count,
	       c->snd_count ? "" : ", a FIN", c->persist_ticks);
}

static void tcp_note_data_send(tcp_conn_t* c)
{
	c->data_sent = true;
	c->last_data_sent = kTicksSinceStart;
}

// Put as much of the ring as both windows allow on the wire from the
// cursor, then the FIN if one is queued and everything before it has gone.
// Called under c->lock wherever room opens: a write queued bytes, an ack
// retired some, the peer's window grew. After a timeout the cursor sits
// back at the head and this same pass is the go-back-N recovery, paced by
// slow start; FlightSize still uses snd_max. limited_allowance is supplied
// only by the first two duplicate ACK events, and each such event may
// solicit at most one new segment (RFC 3042: each duplicate says a segment
// LEFT the network, and a loss near the end of a window would otherwise
// never collect the third duplicate that cues fast retransmit).
//
// SENDER-SIDE SILLY WINDOW AVOIDANCE (RFC 1122 §4.2.3.4), the sender's
// half of the rule tcp_window keeps for the receiver: with data in flight,
// a segment goes out only if it is a FULL one or it EMPTIES the ring — a
// 200-byte segment into a window that has 200 bytes left, with 60KB queued
// behind it, is a stream of tinygrams paced by the peer's reads. With
// nothing AHEAD OF THE CURSOR — an empty flight, or the first resend
// after a timeout — the rule yields to progress: whatever the window
// allows goes, because waiting for a full segment's worth of window when
// no segment of this pass can earn an ack is waiting for nothing.
//
// THE FIN IS A SEQUENCE NUMBER TOO, and it has to fit the peer's window
// like any byte: a FIN one past the window's edge is dropped at the door
// (RFC 793 §3.9's acceptability test), so it rides a segment only if the
// window has a unit to spare past the data, and goes bare only if its unit
// is inside the window. Otherwise it waits for the ack that widens the
// window, or rides the persist probe.
static void tcp_output(tcp_conn_t* c, uint32_t limited_allowance)
{
	if (!tcp_may_send_data(c))
		return;
	tcp_send_clock(c, false);
	if (c->send_timer == TCP_TIMER_PERSIST)
		return;
	// Under the ARP hold with the parked unit still unacknowledged, a
	// further segment would replace it in the waiting room. That unit's
	// ACK or the RTO resumes output, so nothing queued here is stranded:
	// an unacknowledged flight keeps the retransmit timer armed. With
	// nothing unacknowledged the hold is moot, and the first SENT unit of
	// this pass clears it.
	if (c->arp_hold && tcp_unacked(c))
		return;
	if (!tcp_unacked(c) && c->data_sent &&
	    kTicksSinceStart - c->last_data_sent >= c->rto)
	{
		uint32_t restart = TCP_INIT_CWND_SEGMENTS * (uint32_t)c->snd_mss;
		if (c->cwnd > restart)
			c->cwnd = restart;
	}
	uint32_t window = c->cwnd + limited_allowance;
	if (window > c->snd_wnd)
		window = c->snd_wnd;
	uint32_t off = c->snd_nxt - c->snd_una;
	bool stop = false;
	while (off < c->snd_count && off < window)
	{
		uint32_t unsent = c->snd_count - off;
		uint32_t chunk = unsent < c->snd_mss ? unsent : c->snd_mss;
		if (chunk > window - off)
			chunk = window - off;
		// Sender SWS avoidance yields to progress when no segment in
		// this pass can earn an ACK, including the first RTO resend.
		if (off && chunk < c->snd_mss && chunk < unsent)
			break;
		bool resend = seq_lt(c->snd_nxt, c->snd_max) ||
		              (c->probe_pending && c->snd_nxt == c->probe_seq);
		bool fin = c->snd_fin && off + chunk == c->snd_count && off + chunk < window;
		ipv4_tx_t how = tcp_send_data_segment(c, off, chunk, fin, off + chunk == c->snd_count);
		if (how == IPV4_TX_INVALID)
			return;
		if (resend)
		{
			c->rtt_timing = false;
			c->retransmits++;
			kTcpStats.retransmits++;
		}
		else
			tcp_rtt_start(c, c->snd_nxt + chunk);
		if (limited_allowance && !seq_lt(c->snd_nxt, c->snd_max))
			c->limited_bytes += chunk;
		// The send-side twin of TCPRX: every term of throughput = window /
		// round trip, per segment, so one DEBUG_NET boot answers "which
		// window held the upload back" without theorizing first.
		printd(DEBUG_NET, "TCPTX t=%lu seq=%u len=%u off=%u queued=%u wnd=%u cwnd=%u%s%s\n",
		       kTicksSinceStart, c->snd_nxt, chunk, off + chunk, unsent - chunk,
		       c->snd_wnd, c->cwnd, resend ? " resend" : "",
		       how == IPV4_TX_SENT ? "" : how == IPV4_TX_PARKED ? " parked" : " dropped");
		tcp_note_data_send(c);
		c->snd_nxt += chunk;
		off += chunk;
		if (fin)
		{
			c->snd_fin_sent = true;
			c->snd_nxt++;
		}
		if (seq_gt(c->snd_nxt, c->snd_max))
			c->snd_max = c->snd_nxt;
		// A local drop is committed like a lost packet. Stop the burst
		// so a full queue or unresolved neighbour is not flooded, and
		// hold later passes off a parked unit until ARP has had its turn.
		tcp_note_parked(c, how);
		stop = how != IPV4_TX_SENT || limited_allowance != 0;
		if (stop || fin)
			break;
	}
	if (!stop && c->snd_fin && c->snd_nxt == c->snd_fin_seq && off < c->snd_wnd)
	{
		bool resend = c->snd_fin_sent || (c->probe_pending && c->probe_seq == c->snd_fin_seq);
		ipv4_tx_t how = tcp_send_segment(c, c->snd_nxt, TCP_FIN | TCP_ACK, NULL, 0, false);
		if (how == IPV4_TX_INVALID)
			return;
		tcp_note_parked(c, how);
		if (resend)
		{
			c->rtt_timing = false;
			c->retransmits++;
			kTcpStats.retransmits++;
		}
		c->snd_fin_sent = true;
		c->snd_nxt++;
		if (seq_gt(c->snd_nxt, c->snd_max))
			c->snd_max = c->snd_nxt;
	}
	tcp_send_clock(c, false);
}

// Recovery sends repeat the oldest submitted unit, respecting a reopened
// peer window. The RTO owns the next attempt even when the driver drops it.
// A parked resend starts the ARP hold like any other unit: the window that
// inflates during fast recovery must not replace it in the waiting room.
static void tcp_retransmit_head(tcp_conn_t* c)
{
	c->rtt_timing = false;
	ipv4_tx_t how;
	if (c->state == TCP_SYN_SENT)
		how = tcp_send_segment(c, c->snd_una, TCP_SYN, NULL, 0, true);
	else if (c->state == TCP_SYN_RECEIVED)
		how = tcp_send_segment(c, c->snd_una, TCP_SYN | TCP_ACK, NULL, 0, true);
	else
	{
		uint32_t flight = tcp_bytes_in_flight(c);
		uint32_t len = flight < c->snd_mss ? flight : c->snd_mss;
		if (len > c->snd_wnd)
			len = c->snd_wnd;
		if (!c->snd_wnd)
			return;
		if (len)
		{
			how = tcp_send_data_segment(c, 0, len,
			                           c->snd_fin_sent && c->snd_una + len == c->snd_fin_seq && len < c->snd_wnd,
			                           len == c->snd_count);
			tcp_note_data_send(c);
		}
		else if (c->snd_fin_sent && c->snd_una == c->snd_fin_seq)
			how = tcp_send_segment(c, c->snd_una, TCP_FIN | TCP_ACK, NULL, 0, false);
		else
			return;
	}
	if (how != IPV4_TX_INVALID)
	{
		tcp_note_parked(c, how);
		c->retransmits++;
		kTcpStats.retransmits++;
		tcp_send_clock(c, true);
	}
}

// Loss has been detected, one way or the other: RFC 5681 §3.1's response.
// Half of what was in flight is the new threshold (never under two
// segments), and cwnd falls to one segment after a timeout (the network
// may be badly congested, and slow start is the way to find out) or to
// the threshold plus the three segments the duplicate acks proved gone
// after a fast retransmit (§3.2 — the pipe is still flowing). The
// threshold moves on the FIRST timeout of a head only: a second timeout
// of the same head would halve again a threshold already taken from this
// very flight.
// Limited-transmit bytes are excluded from the fast-recovery FlightSize —
// they were sent on the duplicates' credit, not the window's.
static void tcp_congestion_loss(tcp_conn_t* c, bool timeout)
{
	uint32_t flight = tcp_bytes_in_flight(c);
	if (!timeout)
		flight = flight > c->limited_bytes ? flight - c->limited_bytes : 0;
	if (!timeout || c->retries == 1)
	{
		uint32_t half = flight / 2;
		uint32_t floor = 2u * c->snd_mss;
		c->ssthresh = half > floor ? half : floor;
	}
	c->cwnd = timeout ? c->snd_mss : c->ssthresh + 3u * c->snd_mss;
}

// cwnd grows on acknowledged new data (RFC 5681 §3.1): by what was acked
// in slow start — doubling per round trip — and by one segment per window
// in congestion avoidance. Capped at the ring, past which a larger window
// could carry nothing.
static void tcp_congestion_grow(tcp_conn_t* c, uint32_t acked)
{
	if (c->cwnd < c->ssthresh)
		c->cwnd += acked < c->snd_mss ? acked : c->snd_mss;
	else
	{
		uint32_t step = (c->snd_mss * c->snd_mss) / c->cwnd;
		c->cwnd += step > 0 ? step : 1;
	}
	if (c->cwnd > TCP_SND_BUF)
		c->cwnd = TCP_SND_BUF;
}

// A refusal to a segment we have no connection for: RST, the protocol's
// "you have the wrong number." Built by hand because there is no conn.
// `local_ip` is the address the refused segment was sent to, so the refusal
// comes from where the peer was talking.
static void tcp_send_rst(net_device_t* dev, uint32_t local_ip, uint32_t peer_ip,
                         uint16_t local_port, uint16_t peer_port, uint32_t seq,
                         uint32_t ack, bool ack_valid)
{
	uint8_t seg[TCP_HDR_MIN];
	net_write16(seg + 0, local_port);
	net_write16(seg + 2, peer_port);
	// RFC 793 §3.4: if their segment carried an ACK, our RST takes ITS
	// number as our sequence; otherwise we send seq 0 and acknowledge what
	// they sent. Getting this backwards makes an RST the peer ignores.
	net_write32(seg + 4, ack_valid ? ack : 0);
	net_write32(seg + 8, seq);
	seg[12] = (TCP_HDR_MIN / 4) << 4;
	seg[13] = ack_valid ? TCP_RST : (TCP_RST | TCP_ACK);
	net_write16(seg + 14, 0);
	net_write16(seg + 16, 0);
	net_write16(seg + 18, 0);

	uint8_t pseudo[12];
	net_write32(pseudo + 0, local_ip);
	net_write32(pseudo + 4, peer_ip);
	pseudo[8] = 0;
	pseudo[9] = IPV4_PROTO_TCP;
	net_write16(pseudo + 10, TCP_HDR_MIN);
	uint32_t sum = net_checksum_add(0, pseudo, sizeof(pseudo));
	sum = net_checksum_add(sum, seg, TCP_HDR_MIN);
	net_write16(seg + 16, net_checksum_fold(sum));

	ipv4_send_from(dev, local_ip, peer_ip, IPV4_PROTO_TCP, seg, TCP_HDR_MIN);
	kTcpStats.segments_out++;
}

// ── The receive ring (a byte STREAM, unlike UDP's datagram slots) ───────────
static void tcp_rcv_store(tcp_conn_t* c, const uint8_t* data, uint16_t len)
{
	for (uint16_t i = 0; i < len && c->rcv_count < TCP_RCV_BUF; i++)
	{
		uint32_t slot = (c->rcv_head + c->rcv_count) % TCP_RCV_BUF;
		c->rcv_buf[slot] = data[i];
		c->rcv_count++;
	}
	c->rx_bytes += len;
}

// ── 2b. REASSEMBLY: the ring is the queue ───────────────────────────────────
//
// A segment ahead of rcv_nxt used to be dropped — legal, and priced by the
// chaos rig at 29 seconds for a 100KB fetch under 30% reordering against 2
// seconds clean, because every early segment was thrown away and sent again
// after the hole it followed. 4.2BSD's receiver (1983) held such segments
// and so does this one, with no queue of its own: the receive ring's free
// space IS the window we advertise, so a segment inside the window has a
// slot in the ring already, at offset seq - rcv_nxt past the in-order bytes.
// That offset is stable — a read moves rcv_head and rcv_count by the same
// amount, and an in-order arrival moves rcv_count and rcv_nxt by the same
// amount, so (rcv_head + rcv_count) always points at where byte rcv_nxt
// belongs. The bytes go into their slot; the list remembers which slots are
// full; and when the gap closes, rcv_count simply grows over them.
//
// An in-order arrival that reaches into a held range overwrites it with
// the same bytes: the peer's stream is one stream, and a sequence number
// names one byte of it.

// Keep an ahead-of-sequence segment: write it into its slot and record the
// range, merging with anything it touches. Everything the caller advertised
// is honoured and nothing more — bytes past the window are not ours to
// hold, and a segment for which no slot is free is dropped, counted.
static void tcp_hold(tcp_conn_t* c, uint32_t seq, const uint8_t* data, uint32_t len)
{
	uint32_t room = tcp_rcv_room(c);    // the edge the peer could have been told, before tcp_window's rounding and SWS floor
	uint32_t wnd_end = c->rcv_nxt + room;
	if (!seq_lt(seq, wnd_end))
	{
		c->out_of_order_dropped++;
		kTcpStats.out_of_order_dropped++;
		return;
	}
	if (seq_gt(seq + len, wnd_end))
		len = wnd_end - seq;                        // the tail beyond our window is the sender's problem
	uint32_t end = seq + len;

	// Where the new range lands in the sorted, disjoint list: `first` is the
	// first range that ends at or after it starts, `last` the first that
	// starts after it ends; everything in [first, last) merges with it into
	// [lo, hi). THE SEGMENT'S OWN seq IS WHAT PLACES ITS BYTES — the merged
	// range may start earlier, at bytes some previous segment already put
	// there, and writing this segment from THAT start shifted it back over
	// them (found by the rig's CRC on the first run, 2026-09-04).
	uint32_t lo = seq, hi = end;
	uint8_t first = 0;
	while (first < c->held_count && seq_lt(c->held[first].seq + c->held[first].len, seq))
		first++;
	uint8_t last = first;
	while (last < c->held_count && seq_leq(c->held[last].seq, end))
	{
		if (seq_lt(c->held[last].seq, lo))
			lo = c->held[last].seq;
		if (seq_gt(c->held[last].seq + c->held[last].len, hi))
			hi = c->held[last].seq + c->held[last].len;
		last++;
	}
	if (first == last && c->held_count == TCP_HELD_MAX)
	{
		c->out_of_order_dropped++;
		kTcpStats.out_of_order_dropped++;
		return;
	}

	// Into the ring, at the offset the sequence number dictates. Done after
	// the slot check so a refused segment leaves no bytes behind.
	uint32_t base = (c->rcv_head + c->rcv_count + (seq - c->rcv_nxt)) % TCP_RCV_BUF;
	for (uint32_t i = 0; i < len; i++)
		c->rcv_buf[(base + i) % TCP_RCV_BUF] = data[i];

	// Replace [first, last) with the merged range.
	uint8_t drop = (uint8_t)(last - first);
	if (drop == 0)
	{
		for (uint8_t i = c->held_count; i > first; i--)
			c->held[i] = c->held[i - 1];
		c->held_count++;
	}
	else if (drop > 1)
	{
		for (uint8_t i = first + 1; i + drop - 1 < c->held_count; i++)
			c->held[i] = c->held[i + drop - 1];
		c->held_count -= (uint8_t)(drop - 1);
	}
	c->held[first].seq = lo;
	c->held[first].len = hi - lo;
	c->out_of_order_held++;
	kTcpStats.out_of_order_held++;
}

// Their FIN, at exactly rcv_nxt: they will send no more. The stream stays
// readable until the buffer drains — THEN read() returns 0.
static void tcp_take_fin(tcp_conn_t* c)
{
	c->rcv_nxt++;            // FIN occupies one sequence number
	c->rcv_fin = true;
	tcp_ack(c);
	if (c->state == TCP_ESTABLISHED)
		c->state = TCP_CLOSE_WAIT;
	else if (c->state == TCP_FIN_WAIT_1)
		c->state = TCP_CLOSING;      // simultaneous close
	else if (c->state == TCP_FIN_WAIT_2)
	{
		// The normal end of a client connection: both sides have said
		// goodbye. TIME_WAIT now guards the port — see tcp_poll for why
		// that wait is not paranoia.
		c->state = TCP_TIME_WAIT;
		c->time_wait_until = kTicksSinceStart + 2 * TCP_MSL_TICKS;
	}
	printd(DEBUG_NET, "tcp: peer %u.%u.%u.%u:%u closed its half\n",
	       NET_IPV4_OCTETS(c->peer_ip), c->peer_port);
}

// rcv_nxt moved: absorb every held range it now reaches, in order, and the
// held FIN if the stream has arrived at it. The bytes are already in place,
// so absorbing a range is arithmetic on rcv_count and rcv_nxt.
static void tcp_absorb_held(tcp_conn_t* c)
{
	while (c->held_count > 0 && seq_leq(c->held[0].seq, c->rcv_nxt))
	{
		uint32_t end = c->held[0].seq + c->held[0].len;
		if (seq_gt(end, c->rcv_nxt))
		{
			uint32_t more = end - c->rcv_nxt;
			uint32_t room = tcp_rcv_room(c);
			if (more > room)
			{
				// Cannot happen: a held range was inside the window when it
				// was held, and the window only moves forward with rcv_nxt.
				// Said loudly rather than trusted silently.
				printd(DEBUG_NET, "tcp: held range past the ring (more=%u room=%u) — truncated\n", more, room);
				more = room;
			}
			c->rcv_count += more;
			c->rcv_nxt += more;
			c->rx_bytes += more;
		}
		for (uint8_t i = 1; i < c->held_count; i++)
			c->held[i - 1] = c->held[i];
		c->held_count--;
	}
	if (c->held_fin && c->rcv_nxt == c->held_fin_seq)
	{
		c->held_fin = false;
		tcp_take_fin(c);
	}
}

// ── 3. THE STATE MACHINE ────────────────────────────────────────────────────
// THE WAKE CONDITIONS, level-triggered and always re-evaluated: a reader
// wakes for bytes, for EOF, or for death; a writer wakes when an ack has
// made room in the ring, or for death. (Same doctrine as pipes — a wake is
// a hint, never a promise, and both sleepers re-test after waking.) The
// doorbell exit below and the tick sweep (tcp_wake_if_ready) ask these
// same two functions, so the two doors cannot drift apart: a writer's
// wait is for RING SPACE, not for an empty flight, and an ack that
// retires part of a full ring is what lets a bulk upload keep the window
// full. The ISLEEP test is part of the condition (see the long note in
// icmp_conn.c): a waiter that registered but has not yet parked must stay
// registered, or its wake is silently dropped and it sleeps the whole
// backstop second. A claimed waiter is unregistered here and woken by the
// caller once the lock is gone. Caller holds c->lock.
static thread_t* tcp_claim_reader_if_ready(tcp_conn_t* c)
{
	// `handles == 0` is a condition too: the last handle closed under a
	// pinned sibling's park, and it wakes to TCP_ERR_CLOSED (tcp.h pins).
	thread_t* r = c->reader;
	if (r == NULL || r->threadState != THREAD_STATE_ISLEEP ||
	    !(c->rcv_count > 0 || c->rcv_fin || c->reset || c->state == TCP_CLOSED ||
	      c->handles == 0))
		return NULL;
	c->reader = NULL;
	return r;
}

static thread_t* tcp_claim_writer_if_ready(tcp_conn_t* c)
{
	thread_t* w = c->writer;
	if (w == NULL || w->threadState != THREAD_STATE_ISLEEP ||
	    !(c->snd_count < TCP_SND_BUF || c->reset || c->state == TCP_CLOSED ||
	      c->handles == 0))
		return NULL;
	c->writer = NULL;
	return w;
}

// WAKE ON ARRIVAL (DOORBELL.md): tcp_input's exit for every path that
// changed something a parked reader or writer is waiting on. tcp_input
// runs in knet, a thread, so it may take the scheduler's queue lock the
// way pipe_read does — which the tick pass it used to run inside could
// not. The conditions are tcp_claim_*_if_ready's, shared with the sweep
// (tcp_wake_if_ready) and evaluated under the connection lock; the wake
// happens after that lock is released so
// the two are never held together, and past the release only the captured
// thread pointers are touched — the conn may be the reaper's by then. The
// sweep stays: it catches a waiter that registered but had not yet parked,
// exactly as it does for pipes. Without this the reader would wake at the
// next tick, and the stream would be tick-bound again, one buffer per tick.
// Caller holds c->lock; this releases it.
static void tcp_input_wake_and_unlock(tcp_conn_t* c, uint64_t irqflags)
{
	thread_t* wake_reader = tcp_claim_reader_if_ready(c);
	thread_t* wake_writer = tcp_claim_writer_if_ready(c);
	spinlock_release_irqrestore(&c->lock, irqflags);
	if (wake_reader) scheduler_wake_isleep_thread(wake_reader);
	if (wake_writer) scheduler_wake_isleep_thread(wake_writer);
}

static tcp_conn_t* tcp_passive_open_locked(net_device_t* dev, tcp_listener_t* l,
                                           uint32_t local_ip,
                                           uint32_t peer_ip, uint16_t peer_port,
                                           uint32_t their_seq, uint16_t their_win,
                                           const uint8_t* opts, size_t opts_len);

void tcp_input(net_device_t* dev, uint32_t src_ip, uint32_t dst_ip,
               const void* seg, uint16_t length)
{
	const uint8_t* p = (const uint8_t*)seg;
	if (length < TCP_HDR_MIN)
		return;

	// Verify the checksum before believing ONE field of this segment.
	uint8_t pseudo[12];
	net_write32(pseudo + 0, src_ip);
	net_write32(pseudo + 4, dst_ip);
	pseudo[8] = 0;
	pseudo[9] = IPV4_PROTO_TCP;
	net_write16(pseudo + 10, length);
	uint32_t sum = net_checksum_add(0, pseudo, sizeof(pseudo));
	sum = net_checksum_add(sum, p, length);
	if (net_checksum_fold(sum) != 0)
	{
		kTcpStats.bad_checksum++;
		return;
	}
	kTcpStats.segments_in++;

	// The address the peer is talking to, for anything this function answers
	// without a conn (an RST, a passive open). ipv4_input has already made
	// 127/8 mean "arrived on lo" and nothing else; on a card dst_ip may be a
	// broadcast, which is never a source, so the machine's address answers.
	uint32_t our_ip = net_ip_is_loopback(dst_ip) ? dst_ip : ipv4_device_config(dev).address;

	uint16_t src_port = net_read16(p + 0);
	uint16_t dst_port = net_read16(p + 2);
	uint32_t seq      = net_read32(p + 4);
	uint32_t ack      = net_read32(p + 8);
	uint16_t hdr_len  = (uint16_t)((p[12] >> 4) * 4);
	uint8_t  flags    = p[13];
	uint16_t win_field = net_read16(p + 14);
	if (hdr_len < TCP_HDR_MIN || hdr_len > length)
		return;
	const uint8_t* data = p + hdr_len;
	uint16_t data_len = (uint16_t)(length - hdr_len);

	// Demux on the FULL four-tuple (their address, their port, our address,
	// our port) — which is what lets two programs on this machine talk to the
	// same server, and the same program talk to two servers, without
	// confusion. Our address is the conn's local_ip, where zero stands for the
	// address assigned to that connection's interface.
	// A tombstone is not a party to anything: its port is back in the
	// draw, so the tuple it shows may belong to a live dial, and the
	// answer to a segment aimed at its dead conversation is "nobody
	// home" below.
	//
	// THE CONN IS PINNED BEFORE THE LIST LOCK DROPS: its lock is taken
	// under the list lock, and the list lock is released without
	// restoring interrupts, so `irqflags` walks across to the conn lock
	// and interrupts stay off for the whole handoff. Every unlink-and-free
	// runs under the list lock (tcp_poll's reap, the tombstone cap's
	// eviction), so a conn found here is either locked by us before the
	// freer takes the list lock — and the freer waits for us — or already
	// gone before we look. Found-then-lock, with a gap between, was a
	// pointer to a conn another core could free (Codex, PR #46).
	tcp_conn_t* c = NULL;
	uint64_t irqflags = spinlock_acquire_irqsave(&kTcpListLock);
	for (tcp_conn_t* t = kTcpConnList; t != NULL; t = t->next)
		if (!t->tombstone && t->dev == dev &&
		    t->local_port == dst_port && t->peer_port == src_port && t->peer_ip == src_ip &&
		    tcp_local_ip(t) == dst_ip)
		{
			c = t;
			spinlock_acquire(&c->lock);
			break;
		}

	if (c == NULL)
	{
		// A bare SYN — no ACK, no RST — at an announced port opens a door:
		// it becomes a passive conn born in SYN_RECEIVED, listed like any
		// other, and our SYN-ACK goes out under its lock. Anything else
		// with nobody home is answered below. A full backlog or passive
		// storage cap drops and counts the SYN; the peer's retry finds the
		// door again if it has opened up by then.
		//
		// ONLY FOR A SYN ADDRESSED TO US BY NAME: ipv4_input also delivers
		// the limited and the subnet broadcast, and a SYN to either would
		// otherwise open a half-open conn on every machine listening on
		// the port — one whose handshake can never complete, since the
		// SYN-ACK comes back from a unicast address the peer never dialed.
		// Sixteen such packets fill a backlog (Codex #101 rd5).
		//
		// And only at a door open on THAT address: a listener announced on
		// 127.0.0.1 does not answer a SYN sent to the machine's LAN address,
		// which is the whole of what announcing on loopback means.
		if ((flags & (TCP_SYN | TCP_ACK | TCP_RST)) == TCP_SYN &&
		    dst_ip == our_ip)
		{
			tcp_listener_t* l = kTcpListenerList;
			while (l != NULL &&
			       (l->port != dst_port || l->closed || (l->ip != 0 && l->ip != dst_ip)))
				l = l->next;
			if (l != NULL)
			{
				c = tcp_passive_open_locked(dev, l, our_ip, src_ip, src_port, seq, win_field,
				                            p + TCP_HDR_MIN, (size_t)(hdr_len - TCP_HDR_MIN));
				if (c == NULL)
				{
					spinlock_release_irqrestore(&kTcpListLock, irqflags);
					return;
				}
				spinlock_acquire(&c->lock);
				spinlock_release(&kTcpListLock);   // irqflags now belongs to c->lock
				tcp_send_syn_ack(c);
				spinlock_release_irqrestore(&c->lock, irqflags);
				return;
			}
		}
		spinlock_release_irqrestore(&kTcpListLock, irqflags);
		// Nobody home. A segment for an unknown connection gets an RST —
		// that is how the far side learns immediately instead of
		// retransmitting into silence (and it is exactly what a closed
		// port answers, which is why "connection refused" is instant).
		kTcpStats.no_connection++;
		if (!(flags & TCP_RST))
			tcp_send_rst(dev, our_ip, src_ip, dst_port, src_port, seq + data_len +
			             (((flags & TCP_SYN) || (flags & TCP_FIN)) ? 1 : 0),
			             ack, (flags & TCP_ACK) != 0);
		return;
	}
	spinlock_release(&kTcpListLock);   // irqflags now belongs to c->lock

	// RST: the conversation is over, right now, no reply. (An RST that
	// arrives for a connection we are still opening means "refused" —
	// dial sees `reset` and counts it when it entombs the attempt.)
	//
	// In SYN_SENT the RST must acknowledge OUR SYN — RFC 793 §3.9 — or it
	// is not ours: a failed dial gives its port back at once, and after
	// enough dials the draw wraps, so a new dial to the same peer can wear
	// the four-tuple of an earlier one whose replies are still on the
	// wire. What tells the incarnations apart is the sequence space —
	// every dial mints a distinct ISS (tcp_initial_seq's serial) — so a
	// stale answer acknowledges a number this connection never sent, and
	// is dropped (Codex, PR #46).
	//
	// Once SYNCHRONIZED the same stranger is judged by RFC 5961 (2010,
	// the blind-reset fix): an RST is honored only at exactly the next
	// sequence number we expect; one merely inside our window earns a
	// "challenge" ACK that tells the real peer where we are and would
	// draw a genuine RST back; anything else is dropped. A SYN in a
	// synchronized state is challenged the same way, never obeyed — a
	// stale SYN+ACK is precisely that — and an ACK for bytes we have not
	// sent is answered and dropped (RFC 793 §3.9). Guarding SYN_SENT
	// alone protected the replacement only until it established; the
	// stragglers do not know the handshake is over.
	bool synchronized = (c->state == TCP_ESTABLISHED || c->state == TCP_FIN_WAIT_1 ||
	                     c->state == TCP_FIN_WAIT_2 || c->state == TCP_CLOSE_WAIT ||
	                     c->state == TCP_CLOSING || c->state == TCP_LAST_ACK ||
	                     c->state == TCP_TIME_WAIT);
	// A bare ACK owed from BEFORE this segment is paid at the end of it
	// (the exit below); one this segment's own handling fails to deliver
	// waits for the next, so a full driver is asked once per arrival.
	bool ack_was_owed = c->ack_owed;
	if (flags & TCP_RST)
	{
		if (c->state == TCP_SYN_SENT && (!(flags & TCP_ACK) || ack != c->snd_nxt))
		{
			printd(DEBUG_NET, "tcp: RST for a SYN this connection did not send (ack 0x%x, ours 0x%x) — dropped\n",
			       ack, c->snd_nxt);
			spinlock_release_irqrestore(&c->lock, irqflags);
			return;
		}
		// Half-open: only the peer that sent the SYN we answered can
		// withdraw it, and its RST sits at exactly the number we expect
		// next (RFC 793 §3.9's acceptability test, held to the strict
		// reading a synchronized state gets below).
		if (c->state == TCP_SYN_RECEIVED && seq != c->rcv_nxt)
		{
			printd(DEBUG_NET, "tcp: RST at seq 0x%x for a half-open conn expecting 0x%x — dropped\n",
			       seq, c->rcv_nxt);
			spinlock_release_irqrestore(&c->lock, irqflags);
			return;
		}
		if (synchronized && seq != c->rcv_nxt)
		{
			bool in_window = seq_geq(seq, c->rcv_nxt) && seq_lt(seq, c->rcv_nxt + tcp_window(c));
			printd(DEBUG_NET, "tcp: RST at seq 0x%x, expected 0x%x — %s\n",
			       seq, c->rcv_nxt, in_window ? "challenged" : "dropped");
			if (in_window)
				tcp_ack(c);
			spinlock_release_irqrestore(&c->lock, irqflags);
			return;
		}
		kTcpStats.resets_received++;
		tcp_abort(c);
		// Logged under the lock: past the release the conn is the
		// reaper's to free, and nothing here may read it again. A
		// parked reader or writer is waiting on exactly this death, so
		// it leaves through the wake exit like data and FIN do.
		printd(DEBUG_NET, "tcp: connection to %u.%u.%u.%u:%u reset by some jerk :-P\n",
		       NET_IPV4_OCTETS(c->peer_ip), c->peer_port);
		tcp_input_wake_and_unlock(c, irqflags);
		return;
	}

	if (synchronized && (flags & TCP_SYN))
	{
		printd(DEBUG_NET, "tcp: SYN in a synchronized state from %u.%u.%u.%u:%u — challenged\n",
		       NET_IPV4_OCTETS(c->peer_ip), c->peer_port);
		tcp_ack(c);
		spinlock_release_irqrestore(&c->lock, irqflags);
		return;
	}
	// Normal submissions and an offered probe are the ACK boundary. A
	// probe does not become normal flight unless the peer accepts it.
	uint32_t ack_limit = c->snd_max;
	if (c->probe_pending && seq_gt(c->probe_seq + 1, ack_limit))
		ack_limit = c->probe_seq + 1;
	if (synchronized && (flags & TCP_ACK) && seq_gt(ack, ack_limit))
	{
		tcp_ack(c);
		spinlock_release_irqrestore(&c->lock, irqflags);
		return;
	}

	// What the window field means is the peer's shift applied to it —
	// except on a SYN, whose field is raw because the shift is what the SYN
	// is negotiating (RFC 7323 §2.2). snd_wscale is 0 until that SYN has
	// been parsed, so the order here is right for the SYN-ACK too.
	uint32_t win = tcp_window_scaled(win_field, (flags & TCP_SYN) ? 0 : c->snd_wscale);

	// Retain the newest window announcement using both sequence spaces.
	// A reordered data segment can carry a current ACK but an old window.
	uint32_t old_wnd = c->snd_wnd;
	if ((flags & TCP_ACK) && seq_geq(ack, c->snd_una) &&
	    (c->state == TCP_SYN_SENT || seq_gt(seq, c->snd_wl1) ||
	     (seq == c->snd_wl1 && seq_geq(ack, c->snd_wl2))))
	{
		c->snd_wnd = win;
		c->snd_wl1 = seq;
		c->snd_wl2 = ack;
	}

	// A handshake completed on an announced port wakes the listener's
	// parked reader — claimed under the listener's lock at the moment the
	// conn is queued, woken at the exit below once every lock is released
	// (the discipline tcp_input_wake_and_unlock follows for readers).
	thread_t* wake_acceptor = NULL;

	switch (c->state)
	{
		case TCP_SYN_SENT:
			// The handshake's middle packet. Their SYN carries THEIR
			// starting sequence number; acknowledging it (rcv_nxt = their
			// seq + 1, because SYN counts as a byte) completes the
			// three-way handshake and opens the stream.
			//
			// The ACK must be EXACTLY our SYN's successor: only the SYN is
			// outstanding, and anything else acknowledges a segment this
			// connection never sent — a previous incarnation's, when the
			// port draw has wrapped onto a tuple whose replies are still
			// in flight (the RST rule above says why that is reachable).
			// RFC 793 §3.9: an unacceptable ACK in SYN_SENT is answered
			// with RST at its own number and dropped, and we stay put;
			// our own SYN's answer is still coming. `>=` here let a stale
			// SYN+ACK complete a handshake it was never part of.
			if ((flags & TCP_ACK) && ack != c->snd_nxt)
			{
				printd(DEBUG_NET, "tcp: SYN_SENT answer acks 0x%x, ours is 0x%x — a stale incarnation, RST\n",
				       ack, c->snd_nxt);
				spinlock_release_irqrestore(&c->lock, irqflags);
				tcp_send_rst(dev, our_ip, src_ip, dst_port, src_port, 0, ack, true);
				return;
			}
			if ((flags & TCP_SYN) && (flags & TCP_ACK))
			{
				c->rcv_nxt = seq + 1;
				c->snd_una = ack;        // the SYN is acknowledged
				c->recover_valid = false;
				c->send_timer = TCP_TIMER_IDLE;
				c->retries = 0;          // and refills the budget a resent SYN spent — progress, like any new ack
				c->rto_backed_off = false;
				if (c->rtt_timing)       // and the handshake is the first round trip measured (not if the SYN was resent — Karn)
				{
					c->rtt_timing = false;
					tcp_rtt_sample(c, (uint32_t)(kTicksSinceStart - c->snd_sent_at));
				}
				c->state = TCP_ESTABLISHED;
				kTcpStats.connections_opened++;

				// The SYN's option space is the one negotiation TCP does:
				// their MSS, and their window shift (tcp_options.h). The
				// parser reports what was said; what to make of it is
				// decided here, out loud.
				tcp_syn_options_t said;
				tcp_syn_options_parse(p + TCP_HDR_MIN, hdr_len - TCP_HDR_MIN, &said);
				c->snd_mss = 536;        // RFC 879's floor when nobody says otherwise
				if (said.mss >= TCP_SND_MSS_MIN)   // tcp.h: a smaller one is refused, the floor stands
					c->snd_mss = said.mss;
				else if (said.mss)
					printd(DEBUG_NET, "tcp: %u.%u.%u.%u:%u advertised MSS %u — refused, using %u\n",
					       NET_IPV4_OCTETS(c->peer_ip), c->peer_port, said.mss, c->snd_mss);
				if (c->snd_mss > TCP_MSS)
					c->snd_mss = TCP_MSS;   // never send more than WE can build
				// Scaling is in force only if both sides asked; we always
				// do, so their answer decides. A shift past the RFC's
				// ceiling is an error on their side and 14 is used, said
				// aloud rather than silently.
				if (said.wscale_sent)
				{
					c->snd_wscale = said.wscale;
					if (c->snd_wscale > TCP_WSCALE_MAX)
					{
						printd(DEBUG_NET, "tcp: %u.%u.%u.%u:%u offered window shift %u — over the ceiling, using %u\n",
						       NET_IPV4_OCTETS(c->peer_ip), c->peer_port, c->snd_wscale, TCP_WSCALE_MAX);
						c->snd_wscale = TCP_WSCALE_MAX;
					}
					c->rcv_wscale = TCP_RCV_WSCALE;
				}
				c->cwnd = TCP_INIT_CWND_SEGMENTS * (uint32_t)c->snd_mss;
				c->ssthresh = TCP_SND_BUF;  // slow start all the way up, until loss says otherwise

				tcp_ack(c);
				printd(DEBUG_NET, "tcp: established with %u.%u.%u.%u:%u (their mss %u, win %u, shifts %u/%u)\n",
				       NET_IPV4_OCTETS(c->peer_ip), c->peer_port, c->snd_mss, win,
				       c->snd_wscale, c->rcv_wscale);
			}
			break;

		case TCP_SYN_RECEIVED:
			// The handshake's last packet, from the passive side. Their SYN
			// again means our SYN-ACK was lost (or is still in flight) —
			// answer it again; a SYN at any other number is a stranger,
			// and gets the same challenge a synchronized state gives.
			if (flags & TCP_SYN)
			{
				if (seq + 1 == c->rcv_nxt)
					tcp_retransmit_head(c);
				else
					tcp_ack(c);
				break;
			}
			if (!(flags & TCP_ACK))
				break;
			// The segment must be ACCEPTABLE before its ACK completes the
			// handshake (RFC 793 §3.9 checks the sequence first): the ACK
			// that finishes a passive open sits at exactly rcv_nxt — the byte
			// after their SYN. A stale or forged packet carrying the right
			// ack number but a sequence outside our window must NOT establish
			// the connection and make accept hand out a stream that never
			// validly shook hands (Codex #101 rd4). Re-announce and stay put.
			if (seq != c->rcv_nxt)
			{
				printd(DEBUG_NET, "tcp: SYN_RECEIVED ack at seq 0x%x, expected 0x%x — out of window, dropped\n",
				       seq, c->rcv_nxt);
				tcp_ack(c);
				spinlock_release_irqrestore(&c->lock, irqflags);
				return;
			}
			// The ACK must be EXACTLY our SYN-ACK's successor — the same
			// rule SYN_SENT applies to its answer, for the same reason: an
			// incarnation of this tuple whose replies still roam the wire
			// acknowledges a number this conn never sent (RFC 793 §3.9:
			// RST at its own number, and the half-open conn stays put).
			if (ack != c->snd_nxt)
			{
				printd(DEBUG_NET, "tcp: SYN_RECEIVED answer acks 0x%x, ours is 0x%x — a stale incarnation, RST\n",
				       ack, c->snd_nxt);
				spinlock_release_irqrestore(&c->lock, irqflags);
				tcp_send_rst(dev, our_ip, src_ip, dst_port, src_port, 0, ack, true);
				return;
			}
			c->snd_una = ack;
			c->recover_valid = false;
			c->send_timer = TCP_TIMER_IDLE;
			c->retries = 0;
			c->rto_backed_off = false;
			if (c->rtt_timing)
			{
				c->rtt_timing = false;
				tcp_rtt_sample(c, (uint32_t)(kTicksSinceStart - c->snd_sent_at));
			}
			c->state = TCP_ESTABLISHED;
			kTcpStats.connections_accepted++;
			// Onto the listener's queue, unless the listener let go of this
			// conn while the handshake was in flight (a close disowns and
			// aborts, so a conn still owned here is one it still wants).
			// Queued conns keep their backlog slot until read out.
			{
				tcp_listener_t* l = c->listener;
				if (l != NULL)
				{
					spinlock_acquire(&l->lock);
					if (c->listener == l)
					{
						c->accept_next = NULL;
						if (l->queue_tail != NULL)
							l->queue_tail->accept_next = c;
						else
							l->queue_head = c;
						l->queue_tail = c;
						l->accepted++;
						thread_t* w = l->waiter;
						if (w != NULL && w->threadState == THREAD_STATE_ISLEEP)
						{
							l->waiter = NULL;
							wake_acceptor = w;
						}
					}
					spinlock_release(&l->lock);
				}
			}
			printd(DEBUG_NET, "tcp: accepted %u.%u.%u.%u:%u on port %u (their mss %u, win %u, shifts %u/%u)\n",
			       NET_IPV4_OCTETS(c->peer_ip), c->peer_port, c->local_port, c->snd_mss, win,
			       c->snd_wscale, c->rcv_wscale);
			// FALL THROUGH: the ACK that completes a handshake may carry the
			// peer's first bytes, and the established handling below takes
			// them (its ack arithmetic finds nothing new to retire — snd_una
			// already equals the ack — and moves on to the data).
			/* fall through */

		case TCP_ESTABLISHED:
		case TCP_FIN_WAIT_1:
		case TCP_FIN_WAIT_2:
		case TCP_CLOSE_WAIT:
		case TCP_CLOSING:
		case TCP_LAST_ACK:
		{
			// (a) Their acknowledgement. NEW GROUND — an ack past snd_una —
			// retires ring bytes: the head moves up, the clock restarts if
			// anything is still out and stops if not, the stopwatch samples
			// if this ack covers the segment it was timing, cwnd grows, and
			// progress is proof of life so the spent retries do not count
			// against what remains. Retirement is independent of the output
			// cursor, and a probe accepted beyond snd_max commits its
			// offered unit here. An ack that only REPEATS snd_una, with
			// data of ours still out, carrying nothing and moving no window,
			// is the peer saying a segment landed past a hole (RFC 5681
			// §2's definition of a duplicate): three of them cannot be
			// reordering, so the head is resent without waiting for the
			// timer, and each one after that means one more segment left
			// the network, so cwnd inflates by one to keep the pipe full
			// until the new ack deflates it (§3.2). A repeated ack under a
			// ZERO window is not a duplicate — it is the peer answering a
			// probe, and a probe answered is the window still shut, not a
			// loss.
			uint32_t limited_allowance = 0;
			if ((flags & TCP_ACK) && seq_gt(ack, c->snd_una))
			{
				uint32_t acked = ack - c->snd_una;
				uint32_t ring_acked = acked < c->snd_count ? acked : c->snd_count;
				bool fin_acked = c->snd_fin && seq_gt(ack, c->snd_fin_seq);
				c->snd_head = (c->snd_head + ring_acked) % TCP_SND_BUF;
				c->snd_count -= ring_acked;
				c->snd_una = ack;
				if (seq_gt(ack, c->snd_max))
					c->snd_max = ack;
				if (seq_lt(c->snd_nxt, ack))
					c->snd_nxt = ack;
				c->probe_pending = false;
				// Progress ends the backoff (4.4BSD's t_rxtshift = 0): the
				// peer is answering, so the next timeout is the estimator's
				// again, not the doubled one. Karn's rule is about SAMPLING
				// and stays — a resent segment's ack still teaches nothing.
				// Kept until a clean sample instead, the doubled timer sat
				// at 3.7s on the rig's delay+loss leg and charged a tail
				// loss all of it: a windowed sender under loss rarely goes
				// a whole window without a resend, so the sample it waited
				// for rarely came. The retry budget refills on the same
				// evidence — it is what the exhaustion branch spends.
				c->rto_backed_off = false;
				c->retries = 0;
				c->limited_bytes = 0;
				if (c->detached)
					c->detached_deadline = kTicksSinceStart + TCP_DETACHED_IDLE_TICKS;
				if (c->rtt_timing && seq_geq(ack, c->rtt_seq))
				{
					c->rtt_timing = false;
					tcp_rtt_sample(c, (uint32_t)(kTicksSinceStart - c->snd_sent_at));
				}
				if (c->fast_recovery && seq_lt(ack, c->recover))
				{
					// RFC 6582 partial deflation: sub-MSS progress does not
					// earn a full segment's artificial recovery credit.
					c->cwnd = c->cwnd > ring_acked ? c->cwnd - ring_acked : 0;
					if (ring_acked >= c->snd_mss)
						c->cwnd += c->snd_mss;
					if (c->cwnd == 0)
						c->cwnd = 1;
					tcp_retransmit_head(c);
				}
				else
				{
					if (c->fast_recovery)
						c->cwnd = c->ssthresh;
					else if (ring_acked)
						tcp_congestion_grow(c, ring_acked);
					c->fast_recovery = false;
					c->dup_acks = 0;
				}
				// A recovery mark is valid only while its flight is still
				// outstanding; retiring it prevents a stale half-space
				// comparison after gigabytes of loss-free progress.
				if (c->recover_valid && seq_geq(ack, c->recover))
					c->recover_valid = false;
				if (fin_acked)
				{
					c->snd_fin_sent = true;
					if (c->state == TCP_FIN_WAIT_1)
						c->state = TCP_FIN_WAIT_2;
					else if (c->state == TCP_CLOSING)
					{
						c->state = TCP_TIME_WAIT;
						c->time_wait_until = kTicksSinceStart + 2 * TCP_MSL_TICKS;
					}
					else if (c->state == TCP_LAST_ACK)
						c->state = TCP_CLOSED;
				}
				tcp_send_clock(c, true);
			}
			else if ((flags & TCP_ACK) && ack == c->snd_una && tcp_bytes_in_flight(c) &&
			         data_len == 0 && !(flags & (TCP_SYN | TCP_FIN)) &&
			         win == old_wnd && c->snd_wnd != 0)
			{
				if (c->dup_acks != 255)
					c->dup_acks++;
				if (!c->fast_recovery && c->dup_acks < 3 && c->snd_nxt == c->snd_max)
					limited_allowance = c->dup_acks * (uint32_t)c->snd_mss;
				else if (!c->fast_recovery && c->dup_acks == 3)
				{
					// Duplicates while the head is still BELOW the last
					// recovery mark — the go-back-N resends after a timeout,
					// which the peer largely already holds, each draw one —
					// are not a loss signal (RFC 6582 §3.2 step 1B). Count
					// them down again and wait for the timer or real
					// progress. AT the mark they are: `recover` is the
					// exclusive end of what was out when recovery began, so
					// a head sitting exactly there is the first segment of
					// the next window, and only data past it can be drawing
					// duplicates — a real hole, found the fast way.
					if (c->recover_valid && seq_lt(c->snd_una, c->recover))
						c->dup_acks = 0;
					else
					{
						c->recover = c->snd_max;
						c->recover_valid = true;
						c->fast_recovery = true;
						tcp_congestion_loss(c, false);
						c->limited_bytes = 0;
						// The resend restarts the clock (tcp_retransmit_head):
						// left on the original send's deadline, a third
						// duplicate arriving late in the interval would let
						// the timer fire before the resend's ack could come
						// back, and a timeout would undo the recovery that
						// had just found the loss the fast way.
						tcp_retransmit_head(c);
						kTcpStats.fast_retransmits++;
						printd(DEBUG_NET, "tcp: fast retransmit to %u.%u.%u.%u:%u (seq 0x%x, cwnd %u)\n",
						       NET_IPV4_OCTETS(c->peer_ip), c->peer_port, c->snd_una, c->cwnd);
					}
				}
				else if (c->fast_recovery)
				{
					c->cwnd += c->snd_mss;
					if (c->cwnd > TCP_SND_BUF)
						c->cwnd = TCP_SND_BUF;
				}
			}

			// (b) Their data. In order, it goes into the ring and rcv_nxt
			// advances over it and over whatever held ranges it now reaches;
			// ahead of us, it is held in its slot (tcp_hold); behind us, it
			// is a duplicate. A segment that starts behind us and reaches
			// past us is a retransmission overlapping bytes we took — a
			// sender resends from its oldest unacknowledged byte, which
			// may sit inside a segment we took part of, and RFC 793 §3.9
			// says trim — so its tail is in-order data.
			bool resent = false;
			if (data_len && seq_lt(seq, c->rcv_nxt) && seq_gt(seq + data_len, c->rcv_nxt))
			{
				uint32_t old = c->rcv_nxt - seq;
				data += old;
				data_len = (uint16_t)(data_len - old);
				seq = c->rcv_nxt;
				resent = true;
			}
			if (data_len)
			{
				if (seq == c->rcv_nxt)
				{
					// Read before the absorb below can close it.
					bool hole = c->held_count != 0 || c->held_fin;
					bool silence = kTicksSinceStart - c->rcv_data_tick >= TCP_ACK_SILENCE_TICKS;
					c->rcv_data_tick = kTicksSinceStart;
					uint32_t room = tcp_rcv_room(c);   // the ring, or the 64KB an unscaled peer was told
					uint16_t take = data_len < room ? data_len : room;
					tcp_rcv_store(c, data, take);
					c->rcv_nxt += take;
					tcp_absorb_held(c);
					// The receive-path trace, and the reason it is
					// permanent rather than a debugging leftover: this
					// stack moves ~1.7 KB/s on a 100BASE-TX link (measured
					// on the P5, 2026-08-16, with ZERO retransmits — so
					// nothing is being lost, the sender is simply not
					// being let go). Throughput on a healthy connection is
					// window over round-trip, and every term of that is on
					// this line. One boot with DEBUG_NET and a transfer
					// answers "where did the window go" without anybody
					// having to theorize about it first.
					//
					// took < len says our buffer was too small for the
					// segment. win == 0 says we just told the sender to
					// stop, and the next TCPWIN line says how long it took
					// us to take that back. held is the ranges still
					// waiting past a hole.
					printd(DEBUG_NET, "TCPRX t=%lu len=%u room=%u took=%u buf=%u win=%u held=%u\n",
					       kTicksSinceStart, data_len, room, take,
					       c->rcv_count, tcp_window(c), c->held_count);
					tcp_ack_in_order(c, (flags & TCP_PSH) || hole || resent || silence);
				}
				else if (seq_gt(seq, c->rcv_nxt))
				{
					// Ahead of us: something between here and the peer
					// reordered or dropped. Keep it, and re-announce where
					// we are — the sender's fast retransmit (RFC 5681 §3.2)
					// is cued by three of these, and that one resend is
					// what closes the hole over everything held behind it.
					tcp_hold(c, seq, data, data_len);
					tcp_ack(c);
				}
				else
				{
					// Behind us: bytes we already took, sent again because
					// our ack never reached them (or not in time). Not
					// reordering — a different weather report — and the
					// re-announce is the cure, which is why it is not the
					// reordering count (Codex, PR #46).
					kTcpStats.duplicates_dropped++;
					tcp_ack(c);
				}
			}

			// (c) Their FIN occupies the sequence number after their last
			// byte. Taken only when the stream has ARRIVED there: a FIN
			// riding a segment whose bytes were not all taken (the ring was
			// full), or one ahead of a hole, waits for rcv_nxt like any
			// other byte — taking it early would step over data still owed.
			// One already taken and sent again (our ack was lost) is
			// re-acknowledged, not re-taken.
			if (flags & TCP_FIN)
			{
				uint32_t fin_seq = seq + data_len;
				if (fin_seq == c->rcv_nxt)
					tcp_take_fin(c);
				else if (seq_gt(fin_seq, c->rcv_nxt))
				{
					c->held_fin = true;
					c->held_fin_seq = fin_seq;
					tcp_ack(c);          // a bare FIN ahead of a hole still earns the re-announce
				}
				else
					tcp_ack(c);
			}

			// (d) Whatever this segment made room for — acked bytes, a
			// wider window — goes out now. tcp_output refuses by state if
			// the FIN above ended the conversation.
			tcp_output(c, limited_allowance);
			break;
		}

		case TCP_TIME_WAIT:
			// A duplicate FIN from a peer that missed our ACK. Answer it
			// and restart the clock — that is precisely the job TIME_WAIT
			// exists to do.
			if (flags & TCP_FIN)
			{
				tcp_ack(c);
				c->time_wait_until = kTicksSinceStart + 2 * TCP_MSL_TICKS;
			}
			break;

		case TCP_CLOSED:
			// The morgue keeps this conn LISTED for the observer, but the
			// protocol is over: RFC 793 answers anything sent to a CLOSED
			// connection with RST, exactly as if no connection existed.
			// Without this, a peer answering our long-dead SYN late would
			// retransmit into the morgue's silence instead of learning
			// immediately. (RST segments never reach here — judged above.)
			spinlock_release_irqrestore(&c->lock, irqflags);
			tcp_send_rst(dev, our_ip, src_ip, dst_port, src_port, seq + data_len +
			             (((flags & TCP_SYN) || (flags & TCP_FIN)) ? 1 : 0),
			             ack, (flags & TCP_ACK) != 0);
			return;

		default:
			break;
	}

	// The ACK the hold withheld, or the driver dropped, goes the moment it
	// can — this segment may be the peer's acknowledgement of the parked
	// unit, with nothing of ours left to carry it. Not from CLOSED: a
	// conversation this segment ended, or a listed corpse, owes nothing.
	if (ack_was_owed && c->ack_owed && c->state != TCP_CLOSED)
		tcp_ack(c);
	tcp_input_wake_and_unlock(c, irqflags);
	if (wake_acceptor != NULL)
		scheduler_wake_isleep_thread(wake_acceptor);
}

// Give a port back to the draw. Caller holds kTcpListLock. Guarded because
// only drawn ports live in the bitmap: a local port below the ephemeral
// range (a listener's service port) was never claimed there, and
// subtracting the base from it would underflow into a wild bit index.
static void tcp_port_release_locked(uint16_t port)
{
	if (port >= TCP_EPHEMERAL_BASE)
	{
		uint32_t bit = port - TCP_EPHEMERAL_BASE;
		s_ephemeral_used[bit / 64] &= ~(1ULL << (bit % 64));
	}
}

// A conn's funeral gives its port back only if the conn drew it: a passive
// conn wears its LISTENER's port, and the listener holds that bit (when it
// is in the range at all) until its own row is freed.
// Is `port` still spoken for by a live listener or a live connection other
// than `except`? Caller holds kTcpListLock. Only the SHARED-port paths ask
// this (a listener's port, borrowed by every conn it accepts) — a dial owns
// its drawn port alone, so it never needs the walk.
static bool tcp_port_in_use_locked(uint16_t port, const tcp_conn_t* except)
{
	for (tcp_listener_t* l = kTcpListenerList; l != NULL; l = l->next)
		if (l->port == port)
			return true;
	for (tcp_conn_t* c = kTcpConnList; c != NULL; c = c->next)
		if (c != except && !c->tombstone && c->local_port == port)
			return true;
	return false;
}

static void tcp_conn_port_release_locked(const tcp_conn_t* c)
{
	// A dial drew a free port for itself alone — release it directly. A
	// PASSIVE conn borrowed its listener's port, which other accepted conns
	// (and, until it closes, the listener) may still hold, so its port bit
	// is released only by the LAST user's funeral — otherwise a dial could
	// draw a port a surviving passive stream is still using and forge its
	// four-tuple (Codex #101 rd2). tcp_port_release_locked ignores a
	// non-ephemeral port either way.
	if (!c->passive)
		tcp_port_release_locked(c->local_port);
	else if (!tcp_port_in_use_locked(c->local_port, c))
		tcp_port_release_locked(c->local_port);
}

// ── The list, and the tombstone queue threaded through it ──────────────────
// Both under kTcpListLock. The queue is FIFO, oldest at the head: a push
// is O(1), the cap's eviction is O(1), and only the reaper's removal of a
// tombstone from the middle walks it — bounded by the cap, never by the
// number of connections.
static tcp_conn_t* s_tomb_head;
static tcp_conn_t* s_tomb_tail;
static uint32_t    s_tomb_count;

static void tcp_list_unlink_locked(tcp_conn_t* c)
{
	if (c->prev != NULL)
		c->prev->next = c->next;
	else
		kTcpConnList = c->next;
	if (c->next != NULL)
		c->next->prev = c->prev;
	c->next = NULL;
	c->prev = NULL;
}

static void tcp_tomb_push_locked(tcp_conn_t* c)
{
	c->tomb_next = NULL;
	if (s_tomb_tail != NULL)
		s_tomb_tail->tomb_next = c;
	else
		s_tomb_head = c;
	s_tomb_tail = c;
	s_tomb_count++;
}

static void tcp_tomb_remove_locked(tcp_conn_t* c)
{
	tcp_conn_t* prev = NULL;
	tcp_conn_t** pp = &s_tomb_head;
	while (*pp != NULL && *pp != c)
	{
		prev = *pp;
		pp = &(*pp)->tomb_next;
	}
	if (*pp == NULL)
		panic("tcp: tombstone %p is listed but not queued\n", c);
	*pp = c->tomb_next;
	if (s_tomb_tail == c)
		s_tomb_tail = prev;
	c->tomb_next = NULL;
	s_tomb_count--;
}

// ── The heap invariant (tcp.h heap_moves) ──────────────────────────────────
// TCP's heap moves ONLY through these two, ONLY under kTcpListLock, and
// each move ticks heap_moves in the same critical section. The tripwire
// is the lock word itself: a caller that does not hold it is the next
// uncounted edge, and it panics by name instead of waiting for a review
// to find it. (Ordinary kmalloc never returns NULL — exhaustion panics —
// so there is no failure path to handle.)
static void* tcp_heap_alloc_locked(size_t bytes)
{
	if (kTcpListLock == 0)
		panic("tcp: heap allocation outside kTcpListLock\n");
	kTcpStats.heap_moves++;
	return kmalloc(bytes);
}

static void tcp_heap_free_locked(void* p)
{
	if (kTcpListLock == 0)
		panic("tcp: heap free outside kTcpListLock\n");
	kfree(p);
	kTcpStats.heap_moves++;
}

// ── Stripping, entombing, evicting (tcp.h § the morgue) ────────────────────
// All three run under the list lock; strip and entomb also under c->lock.
// Once `stripped` is set nothing touches the buffers: the demux skips a
// tombstone outright, the retransmit excludes CLOSED and TIME_WAIT, the
// receive path never stores in TIME_WAIT, and a segment already past the
// demux finds the state under the conn lock and answers with headers only.
static void tcp_conn_strip_locked(tcp_conn_t* c)
{
	if (c->stripped)
		return;
	tcp_heap_free_locked(c->rcv_buf);
	tcp_heap_free_locked(c->snd_buf);
	c->rcv_buf = NULL;
	c->snd_buf = NULL;
	c->rcv_count = 0;
	c->snd_count = 0;
	c->snd_head = 0;
	c->stripped = true;
	if (c->passive)
	{
		if (kTcpStats.passive_buffered == 0)
			panic("tcp: passive storage accounting underflow\n");
		kTcpStats.passive_buffered--;
	}
}

// CLOSED and detached: strip, give the port back, join the morgue queue,
// start the morgue clock.
static void tcp_conn_entomb_locked(tcp_conn_t* c, uint64_t now)
{
	tcp_conn_strip_locked(c);
	tcp_conn_port_release_locked(c);
	c->tombstone = true;
	c->closed_at = now;
	tcp_tomb_push_locked(c);
}

// The cap: past TCP_MORGUE_TOMBSTONES the queue's head — the oldest — is
// evicted. Caller holds the list lock and NO conn lock, because THE
// EVICTED CONN'S LOCK IS DRAINED BEFORE THE FREE: a receiver that found
// it in the demux before it was a tombstone pinned it by taking its lock
// under the list lock, so it holds that lock now or never will, and
// acquiring and releasing it here, with the list lock held, waits out the
// one holder that can exist. Never called from inside a list walk — an
// eviction unlinks an arbitrary node, and a walker's cursor may be
// pointing through it.
static void tcp_tomb_evict_over_cap_locked(void)
{
	while (s_tomb_count > TCP_MORGUE_TOMBSTONES)
	{
		tcp_conn_t* evicted = s_tomb_head;
		// A tombstone with an operation still inside it (tcp.h pins) is
		// not freed under that operation; the cap is a soft one and the
		// operation leaves within its backstop, having found handles == 0.
		if (evicted->pins != 0)
			break;
		tcp_tomb_remove_locked(evicted);
		tcp_list_unlink_locked(evicted);
		spinlock_acquire(&evicted->lock);
		spinlock_release(&evicted->lock);
		tcp_heap_free_locked(evicted);
		kTcpStats.connections_reaped++;
	}
}

// ── The passive open (tcp.h § the listener; SERVERS.md § 1) ───────────────
// A SYN has arrived at an announced port and nobody holds its four-tuple.
// Caller holds kTcpListLock — the allocation, the listing and the backlog
// claim are one critical section, exactly as a dial's are. Returns NULL
// when the backlog or passive storage cap is full (the SYN is dropped; the
// peer's retry will ask again). The conn is born in SYN_RECEIVED, owned by
// the listener, its local port the listener's, with THEIR options parsed
// by the same rules a dial applies to a SYN-ACK — and one rule of its own:
// our shift is offered back only if theirs was offered (RFC 7323 §2.2).
static tcp_conn_t* tcp_passive_open_locked(net_device_t* dev, tcp_listener_t* l,
                                           uint32_t local_ip,
                                           uint32_t peer_ip, uint16_t peer_port,
                                           uint32_t their_seq, uint16_t their_win,
                                           const uint8_t* opts, size_t opts_len)
{
	spinlock_acquire(&l->lock);
	bool storage_full = kTcpStats.passive_buffered >= TCP_PASSIVE_BUFFER_LIMIT;
	if (l->pending >= TCP_LISTEN_BACKLOG || storage_full)
	{
		l->syns_dropped++;
		if (storage_full)
			kTcpStats.syns_dropped_storage++;
		else
			kTcpStats.syns_dropped_full++;
		spinlock_release(&l->lock);
		printd(DEBUG_NET, "tcp: SYN from %u.%u.%u.%u:%u to port %u dropped — %s\n",
		       NET_IPV4_OCTETS(peer_ip), peer_port, l->port,
		       storage_full ? "passive storage full" : "backlog full");
		return NULL;
	}
	l->pending++;
	spinlock_release(&l->lock);

	tcp_conn_t* c = tcp_heap_alloc_locked(sizeof(*c));
	c->rcv_buf = tcp_heap_alloc_locked(TCP_RCV_BUF);
	c->snd_buf = tcp_heap_alloc_locked(TCP_SND_BUF);
	c->dev = dev;
	c->peer_ip = peer_ip;
	// A passive connection replies from the address the peer contacted.
	c->local_ip = local_ip;
	c->peer_port = peer_port;
	c->local_port = l->port;
	c->passive = true;
	kTcpStats.passive_buffered++;
	c->listener = l;

	tcp_syn_options_t said;
	tcp_syn_options_parse(opts, opts_len, &said);
	c->snd_mss = 536;              // RFC 879's floor when nobody says otherwise
	if (said.mss >= TCP_SND_MSS_MIN)
		c->snd_mss = said.mss;
	else if (said.mss)
		printd(DEBUG_NET, "tcp: %u.%u.%u.%u:%u advertised MSS %u — refused, using %u\n",
		       NET_IPV4_OCTETS(peer_ip), peer_port, said.mss, c->snd_mss);
	if (c->snd_mss > TCP_MSS)
		c->snd_mss = TCP_MSS;
	if (said.wscale_sent)
	{
		c->snd_wscale = said.wscale;
		if (c->snd_wscale > TCP_WSCALE_MAX)
		{
			printd(DEBUG_NET, "tcp: %u.%u.%u.%u:%u offered window shift %u — over the ceiling, using %u\n",
			       NET_IPV4_OCTETS(peer_ip), peer_port, c->snd_wscale, TCP_WSCALE_MAX);
			c->snd_wscale = TCP_WSCALE_MAX;
		}
		c->rcv_wscale = TCP_RCV_WSCALE;
		c->syn_offers_wscale = true;
	}
	// A SYN's window field is never scaled; it is the peer's first window.
	c->snd_wnd = their_win;
	c->snd_wl1 = their_seq;
	c->snd_wl2 = 0;
	c->cwnd = TCP_INIT_CWND_SEGMENTS * (uint32_t)c->snd_mss;
	c->ssthresh = TCP_SND_BUF;
	c->rto = TCP_RTO_INITIAL_TICKS;
	c->rcv_nxt = their_seq + 1;    // their SYN counts as a byte

	uint32_t iss = tcp_initial_seq();
	c->snd_una = iss;
	c->snd_nxt = iss;
	c->snd_max = iss;
	c->recover = iss;
	c->state = TCP_SYN_RECEIVED;

	c->next = kTcpConnList;
	c->prev = NULL;
	if (kTcpConnList != NULL)
		kTcpConnList->prev = c;
	kTcpConnList = c;

	printd(DEBUG_NET, "tcp: SYN from %u.%u.%u.%u:%u at port %u (iss 0x%x, their mss %u, shift %s)\n",
	       NET_IPV4_OCTETS(peer_ip), peer_port, l->port, iss, said.mss,
	       said.wscale_sent ? "offered" : "none");
	return c;
}

// A failed dial: the dialing thread entombs its own attempt at once
// rather than leaving it for the poll's next sweep — a refused dial
// returns in a millisecond and costs the caller no handle, so a loop of
// them is bounded by nothing else. The failure counters live here because
// dial is the only place that knows which failure it was.
static void tcp_dial_entomb(tcp_conn_t* c)
{
	uint64_t lf = spinlock_acquire_irqsave(&kTcpListLock);
	uint64_t irqflags = spinlock_acquire_irqsave(&c->lock);
	bool refused = c->reset;
	c->state = TCP_CLOSED;
	c->detached = true;
	tcp_conn_entomb_locked(c, kTicksSinceStart);
	spinlock_release_irqrestore(&c->lock, irqflags);
	tcp_tomb_evict_over_cap_locked();
	if (refused)
		kTcpStats.connections_refused++;
	else
		kTcpStats.connect_timeouts++;
	spinlock_release_irqrestore(&kTcpListLock, lf);
}

uint64_t tcp_leak_bracket_snapshot(void)
{
	uint64_t lf = spinlock_acquire_irqsave(&kTcpListLock);
	uint64_t moves = kTcpStats.heap_moves;
	spinlock_release_irqrestore(&kTcpListLock, lf);
	return moves;
}

// ── 4. THE CLOCK ────────────────────────────────────────────────────────────
void tcp_poll(void)
{
	uint64_t now = kTicksSinceStart;

	uint64_t lf = spinlock_acquire_irqsave(&kTcpListLock);
	tcp_conn_t** pp = &kTcpConnList;
	while (*pp != NULL)
	{
		tcp_conn_t* c = *pp;
		uint64_t irqflags = spinlock_acquire_irqsave(&c->lock);

		// Closing has a wall-clock no-progress bound (tcp.h
		// TCP_DETACHED_IDLE_TICKS), independent of how many network or
		// probe attempts happen. FIN_WAIT_2 is covered too: a peer that
		// never sends its FIN would otherwise hold the port forever.
		if (c->detached && c->state != TCP_CLOSED && c->state != TCP_TIME_WAIT &&
		    now >= c->detached_deadline)
		{
			printd(DEBUG_NET, "tcp: %u.%u.%u.%u:%u made no progress past a closed handle's patience — given up\n",
			       NET_IPV4_OCTETS(c->peer_ip), c->peer_port);
			tcp_abort(c);
		}

		// The send clock: retransmission, the one mechanism that makes the
		// stream reliable, or the persist probe into a shut window. The
		// timer backs off exponentially — the network may be congested
		// BECAUSE everyone is retransmitting (October 1986, LBL to
		// Berkeley: 32 kbit/s across a 400-yard link, and Van Jacobson's
		// answer is why the modern internet works at all).
		//
		// TIME_WAIT and CLOSED are past transmitting. TIME_WAIT still
		// answers a late FIN (tcp_input); CLOSED speaks only through
		// tcp_input's RST. The CLOSED exclusion is what keeps the morgue
		// display-only whatever a death left unacknowledged in the ring: a
		// listed corpse must not retransmit it.
		if (c->send_timer != TCP_TIMER_IDLE && now >= c->send_deadline &&
		    c->state != TCP_CLOSED && c->state != TCP_TIME_WAIT)
		{
			if (c->send_timer == TCP_TIMER_PERSIST)
			{
				tcp_probe(c);
				if (c->send_timer == TCP_TIMER_PERSIST)
				{
					c->persist_ticks = tcp_persist_interval(c);
					c->send_deadline = now + c->persist_ticks;
				}
			}
			else if (++c->retries > TCP_MAX_RETRIES)
			{
				// No connect_timeouts count here, and that is not an
				// omission: dial's own deadline gives up on a silent
				// handshake long before a SYN's retries could exhaust
				// (their backoff sums past 30 seconds), and dial counts
				// that death itself. What dies HERE is an established
				// conversation whose peer stopped answering — or a
				// detached close whose FIN nobody acknowledges, when the
				// retries run out before the detached bound does — and
				// the caller hears it as a reset.
				printd(DEBUG_NET, "tcp: %u.%u.%u.%u:%u stopped answering — given up after %u timeouts\n",
				       NET_IPV4_OCTETS(c->peer_ip), c->peer_port, (uint32_t)TCP_MAX_RETRIES);
				tcp_abort(c);
			}
			else
			{
				c->rto_ticks *= 2;
				if (c->rto_ticks > TCP_RTO_MAX_TICKS)
					c->rto_ticks = TCP_RTO_MAX_TICKS;
				c->rto_backed_off = true;   // stays doubled until the peer acknowledges new data
				// A timeout is loss found the slow way, and the network's
				// state is unknown: back to one segment and slow-start up.
				// It also ENDS any fast recovery in progress — with the
				// duplicate count still standing, the next new ack would be
				// read as a partial ack of a recovery that the timeout has
				// already superseded — and no fast retransmit runs until
				// the peer is past everything sent before this (RFC 6582
				// §3.2). Karn: nothing sent from here is a sample.
				tcp_congestion_loss(c, true);
				c->dup_acks = 0;
				c->limited_bytes = 0;
				c->fast_recovery = false;
				c->recover = c->snd_max;
				c->recover_valid = true;
				c->rtt_timing = false;
				// Arm before submission: local drops retain a future event.
				tcp_rto_arm(c);
				// Recovery outranks the ARP hold: the resend is the oldest
				// unit, so replacing whatever is parked loses nothing.
				c->arp_hold = false;
				printd(DEBUG_NET, "tcp: timeout #%u to %u.%u.%u.%u:%u (rto %u ticks, cwnd %u, %u bytes to resend)\n",
				       (uint32_t)c->retries, NET_IPV4_OCTETS(c->peer_ip),
				       c->peer_port, c->rto_ticks, c->cwnd, tcp_bytes_in_flight(c));
				if (c->state == TCP_SYN_SENT || c->state == TCP_SYN_RECEIVED)
					tcp_retransmit_head(c);
				else
				{
					// GO BACK TO THE HEAD (4.4BSD's snd_nxt = snd_una): the
					// timer knows only that the head is gone, and a timeout
					// is the one cue that gives no hint about the rest — so
					// everything outstanding is sent again, in order, paced
					// by slow start from one segment, and the acks that come
					// back say what actually arrived. Resending the head
					// alone and waiting to hear about the rest costs one
					// backed-off timeout per further hole (measured on the
					// rig: 0.5s, then 1.4s, for two holes behind one
					// timeout). The persist takes over if the window is shut.
					c->snd_nxt = c->snd_una;
					tcp_output(c, 0);
				}
			}
		}

		// The delayed acknowledgement's deadline (tcp_ack_in_order): no
		// second segment came and nothing of ours carried the number.
		// Not from CLOSED, which a segment can reach with data still on it
		// (the ACK of our FIN) and which speaks only through an RST.
		if (c->ack_delayed && now >= c->ack_delay_deadline && c->state != TCP_CLOSED)
		{
			kTcpStats.ack_delay_timeouts++;
			tcp_ack(c);
		}

		// The window update we owe a peer we stalled: once the reader
		// drained our buffer, tell them they may speak again. Without
		// this a zero-window connection deadlocks until their probe.
		if (c->zero_window && c->rcv_count < TCP_RCV_BUF / 2 &&
		    (c->state == TCP_ESTABLISHED || c->state == TCP_FIN_WAIT_1 ||
		     c->state == TCP_FIN_WAIT_2))
		{
			// Paired with TCPRX above: the gap between the tick that
			// advertised zero and the tick that reopens is the stall, in
			// ticks, measured rather than guessed.
			printd(DEBUG_NET, "TCPWIN t=%lu reopening buf=%u win=%u\n",
			       kTicksSinceStart, c->rcv_count, tcp_window(c));
			tcp_ack(c);
		}

		// TIME_WAIT: why a closed connection lingers. Two reasons, both
		// about the NEXT connection that reuses this port pair: a delayed
		// duplicate from this conversation must expire before it can be
		// mistaken for that one's data, and our final ACK must be
		// retransmittable if the peer's FIN comes again. 2×MSL is the
		// price of not corrupting a future stranger's stream.
		//
		// CLOSED gets a linger too — the morgue — but for the OBSERVER,
		// not the protocol: a dial that timed out or a fetch that ended
		// used to vanish from /sys/net/tcp on the very next pass, so the
		// aftermath of a failure was unreadable the moment it mattered
		// (Chris, on VBox, racing cat against the reaper to glimpse
		// SYN_SENT). Either linger is held as a ROW: the first sweep to
		// find a conn in TIME_WAIT strips its buffers, and the first to
		// find one CLOSED and detached entombs it — buffers, port, the
		// morgue clock starts (tcp.h § the morgue). A dial that failed
		// entombed itself before this sweep could.
		// Never while an operation is inside the row (tcp.h pins): a
		// pinned reader or writer has been woken to its CLOSED verdict
		// and leaves within its backstop; the reap waits for it.
		bool reap = false;
		if (c->state == TCP_TIME_WAIT && c->detached)
		{
			if (!c->stripped)
				tcp_conn_strip_locked(c);
			reap = now >= c->time_wait_until && c->pins == 0;
		}
		else if (c->state == TCP_CLOSED && c->detached)
		{
			if (!c->tombstone)
				tcp_conn_entomb_locked(c, now);
			reap = (now >= c->closed_at + TCP_MORGUE_TICKS) && c->pins == 0;
		}

		spinlock_release_irqrestore(&c->lock, irqflags);

		if (reap)
		{
			// The unlink leaves *pp naming c's successor, which is what
			// the loop reads next. Buffers went at the strip; a tombstone
			// gave its port back then too, TIME_WAIT gives it back now.
			tcp_list_unlink_locked(c);
			if (c->tombstone)
				tcp_tomb_remove_locked(c);
			else
				tcp_conn_port_release_locked(c);
			printd(DEBUG_NET, "tcp: reaped %u.%u.%u.%u:%u (local port %u %s)\n",
			       NET_IPV4_OCTETS(c->peer_ip), c->peer_port, c->local_port,
			       c->tombstone ? "was already free" : "free");
			tcp_heap_free_locked(c);
			kTcpStats.connections_reaped++;
			continue;
		}
		pp = &c->next;
	}
	// After the walk, never inside it: an eviction unlinks whichever
	// tombstone is oldest, and the walk's cursor may point through it.
	tcp_tomb_evict_over_cap_locked();

	// Closed listeners are freed here and nowhere else: once no accept is
	// inside the row and the morgue linger has passed — the same linger a
	// dead conn gets, so a reader that fetched the row from a handle a
	// moment before a sibling closed it is never handed freed memory.
	tcp_listener_t** lp = &s_closed_listeners;
	while (*lp != NULL)
	{
		tcp_listener_t* l = *lp;
		bool free_it;
		spinlock_acquire(&l->lock);
		free_it = (l->busy == 0 && now >= l->closed_at + TCP_MORGUE_TICKS);
		spinlock_release(&l->lock);
		if (!free_it)
		{
			lp = &l->next;
			continue;
		}
		*lp = l->next;
		// Give the port back only if no accepted connection still uses it —
		// a passive stream that outlived its listener holds the reservation
		// until its own funeral (Codex #101 rd2). The row is already off
		// kTcpListenerList, so it does not count itself.
		if (!tcp_port_in_use_locked(l->port, NULL))
			tcp_port_release_locked(l->port);
		printd(DEBUG_NET, "tcp: listener on port %u freed (%lu accepted, %lu dropped)\n",
		       l->port, l->accepted, l->syns_dropped);
		tcp_heap_free_locked(l);
	}
	spinlock_release_irqrestore(&kTcpListLock, lf);
}

void tcp_wake_if_ready(void)
{
	uint64_t lf = spinlock_acquire_irqsave(&kTcpListLock);
	for (tcp_conn_t* c = kTcpConnList; c != NULL; c = c->next)
	{
		uint64_t irqflags = spinlock_acquire_irqsave(&c->lock);
		// The conditions are tcp_claim_*_if_ready's, shared with the
		// doorbell exit; this sweep is the backstop for a waiter that
		// registered but had not yet parked when its wake went by.
		thread_t* r = tcp_claim_reader_if_ready(c);
		thread_t* w = tcp_claim_writer_if_ready(c);
		spinlock_release_irqrestore(&c->lock, irqflags);

		if (r) scheduler_wake_isleep_thread_locked(r);
		if (w) scheduler_wake_isleep_thread_locked(w);
	}
	// The same backstop for a listener's reader: a queued conn, or a close,
	// that landed between its registration and its park.
	for (tcp_listener_t* l = kTcpListenerList; l != NULL; l = l->next)
	{
		spinlock_acquire(&l->lock);
		thread_t* a = l->waiter;
		if (a != NULL && a->threadState == THREAD_STATE_ISLEEP &&
		    (l->queue_head != NULL || l->closed))
			l->waiter = NULL;
		else
			a = NULL;
		spinlock_release(&l->lock);
		if (a) scheduler_wake_isleep_thread_locked(a);
	}
	spinlock_release_irqrestore(&kTcpListLock, lf);
}

// ── Handle plumbing: dial, read, write, close ───────────────────────────────
tcp_conn_t* tcp_conn_dial(net_device_t* dev, uint32_t peer_ip, uint16_t peer_port,
                          int64_t* why)
{
	// Pessimism as default: every early exit below is a resource problem
	// unless the handshake itself says otherwise (reset/timeout at the end).
	if (why) *why = OS64_NET_ERR_NO_RESOURCES;

	// THE DRAW, THE ALLOCATION AND THE PUBLICATION ARE ONE CRITICAL
	// SECTION. The draw first, so a dial that finds the range full leaves
	// having allocated nothing; then the buffers, under the same lock,
	// because TCP's heap moves only under it (tcp.h heap_moves — an
	// allocation made outside it and published later was a 65KB gap no
	// bracket could see); then the row. Two tasks dialing at once cannot
	// open two connections on one local port, because the bit is claimed
	// in the same section the row is published in.
	//
	// The bitmap holds the port of every listed connection that is not a
	// tombstone — the live ones, and TIME_WAIT, which is the port
	// protection that state exists to give. A tombstone gave its port
	// back when it was entombed, having nothing left to protect (tcp.h §
	// the morgue).
	//
	// The search is BOUNDED to one pass over the dynamic range at one bit
	// test per candidate, and an exhausted range is a clean NO_RESOURCES —
	// not a spin. Both halves matter because this lock is irqsave: the
	// worst case runs with interrupts off on this core and every other
	// TCP user waiting on the lock, so it has to be cheap at exactly the
	// load — a full range — it exists to handle. A draw that walked the
	// connection list per candidate was ~16384 × list-length compares
	// under those conditions (Codex, PR #46). Whether a full range is
	// reachable is the machine's call: a connection holds TCP_RCV_BUF +
	// TCP_SND_BUF of rings (tcp.h), so 16384 of them is 32GB, and on the
	// 8GB QEMU rig the allocator's exhaustion panic arrives long before
	// the last port does — but a machine with the RAM reaches the range,
	// and the draw has to be cheap there.
	uint64_t lf = spinlock_acquire_irqsave(&kTcpListLock);
	uint16_t local_port = 0;
	bool found = false;
	if (s_next_ephemeral == 0)
		s_next_ephemeral = (uint16_t)(TCP_EPHEMERAL_BASE + random_u32() % TCP_EPHEMERAL_COUNT);
	for (uint32_t tries = TCP_EPHEMERAL_COUNT; tries > 0; tries--)
	{
		uint16_t candidate = s_next_ephemeral++;
		if (s_next_ephemeral < TCP_EPHEMERAL_BASE)
			s_next_ephemeral = TCP_EPHEMERAL_BASE;
		uint32_t bit = candidate - TCP_EPHEMERAL_BASE;
		if (s_ephemeral_used[bit / 64] & (1ULL << (bit % 64)))
			continue;
		s_ephemeral_used[bit / 64] |= (1ULL << (bit % 64));
		local_port = candidate;
		found = true;
		break;
	}
	if (!found)
	{
		spinlock_release_irqrestore(&kTcpListLock, lf);
		return NULL;         // *why already answers NO_RESOURCES, the honest verdict
	}

	tcp_conn_t* c = tcp_heap_alloc_locked(sizeof(*c));
	c->rcv_buf = tcp_heap_alloc_locked(TCP_RCV_BUF);
	c->snd_buf = tcp_heap_alloc_locked(TCP_SND_BUF);
	c->dev = dev;
	c->peer_ip = peer_ip;
	// A dial to 127/8 speaks from 127.0.0.1 (the syscall layer routed it to
	// lo); any other speaks from the selected interface address, live (tcp.h local_ip).
	c->local_ip = net_ip_is_loopback(peer_ip) ? NET_LOOPBACK_ADDR : 0;
	c->peer_port = peer_port;
	c->local_port = local_port;
	c->handles = 1;                // the dialer's, installed by the syscall layer
	c->syn_offers_wscale = true;   // a dial always asks; the SYN-ACK decides
	c->snd_mss = 536;
	c->snd_wnd = TCP_MSS;
	c->cwnd = TCP_INIT_CWND_SEGMENTS * TCP_MSS;   // resized to the peer's MSS at establishment
	c->ssthresh = TCP_SND_BUF;
	c->rto = TCP_RTO_INITIAL_TICKS;

	uint32_t iss = tcp_initial_seq();
	c->snd_una = iss;
	c->snd_nxt = iss;
	c->snd_max = iss;
	c->recover = iss;      // inactive until a loss sets recover_valid
	c->state = TCP_SYN_SENT;

	c->next = kTcpConnList;
	c->prev = NULL;
	if (kTcpConnList != NULL)
		kTcpConnList->prev = c;
	kTcpConnList = c;
	spinlock_release_irqrestore(&kTcpListLock, lf);

	printd(DEBUG_NET, "tcp: dialing %u.%u.%u.%u:%u from port %u (iss 0x%x)\n",
	       NET_IPV4_OCTETS(peer_ip), peer_port, c->local_port, iss);

	// The opening SYN. It arms the same timer that protects data, so a
	// lost SYN is resent like anything else.
	uint64_t irqflags = spinlock_acquire_irqsave(&c->lock);
	tcp_send_syn(c);
	spinlock_release_irqrestore(&c->lock, irqflags);

	// Wait out the handshake by polling the state rather than joining the
	// wake sweep, which keeps that sweep's conditions about DATA only. The
	// nap is REAL: this said "short naps" while calling wait(), which spins
	// on `pause` — so a dial to an address that answers with silence burned a
	// whole core for the ten-second timeout. On a machine where the gateway
	// drops SYNs instead of resetting them that is every single dial. Same
	// cadence, no burn; safe here because the lock above is already released
	// and this runs in task context.
	//
	// THE HANDSHAKE IS OVER IN EITHER OF TWO STATES. A peer that answers
	// and hangs up at once moves this conn through ESTABLISHED to CLOSE_WAIT
	// before the first nap ends — loopback does it inside one knet wake, and
	// a LAN server that speaks first and closes can do it too. That is a
	// call that connected: the caller reads what was said, then EOF. A call
	// that connected and was RESET before the first look reads as REFUSED,
	// which is the one answer this loop still cannot tell apart.
	uint64_t deadline = kTicksSinceStart + TCP_CONNECT_TIMEOUT;
	while (kTicksSinceStart < deadline)
	{
		if (c->state == TCP_ESTABLISHED || c->state == TCP_CLOSE_WAIT)
			return c;
		if (c->reset || c->state == TCP_CLOSED)
			break;
		nap(10);
	}

	if (c->state != TCP_ESTABLISHED && c->state != TCP_CLOSE_WAIT)
	{
		// The two failures a caller can actually act on: REFUSED means the
		// machine answered and said no (wrong port? service down?); TIMEOUT
		// means silence (wrong address? unplugged? filtered?). This used to
		// live only in a printd — the caller deserves it more than the log.
		if (why) *why = c->reset ? OS64_NET_ERR_REFUSED : OS64_NET_ERR_TIMEOUT;
		printd(DEBUG_NET, "tcp: dial to %u.%u.%u.%u:%u failed (%s)\n",
		       NET_IPV4_OCTETS(peer_ip), peer_port,
		       c->reset ? "refused" : "timed out");
		tcp_dial_entomb(c);
		return NULL;
	}
	return c;
}

long tcp_conn_read(tcp_conn_t* c, void* buf, size_t len, uint64_t deadline)
{
	// One GS-relative load: the thread executing this wherever it is
	// resumed. Taken again per call, a two-step read (the CPU's storage,
	// then its currentThread) split by a move would name the old CPU's.
	thread_t *self = current_thread();

	for (;;)
	{
		// Awake at the top: a registration left by the park we just came
		// out of is void, cleared before any return below can leave the
		// slot naming a thread that has moved on (a spurious wake out of a
		// later sleep, or freed memory once it has exited).
		uint64_t irqflags = spinlock_acquire_irqsave(&c->lock);
		if (c->reader == self)
			c->reader = NULL;
		spinlock_release_irqrestore(&c->lock, irqflags);

		if (signal_park_must_end(self))   // a terminate, or a signal a handler is waiting for
			return TCP_ERR_INTERRUPTED;

		irqflags = spinlock_acquire_irqsave(&c->lock);
		// Hung up under us: a sibling thread closed the last handle while
		// we waited. Our pin kept the row; the conversation is over.
		if (c->handles == 0)
		{
			spinlock_release_irqrestore(&c->lock, irqflags);
			return TCP_ERR_CLOSED;
		}
		if (c->rcv_count > 0)
		{
			// Short reads are the contract (every os64 read returns what
			// it has): a stream reader loops, which is why `cat` works on
			// a pipe, a file, and now a socket with the same code.
			uint32_t n = (len < c->rcv_count) ? (uint32_t)len : c->rcv_count;
			for (uint32_t i = 0; i < n; i++)
				((uint8_t*)buf)[i] = c->rcv_buf[(c->rcv_head + i) % TCP_RCV_BUF];
			c->rcv_head = (c->rcv_head + n) % TCP_RCV_BUF;
			c->rcv_count -= n;

			// AND TELL THEM, NOW. Draining the buffer is the event that
			// makes the sender's data welcome again; nobody else is going
			// to mention it on our behalf. Before this, the only window
			// update lived in tcp_poll, so the best case was a scheduler
			// pass of silence and the WORST case was forever — because
			// that path only ran when we had advertised exactly zero, and
			// a window of 873 is not zero.
			//
			// Gated on actually having been stalled, so a reader keeping
			// up with a slow sender does not put an extra ACK on the wire
			// for every read it performs.
			if (c->zero_window && tcp_window(c) >= TCP_MSS)
				tcp_ack(c);

			spinlock_release_irqrestore(&c->lock, irqflags);
			return (long)n;
		}
		if (c->rcv_fin)
		{
			// Their FIN, and the buffer is drained: THIS is EOF, and it is
			// the same 0 a pipe returns when its last writer leaves.
			spinlock_release_irqrestore(&c->lock, irqflags);
			return 0;
		}
		if (c->reset || c->state == TCP_CLOSED)
		{
			spinlock_release_irqrestore(&c->lock, irqflags);
			return TCP_ERR_RESET;
		}
		// Deadline LAST: bytes, EOF, and death all outrank the clock —
		// only pure silence times out. No deregistration needed here: the
		// loop top already voided it, and nothing has re-registered since.
		if (deadline != 0 && kTicksSinceStart >= deadline)
		{
			spinlock_release_irqrestore(&c->lock, irqflags);
			return TCP_ERR_TIMEOUT;
		}

		c->reader = self;
		spinlock_release_irqrestore(&c->lock, irqflags);
		// Park until the backstop or the caller's deadline, first to land.
		uint64_t wake = kTicksSinceStart + TICKS_PER_SECOND;
		if (deadline != 0 && deadline < wake)
			wake = deadline;
		signal_raise(SIGSLEEP, wake, self);
	}
}

long tcp_conn_write(tcp_conn_t* c, const void* buf, size_t len, uint64_t deadline)
{
	// One GS-relative load: the thread executing this wherever it is
	// resumed. Taken again per call, a two-step read (the CPU's storage,
	// then its currentThread) split by a move would name the old CPU's.
	thread_t *self = current_thread();
	const uint8_t* src = (const uint8_t*)buf;
	size_t sent = 0;

	while (sent < len)
	{
		// Same discipline as the reader: awake means our registration is
		// void, and it goes before any return can leave it behind.
		uint64_t irqflags = spinlock_acquire_irqsave(&c->lock);
		if (c->writer == self)
			c->writer = NULL;
		spinlock_release_irqrestore(&c->lock, irqflags);

		if (signal_park_must_end(self))   // a terminate, or a signal a handler is waiting for
			return sent ? (long)sent : TCP_ERR_INTERRUPTED;

		irqflags = spinlock_acquire_irqsave(&c->lock);
		// Hung up under us (the read's rule): the last handle closed while
		// we waited for room; what landed, landed.
		if (c->handles == 0)
		{
			spinlock_release_irqrestore(&c->lock, irqflags);
			return sent ? (long)sent : TCP_ERR_CLOSED;
		}
		if (c->reset || !(c->state == TCP_ESTABLISHED || c->state == TCP_CLOSE_WAIT))
		{
			spinlock_release_irqrestore(&c->lock, irqflags);
			return sent ? (long)sent : TCP_ERR_RESET;
		}

		// Into the ring: as much as fits, and it is on its way the moment
		// tcp_output sees it. QUEUED is the promise a write makes — not
		// acknowledged: the ring, the ack clock and the timer own the bytes
		// from here, and close() will not send its FIN ahead of them. The
		// ring may wrap under the copy.
		uint32_t room = TCP_SND_BUF - c->snd_count;
		if (room > 0)
		{
			uint32_t n = (len - sent) < room ? (uint32_t)(len - sent) : room;
			uint32_t at = (c->snd_head + c->snd_count) % TCP_SND_BUF;
			uint32_t first = TCP_SND_BUF - at;
			if (first > n)
				first = n;
			memcpy(c->snd_buf + at, (void*)(src + sent), first);
			if (n > first)
				memcpy(c->snd_buf, (void*)(src + sent + first), n - first);
			c->snd_count += n;
			sent += n;
			tcp_output(c, 0);
			spinlock_release_irqrestore(&c->lock, irqflags);
			continue;
		}

		if (deadline != 0 && kTicksSinceStart >= deadline)
		{
			spinlock_release_irqrestore(&c->lock, irqflags);
			return sent ? (long)sent : TCP_ERR_TIMEOUT;
		}

		// The ring is full — a whole window ahead of the peer. Park until an
		// ack makes room (tcp_wake_if_ready's condition) or the backstop
		// re-checks. Registered UNDER THE SAME LOCK as the room check: a gap
		// between "no room" and "registered" is where the ack that frees
		// the ring lands unseen, and the park then runs to its backstop
		// for a wait that was already over.
		c->writer = self;
		spinlock_release_irqrestore(&c->lock, irqflags);
		uint64_t wake = kTicksSinceStart + TICKS_PER_SECOND;
		if (deadline != 0 && deadline < wake) wake = deadline;
		signal_raise(SIGSLEEP, wake, self);
	}
	return (long)sent;
}

void tcp_conn_close(tcp_conn_t* c)
{
	uint64_t irqflags = spinlock_acquire_irqsave(&c->lock);

	// Send our FIN if the connection is still alive. Which state we land
	// in depends on who spoke last — the asymmetry that gives TCP its
	// four-packet close (each direction shuts down on its own schedule).
	if (c->state == TCP_ESTABLISHED || c->state == TCP_CLOSE_WAIT)
	{
		bool they_finished = (c->state == TCP_CLOSE_WAIT);
		// The FIN queues BEHIND whatever the ring still holds: a write
		// returns when its bytes are queued, so a close right behind it
		// must not say "no more" ahead of them. tcp_output sends the FIN
		// now if the ring is drained, else on or after the last segment,
		// and the ack clock keeps draining the ring after the handle is
		// gone — the state changes here, the wire catches up.
		c->snd_fin = true;
		c->snd_fin_seq = c->snd_una + c->snd_count;
		c->state = they_finished ? TCP_LAST_ACK : TCP_FIN_WAIT_1;
		tcp_output(c, 0);
	}

	// Detach, never block: close() returns immediately and the poll
	// finishes the closing dance and the TIME_WAIT nap in the background.
	// A program should not wait 30 seconds for protocol politeness.
	c->detached = true;
	c->detached_deadline = kTicksSinceStart + TCP_DETACHED_IDLE_TICKS;
	// A parked reader or writer here belongs to a SIBLING THREAD holding
	// the conn through its pin (tcp.h pins) — the last handle closed under
	// it. Woken to find handles == 0 and answer TCP_ERR_CLOSED; one still
	// mid-park stays registered for the sweep, whose condition includes
	// handles == 0 for the same reason (the pipe.c claim discipline).
	thread_t* r = (c->reader != NULL && c->reader->threadState == THREAD_STATE_ISLEEP)
	              ? c->reader : NULL;
	thread_t* w = (c->writer != NULL && c->writer->threadState == THREAD_STATE_ISLEEP)
	              ? c->writer : NULL;
	if (r) c->reader = NULL;
	if (w) c->writer = NULL;
	spinlock_release_irqrestore(&c->lock, irqflags);
	if (r) scheduler_wake_isleep_thread(r);
	if (w) scheduler_wake_isleep_thread(w);
}

void tcp_conn_ref(tcp_conn_t* c)
{
	__sync_fetch_and_add(&c->handles, 1);
}

void tcp_conn_pin(tcp_conn_t* c)
{
	__sync_fetch_and_add(&c->pins, 1);
}

void tcp_conn_unpin(tcp_conn_t* c)
{
	__sync_fetch_and_sub(&c->pins, 1);
}

void tcp_conn_release(tcp_conn_t* c)
{
	// The last handle's close is the orderly close; an earlier one is a
	// holder stepping away from a conn somebody else still speaks through
	// (the parent that spawned a session and closed its own copy).
	if (__sync_sub_and_fetch(&c->handles, 1) == 0)
		tcp_conn_close(c);
}

// ── The listener: announce, accept, close (tcp.h § the listener) ───────────

tcp_listener_t* tcp_listener_announce(uint32_t ip, uint16_t port, int64_t* why)
{
	if (why) *why = OS64_NET_ERR_NO_RESOURCES;

	// The claim, the allocation and the listing are one critical section,
	// as a dial's are: two announces of one port cannot both succeed —
	// whatever addresses they name, since the row is per port (tcp.h) — and
	// a port a dial holds is refused the same way — its bit is set. A port
	// inside the ephemeral range takes its bit here so no later dial can
	// draw it; one below the range needs no bit, since the draw never
	// reaches it.
	uint64_t lf = spinlock_acquire_irqsave(&kTcpListLock);
	for (tcp_listener_t* l = kTcpListenerList; l != NULL; l = l->next)
		if (l->port == port)
		{
			spinlock_release_irqrestore(&kTcpListLock, lf);
			if (why) *why = OS64_NET_ERR_PORT_TAKEN;
			return NULL;
		}
	if (port >= TCP_EPHEMERAL_BASE)
	{
		uint32_t bit = port - TCP_EPHEMERAL_BASE;
		if (s_ephemeral_used[bit / 64] & (1ULL << (bit % 64)))
		{
			// The bit is set. A DIAL's port is its own and the answer is
			// no; a bit kept only by PASSIVE streams that outlived their
			// listener (tcp_conn_port_release_locked) is a reservation
			// against dials, not against a replacement listener — accepted
			// streams have their own four-tuples, and a server restarted
			// while old sessions linger must be able to reopen its door
			// (Codex #101 rd8). No listener holds it: checked above.
			for (tcp_conn_t* c = kTcpConnList; c != NULL; c = c->next)
				if (!c->tombstone && c->local_port == port && !c->passive)
				{
					spinlock_release_irqrestore(&kTcpListLock, lf);
					if (why) *why = OS64_NET_ERR_PORT_TAKEN;
					return NULL;
				}
		}
		s_ephemeral_used[bit / 64] |= (1ULL << (bit % 64));
	}
	tcp_listener_t* l = tcp_heap_alloc_locked(sizeof(*l));
	l->port = port;
	l->ip = ip;
	l->next = kTcpListenerList;
	kTcpListenerList = l;
	spinlock_release_irqrestore(&kTcpListLock, lf);

	printd(DEBUG_NET, "tcp: announcing port %u on %s\n", port, ip == 0 ? "every address" : "loopback");
	if (why) *why = 0;
	return l;
}

tcp_conn_t* tcp_listener_accept(tcp_listener_t* l, uint64_t deadline, long* why)
{
	// One GS-relative load: the thread executing this wherever it is
	// resumed. Taken again per call, a two-step read (the CPU's storage,
	// then its currentThread) split by a move would name the old CPU's.
	thread_t *self = current_thread();
	tcp_conn_t* got = NULL;
	long verdict = 0;

	// Inside the row from here to the return: the poll will not free a
	// closed listener while busy is up, whatever a sibling's close does.
	uint64_t irqflags = spinlock_acquire_irqsave(&l->lock);
	l->busy++;
	spinlock_release_irqrestore(&l->lock, irqflags);

	for (;;)
	{
		// The park discipline every blocking read in this OS follows: a
		// registration left by the park we just left is void, cleared
		// before any return can leave the slot naming a thread that has
		// moved on.
		irqflags = spinlock_acquire_irqsave(&l->lock);
		if (l->waiter == self)
			l->waiter = NULL;
		spinlock_release_irqrestore(&l->lock, irqflags);

		if (signal_park_must_end(self))
		{
			verdict = TCP_ERR_INTERRUPTED;
			break;
		}

		irqflags = spinlock_acquire_irqsave(&l->lock);
		// CLOSED IS CHECKED BEFORE THE QUEUE (Codex #101 rd4): tcp_listener_close
		// sets `closed` under this lock and then resets every queued row, so an
		// accept that dequeued first would smuggle out a connection the close
		// is in the middle of tearing down. Both writers hold l->lock, so once
		// close has stamped `closed` no accept takes a row; the queue it leaves
		// behind is the close's to reset.
		if (l->closed)
		{
			// A sibling closed the door under us; the pipe's spelling for
			// "the other end is gone" is the nearest verdict.
			spinlock_release_irqrestore(&l->lock, irqflags);
			verdict = TCP_ERR_RESET;
			break;
		}
		if (l->queue_head != NULL)
		{
			// Hand the oldest completed handshake out. It leaves the
			// listener's ownership here and becomes the caller's — the
			// handle the syscall layer allocates is what owns it now —
			// and its backlog slot is released with it.
			got = l->queue_head;
			l->queue_head = got->accept_next;
			if (l->queue_head == NULL)
				l->queue_tail = NULL;
			got->accept_next = NULL;
			got->listener = NULL;
			got->handles = 1;      // the acceptor's, installed by the syscall layer
			if (l->pending > 0)
				l->pending--;
			spinlock_release_irqrestore(&l->lock, irqflags);
			break;
		}
		if (deadline != 0 && kTicksSinceStart >= deadline)
		{
			spinlock_release_irqrestore(&l->lock, irqflags);
			verdict = TCP_ERR_TIMEOUT;
			break;
		}
		l->waiter = self;
		spinlock_release_irqrestore(&l->lock, irqflags);
		uint64_t wake = kTicksSinceStart + TICKS_PER_SECOND;
		if (deadline != 0 && deadline < wake)
			wake = deadline;
		signal_raise(SIGSLEEP, wake, self);
	}

	irqflags = spinlock_acquire_irqsave(&l->lock);
	l->busy--;
	spinlock_release_irqrestore(&l->lock, irqflags);
	if (why) *why = verdict;
	return got;
}

void tcp_listener_hold(tcp_listener_t* l)
{
	uint64_t irqflags = spinlock_acquire_irqsave(&l->lock);
	l->busy++;
	spinlock_release_irqrestore(&l->lock, irqflags);
}

void tcp_listener_release(tcp_listener_t* l)
{
	uint64_t irqflags = spinlock_acquire_irqsave(&l->lock);
	l->busy--;
	spinlock_release_irqrestore(&l->lock, irqflags);
}

void tcp_listener_close(tcp_listener_t* l)
{
	// Unlisted first, so no SYN can find the door while it is being shut;
	// then everything the row still owns is reset — a queued conn is a
	// promise the machine can no longer keep, a half-open one an answer
	// nobody will read — and handed to the reaper (tcp_abort disowns and
	// detaches). The peer hears RST so it does not retransmit into a void.
	// The row itself joins the closed list for tcp_poll to free.
	uint64_t lf = spinlock_acquire_irqsave(&kTcpListLock);
	tcp_listener_t** pp = &kTcpListenerList;
	while (*pp != NULL && *pp != l)
		pp = &(*pp)->next;
	if (*pp == l)
		*pp = l->next;

	spinlock_acquire(&l->lock);
	l->closed = true;
	l->closed_at = kTicksSinceStart;
	thread_t* w = l->waiter;
	if (w != NULL && w->threadState == THREAD_STATE_ISLEEP)
		l->waiter = NULL;
	else
		w = NULL;
	spinlock_release(&l->lock);

	for (tcp_conn_t* c = kTcpConnList; c != NULL; c = c->next)
	{
		if (c->listener != l)
			continue;
		spinlock_acquire(&c->lock);
		if (c->listener == l && c->state != TCP_CLOSED)
		{
			tcp_send_rst(c->dev, tcp_local_ip(c), c->peer_ip, c->local_port, c->peer_port,
			             c->rcv_nxt, c->snd_nxt, true);
			tcp_abort(c);
		}
		else
			tcp_listener_disown(c);
		spinlock_release(&c->lock);
	}

	l->next = s_closed_listeners;
	s_closed_listeners = l;
	spinlock_release_irqrestore(&kTcpListLock, lf);

	printd(DEBUG_NET, "tcp: port %u no longer announced\n", l->port);
	if (w != NULL)
		scheduler_wake_isleep_thread(w);
}
