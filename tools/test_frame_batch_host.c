// Releasing a task's frames a batch at a time (kernel/include/memory/
// frame_batch.h) beside a model of the CPUs' translations.
//
// The model: the caller runs on CPU 0 and releases a region page by page.
// Every other CPU may hold a translation of each frame through the task's
// entry and through the HHDM. Clearing a page's entry drops CPU 0's own
// translation (the local invlpg); a quiet free drops CPU 0's HHDM
// translation and nothing else. A broadcast marks each other CPU with the
// broadcast's number, and that CPU drops everything at some later step of
// its own, chosen at random, because nobody waits for it. Meanwhile any
// other CPU may come to hold an HHDM translation of a frame not yet freed
// (the kernel touching it there), since the alias stays mapped until the
// quiet free; a freed frame's alias is gone, so none is taken after.
//
// The rules checked (TLB_BATCH.md § 5, rows one and five, and § 6):
//   - when a frame is released, every other CPU still holding a task
//     translation of it has been sent a broadcast after the frame's entry
//     was cleared;
//   - no more than FRAME_BATCH_MOST frames are released between two
//     broadcasts;
//   - when the region is done, every other CPU still holding an HHDM
//     translation of a released frame has been sent a broadcast after the
//     release;
//   - every frame added is released exactly once, after it was added, and
//     the batch never writes past itself;
//   - a region ends closed: nothing held and no broadcast owed;
//   - the books: broadcasts are batches + 1 for a region with frames and
//     zero for one without, frames are the frames added, and the most is
//     the largest batch.
//
//   test_frame_batch [random regions]

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "memory/frame_batch.h"

static unsigned long s_checks, s_failed;

#define CHECK(cond, ...)                                                                  \
	do {                                                                                  \
		s_checks++;                                                                       \
		if (!(cond)) {                                                                    \
			s_failed++;                                                                   \
			fprintf(stderr, "FAIL %s:%d: ", __FILE__, __LINE__);                          \
			fprintf(stderr, __VA_ARGS__);                                                 \
			fputc('\n', stderr);                                                          \
			if (s_failed > 20)                                                            \
				exit(1);                                                                  \
		}                                                                                 \
	} while (0)

#define CPUS 4
#define FRAMES 1024
#define GUARD 0x5AFE5AFE5AFE5AFEULL

typedef struct
{
	bool task[FRAMES], hhdm[FRAMES];
	uint64_t pending;   // the newest broadcast sent to it and not yet taken
} cpu_t;

static cpu_t s_cpu[CPUS];
static uint64_t s_broadcasts;               // broadcasts sent so far
static uint64_t s_since_broadcast;          // frees since the last broadcast
static uint64_t s_cleared_at[FRAMES];       // broadcasts sent before the frame's entry was cleared
static uint64_t s_freed_at[FRAMES];         // broadcasts sent before its release
static int s_added[FRAMES], s_freed[FRAMES];
static unsigned s_pages;                    // the region's size
static unsigned s_seed;

static unsigned rnd(void)
{
	s_seed = s_seed * 1103515245u + 12345u;
	return (s_seed >> 16) & 0x7FFF;
}

// Each other CPU with a broadcast outstanding takes it, now or later, and
// any other CPU may touch a frame not yet freed through its HHDM alias.
static void cpus_wander(void)
{
	for (int c = 1; c < CPUS; c++)
	{
		if (s_cpu[c].pending != 0 && rnd() % 3 == 0)
		{
			memset(s_cpu[c].task, 0, sizeof(s_cpu[c].task));
			memset(s_cpu[c].hhdm, 0, sizeof(s_cpu[c].hhdm));
			s_cpu[c].pending = 0;
		}
		if (s_pages != 0 && rnd() % 4 == 0)
		{
			unsigned f = rnd() % s_pages;
			if (s_freed[f] == 0)
				s_cpu[c].hhdm[f] = true;
		}
	}
}

static void op_broadcast(void *ctx)
{
	(void)ctx;
	s_broadcasts++;
	s_since_broadcast = 0;
	for (int c = 1; c < CPUS; c++)
		s_cpu[c].pending = s_broadcasts;
	cpus_wander();
}

static void op_free_quiet(void *ctx, uint64_t phys)
{
	(void)ctx;
	uint64_t f = phys / 4096;
	CHECK(f < FRAMES, "free of a frame never added (%lu)", (unsigned long)f);
	if (f >= FRAMES)
		return;
	CHECK(s_added[f] == 1, "frame %lu released before it was added", (unsigned long)f);
	CHECK(s_freed[f] == 0, "frame %lu released twice", (unsigned long)f);
	s_freed[f]++;
	for (int c = 1; c < CPUS; c++)
		CHECK(!s_cpu[c].task[f] || s_cpu[c].pending > s_cleared_at[f],
		      "frame %lu released while CPU %d may still translate it, no broadcast sent since its clear",
		      (unsigned long)f, c);
	s_since_broadcast++;
	CHECK(s_since_broadcast <= FRAME_BATCH_MOST, "%lu frees since the last broadcast", (unsigned long)s_since_broadcast);
	s_cpu[0].hhdm[f] = false;
	s_freed_at[f] = s_broadcasts;
	cpus_wander();
}

static frame_batch_books_t s_books;
static const frame_batch_ops_t s_ops = { op_broadcast, op_free_quiet, NULL, &s_books };

typedef struct
{
	uint64_t before;
	frame_batch_t b;
	uint64_t after[4];
} guarded_t;

// One region of `pages` frames, released through a batch.
static void region(unsigned pages)
{
	memset(s_cpu, 0, sizeof(s_cpu));
	memset(s_added, 0, sizeof(s_added));
	memset(s_freed, 0, sizeof(s_freed));
	memset(&s_books, 0, sizeof(s_books));
	s_pages = pages;
	s_broadcasts = 0;
	s_since_broadcast = 0;
	for (unsigned f = 0; f < pages; f++)
		for (int c = 0; c < CPUS; c++)
		{
			s_cpu[c].task[f] = c == 0 || rnd() % 2;
			s_cpu[c].hhdm[f] = rnd() % 2;
		}

	guarded_t g;
	g.before = GUARD;
	for (int i = 0; i < 4; i++)
		g.after[i] = GUARD;
	frame_batch_begin(&g.b, &s_ops);
	for (unsigned f = 0; f < pages; f++)
	{
		// The caller clears the entry under its locks: its own translation
		// goes with the invlpg.
		// A caller that adds under a lock makes room before taking it, and
		// its add then releases nothing.
		bool room = rnd() % 2;
		if (room)
		{
			frame_batch_make_room(&g.b);
			CHECK(g.b.n < FRAME_BATCH_MOST, "make_room left a full batch (%u pages, frame %u)", pages, f);
		}
		uint64_t released = s_broadcasts;
		s_cpu[0].task[f] = false;
		s_cleared_at[f] = s_broadcasts;
		s_added[f] = 1;
		frame_batch_add(&g.b, (uint64_t)f * 4096);
		CHECK(!room || s_broadcasts == released, "an add after make_room released (%u pages, frame %u)", pages, f);
		cpus_wander();
	}
	frame_batch_end(&g.b);

	CHECK(g.before == GUARD && g.after[0] == GUARD && g.after[1] == GUARD && g.after[2] == GUARD &&
	      g.after[3] == GUARD, "the batch wrote past itself (%u pages)", pages);
	CHECK(g.b.n == 0 && !g.b.broadcast_owed, "the region ended with %u frames held, a broadcast %s", g.b.n,
	      g.b.broadcast_owed ? "still owed" : "not owed");
	for (unsigned f = 0; f < pages; f++)
	{
		CHECK(s_freed[f] == 1, "frame %u of %u released %d times", f, pages, s_freed[f]);
		for (int c = 1; c < CPUS; c++)
			CHECK(!s_cpu[c].hhdm[f] || s_cpu[c].pending > s_freed_at[f],
			      "frame %u's HHDM translation may stay on CPU %d with no broadcast after its release", f, c);
	}

	uint64_t batches = (pages + FRAME_BATCH_MOST - 1) / FRAME_BATCH_MOST;
	uint64_t want_broadcasts = pages == 0 ? 0 : batches + 1;
	uint64_t most = pages < FRAME_BATCH_MOST ? pages : FRAME_BATCH_MOST;
	CHECK(s_broadcasts == want_broadcasts, "%u pages: %lu broadcasts, want %lu", pages,
	      (unsigned long)s_broadcasts, (unsigned long)want_broadcasts);
	frame_batch_counts_t got;
	frame_batch_read(&s_books, &got);
	CHECK(got.broadcasts == want_broadcasts && got.window_broadcasts == want_broadcasts,
	      "%u pages: books say %lu broadcasts (window %lu), want %lu", pages, (unsigned long)got.broadcasts,
	      (unsigned long)got.window_broadcasts, (unsigned long)want_broadcasts);
	CHECK(got.frames == pages && got.window_frames == pages, "%u pages: books say %lu frames (window %lu)", pages,
	      (unsigned long)got.frames, (unsigned long)got.window_frames);
	CHECK(got.batches == batches && got.window_batches == batches,
	      "%u pages: books say %lu batches (window %lu), want %lu", pages, (unsigned long)got.batches,
	      (unsigned long)got.window_batches, (unsigned long)batches);
	CHECK(got.most == most && got.window_most == most, "%u pages: books say the most is %lu (window %lu), want %lu",
	      pages, (unsigned long)got.most, (unsigned long)got.window_most, (unsigned long)most);
	frame_batch_counts_t again;
	frame_batch_read(&s_books, &again);
	CHECK(again.broadcasts == got.broadcasts && again.frames == got.frames && again.batches == got.batches &&
	      again.most == got.most, "%u pages: a read moved the totals", pages);
	CHECK(again.window_broadcasts == 0 && again.window_frames == 0 && again.window_batches == 0 &&
	      again.window_most == 0, "%u pages: a read did not start the window again", pages);
}

int main(int argc, char **argv)
{
	unsigned long runs = argc > 1 ? strtoul(argv[1], NULL, 10) : 5000;
	static const unsigned edges[] = { 0, 1, 2, FRAME_BATCH_MOST - 1, FRAME_BATCH_MOST, FRAME_BATCH_MOST + 1,
	                                  2 * FRAME_BATCH_MOST, 2 * FRAME_BATCH_MOST + 1, FRAMES };
	size_t nedges = sizeof(edges) / sizeof(edges[0]);
	for (unsigned seed = 1; seed <= 8; seed++)
		for (size_t i = 0; i < nedges; i++)
		{
			s_seed = seed;
			region(edges[i]);
		}
	for (unsigned long r = 0; r < runs; r++)
	{
		s_seed = (unsigned)(r * 2654435761u + 1);
		region(rnd() % (FRAMES + 1));
	}
	printf("frame_batch: %lu regions, %lu checks, %lu failed\n", runs + 8 * nedges, s_checks, s_failed);
	return s_failed != 0;
}
