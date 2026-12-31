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

int main(void)
{
    recent_databases();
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
