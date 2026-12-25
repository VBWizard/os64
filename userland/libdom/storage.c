#include "internal.h"
#include "os64/fmt.h"

/* WEB STORAGE (HTML § 12.2): localStorage and sessionStorage, the Storage
 * interface over a map of strings, kept per origin by the host's provider.
 * dom.h has the contract; this file is the map, the store's bytes, the
 * provider's protocol and the Storage object's exotic shape (WebIDL's
 * legacy platform object with named properties).
 *
 * ONE AREA FOR THE PAGE. An AREA is one origin's map of one kind: the
 * cluster holds one per origin value and kind (a binding in no cluster, its
 * own), so every same-origin document of the page reads and writes the
 * same map, and sees another's write at once, in the same task, as other
 * browsers have it (IFRAME.md § As built (F.14)). Each window has its
 * own Storage object, its VIEW of the area, made in its realm. The origin
 * is the document's value (d_document_origin): a sandboxed frame given
 * allow-same-origin has the page's and shares its area; any other origin
 * is another area, so a cross-origin frame never sees the page's keys.
 *
 * WHAT THE PAGE SEES IS ITS MAP, AND THE STORE IS THE TRUTH. An area loads
 * the store at its first touch in a task when the store has moved since it
 * last loaded it, and keeps a CHANGE LIST beside its map: every key the
 * page set or removed since its last commit, the last word on each. A load
 * replays the change list over what it read, so a page never loses sight
 * of its own writes, and a commit hands over the change list alone, which
 * the host merges onto the store as the store then stands: two windows on
 * one origin lose nothing of each other's but the same key written by
 * both, where the later commit wins, as far as the host's merge sees each
 * commit (two in the same instant are the host's to settle). clear() is a
 * removal of every key the
 * page could see, so it cannot take away a key another window added after.
 *
 * THE PROVIDER STAYS THE BINDING'S. An area holds none: a call for it goes
 * through the provider of the member making it (the touching view's
 * binding for a load, the settling or draining binding for a commit), so
 * no provider outlives the binding that installed it. dom.h asks a host to
 * give a cluster's members providers that reach one store; a member with
 * none is skipped, asking and committing nothing. The change list is kept
 * while some view's binding has a provider; what is changed while none has
 * is the map's alone until a view through a provider hands it over
 * (hand_over).
 *
 * An area's map and change list are not a binding's budget's: each is
 * held to the quota (OS64_DOM_STORAGE_QUOTA) and to OS64_DOM_STORAGE_KEYS
 * keys, counted once for every view, and freed with the area's last view.
 * A setItem past either throws; a change
 * list that would pass either is committed early instead, since what it
 * holds is the page's own writes and removals, and a change it still has
 * no room for (no memory to write the list) is refused as a full store's
 * is. The keys' cap bounds what the quota cannot: a key of one character
 * costs the quota two bytes and the heap a record, and a page could
 * otherwise make millions of them.
 *
 * THE STORAGE EVENT. A write that changes the map tells the page's other
 * same-origin windows with a `storage` event, queued as a task of each at
 * the close of the writer's task (THE STORAGE EVENT, below).
 *
 * A view whose window has gone refuses (receiver); the changes it made
 * stay in the area's list for another view's settle or its own binding's
 * drain. Retired documents refuse Storage service access, including
 * memory-only maps. Ordinary settlement stops; native cleanup gets one
 * final attempt while providers are valid, then detaches them. Provider
 * loans exclude reentrant settlement and map replacement. */

#define MAGIC "os64 storage 1\n"
#define MAGIC_LENGTH (sizeof(MAGIC) - 1)
/* Keys an area may hold; one more is QuotaExceededError. */
#define OS64_DOM_STORAGE_KEYS 65536
/* A store read longer than this is not one this binding wrote: every image
 * it writes is held to the quota, which no key can make three times larger
 * in UTF-8 than in UTF-16, plus each record's own few bytes. */
#define IMAGE_MAX ((size_t)3 * OS64_DOM_STORAGE_QUOTA + (size_t)OS64_DOM_STORAGE_KEYS * 48 + MAGIC_LENGTH)
/* The first load's room; a bigger store is asked for again with its own. */
#define LOAD_FIRST (16 * 1024)
#define LOAD_TRIES 4

static JSClassID storage_slot;

typedef struct {
    char *bytes;            /* the key, then the value: one allocation */
    size_t key_length, value_length;
    uint32_t hash;
    bool removed;           /* a change list's: the key was removed */
} DItem;

/* The items, which are key(n)'s order, and an open-addressed index over
 * them (linear probing): a slot holds an item's position plus one, 0 when
 * empty, and there are at least twice as many slots as items can be. A new
 * key goes last. A removal takes its key out of the index and moves the
 * last item into its place, so every change is a few steps whatever the
 * map holds: the standard leaves key(n)'s order to the browser, asking
 * only that it hold while the keys do, and Chrome 159's order was not
 * insertion order and differed between captures of the same page. Nothing
 * else moves an item. */
typedef struct {
    DItem *items;
    size_t count, cap;
    uint32_t *slots;
    size_t nslots;
    size_t used;            /* the quota's count: two bytes per UTF-16 unit
                               of every key and value it holds */
} DMap;

typedef struct DStorageView DStorageView;

typedef struct DStorageArea {
    struct DStorageArea *next;  /* on its cluster's list (areas_of) */
    os64_dom_storage_area_t which;
    way_origin_t key;           /* the origin value it is for */
    DMap map, changes;
    DStorageView *views;        /* every window's view of it */
    char origin[OS64_URL_SCHEME_MAX + OS64_URL_HOST_MAX + 16];
    /* `memory`: the area keeps its map for the page's life and asks no
     * provider (a file document's opaque origin, or a store that failed). `loaded`: the map
     * holds what the store held at `identity`. `asked`: this task has asked
     * a provider already. `unkept`: the map was changed while no view's
     * binding had a provider, so the change list does not hold it
     * (hand_over). */
    bool memory, loaded, asked, committed, committing, unkept;
    uint64_t identity, committed_at;
    /* The bytes the task's writes' records for their `storage` events hold
     * (THE STORAGE EVENT; the records are the cluster's). */
    size_t record_bytes;
} DStorageArea;

/* A window's view of an area: the Storage object its getter hands out,
 * made in its realm, and freed with its binding. */
struct DStorageView {
    os64_dom_t *dom;
    DStorageArea *area;
    DStorageView *next_view;    /* the area's next view */
    DValue *object;
};

/* ── The map ─────────────────────────────────────────────────────────── */

static uint32_t hash_of(const char *key, size_t length)
{
    uint32_t hash = 2166136261u;
    for (size_t i = 0; i < length; i++) hash = (hash ^ (unsigned char)key[i]) * 16777619u;
    return hash;
}

/* The UTF-16 code units of WTF-8 text: two for a four-byte sequence, one
 * for any other. */
static size_t units(const char *text, size_t length)
{
    size_t count = 0;
    for (size_t at = 0; at < length; at++) {
        unsigned char c = (unsigned char)text[at];
        if ((c & 0xc0) != 0x80) count += c >= 0xf0 ? 2 : 1;
    }
    return count;
}

static size_t item_cost(size_t key_length, const char *key, size_t value_length, const char *value)
{
    return 2 * (units(key, key_length) + (value != NULL ? units(value, value_length) : 0));
}

/* The maps' steps (slots probed, items moved) since the process began, for
 * the DOM host to hold the work of a change to a bound. Not synchronized:
 * a count to read, not to rely on across threads. */
static uint64_t s_steps;

uint64_t d_storage_steps(void)
{
    return s_steps;
}

/* The storage events' records made since the process began (THE STORAGE
 * EVENT), for the DOM host to tell a record from the map's own work. Not
 * synchronized, as s_steps. */
static uint64_t s_records;

uint64_t d_storage_records(void)
{
    return s_records;
}

/* The slot that holds `key`, or the empty slot where it would go. */
static size_t map_slot(const DMap *map, const char *key, size_t length, uint32_t hash)
{
    size_t mask = map->nslots - 1, at = hash & mask;
    for (;; at = (at + 1) & mask) {
        s_steps++;
        uint32_t held = map->slots[at];
        if (held == 0) return at;
        const DItem *item = &map->items[held - 1];
        if (item->hash == hash && item->key_length == length && os64_memcmp(item->bytes, key, length) == 0)
            return at;
    }
}

static ptrdiff_t map_find(const DMap *map, const char *key, size_t length, uint32_t hash)
{
    if (map->count == 0) return -1;
    uint32_t held = map->slots[map_slot(map, key, length, hash)];
    return held != 0 ? (ptrdiff_t)held - 1 : -1;
}

static void map_index(DMap *map)
{
    os64_memset(map->slots, 0, map->nslots * sizeof(*map->slots));
    for (size_t i = 0; i < map->count; i++) {
        const DItem *item = &map->items[i];
        map->slots[map_slot(map, item->bytes, item->key_length, item->hash)] = (uint32_t)i + 1;
    }
}

/* Room for `more` items beyond those held, so the inserts that follow
 * cannot fail. */
static bool map_reserve_n(DMap *map, size_t more)
{
    if (more <= map->cap - map->count) return true;
    if (more > (size_t)OS64_DOM_STORAGE_KEYS * 4 - map->count) return false;
    size_t cap = map->cap != 0 ? map->cap : 8;
    while (cap < map->count + more) cap *= 2;
    size_t nslots = 16;
    while (nslots < cap * 2) nslots *= 2;
    DItem *items = os64_malloc(cap * sizeof(*items));
    uint32_t *slots = items != NULL ? os64_malloc(nslots * sizeof(*slots)) : NULL;
    if (slots == NULL) {
        os64_free(items);
        return false;
    }
    if (map->count != 0) os64_memcpy(items, map->items, map->count * sizeof(*items));
    os64_free(map->items);
    os64_free(map->slots);
    map->items = items;
    map->cap = cap;
    map->slots = slots;
    map->nslots = nslots;
    map_index(map);
    return true;
}

static bool map_reserve(DMap *map)
{
    return map_reserve_n(map, 1);
}

/* A new item's bytes: the key, then the value (none for a removal). */
static bool item_make(DItem *item, const char *key, size_t key_length, const char *value, size_t value_length)
{
    size_t length = key_length + (value != NULL ? value_length : 0);
    char *bytes = os64_malloc(length != 0 ? length : 1);
    if (bytes == NULL) return false;
    os64_memcpy(bytes, key, key_length);
    if (value != NULL && value_length != 0) os64_memcpy(bytes + key_length, value, value_length);
    *item = (DItem){bytes, key_length, value != NULL ? value_length : 0, hash_of(key, key_length), value == NULL};
    return true;
}

/* A removal (a change list's) costs its key: the list holds it until the
 * commit. */
static size_t cost_of(const DItem *item)
{
    return item_cost(item->key_length, item->bytes, item->value_length,
                     item->removed ? NULL : item->bytes + item->key_length);
}

/* Puts a made item in its key's place, or at the end for a new key; the
 * map has room (map_reserve). */
static void map_put(DMap *map, DItem item)
{
    size_t slot = map_slot(map, item.bytes, item.key_length, item.hash);
    map->used += cost_of(&item);
    if (map->slots[slot] == 0) {
        map->items[map->count++] = item;
        map->slots[slot] = (uint32_t)map->count;
        return;
    }
    DItem *old = &map->items[map->slots[slot] - 1];
    map->used -= cost_of(old);
    os64_free(old->bytes);
    *old = item;
}

/* The item at `at` out: its slot emptied by backward shift (each later
 * slot of its run whose home is not between the hole and itself moves
 * into the hole), then the last item moved into its place. */
static void map_remove(DMap *map, size_t at)
{
    DItem *item = &map->items[at];
    size_t mask = map->nslots - 1;
    size_t hole = map_slot(map, item->bytes, item->key_length, item->hash);
    map->used -= cost_of(item);
    os64_free(item->bytes);
    for (size_t next = (hole + 1) & mask; map->slots[next] != 0; next = (next + 1) & mask) {
        s_steps++;
        size_t home = map->items[map->slots[next] - 1].hash & mask;
        bool stays = hole <= next ? home > hole && home <= next : home > hole || home <= next;
        if (stays) continue;
        map->slots[hole] = map->slots[next];
        hole = next;
    }
    map->slots[hole] = 0;
    size_t last = map->count - 1;
    if (at != last) {
        /* The last item's slot is found by its key, which it still holds. */
        size_t slot = map_slot(map, map->items[last].bytes, map->items[last].key_length, map->items[last].hash);
        map->items[at] = map->items[last];
        map->slots[slot] = (uint32_t)at + 1;
        s_steps++;
    }
    map->count--;
}

static void map_free(DMap *map)
{
    for (size_t i = 0; i < map->count; i++) os64_free(map->items[i].bytes);
    os64_free(map->items);
    os64_free(map->slots);
    *map = (DMap){0};
}

/* One change applied to a map: a removal takes the key out, a set puts it
 * in. False on no memory, with the map as it was. */
static bool map_apply(DMap *map, const char *key, size_t key_length, const char *value, size_t value_length)
{
    if (value == NULL) {
        ptrdiff_t at = map_find(map, key, key_length, hash_of(key, key_length));
        if (at >= 0) map_remove(map, (size_t)at);
        return true;
    }
    DItem item;
    if (!map_reserve(map) || !item_make(&item, key, key_length, value, value_length)) return false;
    map_put(map, item);
    return true;
}

/* ── The store's bytes ───────────────────────────────────────────────── */

/* A decimal length at `*at`, ended by `stop`; false for anything else. */
static bool read_length(const char *bytes, size_t length, size_t *at, char stop, size_t *out)
{
    size_t value = 0, digits = 0;
    while (*at < length && bytes[*at] >= '0' && bytes[*at] <= '9') {
        if (++digits > 12) return false;
        value = value * 10 + (size_t)(bytes[*at] - '0');
        (*at)++;
    }
    if (digits == 0 || *at >= length || bytes[*at] != stop) return false;
    (*at)++;
    *out = value;
    return true;
}

bool os64_dom_storage_walk(const void *records, size_t length,
                           bool (*each)(void *opaque, const char *key, size_t key_length,
                                        const char *value, size_t value_length),
                           void *opaque)
{
    const char *bytes = records;
    if (length < MAGIC_LENGTH || os64_memcmp(bytes, MAGIC, MAGIC_LENGTH) != 0) return false;
    size_t at = MAGIC_LENGTH;
    while (at < length) {
        char kind = bytes[at++];
        size_t key_length, value_length = 0;
        if (kind != '+' && kind != '-') return false;
        if (kind == '+' ? !read_length(bytes, length, &at, ' ', &key_length) ||
                              !read_length(bytes, length, &at, '\n', &value_length)
                        : !read_length(bytes, length, &at, '\n', &key_length))
            return false;
        if (key_length > length - at || value_length > length - at - key_length ||
            length - at - key_length - value_length < 1 || bytes[at + key_length + value_length] != '\n')
            return false;
        const char *key = bytes + at;
        const char *value = kind == '+' ? key + key_length : NULL;
        at += key_length + value_length + 1;
        if (each != NULL && !each(opaque, key, key_length, value, value_length)) return true;
    }
    return true;
}

typedef struct {
    DMap *map;
    bool sets_only, failed;
} Loading;

static bool load_record(void *opaque, const char *key, size_t key_length, const char *value, size_t value_length)
{
    Loading *loading = opaque;
    if (loading->sets_only && value == NULL) {
        loading->failed = true;
        return false;
    }
    if (!map_apply(loading->map, key, key_length, value, value_length)) {
        loading->failed = true;
        return false;
    }
    return true;
}

/* An image's records into an empty map. False when it is not in the
 * format, holds a removal, or there was no memory. */
static bool map_read(DMap *map, const void *image, size_t length)
{
    if (length == 0) return true;
    Loading loading = {map, true, false};
    return os64_dom_storage_walk(image, length, load_record, &loading) && !loading.failed;
}

/* A map as records: its sets, and with `changes` its removals too.
 * os64_malloc'd, NULL on no memory or past what a length can hold. */
static char *map_write(const DMap *map, size_t *length)
{
    size_t need = MAGIC_LENGTH;
    char number[48];
    for (size_t i = 0; i < map->count; i++) {
        const DItem *item = &map->items[i];
        int n = item->removed ? os64_snprintf(number, sizeof(number), "-%lu\n", (unsigned long)item->key_length)
                              : os64_snprintf(number, sizeof(number), "+%lu %lu\n",
                                              (unsigned long)item->key_length,
                                              (unsigned long)item->value_length);
        size_t record = (size_t)n + item->key_length + item->value_length + 1;
        if (record > SIZE_MAX - need) return NULL;
        need += record;
    }
    char *out = os64_malloc(need);
    if (out == NULL) return NULL;
    os64_memcpy(out, MAGIC, MAGIC_LENGTH);
    size_t at = MAGIC_LENGTH;
    for (size_t i = 0; i < map->count; i++) {
        const DItem *item = &map->items[i];
        int n = item->removed ? os64_snprintf(out + at, need - at, "-%lu\n", (unsigned long)item->key_length)
                              : os64_snprintf(out + at, need - at, "+%lu %lu\n",
                                              (unsigned long)item->key_length,
                                              (unsigned long)item->value_length);
        at += (size_t)n;
        os64_memcpy(out + at, item->bytes, item->key_length + item->value_length);
        at += item->key_length + item->value_length;
        out[at++] = '\n';
    }
    *length = need;
    return out;
}

os64_dom_storage_status_t os64_dom_storage_merge(const void *image, size_t image_length,
                                                 const void *changes, size_t changes_length,
                                                 void **out, size_t *out_length)
{
    if (out != NULL) *out = NULL;
    if (out_length != NULL) *out_length = 0;
    /* No store is NULL; an image, even an empty file's bytes, is in the
     * format or is not one this binding wrote. */
    if (out == NULL || out_length == NULL || (image == NULL && image_length != 0) ||
        (image != NULL && image_length == 0) || changes == NULL)
        return OS64_DOM_STORAGE_FAILED;
    DMap map = {0};
    if (!map_read(&map, image, image_length)) {
        map_free(&map);
        return OS64_DOM_STORAGE_FAILED;
    }
    size_t was_used = map.used, was_count = map.count;
    Loading applying = {&map, false, false};
    if (!os64_dom_storage_walk(changes, changes_length, load_record, &applying) || applying.failed) {
        map_free(&map);
        return OS64_DOM_STORAGE_FAILED;
    }
    if ((map.used > OS64_DOM_STORAGE_QUOTA && map.used > was_used) ||
        (map.count > OS64_DOM_STORAGE_KEYS && map.count > was_count)) {
        map_free(&map);
        return OS64_DOM_STORAGE_FULL;
    }
    os64_dom_storage_status_t status = OS64_DOM_STORAGE_OK;
    if (map.count != 0) {
        *out = map_write(&map, out_length);
        if (*out == NULL) status = OS64_DOM_STORAGE_FAILED;
    }
    map_free(&map);
    return status;
}

/* ── The area and its provider ───────────────────────────────────────── */

static uint64_t now_ms(const os64_dom_t *dom)
{
    return d_host_now_ms(dom);
}

/* Whether `dom` reaches the store of `area`'s kind. */
static bool reaches(const os64_dom_t *dom, const DStorageArea *area)
{
    return dom->storage_providers[area->which].load != NULL;
}

/* Whether the area is kept by a store: not in memory alone, and viewed by
 * a binding with a provider. Its change list is kept while it is. The walk
 * is over the area's views, one for each window of the page that has
 * touched the area, and stops at the first view with a provider, which is
 * the first view where the host gives every member a provider. */
static bool kept(const DStorageArea *area)
{
    if (area->memory) return false;
    for (const DStorageView *view = area->views; view != NULL; view = view->next_view)
        if (reaches(view->dom, area)) return true;
    return false;
}

static DStorageArea **areas_of(os64_dom_t *dom)
{
    return dom->cluster != NULL ? &dom->cluster->storage_areas : &dom->storage_areas;
}

/* `dom`'s view of its origin's area of `which`, made at the getter's first
 * read, with the area when no member has made it: keyed by the document's
 * origin (d_document_origin, which no later document of this binding
 * changes: a kept window is kept only for the same origin). An opaque
 * origin, which only a file document's reaches here
 * (d_document_storage_refused), keeps its map in memory alone. NULL on no
 * memory, with nothing made. */
static DStorageView *view_of(os64_dom_t *dom, os64_dom_storage_area_t which)
{
    if (dom->storage[which] != NULL) return dom->storage[which];
    way_origin_t origin;
    d_document_origin(dom, &origin);
    DStorageArea **list = areas_of(dom), *area = *list;
    while (area != NULL && (area->which != which || !way_origin_same(&area->key, &origin))) area = area->next;
    DStorageArea *made = NULL;
    if (area == NULL) {
        area = made = os64_calloc(1, sizeof(*area));
        if (area == NULL) return NULL;
        area->which = which;
        area->key = origin;
        if (!d_document_origin_text(dom, area->origin, sizeof(area->origin)))
            os64_strcopy(area->origin, sizeof(area->origin), "null");
        area->memory = os64_streq(area->origin, "null");
    }
    DStorageView *view = os64_calloc(1, sizeof(*view));
    if (view == NULL) {
        os64_free(made);
        return NULL;
    }
    if (made != NULL) {
        made->next = *list;
        *list = made;
    }
    *view = (DStorageView){dom, area, area->views, NULL};
    area->views = view;
    dom->storage[which] = view;
    return view;
}

static bool only_sets(void *opaque, const char *key, size_t key_length, const char *value, size_t value_length)
{
    (void)key; (void)key_length; (void)value_length;
    *(bool *)opaque = value != NULL;
    return value != NULL;
}

/* Whether bytes are an image: in the format, and nothing but sets. */
static bool image_valid(const void *image, size_t length)
{
    bool sets = true;
    return length == 0 || (os64_dom_storage_walk(image, length, only_sets, &sets) && sets);
}

/* The store read through `dom`'s provider into a fresh map, the page's
 * changes replayed over it, and the map replaced. False with the map as it
 * was: on no memory, or a
 * store still growing past its room at the last asking (both tried again
 * at the next task), or when the store could not be read or was not in
 * the format (`*broken`, and the area keeps to memory). Retirement stops
 * before interpreting the response or issuing another load. */
static bool area_load(DStorageArea *area, os64_dom_t *dom, bool *broken)
{
    const os64_dom_storage_t *provider = &dom->storage_providers[area->which];
    *broken = false;
    size_t room = LOAD_FIRST;
    char *image;
    int64_t length;
    /* A store that grows between the asking and the reading is asked
     * again with the room it answered, a few times. */
    for (int tries = 1;; tries++) {
        image = os64_malloc(room);
        if (image == NULL) return false;
        if (!d_provider_enter(dom)) { os64_free(image); return false; }
        length = provider->load(provider->opaque, area->origin, image, room);
        d_provider_leave(dom);
        if (!d_delivery_active(dom)) { os64_free(image); return false; }
        if (length < 0 || (uint64_t)length > IMAGE_MAX) {
            os64_free(image);
            *broken = true;
            return false;
        }
        if ((uint64_t)length <= room) break;
        os64_free(image);
        if (tries == LOAD_TRIES) return false;
        room = (size_t)length;
    }
    if (!image_valid(image, (size_t)length)) {
        os64_free(image);
        *broken = true;
        return false;
    }
    DMap map = {0};
    bool read = map_read(&map, image, (size_t)length);
    os64_free(image);
    for (size_t i = 0; read && i < area->changes.count; i++) {
        const DItem *change = &area->changes.items[i];
        read = map_apply(&map, change->bytes, change->key_length,
                         change->removed ? NULL : change->bytes + change->key_length, change->value_length);
    }
    if (!read) {
        map_free(&map);
        return false;
    }
    map_free(&area->map);
    area->map = map;
    return true;
}

/* What members with no provider set while no view's binding had one, made
 * changes, so the store gains it at the next commit and the load about to
 * be made keeps it over the store. Every item of the map is handed over as
 * a set, not only those the members changed: the map keeps no record of
 * which those were. So a key's value from the area's last load is written
 * back too, and a value another window committed to that key since then
 * is overwritten at the next commit (DEBTS.md); and what those members
 * removed of an earlier load's keys stays in the store, as no removal is
 * handed over. Only a host that leaves a member without a provider meets
 * it: yonder gives every window of a page one. False on no memory, with
 * nothing changed. */
static bool hand_over(DStorageArea *area)
{
    size_t count = area->map.count;
    DItem *made = count != 0 ? os64_malloc(count * sizeof(*made)) : NULL;
    if ((count != 0 && made == NULL) || !map_reserve_n(&area->changes, count)) {
        os64_free(made);
        return false;
    }
    for (size_t i = 0; i < count; i++) {
        const DItem *item = &area->map.items[i];
        if (!item_make(&made[i], item->bytes, item->key_length, item->bytes + item->key_length, item->value_length)) {
            while (i != 0) os64_free(made[--i].bytes);
            os64_free(made);
            return false;
        }
    }
    for (size_t i = 0; i < count; i++) map_put(&area->changes, made[i]);
    os64_free(made);
    area->unkept = false;
    return true;
}

/* The owner's door for a Storage member, every one of which a retired
 * window throws from, as Chrome's do (SecurityError, the THROW row `row`):
 * true for LIVE, else false with the exception pending. receiver() has
 * already refused a retired window's Storage with its SecurityError, so an
 * INERT here is a window that retired during the call (a provider's
 * callback). */
static bool storage_live(os64_dom_t *dom, JSContext *ctx, unsigned row)
{
    d_owner_t owner = d_owner_live(dom, ctx);
    if (owner.is == D_OWNER_LIVE) return true;
    (void)d_owner_refusal(ctx, owner, row);
    return false;
}

/* The area a script is about to read or change through `view`, brought up
 * to the store at the first touch in a task, through the view's binding's
 * provider. A binding with no provider asks nothing, and neither does one
 * whose cluster has a provider loan out (a host callback under way): the
 * area serves its map, and the next touch asks, as after a failed load.
 * NULL on inactive service, with the exception thrown (storage_live: a
 * retired window's is `row`'s). */
static DStorageArea *area_touch(DStorageView *view, JSContext *ctx, unsigned row)
{
    os64_dom_t *dom = view->dom;
    DStorageArea *area = view->area;
    if (!storage_live(dom, ctx, row)) return NULL;
    if (!kept(area) || area->asked || !reaches(dom, area) || d_provider_busy(dom)) return area;
    if (area->unkept && !hand_over(area)) return area;
    area->asked = true;
    const os64_dom_storage_t *provider = &dom->storage_providers[area->which];
    uint64_t identity = 0;
    if (provider->identity != NULL) {
        d_owner_t owner = d_owner_borrow(dom, ctx);
        if (owner.is != D_OWNER_LIVE) {
            (void)d_owner_refusal(ctx, owner, row);
            return NULL;
        }
        identity = provider->identity(provider->opaque, area->origin);
        d_provider_leave(dom);
        if (!storage_live(dom, ctx, row)) return NULL;
    }
    if (area->loaded && identity == area->identity) return area;
    bool broken;
    if (area_load(area, dom, &broken)) {
        area->loaded = true;
        area->identity = identity;
    } else if (broken) {
        area->memory = true;
        map_free(&area->changes);
    }
    return storage_live(dom, ctx, row) ? area : NULL;
}

/* The change list handed to `dom`'s provider, and forgotten: the page sees
 * the store as it then stands at its next touch, which may hold another
 * window's changes merged in. A store that could not be written leaves the
 * area to memory; one that was full drops the changes, so the page reads
 * back what the store kept. Changes that could not be written down for
 * want of memory wait for the next ordinary commit, OS64_DOM_STORAGE_COMMIT_MS on. A
 * binding with no provider commits nothing. */
static int64_t area_commit(DStorageArea *area, os64_dom_t *dom, bool cleanup)
{
    if (area->committing || (!cleanup && !d_delivery_active(dom)) || area->memory || !reaches(dom, area) ||
        area->changes.count == 0) return 0;
    area->committing = true;
    uint64_t now = cleanup ? dom->clock_seen_ms : now_ms(dom);
    if (!cleanup && !d_delivery_active(dom)) { area->committing = false; return 0; }
    /* Cleanup settles already owed changes even while closed/retired. Its
     * caller has excluded borrowers; the loan covers serialization and the
     * callback, so reentrant settle/forget/drain cannot consume these maps. */
    d_provider_hold(dom);
    size_t length;
    char *changes = map_write(&area->changes, &length);
    /* A commit that could not be made for want of memory counts as one
     * for the schedule: the next is OS64_DOM_STORAGE_COMMIT_MS on, and the host's loop waits
     * for it rather than asking again every turn. */
    area->committed = true;
    area->committed_at = now;
    if (changes == NULL) {
        d_provider_leave(dom);
        area->committing = false;
        return -3; /* Native serialization allocation failed. */
    }
    /* The list handed over leaves the area before the callback: a script
     * the host runs in another member while it is out writes to a fresh
     * list, which the next commit carries. */
    DMap sent = area->changes;
    area->changes = (DMap){0};
    const os64_dom_storage_t *provider = &dom->storage_providers[area->which];
    os64_dom_storage_status_t status = provider->commit != NULL
        ? provider->commit(provider->opaque, area->origin, changes, length) : OS64_DOM_STORAGE_FAILED;
    os64_free(changes);
    map_free(&sent);
    if (status == OS64_DOM_STORAGE_FAILED) area->memory = true;
    else area->loaded = false;
    d_provider_leave(dom);
    area->committing = false;
    return status;
}

/* When `dom`'s settle owes the area a commit: never for a binding with no
 * provider, whose settle could not make one. */
static uint64_t area_due(const DStorageArea *area, const os64_dom_t *dom)
{
    if (area->memory || !reaches(dom, area) || area->changes.count == 0) return UINT64_MAX;
    if (!area->committed) return 0;
    return area->committed_at > UINT64_MAX - OS64_DOM_STORAGE_COMMIT_MS
        ? UINT64_MAX - 1 : area->committed_at + OS64_DOM_STORAGE_COMMIT_MS;
}

void os64_dom_set_storage(os64_dom_t *dom, os64_dom_storage_area_t area, const os64_dom_storage_t *storage)
{
    if (dom == NULL || (unsigned)area >= OS64_DOM_STORAGE_AREAS || d_provider_busy(dom) ||
        (storage != NULL && !d_delivery_active(dom))) return;
    if (storage != NULL) dom->storage_providers[area] = *storage;
    else os64_memset(&dom->storage_providers[area], 0, sizeof(dom->storage_providers[area]));
    if (dom->storage[area] != NULL) {
        dom->storage[area]->area->loaded = false;
        dom->storage[area]->area->asked = false;
    }
}

/* The areas `dom` views, settled through its provider: a new task asks the
 * store again, and a commit due is made. Once one view's settle has
 * committed, the change list is empty, so another view's settle in the
 * same pass finds nothing to commit. */
void os64_dom_storage_settle(os64_dom_t *dom)
{
    if (!d_delivery_active(dom) || d_provider_busy(dom)) return;
    uint64_t now = now_ms(dom);
    if (!d_delivery_active(dom)) return;
    for (int i = 0; i < OS64_DOM_STORAGE_AREAS; i++) {
        if (!d_delivery_active(dom)) break;
        DStorageView *view = dom->storage[i];
        if (view == NULL) continue;
        view->area->asked = false;
        if (area_due(view->area, dom) <= now) area_commit(view->area, dom, false);
    }
}

uint64_t os64_dom_storage_due(const os64_dom_t *dom)
{
    if (!d_delivery_active(dom)) return UINT64_MAX;
    uint64_t due = UINT64_MAX;
    for (int i = 0; i < OS64_DOM_STORAGE_AREAS; i++) {
        uint64_t one = dom->storage[i] != NULL ? area_due(dom->storage[i]->area, dom) : UINT64_MAX;
        if (one < due) due = one;
    }
    return due;
}

/* The areas `dom` views forgotten, which is every view's of them. */
void os64_dom_storage_forget(os64_dom_t *dom)
{
    if (!d_delivery_active(dom) || d_provider_busy(dom)) return;
    for (int i = 0; i < OS64_DOM_STORAGE_AREAS; i++) {
        DStorageView *view = dom->storage[i];
        if (view == NULL) continue;
        map_free(&view->area->map);
        map_free(&view->area->changes);
        view->area->loaded = view->area->asked = view->area->unkept = false;
    }
}

int64_t d_storage_drain(os64_dom_t *dom)
{
    if (d_provider_busy(dom)) return -4;
    int64_t error = 0;
    for (int i = 0; i < OS64_DOM_STORAGE_AREAS; i++) {
        DStorageView *view = dom->storage[i];
        if (view != NULL) {
            int64_t status = area_commit(view->area, dom, true);
            if (error == 0) error = status;
        }
        os64_memset(&dom->storage_providers[i], 0, sizeof(dom->storage_providers[i]));
        /* Final settlement is one attempt, including serialization
         * failure. The changes stay for a view whose binding still
         * reaches the store; with none, no retry owes the host, and the
         * map holds them alone, for a view through a provider to hand
         * over (hand_over). */
        if (view != NULL && !kept(view->area) && view->area->changes.count != 0) {
            map_free(&view->area->changes);
            view->area->unkept = !view->area->memory;
        }
    }
    return error;
}

static void records_forget_writer(os64_dom_cluster_t *cluster, const os64_dom_t *dom);
static void records_drop(os64_dom_cluster_t *cluster);

/* Each of `dom`'s views gone from its area, and an area with no view left
 * gone from its list, with its maps. The cluster's records outlive their
 * areas until the task's close, and go with the last area: every record
 * was written through a view of one. */
void d_storage_free(os64_dom_t *dom)
{
    if (dom->cluster != NULL) records_forget_writer(dom->cluster, dom);
    for (int i = 0; i < OS64_DOM_STORAGE_AREAS; i++) {
        DStorageView *view = dom->storage[i];
        if (view == NULL) continue;
        dom->storage[i] = NULL;
        DStorageArea *area = view->area;
        DStorageView **link = &area->views;
        while (*link != view) link = &(*link)->next_view;
        *link = view->next_view;
        os64_free(view);
        if (area->views != NULL) continue;
        DStorageArea **at = areas_of(dom);
        while (*at != area) at = &(*at)->next;
        *at = area->next;
        map_free(&area->map);
        map_free(&area->changes);
        os64_free(area);
    }
    if (dom->cluster != NULL && dom->cluster->storage_areas == NULL) records_drop(dom->cluster);
}

/* ── The Storage interface ───────────────────────────────────────────── */

/* Whether `count` more records costing `cost` fit the change list beside
 * what it holds: at most the keys' cap and the quota. */
static bool changes_fit(const DMap *changes, size_t count, size_t cost)
{
    return count <= OS64_DOM_STORAGE_KEYS - (changes->count < OS64_DOM_STORAGE_KEYS ? changes->count
                                                                                    : OS64_DOM_STORAGE_KEYS) &&
           cost <= OS64_DOM_STORAGE_QUOTA - (changes->used < OS64_DOM_STORAGE_QUOTA ? changes->used
                                                                                    : OS64_DOM_STORAGE_QUOTA);
}

/* Room in the change list for `count` more records costing `cost`. A list
 * that would pass the quota or the keys' cap is committed now rather than
 * when it is due, through the writing view's binding: a page that sets
 * and removes key after key in one task
 * would otherwise hold every key it removed until its next commit. False
 * when the commit did not make the room (no memory to write the list, or
 * a writer with no provider): the
 * change is refused, so what this page writes never takes the list past
 * its bound. A clear() of a map another window grew past the keys' cap
 * can, until the next commit. */
static bool changes_room(DStorageView *view, size_t count, size_t cost)
{
    DStorageArea *area = view->area;
    if (!kept(area) || changes_fit(&area->changes, count, cost)) return true;
    area_commit(area, view->dom, false);
    return d_delivery_active(view->dom) && (!kept(area) || changes_fit(&area->changes, count, cost));
}

/* A change, made to the map and remembered for the commit together, or
 * not at all: false on no memory, or with no room in the change list
 * (changes_room), with neither touched. */
static bool area_change(DStorageView *view, const char *key, size_t key_length, const char *value,
                        size_t value_length)
{
    DStorageArea *area = view->area;
    /* A change to a key already in the list replaces its record there. */
    ptrdiff_t listed = map_find(&area->changes, key, key_length, hash_of(key, key_length));
    size_t cost = item_cost(key_length, key, value_length, value);
    size_t replaced = listed >= 0 ? cost_of(&area->changes.items[listed]) : 0;
    if (!changes_room(view, listed < 0 ? 1 : 0, cost > replaced ? cost - replaced : 0)) return false;
    bool remember = kept(area);
    DItem in_map = {0}, in_changes = {0};
    if (value != NULL && (!map_reserve(&area->map) || !item_make(&in_map, key, key_length, value, value_length)))
        return false;
    if (remember && (!map_reserve(&area->changes) ||
                     !item_make(&in_changes, key, key_length, value, value_length))) {
        os64_free(in_map.bytes);
        return false;
    }
    if (value != NULL) map_put(&area->map, in_map);
    else {
        ptrdiff_t at = map_find(&area->map, key, key_length, hash_of(key, key_length));
        if (at >= 0) map_remove(&area->map, (size_t)at);
    }
    if (remember) map_put(&area->changes, in_changes);
    else if (!area->memory) area->unkept = true;
    return true;
}

/* clear(): a removal of each key the page can see, remembered for the
 * commit, so a key another window adds before it is not taken with them.
 * Every removal is made before any is kept: false on no memory, or with
 * no room in the change list, with nothing changed. A key already in the
 * list has its record there replaced, so the room asked for is the keys
 * not yet listed and what the removals cost past the records they
 * replace, as area_change asks for one. */
static bool area_clear(DStorageView *view)
{
    DStorageArea *area = view->area;
    size_t count = area->map.count;
    if (count == 0) return true;
    size_t fresh = 0, cost = 0, replaced = 0;
    for (size_t i = 0; i < count; i++) {
        const DItem *item = &area->map.items[i];
        cost += item_cost(item->key_length, item->bytes, 0, NULL);
        ptrdiff_t listed = map_find(&area->changes, item->bytes, item->key_length, item->hash);
        if (listed >= 0) replaced += cost_of(&area->changes.items[listed]);
        else fresh++;
    }
    if (!changes_room(view, fresh, cost > replaced ? cost - replaced : 0)) return false;
    if (kept(area)) {
        DItem *made = os64_malloc(count * sizeof(*made));
        if (made == NULL || !map_reserve_n(&area->changes, count)) {
            os64_free(made);
            return false;
        }
        for (size_t i = 0; i < count; i++) {
            const DItem *item = &area->map.items[i];
            if (!item_make(&made[i], item->bytes, item->key_length, NULL, 0)) {
                while (i != 0) os64_free(made[--i].bytes);
                os64_free(made);
                return false;
            }
        }
        for (size_t i = 0; i < count; i++) map_put(&area->changes, made[i]);
        os64_free(made);
    } else if (!area->memory) {
        area->unkept = true;
    }
    map_free(&area->map);
    return true;
}

/* The view `object` is, for `member`'s member (a Storage method, called
 * with whichever window's Storage), or with `member` NULL for the object's
 * own named-property doors, which no window's member stands between. */
static DStorageView *receiver(JSContext *ctx, JSValueConst object, os64_dom_t *member)
{
    DStorageView *view = JS_GetOpaque(object, os64_js_class_id(&storage_slot));
    if (view == NULL) {
        JS_ThrowTypeError(ctx, "Expected a Storage");
        return NULL;
    }
    /* A Storage is its own window's, whichever window's member or code
     * reaches it; one whose window has gone refuses with a SecurityError
     * from that moment, in the task that removed its frame or replaced
     * its document (d_window_gone, what `closed` answers by), as well as
     * once its realm is retired, as Chrome 159's does. */
    if (!d_activity_eligible(view->dom) || d_window_gone(view->dom)) {
        d_error(ctx, "SecurityError", "The storage's window has gone");
        return NULL;
    }
    /* A member's receiver is admitted as every record-keyed kind's is
     * (internal.h § d_receiver_binding), the tripwire with it. */
    if (member != NULL) return d_receiver_admit(member, ctx, view->dom, "Expected a Storage") ? view : NULL;
    return d_context(view->dom, ctx, OS64_JS_ABI_ID) ? view : NULL;
}

/* A property key as the string it names: 1 (with `out`), 0 for a Symbol,
 * -1 with an exception pending. */
static int key_text(os64_dom_t *dom, JSContext *ctx, JSAtom atom, DString *out)
{
    JSValue key = JS_AtomToValue(ctx, atom);
    if (JS_IsException(key)) return -1;
    if (JS_IsSymbol(key)) { JS_FreeValue(ctx, key); return 0; }
    bool ok = d_string_text(dom, ctx, key, out, false);
    JS_FreeValue(ctx, key);
    return ok ? 1 : -1;
}

/* WebIDL's named property visibility: a stored key names a property of
 * the object only when the object's prototype chain has none by that name
 * (Storage is not [LegacyOverrideBuiltIns]), so `localStorage.getItem` is
 * always the method. 1 visible, 0 not, -1 on an exception. */
static int visible(JSContext *ctx, JSValueConst object, JSAtom atom)
{
    JSValue prototype = JS_GetPrototype(ctx, object);
    if (JS_IsException(prototype)) return -1;
    int shadowed = JS_IsNull(prototype) ? 0 : JS_HasProperty(ctx, prototype, atom);
    JS_FreeValue(ctx, prototype);
    return shadowed < 0 ? -1 : !shadowed;
}

/* The item a property key names, visible or not: its index in the touched
 * area's map, -1 when there is none, -2 on an exception. */
static ptrdiff_t named(DStorageView *view, JSContext *ctx, JSAtom atom, bool *symbol)
{
    DString key = {0};
    int is = key_text(view->dom, ctx, atom, &key);
    *symbol = is == 0;
    if (is <= 0) return is < 0 ? -2 : -1;
    DStorageArea *area = area_touch(view, ctx, D_INERT_STORAGE_GETITEM);
    ptrdiff_t at = area == NULL ? -2 : map_find(&area->map, key.data, key.length, hash_of(key.data, key.length));
    d_string_free(view->dom, &key);
    return at;
}

static JSValue item_value(JSContext *ctx, const DItem *item)
{
    return JS_NewStringLen(ctx, item->bytes + item->key_length, item->value_length);
}

static int storage_own_property(JSContext *ctx, JSPropertyDescriptor *desc, JSValueConst object, JSAtom atom)
{
    DStorageView *view = receiver(ctx, object, NULL);
    if (view == NULL) return -1;
    bool symbol;
    ptrdiff_t at = named(view, ctx, atom, &symbol);
    if (at < 0) return at == -1 ? 0 : -1;
    int shown = visible(ctx, object, atom);
    if (shown <= 0) return shown;
    /* `visible` may have run page code (a Proxy's has trap) that changed
     * the map, so the key is looked up again. */
    at = named(view, ctx, atom, &symbol);
    if (at < 0) return at == -1 ? 0 : -1;
    if (desc != NULL) {
        JSValue value = item_value(ctx, &view->area->map.items[at]);
        if (JS_IsException(value)) return -1;
        *desc = (JSPropertyDescriptor){.flags = JS_PROP_C_W_E, .value = value,
                                       .getter = JS_UNDEFINED, .setter = JS_UNDEFINED};
    }
    return 1;
}

static int storage_own_names(JSContext *ctx, JSPropertyEnum **table, uint32_t *length, JSValueConst object)
{
    DStorageView *view = receiver(ctx, object, NULL);
    DStorageArea *area = view != NULL ? area_touch(view, ctx, D_INERT_STORAGE_GETITEM) : NULL;
    if (area == NULL) return -1;
    size_t count = area->map.count;
    JSPropertyEnum *names = count != 0 ? js_malloc(ctx, count * sizeof(*names)) : NULL;
    if (count != 0 && names == NULL) return -1;
    /* Every key's atom first, then each one's visibility: `visible` may run
     * page code that changes the map, and the names are the map as it was
     * asked for. */
    for (size_t i = 0; i < count; i++) {
        const DItem *item = &area->map.items[i];
        names[i].is_enumerable = true;
        names[i].atom = JS_NewAtomLen(ctx, item->bytes, item->key_length);
        if (names[i].atom == JS_ATOM_NULL) {
            while (i != 0) JS_FreeAtom(ctx, names[--i].atom);
            js_free(ctx, names);
            return -1;
        }
    }
    uint32_t used = 0;
    for (size_t i = 0; i < count; i++) {
        int shown = visible(ctx, object, names[i].atom);
        if (shown >= 0 && !storage_live(view->dom, ctx, D_INERT_STORAGE_GETITEM)) shown = -1;
        if (shown < 0) {
            for (size_t k = i; k < count; k++) JS_FreeAtom(ctx, names[k].atom);
            while (used != 0) JS_FreeAtom(ctx, names[--used].atom);
            js_free(ctx, names);
            return -1;
        }
        if (!shown) JS_FreeAtom(ctx, names[i].atom);
        else names[used++] = names[i];
    }
    *table = names;
    *length = used;
    return 0;
}

/* THE STORAGE EVENT (HTML § 12.2.1's "broadcast"). A write that changes an
 * area makes a RECORD of it, its key, old and new values and the writer's
 * document's address, and the cluster keeps it until the task ends
 * (d_storage_events_flush, at d_task_close); each window that hears it then
 * gets a task of its own that fires the event, so a listener added later in
 * the writer's task hears it, and one whose window went in that task does
 * not, as in Chrome 159. A window hears a write when it is another window
 * of the page with the Modern Web's objects, not gone, and its document's
 * origin is the area's; that is asked again at the flush of the cluster as
 * it stands then, and only of a window whose own window object waits for
 * `storage` (d_window_listens), so a window made later in the writer's task
 * hears the write too, and one that starts listening a task later does
 * not. A record is made only when some window could hear it at the write:
 * a page with no other window of its origin allocates nothing for its
 * events, however much it writes, and a window made after such a write, in
 * the same task, hears nothing of it where Chrome 159's hears it
 * (DEBTS.md). Asking at the write walks the cluster's members until one
 * hears, so a write with no hearer costs one pass over the page's windows,
 * each a few compares; the flush walks them once a record.
 *
 * The records are the cluster's, in the order written whatever area each
 * changed, so a window hears its page's writes in that order. A record is
 * made before the write changes anything, so a write whose record cannot
 * be made (no memory) throws and changes nothing. The records one task's
 * writes leave for an area hold at most RECORDS_MAX bytes; a write past
 * that has no event, counted in the cluster's storage_events_dropped.
 * That bounds a long task's writes in a page whose same-origin frames
 * never listen as well as one whose frames do, since whether a window
 * listens is asked at the flush. Twice the quota is room for a whole area
 * of ASCII rewritten twice in one task, old and new values both (a
 * record's text is UTF-8, a byte an ASCII code unit, where the quota
 * counts two bytes a unit). */
#define RECORDS_MAX ((size_t)2 * OS64_DOM_STORAGE_QUOTA)

typedef struct DStorageRecord {
    struct DStorageRecord *next;
    /* The window that wrote, which does not hear it: NULL once its
     * binding is freed. */
    os64_dom_t *writer;
    size_t refs, size;              /* the cluster's list and each queued task hold one */
    way_origin_t key;               /* the area's, which may go before the record does */
    os64_dom_storage_area_t which;
    bool has_key, has_old, has_new; /* false: null (a clear's key and values) */
    size_t key_length, old_length, new_length, url_length;
    char bytes[];                   /* the key, the old value, the new value, the url */
} DStorageRecord;

/* Whether `member` hears a write of `writer`'s to an area of `key`. A
 * window made without the Modern Web's objects (options.modern off, which
 * a member of a cluster may be beside one made with them) has neither
 * Storage nor StorageEvent to be told with, so it hears nothing. */
static bool hears(os64_dom_t *member, const os64_dom_t *writer, const way_origin_t *key)
{
    if (member == writer || member->kind != D_KIND_WINDOW || member->storage_event_prototype == NULL ||
        !d_activity_eligible(member) || d_window_gone(member))
        return false;
    return way_origin_same(d_document_origin_at(member), key);
}

static void record_release(void *native)
{
    DStorageRecord *record = native;
    if (record != NULL && --record->refs == 0) os64_free(record);
}

/* The record of a write through `view` (a NULL `key` is clear()'s, a NULL
 * value null), in `*out`; NULL with no window to hear it, or with
 * `*dropped` set when its area's room for records is spent. False on no
 * memory. */
static bool record_make(DStorageView *view, const char *key, size_t key_length, const char *old, size_t old_length,
                        const char *value, size_t value_length, DStorageRecord **out, bool *dropped)
{
    *out = NULL;
    *dropped = false;
    os64_dom_cluster_t *cluster = view->dom->cluster;
    bool heard = false;
    for (size_t i = 0; cluster != NULL && !heard && i < cluster->count; i++)
        heard = hears(cluster->members[i], view->dom, &view->area->key);
    if (!heard) return true;
    const char *url = view->dom->url != NULL ? view->dom->url : "about:blank";
    size_t url_length = os64_strlen(url);
    if (key == NULL) key_length = 0;
    if (old == NULL) old_length = 0;
    if (value == NULL) value_length = 0;
    size_t size = sizeof(DStorageRecord) + key_length + old_length + value_length + url_length;
    if (size > RECORDS_MAX - view->area->record_bytes) {
        *dropped = true;
        return true;
    }
    DStorageRecord *record = os64_malloc(size);
    if (record == NULL) return false;
    s_records++;
    *record = (DStorageRecord){NULL, view->dom, 1, size, view->area->key, view->area->which, key != NULL, old != NULL,
                               value != NULL, key_length, old_length, value_length, url_length};
    char *at = record->bytes;
    if (key_length != 0) os64_memcpy(at, key, key_length);
    at += key_length;
    if (old_length != 0) os64_memcpy(at, old, old_length);
    at += old_length;
    if (value_length != 0) os64_memcpy(at, value, value_length);
    at += value_length;
    os64_memcpy(at, url, url_length);
    *out = record;
    return true;
}

/* A write made: its record on the cluster's list, counted against its
 * area's room, or its drop counted. */
static void record_post(DStorageView *view, DStorageRecord *record, bool dropped)
{
    os64_dom_cluster_t *cluster = view->dom->cluster;
    if (dropped) cluster->storage_events_dropped++;
    if (record == NULL) return;
    if (cluster->storage_records_last != NULL) cluster->storage_records_last->next = record;
    else cluster->storage_records = record;
    cluster->storage_records_last = record;
    view->area->record_bytes += record->size;
}

static JSValue storage_object(os64_dom_t *dom, JSContext *ctx, os64_dom_storage_area_t which);

/* The event a record's task makes for `dom`: its Storage of the record's
 * kind is the storageArea (made now, if the window never asked for it). */
static JSValue storage_event_make(os64_dom_t *dom, JSContext *ctx, void *arg)
{
    const DStorageRecord *record = arg;
    JSValue area = storage_object(dom, ctx, record->which);
    if (JS_IsException(area)) return JS_EXCEPTION;
    const char *at = record->bytes;
    JSValue fields[4];
    fields[0] = record->has_key ? JS_NewStringLen(ctx, at, record->key_length) : JS_NULL;
    at += record->key_length;
    fields[1] = record->has_old ? JS_NewStringLen(ctx, at, record->old_length) : JS_NULL;
    at += record->old_length;
    fields[2] = record->has_new ? JS_NewStringLen(ctx, at, record->new_length) : JS_NULL;
    at += record->new_length;
    fields[3] = JS_NewStringLen(ctx, at, record->url_length);
    JSValue event = d_storage_event_new(dom, ctx, fields, area);
    JS_FreeValue(ctx, area);
    return event;
}

/* A record's task at one window: the event fired unless the window has
 * gone, or stopped listening, since the task was queued. */
static void storage_event_run(os64_dom_t *dom, void *native, os64_js_outcome_t *outcome)
{
    if (!d_delivery_active(dom) || d_window_gone(dom) || !d_window_listens(dom, D_EVENT_STORAGE)) return;
    (void)d_host_dispatch(dom, NULL, NULL, "storage", storage_event_make, native, NULL, outcome);
}

/* `dom` freed: the records it wrote no longer name it (the flush passes
 * over the writer by its address, which another binding may later have). */
static void records_forget_writer(os64_dom_cluster_t *cluster, const os64_dom_t *dom)
{
    for (DStorageRecord *record = cluster->storage_records; record != NULL; record = record->next)
        if (record->writer == dom) record->writer = NULL;
}

/* The cluster's records taken off its list, which is left empty, and every
 * area's room for them restored: the list, to walk. */
static DStorageRecord *records_take(os64_dom_cluster_t *cluster)
{
    DStorageRecord *records = cluster->storage_records;
    cluster->storage_records = cluster->storage_records_last = NULL;
    for (DStorageArea *area = cluster->storage_areas; area != NULL; area = area->next) area->record_bytes = 0;
    return records;
}

/* Each of the cluster's records released, unheard. */
static void records_drop(os64_dom_cluster_t *cluster)
{
    for (DStorageRecord *record = records_take(cluster), *next; record != NULL; record = next) {
        next = record->next;
        record->next = NULL;
        record_release(record);
    }
}

void d_storage_events_flush(os64_dom_t *dom)
{
    os64_dom_cluster_t *cluster = dom->cluster;
    if (cluster == NULL || cluster->storage_records == NULL) return;
    for (DStorageRecord *record = records_take(cluster), *next; record != NULL; record = next) {
        next = record->next;
        record->next = NULL;
        /* The windows hear it in the cluster's order, each a task. */
        for (size_t i = 0; i < cluster->count; i++) {
            os64_dom_t *member = cluster->members[i];
            if (!hears(member, record->writer, &record->key) || !d_window_listens(member, D_EVENT_STORAGE)) continue;
            record->refs++;
            if (!d_message_native(member, "storage", storage_event_run, record, record_release)) {
                record->refs--;
                cluster->storage_events_unqueued++;
            }
        }
        record_release(record);
    }
}

bool d_storage_is(JSValueConst value)
{
    return JS_GetOpaque(value, os64_js_class_id(&storage_slot)) != NULL;
}

/* setItem's steps (HTML § 12.2.1), the named setter's too: the same value
 * is no change, and a value that would pass the quota changes nothing. */
static JSValue set_item(DStorageView *view, JSContext *ctx, const DString *key, const DString *value)
{
    DStorageArea *area = area_touch(view, ctx, D_INERT_STORAGE_SETITEM);
    if (area == NULL) return JS_EXCEPTION;
    ptrdiff_t at = map_find(&area->map, key->data, key->length, hash_of(key->data, key->length));
    size_t old = 0;
    if (at >= 0) {
        const DItem *item = &area->map.items[at];
        if (item->value_length == value->length &&
            os64_memcmp(item->bytes + item->key_length, value->data, value->length) == 0)
            return JS_UNDEFINED;
        old = cost_of(item);
    } else if (area->map.count >= OS64_DOM_STORAGE_KEYS) {
        return d_error(ctx, "QuotaExceededError", "Storage holds as many keys as it may");
    }
    size_t cost = item_cost(key->length, key->data, value->length, value->data);
    if (area->map.used - old > OS64_DOM_STORAGE_QUOTA || cost > OS64_DOM_STORAGE_QUOTA - (area->map.used - old))
        return d_error(ctx, "QuotaExceededError", "Storage quota exceeded");
    const DItem *was = at >= 0 ? &area->map.items[at] : NULL;
    DStorageRecord *record;
    bool dropped;
    if (!record_make(view, key->data, key->length, was ? was->bytes + was->key_length : NULL,
                     was ? was->value_length : 0, value->data, value->length, &record, &dropped))
        return d_error(ctx, "QuotaExceededError", "Storage quota exceeded");
    if (!area_change(view, key->data, key->length, value->data, value->length)) {
        record_release(record);
        return storage_live(view->dom, ctx, D_INERT_STORAGE_SETITEM)
                   ? d_error(ctx, "QuotaExceededError", "Storage quota exceeded")
                   : JS_EXCEPTION;
    }
    record_post(view, record, dropped);
    return JS_UNDEFINED;
}

static JSValue remove_item(DStorageView *view, JSContext *ctx, const DString *key)
{
    DStorageArea *area = area_touch(view, ctx, D_INERT_STORAGE_REMOVEITEM);
    if (area == NULL) return JS_EXCEPTION;
    ptrdiff_t at = map_find(&area->map, key->data, key->length, hash_of(key->data, key->length));
    if (at < 0) return JS_UNDEFINED;
    const DItem *was = &area->map.items[at];
    DStorageRecord *record;
    bool dropped;
    if (!record_make(view, key->data, key->length, was->bytes + was->key_length, was->value_length, NULL, 0,
                     &record, &dropped))
        return d_error(ctx, "QuotaExceededError", "Storage quota exceeded");
    if (!area_change(view, key->data, key->length, NULL, 0)) {
        record_release(record);
        return storage_live(view->dom, ctx, D_INERT_STORAGE_REMOVEITEM)
                   ? d_error(ctx, "QuotaExceededError", "Storage quota exceeded")
                   : JS_EXCEPTION;
    }
    record_post(view, record, dropped);
    return JS_UNDEFINED;
}

/* WebIDL's [[DefineOwnProperty]] for a string key: a data descriptor is
 * the named setter given its value; an accessor, or a descriptor with
 * neither value nor writable, is refused. A Symbol is an ordinary property
 * of the object. */
static int storage_define(JSContext *ctx, JSValueConst object, JSAtom atom, JSValueConst value,
                          JSValueConst getter, JSValueConst setter, int flags)
{
    DStorageView *view = receiver(ctx, object, NULL);
    if (view == NULL) return -1;
    DString key = {0};
    int is = key_text(view->dom, ctx, atom, &key);
    if (is < 0) return -1;
    if (is == 0) return JS_DefineProperty(ctx, object, atom, value, getter, setter, flags | JS_PROP_NO_EXOTIC);
    if ((flags & (JS_PROP_HAS_GET | JS_PROP_HAS_SET)) || !(flags & (JS_PROP_HAS_VALUE | JS_PROP_HAS_WRITABLE))) {
        d_string_free(view->dom, &key);
        if (flags & JS_PROP_THROW) {
            JS_ThrowTypeError(ctx, "A Storage item is a string, not an accessor");
            return -1;
        }
        return 0;
    }
    DString text = {0};
    int result = -1;
    if (d_string_text(view->dom, ctx, (flags & JS_PROP_HAS_VALUE) ? value : JS_UNDEFINED, &text, false)) {
        JSValue done = set_item(view, ctx, &key, &text);
        result = JS_IsException(done) ? -1 : 1;
        d_string_free(view->dom, &text);
    }
    d_string_free(view->dom, &key);
    return result;
}

/* WebIDL's [[Set]]: an assignment to the object itself under a string key
 * is the named setter, whatever the prototype has by that name. A Symbol,
 * or an assignment through an object that inherits from this one, is the
 * ordinary [[Set]], which goes on up the prototype chain to the receiver. */
static int storage_set(JSContext *ctx, JSValueConst object, JSAtom atom, JSValueConst value,
                       JSValueConst receiver_object, int flags)
{
    DStorageView *view = receiver(ctx, object, NULL);
    if (view == NULL) return -1;
    DString key = {0};
    int is = key_text(view->dom, ctx, atom, &key);
    if (is < 0) return -1;
    if (is == 1 && JS_IsObject(receiver_object) &&
        JS_VALUE_GET_PTR(receiver_object) == JS_VALUE_GET_PTR(object)) {
        DString text = {0};
        int result = -1;
        if (d_string_text(view->dom, ctx, value, &text, false)) {
            result = JS_IsException(set_item(view, ctx, &key, &text)) ? -1 : 1;
            d_string_free(view->dom, &text);
        }
        d_string_free(view->dom, &key);
        return result;
    }
    if (is == 1) d_string_free(view->dom, &key);
    JSValue prototype = JS_GetPrototype(ctx, object);
    if (JS_IsException(prototype)) return -1;
    if (JS_IsNull(prototype)) {
        /* No chain to walk: the receiver gets an own data property. */
        return JS_DefineProperty(ctx, receiver_object, atom, value, JS_UNDEFINED, JS_UNDEFINED,
                                 JS_PROP_C_W_E | JS_PROP_HAS_VALUE | JS_PROP_HAS_WRITABLE |
                                 JS_PROP_HAS_ENUMERABLE | JS_PROP_HAS_CONFIGURABLE | (flags & JS_PROP_THROW));
    }
    int result = JS_SetPropertyInternal(ctx, prototype, atom, JS_DupValue(ctx, value), receiver_object, flags);
    JS_FreeValue(ctx, prototype);
    return result;
}

/* WebIDL's [[Delete]]: a visible named property is the deleter's
 * (removeItem); anything else is ordinary, and a property that is not
 * there deletes. */
static int storage_delete(JSContext *ctx, JSValueConst object, JSAtom atom)
{
    DStorageView *view = receiver(ctx, object, NULL);
    if (view == NULL) return -1;
    bool symbol;
    ptrdiff_t at = named(view, ctx, atom, &symbol);
    if (at == -2) return -1;
    if (at < 0) return 1;
    int shown = visible(ctx, object, atom);
    if (shown <= 0) return shown < 0 ? -1 : 1;
    DString key = {0};
    if (key_text(view->dom, ctx, atom, &key) < 0) return -1;
    JSValue done = remove_item(view, ctx, &key);
    d_string_free(view->dom, &key);
    return JS_IsException(done) ? -1 : 1;
}

static JSClassExoticMethods storage_exotic = {
    .get_own_property = storage_own_property, .get_own_property_names = storage_own_names,
    .define_own_property = storage_define, .delete_property = storage_delete,
    .set_property = storage_set,
};

enum { S_LENGTH, S_KEY, S_GET, S_SET, S_REMOVE, S_CLEAR, S_LOCAL, S_SESSION };

/* `dom`'s Storage of `which`: its view's one object, made in its realm with
 * the view at the first asking. JS_EXCEPTION with a QuotaExceededError on
 * no memory. */
static JSValue storage_object(os64_dom_t *dom, JSContext *ctx, os64_dom_storage_area_t which)
{
    DStorageView *view = view_of(dom, which);
    if (view == NULL) return d_error(ctx, "QuotaExceededError", "Storage quota exceeded");
    if (view->object != NULL) return JS_DupValue(ctx, view->object->value);
    JSValue object = JS_NewObjectClass(ctx, (int)os64_js_class_id(&storage_slot));
    DValue *held = d_retain(dom, ctx, object);
    if (held == NULL) return JS_EXCEPTION;
    JS_SetOpaque(object, view);
    view->object = held;
    return JS_DupValue(ctx, object);
}

static JSValue storage_member(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv, int magic,
                              JSValue *data)
{
    os64_dom_t *dom = d_member_callback(ctx, self, &magic, data, OS64_JS_ABI_ID);
    if (dom == NULL) return JS_EXCEPTION;
    magic &= ~D_SET;
    if (magic == S_LOCAL || magic == S_SESSION) {
        d_owner_t owner = d_owner_live(dom, ctx);
        if (owner.is != D_OWNER_LIVE)
            return d_owner_refusal(ctx, owner, magic == S_LOCAL ? D_INERT_WINDOW_LOCALSTORAGE
                                                                : D_INERT_WINDOW_SESSIONSTORAGE);
        /* HTML § 12.2.2 and 12.2.3: an opaque origin is refused storage
         * (a file document's excepted, as other browsers do). */
        if (d_document_storage_refused(dom))
            return d_error(ctx, "SecurityError", "Access is denied for this document");
        return storage_object(dom, ctx, magic == S_LOCAL ? OS64_DOM_STORAGE_LOCAL : OS64_DOM_STORAGE_SESSION);
    }
    DStorageView *view = receiver(ctx, self, dom);
    if (view == NULL) return JS_EXCEPTION;
    dom = view->dom;
    static const int kNeeds[] = {0, 1, 1, 2, 1, 0};
    if (argc < kNeeds[magic])
        return JS_ThrowTypeError(ctx, "Storage's method needs %d argument%s", kNeeds[magic],
                                 kNeeds[magic] == 1 ? "" : "s");
    if (magic == S_KEY) {
        /* key(n): an unsigned long, so n is taken modulo 2^32. */
        uint32_t index;
        if (JS_ToUint32(ctx, &index, argv[0]) < 0) return JS_EXCEPTION;
        DStorageArea *area = area_touch(view, ctx, D_INERT_STORAGE_KEY);
        if (area == NULL) return JS_EXCEPTION;
        if (index >= area->map.count) return JS_NULL;
        const DItem *item = &area->map.items[index];
        return JS_NewStringLen(ctx, item->bytes, item->key_length);
    }
    if (magic == S_LENGTH || magic == S_CLEAR) {
        unsigned row = magic == S_LENGTH ? D_INERT_STORAGE_LENGTH : D_INERT_STORAGE_CLEAR;
        DStorageArea *area = area_touch(view, ctx, row);
        if (area == NULL) return JS_EXCEPTION;
        if (magic == S_LENGTH) return JS_NewInt64(ctx, (int64_t)area->map.count);
        /* A clear of an empty area is no change, and tells nobody. */
        if (area->map.count == 0) return JS_UNDEFINED;
        DStorageRecord *record;
        bool dropped;
        if (!record_make(view, NULL, 0, NULL, 0, NULL, 0, &record, &dropped))
            return d_error(ctx, "QuotaExceededError", "Storage quota exceeded");
        if (!area_clear(view)) {
            record_release(record);
            return storage_live(dom, ctx, row) ? d_error(ctx, "QuotaExceededError", "Storage quota exceeded")
                                               : JS_EXCEPTION;
        }
        record_post(view, record, dropped);
        return JS_UNDEFINED;
    }
    DString key = {0}, value = {0};
    if (!d_string_text(dom, ctx, argv[0], &key, false)) return JS_EXCEPTION;
    if (magic == S_SET && !d_string_text(dom, ctx, argv[1], &value, false)) {
        d_string_free(dom, &key);
        return JS_EXCEPTION;
    }
    JSValue result = JS_UNDEFINED;
    DStorageArea *area = NULL;
    if (magic == S_SET) result = set_item(view, ctx, &key, &value);
    else if (magic == S_REMOVE) result = remove_item(view, ctx, &key);
    else if ((area = area_touch(view, ctx, D_INERT_STORAGE_GETITEM)) == NULL) result = JS_EXCEPTION;
    else {
        ptrdiff_t at = map_find(&area->map, key.data, key.length, hash_of(key.data, key.length));
        result = at < 0 ? JS_NULL : item_value(ctx, &area->map.items[at]);
    }
    d_string_free(dom, &key);
    d_string_free(dom, &value);
    return result;
}

static void storage_finalizer(JSRuntime *rt, JSValue value)
{
    (void)rt;
    JS_SetOpaque(value, NULL);
}

/* The row: `Storage`, an interface that constructs nothing, window's
 * localStorage and sessionStorage, each this window's view's one object,
 * made at its first read, and StorageEvent (event.c). */
int d_storage_install(os64_dom_t *dom, JSContext *ctx, JSValueConst global)
{
    JSClassID id = os64_js_class_id(&storage_slot);
    static const JSClassDef definition = {.class_name = "Storage", .finalizer = storage_finalizer,
                                          .exotic = &storage_exotic};
    if (!JS_IsRegisteredClass(dom->engine, id) && JS_NewClass(dom->engine, id, &definition) < 0) return -1;
    JSValue prototype = JS_NewObject(ctx);
    if (JS_IsException(prototype)) return -1;
    DValue *held = d_retain(dom, ctx, prototype);
    if (held == NULL) return -1;
    JS_SetClassProto(ctx, id, JS_DupValue(ctx, prototype));
    static const struct { const char *name; int magic, argc; } kMethods[] = {
        {"key", S_KEY, 1}, {"getItem", S_GET, 1}, {"setItem", S_SET, 2},
        {"removeItem", S_REMOVE, 1}, {"clear", S_CLEAR, 0},
    };
    if (d_accessor(dom, ctx, prototype, "length", storage_member, S_LENGTH, false) < 0) return -1;
    for (size_t i = 0; i < sizeof(kMethods) / sizeof(kMethods[0]); i++)
        if (d_method(dom, ctx, prototype, kMethods[i].name, storage_member, kMethods[i].argc, kMethods[i].magic) < 0)
            return -1;
    JSValue f = d_interface_new(ctx, "Storage", 0, NULL, prototype, JS_UNDEFINED);
    if (JS_IsException(f) ||
        JS_DefinePropertyValueStr(ctx, global, "Storage", f, JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE) < 0)
        return -1;
    return d_accessor(dom, ctx, global, "localStorage", storage_member, S_LOCAL, false) < 0 ||
           d_accessor(dom, ctx, global, "sessionStorage", storage_member, S_SESSION, false) < 0 ||
           d_storage_event_install(dom, ctx, global) < 0 ? -1 : 0;
}
