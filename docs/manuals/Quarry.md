# Quarry user manual

Quarry is the Os64 desktop SQL workbench. Use it to open a SQLite database,
explore its tables and views, run SQL and export results. The current
provider works with local SQLite files. Server connections such as PostgreSQL
are outside this release.

From the desktop, right-click the wallpaper and choose **Tools → Quarry SQL**.
In Roam, open a `.db` database or a `.sql` script. If you have personal
file associations, use **Open With** to choose `/bin/quarry` and remember
the choice for each extension.

From Husk on a graphical desktop, run `quarry` by itself or give it an
existing database, a script, or both. Opening a script loads it into the
editor. Check the connection before pressing **F5** to execute it.

```sh
quarry /home/orchard.db
quarry /home/report.sql
quarry /home/orchard.db /home/report.sql
quarry -d /home/orchard.db -s /home/report.txt
```

A path ending in `.sql` in any letter case selects a script. Other paths
select databases. Use `-d` or `--database` and `-s` or `--sql` to override
that choice. Either order works. Use `--` before a path beginning with a
dash. If the startup script cannot be loaded, Quarry leaves the editor
empty and reports the error before opening a database.

![Quarry with the recent databases menu open above the orchard query and its two rows of fruit](quarry.png)

The connection strip identifies the current connection. **Schema** and **History**
are on the left. On the right, type SQL above the results grid. The bottom
line reports errors, row and change counts, and elapsed time.

In **Appearance Workshop**, choose **Interface** for buttons, labels, Schema
and History. Choose **Document** for the SQL editor and the results grid,
including column headings. Apply changes with Quarry open to see them
without rerunning the query. Quarry adjusts its minimum window size and
wraps the toolbar onto two rows when needed. If a large font leaves too
little room for the lists or results, enlarge the window or reduce the size
of that font.

**By default Quarry stores both the SQL you run and unfinished scratchpad
text** in `$HOME/.quarry.db`. This includes literal values in failed or
canceled queries. [Turn off recording](#inspect-the-workspace) before
typing sensitive SQL.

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
Opening `.quarry.db` itself adds it to the list, too. Quarry records the
visit and reads the menu through the open connection. After switching
databases or restarting Quarry, use **Ctrl+R** to return to the workspace.
Queries run there stay in the **Session** list. Other windows must wait
for the workspace file to be released before they can read or update it.

## Make your first database

1. Choose **New DB** and enter a fresh name such as `/home/orchard.db`.
   Use **Open DB** for an existing database. Check the connection strip
   before running SQL. If opening fails, your previous connection stays open.
2. Enter the following script into the editor. Click **Run** or press **F5**.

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
5. Choose **Close DB**, reopen the file, select the last line again and run it.
   The committed rows are in the database. **Save SQL** saves the editor
   text separately.

## Run SQL and read results

| Action | How to do it |
|---|---|
| Run selected SQL, or the whole editor if nothing is selected | **Run**, **F5** or **Ctrl+Enter** |
| Request cancellation | **Stop** or **Esc** |
| Reopen a recent database | Arrow beside **Open DB** or **Ctrl+R** |
| Open an SQL script | **Open SQL** or **Ctrl+O** |
| Return from a script to the scratchpad | **Scratchpad** or **Ctrl+W** |
| Save the whole editor to a chosen path | **Save SQL** or **Ctrl+S** |
| Search this database’s history | **Ctrl+F**, type text, then **Enter** or **Find** |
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

## Scratchpads

Each database has its own unnamed editor. Quarry saves the entire draft
when you switch or close databases, open an SQL file or quit normally.
It restores that draft when you return. Launching Quarry without a file
or choosing **Close DB** gives you a separate draft for disconnected work.
The selection and cursor position reset on restore.

Try running `SELECT 42;`, then add a second line and leave it half written.
Reopen the database. **History** shows what you ran, and the editor holds
both lines. If the whole draft matches the newest History entry byte for
byte, the editor opens blank. Use **Recall** to bring the query back.
Even one extra space keeps the draft visible.

A named script takes precedence over a scratchpad and stays open when you
switch databases. **Scratchpad** or **Ctrl+W** takes you back to the draft
for the current connection. Opening a script does not run it or replace
your stored draft. Saving a draft as a file clears its old scratchpad copy.

An automatic save can fail if the workspace is unavailable, another window
changed the draft, recording is disabled or the text exceeds 1 MiB. Choose
**Keep** and use **Save SQL** to preserve your work. If a draft could not
be read, **Scratchpad** retries the load. Use **Save SQL** for a durable
copy before a forced close or reboot.

## Query history

**History** shows distinct queries in pages of 20, newest first. Switch
databases and the list follows the new connection. Reopen a file after
restarting Quarry to see its queries again. Select an entry and click
**Recall** to put it in the editor. Check the connection and press **F5**
when you want to run it.

A run records the selected SQL or, without a selection, the whole script.
**Recall** updates the time of last use and leaves the list in place.
Running the same SQL again moves it to the top. The text must match
exactly, including capitalization, spaces and line breaks. If the workspace
contains older duplicates, History shows one entry and rerunning that SQL
combines the stored copies. Rolling back changes in your database leaves
the history intact. History contains SQL text, including comments and
literals. The result grid stays out of the workspace.

Quarry upgrades the recent list in `$HOME/.quarry.db` on first use. It
groups queries by provider and absolute database path. Two files named
`fruit.db` in different directories have separate histories. A replacement
file at the same path inherits that path's history. Removing a path from
the recent menu leaves its queries intact.

### Find and organize queries

- **Ctrl+F** selects the search field. Type part of the SQL and press
  **Enter** or click **Find**. Quarry searches the full text across pages,
  including comments. ASCII letters match in either case. The characters
  `%` and `_` match themselves. The field holds up to 159 bytes.
- Use **>** for older matches and **<** for newer ones. **X** clears both
  the search and the pin filter. Running SQL also returns to the newest page.
- Select a query and click **Pin**. An asterisk marks the entry in its
  usual place. Use the arrow beside **History** and choose **Pinned only**
  to narrow the list. **Unpin** keeps the SQL and starts a fresh retention
  interval. Search works in either view.
- **Remove** asks for confirmation and removes the selected SQL, including
  older identical copies for this database. **Esc** cancels. The editor,
  scratchpad and saved scripts stay intact. If the entry had hidden a matching
  draft, that draft can reappear when you reopen the database.

### Keep or expire old queries

Open the arrow beside **History** or use the window frame's **Settings**
button when available. The marked interval applies to this database.
**Never expire** is the default. Choose one day, one week, one month,
three months, six months or one year. Months and years follow the calendar.

**Apply removes expired entries immediately**, including those outside
the current search. Quarry checks again when it loads this database's
history. Running or recalling SQL restarts its timer. Highlighting a row
leaves the timer alone. Pinned queries are exempt. Choosing **Never expire**
stops future cleanup. It cannot recover removed entries.

Quarry upgrades the workspace to version 2 when it opens it for automatic
storage. Earlier clients that support version 1 cannot read this version’s
saved history, drafts or recent list. Keep the updated Quarry executable
when switching builds.

## Inspect the workspace

In **Open DB**, check **Show hidden files** and select `.quarry.db` in your
home directory. You can also run `/bin/quarry /home/.quarry.db` if your
home directory is `/home`.

The **Session** list starts empty. Queries you run here stay in memory
until you close the workspace or switch databases. While inspecting this
file, the unnamed editor is temporary too. Use **Save SQL** to keep it.

Try this query to see the latest stored entries across databases.

```sql
SELECT path, sql FROM history ORDER BY id DESC LIMIT 20;
```

![Quarry showing separate history entries for apples.db and pears.db](workspace.png)

To turn off persistent history, run this statement **in the workspace**.

```sql
UPDATE settings SET save_history = 0 WHERE id = 1;
```

Use `1` to turn recording back on. Finish any open transaction, then press
**Ctrl+R** or use the **Open DB** arrow to return to a recent database.
The menu reflects committed changes to the list. Quarry reads the saved
settings when you switch. Turning recording off leaves previously stored
SQL on disk. While it is off, Quarry keeps new runs in memory until you
disconnect and does not automatically store new scratchpad text. Existing
drafts can still be opened.

**History \*** shows temporary entries when the workspace is busy, a
run cannot be saved or recording is off. Both this list and **Session**
hold up to 20 distinct queries in memory. You can search and remove them.
Pinning and expiration apply to saved queries. Recording off also pauses
automatic expiration.

If the workspace becomes available, use **Retry saved history** in the
History menu. **Temporary queries** brings the in-memory list back.
Quarry keeps the two lists separate. Save any scripts you need before
disconnecting.

## Save scripts and export rows

An asterisk beside SQL marks unsaved edits. Saving writes the whole editor,
even when part of it is selected. **Keep** returns to your unsaved text.
**Discard** allows the pending action to continue. Quarry asks before
replacing edits to a named file. Use **Save SQL** to write those edits
to disk. Automatic scratchpad saves do not modify a script file.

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
