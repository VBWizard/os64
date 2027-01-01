# sqlite3 on Os64

Run `sqlite3` in Husk for a private in-memory database. Enter SQL terminated
by a semicolon, with as many lines as needed. Use `.help` for the native
client's commands and `.quit` or Ctrl+D to leave. Leaving discards the
session. SQLite parses the SQL. The Os64 client implements a subset of the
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

## Moving a database between machines

`.save PATH` exports the committed main database to a **new** file. Use a
fresh pathname without any SQLite journal files beside it. The command
refuses to overwrite a file or export an open transaction. TEMP tables and
attached databases are separate from main.

`-readonly FILE` reads a standalone snapshot into memory. Close other
connections before copying the database. For a database in WAL mode, make
a separate export on the source system with `VACUUM INTO 'export.db'` and
verify that the export uses rollback journaling. Never discard a journal
to make a database look standalone. The client rejects WAL headers and
does not perform recovery. Each snapshot is limited to 64 MiB.

Opening a path for in-place updates is outside this client's storage
contract. See [the SQLite plan](../../../docs/design/pending/SQLITE.md).
