// icmp_conn.c — dial an echo conversation; the object under `ping`.
//
// Structurally this is udp_conn's twin (registry list, reply ring,
// park-and-sweep blocking read), so read that file's context map first if
// this one's locking looks terse. The differences are all consequences of
// echo having no ports: the identifier is allocated here instead of by a
// bind table, delivery is routed by icmp.c calling icmp_conn_deliver
// instead of by a port demux, and a "connection" filters on identifier +
// peer address rather than a four-tuple.

#include <stdint.h>
#include <stdbool.h>
#include "kernel.h"
#include "serial_logging.h"
#include "memcpy.h"
#include "spinlock.h"
#include "CONFIG.h"
#include "memory/kmalloc.h"
#include "smp_core.h"
#include "signals.h"
#include "scheduler.h"
#include "time.h"            // wait() — the ARP-resolution retry nap in write
#include "driver/system/x86_64.h"   // rdtsc — the arrival stamp
#include "driver/net/net_device.h"
#include "driver/net/net_wire.h"
#include "driver/net/icmp.h"
#include "driver/net/icmp_conn.h"

static icmp_conn_t* kIcmpConnList = NULL;
static spinlock_t s_list_lock;

// Identifiers are ours to hand out. Starting at 0x6F00 ("o") makes os64's
// pings recognizable in someone else's packet capture — a courtesy to the
// next person debugging this network, and a debugging aid for us.
static uint16_t s_next_identifier = 0x6F00;

icmp_conn_t* icmp_conn_dial(net_device_t* dev, uint32_t peer_ip)
{
	icmp_conn_t* c = kmalloc(sizeof(*c));
	if (c == NULL)
		return NULL;
	c->slots = kmalloc(ICMP_CONN_QUEUE_SLOTS * ICMP_CONN_MAX_PAYLOAD);
	if (c->slots == NULL)
	{
		kfree(c);
		return NULL;
	}
	c->dev = dev;
	c->peer_ip = peer_ip;
	c->next_sequence = 1;   // ping counts from 1; seq 0 reads as "unset"
	c->holders = 1;         // the handle's; pins add theirs (icmp_conn.h LIFETIME)

	uint64_t lf = spinlock_acquire_irqsave(&s_list_lock);
	// Walk until we find an identifier nobody is using. The population is
	// tiny (one per open ping), so a linear check is the whole allocator.
	bool taken;
	uint16_t tries = 0;
	do
	{
		c->identifier = s_next_identifier++;
		if (s_next_identifier == 0)
			s_next_identifier = 0x6F00;
		taken = false;
		for (icmp_conn_t* t = kIcmpConnList; t != NULL; t = t->next)
			if (t->identifier == c->identifier)
			{
				taken = true;
				break;
			}
	} while (taken && ++tries < 256);
	if (taken)
	{
		spinlock_release_irqrestore(&s_list_lock, lf);
		kfree(c->slots);
		kfree(c);
		return NULL;
	}
	c->next = kIcmpConnList;
	kIcmpConnList = c;
	spinlock_release_irqrestore(&s_list_lock, lf);

	printd(DEBUG_NET, "icmp: dialed %u.%u.%u.%u (identifier 0x%x)\n",
	       NET_IPV4_OCTETS(peer_ip), c->identifier);
	return c;
}

long icmp_conn_write(icmp_conn_t* c, const void* buf, size_t len)
{
	if (len > ICMP_CONN_MAX_PAYLOAD)
		return -1;   // over MTU: refused, never fragmented (the Phase 2 stance)
	if (c->closed)
		return ICMP_CONN_ERR_CLOSED;   // hung up under us; no reply would be delivered

	uint64_t irqflags = spinlock_acquire_irqsave(&c->lock);
	uint16_t seq = c->next_sequence++;
	spinlock_release_irqrestore(&c->lock, irqflags);

	// icmp_send_echo carries OUR identifier and sequence; the payload is
	// the caller's business (a timestamp, a pattern, whatever `ping`
	// wants to recognize when it comes home).
	//
	// -2 = "next hop unresolved, ARP query just fired" — and unlike the
	// RX-context responders, we are task context and may simply wait it
	// out (the same loop udp_conn_write has had all along; this one shipped
	// without it, and a long-running ping paid for the asymmetry ONCE PER
	// MINUTE: the ARP cache's 60s lazy TTL expired the gateway entry, the
	// next echo ate the first-packet drop, and write() failed for one
	// beat. 500ms of retries is geological time for an ARP round trip.)
	// EVERY attempt re-asks whether a sibling has hung up meanwhile, and
	// counts itself in `sending` while the request is on its way out (the
	// UDP writer's rule): the close waits that count out, so the check and
	// the send are one interval as far as a close can tell, and no request
	// leaves after the conversation is hung up — a success whose reply
	// delivery would discard (Codex #101 rd8, rd9).
	for (int tries = 0; tries < 50; tries++)
	{
		irqflags = spinlock_acquire_irqsave(&c->lock);
		if (c->closed)
		{
			spinlock_release_irqrestore(&c->lock, irqflags);
			return ICMP_CONN_ERR_CLOSED;   // hung up under us
		}
		c->sending++;
		spinlock_release_irqrestore(&c->lock, irqflags);

		int32_t rc = icmp_send_echo(c->dev, c->peer_ip, c->identifier, seq,
		                            buf, (uint16_t)len);

		irqflags = spinlock_acquire_irqsave(&c->lock);
		c->sending--;
		spinlock_release_irqrestore(&c->lock, irqflags);

		if (rc == 0)
		{
			c->requests_sent++;
			return (long)len;
		}
		if (rc != -2)
			return -1;
		wait(10);
	}
	// Neighbor never answered ARP: nobody home at the next hop. TIMEOUT,
	// not a generic -1 — the caller can tell silence from a bad argument.
	return ICMP_CONN_ERR_TIMEOUT;
}

// THREAD context (knet draining a card, or a test injecting at the seam):
// enqueue, then wake the parked reader on arrival. Same rule, same shape,
// as udp_conn_rx — see its context map for who may take which lock.
void icmp_conn_deliver(net_device_t *dev, uint32_t src_ip, uint16_t identifier,
                       const void* payload, uint16_t length)
{
	// THE CONN IS LOCKED BEFORE THE LIST LOCK DROPS (tcp.c's demux
	// discipline): the last holder's release unlinks under the list lock
	// and then takes the conn lock once before freeing, so a conn found
	// here is either locked by us before the freer gets the list — and the
	// freer waits — or already gone before we look. A closed conn is
	// skipped: its reader has been told, and it takes no more replies.
	uint64_t lf = spinlock_acquire_irqsave(&s_list_lock);
	icmp_conn_t* c = NULL;
	for (icmp_conn_t* t = kIcmpConnList; t != NULL; t = t->next)
		if (t->dev == dev && t->identifier == identifier && t->peer_ip == src_ip && !t->closed)
		{
			c = t;
			spinlock_acquire(&c->lock);
			break;
		}
	if (c == NULL)
	{
		spinlock_release_irqrestore(&s_list_lock, lf);
		return;   // nobody's conversation (or a stale reply after close)
	}
	spinlock_release(&s_list_lock);   // lf now belongs to c->lock
	uint64_t irqflags = lf;

	if (c->count >= ICMP_CONN_QUEUE_SLOTS)
	{
		c->dropped_full++;   // asking faster than reading: the newest waits for nobody
		spinlock_release_irqrestore(&c->lock, irqflags);
		return;
	}
	uint16_t slot = (uint16_t)((c->head + c->count) % ICMP_CONN_QUEUE_SLOTS);
	uint16_t n = length > ICMP_CONN_MAX_PAYLOAD ? ICMP_CONN_MAX_PAYLOAD : length;
	memcpy(c->slots[slot], (void*)payload, n);
	c->lens[slot] = n;
	c->count++;
	c->replies_delivered++;
	c->last_arrival_tsc = rdtsc();

	// WAKE ON ARRIVAL, udp_conn_rx's tail: claim a PARKED reader under the
	// conn lock, release, then wake; a registered-not-parked reader stays
	// registered for the sweep (see icmp_conn_wake_if_ready for why that
	// window matters — it was once a 100-tick "round trip").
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

long icmp_conn_read(icmp_conn_t* c, void* buf, size_t len, uint64_t deadline)
{
	core_local_storage_t* cls = get_core_local_storage();
	thread_t* self = cls->currentThread;

	for (;;)
	{
		// Awake at the top: a registration left by the park we just came
		// out of is void, and it must be gone before any return below can
		// leave the slot naming a thread that has moved on (a spurious
		// wake out of a later sleep — or freed memory, once it has exited).
		uint64_t irqflags = spinlock_acquire_irqsave(&c->lock);
		if (c->waiter == self)
			c->waiter = NULL;
		spinlock_release_irqrestore(&c->lock, irqflags);

		if (signal_park_must_end(self))   // a terminate, or a signal a handler is waiting for
			return ICMP_CONN_ERR_INTERRUPTED;

		irqflags = spinlock_acquire_irqsave(&c->lock);
		// Hung up under us — a sibling thread closed the handle while we
		// waited. Our pin kept the memory; the conversation is over.
		if (c->closed)
		{
			spinlock_release_irqrestore(&c->lock, irqflags);
			return ICMP_CONN_ERR_CLOSED;
		}
		if (c->count > 0)
		{
			uint16_t slot = c->head;
			uint16_t have = c->lens[slot];
			uint16_t n = (len < have) ? (uint16_t)len : have;
			memcpy(buf, c->slots[slot], n);
			c->head = (uint16_t)((c->head + 1) % ICMP_CONN_QUEUE_SLOTS);
			c->count--;
			spinlock_release_irqrestore(&c->lock, irqflags);
			return (long)n;
		}
		// Deadline check comes AFTER the data check, under the same lock:
		// a reply that arrived at the buzzer is still a reply (data
		// outranks the clock). No deregistration needed here — the loop
		// top already voided it, and nothing has re-registered since.
		if (deadline != 0 && kTicksSinceStart >= deadline)
		{
			spinlock_release_irqrestore(&c->lock, irqflags);
			return ICMP_CONN_ERR_TIMEOUT;
		}
		c->waiter = self;
		spinlock_release_irqrestore(&c->lock, irqflags);
		// A ping that gets no answer must not park forever: park until the
		// backstop OR the caller's deadline, whichever lands first. Timeout
		// POLICY still belongs to `ping` (how long is too long, what to
		// print) — what the kernel now provides is the mechanism, because
		// a policy nobody can implement is just a comment. (It was: this
		// paragraph used to end "the utility decides what silence MEANS"
		// while offering the utility no way to act on the decision.)
		uint64_t wake = kTicksSinceStart + TICKS_PER_SECOND;
		if (deadline != 0 && deadline < wake)
			wake = deadline;
		signal_raise(SIGSLEEP, wake, self);
	}
}

void icmp_conn_wake_if_ready(void)
{
	uint64_t lf = spinlock_acquire_irqsave(&s_list_lock);
	for (icmp_conn_t* c = kIcmpConnList; c != NULL; c = c->next)
	{
		thread_t* w = NULL;
		uint64_t irqflags = spinlock_acquire_irqsave(&c->lock);
		// THE ISLEEP CHECK IS PART OF THE CONDITION, not just the wake.
		// A registered waiter has a window between "c->waiter = self" and
		// actually reaching ISLEEP; if the sweep clears the registration
		// during that window, scheduler_wake_isleep_thread_locked
		// silently declines (it only moves parked threads) and NOBODY
		// wakes the sleeper — it eats the full 1-second backstop instead.
		// Measured on the first ICMP boot: every echo reported an RTT of
		// exactly 100 ticks, which is the backstop, not the network.
		// Leaving a not-yet-parked waiter REGISTERED costs it one more
		// pass (a tick at most). This sweep is that case's only waker; a
		// reader already parked is woken by icmp_conn_deliver on arrival.
		// A closed conn is a condition too: the close's own wake misses a
		// reader still mid-park, and this pass is what delivers it.
		if (c->waiter != NULL && (c->count > 0 || c->closed) &&
		    c->waiter->threadState == THREAD_STATE_ISLEEP)
		{
			w = c->waiter;
			c->waiter = NULL;
		}
		spinlock_release_irqrestore(&c->lock, irqflags);
		if (w != NULL)
			scheduler_wake_isleep_thread_locked(w);
	}
	spinlock_release_irqrestore(&s_list_lock, lf);
}

void icmp_conn_close(icmp_conn_t* c)
{
	// Hang up, and tell a reader parked on the ring — a SIBLING THREAD of
	// the closer, holding the conn through its pin — that no reply is
	// coming. A reader still mid-park is left registered for the sweep,
	// whose condition now includes `closed`. Delivery stops finding the
	// conn from here on (it skips closed rows).
	uint64_t irqflags = spinlock_acquire_irqsave(&c->lock);
	c->closed = true;
	thread_t* w = NULL;
	if (c->waiter != NULL && c->waiter->threadState == THREAD_STATE_ISLEEP)
	{
		w = c->waiter;
		c->waiter = NULL;
	}
	// A writer already past its own "not closed" check is mid-send: wait it
	// out (icmp_conn.h sending) so the close returns with no request in
	// flight — a send is microseconds, the wait a few spins.
	while (c->sending != 0)
	{
		spinlock_release_irqrestore(&c->lock, irqflags);
		wait(1);
		irqflags = spinlock_acquire_irqsave(&c->lock);
	}
	spinlock_release_irqrestore(&c->lock, irqflags);
	if (w != NULL)
		scheduler_wake_isleep_thread(w);

	icmp_conn_release(c);   // the handle's hold; the last one frees
}

void icmp_conn_ref(icmp_conn_t* c)
{
	__sync_fetch_and_add(&c->holders, 1);
}

void icmp_conn_release(icmp_conn_t* c)
{
	if (__sync_sub_and_fetch(&c->holders, 1) > 0)
		return;

	// Last holder: unlink under the list lock, then pass through the conn
	// lock once — a delivery that found this row before the unlink holds
	// that lock until it is done with the row (icmp_conn_deliver), so
	// taking it here is what makes the frees below race nothing.
	uint64_t lf = spinlock_acquire_irqsave(&s_list_lock);
	icmp_conn_t** pp = &kIcmpConnList;
	while (*pp != NULL && *pp != c)
		pp = &(*pp)->next;
	if (*pp == c)
		*pp = c->next;
	spinlock_acquire(&c->lock);
	spinlock_release(&c->lock);
	spinlock_release_irqrestore(&s_list_lock, lf);

	kfree(c->slots);
	kfree(c);
}
