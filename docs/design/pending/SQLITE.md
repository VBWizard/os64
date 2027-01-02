# SQLite for native applications

For review, read the [S.2 specification and implementation](SQLITE_S2.md).
It follows a live transaction from SQLite through libos64, ext2 and NVMe,
then traces recovery after a writer dies.

| Slice | Work | Status | PR |
|---|---|---|---|
| S.1 | Native library and SQL prompt. Run argument, pipeline and interactive queries in Os64 and exchange a standalone database with host SQLite. | done | #1094 |
| S.1.1 | Pin the SQLite amalgamation and link a freestanding shared library with a memory-only default VFS. | done | #1094 |
| S.1.2 | Build the sqlite3 client with batch, redirected and interactive input. | done | #1094 |
| S.1.3 | Export new database snapshots and query closed snapshots read-only. | done | #1094 |
| S.1.4 | Test errors, transactions, scripts and host interoperability in QEMU. | done | #1094 |
| S.1.5 | ADDED 2026-12-30. Wait for the kernel teardown measurements before launching any clients. The early workload overlapped the free-memory samples. | done | #1094 |
| S.1.6 | ADDED 2026-12-30. Record the P5 check of a database saved and queried on hardware to complement QEMU exchange. | done | #1094 |
| S.2 | Live database files. Prove locking across processes, truncate, sync, rollback recovery and failure handling before allowing in-place edits. | done | #1096, #1097, #1098 |
| S.2.1 | Exclude concurrent opens and namespace changes for live files. | done | #1096 |
| S.2.2 | Support file resizing, device flush and explicit I/O errors. | done | #1096, #1097 |
| S.2.3 | Connect the SQLite rollback pager to Os64 files and the native CLI. | done | #1097, #1098 |
| S.2.4 | Exercise contention, interrupted transactions, rollback, shrink and host interoperability in QEMU. | done | #1097, #1098 |
| S.2.5 | ADDED 2026-12-30. Distinguish an unreadable block map or directory from a hole or absent journal so an I/O error cannot bypass recovery. | done | #1096 |
| S.2.6 | ADDED 2026-12-30. Check the same storage changes against the alternate thread ABI before hardware testing. | done | #1096, #1097, #1098 |
| S.2.7 | ADDED 2026-12-30. Document the storage contract and implementation for review across SQLite, libos64 and the kernel. | done | #1098 |
| S.2.8 | ADDED 2026-12-31. Measure commit and shrink latency on hardware because the wait counter can omit polling. | done | #1096, #1097, #1098 |
| S.2.9 | ADDED 2026-12-31. Exercise and fix first-transaction recovery, empty journal reuse, attachment defaults and competing creates after review. | done | #1097, #1098 |
| S.2.10 | ADDED 2026-12-31. Preserve bytes already read across a failed indirect lookup after review found a cursor mismatch. | done | #1096, #1098 |
| S.2.11 | ADDED 2026-12-31. Keep live files reopenable after review identified an unrecognizable journal from exclusive pager locking. | done | #1097, #1098 |
| S.3 | Quarry graphical SQL workbench. Exercise the native client with SQLite and document the workflow for users. | done | #1100 |
| S.3.1 | Window, provider interface, open and create connections. | done | #1100 |
| S.3.2 | Multiline SQL editor and statement execution. | done | #1100 |
| S.3.3 | Results grid, errors and execution statistics. | done | #1100 |
| S.3.4 | Explore tables, columns, views, indexes and triggers. | done | #1100 |
| S.3.5 | SQL files, query history and CSV export. | done | #1100 |
| S.3.6 | Transaction controls, cancellation and responsive execution. | done | #1100 |
| S.4 | Refine Quarry after desktop use. Verify scripts, desktop integration and editor recovery. | in progress | — |
| S.4.1 | ADDED 2026-12-31. Reopen recent databases from Open DB while keeping transaction commands directly accessible. | done | #1101 |
| S.4.2 | ADDED 2026-12-31. Build a [reusable libos64 message box](../../MESSAGE_BOX.md) for save and transaction decisions in a separate review. | done | #1102 |
| S.4.2.1 | Define standard and custom choices, icons, keyboard behavior and typed results. | done | #1102 |
| S.4.2.2 | Keep parent input modal while dispatching other windows and handling close failures. | done | #1102 |
| S.4.2.3 | Exercise the control with host tests and a desktop fixture. Document caller responsibilities. | done | #1102 |
| S.4.2.4 | ADDED 2026-12-31. Review found that wrapped prompts could grow past the screen edge. Fit the final frame and test button visibility. | done | #1102 |
| S.4.2a | ADDED 2026-12-31. Desktop testing exposed parent activation over a message box and unintended maximization. Cover both in [one window manager change](DIALOGS.md). | done | #1103 |
| S.4.2a.1 | Define the window policy, ownership, event routing and acceptance tests for review. | done | #1103 |
| S.4.2a.2 | Enforce interactive resize and maximize restrictions in the window manager and frame controls. | done | #1103 |
| S.4.2a.3 | Bind the prompt to its parent through creation, focus changes, stacking, input and teardown. | done | #1103 |
| S.4.2a.4 | Adopt the native behavior in libos64 message boxes and document caller responsibilities. | done | #1103 |
| S.4.2a.5 | Exercise the policy and dialog lifetime in host tests, QEMU and desktop testing. | done | #1103 |
| S.4.2a.6 | ADDED 2026-12-31. Design review identified ambiguous focus, background, pin and close behavior. Specify ownership readers, transitions and regression cases. | done | #1103 |
| S.4.2a.7 | ADDED 2026-12-31. Preserve desktop recovery for a stalled prompt after review identified the loss of Alt+F4 escalation. Test unread, consumed and repeated requests. | done | #1103 |
| S.4.2a.8 | ADDED 2026-12-31. Placement and sizing regression fixtures lack current file and corner policy dependencies. Refresh their test doubles and run both suites. | done | #1103 |
| S.4.2a.9 | ADDED 2026-12-31. A hardware run left the parent open after a delay. Check the five-second retry window against the 30-second fixture pause and document both outcomes. | done | #1103 |
| S.4.3 | ADDED 2026-12-31. Store Quarry settings, scratchpads, history and recent files in the user's workspace database. | done | #1101, #1104 |
| S.4.3.1 | Preserve the ten recent database paths per provider in a separate workspace with a short lease. | done | #1101 |
| S.4.3.2 | Upgrade existing workspaces transactionally and store workspace settings and key scratchpads by provider and path. | done | #1104 |
| S.4.3.3 | Record executed SQL and reload recent history for the active database. Keep SQL usable if the workspace is unavailable. | done | #1104 |
| S.4.3.4 | Check migration, isolation, locking and rollback on the host. Verify persistence and switching in QEMU and update the manual. | done | #1104 |
| S.4.3.5 | Verify the workspace upgrade and history on hardware. | done | #1104 |
| S.4.3.6 | ADDED 2026-12-31. The file picker failed with mismatched client and library headers. Check the compiled UI layouts and exercise the corrected pair in QEMU. | done | #1104 |
| S.4.3a | ADDED 2026-12-31. Opening the workspace in Quarry blocks a second lease. Use the active connection for recents while inspecting the workspace. | done | #1105 |
| S.4.3a.1 | Read the main workspace through the live SQLite session without changing user transactions or session history. | done | #1105 |
| S.4.3a.2 | Test lease reuse, transaction gating, settings changes and history isolation on the host and in QEMU. | done | #1105 |
| S.4.3a.3 | Update the manual and record Open Snapshot and New In-Memory DB on the [Quarry wishlist](../../../userland/apps/quarry/WISHLIST.md). | done | #1105 |
| S.4.3a.4 | Verify the workspace menu and database switching on hardware. | done | #1105 |
| S.4.3a.5 | ADDED 2027-01-01. Hardware testing showed that opening the workspace skipped its own recent entry. Record the visit through the active connection and verify ordering, restart and history isolation. | done | #1105 |
| S.4.3a.6 | ADDED 2027-01-01. Confirm on hardware that the workspace can be reopened from recents after switching databases and restarting. | done | #1105 |
| S.4.4 | ADDED 2026-12-31. Restore per-database scratchpads, accept SQL scripts with libos64 argument parsing and associate .db and .sql in Roam. | done | #1111 |
| S.4.4.1 | Parse database and script paths with libos64. Support script-only startup and explicit script precedence without executing SQL. | done | #1111 |
| S.4.4.2 | Save and restore unnamed editors on database switches, disconnect and exit. Suppress an exact match with the newest saved query. Protect edits on failure. | done | #1111 |
| S.4.4.3 | Route .db and .sql from Roam, document the workflow and exercise command lines, editor recovery and file launches. | done | #1111 |
| S.4.4.4 | Check the integrated desktop build on hardware. Script-only, database-only, combined and Roam launches passed. | done | #1111 |
| S.4.4.5 | ADDED 2027-01-01. The Roam launch test lacks the seek and resize adapters used by the shared file reader. Restore the test and check both associations against the shipped configuration. | done | #1111 |
| S.4.4.6 | ADDED 2027-01-01. Hardware testing found duplicate entries after rerunning older SQL. Promote exact matches in saved and session history, and check reload with existing duplicates. | done | #1111 |
| S.4.4.7 | ADDED 2027-01-01. Retest the second-entry Recall and Run sequence on hardware after the duplicate fix. | done | #1111 |
| S.4.5 | ADDED 2026-12-31. Search, pin, remove and expire history per database. | in progress | #1115 |
| S.4.5.1 | Search stored SQL by literal substring across pages, scoped by provider and database path. Keep run order and handle older duplicates. | done | #1115 |
| S.4.5.2 | Pin, unpin and confirm removal of a selected entry. Preserve pins on rerun and reject stale changes. | done | #1115 |
| S.4.5.3 | Configure retention and expire inactive unpinned queries using the last run or recall. Preserve existing workspaces and respect disabled recording. | done | #1115 |
| S.4.5.4 | Integrate history controls, paging and settings with the desktop UI. Keep temporary SQL private. | done | #1115 |
| S.4.5.5 | Exercise storage and UI behavior on the host and in QEMU and update the user manual. | done | #1115 |
| S.4.5.6 | Verify on hardware. Search, pins, removal and retention passed. Check paging and the font fix. | in progress | #1115 |
| S.4.5.7 | ADDED 2027-01-01. Deep paging can compare each older entry to the newer rows. Index a bounded SQL prefix, keep the exact comparison and test collisions. | done | #1115 |
| S.4.5.8 | ADDED 2027-01-01. Hardware testing exposed a fixed-height font refusal in S.4.4 and S.4.5. Bring the font work forward from S.4.7. Reflow the controls and lists with Interface and use Document for SQL and the results grid. | done | #1115 |
| S.4.5.9 | ADDED 2027-01-01. Check startup and live font changes, page controls, grid sizing and the previous release in QEMU. Exercise layout bounds on the host. | done | #1115 |
| S.4.6 | Preserve multiple result sets and show per-statement output with returned and affected row counts. | pending | — |
| S.4.7 | Support editor clipboard commands and start Open DB with a removable database filter. | pending | — |
| S.4.8 | ADDED 2026-12-31. Separate modal document and transaction decisions, exercise the desktop workflow and update the manual. | pending | — |
| S.4.8.1 | ADDED 2026-12-31. Review of #1102 highlighted repeated caller cleanup. Provide a helper to collect a reply once and retry a busy close across nonblocking turns. | pending | — |
| S.4.8.2 | ADDED 2026-12-31. The gate in #1102 covers one parent. Test that sibling windows and background commands cannot bypass a pending decision on shared state. Recheck the target before applying the reply. | pending | — |
| S.4.8.3 | ADDED 2026-12-31. Review of #1102 found that pinning the parent after open can cover its prompt. Follow parent pin changes and test pinning and unpinning with the box open. | pending | — |
| S.4.9 | ADDED 2026-12-31. Desktop testing found no dedicated message box icons in Roam Classic or Yonder XP. Add warning (!), question (?), error (X) and information (i) to both sets. Try the selected set, then the default set, then the built-in drawings. Verify partial sets and missing artwork. | pending | — |

## S.4.3 workspace checks

`tools/test_quarry_host.sh` exercises the upgrade from the recent list,
rollback on a schema collision, unsupported versions, contention, provider
and path separation, scratchpad replacement and clearing, and history
storage and recall.

The compatibility guest started with an S.4.1 workspace and two database
paths. Quarry preserved the menu, recorded separate queries, recalled SQL
after restart and kept queries against the workspace itself out of stored
history. After disabling recording, another run appeared in memory and
disappeared on reconnect. Host SQLite read both original queries from the
stopped guest's workspace and reported `ok` for `PRAGMA integrity_check`.

Before packaging Quarry with a separately built libos64, compile the
client against that library's headers. Run
`tools/check_quarry_ui_layout.sh userland/bin/quarry userland/bin/libos64.so`
with the two unstripped inputs. This GDB check compares field offsets
and sizes for shared UI types. A different text field size shifted the
picker's window handle, result and path by 224 bytes in a mixed build.
Test **Open DB** by selecting a database through the picker as well as
by reopening a recent entry. These take different paths.

## S.4.4 editor checks

The Quarry host suite also uses the libos64 argument parser and Scribe
buffer. It checks script classification, duplicate options, byte-exact
history matching, full-document capture, write conflicts, disabled recording
and failure to allocate or read a draft. Run `python3 tools/test_roam_launch_host.py`
to check the shipped associations and literal file arguments.

In the integrated QEMU guest, run the editor through these checks.

1. Run a query in one database. Add a second, unfinished line, switch to
   another database and run its entire draft. The first database restores
   both lines. The second shows its query in History with a blank editor.
2. Quit with edits, restart and open the first database with a named
   script. Check that the script takes precedence, **Ctrl+W** restores
   the draft and neither launch executes the script. Open both kinds of
   file from Roam as well.
3. Check a disconnected draft across restarts. Inspect `.quarry.db`,
   turn off recording and try to quit after editing another database's
   draft. Keep must preserve it. Inspect the stopped guest to confirm
   the private query did not reach either table.
4. Run two distinct queries, recall the second entry and press F5. Check
   that Recall leaves the order intact and Run promotes that entry. Repeat
   and restart. Check that older duplicates appear once and that rerunning
   them preserves a pin on either copy. Repeat the sequence in session
   history and check that the queries stay out of the workspace tables.

## S.4.5 history checks

The workspace upgrade adds a retention policy per provider and path,
a partial index for pins and an index on the first 64 SQL characters.
Exact lookups also compare the full SQL. The host suite checks migration
rollback and retry, shared prefixes, literal substring search, paging,
stale edits, older duplicates, pin protection, disabled recording and
rollback if cleanup fails.

In the integrated guest, start with a version 1 workspace containing
more than 20 queries for one database and a different query for another.

1. Page back, then search for a mixed-case fragment of an older query.
   Pin the result. Open the pinned view from the History arrow and the
   settings menu from the window frame. Check unpin and cancel removal.
2. Recall an old query. Set a retention interval and check that the recalled
   query and pins remain. Confirm removal of a different entry and reopen
   the database. Rerun a pinned entry and check its order after restart.
3. Search and remove temporary SQL while inspecting the workspace itself.
   Check the stopped guest for database integrity, the other target's
   history and the absence of private SQL.
4. With 32 px Interface and 45 px Document, open a database from a small
   saved window and check the toolbar wraps. Run a query, page back and
   forward, then change each role independently in Appearance Workshop.
   Check buttons and lists against Interface and the editor, headers and
   result rows against Document. Keep the query and rows visible without
   rerunning SQL. Check the guest log for font refusals.

## S.3 desktop client

Read the [Quarry user manual](../../manuals/Quarry.md) for a
walkthrough, keyboard shortcuts and result limits. Build the program with
`make -C userland quarry` or use the full image for the Tools menu entry.

Run `tools/test_quarry_host.sh` for the provider and CSV regressions with
the pinned engine and host filesystem. The desktop checks use the real
Os64 library. Both the S.2 stack and the `ab1825974` compatibility build
opened the fruit database in QEMU and ran a script through the GUI.
The S.2 stack also exercised a new file, schema inspection, rollback,
commit and reopen, selection execution, history recall, script save,
CSV export, cancellation and the unsaved-text prompt. Both builds passed
`tools/test_sqlite_qemu.sh` with clean stopped filesystems.

## S.2 contract

Live files require writable NVMe ext2 and one exclusive connection per
database, including readers. Keep the database and its journal together.
After an interrupted write, reopen the original path with a writable client.
The tested failure model is process death. Power-loss safety remains unproven.

See the [file interface and requirements](SQLITE_S2.md#part-i-specification)
and the [implementation](SQLITE_S2.md#part-ii-implementation) for ownership,
ordering, error semantics and native caller responsibilities.

## Building and using SQLite

Build with `make -C userland sqlite3` for the program and its libraries,
or `make` to put them on the boot image. Include `<sqlite3.h>` from
`userland/libsqlite3/upstream` and link the program against
`libsqlite3.so`. [Client usage](../../../userland/apps/sqlite3/USAGE.md)
covers scripting, interactive input and the snapshot format.

Use one calling thread per process (`SQLITE_THREADSAFE=0`), including across
connections. Use `sqlite3_open(":memory:", ...)` for private memory or a
path for live storage. SQLite manages its pager, temporary storage and
transactions. The Os64 VFS supplies file operations, UTC time, sleep and
a seed from /dev/random. Foreign keys default on, double quotes denote identifiers,
and this build omits WAL, loadable extensions and local-time conversion.

The client exchanges standalone files via `-snapshot` and `.save` using SQLite serialization.
The read-only input buffer belongs to libos64 until connection close.
Export checks the size before copying pages, writes a new temporary file,
syncs and closes it, then uses a no-replace rename. A process death can
leave a temporary file. No recovery or power-loss durability is promised
by this export path.

## Verification

Run `tools/test_sqlite_qemu.sh` after the image build, with a data disk
available at `disk/os64_data.img`. The test needs host sqlite3, debugfs
and the VM tools. It injects the scripts and host database into a scratch
copy. The host checks the exported rows and runs `PRAGMA integrity_check`.
The guest checks the deployed library through the client, including
redirected input, pipes, multiple statements, trigger bodies, rollback,
CSV quoting, JSON and refusal paths. For the console, start `sqlite3`,
enter `.headers on`, then type `SELECT sqlite_version() AS engine,` and
`6*7 AS answer;` on successive lines. Check the continuation prompt and
the result `3.55.0|42`, then use `.quit` to return to Husk.

Run `tools/test_ext2_close_host.sh` for the driver checks under ASan,
UBSan and LeakSanitizer. This uses a private ext2 image without booting QEMU.

The [S.2 verification and review guide](SQLITE_S2.md#part-iii-verification-and-review)
maps the guest, host and ext2 tests to their requirements. It records the
SIGKILL recovery result, the injected failure cases and the remaining gaps.

The first S.1 verification ran the SQL workload during the kernel's
late tests. A repeat boot with the same client and kernel, waiting for
the late tests before starting clients, passed both teardown measurement
windows and all ten late tests. The SQLite suite then passed, including
a host SQLite 3.45.1 integrity check on the guest's 8192-byte database.
The same two deployed ELFs also passed with the kernel and runtime
libraries from ab1825974. The initial kernel result measures the whole
machine during concurrent activity and cannot establish a per-client leak.

## Hardware acceptance

The P5 ran the client and shared library from 246964ed8. The operator
created a fruit table, inserted Apple and Pear, saved the database and
successfully queried it after reopening. In hexedit the file showed
the SQLite header, the table definition and both fruit names. This
exercised snapshot export and readback on hardware. For S.2, see the [live P5 measurements and QEMU recovery evidence](SQLITE_S2.md#9-reproduce-the-evidence).
