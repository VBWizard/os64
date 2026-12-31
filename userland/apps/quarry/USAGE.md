# Quarry user manual

Quarry is the Os64 desktop SQL workbench. Use it to open a SQLite database,
explore its tables and views, run SQL and export results. The current
provider works with local SQLite files. Server connections such as PostgreSQL
are outside this release.

From the desktop, right-click the wallpaper and choose **Tools → Quarry SQL**.
From a shell on a graphical boot, run `/bin/quarry` or give it an existing
database path.

```sh
/bin/quarry /home/orchard.db
```

![Quarry with the recent databases menu open above the orchard query and its two rows of fruit](quarry.png)

The connection strip identifies the current connection. **Schema** and **History**
are on the left. On the right, type SQL above the results grid. The bottom
line reports errors, row and change counts, and elapsed time.

## Reopen a recent database

Click **Open DB** to browse for a file. Click the arrow beside it or press
**Ctrl+R** to see the ten most recently opened databases, newest first.
Choose a path with the mouse or use the arrow keys and Enter. Escape closes
the menu. The current database is dimmed. Finish any open transaction before
switching. If a file has moved or is busy, Quarry keeps the previous
connection and reports the failure on the bottom line.

Quarry stores normalized absolute paths in `$HOME/.quarry.db` (by default
`/home/.quarry.db` when HOME is unset). Two databases with the same filename
in different folders have separate entries. Reopening a database moves it to
the top. Older entries drop off the list without deleting the database files.
If the workspace is busy or unwritable, you can still use **Open DB**.
Opening the workspace itself holds its exclusive lease until you close it.

## Make your first database

1. Choose **New DB** and enter a fresh name such as `/home/orchard.db`.
   Use **Open DB** for an existing database. Check the connection strip
   before running SQL. If opening fails, your previous connection stays open.
2. Paste the following script into the editor. Click **Run** or press **F5**.

```sql
CREATE TABLE fruit(name TEXT PRIMARY KEY, quantity INTEGER);
INSERT INTO fruit VALUES ('Apple', 12), ('Pear', 8);
CREATE VIEW stock AS SELECT * FROM fruit;
SELECT name, quantity FROM fruit ORDER BY name;
```

3. Look for **Apple · 12** and **Pear · 8**. Select the last line of the
   script and press **Ctrl+Enter** to run just that query again.
   Running the whole script again will hit the existing table.
4. Select **fruit** in Schema and choose **Inspect**. For tables and views,
   the grid lists columns, declared types, explicit NOT NULL flags, defaults,
   primary-key positions and hidden or generated column codes. For indexes
   and triggers it shows the owning table and SQL definition.
5. Choose **Close DB**, reopen the file, and run the selected query.
   The committed rows are in the database. **Save SQL** saves the editor
   text separately.

## Run SQL and read results

| Action | How to do it |
|---|---|
| Run selected SQL, or the whole editor if nothing is selected | **Run**, **F5** or **Ctrl+Enter** |
| Request cancellation | **Stop** or **Esc** |
| Reopen a recent database | Arrow beside **Open DB** or **Ctrl+R** |
| Open an SQL script | **Open SQL** or **Ctrl+O** |
| Save the whole editor to a chosen path | **Save SQL** or **Ctrl+S** |
| Bring back a previous query without executing it | Select a History entry and choose **Recall** |
| Export the current grid | **CSV** |
| Close the workbench | **Ctrl+Q** or the window close control |

Quarry sends the selection exactly as selected. Include complete statements.
SQLite handles semicolons in strings and trigger bodies. Use SQL in the
editor. Dot commands such as `.schema` belong to the sqlite3 command-line client.

A script runs in order and stops at the first error. The grid displays the
last statement that produced a result set, including an empty result set.
Earlier writes may already have committed. The changes counter covers the
run and can include changes made by triggers. It does not tell you whether a
transaction has committed. After an error, check the statement number and
the transaction indicator before running anything again.

The grid scrolls in both directions. Use the SQL `ORDER BY` clause to sort.
A preview holds up to 1,000 rows, 16 columns, 4,096 bytes per displayed
value and 2 MiB of text including headings and terminators. **Limited
preview** means some data could not be represented. Quarry continues
stepping the query to completion, so a preview limit does not limit the work
or writes performed. Use `WHERE`, `LIMIT` or a shorter column list to narrow
the result. Queries can run up to 1 MiB of SQL at a time.

Schema lists up to 512 user objects in the main database. **Schema +**
indicates omissions, including names longer than 255 bytes. Query
`main.sqlite_schema` directly for the complete list.

## Try a change before committing

Click **Begin** and check for **Transaction open**. Run the following SQL.

```sql
UPDATE fruit SET quantity = 22 WHERE name = 'Pear';
SELECT * FROM fruit ORDER BY name;
```

Pear now shows 22. Choose **Rollback** and run just the `SELECT` to see 8
again. Repeat the update and choose **Commit** to keep 22. Without an
explicit transaction, SQLite normally commits each successful statement.

You can also use SQL transaction statements. While a transaction remains
open, finish it before closing or switching databases. **Stop** requests
cancellation at a progress check. A storage operation can delay the response.
Stopping a script does not undo earlier commits. Check the connection strip
and query the affected rows if the outcome is uncertain.

## Save scripts and export rows

An asterisk beside SQL marks unsaved edits. Saving writes the whole editor,
even when part of it is selected. **Keep** returns to your unsaved text.
**Discard** allows the pending close, open or recall to continue. Changing
databases keeps the editor and history, so check the target before reusing
a query.

History holds up to 20 recent runs in this window, including failed or
cancelled SQL. Consecutive identical runs share an entry. The history is
discarded on exit. Save scripts you want to keep.

**CSV** writes a header and the rows from the current complete grid.
It is disabled for partial previews and messages. Text with embedded line
breaks appears on one line in the grid and retains its line breaks in CSV.
A database NULL exports as an unquoted empty field. An empty string exports
as `""`. Blobs use hexadecimal SQL notation such as `X'00FF'`. Import
untrusted text as text if the destination spreadsheet interprets formulas.

## When a file will not open

- **Database is in use** means another open handle can be holding the file.
  Close the other connection, including a terminal session or hex editor,
  and try again. Even readers require exclusive access on Os64.
- Use a writable NVMe ext2 volume such as a suitable `/home` mount.
  Live databases use rollback journaling. Convert WAL databases to standalone
  rollback-mode files with SQLite on the source system before transferring.
- If a writer dies, keep the database and its `-journal` together and reopen
  the same path. An empty journal after a commit is normal. If validation
  fails, preserve both files for inspection. Deleting a journal can destroy
  the information needed for recovery.
- Keep backups. The tested recovery scenario is process death while the
  kernel and drive remain powered. Power-loss recovery is unproven.
