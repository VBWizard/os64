# SQLite for native applications

| Slice | Work | Status | PR |
|---|---|---|---|
| S.1 | Native library and SQL prompt. Run argument, pipeline and interactive queries in Os64 and exchange a standalone database with host SQLite. | done | #1094 |
| S.1.1 | Pin the SQLite amalgamation and link a freestanding shared library with a memory-only default VFS. | done | #1094 |
| S.1.2 | Build the sqlite3 client with batch, redirected and interactive input. | done | #1094 |
| S.1.3 | Export new database snapshots and query closed snapshots read-only. | done | #1094 |
| S.1.4 | Test errors, transactions, scripts and host interoperability in QEMU. | done | #1094 |
| S.1.5 | ADDED 2026-12-30. Wait for the kernel teardown measurements before launching any clients. The early workload overlapped the free-memory samples. | done | #1094 |
| S.1.6 | ADDED 2026-12-30. Record the P5 check of a database saved and queried on hardware to complement QEMU exchange. | done | #1094 |
| S.2 | Live database files. Prove locking across processes, truncate, sync, rollback recovery and failure handling before allowing in-place edits. | todo | — |

## S.1 contract

Build with `make -C userland sqlite3` for the program and its libraries,
or `make` to put them on the boot image. Include `<sqlite3.h>` from
`userland/libsqlite3/upstream` and link the program against
`libsqlite3.so`. [Client usage](../../../userland/apps/sqlite3/USAGE.md)
covers scripting, interactive input and the snapshot format.

Use one calling thread per process (`SQLITE_THREADSAFE=0`), including across
connections. Use `sqlite3_open(":memory:", ...)`. SQLite manages its own
in-memory pager, temporary storage and transactions. The Os64 VFS supplies
UTC time, sleep and a seed from /dev/random. Its filesystem methods refuse
disk access. Foreign keys default on, double quotes denote identifiers,
and this build omits WAL, loadable extensions and local-time conversion.

The client exchanges standalone files via SQLite's serialization API.
The read-only input buffer belongs to libos64 until connection close.
Export checks the size before copying pages, writes a new temporary file,
syncs and closes it, then uses a no-replace rename. A process death can
leave a temporary file. No recovery or power-loss durability is promised
by this export path. Opening a live database needs S.2.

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
exercised snapshot export and readback on hardware. Live writes and
crash recovery belong to S.2.
