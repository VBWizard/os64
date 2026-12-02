// Protocol event tests against tcp.c. Host stubs exercise state and bytes;
// they do not establish scheduler, IRQ or DMA correctness.
static net_device_t dev = {1500};
static tcp_conn_t* init(void)
{
	tcp_conn_t* c = calloc(1, sizeof(*c));
	c->state = TCP_ESTABLISHED; c->dev = &dev; c->peer_ip = 0x0a000202;
	c->handles = 1;   // the fixture owns a live handle; zero means a closed line
	c->local_port = 50000; c->peer_port = 7200; c->rcv_nxt = 5000;
	c->snd_una = c->snd_nxt = c->snd_max = c->recover = 1000;
	c->snd_wl1 = 5000; c->snd_wl2 = 1000;
	c->snd_wnd = 65535; c->snd_mss = 1000; c->cwnd = 10000; c->ssthresh = 65536;
	c->rto = c->rto_ticks = 20;
	c->rcv_buf = calloc(1, TCP_RCV_BUF); c->snd_buf = calloc(1, TCP_SND_BUF);
	kTcpConnList = c; kTicksSinceStart = 100; npackets = 0;
	disposition = IPV4_TX_SENT; dev.mtu = 1500;
	cls.currentThread = &test_thread; interrupted = false; sleeps = 0; sleep_hook = NULL;
	s_tomb_head = s_tomb_tail = NULL; s_tomb_count = 0;
	memset(&kTcpStats, 0, sizeof(kTcpStats));
	return c;
}

static void cleanup(tcp_conn_t* c)
{
	free(c->snd_buf); free(c->rcv_buf); free(c); kTcpConnList = NULL;
}

static void incoming_on(net_device_t *nic, uint32_t dst, tcp_conn_t* c, uint32_t seq, uint32_t ack, uint16_t win, uint8_t flags)
{
	uint8_t b[20] = {0}, pseudo[12] = {0};
	net_write16(b, c->peer_port); net_write16(b + 2, c->local_port);
	net_write32(b + 4, seq); net_write32(b + 8, ack);
	b[12] = 0x50; b[13] = flags; net_write16(b + 14, win);
	net_write32(pseudo, c->peer_ip); net_write32(pseudo + 4, dst);
	pseudo[9] = 6; net_write16(pseudo + 10, 20);
	net_write16(b + 16, net_checksum_fold(net_checksum_add(net_checksum_add(0, pseudo, 12), b, 20)));
	tcp_input(nic, c->peer_ip, dst, b, 20);
}

static void incoming(tcp_conn_t* c, uint32_t seq, uint32_t ack, uint16_t win, uint8_t flags)
{
	incoming_on(&dev, kNetIPv4Address, c, seq, ack, win, flags);
}

static void ack(tcp_conn_t* c, uint32_t n, uint16_t win)
{
	incoming(c, c->rcv_nxt, n, win, TCP_ACK);
}

static void deadline(tcp_conn_t* c)
{
	assert(c->send_timer != TCP_TIMER_IDLE);
	kTicksSinceStart = c->send_deadline;
	tcp_poll();
}

static void test_submissions(void)
{
	for (unsigned fate = IPV4_TX_SENT; fate <= IPV4_TX_DROPPED; fate++)
		for (unsigned kind = 0; kind < 3; kind++)
		{
			tcp_conn_t* c = init(); disposition = fate;
			if (kind == 0) { c->state = TCP_SYN_SENT; tcp_send_syn(c); }
			if (kind == 1) { c->snd_count = 1000; tcp_output(c, 0); }
			if (kind == 2) tcp_conn_close(c);
			unsigned span = kind == 1 ? 1000 : 1;
			assert(c->snd_max == 1000 + span && c->snd_nxt == c->snd_max);
			assert(c->send_timer == TCP_TIMER_RETRANSMIT && npackets == 1);
			kTicksSinceStart++; tcp_poll(); assert(npackets == 1);
			deadline(c);
			assert(npackets == 2 && c->retries == 1 && tcp_unacked(c));
			assert(packets[1].seq == 1000 && packets[1].len == (kind == 1 ? 1000 : 0));
			assert(c->send_timer == TCP_TIMER_RETRANSMIT);
			cleanup(c);
		}
	// Construction failures stop immediately; no impossible-packet loop.
	for (unsigned kind = 0; kind < 3; kind++)
	{
		tcp_conn_t* c = init(); dev.mtu = 39;
		if (kind == 0) { c->state = TCP_SYN_SENT; tcp_send_syn(c); }
		if (kind == 1) { c->snd_count = 1000; tcp_output(c, 0); }
		if (kind == 2) tcp_conn_close(c);
		assert(c->state == TCP_CLOSED && c->send_timer == TCP_TIMER_IDLE);
		assert(c->snd_max == c->snd_una); cleanup(c);
	}
}

static void test_handshake_reset(void)
{
    tcp_conn_t* c = init(); c->state = TCP_SYN_SENT;
    tcp_send_syn(c); deadline(c);
    incoming(c, 9000, c->snd_max, 4096, TCP_SYN | TCP_ACK);
    assert(c->state == TCP_ESTABLISHED && !c->recover_valid);
    assert(c->send_timer == TCP_TIMER_IDLE && c->snd_mss == 536);
    assert(c->snd_wnd == 4096 && c->retries == 0 && !c->rtt_timing);
    c->snd_count = 1000; tcp_output(c, 0);
    incoming(c, c->rcv_nxt, c->snd_una, 4096, TCP_RST | TCP_ACK);
    assert(c->state == TCP_CLOSED && c->send_timer == TCP_TIMER_IDLE && !c->rtt_timing);
    cleanup(c);
}

static void test_lifetime(void)
{
	for (unsigned zero = 0; zero < 2; zero++)
		for (unsigned data = 0; data < 2; data++)
		{
			tcp_conn_t* c = init(); c->snd_count = data ? 1000 : 0;
			c->snd_wnd = zero ? 0 : 65535; disposition = IPV4_TX_DROPPED;
			tcp_conn_close(c); uint64_t end = c->detached_deadline;
			for (unsigned i = 0; i < 7; i++) { kTicksSinceStart++; tcp_poll(); }
			assert(c->state != TCP_CLOSED && !c->stripped);
			while (c->state != TCP_CLOSED) { kTicksSinceStart++; tcp_poll(); }
			assert(kTicksSinceStart <= end && c->stripped);
			cleanup(c);
		}
	// An owned zero-window connection can wait beyond the orphan bound.
	tcp_conn_t* c = init(); c->snd_count = 1000; c->snd_wnd = 0; tcp_output(c, 0);
	for (unsigned i = 0; i < 12; i++) deadline(c);
	assert(kTicksSinceStart > 100 + TCP_DETACHED_IDLE_TICKS && !c->reset && c->retries == 0);
	// Reopening and ACK progress before detached expiry retain queued data.
	tcp_conn_close(c); uint64_t old_end = c->detached_deadline;
	kTicksSinceStart = old_end - 1; ack(c, c->snd_una, 65535);
	ack(c, c->snd_una + 1000, 65535);
	assert(c->detached_deadline > old_end && c->snd_count == 0);
	ack(c, c->snd_max, 65535); assert(c->state == TCP_FIN_WAIT_2);
	kTicksSinceStart = c->detached_deadline; tcp_poll();
	assert(c->state == TCP_CLOSED && c->stripped); cleanup(c);
}

static void test_rto(void)
{
	tcp_conn_t* c = init(); c->snd_count = 10000; tcp_output(c, 0);
	disposition = IPV4_TX_DROPPED; deadline(c);
	assert(c->snd_max == 11000 && c->snd_nxt == 2000 && tcp_bytes_in_flight(c) == 10000);
	assert(c->send_timer == TCP_TIMER_RETRANSMIT && c->ssthresh == 5000);
	deadline(c); assert(c->ssthresh == 5000 && c->retries == 2);
	// Queue becomes usable: ACK of the resend clocks out the next range.
	disposition = IPV4_TX_SENT; ack(c, 2000, 65535);
	assert(c->retries == 0 && c->snd_nxt > 2000 && c->snd_max == 11000);
	ack(c, 11000, 65535);
	assert(c->snd_count == 0 && c->send_timer == TCP_TIMER_IDLE && !c->recover_valid);
	cleanup(c);
}

static void test_congestion(void)
{
	tcp_conn_t* c = init(); c->snd_count = 20000; tcp_output(c, 0);
	ack(c, 1000, 65535); assert(c->limited_bytes == 1000);
	ack(c, 1000, 65535); assert(c->limited_bytes == 2000 && c->snd_max == 13000);
	ack(c, 1000, 65535);
	assert(c->fast_recovery && c->ssthresh == 5000 && c->cwnd == 8000);
	assert(kTcpStats.fast_retransmits == 1);
	ack(c, 1001, 65535); assert(c->cwnd == 7999 && c->fast_recovery);
	ack(c, 2001, 65535); assert(c->cwnd == 7999 && c->fast_recovery);
	for (unsigned i = 0; i < 300; i++) ack(c, 2001, 65535);
	assert(c->dup_acks == 255 && c->fast_recovery && c->cwnd <= TCP_SND_BUF);
	uint32_t recover = c->recover; ack(c, recover, 65535);
	assert(!c->fast_recovery && !c->recover_valid && c->cwnd == 5000);
	cleanup(c);
	// A fully retired recovery cannot suppress a new loss after 2 GiB.
	c = init(); c->snd_una = c->snd_nxt = c->snd_max = 1000u + 0x80000010u;
	c->snd_count = 10000; tcp_output(c, 0);
	for (unsigned i = 0; i < 3; i++) ack(c, c->snd_una, 65535);
	assert(c->fast_recovery && kTcpStats.fast_retransmits == 1); cleanup(c);
	// Restart after actual sends and complete acknowledgment, then idle.
	c = init(); c->snd_count = 1000; tcp_output(c, 0); ack(c, 2000, 65535);
	c->cwnd = 65536; kTicksSinceStart += 6000; c->snd_count = 65535; tcp_output(c, 0);
	assert(c->snd_max - c->snd_una == 10000 && c->cwnd == 10000); cleanup(c);
}

static void test_persist(void)
{
	for (unsigned fate = IPV4_TX_SENT; fate <= IPV4_TX_DROPPED; fate++)
		for (unsigned reply = 0; reply < 2; reply++)
			for (unsigned fin = 0; fin < 2; fin++)
			{
				tcp_conn_t* c = init(); c->snd_wnd = 0; disposition = fate;
				if (fin) tcp_conn_close(c); else { c->snd_count = 1000; tcp_output(c, 0); }
				assert(c->send_timer == TCP_TIMER_PERSIST && !tcp_unacked(c));
				uint64_t times[] = {200, 400, 800, 1600};
				for (unsigned i = 0; i < 4; i++)
				{
					deadline(c); assert(packets[npackets - 1].tick == times[i]);
					assert(c->probe_pending && c->snd_max == 1000 && c->snd_nxt == 1000);
					assert(c->cwnd == 10000 && c->retries == 0);
					uint64_t next = c->send_deadline;
					if (reply) ack(c, 1000, 0);
					assert(c->send_deadline == next);
				}
				ack(c, 1002, 65535); assert(c->snd_una == 1000); // never offered
				disposition = IPV4_TX_SENT; ack(c, 1001, 65535);
				assert(c->snd_una == 1001 && !c->probe_pending);
				if (fin) assert(c->state == TCP_FIN_WAIT_2 && c->send_timer == TCP_TIMER_IDLE);
				else { ack(c, c->snd_max, 65535); assert(!c->snd_count); }
				cleanup(c);
			}
	// Shrinking a window with a flight outstanding enters persist directly.
	tcp_conn_t* c = init(); c->snd_count = 10000; tcp_output(c, 0);
	ack(c, 1000, 0); assert(c->send_timer == TCP_TIMER_PERSIST && tcp_unacked(c));
	deadline(c); assert(c->retries == 0 && c->snd_max == 11000);
	ack(c, 11000, 65535); assert(!c->snd_count && c->send_timer == TCP_TIMER_IDLE);
	cleanup(c);
}

static void test_wrap_fin_window(void)
{
	// The ring wraps under the three segments: the head sits 536 bytes
	// before the end, sized from TCP_SND_BUF so the wrap survives the ring
	// growing.
	tcp_conn_t* c = init(); c->snd_una = c->snd_nxt = c->snd_max = 0xfffffff0u;
	c->snd_head = TCP_SND_BUF - 536; c->snd_count = 3000;
	for (unsigned i = 0; i < c->snd_count; i++) c->snd_buf[(c->snd_head + i) % TCP_SND_BUF] = (uint8_t)i;
	tcp_conn_close(c); assert(c->snd_fin_sent && npackets == 3);
	for (unsigned i = 0; i < 3; i++)
		for (unsigned j = 0; j < packets[i].len; j++) assert(packets[i].payload[j] == (uint8_t)(i * 1000 + j));
	uint32_t end = c->snd_max; deadline(c);
	assert(seq_lt(c->snd_nxt, end) && c->snd_fin_sent);
	ack(c, end, 65535);
	assert(!c->snd_count && c->state == TCP_FIN_WAIT_2 && c->snd_head == (TCP_SND_BUF - 536 + 3000) % TCP_SND_BUF);
	incoming(c, c->rcv_nxt, end, 65535, TCP_FIN | TCP_ACK); tcp_poll();
	assert(c->state == TCP_TIME_WAIT && c->stripped); cleanup(c);
	// FIN waits for its own receive-window sequence unit.
	c = init(); c->snd_wnd = 1000; c->snd_count = 1000; tcp_conn_close(c);
	assert(!c->snd_fin_sent && c->snd_max == 2000);
	ack(c, 2000, 1); assert(c->snd_fin_sent && c->snd_max == 2001); cleanup(c);
	// A stale sequence must not overwrite a newer window with the same ACK.
	c = init(); incoming(c, 5001, 1000, 0, TCP_ACK); incoming(c, 5000, 1000, 4000, TCP_ACK);
	assert(c->snd_wnd == 0); cleanup(c);
}

// Drive multiple ring turns through a peer that retains out-of-order bytes.
// Independent data/ACK losses force both duplicate-ACK and timeout recovery.
static void test_stream(void)
{
    // More than one whole ring, sized from TCP_SND_BUF: the point of the
    // test is the wrapped copies, acks and resends, and a fixed count
    // stopped wrapping the day the ring grew.
    const unsigned total = TCP_SND_BUF + 150000;
    unsigned msses[] = {48, 536, 1460};
    unsigned windows[] = {100, 4000, 65535};
    for (unsigned m = 0; m < 3; m++)
        for (unsigned w = 0; w < 3; w++)
        {
            tcp_conn_t* c = init();
            uint32_t base = 0xffff0000u;
            c->snd_una = c->snd_nxt = c->snd_max = base;
            c->snd_mss = msses[m]; c->cwnd = 10 * msses[m];
            c->snd_wnd = windows[w];
            uint8_t* seen = calloc(total + 1, 1);
            unsigned produced = 0, received = 0, examined = 0, replies = 0;
            for (unsigned round = 0; round < 400000 && received <= total; round++)
            {
                // The capture array is finite and a ring's worth of
                // stream is thousands of segments: keep only what the
                // examination below has not reached yet.
                memmove(packets, packets + examined, (npackets - examined) * sizeof packets[0]);
                npackets -= examined; examined = 0;
                unsigned n = total - produced;
                if (n > TCP_SND_BUF - c->snd_count) n = TCP_SND_BUF - c->snd_count;
                for (unsigned j = 0; j < n; j++)
                    c->snd_buf[(c->snd_head + c->snd_count + j) % TCP_SND_BUF] = (uint8_t)((produced + j) * 37u + 11u);
                c->snd_count += n; produced += n;
                if (produced == total && !c->detached) tcp_conn_close(c);
                else tcp_output(c, 0);
                // Snapshot the pass: ACK-generated packets belong to the next round.
                unsigned end = npackets;
                while (examined < end)
                {
                    struct packet* p = &packets[examined++];
                    if (examined % 7 == 0) continue;
                    unsigned offset = p->seq - base;
                    assert(offset + p->len <= total);
                    for (unsigned j = 0; j < p->len; j++)
                    {
                        assert(p->payload[j] == (uint8_t)((offset + j) * 37u + 11u));
                        seen[offset + j] = 1;
                    }
                    if (p->flags & TCP_FIN) { assert(offset + p->len == total); seen[total] = 1; }
                    while (received <= total && seen[received]) received++;
                    if (++replies % 13) ack(c, base + received, (uint16_t)windows[w]);
                }
                kTicksSinceStart++;
                tcp_poll();
                assert(!c->reset);
            }
            assert(received == total + 1);
            ack(c, base + received, (uint16_t)windows[w]);
            assert(c->state == TCP_FIN_WAIT_2 && c->snd_count == 0);
            free(seen); cleanup(c);
        }
}

static void test_arp_hold(void)
{
	// A parked segment holds output until it is acknowledged: passes under
	// the hold submit nothing however long ARP takes (a second frame would
	// replace the first in the waiting room), and the parked unit's ACK
	// resumes the cursor where it stopped — nothing sits with no flight and
	// no timer, because the parked unit keeps the RTO armed.
	tcp_conn_t* c = init(); disposition = IPV4_TX_PARKED;
	c->snd_count = 1000; tcp_output(c, 0);
	assert(npackets == 1 && c->snd_max == 2000 && c->send_timer == TCP_TIMER_RETRANSMIT && c->arp_hold);
	disposition = IPV4_TX_SENT;
	c->snd_count += 1000; tcp_output(c, 0); assert(npackets == 1 && c->snd_nxt == 2000);
	kTicksSinceStart += 15; tcp_output(c, 0); assert(npackets == 1 && c->arp_hold);
	ack(c, 2000, 65535);
	assert(npackets == 2 && packets[1].seq == 2000 && packets[1].len == 1000 && c->snd_nxt == 3000);
	assert(!c->arp_hold && c->send_timer == TCP_TIMER_RETRANSMIT);
	cleanup(c);

	// An ACK for an EARLIER unit does not lift it: the parked one is still out.
	c = init(); c->snd_count = 1000; tcp_output(c, 0);
	disposition = IPV4_TX_PARKED; c->snd_count += 1000; tcp_output(c, 0);
	assert(npackets == 2 && packets[1].seq == 2000);
	disposition = IPV4_TX_SENT; c->snd_count += 1000; ack(c, 2000, 65535);
	assert(npackets == 2 && c->snd_nxt == 3000 && c->snd_una == 2000 && c->arp_hold);
	ack(c, 3000, 65535); assert(npackets == 3 && packets[2].seq == 3000 && !c->arp_hold);
	cleanup(c);

	// Recovery outranks the hold: the RTO resends from snd_una at once.
	c = init(); c->snd_count = 1000; tcp_output(c, 0);
	disposition = IPV4_TX_PARKED; c->snd_count += 1000; tcp_output(c, 0);
	assert(npackets == 2 && c->arp_hold);
	disposition = IPV4_TX_SENT; deadline(c);
	assert(npackets == 3 && packets[2].seq == 1000 && c->retries == 1 && !c->arp_hold);
	cleanup(c);

	// A stale hold does not survive a SENT submission: a parked SYN, then
	// the handshake, then a burst — the burst goes, and the pass after it
	// is not held for that burst's ACK.
	c = init(); c->state = TCP_SYN_SENT; disposition = IPV4_TX_PARKED; tcp_send_syn(c);
	deadline(c); assert(c->arp_hold);
	incoming(c, 9000, c->snd_max, 65535, TCP_SYN | TCP_ACK);
	assert(c->state == TCP_ESTABLISHED && npackets == 3);   // the handshake's ACK is the third
	disposition = IPV4_TX_SENT; c->snd_count = 536; tcp_output(c, 0);
	assert(npackets == 4 && packets[3].len == 536 && !c->arp_hold);
	c->snd_count += 536; tcp_output(c, 0); assert(npackets == 5);
	cleanup(c);

	// A bare ACK is withheld under the hold — it would replace the parked
	// data segment, whose own ACK field predates their FIN — and is OWED:
	// it goes with the very segment that makes the hold moot, not when
	// the peer gives up and sends the FIN again.
	c = init(); disposition = IPV4_TX_PARKED; c->snd_count = 1000; tcp_output(c, 0);
	disposition = IPV4_TX_SENT;
	incoming(c, c->rcv_nxt, c->snd_una, 65535, TCP_ACK | TCP_FIN);   // their FIN: an ACK is owed
	assert(c->rcv_fin && npackets == 1 && c->state == TCP_CLOSE_WAIT && c->ack_owed);
	ack(c, 2000, 65535); assert(!tcp_unacked(c) && !c->ack_owed);      // the hold is moot: paid
	assert(npackets == 2 && packets[1].len == 0 && packets[1].ack == c->rcv_nxt);
	incoming(c, c->rcv_nxt - 1, c->snd_una, 65535, TCP_ACK | TCP_FIN); // their FIN again
	assert(npackets == 3 && packets[2].len == 0);                       // re-acknowledged
	cleanup(c);

	// And a segment of ours that goes first pays the debt on the way.
	c = init(); disposition = IPV4_TX_PARKED; c->snd_count = 1000; tcp_output(c, 0);
	incoming(c, c->rcv_nxt, c->snd_una, 65535, TCP_ACK | TCP_FIN); assert(c->ack_owed);
	disposition = IPV4_TX_SENT; deadline(c);                            // RTO: resend carries the ACK
	assert(!c->ack_owed && npackets == 2 && packets[1].len == 1000 && packets[1].ack == c->rcv_nxt);
	cleanup(c);

	// A bare ACK the driver drops has no timer of its own: the debt stays
	// owed, and the next segment from the peer — even one that earns no
	// ACK by itself — pays it.
	c = init(); disposition = IPV4_TX_PARKED; c->snd_count = 1000; tcp_output(c, 0);
	incoming(c, c->rcv_nxt, c->snd_una, 65535, TCP_ACK | TCP_FIN); assert(c->ack_owed);
	disposition = IPV4_TX_DROPPED; ack(c, 2000, 65535);                // the hold is moot; the ACK is dropped
	assert(npackets == 2 && packets[1].how == IPV4_TX_DROPPED && c->ack_owed);
	disposition = IPV4_TX_SENT; ack(c, 2000, 60000);                   // a window update, nothing to ack
	assert(npackets == 3 && packets[2].len == 0 && packets[2].ack == c->rcv_nxt && !c->ack_owed);
	cleanup(c);

	// The same debt without any hold: a bare ACK the driver drops is owed,
	// and their next segment pays it.
	c = init(); disposition = IPV4_TX_DROPPED;
	incoming(c, c->rcv_nxt, c->snd_una, 65535, TCP_ACK | TCP_FIN);
	assert(npackets == 1 && packets[0].how == IPV4_TX_DROPPED && c->ack_owed);
	disposition = IPV4_TX_SENT; ack(c, c->snd_una, 60000);
	assert(npackets == 2 && packets[1].ack == c->rcv_nxt && !c->ack_owed);
	cleanup(c);

	// A debt dies with the connection: a reset pays nothing, and neither
	// does a conversation the segment itself ended.
	c = init(); disposition = IPV4_TX_DROPPED;
	incoming(c, c->rcv_nxt, c->snd_una, 65535, TCP_ACK | TCP_FIN); assert(c->ack_owed);
	disposition = IPV4_TX_SENT;
	incoming(c, c->rcv_nxt, c->snd_una, 65535, TCP_RST | TCP_ACK);
	assert(c->state == TCP_CLOSED && !c->ack_owed && npackets == 1);
	cleanup(c);
	c = init(); c->state = TCP_LAST_ACK; c->snd_fin = true; c->snd_fin_sent = true;
	c->snd_fin_seq = 1000; c->snd_nxt = c->snd_max = 1001; c->rcv_fin = true;
	c->ack_owed = true; disposition = IPV4_TX_SENT;
	ack(c, 1001, 65535);                                               // their ACK of our FIN: CLOSED
	assert(c->state == TCP_CLOSED && npackets == 0);
	cleanup(c);

	// A SENT probe clears a stale hold: the neighbour answered it, so the
	// window's reopening is not held for the timer.
	c = init(); disposition = IPV4_TX_PARKED; c->snd_count = 1000; tcp_output(c, 0);
	ack(c, 1000, 0); assert(c->send_timer == TCP_TIMER_PERSIST && c->arp_hold);
	disposition = IPV4_TX_SENT; deadline(c); assert(c->probe_pending && !c->arp_hold);
	ack(c, 1000, 65535);
	assert(npackets == 3 && packets[2].seq == 1000 && packets[2].len == 1000);
	cleanup(c);

	// A parked fast retransmission holds too: the window inflating on
	// further duplicates must not replace the resent head; the partial ACK
	// that proves it landed resumes.
	c = init(); c->snd_count = 5000; tcp_output(c, 0); assert(npackets == 5);
	disposition = IPV4_TX_PARKED;
	for (unsigned i = 0; i < 3; i++) ack(c, 1000, 65535);
	assert(npackets == 6 && packets[5].seq == 1000 && c->fast_recovery && c->arp_hold);
	disposition = IPV4_TX_SENT; c->snd_count += 1000;
	ack(c, 1000, 65535); assert(npackets == 6);
	ack(c, 2000, 65535);
	assert(packets[6].seq == 2000 && !c->arp_hold);            // NewReno resend of the next hole, SENT
	assert(npackets == 8 && packets[7].seq == 6000);          // and the pass behind it moves again
	cleanup(c);
}

static void test_writer_wake(void)
{
	// A writer parked on a full ring is woken by the ACK that makes room,
	// on tcp_input's own exit — not when the whole flight has drained, and
	// not at the next sweep. The reader's condition is the same door.
	thread_t writer = {THREAD_STATE_ISLEEP}, reader = {THREAD_STATE_ISLEEP};
	tcp_conn_t* c = init(); c->snd_count = TCP_SND_BUF; tcp_output(c, 0);
	assert(tcp_unacked(c) && c->snd_max - c->snd_una == 10000);
	c->writer = &writer; c->reader = &reader;
	ack(c, 1000, 65535); assert(c->writer == &writer);        // no room made
	ack(c, 2000, 65535); assert(c->writer == NULL);           // room, flight still out
	assert(c->reader == &reader);                              // nothing to read yet
	c->writer = &writer; writer.threadState = 0;
	ack(c, 3000, 65535); assert(c->writer == &writer);        // not parked yet: stays registered
	incoming(c, c->rcv_nxt, c->snd_una, 65535, TCP_ACK | TCP_FIN);
	assert(c->reader == NULL);                                 // EOF wakes the reader
	cleanup(c);
}

static void fill_ring(tcp_conn_t *c)
{
	c->snd_count = TCP_SND_BUF;
	c->snd_nxt = c->snd_max = c->snd_una + TCP_SND_BUF;
}
static void wake_room(uint64_t wake, thread_t *self)
{
	(void)wake;
	assert(kTcpConnList->writer == self && !kTcpConnList->lock);
	kTicksSinceStart++;
	ack(kTcpConnList, kTcpConnList->snd_una + 7, 65535);
}
static void wake_interrupt(uint64_t wake, thread_t *self)
{
	assert(kTcpConnList->writer == self && !kTcpConnList->lock);
	kTicksSinceStart = wake; interrupted = true;
}
static void wake_reset(uint64_t wake, thread_t *self)
{
	assert(kTcpConnList->writer == self && !kTcpConnList->lock);
	kTicksSinceStart = wake; kTcpConnList->reset = true;
}
static void test_write_deadline(void)
{
	unsigned char bytes[40]; for (unsigned i = 0; i < sizeof bytes; i++) bytes[i] = (uint8_t)(i + 1);
	tcp_conn_t *c = init(); fill_ring(c);
	assert(tcp_conn_write(c, bytes, sizeof bytes, 100) == TCP_ERR_TIMEOUT);
	assert(!sleeps && !c->writer && !c->reset && !c->detached && c->snd_count == TCP_SND_BUF);
	assert(tcp_conn_write(c, bytes, sizeof bytes, 105) == TCP_ERR_TIMEOUT);
	assert(sleeps == 1 && last_wake == 105 && !c->writer);
	sleeps = 0;
	assert(tcp_conn_write(c, bytes, sizeof bytes, 350) == TCP_ERR_TIMEOUT);
	assert(sleeps == 3 && kTicksSinceStart == 350 && !c->writer);
	cleanup(c);

	c = init(); c->snd_wnd = 0; c->snd_head = TCP_SND_BUF - 3;
	assert(tcp_conn_write(c, bytes, sizeof bytes, 99) == sizeof bytes);
	assert(!memcmp(c->snd_buf + TCP_SND_BUF - 3, bytes, 3));
	assert(!memcmp(c->snd_buf, bytes + 3, sizeof bytes - 3) && !sleeps);
	cleanup(c);

	c = init(); fill_ring(c); sleep_hook = wake_room;
	assert(tcp_conn_write(c, bytes, sizeof bytes, 103) == 21);
	assert(sleeps == 3 && !c->writer && !memcmp(c->snd_buf, bytes, 21));
	cleanup(c);
	c = init(); fill_ring(c); sleep_hook = wake_room;
	assert(tcp_conn_write(c, bytes, sizeof bytes, 0) == sizeof bytes && sleeps == 6);
	assert(!c->writer); cleanup(c);

	c = init(); fill_ring(c); sleep_hook = wake_interrupt;
	assert(tcp_conn_write(c, bytes, sizeof bytes, 150) == TCP_ERR_INTERRUPTED);
	assert(!c->writer && !c->reset); cleanup(c);
	c = init(); fill_ring(c); sleep_hook = wake_reset;
	assert(tcp_conn_write(c, bytes, sizeof bytes, 150) == TCP_ERR_RESET);
	assert(!c->writer); cleanup(c);

	c = init(); fill_ring(c); sleep_hook = wake_room;
	assert(tcp_conn_write(c, bytes, 14, 0) == 14 && sleeps == 2 && !c->writer);
	assert(!memcmp(c->snd_buf, bytes, 14)); cleanup(c);
	c = init(); c->snd_count = TCP_SND_BUF - 7; c->snd_wnd = 0;
	sleep_hook = wake_interrupt;
	assert(tcp_conn_write(c, bytes, 14, 0) == 7 && sleeps == 1 && !c->writer);
	cleanup(c);
	puts("TCP write waits: poll, finite expiry, partial/wrapped progress, wake, signal/reset and blocking writes PASS");
}

// A connection whose last in-order data arrived this tick, so the next
// segment ends no silence (init() leaves one that has never had any).
static tcp_conn_t* init_recent(void)
{
	tcp_conn_t* c = init();
	c->rcv_data_tick = kTicksSinceStart;
	return c;
}

// One data segment from the peer, its bytes a function of their sequence
// number so a reader can check what the ring holds.
static void data_in_acking(tcp_conn_t* c, uint32_t seq, uint32_t acking, uint16_t len, uint8_t extra_flags)
{
	uint8_t b[20 + 1460] = {0}, pseudo[12] = {0};
	assert(len <= 1460);
	net_write16(b, c->peer_port); net_write16(b + 2, c->local_port);
	net_write32(b + 4, seq); net_write32(b + 8, acking);
	b[12] = 0x50; b[13] = TCP_ACK | extra_flags; net_write16(b + 14, 65535);
	for (unsigned i = 0; i < len; i++) b[20 + i] = (uint8_t)((seq + i) * 31u + 7u);
	net_write32(pseudo, c->peer_ip); net_write32(pseudo + 4, kNetIPv4Address);
	pseudo[9] = 6; net_write16(pseudo + 10, 20 + len);
	net_write16(b + 16, net_checksum_fold(net_checksum_add(net_checksum_add(0, pseudo, 12), b, 20 + len)));
	tcp_input(&dev, c->peer_ip, kNetIPv4Address, b, 20 + len);
}

static void data_in(tcp_conn_t* c, uint32_t seq, uint16_t len, uint8_t extra_flags)
{
	data_in_acking(c, seq, c->snd_una, len, extra_flags);
}

// The ring holds the peer's stream, in order, from 5000 to rcv_nxt.
static void stream_intact(tcp_conn_t* c)
{
	assert(c->rcv_count == c->rcv_nxt - 5000 - (c->rcv_fin ? 1 : 0));
	for (uint32_t i = 0; i < c->rcv_count; i++)
		assert(c->rcv_buf[(c->rcv_head + i) % TCP_RCV_BUF] == (uint8_t)((5000 + i) * 31u + 7u));
}

static bool bare_ack(const struct packet* p, uint32_t number)
{
	return p->flags == TCP_ACK && p->len == 0 && p->ack == number;
}

// Poll every tick up to and including `until`; return how many segments went.
static unsigned poll_until(uint64_t until)
{
	unsigned before = npackets;
	while (kTicksSinceStart < until) { kTicksSinceStart++; tcp_poll(); }
	return npackets - before;
}

// A bulk download: one ACK for every two segments, each naming both, and
// the odd one at the end sent by the deadline measured from ITS arrival.
static void test_ack_delay_bulk(void)
{
	tcp_conn_t* c = init_recent();
	for (unsigned i = 0; i < 11; i++)
	{
		data_in(c, 5000 + i * 1460, 1460, 0);
		assert(npackets == (i + 1) / 2);
		assert(c->ack_delayed == (i % 2 == 0));
		if (i % 2) assert(bare_ack(&packets[npackets - 1], 5000 + (i + 1) * 1460));
		kTicksSinceStart++; tcp_poll();   // a segment a tick: far inside the delay
	}
	assert(npackets == 5 && c->ack_delayed);
	uint64_t armed = kTicksSinceStart - 1;
	assert(c->ack_delay_deadline == armed + TCP_ACK_DELAY_TICKS);
	assert(poll_until(c->ack_delay_deadline - 1) == 0);
	assert(poll_until(c->ack_delay_deadline) == 1 && bare_ack(&packets[5], 5000 + 11 * 1460));
	assert(!c->ack_delayed && poll_until(kTicksSinceStart + 100) == 0);
	assert(kTcpStats.ack_delays == 6 && kTcpStats.ack_delay_timeouts == 1);
	stream_intact(c); cleanup(c);

	// The deadline is the FIRST segment's: a second one ends the wait and
	// never moves it later, however the two are spaced.
	for (unsigned gap = 0; gap < TCP_ACK_DELAY_TICKS; gap++)
	{
		c = init_recent(); data_in(c, 5000, 1460, 0);
		assert(poll_until(kTicksSinceStart + gap) == 0);
		data_in(c, 6460, 1460, 0);
		assert(npackets == 1 && bare_ack(&packets[0], 7920) && !c->ack_delayed);
		assert(poll_until(kTicksSinceStart + 100) == 0);
		cleanup(c);
	}
}

// A request and its reply. A pushed segment is acknowledged in the call
// that took it, whatever its size, so a sender holding its next small write
// for the ACK (Nagle) waits one round trip and no deadline; and a reply of
// ours inside the delay carries the number, with no bare ACK after it.
static void test_ack_delay_exchange(void)
{
	static const uint16_t sizes[] = {1, 100, 1459, 1460};
	for (unsigned s = 0; s < 4; s++)
	{
		// write(header); write(body): two pushed segments, the second sent
		// only when the first is acknowledged.
		tcp_conn_t* c = init_recent(); uint64_t t = kTicksSinceStart;
		data_in(c, 5000, sizes[s], TCP_PSH);
		assert(npackets == 1 && packets[0].tick == t && bare_ack(&packets[0], 5000 + sizes[s]));
		data_in(c, 5000 + sizes[s], sizes[s], TCP_PSH);
		assert(npackets == 2 && packets[1].tick == t && bare_ack(&packets[1], 5000 + 2 * sizes[s]));
		assert(!c->ack_delayed && kTcpStats.ack_delays == 0);
		assert(poll_until(t + 100) == 0);
		stream_intact(c); cleanup(c);
	}
	// A push on the second of two segments changes nothing: it is the ACK
	// for both either way.
	tcp_conn_t* c = init_recent();
	data_in(c, 5000, 1460, 0); data_in(c, 6460, 200, TCP_PSH);
	assert(npackets == 1 && bare_ack(&packets[0], 6660) && !c->ack_delayed); cleanup(c);

	// An unpushed request answered inside the delay: the reply is the ACK.
	c = init_recent(); data_in(c, 5000, 300, 0);
	assert(npackets == 0 && c->ack_delayed);
	kTicksSinceStart++;
	c->snd_count = 500; tcp_output(c, 0);
	assert(npackets == 1 && packets[0].len == 500 && packets[0].ack == 5300 && !c->ack_delayed);
	assert(packets[0].flags == (TCP_ACK | TCP_PSH));   // our last byte queued: pushed
	ack(c, c->snd_max, 65535);
	assert(poll_until(kTicksSinceStart + 100) == 0 && kTcpStats.ack_delay_timeouts == 0);
	cleanup(c);

	// The reply the driver dropped carried nothing: the deadline still
	// sends the bare ACK.
	c = init_recent(); data_in(c, 5000, 300, 0);
	disposition = IPV4_TX_DROPPED; c->snd_count = 500; tcp_output(c, 0);
	assert(npackets == 1 && c->ack_delayed);
	disposition = IPV4_TX_SENT;
	assert(poll_until(c->ack_delay_deadline) == 1 && bare_ack(&packets[1], 5300));
	cleanup(c);

	// A bare ACK the driver dropped at the deadline is owed, and the next
	// segment pays it at once though it would have started a delay itself.
	c = init_recent(); data_in(c, 5000, 300, 0);
	disposition = IPV4_TX_DROPPED;
	assert(poll_until(c->ack_delay_deadline) == 1 && c->ack_owed && !c->ack_delayed);
	disposition = IPV4_TX_SENT;
	assert(poll_until(kTicksSinceStart + 2) == 0);
	data_in(c, 5300, 300, 0);
	assert(npackets == 2 && bare_ack(&packets[1], 5600) && !c->ack_owed && !c->ack_delayed);
	cleanup(c);

	// What we send: PSH on the segment that carries the last byte queued,
	// and on no other.
	c = init_recent(); c->snd_count = 2500; tcp_output(c, 0);
	assert(npackets == 3 && packets[0].flags == TCP_ACK && packets[1].flags == TCP_ACK);
	assert(packets[2].len == 500 && packets[2].flags == (TCP_ACK | TCP_PSH));
	deadline(c);   // the head's resend is not the last byte
	assert(npackets == 4 && packets[3].seq == 1000 && packets[3].flags == TCP_ACK);
	cleanup(c);
	c = init_recent(); c->snd_count = 5000; c->snd_wnd = 2000; tcp_output(c, 0);
	assert(npackets == 2 && packets[1].flags == TCP_ACK);   // more queued behind the window
	cleanup(c);
	// A reply the waiting room parked carries the number as a sent one does.
	c = init_recent(); data_in(c, 5000, 300, 0);
	disposition = IPV4_TX_PARKED; c->snd_count = 500; tcp_output(c, 0);
	assert(npackets == 1 && packets[0].ack == 5300 && c->arp_hold && !c->ack_delayed);
	cleanup(c);
	// A window probe carries the last byte queued only when it is the one byte.
	for (unsigned queued = 1; queued <= 1000; queued += 999)
	{
		c = init(); c->snd_wnd = 0; c->snd_count = queued; tcp_output(c, 0);
		assert(npackets == 0 && c->send_timer == TCP_TIMER_PERSIST);
		deadline(c);
		assert(npackets == 1 && packets[0].len == 1);
		assert(packets[0].flags == (queued == 1 ? (TCP_ACK | TCP_PSH) : TCP_ACK));
		cleanup(c);
	}
	// A fast retransmit's head follows the same rule.
	for (unsigned queued = 500; queued <= 2500; queued += 2000)
	{
		c = init_recent(); c->snd_count = queued; tcp_output(c, 0);
		unsigned sent = npackets;
		for (unsigned i = 0; i < 3; i++) ack(c, 1000, 65535);
		assert(npackets == sent + 1 && packets[sent].seq == 1000 && kTcpStats.fast_retransmits == 1);
		assert(packets[sent].flags == (queued == 500 ? (TCP_ACK | TCP_PSH) : TCP_ACK));
		cleanup(c);
	}
}

// Loss and reordering: nothing waits while there is a hole.
static void test_ack_delay_loss(void)
{
	// Segment 2 of 6 is lost. The first starts a delay; every segment
	// behind the hole draws a duplicate at once (three of them are the
	// sender's fast retransmit), the first of which also settles the delay.
	tcp_conn_t* c = init_recent(); uint64_t t = kTicksSinceStart;
	data_in(c, 5000, 1000, 0);
	assert(npackets == 0 && c->ack_delayed);
	for (unsigned i = 2; i < 5; i++)
	{
		data_in(c, 5000 + i * 1000, 1000, 0);
		assert(npackets == i - 1 && bare_ack(&packets[i - 2], 6000) && packets[i - 2].tick == t);
		assert(!c->ack_delayed);
	}
	assert(kTcpStats.out_of_order_held == 3);
	// The resend fills the hole: acknowledged at once, for everything held.
	data_in(c, 6000, 1000, 0);
	assert(npackets == 4 && bare_ack(&packets[3], 10000) && !c->ack_delayed);
	// With the hole gone the next segment is ordinary data again.
	data_in(c, 10000, 1000, 0);
	assert(npackets == 4 && c->ack_delayed);
	data_in(c, 11000, 1000, 0);
	assert(npackets == 5 && bare_ack(&packets[4], 12000));
	stream_intact(c); cleanup(c);

	// Two holes: the fill of the first leaves the second, and in-order
	// data short of it is still acknowledged at once.
	c = init_recent();
	data_in(c, 6000, 1000, 0); data_in(c, 9000, 1000, 0);
	assert(npackets == 2 && c->held_count == 2);
	data_in(c, 5000, 1000, 0);
	assert(npackets == 3 && bare_ack(&packets[2], 7000) && c->held_count == 1);
	data_in(c, 7000, 1000, 0);
	assert(npackets == 4 && bare_ack(&packets[3], 8000) && !c->ack_delayed);
	data_in(c, 8000, 1000, 0);
	assert(npackets == 5 && bare_ack(&packets[4], 10000) && c->held_count == 0);
	stream_intact(c); cleanup(c);

	// A FIN held past a hole is a hole too.
	c = init_recent();
	incoming(c, 6000, 1000, 65535, TCP_FIN | TCP_ACK);
	assert(npackets == 1 && c->held_fin);
	data_in(c, 5000, 500, 0);
	assert(npackets == 2 && bare_ack(&packets[1], 5500) && !c->ack_delayed);
	cleanup(c);

	// A retransmission: wholly behind us, or reaching back over bytes we
	// took. The sender has not heard from us; it hears now.
	c = init_recent(); data_in(c, 5000, 1000, TCP_PSH);
	assert(npackets == 1);
	data_in(c, 5000, 1000, 0);
	assert(npackets == 2 && bare_ack(&packets[1], 6000) && kTcpStats.duplicates_dropped == 1);
	data_in(c, 5500, 1000, 0);
	assert(npackets == 3 && bare_ack(&packets[2], 6500) && !c->ack_delayed);
	stream_intact(c); cleanup(c);
}

// A silence, the window, the FIN and a death each end or outrank the delay.
static void test_ack_delay_edges(void)
{
	// The segment that ends a silence is acknowledged at once: a resend
	// after a timeout whose whole flight was lost arrives in order, with no
	// hole and unpushed, from a sender that can send nothing more until it
	// hears. One tick short of a silence it is ordinary data.
	for (unsigned quiet = TCP_ACK_SILENCE_TICKS - 1; quiet <= TCP_ACK_SILENCE_TICKS; quiet++)
	{
		tcp_conn_t* s = init_recent(); data_in(s, 5000, 1000, TCP_PSH);
		kTicksSinceStart += quiet; tcp_poll();
		data_in(s, 6000, 1000, 0);
		assert(npackets == (quiet == TCP_ACK_SILENCE_TICKS ? 2 : 1));
		assert(s->ack_delayed == (quiet != TCP_ACK_SILENCE_TICKS));
		// The segment after it is the first of a pair again, or the second.
		data_in(s, 7000, 1000, 0);
		assert(npackets == 2 && s->ack_delayed == (quiet == TCP_ACK_SILENCE_TICKS));
		cleanup(s);
	}
	// A connection's first data ends the silence it was born in.
	tcp_conn_t* c = init(); data_in(c, 5000, 1000, 0);
	assert(npackets == 1 && bare_ack(&packets[0], 6000) && !c->ack_delayed);
	cleanup(c);

	// Under two segments of room the sender may be holding one back for the
	// edge to move: no delay. At two it is ordinary data.
	for (unsigned left = 2 * TCP_MSS - 1; left <= 2 * TCP_MSS + 31; left += 32)
	{
		c = init_recent(); c->rcv_wscale = TCP_RCV_WSCALE;
		c->rcv_count = TCP_RCV_BUF - 1000 - left;
		data_in(c, 5000, 1000, 0);
		assert(tcp_rcv_room(c) == left && c->ack_delayed == (left >= 2 * TCP_MSS));
		assert(npackets == (left >= 2 * TCP_MSS ? 0 : 1) && !c->zero_window);
		cleanup(c);
	}

	// The segment that leaves less than a segment of room says so at once,
	// and marks the reopening as owed.
	c = init_recent(); c->rcv_wscale = TCP_RCV_WSCALE;
	c->rcv_count = TCP_RCV_BUF - 2000;
	data_in(c, 5000, 1000, 0);
	assert(npackets == 1 && packets[0].ack == 6000 && c->zero_window && !c->ack_delayed);
	// A probe into the shut window, and a segment the ring takes part of.
	data_in(c, 6000, 1, 0);
	assert(npackets == 2 && c->rcv_nxt == 6001);
	c->rcv_count = TCP_RCV_BUF - 10;
	data_in(c, 6001, 1000, 0);
	assert(npackets == 3 && packets[2].ack == 6011 && !c->ack_delayed);
	cleanup(c);

	// A FIN on unpushed data: taken, and acknowledged with it.
	c = init_recent(); data_in(c, 5000, 1000, TCP_FIN);
	assert(npackets == 1 && bare_ack(&packets[0], 6001) && c->state == TCP_CLOSE_WAIT && !c->ack_delayed);
	cleanup(c);
	// A FIN alone after a delayed segment settles the delay.
	c = init_recent(); data_in(c, 5000, 1000, 0);
	incoming(c, 6000, 1000, 65535, TCP_FIN | TCP_ACK);
	assert(npackets == 1 && bare_ack(&packets[0], 6001) && !c->ack_delayed);
	assert(poll_until(kTicksSinceStart + 100) == 0);
	cleanup(c);

	// In-order data after our own FIN is paired and delayed like any other,
	// and the deadline is kept in FIN_WAIT_2.
	c = init_recent(); tcp_conn_close(c);
	assert(c->state == TCP_FIN_WAIT_1 && npackets == 1);
	data_in(c, 5000, 1000, 0);
	assert(npackets == 1 && c->ack_delayed);
	data_in(c, 6000, 1000, 0);
	assert(npackets == 2 && bare_ack(&packets[1], 7000) && !c->ack_delayed);
	data_in_acking(c, 7000, c->snd_max, 1000, 0);
	assert(c->state == TCP_FIN_WAIT_2 && npackets == 2 && c->ack_delayed);
	assert(poll_until(c->ack_delay_deadline) == 1 && bare_ack(&packets[2], 8000));
	cleanup(c);

	// So is data riding the ACK that completes a passive open.
	cleanup(init());
	int64_t why = 0;
	tcp_listener_t* l = tcp_listener_announce(kNetIPv4Address, 24, &why);
	assert(l);
	tcp_conn_t peer = {.peer_ip = 0x0a000202, .peer_port = 30000, .local_port = 24};
	incoming(&peer, 5000, 0, 65535, TCP_SYN);
	c = kTcpConnList;
	assert(c && c->state == TCP_SYN_RECEIVED && npackets == 1);
	c->rcv_data_tick = kTicksSinceStart;
	data_in_acking(c, c->rcv_nxt, c->snd_max, 500, 0);
	assert(c->state == TCP_ESTABLISHED && npackets == 1 && c->ack_delayed);
	data_in_acking(c, c->rcv_nxt, c->snd_max, 500, 0);
	assert(npackets == 2 && bare_ack(&packets[1], 6001) && !c->ack_delayed);
	tcp_listener_close(l);
	tcp_poll();
	kTicksSinceStart += TCP_MORGUE_TICKS;
	tcp_poll();
	assert(!kTcpConnList && !kTcpListenerList && !s_closed_listeners);

	// A reset inside the delay: nothing is sent to a peer we are done with.
	c = init_recent(); data_in(c, 5000, 1000, 0);
	incoming(c, 6000, 1000, 65535, TCP_RST | TCP_ACK);
	assert(c->state == TCP_CLOSED && !c->ack_delayed && npackets == 0);
	kTicksSinceStart += 2 * TCP_ACK_DELAY_TICKS; tcp_poll();
	assert(npackets == 0);
	cleanup(c);

	// The ACK of our FIN ends the conversation, and data riding it starts no
	// delay a closed connection would later answer.
	c = init_recent(); incoming(c, 5000, 1000, 65535, TCP_FIN | TCP_ACK);
	tcp_conn_close(c);
	assert(c->state == TCP_LAST_ACK && npackets == 2);
	data_in_acking(c, 5001, c->snd_max, 100, 0);
	assert(c->state == TCP_CLOSED);
	unsigned closed_at = npackets;
	kTicksSinceStart += TCP_ACK_DELAY_TICKS; tcp_poll();
	assert(npackets == closed_at);
	cleanup(c);

	// Under the ARP hold the deadline's ACK is owed instead of sent, as any
	// bare ACK is, and the peer's next segment pays it.
	c = init_recent(); c->snd_count = 1000; disposition = IPV4_TX_PARKED; tcp_output(c, 0);
	assert(c->arp_hold && npackets == 1);
	data_in(c, 5000, 1000, 0);
	assert(npackets == 1 && c->ack_delayed);
	kTicksSinceStart = c->ack_delay_deadline; tcp_poll();
	assert(npackets == 1 && c->ack_owed && !c->ack_delayed);
	cleanup(c);
	puts("TCP ACK delay: bulk pairs and the deadline, pushed exchanges, holes and retransmissions, silence/window/FIN/reset/CLOSED/ARP-hold edges PASS");
}

/* A child can release its handle while the peer leaves FIN unacknowledged.
 * Admission must count the retained rings across accepts and listener
 * replacement, then recover when the real TCP retirement path strips them. */
static void test_passive_storage(void)
{
	cleanup(init());
	int64_t why = 0;
	tcp_listener_t *l = tcp_listener_announce(kNetIPv4Address, 23, &why);
	assert(l);
	/* Expected policy bound, independent of the implementation's macro. */
	const unsigned limit = 32;
	for (unsigned i = 0; i < limit; i++)
	{
		tcp_conn_t peer = {.peer_ip = 0x0a000202, .peer_port = 10000 + i, .local_port = 23};
		incoming(&peer, 5000, 0, 65535, TCP_SYN);
		tcp_conn_t *c = kTcpConnList;
		assert(c && c->peer_port == peer.peer_port && c->state == TCP_SYN_RECEIVED);
		incoming(c, c->rcv_nxt, c->snd_max, 65535, TCP_ACK);
		long accept_why = 0;
		assert(tcp_listener_accept(l, 0, &accept_why) == c);
		tcp_conn_release(c);
		assert(c->detached && c->state == TCP_FIN_WAIT_1 && !c->stripped);
		assert(c->rcv_buf && c->snd_buf && !l->pending);
	}
	uint64_t moves = kTcpStats.heap_moves;
	tcp_conn_t *head = kTcpConnList;
	tcp_conn_t excess = {.peer_ip = 0x0a000202, .peer_port = 20000, .local_port = 23};
	unsigned sent = npackets;
	incoming(&excess, 5000, 0, 65535, TCP_SYN);
	assert(kTcpStats.heap_moves == moves && kTcpConnList == head && npackets == sent);
	assert(!l->pending && l->syns_dropped == 1);
	tcp_listener_close(l);
	l = tcp_listener_announce(kNetIPv4Address, 23, &why);
	assert(l);
	moves = kTcpStats.heap_moves;
	incoming(&excess, 5000, 0, 65535, TCP_SYN);
	assert(kTcpStats.heap_moves == moves && kTcpConnList == head);
	assert(kTcpStats.passive_buffered == limit && kTcpStats.syns_dropped_storage == 2);

	/* A normal FIN exchange releases one slot at TIME_WAIT stripping. A
	 * later reset of that stripped row must not release the slot twice. */
	incoming(head, head->rcv_nxt, head->snd_max, 65535, TCP_FIN | TCP_ACK);
	tcp_poll();
	assert(head->state == TCP_TIME_WAIT && head->stripped);
	assert(kTcpStats.passive_buffered == limit - 1);
	incoming(head, head->rcv_nxt, head->snd_max, 65535, TCP_RST | TCP_ACK);
	tcp_poll();
	assert(kTcpStats.passive_buffered == limit - 1);
	incoming(&excess, 5000, 0, 65535, TCP_SYN);
	tcp_conn_t *fresh = kTcpConnList;
	assert(fresh != head && fresh->peer_port == excess.peer_port);
	assert(kTcpStats.passive_buffered == limit);
	incoming(fresh, fresh->rcv_nxt, fresh->snd_max, 65535, TCP_RST | TCP_ACK);
	tcp_poll();
	assert(kTcpStats.passive_buffered == limit - 1);

	/* The detached deadline releases the rings even without FIN ACKs. */
	kTicksSinceStart += TCP_DETACHED_IDLE_TICKS;
	tcp_poll();
	for (tcp_conn_t *c = kTcpConnList; c; c = c->next)
		assert(c->stripped && !c->rcv_buf && !c->snd_buf);
	assert(kTcpStats.passive_buffered == 0);
	incoming(&excess, 5000, 0, 65535, TCP_SYN);
	assert(kTcpConnList->peer_port == excess.peer_port && kTcpConnList->rcv_buf);
	tcp_listener_close(l);
	tcp_poll();
	kTicksSinceStart += TCP_MORGUE_TICKS;
	tcp_poll();
	assert(!kTcpConnList && !kTcpListenerList && !s_closed_listeners);
	assert(kTcpStats.passive_buffered == 0);
	puts("TCP passive storage: closing rings retain capacity across listener replacement; timeout restores admission PASS");
}

static void test_passive_storage_across_listeners(void)
{
	cleanup(init());
	int64_t why = 0;
	tcp_listener_t *listeners[3];
	for (unsigned i = 0; i < 3; i++)
	{
		listeners[i] = tcp_listener_announce(kNetIPv4Address, 23 + i, &why);
		assert(listeners[i]);
	}
	for (unsigned i = 0; i < 32; i++)
	{
		tcp_conn_t peer = {.peer_ip = 0x0a000202, .peer_port = 10000 + i,
		                   .local_port = 23 + i / 16};
		incoming(&peer, 5000, 0, 65535, TCP_SYN);
		assert(kTcpConnList->peer_port == peer.peer_port);
	}
	assert(kTcpStats.passive_buffered == 32);
	tcp_conn_t extra = {.peer_ip = 0x0a000202, .peer_port = 20000, .local_port = 25};
	uint64_t moves = kTcpStats.heap_moves;
	incoming(&extra, 5000, 0, 65535, TCP_SYN);
	assert(kTcpStats.heap_moves == moves && !listeners[2]->pending);
	tcp_listener_close(listeners[0]);
	assert(kTcpStats.passive_buffered == 32);  // close marks; the poll frees
	tcp_poll();
	assert(kTcpStats.passive_buffered == 16);
	incoming(&extra, 5000, 0, 65535, TCP_SYN);
	assert(listeners[2]->pending == 1 && kTcpStats.passive_buffered == 17);
	tcp_listener_close(listeners[1]);
	tcp_listener_close(listeners[2]);
	tcp_poll();
	assert(kTcpStats.passive_buffered == 0);
	kTicksSinceStart += TCP_MORGUE_TICKS;
	tcp_poll();
	assert(!kTcpConnList && !kTcpListenerList && !s_closed_listeners);
	puts("TCP passive storage: half-open connections share a global bound across ports PASS");
}

static void test_wired_connection_across_wifi_loss(void)
{
	cleanup(init());
	int64_t why = 0;
	tcp_listener_t *l = tcp_listener_announce(0, 22, &why);
	assert(l);
	tcp_conn_t peer = {.peer_ip = 0xc0000201, .peer_port = 50000, .local_port = 22};
	incoming_on(&wired, wired_ip, &peer, 5000, 0, 65535, TCP_SYN);
	tcp_conn_t *c = kTcpConnList;
	assert(c && c->dev == &wired && c->local_ip == wired_ip);
	assert(npackets == 1 && packets[0].dev == &wired && packets[0].src == wired_ip);
	tcp_disconnect_device(&dev);
	incoming_on(&wired, wired_ip, &peer, 5001, c->snd_nxt, 65535, TCP_ACK);
	assert(c->state == TCP_ESTABLISHED);
	tcp_listener_close(l);
	tcp_poll();
	kTicksSinceStart += TCP_MORGUE_TICKS;
	tcp_poll();
	assert(!kTcpConnList && !kTcpListenerList && !s_closed_listeners);
	puts("Wired SSH-port handshake survived Wi-Fi teardown with the correct source and interface");
}

int main(void)
{
	test_ack_delay_bulk(); test_ack_delay_exchange(); test_ack_delay_loss(); test_ack_delay_edges();
	test_submissions(); test_handshake_reset(); test_lifetime(); test_rto(); test_congestion();
	test_persist(); test_wrap_fin_window(); test_stream(); test_arp_hold(); test_writer_wake(); test_write_deadline();
	test_passive_storage();
	test_passive_storage_across_listeners();
	test_wired_connection_across_wifi_loss();
	puts("TCP host: submission, lifetime, RTO, congestion, persist, ring/sequence/FIN, ARP-hold, writer-wake tests PASS");
	return 0;
}
