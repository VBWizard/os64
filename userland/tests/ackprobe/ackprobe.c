// ackprobe — what the receiver's acknowledgement delay costs and saves, on
// a live link. Its partner is tools/ackpeer.py on the other machine.
//
//   ackprobe HOST PORT bulk BYTES        e.g. ackprobe 10.0.2.2 7300 bulk 20000000
//   ackprobe HOST PORT exchange COUNT    e.g. ackprobe 10.0.2.2 7300 exchange 200
//
// BULK is a download: the peer sends BYTES of a pattern, every byte is
// checked, and the line says how fast it came and how many segments went
// back for those that arrived. A delayed acknowledgement shows as about one
// segment out for two in; the counters beside it say how many ACKs were
// held and how many of those the deadline had to send.
//
// EXCHANGE is a request and its reply, COUNT times, and it is the case a
// delayed acknowledgement can hurt. The peer answers each request with TWO
// small writes, and it leaves Nagle's algorithm on: its second write is
// held until the first is acknowledged. A receiver that sits on that ACK
// makes every exchange last its delay. This one does not, because the
// first write arrives pushed (tcp.c § the receiver's acknowledgement). The
// line gives the exchanges' times in microseconds, and the verdict is this
// machine's own: SLOW means its acknowledgements were sent by their
// deadline once for every ten exchanges or more.
//
// SLOW TIMES WITH NO VERDICT ARE THE OTHER END'S DELAY. Under QEMU's user
// network every exchange takes about 40 ms and the probe still passes:
// the peer's connection ends inside QEMU, on the host, and it is the
// host's own delayed acknowledgement that its Nagle waits for. The time
// itself is the measurement against a real peer, which is what a run on
// hardware is for.
//
// The counters are the machine's (/sys/net/tcp), so run it on a quiet one.
// Exit 0 when the bytes were right and, for exchange, when the deadline
// sent fewer than one acknowledgement for ten exchanges; a badge code
// otherwise.
#include "os64/os64.h"
#include "os64/slurp.h"

#define ACKPROBE_USAGE       0xACC00001
#define ACKPROBE_BAD_DIAL     0xACC00002
#define ACKPROBE_BAD_WRITE    0xACC00003
#define ACKPROBE_BAD_READ     0xACC00004   // the peer hung up or went quiet
#define ACKPROBE_WRONG_BYTES  0xACC00005
#define ACKPROBE_NO_COUNTERS  0xACC00006   // /sys/net/tcp unreadable, or a row missing
#define ACKPROBE_SLOW         0xACC00007   // the deadline sent an ACK for one exchange in ten, or more

// The pattern both ends generate: byte n of a connection's stream is the
// low byte of n + n/256 + n/65536. It is cheap enough that the peer can
// make it faster than any link carries it, and a run of bytes out of place
// by anything short of 16 MB reads wrong.
static uint8_t pattern(uint64_t n)
{
	return (uint8_t)(n + (n >> 8) + (n >> 16));
}

// The peer's two writes, and so the bytes of one reply.
#define ACKPROBE_HEAD_BYTES 16
#define ACKPROBE_BODY_BYTES 200

// An exchange that took this long waited for somebody's deadline, not for
// the wire. It is under the kernel's delay (40 ms, tcp.h
// TCP_ACK_DELAY_TICKS), which lands between 30 and 40.
#define ACKPROBE_SLOW_US 30000

#define ACKPROBE_READ_WAIT_MS 30000
#define ACKPROBE_MAX_EXCHANGES 10000

typedef struct
{
	uint64_t segments_in, segments_out, ack_delays, ack_delay_timeouts;
	uint64_t out_of_order_held, duplicates_dropped;
} counters_t;

// One `name: value` row of /sys/net/tcp.
static bool row(const char *text, const char *name, uint64_t *out)
{
	size_t n = os64_strlen(name);
	for (const char *p = text; *p; p++)
	{
		if ((p == text || p[-1] == '\n') && os64_memcmp(p, name, n) == 0 && p[n] == ':')
		{
			*out = os64_atou(p + n + 1 + (p[n + 1] == ' '));
			return true;
		}
	}
	return false;
}

static bool counters(counters_t *c)
{
	uint8_t *text;
	size_t len;
	if (os64_slurp("/sys/net/tcp", 256 * 1024, &text, &len) != OS64_SLURP_OK)
		return false;
	const char *t = (const char *)text;
	bool ok = row(t, "segments_in", &c->segments_in) && row(t, "segments_out", &c->segments_out) &&
	          row(t, "ack_delays", &c->ack_delays) && row(t, "ack_delay_timeouts", &c->ack_delay_timeouts) &&
	          row(t, "out_of_order_held", &c->out_of_order_held) &&
	          row(t, "duplicates_dropped", &c->duplicates_dropped);
	os64_free(text);
	return ok;
}

static bool write_all(int32_t conn, const void *bytes, size_t len)
{
	size_t off = 0;
	while (off < len)
	{
		int64_t w = os64_write(conn, (const uint8_t *)bytes + off, len - off);
		if (w <= 0)
			return false;
		off += (size_t)w;
	}
	return true;
}

static void report_counters(const counters_t *a, const counters_t *b)
{
	uint64_t in = b->segments_in - a->segments_in, out = b->segments_out - a->segments_out;
	os64_printf("ackprobe: segments in %lu, out %lu (%lu out per 100 in)\n",
	            (unsigned long)in, (unsigned long)out, (unsigned long)(in ? out * 100 / in : 0));
	os64_printf("ackprobe: ACKs held %lu, sent by the deadline %lu; held past a hole %lu, duplicates %lu\n",
	            (unsigned long)(b->ack_delays - a->ack_delays),
	            (unsigned long)(b->ack_delay_timeouts - a->ack_delay_timeouts),
	            (unsigned long)(b->out_of_order_held - a->out_of_order_held),
	            (unsigned long)(b->duplicates_dropped - a->duplicates_dropped));
}

static int bulk(int32_t conn, int64_t total)
{
	char ask[32];
	int alen = os64_snprintf(ask, sizeof(ask), "bulk %ld\n", (long)total);
	counters_t before, after;
	if (!counters(&before))
		return ACKPROBE_NO_COUNTERS;
	int64_t t0 = os64_micros();
	if (!write_all(conn, ask, (size_t)alen))
		return ACKPROBE_BAD_WRITE;

	static uint8_t chunk[65536];
	int64_t got = 0, wrong_at = -1;
	while (got < total)
	{
		int64_t want = total - got < (int64_t)sizeof(chunk) ? total - got : (int64_t)sizeof(chunk);
		int64_t n = os64_read_for(conn, chunk, (size_t)want, ACKPROBE_READ_WAIT_MS);
		if (n <= 0)
		{
			os64_hprintf(OS64_STDERR, "ackprobe: the stream stopped at %ld of %ld bytes (%ld)\n",
			             (long)got, (long)total, (long)n);
			return ACKPROBE_BAD_READ;
		}
		for (int64_t i = 0; i < n; i++)
			if (chunk[i] != pattern((uint64_t)(got + i)) && wrong_at < 0)
				wrong_at = got + i;
		got += n;
	}
	int64_t us = os64_micros() - t0;
	if (!counters(&after))
		return ACKPROBE_NO_COUNTERS;
	if (wrong_at >= 0)
	{
		os64_hprintf(OS64_STDERR, "ackprobe: %ld bytes, WRONG from offset %ld\n", (long)got, (long)wrong_at);
		return ACKPROBE_WRONG_BYTES;
	}
	if (us < 1)
		us = 1;
	// Kilobits a second in integers: bits * 1000 / microseconds.
	uint64_t kbps = (uint64_t)got * 8000u / (uint64_t)us;
	os64_printf("ackprobe: bulk %ld bytes in %ld ms, %lu.%03lu Mbit/s, verified\n",
	            (long)got, (long)(us / 1000), (unsigned long)(kbps / 1000), (unsigned long)(kbps % 1000));
	report_counters(&before, &after);
	return 0;
}

static int exchange(int32_t conn, int64_t count)
{
	static int64_t took[ACKPROBE_MAX_EXCHANGES];
	char ask[32];
	int alen = os64_snprintf(ask, sizeof(ask), "exchange %ld\n", (long)count);
	counters_t before, after;
	if (!counters(&before))
		return ACKPROBE_NO_COUNTERS;
	if (!write_all(conn, ask, (size_t)alen))
		return ACKPROBE_BAD_WRITE;

	uint64_t at = 0;   // how far into the peer's stream the replies are
	int64_t slow = 0;
	for (int64_t i = 0; i < count; i++)
	{
		uint8_t reply[ACKPROBE_HEAD_BYTES + ACKPROBE_BODY_BYTES];
		size_t have = 0;
		int64_t t0 = os64_micros();
		if (!write_all(conn, "q", 1))
			return ACKPROBE_BAD_WRITE;
		while (have < sizeof(reply))
		{
			int64_t n = os64_read_for(conn, reply + have, sizeof(reply) - have, ACKPROBE_READ_WAIT_MS);
			if (n <= 0)
			{
				os64_hprintf(OS64_STDERR, "ackprobe: exchange %ld stopped at %lu of %lu bytes (%ld)\n",
				             (long)i, (unsigned long)have, (unsigned long)sizeof(reply), (long)n);
				return ACKPROBE_BAD_READ;
			}
			have += (size_t)n;
		}
		took[i] = os64_micros() - t0;
		if (took[i] >= ACKPROBE_SLOW_US)
			slow++;
		for (size_t j = 0; j < sizeof(reply); j++, at++)
		{
			if (reply[j] != pattern(at))
			{
				os64_hprintf(OS64_STDERR, "ackprobe: exchange %ld, WRONG at byte %lu\n", (long)i, (unsigned long)j);
				return ACKPROBE_WRONG_BYTES;
			}
		}
	}
	if (!counters(&after))
		return ACKPROBE_NO_COUNTERS;

	// Sorted, for the median and the tail: an insertion sort is plenty.
	for (int64_t i = 1; i < count; i++)
	{
		int64_t v = took[i], j = i;
		for (; j > 0 && took[j - 1] > v; j--)
			took[j] = took[j - 1];
		took[j] = v;
	}
	os64_printf("ackprobe: %ld exchanges of %d+%d bytes: fastest %ld us, median %ld us, 95th %ld us, slowest %ld us\n",
	            (long)count, ACKPROBE_HEAD_BYTES, ACKPROBE_BODY_BYTES, (long)took[0],
	            (long)took[count / 2], (long)took[count * 95 / 100], (long)took[count - 1]);
	os64_printf("ackprobe: %ld of %ld took %d ms or more\n", (long)slow, (long)count, ACKPROBE_SLOW_US / 1000);
	report_counters(&before, &after);
	uint64_t by_deadline = after.ack_delay_timeouts - before.ack_delay_timeouts;
	if (by_deadline * 10 >= (uint64_t)count)
	{
		os64_hprintf(OS64_STDERR, "ackprobe: SLOW - this machine held %lu acknowledgements to their deadline\n",
		             (unsigned long)by_deadline);
		return ACKPROBE_SLOW;
	}
	if (slow * 10 >= count)
		os64_printf("ackprobe: the wait was not this machine's: it held no acknowledgement to its deadline\n");
	return 0;
}

int main(int argc, char **argv)
{
	bool is_bulk = argc == 5 && os64_strlen(argv[3]) == 4 && os64_memcmp(argv[3], "bulk", 4) == 0;
	bool is_exchange = argc == 5 && os64_strlen(argv[3]) == 8 && os64_memcmp(argv[3], "exchange", 8) == 0;
	int64_t port = argc == 5 ? os64_atoi(argv[2]) : 0;
	int64_t amount = argc == 5 ? os64_atoi(argv[4]) : 0;
	if ((!is_bulk && !is_exchange) || port <= 0 || port > 65535 || amount <= 0 ||
	    (is_exchange && amount > ACKPROBE_MAX_EXCHANGES))
	{
		os64_hprintf(OS64_STDERR, "usage: ackprobe HOST PORT bulk BYTES\n"
		                          "       ackprobe HOST PORT exchange COUNT   (COUNT up to %d)\n",
		             ACKPROBE_MAX_EXCHANGES);
		return ACKPROBE_USAGE;
	}

	char dialstring[128];
	os64_snprintf(dialstring, sizeof(dialstring), "tcp!%s!%ld", argv[1], (long)port);
	int64_t conn = os64_dial(dialstring);
	if (conn < 0)
	{
		os64_hprintf(OS64_STDERR, "ackprobe: cannot reach %s:%ld - %s\n",
		             argv[1], (long)port, os64_dial_reason(conn));
		return ACKPROBE_BAD_DIAL;
	}
	int code = is_bulk ? bulk((int32_t)conn, amount) : exchange((int32_t)conn, amount);
	os64_close((int32_t)conn);
	return code;
}
