// ext2.c — the os64 ext2 driver's READ half: mount, path resolution, the
// block map, file/dir reads, stat. The WRITE half (allocation, bitmap
// bookkeeping, dirent surgery — everything that mutates the disk) lives next
// door in ext2_write.c, added 2026-08-04, the day os64 wrote its first ext2
// byte. The two halves share the private seam ext2_internal.h and map onto
// two op-table pairs: ext2_fops/ext2_dops for requested or forced read-only
// mounts, and ext2_rw_fops/ext2_rw_dops for writable mounts.
//
// The read half was verified against a filesystem os64 NEVER TOUCHED:
// partition 2 of the build image is formatted by the host's mkfs.ext2 and
// populated by debugfs (see the GNUmakefile disk rule +
// tools/gen_ext2_testdata.py). If this code reads that, it reads real ext2 —
// not our own private dialect of it. The write half is judged by the same
// outside authority from the other side: after os64 writes, the host's
// e2fsck -fn must stay green (make fsck-ext2).
//
// Lineage, because it matters to how this file is shaped: ext2 (Rémy Card,
// 1993 — his copyright still heads our ext2_fs.h) is BSD FFS re-expressed:
// block groups are cylinder groups, the inode is the classic UNIX inode with
// 12 direct pointers and single/double/triple indirection. Everything ext3/4
// added sits ON this skeleton, which is why a clean ext2 reader is the right
// foundation and not a dead end.
//
// LOCKING (the successor to the read-only era's proud "NO LOCKS by design" —
// which predicted, correctly, that writes would end it):
//   write_lock  — one writer at a time, held across the WHOLE body of every
//                 write-shaped op. Same cost caveat as the FatFs volume
//                 locks (fat_glue.c): the holder keeps interrupts off for
//                 the whole transfer; graduates to a sleeping mutex when the
//                 interruptible-syscall-bodies debt is paid.
//   open_lock   — guards only the open-inode refcount table (the
//                 rm-of-an-open-file refusal, ruled 2026-08-04); held for a
//                 table scan, never across disk I/O.
//   Open resolves and pins under write_lock. File close holds it from the
//   refcount drop through orphan cleanup. Leased reads and seeks share
//   write_lock with resize, which can free mapped blocks. Ordinary pinned
//   reads run without it. Readers touch geometry that is
//   immutable after mount; writers mutate only the free-count fields of the
//   cached sb/GDT, which no read path consumes; and every on-disk metadata
//   update is a whole-block RMW serialized at the block driver (NVMe
//   ioLock), so a concurrent reader sees the old block or the new block,
//   never a torn one. The write ordering (ext2_write.c's doctrine) makes
//   both states parse. Two benign races remain, commented at their sites:
//   a dir handle's cached blockbuf can serve a just-deleted entry (stale
//   listing), and a reader's cached size lags an appender (short read).

#include "CONFIG.h"
#include "kmalloc.h"
#include "ext2_vfs.h"
#include "ext2_internal.h"
#include "serial_logging.h"
#include "memset.h"
#include "memcpy.h"
#include "memcmp.h"
#include "strings.h"

// ── Block-level plumbing ────────────────────────────────────────────────────
// (Shared with the write half via ext2_internal.h — the de-static'ing of
// 2026-08-04. Contracts unchanged.)

int ext2_read_fs_block(vfs_filesystem_t *fs, ext2_fs_t *e,
                       uint32_t block, void *buffer)
{
	uint64_t sector = fs->block_device_info->block_device->partition_table
	                      ->parts[fs->partNumber]->partStartSector
	                  + (uint64_t)block * e->sectors_per_block;
	// Block-ops convention (vfs.h): 0 = success.
	return (int)fs->bops->read(fs->block_device_info, sector, buffer,
	                           e->sectors_per_block);
}

// Read inode `ino` (1-based, per ext2) into *out, through caller-owned block
// scratch. Locates the group, the inode table, the block within it — three
// array lookups and one disk read.
int ext2_read_inode_buf(vfs_filesystem_t *fs, ext2_fs_t *e,
                        uint32_t ino, ext2_inode_t *out, uint8_t *buf)
{
	if (ino == 0 || ino > e->sb.s_inodes_count)
		return -1;

	uint32_t group = (ino - 1) / e->sb.s_inodes_per_group;
	uint32_t index = (ino - 1) % e->sb.s_inodes_per_group;
	if (group >= e->groups_count)
		return -1;

	uint32_t byte_off = index * e->inode_size;
	uint32_t block    = e->groups[group].bg_inode_table + byte_off / e->block_size;
	uint32_t in_block = byte_off % e->block_size;

	if (ext2_read_fs_block(fs, e, block, buf) != 0)
		return -1;
	// The on-disk record may be 256 bytes (modern mkfs default); the fields we
	// speak are the classic first 128, which is sizeof(ext2_inode_t).
	memcpy(out, buf + in_block, sizeof(ext2_inode_t));
	return 0;
}

// The read paths' wrapper: per-call scratch, because THEY are lock-free by
// doctrine and pay for it in allocations on purpose. The write half calls
// _buf directly with its mount scratch (see the pool note in
// ext2_internal.h).
int ext2_read_inode(vfs_filesystem_t *fs, ext2_fs_t *e,
                    uint32_t ino, ext2_inode_t *out)
{
	uint8_t *buf = kmalloc(e->block_size);
	if (buf == NULL)
		return -1;
	int rc = ext2_read_inode_buf(fs, e, ino, out, buf);
	kfree(buf);
	return rc;
}

// One entry of an indirect block: read the pointer block, pluck entry `idx`.
// Per-call scratch keeps this reentrant; a block cache makes it fast later.
static uint32_t ext2_indirect_entry(vfs_filesystem_t *fs, ext2_fs_t *e,
                                    uint32_t ind_block, uint32_t idx)
{
	if (ind_block == 0)
		return 0;   // a hole in the map is a hole in the file

	uint32_t *buf = kmalloc(e->block_size);
	if (buf == NULL)
		return 0;
	uint32_t entry = 0;
	if (ext2_read_fs_block(fs, e, ind_block, buf) == 0 && idx < e->ptrs_per_block)
		entry = buf[idx];
	kfree(buf);
	return entry;
}

// ── The block-map cursor ────────────────────────────────────────────────────
// Doctrine, the measurement behind it, and the one-slot-per-LEVEL rule are in
// ext2_internal.h. Here is the machinery.

void ext2_bmap_cache_init(ext2_bmap_cache_t *c)
{
	c->failed = false;
	for (int i = 0; i < EXT2_BMAP_LEVELS; i++)
	{
		c->buf[i]  = NULL;           // allocated LAZILY — see _entry_at below
		c->held[i] = 0;              // 0 = empty; never a real indirect block
	}
}

void ext2_bmap_cache_free(ext2_bmap_cache_t *c)
{
	for (int i = 0; i < EXT2_BMAP_LEVELS; i++)
		if (c->buf[i] != NULL)       // kfree(NULL) PANICS in os64 — guard it
		{
			kfree(c->buf[i]);
			c->buf[i] = NULL;
		}
}

// One entry out of one pointer block, through the cursor's slot for `level`.
// Uncached callers use the single-entry path.
static uint32_t ext2_indirect_entry_at(vfs_filesystem_t *fs, ext2_fs_t *e,
                                       ext2_bmap_cache_t *c, int level,
                                       uint32_t ind_block, uint32_t idx)
{
	if (ind_block == 0)
		return 0;   // a hole in the map is a hole in the file
	if (idx >= e->ptrs_per_block)
		return 0;

	if (c == NULL)
		return ext2_indirect_entry(fs, e, ind_block, idx);

	// LAZY, and the laziness is the point: a read that never leaves the 12
	// direct blocks reaches this function zero times and must not pay for
	// buffers nobody will look at. A level's buffer is born the first time
	// that level is actually walked — so a small file costs exactly what it
	// did before this cursor existed, and a deep one pays three allocations
	// for the whole read instead of two per block.
	if (c->buf[level] == NULL)
	{
		c->buf[level]  = kmalloc(e->block_size);
		c->held[level] = 0;
		if (c->buf[level] == NULL)
		{
			c->failed = true;
			return 0;
		}
	}

	if (c->held[level] != ind_block)
	{
		// Invalidate BEFORE the read: a failed read must not leave the slot
		// claiming to hold a block whose contents are now anybody's guess.
		c->held[level] = 0;
		if (ext2_read_fs_block(fs, e, ind_block, c->buf[level]) != 0)
		{
			c->failed = true;
			return 0;
		}
		c->held[level] = ind_block;
	}

	return ((uint32_t *)c->buf[level])[idx];
}

// The block map: file-relative block index -> on-disk block number (0 = hole,
// which reads as zeros). This walk — 12 direct, then one, two, three levels
// of indirection — IS the classic UNIX inode, unchanged since the 70s.
// (Its allocating twin, ext2_bmap_alloc, lives in ext2_write.c.)
//
// Pass a cursor when the caller needs to distinguish holes from errors.
uint32_t ext2_bmap_cached(vfs_filesystem_t *fs, ext2_fs_t *e,
                          const ext2_inode_t *ino, uint32_t fblock,
                          ext2_bmap_cache_t *c)
{
	uint32_t ppb = e->ptrs_per_block;

	if (fblock < EXT2_NDIR_BLOCKS)
		return ino->i_block[fblock];
	fblock -= EXT2_NDIR_BLOCKS;

	// Level 0 is whichever pointer block the inode names directly, level 1
	// what that one names, and so on. A sequential read holds level 0 for the
	// whole indirect region and turns level 1 over once every ppb blocks.
	if (fblock < ppb)
		return ext2_indirect_entry_at(fs, e, c, 0,
		                              ino->i_block[EXT2_IND_BLOCK], fblock);
	fblock -= ppb;

	if (fblock < (uint64_t)ppb * ppb)
	{
		uint32_t l1 = ext2_indirect_entry_at(fs, e, c, 0,
		                                     ino->i_block[EXT2_DIND_BLOCK],
		                                     fblock / ppb);
		return ext2_indirect_entry_at(fs, e, c, 1, l1, fblock % ppb);
	}
	fblock -= ppb * ppb;

	// Triple indirection: 10 more lines to never think about file size again
	// (at 1KB blocks this reaches ~16GB; at 4KB, ~4TB).
	uint32_t l1 = ext2_indirect_entry_at(fs, e, c, 0,
	                                     ino->i_block[EXT2_TIND_BLOCK],
	                                     fblock / (ppb * ppb));
	uint32_t l2 = ext2_indirect_entry_at(fs, e, c, 1, l1, (fblock / ppb) % ppb);
	return ext2_indirect_entry_at(fs, e, c, 2, l2, fblock % ppb);
}

uint32_t ext2_bmap(vfs_filesystem_t *fs, ext2_fs_t *e,
                   const ext2_inode_t *ino, uint32_t fblock)
{
	return ext2_bmap_cached(fs, e, ino, fblock, NULL);
}

// ── Path resolution ─────────────────────────────────────────────────────────

// Find `name` (of length `len`) in the directory `dir_ino` describes.
// A successful miss yields inode zero. Linear scan of the directory's
// data blocks — dir_index (hash trees) is a COMPAT feature layered over this
// exact format, so linear works on any ext2 (we also pin ^dir_index on the
// test image to keep the layout at its canonical simplest).
bool ext2_dir_lookup(vfs_filesystem_t *fs, ext2_fs_t *e,
                       const ext2_inode_t *dir_ino,
                       const char *name, uint32_t len, uint32_t *ino)
{
	uint32_t found = 0;
	uint8_t *buf = kmalloc(e->block_size);
	if (!buf) return false;
	ext2_bmap_cache_t cursor;
	ext2_bmap_cache_init(&cursor);
	bool ok = false;
	uint32_t dir_size = dir_ino->i_size;
	for (uint64_t off = 0; off < dir_size && !found; off += e->block_size)
	{
		uint32_t disk_block = ext2_bmap_cached(fs, e, dir_ino, off / e->block_size, &cursor);
		if (cursor.failed) goto out;
		if (disk_block == 0)
			continue;   // hole in a directory: legal, just empty
		if (ext2_read_fs_block(fs, e, disk_block, buf) != 0)
			goto out;

		uint32_t pos = 0;
		while (pos < e->block_size)
		{
			if (e->block_size - pos < 8) goto out;
			ext2_dir_entry_2_t *de = (ext2_dir_entry_2_t *)(buf + pos);
			if (de->rec_len < 8 || de->rec_len % 4 || de->rec_len > e->block_size - pos ||
			    de->name_len > de->rec_len - 8)
				goto out;
			if (de->inode != 0 && de->name_len == len &&
			    memcmp(de->name, name, len) == 0)
			{
				found = de->inode;
				break;
			}
			pos += de->rec_len;
		}
	}
	*ino = found;
	ok = true;
out:
	ext2_bmap_cache_free(&cursor);
	kfree(buf);
	return ok;
}

uint32_t ext2_dir_find(vfs_filesystem_t *fs, ext2_fs_t *e,
                       const ext2_inode_t *dir_ino,
                       const char *name, uint32_t len)
{
	uint32_t ino;
	return ext2_dir_lookup(fs, e, dir_ino, name, len, &ino) ? ino : 0;
}

// Walk an absolute path from the root inode (2 — inode numbering starts at
// 1 and the root is famously #2, #1 being the bad-blocks inode). Fills *out
// with the final inode; returns its number or 0.
uint32_t ext2_resolve_path(vfs_filesystem_t *fs, ext2_fs_t *e,
                           const char *path, ext2_inode_t *out)
{
	uint32_t ino = EXT2_ROOT_INO;
	if (ext2_read_inode(fs, e, ino, out) != 0)
		return 0;

	const char *p = path;
	while (*p == '/')
		p++;

	while (*p != '\0')
	{
		// Every intermediate step must be a directory to descend into it.
		if ((out->i_mode & EXT2_S_IFMT) != EXT2_S_IFDIR)
			return 0;

		const char *start = p;
		while (*p != '\0' && *p != '/')
			p++;
		uint32_t len = (uint32_t)(p - start);
		while (*p == '/')
			p++;
		if (len == 0)
			continue;

		ino = ext2_dir_find(fs, e, out, start, len);
		if (ino == 0)
			return 0;   // no such component
		if (ext2_read_inode(fs, e, ino, out) != 0)
			return 0;
	}
	return ino;
}

// ── The open-inode refcount table ───────────────────────────────────────────
// The open-inode lifetime contract (ext2_internal.h). Every open on either
// op table registers here, so namespace mutation sees read-only and writable
// handles alike. The lock is held for a 64-slot scan and nothing else.

bool ext2_openref_register(ext2_fs_t *e, uint32_t ino)
{
	uint64_t flags = spinlock_acquire_irqsave(&e->open_lock);
	int free_slot = -1;
	for (int i = 0; i < EXT2_OPEN_TABLE_SLOTS; i++)
	{
		if (e->open_refs[i].ino == ino)
		{
			if (e->open_refs[i].lease_parent)
			{
				spinlock_release_irqrestore(&e->open_lock, flags);
				return false;
			}
			e->open_refs[i].count++;
			spinlock_release_irqrestore(&e->open_lock, flags);
			return true;
		}
		if (e->open_refs[i].ino == 0 && e->open_refs[i].count == 0 && free_slot < 0)
			free_slot = i;
	}
	if (free_slot < 0)
	{
		// Table full: the open FAILS rather than existing invisibly to rm.
		// 64 distinct open inodes on one mount means something is leaking
		// handles anyway — say so where the leak's author will look.
		spinlock_release_irqrestore(&e->open_lock, flags);
		printd(DEBUG_VFS, "ext2: open-inode table full (%u slots) — refusing open of inode %u\n",
		       EXT2_OPEN_TABLE_SLOTS, ino);
		return false;
	}
	e->open_refs[free_slot].ino = ino;
	e->open_refs[free_slot].count = 1;
	spinlock_release_irqrestore(&e->open_lock, flags);
	return true;
}

int ext2_openref_reserve(ext2_fs_t *e)
{
	uint64_t flags = spinlock_acquire_irqsave(&e->open_lock);
	for (int i = 0; i < EXT2_OPEN_TABLE_SLOTS; i++)
	{
		if (e->open_refs[i].ino == 0 && e->open_refs[i].count == 0)
		{
			// An inode number is not known yet. count distinguishes this owned
			// reservation from a free zeroed slot without inventing an inode
			// sentinel that could collide with a legal 32-bit ext2 inode.
			e->open_refs[i].count = 1;
			spinlock_release_irqrestore(&e->open_lock, flags);
			return i;
		}
	}
	spinlock_release_irqrestore(&e->open_lock, flags);
	printd(DEBUG_VFS, "ext2: open-inode table full (%u slots) — refusing exclusive create\n",
	       EXT2_OPEN_TABLE_SLOTS);
	return -1;
}

bool ext2_openref_commit(ext2_fs_t *e, int slot, uint32_t ino)
{
	if (slot < 0 || slot >= EXT2_OPEN_TABLE_SLOTS || ino == 0)
		return false;

	uint64_t flags = spinlock_acquire_irqsave(&e->open_lock);
	bool reserved = e->open_refs[slot].ino == 0 && e->open_refs[slot].count == 1;
	if (reserved)
		e->open_refs[slot].ino = ino;
	spinlock_release_irqrestore(&e->open_lock, flags);
	return reserved;
}

void ext2_openref_cancel(ext2_fs_t *e, int slot)
{
	if (slot < 0 || slot >= EXT2_OPEN_TABLE_SLOTS)
		return;

	uint64_t flags = spinlock_acquire_irqsave(&e->open_lock);
	if (e->open_refs[slot].ino == 0 && e->open_refs[slot].count == 1)
		e->open_refs[slot].count = 0;
	spinlock_release_irqrestore(&e->open_lock, flags);
}

// Returns TRUE when this was the LAST handle on the inode — the caller's cue
// to check the orphan chain. Deliberately reports rather than acts: reaping
// needs write_lock, and taking write_lock under open_lock would invert the
// order every other path in the driver uses. The caller does the reap after
// this returns and the lock is gone.
bool ext2_openref_unregister(ext2_fs_t *e, uint32_t ino)
{
	bool last = false;
	uint64_t flags = spinlock_acquire_irqsave(&e->open_lock);
	for (int i = 0; i < EXT2_OPEN_TABLE_SLOTS; i++)
	{
		if (e->open_refs[i].ino == ino)
		{
			if (--e->open_refs[i].count == 0)
			{
				e->open_refs[i].ino = 0;
				e->open_refs[i].lease_parent = 0;
				last = true;
			}
			break;
		}
	}
	spinlock_release_irqrestore(&e->open_lock, flags);
	return last;
}

uint32_t ext2_openref_count(ext2_fs_t *e, uint32_t ino)
{
	uint64_t flags = spinlock_acquire_irqsave(&e->open_lock);
	uint32_t count = 0;
	for (int i = 0; i < EXT2_OPEN_TABLE_SLOTS; i++)
	{
		if (e->open_refs[i].ino == ino)
		{
			count = e->open_refs[i].count;
			break;
		}
	}
	spinlock_release_irqrestore(&e->open_lock, flags);
	return count;
}

// ── File operations ─────────────────────────────────────────────────────────

// Build a file handle for an inode the caller has already counted open.
// Existing-file opens and exclusive creation share this final shape.
void ext2_open_handle_init(vfs_file_t **out, vfs_file_t *file,
                           ext2_handle_t *h, const char *path,
                           vfs_filesystem_t *vfs_fs, uint32_t ino,
                           const ext2_inode_t *inode, bool leased)
{
	h->leased = leased;
	h->inode = *inode;
	h->ino = ino;
	h->pos = 0;
	h->size = ext2_regular_file_size(inode);
	h->blockbuf = NULL;
	h->blockbuf_index = (uint32_t)~0u;

	file->handle = h;
	file->f_path = (char *)path;   // same contract as FAT: caller's pointer,
	                              // caller's lifetime problem
	// The inode number IS ext2's file identity (vfs.h f_ident). The openref
	// already registered by the caller pins it until this handle closes.
	file->f_ident = ino;
	file->fops = vfs_fs->fops;
	file->owner = vfs_fs;

	vfs_openfile_register(file);
	*out = file;
}

// Pin the object found by the lookup before rm or rename can recycle it.
static uint32_t ext2_lookup_and_pin(vfs_filesystem_t *fs, ext2_fs_t *e,
                                    const char *path, uint32_t kind, ext2_inode_t *node)
{
	uint64_t flags = spinlock_acquire_irqsave(&e->write_lock);
	uint32_t ino = ext2_resolve_path(fs, e, path, node);
	if (ino && ((node->i_mode & EXT2_S_IFMT) != kind || !ext2_openref_register(e, ino)))
		ino = 0;
	spinlock_release_irqrestore(&e->write_lock, flags);
	return ino;
}

int ext2_open_existing(vfs_file_t **vfs_file, const char *path,
                       vfs_filesystem_t *vfs_fs)
{
	ext2_fs_t *e = (ext2_fs_t *)vfs_fs->fs_specific;

	ext2_handle_t *h = kmalloc(sizeof(ext2_handle_t));
	*vfs_file = kmalloc(sizeof(vfs_file_t));
	if (h == NULL || *vfs_file == NULL)
	{
		if (h) kfree(h);
		if (*vfs_file) kfree(*vfs_file);
		*vfs_file = NULL;
		return -1;
	}

	ext2_inode_t node;
	uint32_t ino = ext2_lookup_and_pin(vfs_fs, e, path, EXT2_S_IFREG, &node);
	if (ino == 0)
	{
		kfree(h);
		kfree(*vfs_file);
		*vfs_file = NULL;
		return -1;
	}

	ext2_open_handle_init(vfs_file, *vfs_file, h, path, vfs_fs, ino, &node, false);
	return 0;
}

static int ext2_open(vfs_file_t **vfs_file, const char *path, const char *mode,
                     vfs_filesystem_t *vfs_fs)
{
	// THE READ-ONLY TABLE's open: "r" is the entire mode vocabulary. Refusing
	// "w"/"a"/"c"/"x" here — loudly, at open — beats writes that silently go
	// nowhere.
	if (mode == NULL || mode[0] != 'r' || mode[1] != '\0')
		return -1;
	return ext2_open_existing(vfs_file, path, vfs_fs);
}

static int ext2_read_body(vfs_file_t *vfs_file, void *buffer, size_t size)
{
	ext2_handle_t *h = (ext2_handle_t *)vfs_file->handle;
	vfs_filesystem_t *fs = (vfs_filesystem_t *)vfs_file->owner;
	ext2_fs_t *e = (ext2_fs_t *)fs->fs_specific;

	if (h->pos >= h->size)
		return 0;   // end of file — 0, exactly like every other read in os64
	if (size > h->size - h->pos)
		size = h->size - h->pos;

	uint8_t *scratch = kmalloc(e->block_size);
	if (scratch == NULL)
		return -1;

	// THE HOT LOOP'S CURSOR (ext2_internal.h has the measurement). Allocated
	// ONCE per read call, not once per block-map lookup — which is the whole
	// point: a 1MB read is a thousand blocks, and this turns ~2,000
	// allocate-read-free round trips into three allocations and a handful of
	// pointer-block reads.
	ext2_bmap_cache_t bmc;
	ext2_bmap_cache_init(&bmc);   // buffers appear only if the walk needs them

	size_t done = 0;
	while (done < size)
	{
		uint32_t fblock   = (uint32_t)(h->pos / e->block_size);
		uint32_t in_block = (uint32_t)(h->pos % e->block_size);
		size_t   chunk    = e->block_size - in_block;
		if (chunk > size - done)
			chunk = size - done;

		uint32_t disk_block = ext2_bmap_cached(fs, e, &h->inode, fblock, &bmc);
		if (bmc.failed)
		{
			ext2_bmap_cache_free(&bmc);
			kfree(scratch);
			return -1;
		}
		if (disk_block == 0)
		{
			// A hole: unwritten space inside the file's extent reads as
			// zeros. (Sparse files fall out of the block map for free.)
			memset((uint8_t *)buffer + done, 0, chunk);
		}
		else
		{
			if (ext2_read_fs_block(fs, e, disk_block, scratch) != 0)
			{
				ext2_bmap_cache_free(&bmc);
				kfree(scratch);
				return done ? (int)done : -1;
			}
			memcpy((uint8_t *)buffer + done, scratch + in_block, chunk);
		}
		done += chunk;
		h->pos += chunk;
	}
	ext2_bmap_cache_free(&bmc);
	kfree(scratch);
	return (int)done;
}

static int ext2_read(vfs_file_t *file, void *buffer, size_t size)
{
	ext2_handle_t *h = file->handle;
	if (!h->leased) return ext2_read_body(file, buffer, size);
	vfs_filesystem_t *fs = file->owner;
	ext2_fs_t *e = fs->fs_specific;
	uint64_t flags = spinlock_acquire_irqsave(&e->write_lock);
	int rc = ext2_read_body(file, buffer, size);
	spinlock_release_irqrestore(&e->write_lock, flags);
	return rc;
}

static int ext2_seek_body(vfs_file_t *vfs_file, long offset, int whence)
{
	ext2_handle_t *h = (ext2_handle_t *)vfs_file->handle;
	int64_t base;

	switch (whence)
	{
		case SEEK_SET: base = 0; break;
		case SEEK_CUR:
			if (h->pos > INT64_MAX) return -1;
			base = (int64_t)h->pos;
			break;
		case SEEK_END:
			if (h->size > INT64_MAX) return -1;
			base = (int64_t)h->size;
			break;
		default: return -1;
	}
	if ((offset > 0 && base > INT64_MAX - offset) ||
	    (offset < 0 && base < INT64_MIN - offset))
		return -1;
	int64_t target = base + offset;
	if (target < 0)
		return -1;
	h->pos = (uint64_t)target;   // past-end is legal; reads there return 0
	return 0;
}

static int ext2_seek(vfs_file_t *file, long offset, int whence)
{
	ext2_handle_t *h = file->handle;
	if (!h->leased) return ext2_seek_body(file, offset, whence);
	vfs_filesystem_t *fs = file->owner;
	ext2_fs_t *e = fs->fs_specific;
	uint64_t flags = spinlock_acquire_irqsave(&e->write_lock);
	int rc = ext2_seek_body(file, offset, whence);
	spinlock_release_irqrestore(&e->write_lock, flags);
	return rc;
}

static int64_t ext2_tell(vfs_file_t *vfs_file)
{
	uint64_t position = ((ext2_handle_t *)vfs_file->handle)->pos;
	return position <= INT64_MAX ? (int64_t)position : -1;
}

static int ext2_close(vfs_file_t *vfs_file)
{
	ext2_handle_t *h = (ext2_handle_t *)vfs_file->handle;
	vfs_filesystem_t *fs = (vfs_filesystem_t *)vfs_file->owner;
	// MARKED, not unlinked: sync-all must never walk onto a dying file, and
	// unmount's busy count must still see it — everything below this line
	// touches `fs`, and unmount frees `fs` (vfs.h, the `closing` contract).
	vfs_openfile_mark_closing(vfs_file);
	ext2_fs_t *e = (ext2_fs_t *)fs->fs_specific;
	uint32_t closing_ino = h->ino;
	// Keep namespace mutation out until this close has finished using the
	// inode number. Once the count reaches zero, rm can free and reuse it.
	uint64_t flags = spinlock_acquire_irqsave(&e->write_lock);
	if (ext2_openref_unregister(e, closing_ino))
		ext2_orphan_reap_if_pending(fs, e, closing_ino);
	spinlock_release_irqrestore(&e->write_lock, flags);
	// Done with `fs` — off the registry now, so an unmount waiting on this
	// file may proceed. Nothing below touches the filesystem.
	vfs_openfile_unregister(vfs_file);
	if (h->blockbuf != NULL)
		kfree(h->blockbuf);
	kfree(h);
	kfree(vfs_file);
	return 0;
}

// ── Directory operations ────────────────────────────────────────────────────

static int ext2_open_dir(vfs_directory_t **vfs_dir, const char *path,
                         vfs_filesystem_t *vfs_fs)
{
	ext2_fs_t *e = (ext2_fs_t *)vfs_fs->fs_specific;

	ext2_handle_t *h = kmalloc(sizeof(ext2_handle_t));
	*vfs_dir = kmalloc(sizeof(vfs_directory_t));
	uint8_t *bb = kmalloc(e->block_size);
	if (h == NULL || *vfs_dir == NULL || bb == NULL)
	{
		if (h) kfree(h);
		if (*vfs_dir) kfree(*vfs_dir);
		if (bb) kfree(bb);
		*vfs_dir = NULL;
		return -1;
	}

	uint32_t ino = ext2_lookup_and_pin(vfs_fs, e, path, EXT2_S_IFDIR, &h->inode);
	if (ino == 0)
	{
		kfree(h);
		kfree(*vfs_dir);
		kfree(bb);
		*vfs_dir = NULL;
		return -1;
	}

	h->ino = ino;
	h->pos = 0;
	h->size = h->inode.i_size;
	h->blockbuf = bb;
	h->blockbuf_index = (uint32_t)~0u;

	(*vfs_dir)->handle = h;
	(*vfs_dir)->f_path = (char *)path;
	(*vfs_dir)->dops = vfs_fs->dops;
	(*vfs_dir)->owner = vfs_fs;
	return 0;
}

// The fs-neutral dirent contract (vfs.h): 1 = entry, 0 = end, <0 = error.
// "." and ".." are deliberately NOT delivered — they're navigation artifacts,
// not directory content, and Plan 9's readdir dropped them thirty years ago
// with no regrets. An os64 ls never needs to special-case them away.
static int ext2_read_dir(vfs_directory_t *vfs_dir, os64_dirent_t *entry)
{
	ext2_handle_t *h = (ext2_handle_t *)vfs_dir->handle;
	vfs_filesystem_t *fs = (vfs_filesystem_t *)vfs_dir->owner;
	ext2_fs_t *e = (ext2_fs_t *)fs->fs_specific;

	while (h->pos < h->size)
	{
		uint32_t fblock   = (uint32_t)(h->pos / e->block_size);
		uint32_t in_block = (uint32_t)(h->pos % e->block_size);

		if (h->blockbuf_index != fblock)
		{
			uint32_t disk_block = ext2_bmap(fs, e, &h->inode, fblock);
			if (disk_block == 0)
			{
				// Hole in a directory: skip the whole block.
				h->pos = (uint64_t)(fblock + 1) * e->block_size;
				continue;
			}
			if (ext2_read_fs_block(fs, e, disk_block, h->blockbuf) != 0)
				return -1;
			h->blockbuf_index = fblock;
		}

		ext2_dir_entry_2_t *de = (ext2_dir_entry_2_t *)(h->blockbuf + in_block);
		if (de->rec_len == 0)
			return -1;   // corrupt: refuse to spin
		h->pos += de->rec_len;

		if (de->inode == 0)
			continue;   // deleted entry, space not yet reclaimed
		if (de->name_len == 1 && de->name[0] == '.')
			continue;
		if (de->name_len == 2 && de->name[0] == '.' && de->name[1] == '.')
			continue;

		uint32_t nlen = de->name_len;
		if (nlen > OS64_DIRENT_NAME_MAX)
			nlen = OS64_DIRENT_NAME_MAX;
		memcpy(entry->name, de->name, nlen);
		entry->name[nlen] = '\0';

		// The dirent's file_type byte is authoritative when the FILETYPE
		// feature is on, but we read the child inode anyway — the contract
		// promises SIZE, and only the inode knows it. The mode also gives us
		// dir-ness without trusting the feature flag. One extra block read
		// per entry; the block cache will erase it later.
		ext2_inode_t child;
		if (ext2_read_inode(fs, e, de->inode, &child) != 0)
			return -1;
		bool is_dir = (child.i_mode & EXT2_S_IFMT) == EXT2_S_IFDIR;
		entry->flags = is_dir ? OS64_DE_DIR : 0;
		entry->size  = is_dir ? 0 : child.i_size;
		// ext2 stores epoch seconds natively — the one filesystem where the
		// dirent's mtime contract is a straight copy, directories included.
		entry->mtime = child.i_mtime;
		return 1;
	}
	return 0;   // end of directory — and it stays that way
}

static int ext2_close_dir(vfs_directory_t *vfs_dir)
{
	ext2_handle_t *h = (ext2_handle_t *)vfs_dir->handle;
	vfs_filesystem_t *fs = (vfs_filesystem_t *)vfs_dir->owner;
	ext2_openref_unregister((ext2_fs_t *)fs->fs_specific, h->ino);
	if (h->blockbuf != NULL)
		kfree(h->blockbuf);
	kfree(h);
	kfree(vfs_dir);
	return 0;
}

// stat is readdir for exactly one name (dops->stat in vfs.h): resolve the
// path to its inode and translate to the fs-neutral dirent — same vocabulary
// ext2_read_dir speaks, sourced by path resolution instead of iteration.
static int ext2_stat(const char *path, os64_dirent_t *entry, vfs_filesystem_t *vfs_fs)
{
	ext2_fs_t *e = (ext2_fs_t *)vfs_fs->fs_specific;

	ext2_handle_t probe;
	uint32_t ino = ext2_resolve_path(vfs_fs, e, path, &probe.inode);
	if (ino == 0)
		return -1;

	// The name is the path's last component ("/dir1/deep.txt" → "deep.txt");
	// the root's own name is "/" (it has no parent entry to be named by —
	// the same truth fat_stat synthesizes for). Paths arrive canonical, so
	// no trailing slashes to fend off.
	if (path[0] == '/' && path[1] == '\0')
	{
		entry->name[0] = '/';
		entry->name[1] = '\0';
	}
	else
	{
		const char *name = path;
		for (const char *p = path; *p != '\0'; p++)
			if (*p == '/' && p[1] != '\0')
				name = p + 1;
		size_t n = 0;
		while (name[n] != '\0' && n < OS64_DIRENT_NAME_MAX)
		{
			entry->name[n] = name[n];
			n++;
		}
		entry->name[n] = '\0';
	}

	bool is_dir = (probe.inode.i_mode & EXT2_S_IFMT) == EXT2_S_IFDIR;
	entry->size = is_dir ? 0 : probe.inode.i_size;
	entry->flags = is_dir ? OS64_DE_DIR : 0;
	entry->mtime = probe.inode.i_mtime;   // native epoch seconds, straight copy
	return 0;
}

// ── Mount-time initialization ───────────────────────────────────────────────

int ext2_initialize_filesystem(vfs_filesystem_t *fs)
{
	// The superblock lives at byte 1024 regardless of block size — read its
	// two sectors directly; everything block-sized comes after we know what
	// "block-sized" means.
	uint8_t *raw = kmalloc(1024);
	ext2_fs_t *e = kmalloc(sizeof(ext2_fs_t));
	if (raw == NULL || e == NULL)
	{
		if (raw) kfree(raw);
		if (e) kfree(e);
		return -1;
	}

	uint64_t part_start = fs->block_device_info->block_device->partition_table
	                          ->parts[fs->partNumber]->partStartSector;
	if (fs->bops->read(fs->block_device_info, part_start + 2, raw, 2) != 0)
	{
		kfree(raw); kfree(e);
		return -1;
	}
	memcpy(&e->sb, raw, sizeof(ext2_super_block_t) < 1024 ? sizeof(ext2_super_block_t) : 1024);
	kfree(raw);

	if (e->sb.s_magic != EXT2_SUPER_MAGIC)
	{
		printd(DEBUG_VFS, "ext2: bad magic 0x%04x (want 0x%04x)\n",
		       e->sb.s_magic, EXT2_SUPER_MAGIC);
		kfree(e);
		return -1;
	}

	// Refuse INCOMPAT features we don't implement — the superblock's own
	// documentation orders exactly this. FILETYPE only changes dirent layout
	// we already handle, so it passes; anything else would be misparsed.
	uint32_t incompat = (e->sb.s_rev_level >= EXT2_DYNAMIC_REV)
	                        ? e->sb.s_feature_incompat : 0;
	if (incompat & ~(uint32_t)EXT2_FEATURE_INCOMPAT_FILETYPE)
	{
		printd(DEBUG_VFS, "ext2: unsupported incompat features 0x%08x — refusing to mount\n",
		       incompat);
		kfree(e);
		return -1;
	}

	// RO_COMPAT is the gentler tier: safe to READ regardless, but a WRITER
	// that doesn't understand a bit must not write. Reads always proceed;
	// unknown bits strip the write slots from THIS MOUNT's op tables (they
	// are per-mount copies — kRegisterFilesystem clones them — so nulling
	// here is exactly the NULL-slot-means-refusal doctrine, applied at mount
	// time). The two bits we do support, and why they're safe, are documented
	// at EXT2_SUPPORTED_RO_COMPAT in ext2_internal.h.
	uint32_t ro_compat = (e->sb.s_rev_level >= EXT2_DYNAMIC_REV)
	                         ? e->sb.s_feature_ro_compat : 0;
	e->forced_ro = (ro_compat & ~(uint32_t)EXT2_SUPPORTED_RO_COMPAT) != 0;
	if (e->forced_ro && fs->fops != NULL && fs->fops->write != NULL)
	{
		fs->read_only = true;
		printd(DEBUG_VFS, "ext2: unknown ro_compat features 0x%08x — mounting READ-ONLY (writes stripped)\n",
		       ro_compat);
		fs->fops->write   = NULL;
		fs->fops->truncate = NULL;
		fs->fops->sync    = NULL;
		fs->fops->rm      = NULL;
		fs->fops->rename  = NULL;
		fs->fops->fputs   = NULL;
		fs->fops->fprintf = NULL;
		if (fs->dops != NULL)
			fs->dops->mkdir = NULL;
	}

	e->block_size        = EXT2_MIN_BLOCK_SIZE << e->sb.s_log_block_size;
	e->sectors_per_block = e->block_size / DISK_SECTOR_SIZE;
	e->ptrs_per_block    = e->block_size / sizeof(uint32_t);
	e->inode_size        = (e->sb.s_rev_level >= EXT2_DYNAMIC_REV)
	                           ? e->sb.s_inode_size : EXT2_GOOD_OLD_INODE_SIZE;
	e->groups_count      = (e->sb.s_blocks_count + e->sb.s_blocks_per_group - 1)
	                           / e->sb.s_blocks_per_group;

	// The group descriptor table starts in the block AFTER the superblock's
	// block: block 2 at 1KB block size (where the superblock owns block 1),
	// block 1 at larger sizes (where it shares block 0). s_first_data_block
	// encodes exactly this (1 or 0), so first_data_block + 1 is always right.
	uint32_t table_blocks = (e->groups_count * sizeof(ext2_group_desc_t)
	                         + e->block_size - 1) / e->block_size;
	e->groups = kmalloc(table_blocks * e->block_size);
	if (e->groups == NULL)
	{
		kfree(e);
		return -1;
	}
	for (uint32_t b = 0; b < table_blocks; b++)
	{
		if (ext2_read_fs_block(fs, e, e->sb.s_first_data_block + 1 + b,
		                       (uint8_t *)e->groups + b * e->block_size) != 0)
		{
			kfree(e->groups); kfree(e);
			return -1;
		}
	}

	// The write-path scratch pool (doctrine in ext2_internal.h): allocated
	// once here, handed out LIFO under write_lock forever after. Allocated
	// even for read-only mounts — 8KB of insurance beats a NULL surprise if
	// a mount is ever flipped writable in place.
	for (size_t i = 0; i < sizeof(e->wr_scratch) / sizeof(e->wr_scratch[0]); i++)
	{
		e->wr_scratch[i] = kmalloc(e->block_size);
		if (e->wr_scratch[i] == NULL)
		{
			for (size_t j = 0; j < i; j++)
				kfree(e->wr_scratch[j]);
			kfree(e->groups);
			kfree(e);
			return -1;
		}
	}
	e->wr_scratch_used = 0;

	fs->fs_specific = e;
	fs->blockSize = (int)e->block_size;

	printd(DEBUG_VFS, "ext2: mounted %s — %u blocks of %u bytes, %u inodes (%u bytes each), %u group(s)\n",
	       (fs->fops != NULL && fs->fops->write != NULL) ? "read-write" : "read-only",
	       e->sb.s_blocks_count, e->block_size, e->sb.s_inodes_count,
	       e->inode_size, e->groups_count);

	return 0;
}

// fops->mounted — see the contract in vfs.h. Everything ext2 does at mount
// time that WRITES lives here, which today is exactly one thing: reclaim the
// inodes the previous mount was still holding open when it died.
//
// It sits here rather than at the bottom of initialize (where it was first
// written, and where it panicked the stray-write tripwire on its first boot)
// because until kRegisterFilesystem claims the mount table entry, the block
// layer does not consider this partition mounted — and it is right not to.
static int ext2_mounted(vfs_filesystem_t *fs)
{
	ext2_fs_t *e = (ext2_fs_t *)fs->fs_specific;
	if (e == NULL)
		return -1;
	// Nothing can hold a handle yet — no path routed here until a moment
	// ago — so every orphan the chain names is certainly unreachable.
	ext2_orphan_replay(fs, e);
	return 0;
}

// ── Free-space accessors (ext2_vfs.h) ───────────────────────────────────────
// The guard is not defensive clutter: these take a vfs_filesystem_t, and the
// caller may well be holding a FAT mount (the test suite iterates mounts).
// fs_specific means something different to every driver, so "is this one
// ours?" has to be answered before it is dereferenced — and the honest
// answer for someone else's mount is a refusal (zero from a counter, -1
// from a lookup), not a fault.
static bool ext2_mount_is_ours(vfs_filesystem_t *fs)
{
	return fs != NULL && fs->fs_specific != NULL && fs->fops != NULL &&
	       (fs->fops->open == ext2_fops.open || fs->fops->open == ext2_rw_fops.open);
}

uint32_t ext2_free_inodes(vfs_filesystem_t *fs)
{
	if (!ext2_mount_is_ours(fs))
		return 0;
	return ((ext2_fs_t *)fs->fs_specific)->sb.s_free_inodes_count;
}

uint32_t ext2_free_blocks(vfs_filesystem_t *fs)
{
	if (!ext2_mount_is_ours(fs))
		return 0;
	return ((ext2_fs_t *)fs->fs_specific)->sb.s_free_blocks_count;
}

uint32_t ext2_group_free_blocks(vfs_filesystem_t *fs, uint32_t group)
{
	if (!ext2_mount_is_ours(fs))
		return 0;
	ext2_fs_t *e = (ext2_fs_t *)fs->fs_specific;
	if (group >= e->groups_count)
		return 0;
	return e->groups[group].bg_free_blocks_count;
}

// Read without write_lock, like the counters above: the caller asks about a
// file nobody else is writing, and a racing writer would only make the answer
// describe a moment ago.
int ext2_file_block_groups(vfs_filesystem_t *fs, const char *path,
                           uint32_t *groups, uint32_t count)
{
	if (!ext2_mount_is_ours(fs) || path == NULL || groups == NULL)
		return -1;
	ext2_fs_t *e = (ext2_fs_t *)fs->fs_specific;
	ext2_inode_t node;
	if (ext2_resolve_path(fs, e, path, &node) == 0)
		return -1;
	for (uint32_t i = 0; i < count; i++)
	{
		uint32_t block = ext2_bmap(fs, e, &node, i);
		// Block 0 is a hole whatever s_first_data_block says: on a 4 KiB
		// filesystem it would otherwise read as group 0.
		groups[i] = (block == 0 || block < e->sb.s_first_data_block ||
		             block >= e->sb.s_blocks_count)
		                ? UINT32_MAX
		                : (block - e->sb.s_first_data_block) / e->sb.s_blocks_per_group;
	}
	return 0;
}

// ── The op tables (the READ-ONLY pair) ──────────────────────────────────────
// Write-shaped slots are deliberately NULL: a NULL here is refused cleanly at
// the syscall layer (the NULL-slot doctrine), so a mount registered with THIS
// pair cannot write no matter what code exists elsewhere. HISTORY: the ROOT
// mounted this pair from 2026-07-19 (the day the OS got off FAT) until
// 2026-08-07, when writable root was ratified after the write driver's
// shakedown on secondary mounts — every ext2 mount now gets the superset
// pair ext2_rw_fops/ext2_rw_dops (ext2_write.c). This pair REMAINS the
// forced_ro fallback (ro_compat features beyond us strip mounts back to it)
// and the honest vocabulary for any future mount that must not write. The
// stray-write tripwire (block_device.c) consults the per-mount copy of
// exactly these slots, so a read-only claim is enforced at the disk too.
// df's numbers, from the cached superblock — no disk I/O. The free count
// mutates under write_lock and is read here without it: a uint32 load is
// atomic on x86-64, and a df racing a write deserves whichever side of the
// write it lands on (the number describes a moving disk either way).
static int ext2_space(vfs_filesystem_t *fs, uint64_t *total_bytes, uint64_t *free_bytes)
{
	ext2_fs_t *e = (ext2_fs_t *)fs->fs_specific;
	if (e == NULL)
		return -1;
	if (total_bytes)
		*total_bytes = (uint64_t)e->sb.s_blocks_count * e->block_size;
	if (free_bytes)
		*free_bytes = (uint64_t)e->sb.s_free_blocks_count * e->block_size;
	return 0;
}

// The undoing of ext2_initialize_filesystem, for unmount: give back what the
// mount allocated. Runs only after vfs_unmount's busy checks — no open file
// or directory can still reach this context, so freeing under nobody's lock
// is sound. The scratch pool exists only on mounts that got the write tables.
static int ext2_uninitialize(vfs_filesystem_t *fs)
{
	ext2_fs_t *e = (ext2_fs_t *)fs->fs_specific;
	if (e == NULL)
		return 0;
	for (size_t i = 0; i < sizeof(e->wr_scratch) / sizeof(e->wr_scratch[0]); i++)
		if (e->wr_scratch[i] != NULL)
			kfree(e->wr_scratch[i]);
	if (e->groups != NULL)
		kfree(e->groups);
	kfree(e);
	fs->fs_specific = NULL;   // a dangling context pointer is a re-mount trap
	return 0;
}

vfs_file_operations_t ext2_fops = {
	.initialize = ext2_initialize_filesystem,
	.uninitialize = ext2_uninitialize,
	.space = ext2_space,
	// Present on the READ-ONLY table too, on purpose: a read-only mount
	// cannot reclaim an orphan, but it can still SAY there is one to reclaim,
	// and a silent leak is the failure this whole mechanism exists to avoid.
	// (The RW table inherits this slot — ext2_rw_tables_init copies from here.)
	.mounted = ext2_mounted,
	.open  = ext2_open,
	.read  = ext2_read,
	.seek  = ext2_seek,
	.tell  = ext2_tell,
	.close = ext2_close,
};

vfs_directory_operations_t ext2_dops = {
	.open  = ext2_open_dir,
	.read  = ext2_read_dir,
	.close = ext2_close_dir,
	.stat  = ext2_stat,
};
