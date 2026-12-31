# SQLite S.2 — Live database files on Os64

The S.2 review stack builds on [S.1 #1094](https://github.com/VBWizard/os64/pull/1094).
Read the diffs in order and use the application branch for combined tests.

| Layer | Review | Implementation |
|---|---|---|
| Kernel and ABI | [#1096](https://github.com/VBWizard/os64/pull/1096) | `1ec6fea28`, `daed80f80` |
| libos64, SQLite VFS and native fixture | [#1097](https://github.com/VBWizard/os64/pull/1097) | `19065acea`, `682c7d91a`, `ec9ea4be8` |
| Client and QEMU tests | [#1098](https://github.com/VBWizard/os64/pull/1098) | `0b95bc628` |

The initial three layers reproduce the tested S.2 implementation at
`d43be5144`. The kernel and library fixes and the expanded QEMU suite on the
application branch cover the review cases in [the verification matrix](#9-reproduce-the-evidence).

The [slice tracker](SQLITE.md) covers both slices. The [client guide](../../../userland/apps/sqlite3/USAGE.md)
covers commands and file handling.

S.2 supports **one connection per live database** at a time on writable
NVMe ext2. SQLite’s rollback pager gets exclusive ownership of the open
files. A fresh writable client must be able to recover the last committed
data after a writer dies with uncommitted pages already in the database.

The main review question is whether the pager can rely on the same file
identity, page contents and write ordering throughout that sequence.
[Part I](#part-i-specification) defines the contract.
[Part II](#part-ii-implementation) traces the code.
[Part III](#part-iii-verification-and-review) separates observations from
remaining proof obligations.

## Part I. Specification

### 1. Scope and assumptions

S.1 runs the engine in memory and exchanges whole database images. S.2 adds
in-place updates. The SQL parser, pager, journal format and recovery algorithm
come from the [pinned SQLite 3.55.0 source](../../../userland/libsqlite3/upstream/SOURCE.md).
The kernel exposes file operations usable by any native application.

| Entry point | Ownership and lifetime | Behavior |
|---|---|---|
| `sqlite3` or `sqlite3 :memory:` | Private memory until close | Use `.save` to export committed main data. |
| `sqlite3 FILE` | Exclusive live connection | Open or create. Read the schema before accepting commands so recovery can run. |
| `sqlite3 -readonly FILE` | Same exclusive lease on an existing file | Refuse a nonempty journal and prohibit updates. The backing mount must support leases. |
| `sqlite3 -snapshot FILE` | Caller-owned memory image until close | S.1's former `-readonly` import. Use a closed, standalone copy. This path does no journal discovery. |
| `.save FILE` | Temporary sibling followed by no-replace rename | Export a new standalone image in autocommit mode. Reserve a fresh destination with no companion files. |

The snapshot limit is 64 MiB per image. Live files use the ext2 growth ceiling
of 2,147,483,647 bytes **per file**, including the journal. A transaction may
need space for both. Temporary storage lives in memory. Budget for
a second copy of the rebuilt database in memory during `VACUUM`.
The client and shared libraries must match a kernel that implements the
lease modes and syscall 81.

Use one calling thread per process across connections and one writable database
per transaction. Leave attachments read-only and keep the default rollback
and full sync settings. Shared readers, byte-range locks, WAL, multi-database atomic commit,
network filesystems, browser storage and the graphical client are outside S.2.

The recovery model assumes a running kernel, a structurally sound filesystem,
successful storage operations and an intact database/journal pair. The writer
may die without executing any SQLite cleanup. Keep the original paths together
after a failure. A lease ends with the last kernel reference, so it cannot
protect a pair from an external edit between processes.

### 2. Required behavior

| ID | Requirement |
|---|---|
| F1 | An existing open must prevent a lease. A held lease must prevent competing file opens, including a second reader in the same process. Conflicts must leave the original data intact. |
| F2 | While leased, prevent unlink, rename, replacement and moves of containing directories. Final close, including task teardown, must release ownership. Outstanding handle references and I/O pins keep the lease alive. |
| F3 | Distinguish a missing final component from a lookup failure. Exclusive creation must refuse an occupied name. An unreadable journal must never be interpreted as permission to create a replacement. |
| F4 | Reads must distinguish EOF, sparse holes and I/O failure. A partial read must report the bytes consumed by the cursor. Writes must report incomplete transfers. A successful resize must preserve the cursor and retained prefix, release discarded storage and expose zeros on regrowth. |
| F5 | On a leased file, successful sync must include successful completion of a device Flush. Propagate reported failure to the pager. Keep the existing behavior of ordinary ext2 sync. |
| F6 | With default rollback journaling, preserve recoverable originals before overwriting database pages. Sync database changes before invalidating the journal. A failed commit must be reported to the caller. |
| F7 | After a pre-commit writer death with a valid hot journal, refuse live read-only access. A new writable client must restore the committed contents and original length before serving queries. A later read-only client must see the recovered state. |
| F8 | Preserve standalone SQLite interoperability and memory-mode operation. Refuse unsupported live targets, WAL headers, unrecognized journal headers and SQL attempts to disable journaling on a writable live main database. Keep SQLite pager locking in NORMAL mode on writable live files. Attached files must remain read-only. |

**A failed operation may have changed the file.** An error after the journal
length reaches zero can leave the caller uncertain whether commit took
effect. Reopen and inspect application state before
retrying a non-idempotent transaction.

### 3. Public file interface

The [ABI header](../../../abi/include/os64/syscall_numbers.h) defines the
numbers and the [libos64 header](../../../userland/libos64/include/os64/io.h)
declares the calls. All use existing file handles.

| Operation | Contract |
|---|---|
| `os64_open(path, "L")` | Lease an existing single-link regular file for update without truncation. `OS64_OPEN_ABSENT` (−11) means the parent resolved and the leaf was missing. `OS64_OPEN_BUSY` (−12) means the inode was already open. Treat any other negative return as failure. |
| `os64_open(path, "X")` | Atomically create a new file and lease it. Refuse an existing name. Lowercase `"x"` remains ordinary exclusive creation without a continuing lease. |
| `os64_ftruncate(fd, length)` | New syscall `SYSCALL_FTRUNCATE` (81). Unsigned byte length, zero on success, negative on failure. Requires a leased file. The cursor may remain beyond EOF. |
| `os64_sync(fd)` | Existing syscall 32. For leased ext2 handles, flush the NVMe namespace and return zero on success or a negative error. |
| `os64_close(fd)` | Drop a reference. Existing sharing, deferred close and in-flight operation rules apply. |

A lease belongs to an **open file object**. Another handle sharing that
object, for example via explicit spawn redirection, shares the cursor and
authority. Applications must keep SQLite descriptors private. The VFS uses
seek followed by I/O, two operations that require exclusive cursor use.

## Part II. Implementation

### 4. Responsibilities and call paths

```text
sqlite3 client or native application
  SQLite engine and pager                 SQL, pages, transactions, replay
    os64 sqlite3_vfs and sqlite3_io_methods
      libos64                             handles, seek, I/O, resize, sync
        syscall dispatch and kernel VFS   path routing, pins, file operations
          ext2                            inode leases, block maps, metadata
            block operations              device I/O and optional flush
              NVMe                        namespace Flush and completion
```

The two VFS layers have different responsibilities. SQLite's VFS translates
pager requests. The kernel VFS resolves a mount and dispatches an operation
on the selected filesystem. The syscall boundary carries handles, byte buffers, paths and scalar
arguments.

- [Build](../../../userland/libsqlite3/library.mk) selects `SQLITE_OS_OTHER=1`,
  `SQLITE_THREADSAFE=0`, `SQLITE_TEMP_STORE=3`, `SQLITE_DEFAULT_FOREIGN_KEYS=1`
  and `SQLITE_DQS=0` (double quotes denote identifiers). It omits WAL,
  extension loading and local-time conversion. `SQLITE_MAX_ATTACHED=1`
  accommodates the temporary copy used by `VACUUM`.
- [Client](../../../userland/apps/sqlite3/sqlite3.c) calls `sqlite3_open_v2`,
  sets `SQLITE_DBCONFIG_ENABLE_ATTACH_WRITE` to zero and forces a schema
  read for live files. The Os64 port also registers `connection_defaults`
  via `sqlite3_auto_extension` to disable writable attachments when a native
  connection opens. With a memory main, an unqualified `PRAGMA journal_mode=OFF`
  can reach attached pagers without consulting the live file control.
  An attachment can report OFF, but cannot modify its file. Native callers
  that reset automatic extensions must reapply the setting before accepting
  SQL. Enabling writable attachments falls outside the contract.
- [Snapshot exchange](../../../userland/apps/sqlite3/sqlite3.c) uses `load`
  and `save`. Import checks the header and uses read-only deserialization.
  Export checks size before copying, writes with `"x"`, syncs, closes and
  publishes with `OS64_RENAME_NOREPLACE`. A killed exporter can leave a
  temporary file. Ordinary sync gives this path no device Flush guarantee.
- [libos64](../../../userland/libos64/io.c) adds one two-argument wrapper.
  Existing open and sync wrappers pass through their results.

### 5. Lease acquisition and release

**Why exclude readers?** Each ext2 handle caches the inode and file size.
A second handle could keep a block pointer after shrink returned that block
to the allocator. Even an idle connection could hold a stale map between
transactions. A lease covers the lifetime of the handle so ordinary readers
and SQLite clients follow the same exclusion rule.

[`syscall_open`](../../../kernel/src/syscall.c) validates the mode, resolves
the mount and rejects lease requests on tables without `truncate` before
device alias handling. It reserves a task handle before dispatch. The
[filesystem operations table](../../../kernel/include/driver/filesystem/vfs/vfs.h)
uses the presence of `truncate` as the lease capability. The
[read-only paths](../../../kernel/src/driver/filesystem/vfs/vfs.c) strip that
slot along with write operations. ext2 also strips it for unsupported
read-only compatibility features.

1. [`ext2_open_rw` and `ext2_lease`](../../../kernel/src/driver/filesystem/ext2/ext2_write.c)
   allocate the file and handle and reserve an open-inode slot. Under the
   mount's `write_lock` they recheck writability and require NVMe with a
   flush callback. `L` checks the leaf, count, type, link count and size.
   `X` binds the created inode to the reservation before publishing its name.
2. The [open-reference table](../../../kernel/src/driver/filesystem/ext2/ext2_internal.h)
   stores a nonzero `lease_parent` in the committed slot before releasing
   `write_lock`. The handle records `leased`. The caller receives that inode
   directly. A second path lookup could otherwise bind a different file.
3. [`ext2_lookup_and_pin` and `ext2_openref_register`](../../../kernel/src/driver/filesystem/ext2/ext2.c)
   serialize ordinary lookups with lease acquisition and refuse a leased
   slot. Truncating opens already reject open inodes. Failure paths cancel
   unused reservations and free the unreturned objects.
4. `ext2_rm` and `ext2_rename` check leased endpoints. `contains_lease`
   snapshots parent numbers under `open_lock`, releases it and walks `..`
   while still holding `write_lock`. Failure to establish safe ancestry
   refuses the move. Unleased open regular files retain ordinary ext2
   replacement and orphan handling.
5. [Task cleanup](../../../kernel/src/task.c) invokes `handle_close_all`.
   [`handle_file_object_close_verdict`](../../../kernel/src/handle.c) drops
   shared references and pins. On final close `ext2_close` unregisters the
   inode under `write_lock` and clears the lease on the zero transition.
   No process ID or persistent lock file needs scavenging.

**Lock order.** When nested, take `write_lock` before `open_lock`. The
initial slot reservation releases `open_lock` before waiting for the writer.
Keep disk I/O outside `open_lock`. Leased reads and seeks use the same
mount write lock as writes and resize. This protects cached block maps while
resize frees blocks. The connection holds the lease between operations,
without holding a spinlock across SQL statements.

### 6. File I/O, resize and device ordering

[`file_control`](../../../kernel/src/syscall.c) handles both sync and
truncate. It pins a `HANDLE_FILE`, passes a kernel-owned parameter block
to `call_in_kernel_context`, dispatches through `file_do_sync` or
`file_do_truncate`, then unpins. A close during the operation cannot
recycle the file object under the driver.

**Lookup and I/O errors.** [`ext2_dir_lookup`](../../../kernel/src/driver/filesystem/ext2/ext2.c)
separates successful lookup with inode zero from a failed scan. The cached
block-map walker records failure separately from a zero block pointer.
A failed buffer allocation sets the same flag as a failed pointer read.
Checked directory scans and file reads inspect that flag. A malformed
entry fails the directory scan. A real sparse hole yields zeros.

On a map or data error, `ext2_read_body` returns the number of bytes
already copied, or −1 if the read made no progress. This lets the syscall
deliver the completed prefix and leaves the cursor at the failed block.
The SQLite VFS treats a short read before EOF as an error.

The legacy `ext2_dir_find` interface still collapses
a failed lookup to zero, so callers needing proof of absence must use the
checked path. [`ext2_write`](../../../kernel/src/driver/filesystem/ext2/ext2_write.c)
now reports failure when the final inode write fails even if data landed.
These changes can affect ordinary files as well as leased files.

**Resize.** In `ext2_resize` the driver checks the lease and size limit,
takes the mount write lock, rechecks writability and reads the current inode.
Growth updates the length without allocating intervening data blocks.
Shrink follows the block map in this order.

1. If EOF falls inside an allocated block, zero the bytes beyond EOF so
   regrowth cannot expose the discarded tail.
2. Compute the number of data blocks to retain, rounding up. Walk 12 direct
   entries and the single, double and triple indirect roots. For the tree
   crossing EOF, `trim_indirect` descends the boundary child. At each level
   it clears discarded child pointers on disk before freeing those subtrees.
3. Remove wholly discarded root pointers from the inode and publish the
   shorter length and map. Free the detached roots through `ext2_free_chain`.
4. Finish the allocation bitmap batch. Deduct released blocks, including
   indirect blocks, in sector units from `i_blocks`. Persist that accounting
   and refresh the handle's inode and size. Leave its cursor untouched.

The ordering aims to keep freed blocks unreachable. Resize spans several
writes. Tail clearing or pruning can precede publication of the new size.
If pruning fails after clearing indirect pointers but before publishing
the shorter inode, the file can retain its old size with holes that read
as zeros. A late failure can also leave leaked space or stale counts. The error
path attempts to reread the inode. It cannot undo the preceding writes.

**Sync.** `ext2_sync` returns success for ordinary write-through handles.
For leased handles it calls the device's `block_operations.flush`.
[`nvme_flush_device` and `nvme_flush_controller`](../../../kernel/src/driver/system/nvme.c)
issue Flush for the selected namespace under the controller I/O lock.
The driver polls with interrupts disabled under the controller I/O lock
and samples completion status before returning the queue slot. A timeout
in `nvme_wait_for_completion` panics.
A failed completion propagates through sync to `SQLITE_IOERR_FSYNC`.
This barrier can cover other writes to that namespace. It provides no
cross-device ordering. System sync visits open files. Shutdown retains
its separate device sweep.

### 7. SQLite VFS and journal lifetime

The [Os64 port](../../../userland/libsqlite3/port/os64.c) registers a
version 2 `sqlite3_vfs` named `os64` with version 1 `sqlite3_io_methods`.
The main `OsFile` owns both descriptors. A process-local list maps a
journal pathname to its owner. This list depends on single-threaded use.

**Open sequence.** `full_path` makes a relative path absolute using the
current directory. It reserves eight bytes for `-journal` plus the
terminator within `OS64_PATH_MAX` (256). It rejects trailing slashes, final
`.` or `..` components, and the suffixes `-journal`, `-wal` and `-shm`.
The kernel canonicalizes paths for mount resolution. The port compares
its own path strings when looking up journal owners.

| Observation in `open_main` | Action |
|---|---|
| Main `L` succeeds | Hold it while probing the journal with `L`. |
| Main missing and create requested | Probe the journal first. Reject a nonempty or unreadable journal. Keep a zero-length journal leased through creation of the main with `X`. |
| Busy during either `L` | Return `SQLITE_BUSY`. Release descriptors acquired on this attempt. |
| Main creation fails | For an ordinary create request, release any empty journal and retry the pair once, main first, with creation disabled. A winner still holding the lease yields busy. A closed winner can be opened normally. Exclusive creation fails without retry. |
| Missing main without create or failed lookup | Refuse the open. |
| Nonempty journal | Require at least 512 bytes. Check the first 28 bytes for rollback magic or eight zero bytes and plausible sector and page sizes at offsets 20 and 24. Each must be a power of two from 512 through 65536. Refuse read-only access even if the prefix is cold. |
| Nonempty main | Require the SQLite signature and rollback format values 1 at offsets 18 and 19. Allow 20 leading zero bytes for recovery when a validated journal prefix has published magic and an original page count of zero at offset 16. |

A plausible header cannot establish which database a journal belongs to.
Reserve companion names for SQLite. The two path operations are separate.
When the journal was absent at open, the main lease does not reserve the
missing name. On first journal creation `X` must refuse a name claimed
in the meantime. A malformed or partial header may prevent opening at all.
Preserve both files for diagnosis if this happens.

**Callback behavior.** The version 1 methods expose no shared-memory WAL
interface. The VFS supplies UTC time, sleep and a random seed independently
of database file handling.

| Callback | Behavior at the review revision |
|---|---|
| `xOpen` / `xClose` | Admit main database and main rollback journal roles. Journal opens borrow the main owner's descriptor, creating it with `X` if requested. Journal close ends the borrow. Main close removes the list entry, then closes journal and main. |
| `xAccess` | Answer existence for a known owner's journal from its retained descriptor and length. A missing descriptor or zero length means absent. Reject unrelated probes. |
| `xDelete` | For the owned, writable journal, truncate to zero then sync. The empty file remains leased. This avoids a close/unlink race and differs from a physical directory removal. |
| `xRead` | Seek to the absolute offset. For a short transfer, zero-fill the remainder and check EOF. Report `SQLITE_IOERR_SHORT_READ` at EOF and an I/O error on failure or unexpected short transfer before EOF. |
| `xWrite` | Seek and require the full count. Report `SQLITE_FULL` on a nonnegative short write and `SQLITE_IOERR_WRITE` on a negative write. |
| `xFileSize` / `xTruncate` / `xSync` | Seek to end, resize the leased descriptor, or request the same device barrier for all sync flags. Surface failures to SQLite. |
| `xLock` / `xUnlock` / `xCheckReservedLock` | Track the pager's logical level locally. Report reserved at `RESERVED` or higher. The kernel lease still excludes other opens at `NONE`, including between transactions. |
| `xFileControl` | Report lock state. Reject assignments to `journal_mode` and `synchronous` and requests for `locking_mode=EXCLUSIVE` on a live file. Return `SQLITE_NOTFOUND` for unhandled controls. |
| `xSectorSize` / `xDeviceCharacteristics` | Report 4096 bytes and zero capability flags. SQLite cannot assume safe append, sequential writes or atomic page writes. |

The kernel lease already excludes competing opens. SQLite's separate
`locking_mode=EXCLUSIVE` can call `zeroJournalHdr` on commit even in
DELETE mode. An abrupt exit can then leave a nonempty journal with
all 28 header bytes zero, indistinguishable by header from an unrelated
file. The port refuses that mode and keeps its geometry checks. A file
pair already in this state still requires separate inspection.

### 8. Commit and interrupted transaction

Follow `syncJournal`, `sqlite3PagerCommitPhaseOne`,
`sqlite3PagerCommitPhaseTwo` and `pager_end_transaction` in the
[amalgamation](../../../userland/libsqlite3/upstream/sqlite3.c).
The diagram shows a transaction updating existing pages under the default
DELETE journal mode and FULL synchronization. A cache spill can repeat
the journal and database write sequence before commit.

```text
SQLite pager                     Os64 VFS and storage
------------                     ---------------------
Record original size and pages -> write journal records
Sync journal                   -> NVMe Flush
Publish magic and record count -> write journal header
Sync journal                   -> NVMe Flush
Write changed pages            -> main file may grow before COMMIT
                                  ^ writer killed here in the fixture
Finish database writes         -> sync main file
Finalize rollback journal      -> close borrowed view
                               -> truncate leased journal to zero
                               -> sync journal
Return commit result              main and journal leases remain until close
```

**Interruption points under the default settings**

| Writer stops | What the next opener can infer |
|---|---|
| Before the first journal header is published | The pager has not authorized overwriting protected pages. A cold journal with zero magic can remain. The read-only policy still refuses a nonempty journal. |
| After a database spill with a valid hot journal | Main pages may already contain uncommitted bytes. Replay must restore the originals and remove uncommitted growth. This is the exercised case. |
| After database sync but before journal invalidation | The rollback information is still live. A completed database Flush alone does not establish commit. |
| After journal truncation, before the caller receives success | The next opener sees an empty journal if truncation took effect. The transaction may be committed even if the writer never acknowledged it. |

**A first transaction can spill before page one is written.** The file
can grow beyond a sparse first page, with no committed SQLite signature.
`check_pair` inspects the journal first so the pager can restore the
original zero length. A cold header, a missing journal or a journal for
an existing nonempty database gives no such exception. A WAL header
still fails the main-file check.

**Recovery.** On the next writable schema read, `sqlite3PagerSharedLock`
uses `hasHotJournal`. A nonempty file alone does not establish that replay
is needed. SQLite examines the lock state, database length and journal
header. For a hot journal it obtains the logical exclusive lock, syncs
the journal, and uses `pager_playback` to restore the original length and
pages. Finalization invalidates the journal. The kernel drops file
references on task death. SQLite performs recovery in the new process.

## Part III. Verification and review

### 9. Reproduce the evidence

Run from the source root with the Os64 build tools, QEMU, host `sqlite3`,
`debugfs`, `e2fsck` and a data image at `disk/os64_data.img`.
The guest script uses scratch copies. Leave `KEEP_VM` unset for the
stopped-image filesystem check.

```sh
make -j8
ASAN_OPTIONS=detect_leaks=1 tools/test_ext2_close_host.sh
tools/test_sqlite_qemu.sh
```

| Coverage | Evidence and expected observations |
|---|---|
| F1, F2 | [Guest fixture](../../../userland/tests/sqlitetest/sqlitetest.c) starts a child writer. A pipe signals completion of `sqlite3_db_cacheflush`. The parent checks `SQLITE_BUSY`, refused ordinary opens, journal unlink, source move, replacement and containing directory move. After SIGKILL and wait it can reopen both files. |
| F3, F4, F5 | [Driver fixture](../../../tools/test_ext2_close_host.c) distinguishes a missing leaf from an injected directory read failure. It tests busy and denied opens, a failing and succeeding mock flush, a failed indirect lookup and a failed first truncate write. A sparse write at 80 MiB on 1 KiB blocks reaches triple indirection. Shrink and regrowth verify tail zeros. Free counts return to baseline. |
| F4 | On a 13 KiB read, inject failures allocating the first indirect buffer, reading the pointer block and reading its data block. Each returns 12 KiB with the cursor at that offset. Retrying the final KiB reconstructs the full input. |
| F4, F6 | Guest fixture shrinks 409600 bytes to 300001 then 60001, checks cursor preservation and samples the retained byte and 4095 zero bytes after regrowth. The [guest script](../../../tools/test_sqlite_qemu.sh) rolls back a delete, commits another insert, creates and drops a large table, then runs `VACUUM`. Both SQLite engines report `ok` and Apple, Pear, Plum. |
| F6, F7 | The child changes `committed` to `uncommitted` and inserts a 400000-byte blob without committing. After the kill, the parent verifies size over 400000 and the eight journal magic bytes. A fresh read-only client fails. A writable client reports `ok` and just `committed`. A subsequent read-only client and host SQLite confirm the row. |
| F3, F7 | A second child spills during its first transaction. The fixture verifies the enlarged file, 20 leading zero bytes and published journal magic. Read-only open fails. Writable recovery returns `ok`, no schema entries and zero pages. Both files measure zero bytes afterward. |
| F3, F8 | Remove a clean database, leaving its empty journal. Recreate the database and verify new data. Refuse creation beside a nonempty orphan journal. Reject a WAL header even beside a plausible published zero-page journal. Compare rejected inputs byte for byte. |
| F8 | The native fixture rejects both unqualified and main-qualified EXCLUSIVE pager requests, accepts NORMAL and commits on the same connection. |
| F8 | The script checks memory SQL, snapshot exchange in both directions, refusal of journal disabling, a device path and a malformed main file. It compares a main and an unrelated zero-prefixed journal byte for byte after refusal. The native fixture tries an unqualified journal change on a memory main, checks the attachment is read-only and expects `SQLITE_READONLY` on deletion. |

A separate host experiment using the pinned engine and a file-call shim
inserted a competing creator between the initial miss and `X`. Before the
retry, both cases returned `SQLITE_CANTOPEN`. With the retry a held lease
returned `SQLITE_BUSY` and a released file opened. This deterministic
injection was separate from the guest suite, which tests contention after
the writer acquires its leases.

In another host run, a child requested EXCLUSIVE locking, committed a
row and exited without closing SQLite. Before the guard the 12,304-byte
journal had 28 leading zero bytes and reopen returned `SQLITE_CANTOPEN`.
With the guard the request failed, the subsequent commit left an empty
journal, and reopen returned the row and passed `integrity_check`.

**Recorded results.** The initial S.2 QEMU runs on the S.1 stack and the separate
`ab1825974` compatibility build passed. The kernel reported 10/10 and
11/11 late tests respectively. Both exported live and recovered databases
measured 8192 bytes in both runs. These sizes are observations in the run
logs. The script asserts rows and integrity. The stopped data partitions
passed `e2fsck -fn`. The [host runner](../../../tools/test_ext2_close_host.sh)
passed with ASan, UBSan, leak detection and its own filesystem check.
The driver fixture injects a callback failure, without inducing an actual
NVMe hardware failure. The expanded suite passed on the S.1
stack with `682c7d91a` and again with kernel `daed80f80` and library
`ec9ea4be8`. Both runs had 10/10 late tests and a clean stopped filesystem.

**P5 live-file timing, 2026-12-31.** These trials used the installed S.2
build on `ab1825974` before the library review fixes. It ran SQLite
3.55.0 with 4096-byte pages, DELETE journaling and FULL sync. Read `/sys/cpu/waits` immediately before and
after each timed CLI command. The last two columns give the longest
stretch since the preceding read. Each was in `gui_event_wait_any`.

| CLI workload | Wall time | Before | After |
|---|---:|---:|---:|
| 100 separate autocommit inserts into a one-column table | 0.85 s | 28 µs | 4 µs |
| Drop a table holding a 4 MiB zeroblob, then vacuum | 0.12 s | 14 µs | 5 µs |

The long-stretch count (at least 1 ms) stayed at 398. The longest since
boot stayed at 11,766 µs in `gui_event_wait_any`. The database shrank
from 1,028 pages to two, retained 100 rows and passed `integrity_check`.
The [wait accounting](../../../kernel/src/wait_if.c) measures stretches
after a wait. A polling syscall can miss that path entirely.

To measure file operations directly, run `/tests/sqlitetest --timing` in
a fresh writable directory for each trial. The [timing fixture](../../../userland/tests/sqlitetest/timing.c)
wraps the installed VFS callbacks with `os64_micros`. Setup and populating
the large table happen outside the measured phases. Each run had 300
`xSync` and 100 `xDelete` calls during inserts, then six syncs, two
deletes and one `xTruncate` during drop and vacuum. Journal deletion
includes its own resize and sync. Each result reopened read-only with
100 rows, two pages and a successful integrity check.

| Phase | Run | Elapsed (µs) | Max sync (µs) | Max delete (µs) | Main resize (µs) |
|---|---:|---:|---:|---:|---:|
| 100 commits | 1 | 790328 | 1330 | 2011 | — |
| 100 commits | 2 | 828168 | 1434 | 2000 | — |
| 100 commits | 3 | 809868 | 1332 | 2018 | — |
| Drop and vacuum | 1 | 65386 | 1203 | 1881 | 12240 |
| Drop and vacuum | 2 | 66215 | 1113 | 1756 | 12644 |
| Drop and vacuum | 3 | 67287 | 975 | 1646 | 13462 |

The resize took 12.24–13.46 ms in these trials. Callback time includes
scheduling and syscall overhead. Measuring interrupt latency and effects
on input or audio requires tracing the critical sections under load.

### 10. Review questions and limits of evidence

| Area | What to check beyond the passing cases |
|---|---|
| Lease lifetime | Trace reservation failure, read-only demotion, sharing and delayed final unpin. The two-process test does not exercise concurrent last-close races with in-flight I/O. |
| File identity | Check alternate spellings and mount changes. Mounting over an ancestor can redirect future path lookups while the original inode stays leased. Header checks cannot pair a valid journal with a particular database. |
| Partial failures | Check disk exhaustion and failures after pruning, bitmap publication or the final inode update. The injected first-write failure precedes those stages. Check accounting, cached map validity and whether subsequent recovery can proceed. |
| Commit boundary | Kill at additional points, especially header publication, journal invalidation and replay itself. Check outcomes after a failed final Flush. The demonstrated kill follows a successful spill and precedes commit. |
| Concurrency and cost | Measure time with interrupts disabled during shrink under the mount write lock and Flush under the controller I/O lock. Concurrent readers would require a coherent inode/block map and real shared/reserved/exclusive lock arbitration. |
| Storage faults | NVMe data read/write completion errors still take the kernel panic path. ext2 metadata has no transactional power-loss guarantee. A process kill leaves the kernel and drive powered. Power interruption, media failure and torn writes require separate evidence. |
