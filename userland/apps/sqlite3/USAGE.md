# sqlite3 on Os64

Run `sqlite3` in Husk for a private in-memory database. Enter SQL terminated
by a semicolon, with as many lines as needed. Use `.help` for the native
client's commands and `.quit` or Ctrl+D to leave. Leaving discards an in-memory database. SQLite parses the SQL. The Os64 client implements a subset of the
upstream shell's options and dot commands.

## Passing SQL from Husk

```sh
sqlite3 :memory: "SELECT 6 * 7 AS answer"
echo "SELECT sqlite_version();" | sqlite3
sqlite3 -header -csv < /home/report.sql > /home/report.csv
sqlite3 :memory: "CREATE TABLE fruit(name TEXT) STRICT" "INSERT INTO fruit VALUES ('pear')" ".save /home/fruit.db"
sqlite3 -readonly /home/fruit.db "SELECT name FROM fruit"
```

With no database argument the client reads stdin. Use `:memory:` before
SQL arguments. Each argument runs on the same connection, as SQL or one
dot command. SQL in an argument or at EOF can omit its final semicolon.
Input containing a NUL byte or exceeding 4 MiB of pending SQL is refused.
Batch execution stops on the first error. The prompt lets you correct a
failed query and continue. Exit status is 0 on success, 1 for execution
or I/O failure and 2 for invalid invocation.

List output separates columns with `|` by default. Use `-separator TEXT` to
change it, `-header` for names and `-csv` for comma-separated fields with
CSV escaping and CRLF records. NULL prints as an empty field. Use
`hex(column)` for binary data. Prompts and diagnostics go to stderr.
`-batch` and `-interactive` override console detection.

## Working on disk

Give the client a filename to open or create a live database. For example,
run these commands in separate Husk invocations.

```sh
sqlite3 /home/orchard.db "CREATE TABLE fruit(name TEXT) STRICT" "INSERT INTO fruit VALUES ('Pear')"
sqlite3 /home/orchard.db "INSERT INTO fruit VALUES ('Apple')"
sqlite3 -readonly /home/orchard.db "SELECT name FROM fruit ORDER BY name"
```

Or run `sqlite3 /home/orchard.db` to get a prompt. Committed changes survive
exit without `.save`. Close the connection before opening the same file in
another program, even for reading. Live files need writable NVMe ext2,
a single hard link and space in the path for the `-journal` suffix.
The file and journal each have the ext2 growth limit of 2 GiB minus one
byte. Reserve the `-journal`, `-wal` and `-shm` names for SQLite.

Os64 leases the file exclusively while SQLite uses its normal pager
locking mode. Live files reject `PRAGMA locking_mode=EXCLUSIVE` because
that mode can leave an unrecognizable journal after a process exits
without closing the database.

A zero-byte `-journal` beside a committed database is normal on Os64.
If you remove a clean database, a new live database at that path can
reuse the empty journal. A nonempty journal blocks creation.
Keep the pair together. If the writer dies, reopen the original path
**without** `-readonly` so SQLite can play back the rollback journal.
Then run `PRAGMA integrity_check;`. A read-only open refuses a nonempty
journal. Do not remove a journal to force the database open. Keep backups,
especially before testing on hardware. Recovery from power loss is unproven.

## Moving a database between machines

`.save PATH` exports the committed main database to a **new** file. Use a
fresh pathname without any SQLite journal files beside it. The command
refuses to overwrite a file or export an open transaction. TEMP tables and
attached databases are separate from main.

`-snapshot FILE` reads a closed, standalone database into memory. This
option bypasses journal checks and is for exported copies. Imports and
`.save` exports are limited to 64 MiB. Close connections before copying
a database. For WAL sources, make a separate copy on the source system
with `VACUUM INTO 'export.db'` and verify that it uses rollback journaling.
The client refuses WAL headers.

See [the SQLite plan](../../../docs/design/pending/SQLITE.md) for the
storage contract and recovery tests.
