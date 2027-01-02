#include "workspace.h"
#include "provider.h"
#include <sqlite3.h>

enum { WORKSPACE_ID = 0x51525931, WORKSPACE_VERSION = 1 };

static bool scalar(sqlite3 *db, const char *sql, int *value)
{
    sqlite3_stmt *s = NULL;
    if (sqlite3_prepare_v2(db, sql, -1, &s, NULL) != SQLITE_OK) return false;
    bool ok = sqlite3_step(s) == SQLITE_ROW;
    if (ok) *value = sqlite3_column_int(s, 0);
    return sqlite3_finalize(s) == SQLITE_OK && ok;
}

// S.4.1 workspaces have the QRY1 application ID and user_version zero.
// Install the new tables in the caller's transaction. A collision or a
// failed first write rolls the entire upgrade back, including the version.
static bool initialize(sqlite3 *db)
{
    int id, version, occupied;
    if (!scalar(db, "PRAGMA application_id", &id) ||
        !scalar(db, "PRAGMA user_version", &version)) return false;
    if (id == WORKSPACE_ID) {
        if (version != 0) return version == WORKSPACE_VERSION;
        if (!scalar(db, "SELECT EXISTS(SELECT id,provider,path FROM recents)", &occupied))
            return false;
    } else {
        if (id || version ||
            !scalar(db, "SELECT EXISTS(SELECT 1 FROM main.sqlite_schema)", &occupied) || occupied)
            return false;
        if (sqlite3_exec(db,
            "CREATE TABLE recents (id INTEGER PRIMARY KEY, provider TEXT NOT NULL,"
            " path TEXT NOT NULL, UNIQUE(provider,path));"
            "PRAGMA application_id=0x51525931", NULL, NULL, NULL) != SQLITE_OK) return false;
    }
    // Recents are evicted independently. Neither SQL table depends on a
    // recent row, whose ID also changes each time a database is reopened.
    return sqlite3_exec(db,
        "CREATE TABLE settings (id INTEGER PRIMARY KEY CHECK(id=1),"
        " save_history INTEGER NOT NULL CHECK(save_history IN (0,1))) STRICT;"
        "INSERT INTO settings VALUES(1,1);"
        "CREATE TABLE scratchpads (provider TEXT NOT NULL, path TEXT NOT NULL,"
        " sql TEXT NOT NULL, PRIMARY KEY(provider,path)) STRICT;"
        "CREATE TABLE history (id INTEGER PRIMARY KEY AUTOINCREMENT,"
        " provider TEXT NOT NULL, path TEXT NOT NULL, sql TEXT NOT NULL,"
        " last_used INTEGER NOT NULL DEFAULT (unixepoch()),"
        " pinned INTEGER NOT NULL DEFAULT 0 CHECK(pinned IN (0,1))) STRICT;"
        "CREATE INDEX history_target ON history(provider,path,id DESC);"
        "PRAGMA user_version=1", NULL, NULL, NULL) == SQLITE_OK;
}

static sqlite3 *open_workspace(const char *file)
{
    if (!file || !*file) return NULL;
    sqlite3 *db = NULL;
    if (sqlite3_open_v2(file, &db, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, NULL) == SQLITE_OK &&
        sqlite3_exec(db, "PRAGMA trusted_schema=OFF; BEGIN IMMEDIATE", NULL, NULL, NULL) == SQLITE_OK && initialize(db))
        return db;
    sqlite3_close(db);
    return NULL;
}

static bool finish(sqlite3 *db, bool ok)
{
    // Closing rolls back unfinished work, including a failed first insertion.
    if (ok) ok = sqlite3_exec(db, "COMMIT", NULL, NULL, NULL) == SQLITE_OK;
    return sqlite3_close(db) == SQLITE_OK && ok;
}

static bool prepare(sqlite3 *db, sqlite3_stmt **s, const char *sql, const char *provider)
{
    return provider && *provider && sqlite3_prepare_v2(db, sql, -1, s, NULL) == SQLITE_OK &&
           sqlite3_bind_text(*s, 1, provider, -1, SQLITE_STATIC) == SQLITE_OK;
}

static bool valid_path(const char *path)
{
    if (!path || path[0] != '/') return false;
    for (size_t n = 1; n < Q_PATH; ++n) if (!path[n]) return true;
    return false;
}

static bool target(sqlite3 *db, sqlite3_stmt **s, const char *sql,
                   const char *provider, const char *path)
{
    return prepare(db, s, sql, provider) &&
           sqlite3_bind_text(*s, 2, path, -1, SQLITE_STATIC) == SQLITE_OK;
}

static bool remember_path(sqlite3 *db, const char *provider, const char *path)
{
    sqlite3_stmt *s = NULL;
    // A fresh rowid on every visit gives a stable order even for opens in
    // the same clock tick. Eviction affects the recent list for this provider.
    bool ok = target(db, &s, "INSERT OR REPLACE INTO main.recents(provider,path) VALUES(?1,?2)", provider, path) &&
              sqlite3_step(s) == SQLITE_DONE;
    ok = sqlite3_finalize(s) == SQLITE_OK && ok;
    if (ok) {
        ok = prepare(db, &s,
            "DELETE FROM main.recents WHERE id IN (SELECT id FROM main.recents WHERE provider=?1"
            " ORDER BY id DESC LIMIT -1 OFFSET ?2)", provider) &&
            sqlite3_bind_int(s, 2, Q_RECENTS) == SQLITE_OK && sqlite3_step(s) == SQLITE_DONE;
        ok = sqlite3_finalize(s) == SQLITE_OK && ok;
    }
    return ok;
}

bool q_remember_db(const char *workspace, const char *provider, const char *path)
{
    if (!valid_path(path)) return false;
    sqlite3 *db = open_workspace(workspace);
    if (!db) return false;
    return finish(db, remember_path(db, provider, path));
}

// Read main explicitly. A user's TEMP table can have the same name.
static bool read_recents(sqlite3 *db, const char *provider, q_recents *out)
{
    sqlite3_stmt *s = NULL;
    bool ok = prepare(db, &s,
        "SELECT path FROM main.recents WHERE provider=?1 ORDER BY id DESC LIMIT ?2", provider) &&
        sqlite3_bind_int(s, 2, Q_RECENTS) == SQLITE_OK;
    size_t count = 0;
    while (ok) {
        int rc = sqlite3_step(s);
        if (rc == SQLITE_DONE) break;
        if (rc != SQLITE_ROW || count >= Q_RECENTS) { ok = false; break; }
        const unsigned char *text = sqlite3_column_text(s, 0);
        int n = sqlite3_column_bytes(s, 0);
        if (!text || n < 1 || n >= Q_PATH || text[0] != '/') continue;
        int i = 0;
        for (; i < n && text[i]; i++) out->paths[count][i] = (char)text[i];
        if (i != n) continue;
        out->paths[count++][n] = 0;
    }
    if (sqlite3_finalize(s) != SQLITE_OK || !ok) return false;
    out->count = count;
    return true;
}

bool q_recent_dbs(const char *workspace, const char *provider, q_recents *out)
{
    out->count = 0;
    sqlite3 *db = open_workspace(workspace);
    if (!db) return false;
    bool ok = read_recents(db, provider, out);
    if (finish(db, ok)) return true;
    out->count = 0;
    return false;
}

// A file at the workspace path may be unrelated or from a newer Quarry.
// Recognize both supported versions without initializing or migrating it.
static bool active_workspace(sqlite3 *db)
{
    int id, version;
    return db && sqlite3_get_autocommit(db) &&
           scalar(db, "PRAGMA main.application_id", &id) && id == WORKSPACE_ID &&
           scalar(db, "PRAGMA main.user_version", &version) &&
           (version == 0 || version == WORKSPACE_VERSION);
}

bool q_sqlite_remember_workspace(sqlite3 *db, const char *path)
{
    // Record the visit on connect, before the editor can start a transaction.
    // The workspace already holds the file lease, so use that same handle.
    if (!valid_path(path) || !active_workspace(db) ||
        sqlite3_exec(db, "BEGIN IMMEDIATE", NULL, NULL, NULL) != SQLITE_OK) return false;
    if (remember_path(db, q_sqlite.name, path) &&
        sqlite3_exec(db, "COMMIT", NULL, NULL, NULL) == SQLITE_OK) return true;
    if (!sqlite3_get_autocommit(db))
        sqlite3_exec(db, "ROLLBACK", NULL, NULL, NULL);
    return false;
}

bool q_sqlite_workspace_recents(sqlite3 *session, q_recents *out)
{
    out->count = 0;
    return active_workspace(session) && read_recents(session, q_sqlite.name, out);
}

static bool valid_sql(const char *sql)
{
    if (!sql) return false;
    for (size_t n = 0; n <= Q_SQL_LIMIT; ++n) if (!sql[n]) return true;
    return false;
}

static bool history_setting(sqlite3 *db, int *enabled)
{
    return scalar(db, "SELECT save_history FROM settings WHERE id=1", enabled) &&
           (*enabled == 0 || *enabled == 1);
}

static bool load_text(const char *workspace, const char *provider, const char *path,
                      bool history, q_text_reader read, void *user)
{
    if (!valid_path(path) || !read) return false;
    sqlite3 *db = open_workspace(workspace);
    if (!db) return false;
    int enabled;
    if (history) {
        if (!history_setting(db, &enabled)) return finish(db, false);
        if (!enabled) return finish(db, true);
    }
    sqlite3_stmt *s = NULL;
    const char *query = history ?
        // Older workspaces can contain several runs of the same SQL.
        // Filter before LIMIT so they do not crowd out distinct queries.
        "SELECT h.id,h.sql FROM history h WHERE h.provider=?1 AND h.path=?2"
        " AND NOT EXISTS(SELECT 1 FROM history newer WHERE newer.provider=?1"
        " AND newer.path=?2 AND newer.id>h.id AND newer.sql=h.sql)"
        " ORDER BY h.id DESC LIMIT ?3" :
        "SELECT 0,sql FROM scratchpads WHERE provider=?1 AND path=?2";
    bool ok = target(db, &s, query, provider, path) &&
              (!history || sqlite3_bind_int(s, 3, Q_HISTORY) == SQLITE_OK);
    while (ok) {
        int rc = sqlite3_step(s);
        if (rc == SQLITE_DONE) break;
        if (rc != SQLITE_ROW || sqlite3_column_type(s, 1) != SQLITE_TEXT) {
            ok = false;
            break;
        }
        const char *sql = (const char *)sqlite3_column_text(s, 1);
        int bytes = sqlite3_column_bytes(s, 1);
        // Never offer a truncated statement for recall, even if the
        // workspace was edited with another SQLite client.
        if (!sql || bytes < 1 || bytes > Q_SQL_LIMIT) { ok = false; break; }
        int i = 0;
        while (i < bytes && sql[i]) ++i;
        ok = i == bytes && read(user, sqlite3_column_int64(s, 0), sql, (size_t)bytes);
    }
    ok = sqlite3_finalize(s) == SQLITE_OK && ok;
    return finish(db, ok);
}

bool q_load_history(const char *workspace, const char *provider, const char *path,
                    q_text_reader read, void *user)
{
    return load_text(workspace, provider, path, true, read, user);
}

bool q_load_scratchpad(const char *workspace, const char *provider, const char *path,
                       q_text_reader read, void *user)
{
    return load_text(workspace, provider, path, false, read, user);
}

bool q_save_scratchpad(const char *workspace, const char *provider, const char *path,
                       const char *previous, const char *sql)
{
    if (!valid_path(path) || !valid_sql(previous) || !valid_sql(sql)) return false;
    if (!*previous && !*sql) return true;
    sqlite3 *db = open_workspace(workspace);
    if (!db) return false;
    int enabled;
    if (*sql && (!history_setting(db, &enabled) || !enabled)) return finish(db, false);

    // Two disconnected windows can edit the same draft. Match the text we
    // read so a later save in another window survives a stale update.
    const char *query = !*previous ?
        "INSERT INTO scratchpads(provider,path,sql) VALUES(?1,?2,?3)" :
        *sql ? "UPDATE scratchpads SET sql=?3 WHERE provider=?1 AND path=?2 AND sql=?4" :
               "DELETE FROM scratchpads WHERE provider=?1 AND path=?2 AND sql=?3";
    sqlite3_stmt *s = NULL;
    bool ok = target(db, &s, query, provider, path) &&
              sqlite3_bind_text(s, 3, *sql ? sql : previous, -1, SQLITE_STATIC) == SQLITE_OK &&
              (!*sql || !*previous ||
               sqlite3_bind_text(s, 4, previous, -1, SQLITE_STATIC) == SQLITE_OK) &&
              sqlite3_step(s) == SQLITE_DONE && sqlite3_changes(db) == 1;
    ok = sqlite3_finalize(s) == SQLITE_OK && ok;
    return finish(db, ok);
}

static bool touch(sqlite3 *db, const char *provider, const char *path, int64_t id, const char *sql)
{
    sqlite3_stmt *s = NULL;
    bool ok = target(db, &s,
        "UPDATE history SET last_used=unixepoch() WHERE provider=?1 AND path=?2 AND id=?3 AND sql=?4",
        provider, path) && sqlite3_bind_int64(s, 3, id) == SQLITE_OK &&
        sqlite3_bind_text(s, 4, sql, -1, SQLITE_STATIC) == SQLITE_OK &&
        sqlite3_step(s) == SQLITE_DONE && sqlite3_changes(db) == 1;
    ok = sqlite3_finalize(s) == SQLITE_OK && ok;
    return ok;
}

bool q_touch_run(const char *workspace, const char *provider, const char *path,
                 int64_t id, const char *sql)
{
    if (!valid_path(path) || !valid_sql(sql) || !id) return false;
    sqlite3 *db = open_workspace(workspace);
    if (!db) return false;
    int enabled;
    bool ok = history_setting(db, &enabled) && (!enabled || touch(db, provider, path, id, sql));
    return finish(db, ok);
}

bool q_record_run(const char *workspace, const char *provider, const char *path,
                  const char *sql, int64_t *id)
{
    *id = 0;
    if (!valid_path(path) || !valid_sql(sql) || !*sql) return false;
    sqlite3 *db = open_workspace(workspace);
    if (!db) return false;
    int enabled;
    if (!history_setting(db, &enabled)) return finish(db, false);
    if (!enabled) return finish(db, true);

    // The list may be stale or the match may be outside its display limit.
    // Fold older copies into the newest run under the same write lease.
    sqlite3_stmt *s = NULL;
    bool ok = target(db, &s,
        "SELECT count(*),max(pinned),max(id),"
        " (SELECT max(id) FROM history WHERE provider=?1 AND path=?2)"
        " FROM history WHERE provider=?1 AND path=?2 AND sql=?3", provider, path) &&
        sqlite3_bind_text(s, 3, sql, -1, SQLITE_STATIC) == SQLITE_OK &&
        sqlite3_step(s) == SQLITE_ROW;
    int64_t matches = ok ? sqlite3_column_int64(s, 0) : 0;
    int pinned = ok ? sqlite3_column_int(s, 1) : 0;
    int64_t row = ok ? sqlite3_column_int64(s, 2) : 0;
    bool at_head = ok && matches == 1 && row == sqlite3_column_int64(s, 3);
    ok = sqlite3_finalize(s) == SQLITE_OK && ok;
    if (ok && at_head) ok = touch(db, provider, path, row, sql);
    else if (ok) {
        // A fresh ID orders runs even within one second. If insertion
        // fails, closing the workspace rolls back the removal too.
        if (matches) {
            ok = target(db, &s, "DELETE FROM history WHERE provider=?1 AND path=?2 AND sql=?3",
                        provider, path) &&
                 sqlite3_bind_text(s, 3, sql, -1, SQLITE_STATIC) == SQLITE_OK &&
                 sqlite3_step(s) == SQLITE_DONE && sqlite3_changes64(db) == matches;
            ok = sqlite3_finalize(s) == SQLITE_OK && ok;
        }
        if (ok) {
            ok = target(db, &s, "INSERT INTO history(provider,path,sql,pinned) VALUES(?1,?2,?3,?4)",
                        provider, path) &&
                 sqlite3_bind_text(s, 3, sql, -1, SQLITE_STATIC) == SQLITE_OK &&
                 sqlite3_bind_int(s, 4, pinned) == SQLITE_OK &&
                 sqlite3_step(s) == SQLITE_DONE && sqlite3_changes(db) == 1;
            ok = sqlite3_finalize(s) == SQLITE_OK && ok;
            if (ok) row = sqlite3_last_insert_rowid(db);
        }
    }
    if (!finish(db, ok)) return false;
    *id = row;
    return true;
}
