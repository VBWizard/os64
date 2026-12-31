#include "workspace.h"
#include <sqlite3.h>

static bool scalar(sqlite3 *db, const char *sql, int *value)
{
    sqlite3_stmt *s = NULL;
    if (sqlite3_prepare_v2(db, sql, -1, &s, NULL) != SQLITE_OK) return false;
    bool ok = sqlite3_step(s) == SQLITE_ROW;
    if (ok) *value = sqlite3_column_int(s, 0);
    return sqlite3_finalize(s) == SQLITE_OK && ok;
}

// QRY1. Don't install tables in an unrelated database at the workspace path.
static bool initialize(sqlite3 *db)
{
    int id, occupied;
    if (!scalar(db, "PRAGMA application_id", &id)) return false;
    if (id) return id == 0x51525931;
    if (!scalar(db, "SELECT EXISTS(SELECT 1 FROM main.sqlite_schema)", &occupied) || occupied)
        return false;
    return sqlite3_exec(db,
        "CREATE TABLE recents (id INTEGER PRIMARY KEY, provider TEXT NOT NULL,"
        " path TEXT NOT NULL, UNIQUE(provider,path));"
        "PRAGMA application_id=0x51525931", NULL, NULL, NULL) == SQLITE_OK;
}

static sqlite3 *open_workspace(const char *file)
{
    if (!file || !*file) return NULL;
    sqlite3 *db = NULL;
    if (sqlite3_open_v2(file, &db, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, NULL) == SQLITE_OK &&
        sqlite3_exec(db, "BEGIN IMMEDIATE", NULL, NULL, NULL) == SQLITE_OK && initialize(db))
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
    return sqlite3_prepare_v2(db, sql, -1, s, NULL) == SQLITE_OK &&
           sqlite3_bind_text(*s, 1, provider, -1, SQLITE_STATIC) == SQLITE_OK;
}

bool q_remember_db(const char *workspace, const char *provider, const char *path)
{
    if (!path || path[0] != '/') return false;
    size_t n = 0;
    while (n < Q_PATH && path[n]) n++;
    if (n == Q_PATH) return false;
    sqlite3 *db = open_workspace(workspace);
    if (!db) return false;
    sqlite3_stmt *s = NULL;
    // A fresh rowid on every visit gives a stable order even for opens in
    // the same clock tick. Eviction affects the recent list for this provider.
    bool ok = prepare(db, &s, "INSERT OR REPLACE INTO recents(provider,path) VALUES(?1,?2)", provider) &&
              sqlite3_bind_text(s, 2, path, (int)n, SQLITE_STATIC) == SQLITE_OK &&
              sqlite3_step(s) == SQLITE_DONE;
    ok = sqlite3_finalize(s) == SQLITE_OK && ok;
    if (ok) {
        ok = prepare(db, &s,
            "DELETE FROM recents WHERE id IN (SELECT id FROM recents WHERE provider=?1"
            " ORDER BY id DESC LIMIT -1 OFFSET ?2)", provider) &&
            sqlite3_bind_int(s, 2, Q_RECENTS) == SQLITE_OK && sqlite3_step(s) == SQLITE_DONE;
        ok = sqlite3_finalize(s) == SQLITE_OK && ok;
    }
    return finish(db, ok);
}

bool q_recent_dbs(const char *workspace, const char *provider, q_recents *out)
{
    out->count = 0;
    sqlite3 *db = open_workspace(workspace);
    if (!db) return false;
    sqlite3_stmt *s = NULL;
    bool ok = prepare(db, &s,
        "SELECT path FROM recents WHERE provider=?1 ORDER BY id DESC LIMIT ?2", provider) &&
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
    ok = sqlite3_finalize(s) == SQLITE_OK && ok;
    if (!finish(db, ok)) return false;
    out->count = count;
    return true;
}
