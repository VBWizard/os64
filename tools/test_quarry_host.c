// Exercise the workbench contract in a private directory with the pinned
// engine and SQLite's host filesystem. The Os64 VFS runs in QEMU.
#include "provider.h"
#include "workspace.h"
#include <sqlite3.h>
#include <assert.h>
#include <stdio.h>
#include <string.h>

static const q_provider *provider = &q_sqlite;
static void *db;
static q_result result;
static q_catalog schema;
static char csv[512];
static size_t used;

static bool collect(void *user, const char *p, size_t n)
{
    if (!user || n >= sizeof(csv)-used) return false;
    memcpy(csv+used, p, n);
    used += n;
    csv[used] = 0;
    return true;
}

static bool stop(void *user)
{
    int *n = user;
    return ++*n >= 3;
}

static bool sql(const char *s)
{
    return provider->execute(db, Q_SQL, s, NULL, &result, NULL, NULL);
}

static void transact(q_operation op)
{
    assert(provider->execute(db, op, NULL, NULL, &result, NULL, NULL));
    assert(provider->transaction(db) == (op == Q_BEGIN));
}

static void recent_databases(void)
{
    const char *file = "workspace.db";
    q_recents list;
    assert(q_recent_dbs(file, "SQLite", &list) && !list.count);
    assert(!q_remember_db(file, "SQLite", "relative.db"));
    assert(q_remember_db(file, "SQLite", "/home/fruit.db"));
    assert(q_remember_db(file, "SQLite", "/home/O'Brien/fruit.db"));
    assert(q_remember_db(file, "SQLite", "/home/fruit.db"));
    assert(q_remember_db(file, "Other", "/home/server"));
    assert(q_recent_dbs(file, "SQLite", &list) && list.count == 2);
    assert(!strcmp(list.paths[0], "/home/fruit.db"));
    assert(!strcmp(list.paths[1], "/home/O'Brien/fruit.db"));
    for (int i = 0; i <= Q_RECENTS; ++i) {
        char path[50];
        snprintf(path, sizeof(path), "/home/%d.db", i);
        assert(q_remember_db(file, "SQLite", path));
    }
    assert(q_recent_dbs(file, "SQLite", &list) && list.count == Q_RECENTS);
    assert(!strcmp(list.paths[Q_RECENTS-1], "/home/1.db"));
    assert(q_recent_dbs(file, "Other", &list) && list.count == 1);

    sqlite3 *other;
    assert(sqlite3_open(file, &other) == SQLITE_OK);
    assert(sqlite3_exec(other, "BEGIN EXCLUSIVE", NULL, NULL, NULL) == SQLITE_OK);
    assert(!q_remember_db(file, "SQLite", "/home/locked.db"));
    assert(!q_recent_dbs(file, "SQLite", &list) && !list.count);
    assert(sqlite3_close(other) == SQLITE_OK);
    assert(q_recent_dbs(file, "SQLite", &list) && list.count == Q_RECENTS);
    assert(!strcmp(list.paths[Q_RECENTS-1], "/home/1.db"));
    assert(sqlite3_open("unrelated.db", &other) == SQLITE_OK);
    assert(sqlite3_exec(other, "CREATE TABLE fruit(name)", NULL, NULL, NULL) == SQLITE_OK);
    assert(sqlite3_close(other) == SQLITE_OK);
    assert(!q_remember_db("unrelated.db", "SQLite", "/home/no.db"));
    assert(!q_recent_dbs("unrelated.db", "SQLite", &list) && !list.count);
}

static void edit(const char *file, const char *statement)
{
    sqlite3 *other = NULL;
    assert(sqlite3_open(file, &other) == SQLITE_OK);
    assert(sqlite3_exec(other, statement, NULL, NULL, NULL) == SQLITE_OK);
    assert(sqlite3_close(other) == SQLITE_OK);
}

static int value(const char *file, const char *query)
{
    sqlite3 *other = NULL;
    sqlite3_stmt *s = NULL;
    assert(sqlite3_open(file, &other) == SQLITE_OK);
    assert(sqlite3_prepare_v2(other, query, -1, &s, NULL) == SQLITE_OK);
    assert(sqlite3_step(s) == SQLITE_ROW);
    int n = sqlite3_column_int(s, 0);
    assert(sqlite3_finalize(s) == SQLITE_OK);
    assert(sqlite3_close(other) == SQLITE_OK);
    return n;
}

typedef struct { size_t count; int64_t first; const char *expected; } snapshot;

static bool collect_sql(void *user, int64_t id, const char *text, size_t len)
{
    snapshot *snap = user;
    if (!snap) return false;
    assert(len == strlen(text));
    if (!snap->count) {
        snap->first = id;
        assert(!strcmp(text, snap->expected));
    }
    ++snap->count;
    return true;
}

static void reruns(void)
{
    const char *file = "reruns.db", *path = "/fruit.db", *sql = "select 11;";
    int64_t first, second, id;
    assert(q_record_run(file, "SQLite", path, sql, &first));
    edit(file, "UPDATE history SET pinned=1");
    assert(q_record_run(file, "SQLite", path, "select 22;", &second));
    assert(q_touch_run(file, "SQLite", path, first, sql));
    snapshot snap = { .expected="select 22;" };
    assert(q_load_history(file, "SQLite", path, NULL, collect_sql, &snap));
    assert(snap.count == 2 && snap.first == second);
    assert(q_record_run(file, "SQLite", path, sql, &id));
    snap = (snapshot){ .expected=sql };
    assert(q_load_history(file, "SQLite", path, NULL, collect_sql, &snap));
    assert(snap.count == 2 && snap.first == id);
    assert(value(file, "SELECT count(*) FROM history") == 2);
    assert(value(file, "SELECT pinned FROM history ORDER BY id DESC LIMIT 1") == 1);

    // A pre-existing repeat must not hide the pin on its older copy.
    edit(file, "INSERT INTO history(provider,path,sql) VALUES('SQLite','/fruit.db','select 11;')");
    snap.count = 0;
    assert(q_load_history(file, "SQLite", path, NULL, collect_sql, &snap) && snap.count == 2);
    assert(q_record_run(file, "SQLite", path, sql, &id));
    assert(value(file, "SELECT count(*) FROM history") == 2);
    assert(value(file, "SELECT pinned FROM history ORDER BY id DESC LIMIT 1") == 1);
    // Duplicates must not consume the slots ahead of the second distinct query.
    for (int i = 0; i < Q_HISTORY; ++i)
        edit(file, "INSERT INTO history(provider,path,sql) VALUES('SQLite','/fruit.db','select 11;')");
    snap.count = 0;
    assert(q_load_history(file, "SQLite", path, NULL, collect_sql, &snap) && snap.count == 2);
    assert(q_record_run(file, "SQLite", path, sql, &id));
    assert(q_record_run(file, "Other", path, sql, &id));
    assert(q_record_run(file, "SQLite", "/other.db", sql, &id));
    assert(q_record_run(file, "SQLite", path, "select 11; ", &id));
    assert(q_record_run(file, "SQLite", path, "SELECT 11;", &id));
    edit(file, "CREATE TRIGGER fail_run BEFORE INSERT ON history BEGIN SELECT RAISE(ABORT,'fail'); END");
    assert(!q_record_run(file, "SQLite", path, sql, &id) && !id);
    assert(value(file, "SELECT count(*) FROM history") == 6);
    edit(file, "DROP TRIGGER fail_run");
    assert(q_record_run(file, "SQLite", path, sql, &id));
    snap.count = 0;
    assert(q_load_history(file, "SQLite", path, NULL, collect_sql, &snap));
    assert(snap.count == 4 && snap.first == id);
    assert(value(file, "SELECT count(*) FROM history") == 6);
    assert(value(file, "SELECT pinned FROM history ORDER BY id DESC LIMIT 1") == 1);
}

static void history_prefix(void)
{
    char a[96], b[96];
    memset(a, 'x', 90);
    a[90] = 0;
    strcpy(b, a);
    b[89] = 'y';
    int64_t first, last;
    const char *file = "prefix.db", *path = "/fruit.db";
    assert(q_record_run(file, "SQLite", path, a, &first));
    assert(q_record_run(file, "SQLite", path, b, &last) && first != last);
    assert(q_edit_history(file, "SQLite", path, first, a, false, false));
    q_history_page page = {0};
    snapshot snap = { .expected=b };
    assert(q_load_history(file, "SQLite", path, &page, collect_sql, &snap));
    assert(snap.count == 2 && !page.pinned[0] && page.pinned[1]);
    page.search = "xy";
    snap.count = 0;
    assert(q_load_history(file, "SQLite", path, &page, collect_sql, &snap));
    assert(snap.count == 1 && snap.first == last);
    assert(q_edit_history(file, "SQLite", path, last, b, false, true));
    assert(value(file, "SELECT count(*) FROM history WHERE pinned=1") == 1);
}

static void history_tools(void)
{
    const char *file = "history.db", *path = "/fruit.db", *old = "SELECT '100%_Pear';";
    int64_t id, other, latest;
    assert(q_record_run(file, "SQLite", path, old, &id));
    assert(q_save_scratchpad(file, "SQLite", path, "", old));
    assert(q_record_run(file, "SQLite", "/other.db", old, &other));
    assert(q_record_run(file, "Other", path, old, &other));
    // Exercise the v1 upgrade with a name collision and a subsequent retry.
    edit(file, "DROP INDEX history_pins; DROP INDEX history_prefix; PRAGMA user_version=1;");
    q_history_page page = {0};
    snapshot snap = { .expected=old };
    assert(!q_load_history(file, "SQLite", path, &page, collect_sql, &snap));
    assert(value(file, "PRAGMA user_version") == 1);
    edit(file, "DROP TABLE retention");
    assert(q_load_history(file, "SQLite", path, &page, collect_sql, &snap));
    assert(value(file, "PRAGMA user_version") == 2 && snap.count == 1 && page.enabled);
    assert(!page.more && !page.pinned[0] && page.period == Q_FOREVER);
    assert(q_edit_history(file, "SQLite", path, id, old, false, false));
    assert(!q_edit_history(file, "SQLite", path, id, old, false, true));
    assert(!q_edit_history(file, "Other", path, id, old, true, true));
    assert(!q_edit_history(file, "SQLite", path, id, "wrong", true, true));
    for (int i = 1; i <= Q_HISTORY; ++i) {
        char text[48];
        snprintf(text, sizeof(text), "SELECT %d", i);
        assert(q_record_run(file, "SQLite", path, text, &latest));
    }
    snap = (snapshot){ .expected="SELECT 20" };
    assert(q_load_history(file, "SQLite", path, &page, collect_sql, &snap));
    assert(page.more && snap.count == Q_HISTORY && snap.first == latest);
    page.offset = Q_HISTORY;
    snap = (snapshot){ .expected=old };
    assert(q_load_history(file, "SQLite", path, &page, collect_sql, &snap));
    assert(!page.more && snap.count == 1 && page.pinned[0]);
    page = (q_history_page){ .search="%_pEaR" };
    snap.count = 0;
    assert(q_load_history(file, "SQLite", path, &page, collect_sql, &snap) && snap.count == 1);
    page.search = "%xpear";
    snap.count = 0;
    assert(q_load_history(file, "SQLite", path, &page, collect_sql, &snap) && !snap.count);
    page = (q_history_page){ .pins_only=true };
    assert(q_load_history(file, "SQLite", path, &page, collect_sql, &snap) && snap.count == 1);
    int64_t promoted;
    assert(q_record_run(file, "SQLite", path, old, &promoted) && promoted != id);
    assert(!q_edit_history(file, "SQLite", path, id, old, true, true));
    edit(file, "UPDATE history SET last_used=1");
    assert(q_touch_run(file, "SQLite", path, latest, "SELECT 20"));
    edit(file, "CREATE TRIGGER refuse BEFORE DELETE ON history BEGIN SELECT RAISE(ABORT,'fail'); END");
    assert(!q_set_retention(file, "SQLite", path, Q_FOREVER, Q_MONTH));
    assert(!value(file, "SELECT count(*) FROM retention"));
    edit(file, "DROP TRIGGER refuse");
    assert(q_set_retention(file, "SQLite", path, Q_FOREVER, Q_MONTH));
    assert(!q_set_retention(file, "SQLite", path, Q_FOREVER, Q_DAY));
    assert(value(file, "SELECT count(*) FROM history") == 4);
    assert(q_edit_history(file, "SQLite", path, promoted, old, true, false));
    page = (q_history_page){0};
    snap.count = 0;
    assert(q_load_history(file, "SQLite", path, &page, collect_sql, &snap));
    assert(page.period == Q_MONTH && snap.count == 2 && !page.pinned[0]);
    edit(file, "UPDATE history SET last_used=1; UPDATE settings SET save_history=0");
    snap.count = 0;
    assert(q_load_history(file, "SQLite", path, &page, collect_sql, &snap));
    assert(!page.enabled && !snap.count && value(file, "SELECT count(*) FROM history") == 4);
    assert(!q_set_retention(file, "SQLite", path, Q_MONTH, Q_WEEK));
    assert(!q_edit_history(file, "SQLite", path, promoted, old, false, true));
    edit(file, "UPDATE settings SET save_history=1");
    assert(q_load_history(file, "SQLite", path, &page, collect_sql, &snap) && !snap.count);
    assert(value(file, "SELECT count(*) FROM history") == 2);
    assert(q_set_retention(file, "SQLite", path, Q_MONTH, Q_FOREVER));
    assert(q_record_run(file, "SQLite", path, old, &id));
    edit(file, "UPDATE history SET pinned=1 WHERE provider='SQLite' AND path='/fruit.db';"
               "INSERT INTO history(provider,path,sql) SELECT provider,path,sql FROM history WHERE pinned=1");
    page.pins_only = true;
    assert(q_load_history(file, "SQLite", path, &page, collect_sql, &snap));
    assert(snap.count == 1 && snap.first != id && page.pinned[0]);
    assert(q_edit_history(file, "SQLite", path, snap.first, old, true, true));
    assert(value(file, "SELECT count(*) FROM history") == 2);
    snap.count = 0;
    assert(q_load_scratchpad(file, "SQLite", path, collect_sql, &snap) && snap.count == 1);
}

static void workspace(void)
{
    const char *file = "old.db", *path = "/home/O'Brien/fruit.db", *other = "/home/fruit.db";
    const char *query = "SELECT '梨',\n'it''s fruit';";
    const char *legacy =
        "CREATE TABLE recents(id INTEGER PRIMARY KEY,provider TEXT NOT NULL,"
        "path TEXT NOT NULL,UNIQUE(provider,path)); PRAGMA application_id=0x51525931;"
        "INSERT INTO recents VALUES(1,'SQLite','/home/fruit.db');";
    edit(file, legacy);
    q_recents list;
    assert(q_recent_dbs(file, "SQLite", &list) && list.count == 1);
    assert(!strcmp(list.paths[0], other) && value(file, "PRAGMA user_version") == 2);

    int64_t first, id;
    assert(q_save_scratchpad(file, "SQLite", path, "", query));
    assert(q_record_run(file, "SQLite", path, query, &first) && first > 0);
    edit(file, "UPDATE history SET pinned=1,last_used=1");
    assert(q_record_run(file, "SQLite", path, query, &id) && id == first);
    assert(value(file, "SELECT count(*) FROM history WHERE last_used>1 AND pinned=1") == 1);
    assert(q_record_run(file, "SQLite", path, "bad SQL", &id) && id > first);
    edit(file, "UPDATE history SET last_used=1");
    assert(!q_touch_run(file, "SQLite", other, first, query));
    assert(!q_touch_run(file, "SQLite", path, first, "stale"));
    assert(q_touch_run(file, "SQLite", path, first, query));
    assert(value(file, "SELECT count(*) FROM history WHERE last_used>1") == 1);
    snapshot snap = { .expected="bad SQL" };
    assert(q_load_history(file, "SQLite", path, NULL, collect_sql, &snap));
    assert(snap.count == 2 && snap.first == id);
    snap.count = 0;
    assert(q_load_history(file, "SQLite", other, NULL, collect_sql, &snap) && !snap.count);
    assert(q_load_history(file, "Other", path, NULL, collect_sql, &snap) && !snap.count);
    assert(q_load_scratchpad(file, "Other", path, collect_sql, &snap) && !snap.count);
    assert(q_load_scratchpad(file, "SQLite", other, collect_sql, &snap) && !snap.count);
    assert(!q_load_history(file, "SQLite", path, NULL, collect_sql, NULL));
    assert(q_remember_db(file, "SQLite", path));
    for (int i = 0; i <= Q_HISTORY; ++i) {
        char sql[48];
        snprintf(sql, sizeof(sql), "select %d", i);
        assert(q_record_run(file, "SQLite", path, sql, &id));
        snprintf(sql, sizeof(sql), "/home/other%d.db", i);
        assert(q_remember_db(file, "SQLite", sql));
    }
    snap.expected = "select 20";
    assert(q_load_history(file, "SQLite", path, NULL, collect_sql, &snap));
    assert(snap.count == Q_HISTORY && snap.first == id);
    assert(value(file, "SELECT count(*) FROM history") == Q_HISTORY + 3);
    // Repeat a run that has fallen out of the visible list.
    assert(q_record_run(file, "SQLite", path, query, &id));
    assert(value(file, "SELECT count(*) FROM history") == Q_HISTORY + 3);
    snap = (snapshot){ .expected=query };
    assert(q_load_history(file, "SQLite", path, NULL, collect_sql, &snap));
    assert(snap.count == Q_HISTORY && snap.first == id);
    snap = (snapshot){ .expected=query };
    assert(q_load_scratchpad(file, "SQLite", path, collect_sql, &snap) && snap.count == 1);
    edit(file, "UPDATE settings SET save_history=0");
    snap.count = 0;
    assert(q_record_run(file, "SQLite", path, "private", &id) && !id);
    assert(q_load_history(file, "SQLite", path, NULL, collect_sql, &snap) && !snap.count);
    assert(!q_save_scratchpad(file, "SQLite", path, query, "private"));
    assert(!q_save_scratchpad(file, "SQLite", path, "", "private"));
    assert(!value(file, "SELECT count(*) FROM history WHERE sql='private'"));
    edit(file, "UPDATE settings SET save_history=1");
    assert(!q_save_scratchpad(file, "SQLite", path, "", "stale window"));
    assert(!q_save_scratchpad(file, "SQLite", path, "old", ""));
    assert(!q_save_scratchpad(file, "SQLite", path, "old", "overwrite"));
    sqlite3 *busy = NULL;
    assert(sqlite3_open(file, &busy) == SQLITE_OK);
    assert(sqlite3_exec(busy, "BEGIN EXCLUSIVE", NULL, NULL, NULL) == SQLITE_OK);
    assert(!q_record_run(file, "SQLite", path, "locked", &id) && !id);
    assert(!q_save_scratchpad(file, "SQLite", path, query, "locked"));
    assert(sqlite3_close(busy) == SQLITE_OK);
    assert(q_load_scratchpad(file, "SQLite", path, collect_sql, &snap) && snap.count == 1);

    static char big[Q_SQL_LIMIT+2];
    memset(big, 'x', Q_SQL_LIMIT+1);
    assert(!q_save_scratchpad(file, "SQLite", path, query, big));
    assert(!q_record_run(file, "SQLite", path, big, &id));
    big[Q_SQL_LIMIT] = 0;
    assert(q_save_scratchpad(file, "SQLite", path, query, big));
    snap = (snapshot){ .expected=big };
    assert(q_load_scratchpad(file, "SQLite", path, collect_sql, &snap) && snap.count == 1);
    assert(q_save_scratchpad(file, "SQLite", path, big, ""));
    snap.count = 0;
    assert(q_load_scratchpad(file, "SQLite", path, collect_sql, &snap) && !snap.count);
    edit(file, "UPDATE history SET sql='before'||char(0)||'after'");
    assert(!q_load_history(file, "SQLite", path, NULL, collect_sql, &snap) && !snap.count);

    edit("collision.db", legacy);
    edit("collision.db", "CREATE TABLE history(keep)");
    assert(!q_record_run("collision.db", "SQLite", path, query, &id));
    assert(value("collision.db", "PRAGMA user_version") == 0);
    assert(!value("collision.db", "SELECT count(*) FROM sqlite_schema WHERE name='settings'"));
    assert(value("collision.db", "SELECT count(*) FROM recents") == 1);
    edit(file, "PRAGMA user_version=3");
    assert(!q_save_scratchpad(file, "SQLite", path, "", query));
    assert(!q_remember_db(file, "SQLite", path));
    assert(value(file, "PRAGMA user_version") == 3);
    assert(!q_record_run("unrelated.db", "SQLite", path, query, &id));
    assert(!q_save_scratchpad(file, "SQLite", "relative", "", query));
}

static void workspace_visit(void)
{
    const char *file = "visits.db", *self = "/home/.quarry.db";
    char error[Q_ERROR];
    q_recents list;
    assert(q_remember_db(file, "SQLite", "/home/fruit.db"));
    db = provider->connect(file, false, error);
    assert(db && sql("PRAGMA locking_mode=EXCLUSIVE; BEGIN EXCLUSIVE; COMMIT"));
    assert(!q_remember_db(file, "SQLite", self));
    assert(q_sqlite_remember_workspace(db, self));
    assert(!provider->transaction(db));
    assert(q_sqlite_workspace_recents(db, &list) && list.count == 2);
    assert(!strcmp(list.paths[0], self));
    provider->disconnect(db);

    // Switch to fruit, restart, then reopen the workspace from the menu.
    assert(q_remember_db(file, "SQLite", "/home/fruit.db"));
    assert(q_recent_dbs(file, "SQLite", &list) && list.count == 2);
    assert(!strcmp(list.paths[0], "/home/fruit.db") && !strcmp(list.paths[1], self));
    db = provider->connect(file, false, error);
    assert(db && q_sqlite_remember_workspace(db, list.paths[1]));
    assert(q_sqlite_workspace_recents(db, &list) && list.count == 2);
    assert(!strcmp(list.paths[0], self));
    provider->disconnect(db);
    assert(!value(file, "SELECT count(*) FROM history"));

    // If trimming fails, the insertion must roll back without closing the session.
    for (int i = 0; i < Q_RECENTS; ++i) {
        char path[50];
        snprintf(path, sizeof(path), "/home/%d.db", i);
        assert(q_remember_db(file, "SQLite", path));
    }
    db = provider->connect(file, false, error);
    assert(db && sql("CREATE TRIGGER keep BEFORE DELETE ON recents "
                     "BEGIN SELECT raise(ABORT,'keep'); END"));
    assert(!q_sqlite_remember_workspace(db, self) && !provider->transaction(db));
    assert(q_sqlite_workspace_recents(db, &list) && list.count == Q_RECENTS);
    char newest[50];
    snprintf(newest, sizeof(newest), "/home/%d.db", Q_RECENTS - 1);
    assert(!strcmp(list.paths[0], newest));
    assert(!strcmp(list.paths[Q_RECENTS-1], "/home/0.db"));
    assert(sql("DROP TRIGGER keep") && q_sqlite_remember_workspace(db, self));
    provider->disconnect(db);
    assert(value(file, "SELECT count(*) FROM recents") == Q_RECENTS);
}

static void shared_workspace(void)
{
    const char *file = "shared.db";
    char error[Q_ERROR];
    q_recents list;
    assert(q_remember_db(file, "SQLite", "/home/apples.db"));
    assert(q_remember_db(file, "SQLite", "/home/pears.db"));
    assert(q_remember_db(file, "Other", "/home/ignored.db"));
    db = provider->connect(file, false, error);
    assert(db && sql("PRAGMA locking_mode=EXCLUSIVE; BEGIN EXCLUSIVE; COMMIT"));
    // A fresh workspace open cannot read through this lease. The menu
    // must also ignore objects created in the editor's temp schema.
    assert(!q_recent_dbs(file, "SQLite", &list));
    assert(sql("CREATE TEMP TABLE recents(dummy); PRAGMA query_only=ON"));
    assert(q_sqlite_workspace_recents(db, &list) && list.count == 2);
    assert(!strcmp(list.paths[0], "/home/pears.db"));
    assert(!strcmp(list.paths[1], "/home/apples.db"));
    assert(!q_sqlite_remember_workspace(db, "/home/.quarry.db"));
    assert(!provider->transaction(db));
    assert(sql("PRAGMA query_only") && !strcmp(result.cells[0][0].text, "1"));
    assert(sql("PRAGMA query_only=OFF; BEGIN; DELETE FROM main.recents"));
    assert(!q_sqlite_workspace_recents(db, &list) && !list.count);
    assert(!q_sqlite_remember_workspace(db, "/home/.quarry.db"));
    assert(provider->transaction(db));
    assert(sql("SELECT count(*) FROM main.recents") && !strcmp(result.cells[0][0].text, "0"));
    transact(Q_ROLLBACK);
    assert(q_sqlite_workspace_recents(db, &list) && list.count == 2);
    assert(sql("BEGIN; UPDATE settings SET save_history=0;"
               "DELETE FROM main.recents WHERE path='/home/pears.db'; COMMIT"));
    assert(q_sqlite_workspace_recents(db, &list) && list.count == 1);
    assert(!strcmp(list.paths[0], "/home/apples.db"));
    assert(!sqlite3_next_stmt(db, NULL));
    provider->disconnect(db);
    int64_t id;
    assert(q_record_run(file, "SQLite", "/home/apples.db", "select 1", &id) && !id);
    assert(!value(file, "SELECT count(*) FROM history"));

    edit("legacy.db", "PRAGMA application_id=0x51525931;"
         "CREATE TABLE recents(id INTEGER PRIMARY KEY,provider TEXT,path TEXT);"
         "INSERT INTO recents VALUES(1,'SQLite','/home/test.db')");
    db = provider->connect("legacy.db", false, error);
    assert(db && q_sqlite_workspace_recents(db, &list) && list.count == 1);
    assert(sql("CREATE TEMP TABLE recents(dummy)"));
    assert(q_sqlite_remember_workspace(db, "/home/.quarry.db"));
    assert(q_sqlite_workspace_recents(db, &list) && list.count == 2);
    assert(!strcmp(list.paths[0], "/home/.quarry.db"));
    assert(sql("PRAGMA user_version") && !strcmp(result.cells[0][0].text, "0"));
    assert(sql("PRAGMA user_version=3"));
    assert(!q_sqlite_remember_workspace(db, "/home/.quarry.db"));
    assert(!q_sqlite_workspace_recents(db, &list) && !list.count);
    assert(sql("PRAGMA user_version=1; PRAGMA application_id=0"));
    assert(!q_sqlite_remember_workspace(db, "/home/.quarry.db"));
    assert(!q_sqlite_workspace_recents(db, &list) && !list.count);
    assert(sql("PRAGMA application_id=0x51525931; DROP TABLE main.recents"));
    assert(!q_sqlite_remember_workspace(db, "/home/.quarry.db"));
    assert(!q_sqlite_workspace_recents(db, &list) && !list.count);
    assert(sql("SELECT 42") && !strcmp(result.cells[0][0].text, "42"));
    provider->disconnect(db);
}

int main(void)
{
    recent_databases();
    history_prefix();
    history_tools();
    reruns();
    workspace();
    workspace_visit();
    shared_workspace();
    char error[Q_ERROR];
    assert(!provider->connect("new.db", false, error));
    db = provider->connect("new.db", true, error);
    assert(db && !provider->transaction(db));
    assert(sql("CREATE TABLE fruit(name TEXT, n INT);"
               "CREATE INDEX idx ON fruit(n);"
               "CREATE VIEW stock AS SELECT * FROM fruit;"
               "CREATE TRIGGER fruit AFTER INSERT ON fruit BEGIN "
               "UPDATE fruit SET n=n+1 WHERE rowid=new.rowid; END;"
               "INSERT INTO fruit VALUES ('a;b',4); -- ;\n"
               "SELECT * FROM fruit; /* tail */"));
    assert(result.statements == 6 && result.changes == 2 && result.total == 1);
    assert(!strcmp(result.cells[0][1].text, "5"));
    assert(sql("CREATE TABLE \"O'Brien\"(price INT)"));
    provider->catalog(db, &schema);
    assert(schema.count == 5 && !*schema.error);
    for (unsigned i = 0; i < schema.count; i++) {
        q_object *obj = &schema.objects[i];
        assert(provider->execute(db, Q_DESCRIBE, NULL, obj, &result, NULL, NULL));
        assert(result.rows && result.columns == (obj->relation ? 6 : 3));
        if (!obj->relation) assert(result.rows == 1 && !strcmp(result.cells[0][0].text, obj->kind));
        if (!strcmp(obj->name, "O'Brien")) assert(!strcmp(result.cells[0][0].text,"price"));
    }
    transact(Q_BEGIN);
    assert(sql("DELETE FROM fruit"));
    transact(Q_ROLLBACK);
    assert(sql("SELECT * FROM fruit") && result.total == 1);
    transact(Q_BEGIN);
    assert(sql("INSERT INTO fruit VALUES ('Pear',7)"));
    transact(Q_COMMIT);
    assert(!sql("select 1; select missing; delete from fruit"));
    assert(result.statements == 1 && strstr(result.error, "Statement 2"));
    assert(!q_csv(&result, collect, &used));
    assert(!sql("-- no statement"));
    assert(sql("select name from fruit where 0") && result.columns == 1 && !result.rows);
    assert(sql("SELECT 'a,\"'||char(10)||'b' AS a, NULL AS b, '' AS c, x'00FF' AS d"));
    assert(!q_csv(&result, collect, NULL));
    assert(q_csv(&result, collect, &used));
    assert(!strcmp(csv,"\"a\",\"b\",\"c\",\"d\"\r\n\"a,\"\"\nb\",,\"\",\"X'00FF'\"\r\n"));
    assert(sql("SELECT zeroblob(3000)") && result.clipped);
    assert(sql("SELECT char(0)") && result.clipped);
    assert(sql("SELECT 1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17") && result.clipped);
    assert(sql("WITH RECURSIVE t(i) AS (VALUES(0) UNION ALL SELECT i+1 FROM t WHERE i<1100)"
               " SELECT i FROM t"));
    assert(result.rows == Q_ROWS && result.total == 1101 && result.clipped);
    assert(!q_csv(&result, collect, &used));
    int polls = 0;
    assert(!provider->execute(db, Q_SQL, "WITH RECURSIVE n(x) AS (VALUES(1) UNION ALL "
        "SELECT x+1 FROM n) SELECT sum(x) FROM n", NULL, &result, stop, &polls));
    assert(strstr(result.error, "cancelled"));
    assert(sql("SELECT count(*) FROM fruit") && !strcmp(result.cells[0][0].text, "2"));
    provider->disconnect(db);
    db = provider->connect("new.db", false, error);
    assert(db && sql("PRAGMA integrity_check") && !strcmp(result.cells[0][0].text, "ok"));
    provider->disconnect(db);
    puts("Quarry host tests passed");
}
