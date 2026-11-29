// udp_conn.c — the conversation object: dial, park, deliver, hang up.
//
// The blocking read follows pipe.c's canonical recipe to the letter:
//   1. take the lock, test the condition
//   2. can't proceed? register as waiter, DROP the lock, park (SIGSLEEP
//      with a backstop tick)
//   3. on wake, LOOP AND RE-TEST — a wake is a hint, never a promise.
// The wake side is level-triggered (udp_conn_wake_if_ready re-evaluates
// "ring non-empty", never a remembered edge) which is what makes the whole
// arrangement lost-wakeup-free — same argument, word for word, as pipes.
//
// CONTEXT MAP (who runs where — the part worth being pedantic about):
//   udp_conn_rx        THREAD context: knet draining a card (DOORBELL.md),
//                      or a test injecting at net_device_rx from a test
//                      thread. Enqueues, then WAKES THE PARKED READER
//                      itself — a thread may take the scheduler's queue
//                      lock the way pipe_read and tcp_input do. No ISR
//                      reaches this function: the ISR rings the bell and
//                      leaves (the 9badced rule, untouched).
//   udp_conn_wake_if_ready  processSignals, UNDER the scheduler lock: the
//                      BACKSTOP, not the common path. It catches the one
//                      arrival the wake above cannot — a reader that had
//                      registered but not yet parked when its datagram
//                      landed — exactly as pipe_wake_if_ready does.
//   read/write/dial/close   task context (syscall handlers, kernel tests).

#include <stdint.h>
#include <stdbool.h>
#include "kernel.h"          // kTicksSinceStart — the park backstop clock
#include "serial_logging.h"
#include "memcpy.h"
#include "spinlock.h"
#include "CONFIG.h"
#include "memory/kmalloc.h"
#include "smp_core.h"        // get_core_local_storage — who is reading
#include "signals.h"         // signal_raise(SIGSLEEP) — how a reader parks
#include "scheduler.h"       // scheduler_wake_isleep_thread — how it wakes
#include "driver/system/x86_64.h"   // rdtsc — the arrival stamp
#include "driver/net/net_device.h"
#include "driver/net/net_wire.h"
#include "driver/net/udp.h"
#include "driver/net/udp_conn.h"
#include "time.h"            // wait() — the ARP-retry nap in udp_conn_write

// One second, same value and same meaning as PIPE_BACKSTOP_TICKS: a
// liveness backstop against a missed wake, NOT a poll interval — the
// arrival wake in udp_conn_rx normally wakes a reader the moment its
// datagram lands, and the sweep covers the registered-not-yet-parked case
// a pass later.
#define UDP_CONN_BACKSTOP_TICKS (TICKS_PER_SECOND)

// The live-conversation list, walked by the wake sweep. Guarded by its own
// lock (dial/close mutate from task context while the sweep walks under
// the scheduler lock — irqsave on both sides keeps them honest).
static udp_conn_t* kUdpConnList = NULL;
static spinlock_t s_list_lock;

// Ephemeral ports: IANA's dynamic range, 49152-65535 (RFC 6335 — the range
// exists so well-known services and short-lived clients never fight over a
// number). A free-running cursor; udp_bind's double-bind refusal is the
// collision check, so this loop just walks until a free one answers.
static uint16_t s_next_ephemeral = 49152;

// ── RX: the udp.c bind-table callback ───────────────────────────────────────
static void udp_conn_rx(net_device_t* dev, uint32_t src_ip, uint16_t src_port,
                        const void* data, uint16_t length, void* ctx)
{
	udp_conn_t* c = (udp_conn_t*)ctx;

	// The connected-UDP filter (ruling #4): this handle hears its dialed
	// peer and nobody else. Anything else on our ephemeral port is either
	// a scanner or an accident — counted, dropped, never delivered.
	if (dev != c->dev || src_ip != c->peer_ip || src_port != c->peer_port)
	{
		c->rx_dropped_stranger++;
		return;
	}

	uint64_t irqflags = spinlock_acquire_irqsave(&c->lock);
	if (c->count >= UDP_CONN_QUEUE_SLOTS)
	{
		// Ring full: the newest arrival drops (the bound IS the flow
		// control; see the header). Dropping OLD instead would hand a
		// request/response protocol stale answers — worse than none.
		c->rx_dropped_full++;
		spinlock_release_irqrestore(&c->lock, irqflags);
		return;
	}
	uint16_t slot = (uint16_t)((c->head + c->count) % UDP_CONN_QUEUE_SLOTS);
	uint16_t n = length > UDP_CONN_MAX_DGRAM ? UDP_CONN_MAX_DGRAM : length;
	memcpy(c->slots[slot], (void*)data, n);
	c->lens[slot] = n;
	c->count++;
	c->last_arrival_tsc = rdtsc();

	// WAKE ON ARRIVAL (ARRIVAL_WAKE.md, the shape of tcp_input's tail):
	// claim a parked reader under the conn lock, release, then wake — the
	// conn lock and the scheduler's queue lock are never held together,
	// and past the release only the captured thread pointer is touched.
	// The ISLEEP test is part of the CONDITION: a reader that registered
	// but has not parked yet is left registered for the sweep, because
	// clearing its slot now would lose the wake (the primitive only moves
	// parked threads) and cost it the full backstop second.
	thread_t* w = NULL;
	if (c->waiter != NULL && c->waiter->threadState == THREAD_STATE_ISLEEP)
	{
		w = c->waiter;
		c->waiter = NULL;
	}
	spinlock_release_irqrestore(&c->lock, irqflags);
	if (w != NULL)
		scheduler_wake_isleep_thread(w);
}

// ── The wake sweep: the backstop behind the arrival wake ───────────────────
void udp_conn_wake_if_ready(void)
{
	uint64_t lf = spinlock_acquire_irqsave(&s_list_lock);
	for (udp_conn_t* c = kUdpConnList; c != NULL; c = c->next)
	{
		thread_t* w = NULL;
		uint64_t irqflags = spinlock_acquire_irqsave(&c->lock);
		// The ISLEEP test belongs in the CONDITION, not just in the wake
		// primitive: clearing the registration of a waiter that has not
		// finished parking loses the wake entirely (the primitive only
		// moves ISLEEP threads), and the sleeper then eats its full
		// backstop second. See the long note in icmp_conn.c, where a
		// measured 100-tick "round trip" made it visible.
		// A closed conn is a condition too: the close's own wake misses a
		// reader still mid-park, and this pass is what delivers it.
		if (c->waiter != NULL && (c->count > 0 || c->closed) &&
		    c->waiter->threadState == THREAD_STATE_ISLEEP)
		{
			w = c->waiter;
			c->waiter = NULL;
		}
		spinlock_release_irqrestore(&c->lock, irqflags);

		// The scheduler's own wake primitive does the check-clear-relink
		// behind its queue lock discipline (the 9badced rule: every relink
		// pays the toll). The _locked variant because this sweep runs from
		// processSignals, which already holds kSchedulerSwitchTasksLock —
		// same reasoning, same variant, as pipe_wake_if_ready's calls.
		// (A still-RUNNING waiter is left registered — the primitive's
		// ISLEEP check — and the condition stays true for the next sweep.)
		if (w != NULL)
		{
			scheduler_wake_isleep_thread_locked(w);
			printd(DEBUG_NET | DEBUG_DETAILED, "udp_conn: woke reader on port %u\n", c->local_port);
		}
	}
	spinlock_release_irqrestore(&s_list_lock, lf);
}

// ── Dial ────────────────────────────────────────────────────────────────────
udp_conn_t* udp_conn_dial(net_device_t* dev, uint32_t peer_ip, uint16_t peer_port)
{
	udp_conn_t* c = kmalloc(sizeof(*c));
	if (c == NULL)
		return NULL;
	c->slots = kmalloc(UDP_CONN_QUEUE_SLOTS * UDP_CONN_MAX_DGRAM);
	if (c->slots == NULL)
	{
		kfree(c);
		return NULL;
	}
	// (kmalloc zeroes at the choke point — ring indices, counters, waiter,
	// and lock all start correctly at rest, by house doctrine not luck.)
	c->dev = dev;
	c->peer_ip = peer_ip;
	c->peer_port = peer_port;
	c->holders = 1;   // the handle's; pins add theirs (udp_conn.h LIFETIME)

	// Claim an ephemeral port. udp_bind refuses doubles, so "walk until a
	// bind sticks" is the whole allocator; 200 tries covers pathological
	// clustering (the realistic conflict population is single digits).
	bool bound = false;
	for (int tries = 0; tries < 200 && !bound; tries++)
	{
		uint16_t port = s_next_ephemeral++;
		if (s_next_ephemeral == 0)          // wrapped past 65535
			s_next_ephemeral = 49152;       // stay inside the dynamic range
		if (port < 49152)
			continue;
		if (udp_bind(port, udp_conn_rx, c) == 0)
		{
			c->local_port = port;
			bound = true;
		}
	}
	if (!bound)
	{
		kfree(c->slots);
		kfree(c);
		return NULL;
	}

	uint64_t lf = spinlock_acquire_irqsave(&s_list_lock);
	c->next = kUdpConnList;
	kUdpConnList = c;
	spinlock_release_irqrestore(&s_list_lock, lf);

	printd(DEBUG_NET, "udp_conn: dialed %u.%u.%u.%u:%u from local port %u\n",
	       NET_IPV4_OCTETS(peer_ip), peer_port, c->local_port);
	return c;
}

// ── Read (blocking; task context only) ──────────────────────────────────────
long udp_conn_read(udp_conn_t* c, void* buf, size_t len, uint64_t deadline)
{
	core_local_storage_t* cls = get_core_local_storage();
	thread_t* self = cls->currentThread;

	for (;;)
	{
		// A terminate, or a signal with a handler waiting, outranks the wait
		// — checked at loop top, BEFORE the lock, so a Ctrl+C (or a WINCH)
		// that woke us exits instead of re-parking.
		// And before that check: awake at the top means any registration
		// the last park left is void — cleared here so no return below can
		// leave the slot naming a thread that has moved on (a spurious wake
		// out of a later sleep, or freed memory once it has exited).
		uint64_t irqflags = spinlock_acquire_irqsave(&c->lock);
		if (c->waiter == self)
			c->waiter = NULL;
		spinlock_release_irqrestore(&c->lock, irqflags);

		if (signal_park_must_end(self))
			return UDP_CONN_ERR_INTERRUPTED;

		irqflags = spinlock_acquire_irqsave(&c->lock);
		// Hung up under us — a sibling thread closed the handle while we
		// waited. Our pin kept the memory; the conversation is over.
		if (c->closed)
		{
			spinlock_release_irqrestore(&c->lock, irqflags);
			return UDP_CONN_ERR_CLOSED;
		}
		if (c->count > 0)
		{
			uint16_t slot = c->head;
			uint16_t have = c->lens[slot];
			uint16_t n = (len < have) ? (uint16_t)len : have;
			memcpy(buf, c->slots[slot], n);
			// The tail of a too-big datagram DROPS (the classic UDP
			// truncation contract, stated in os64/net.h) — a datagram is
			// a unit; handing out half now and half later would invent a
			// stream where the protocol promises packets.
			c->head = (uint16_t)((c->head + 1) % UDP_CONN_QUEUE_SLOTS);
			c->count--;
			c->rx_delivered++;
			spinlock_release_irqrestore(&c->lock, irqflags);
			return (long)n;
		}

		// Deadline check AFTER the data check, under the same lock: a
		// datagram that arrived at the buzzer still counts (data outranks
		// the clock). No deregistration needed here — the loop top already
		// voided it, and nothing has re-registered since.
		if (deadline != 0 && kTicksSinceStart >= deadline)
		{
			spinlock_release_irqrestore(&c->lock, irqflags);
			return UDP_CONN_ERR_TIMEOUT;
		}

		// Nothing yet: register, drop the lock, park. An arrival (or the
		// sweep) may fire between the release and the sigaction — that's
		// the race the backstop tick and the loop-and-retest exist to make
		// harmless.
		// Park until the backstop OR the caller's deadline, first to land.
		c->waiter = self;
		spinlock_release_irqrestore(&c->lock, irqflags);
		uint64_t wake = kTicksSinceStart + UDP_CONN_BACKSTOP_TICKS;
		if (deadline != 0 && deadline < wake)
			wake = deadline;
		signal_raise(SIGSLEEP, wake, self);
	}
}

// ── Write (one datagram; task context only) ─────────────────────────────────
long udp_conn_write(udp_conn_t* c, const void* buf, size_t len)
{
	if (len == 0 || len > UDP_CONN_MAX_DGRAM)
		return -1;   // a datagram is atomic: oversize is an ERROR, never a loop

	// udp_send's -2 means "next hop unresolved, ARP query just went out" —
	// the documented first-packet behavior. Task context may sleep, so
	// HERE (unlike the RX-context responders) we can simply wait out the
	// resolution: retry for up to ~500ms, which is geological time for an
	// ARP round trip on any link this OS has met.
	//
	// EVERY attempt re-asks whether a sibling has hung up meanwhile, and
	// counts itself in `sending` while the datagram is on its way out: the
	// close waits for that count before it unbinds the port, so a datagram
	// can never leave from a port a later dial already owns (Codex #101
	// rd7).
	for (int tries = 0; tries < 50; tries++)
	{
		uint64_t irqflags = spinlock_acquire_irqsave(&c->lock);
		if (c->closed)
		{
			spinlock_release_irqrestore(&c->lock, irqflags);
			return UDP_CONN_ERR_CLOSED;   // hung up under us; the port is (being) unbound
		}
		c->sending++;
		spinlock_release_irqrestore(&c->lock, irqflags);

		int32_t rc = udp_send(c->dev, c->peer_ip, c->local_port, c->peer_port,
		                      buf, (uint16_t)len);

		irqflags = spinlock_acquire_irqsave(&c->lock);
		c->sending--;
		spinlock_release_irqrestore(&c->lock, irqflags);

		if (rc == 0)
			return (long)len;
		if (rc != -2)
			return -1;
		wait(10);
	}
	// Neighbor never answered ARP — the peer's problem is now the caller's,
	// delivered as TIMEOUT (not a generic -1) so silence is tellable from
	// a bad argument at every layer up to ring 3.
	return UDP_CONN_ERR_TIMEOUT;
}

// ── Close ───────────────────────────────────────────────────────────────────
void udp_conn_close(udp_conn_t* c)
{
	// Hang up FIRST, then wait out any writer already past its own check
	// (udp_conn.h sending) before the port is given back: a writer that
	// saw "not closed" sends from THIS port, and the port must still be
	// ours while it does. A send is microseconds; the wait is a few spins.
	uint64_t irqflags = spinlock_acquire_irqsave(&c->lock);
	c->closed = true;
	// And tell a reader parked on the ring — a SIBLING THREAD of the
	// closer, holding the conn through its pin — that the conversation is
	// over. A reader still mid-park is left registered for the sweep,
	// whose condition now includes `closed` (the pipe.c claim discipline).
	thread_t* w = NULL;
	if (c->waiter != NULL && c->waiter->threadState == THREAD_STATE_ISLEEP)
	{
		w = c->waiter;
		c->waiter = NULL;
	}
	while (c->sending != 0)
	{
		spinlock_release_irqrestore(&c->lock, irqflags);
		wait(1);
		irqflags = spinlock_acquire_irqsave(&c->lock);
	}
	spinlock_release_irqrestore(&c->lock, irqflags);
	if (w != NULL)
		scheduler_wake_isleep_thread(w);

	// Stop arrivals: after udp_unbind returns, udp.c can never call
	// udp_conn_rx with this conn again, and no writer can start a send.
	udp_unbind(c->local_port);

	udp_conn_release(c);   // the handle's hold; the last one frees
}

void udp_conn_ref(udp_conn_t* c)
{
	__sync_fetch_and_add(&c->holders, 1);
}

void udp_conn_release(udp_conn_t* c)
{
	if (__sync_sub_and_fetch(&c->holders, 1) > 0)
		return;

	// Last holder: off the sweep list, then the memory. No RX can reach it
	// (unbound at the close) and no reader is inside it (they hold it).
	uint64_t lf = spinlock_acquire_irqsave(&s_list_lock);
	udp_conn_t** pp = &kUdpConnList;
	while (*pp != NULL && *pp != c)
		pp = &(*pp)->next;
	if (*pp == c)
		*pp = c->next;
	spinlock_release_irqrestore(&s_list_lock, lf);

	kfree(c->slots);
	kfree(c);
}
