#include "provider.h"
#include <sqlite3.h>

static void *connect_db(const char *path, bool create, char *error)
{
    sqlite3 *db = NULL;
    int flags = SQLITE_OPEN_READWRITE | (create ? SQLITE_OPEN_CREATE : 0);
    int rc = sqlite3_open_v2(path, &db, flags, NULL);
    // Force recovery and schema validation before replacing a working session.
    if (rc == SQLITE_OK)
        rc = sqlite3_exec(db, "SELECT count(*) FROM main.sqlite_schema", NULL, NULL, NULL);
    if (rc == SQLITE_OK) return db;
    sqlite3_snprintf(Q_ERROR, error, "%s", rc == SQLITE_BUSY ? "Database is in use" :
                     db ? sqlite3_errmsg(db) : sqlite3_errstr(rc));
    sqlite3_close(db);
    return NULL;
}

static void disconnect(void *db) { sqlite3_close(db); }
static bool in_transaction(void *db) { return !sqlite3_get_autocommit(db); }

static void catalog(void *session, q_catalog *out)
{
    sqlite3 *db = session;
    sqlite3_stmt *s = NULL;
    out->count = 0;
    out->clipped = false;
    out->error[0] = 0;
    int rc = sqlite3_prepare_v2(db,
        "SELECT type,name,type IN ('table','view') FROM main.sqlite_schema "
        "WHERE name NOT GLOB 'sqlite_*' ORDER BY 3 DESC,type,name COLLATE NOCASE",
        -1, &s, NULL);
    if (rc == SQLITE_OK) {
        while ((rc = sqlite3_step(s)) == SQLITE_ROW) {
            if (out->count == Q_OBJECTS) { out->clipped = true; break; }
            const unsigned char *type = sqlite3_column_text(s, 0);
            const unsigned char *name = sqlite3_column_text(s, 1);
            if (!type || !name) { rc = SQLITE_ERROR; break; }
            q_object *item = &out->objects[out->count];
            if ((size_t)sqlite3_column_bytes(s, 1) >= sizeof(item->name)) {
                out->clipped = true;
                continue;
            }
            sqlite3_snprintf(sizeof(item->kind), item->kind, "%s", type);
            sqlite3_snprintf(sizeof(item->name), item->name, "%s", name);
            sqlite3_snprintf(sizeof(item->label), item->label, "%s   %s", type, name);
            item->relation = sqlite3_column_int(s, 2) != 0;
            out->count++;
        }
    }
    if (rc != SQLITE_DONE && rc != SQLITE_ROW)
        sqlite3_snprintf(Q_ERROR, out->error, "Schema: %s", sqlite3_errmsg(db));
    sqlite3_finalize(s);
}

// Store complete rows within the preview budget. Step beyond the limit:
// statements with RETURNING still need to finish, including any late errors.
static q_cell store(q_result *r, const unsigned char *s, size_t n, bool blob)
{
    static const char hex[] = "0123456789ABCDEF";
    size_t len = blob ? 2 * n + 3 : n;
    if (len > 4096 || len >= sizeof(r->bytes) - r->used) {
        r->clipped = true;
        return (q_cell){"[too large]", false};
    }
    char *p = r->bytes + r->used;
    r->used += len + 1;
    if (blob) {
        p[0] = 'X';
        p[1] = 39;
        for (size_t i = 0; i < n; i++) {
            p[2 + 2*i] = hex[s[i] >> 4];
            p[3 + 2*i] = hex[s[i] & 15];
        }
        p[len-1] = 39;
    } else {
        for (size_t i = 0; i < n; i++) {
            if (!s[i]) r->clipped = true;
            p[i] = s[i] ? (char)s[i] : '?';
        }
    }
    p[len] = 0;
    return (q_cell){p, false};
}

static bool headings(q_result *r, sqlite3_stmt *s)
{
    unsigned n = sqlite3_column_count(s);
    r->total = r->rows = r->used = 0;
    r->columns = n > Q_COLUMNS ? Q_COLUMNS : n;
    r->clipped = n > Q_COLUMNS;
    for (unsigned i = 0; i < r->columns; i++) {
        const char *name = sqlite3_column_name(s, i);
        if (!name) return false;
        size_t length = 0;
        while (name[length]) length++;
        r->heading[i] = store(r, (const unsigned char *)name, length, false);
    }
    return true;
}

static bool capture(q_result *r, sqlite3_stmt *s)
{
    r->total++;
    if (r->rows == Q_ROWS || r->used == sizeof(r->bytes)) {
        r->clipped = true;
        return true;
    }
    for (unsigned i = 0; i < r->columns; i++) {
        int type = sqlite3_column_type(s, i);
        q_cell *cell = &r->cells[r->rows][i];
        if (type == SQLITE_NULL) {
            *cell = (q_cell){"NULL", true};
            continue;
        }
        bool blob = type == SQLITE_BLOB;
        const unsigned char *p = blob ? sqlite3_column_blob(s, i) : sqlite3_column_text(s, i);
        int n = sqlite3_column_bytes(s, i);
        if (!p && (!blob || n || sqlite3_errcode(sqlite3_db_handle(s)) == SQLITE_NOMEM))
            return false;
        *cell = store(r, p, n, blob);
    }
    r->rows++;
    return true;
}

typedef struct { q_cancel cancel; void *user; } progress;
static int stop(void *arg)
{
    progress *p = arg;
    return p->cancel && p->cancel(p->user);
}

static bool execute(void *session, q_operation op, const char *sql, const q_object *obj,
                    q_result *r, q_cancel cancel, void *user)
{
    sqlite3 *db = session;
    switch (op) {
    case Q_SQL: break;
    case Q_BEGIN: sql = "BEGIN"; break;
    case Q_COMMIT: sql = "COMMIT"; break;
    case Q_ROLLBACK: sql = "ROLLBACK"; break;
    case Q_DESCRIBE:
        sql = obj->relation ?
            "SELECT name AS [Column], type AS [Type], [notnull] AS [Required], "
            "dflt_value AS [Default], pk AS [Key], hidden AS [Hidden] "
            "FROM pragma_table_xinfo(?1,'main')" :
            "SELECT type AS [Type], tbl_name AS [Table], sql AS [Definition] "
            "FROM main.sqlite_schema WHERE name=?1 AND type=?2";
        break;
    }
    r->columns = r->statements = r->rows = r->total = r->used = 0;
    r->error[0] = 0;
    r->clipped = false;
    sqlite3_int64 initial = sqlite3_total_changes64(db);
    progress p = {cancel, user};
    sqlite3_progress_handler(db, 2000, stop, &p);
    int rc = SQLITE_OK;
    while (*sql) {
        if (stop(&p)) { rc = SQLITE_INTERRUPT; break; }
        sqlite3_stmt *s = NULL;
        const char *tail = NULL;
        rc = sqlite3_prepare_v2(db, sql, -1, &s, &tail);
        if (rc != SQLITE_OK) break;
        sql = tail;
        if (!s) continue;
        if (op == Q_DESCRIBE) {
            rc = sqlite3_bind_text(s, 1, obj->name, -1, SQLITE_STATIC);
            if (rc == SQLITE_OK && !obj->relation)
                rc = sqlite3_bind_text(s, 2, obj->kind, -1, SQLITE_STATIC);
        }
        if (rc == SQLITE_OK) {
            rc = sqlite3_step(s);
            if ((rc == SQLITE_ROW || rc == SQLITE_DONE) && sqlite3_column_count(s) &&
                !headings(r, s)) rc = SQLITE_NOMEM;
            while (rc == SQLITE_ROW) {
                if (!capture(r, s)) { rc = SQLITE_NOMEM; break; }
                if (stop(&p)) { rc = SQLITE_INTERRUPT; break; }
                rc = sqlite3_step(s);
            }
        }
        int final = sqlite3_finalize(s);
        if (rc == SQLITE_DONE) rc = final;
        if (rc != SQLITE_OK) break;
        r->statements++;
    }
    sqlite3_progress_handler(db, 0, NULL, NULL);
    r->changes = sqlite3_total_changes64(db) - initial;
    if (rc != SQLITE_OK) {
        sqlite3_snprintf(Q_ERROR, r->error, "Statement %u: %s", r->statements + 1,
            rc == SQLITE_INTERRUPT ? "cancelled" :
            rc == SQLITE_NOMEM ? "out of memory" : sqlite3_errmsg(db));
    } else if (!r->statements) {
        sqlite3_snprintf(Q_ERROR, r->error, "Enter a SQL statement first");
    }
    return !r->error[0];
}

const q_provider q_sqlite = {"SQLite", connect_db, disconnect, in_transaction, catalog, execute};
