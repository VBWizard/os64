#ifndef YONDER_PAINT_CACHE_H
#define YONDER_PAINT_CACHE_H

// The paint cache's store (YONDER_PERF.md § perf-2), private to the
// painter and the kept canvas pictures (canvas_keep.c), which draw inside
// its paints: entries of bytes, found by a key its user makes, kept most
// recently used first, the least recently used let go to stay within the
// budget — never one the last two paints used. What a key means and what
// the bytes are is its user's, and every key begins with a tag naming its
// kind (a canvas's "CK"), so two kinds never meet under one key.

#include "paint.h"

// A paint begins: entries used from here until the next begin are this
// paint's, and making another never lets one of them, or one the paint
// before used, go.
void paint_cache_begin(yonder_paint_cache_t *c);
// The scratch the paint's group walk works its groups' bounds in
// (flow_visitor_t.scratch), kept with the cache because a frame's document
// has a cache of its own, so its walk inside its parent's paint does not
// find its scratch busy; NULL for a NULL cache.
flow_walk_scratch_t *paint_cache_walk(yonder_paint_cache_t *c);
// FNV-1a over `n` bytes, from `h` (a key's hash so far; paint_cache_hash
// starts one), so a key's common part is hashed once.
uint64_t paint_cache_hash_from(uint64_t h, const uint8_t *key, uint32_t n);
uint64_t paint_cache_hash(const uint8_t *key, uint32_t n);
// The bytes kept under `key`, now this paint's, or NULL when none are.
void *paint_cache_find(yonder_paint_cache_t *c, const uint8_t *key, uint32_t klen, uint64_t hash);
// What an entry of `bytes` under a key `klen` long costs the budget.
size_t paint_cache_cost(uint32_t klen, size_t bytes);
// Whether `cost` more fits, in what is free and what may be let go.
bool paint_cache_room(const yonder_paint_cache_t *c, size_t cost);
// Room for `bytes` kept under `key` (which no entry holds), this paint's,
// for the caller to fill; NULL when it does not fit (ask paint_cache_room
// first) or there is no memory even after letting go of every entry that
// neither this paint nor the one before it uses.
void *paint_cache_make(yonder_paint_cache_t *c, const uint8_t *key, uint32_t klen, uint64_t hash,
                       size_t bytes);
// An entry this paint found or made and cannot use after all: no paint's,
// and the first to be let go.
void paint_cache_release(yonder_paint_cache_t *c, void *bytes);
// Whether an entry is held under `key`, asking only: nothing is counted,
// stamped or moved.
bool paint_cache_holds(const yonder_paint_cache_t *c, const uint8_t *key, uint32_t klen, uint64_t hash);
// The entry under `key`, if there is one, let go now — found by nothing
// after, its bytes freed, counted neither as found nor as let go for room
// — for bytes that are wrong (a fill that failed) or can never be wanted
// again; true when there was one. A pointer to it held from a find or a
// make is dead after it.
bool paint_cache_forget(yonder_paint_cache_t *c, const uint8_t *key, uint32_t klen, uint64_t hash);
// A picture worked out without the cache: its blocks did not fit, or found
// no memory.
void paint_cache_refused(yonder_paint_cache_t *c, bool memory);

#endif
