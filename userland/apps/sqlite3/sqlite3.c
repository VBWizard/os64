// A native sqlite3 front end. The SQL parser, including the decision
// whether a multiline trigger is complete, belongs to the engine.
#include <os64/os64.h>
#include <os64/slurp.h>
#include <sqlite3.h>

#define SNAPSHOT_LIMIT (64u * 1024 * 1024)
#define INPUT_LIMIT (4u * 1024 * 1024)

typedef struct {
    sqlite3 *db;
    bool headers, csv, quit;
    const char *separator;
} Shell;

static const char help[] =
    "Usage: sqlite3 [options] [:memory: | FILE | -readonly FILE | -snapshot FILE] [SQL | .command] ...\n"
    "  -batch  -interactive  -header  -noheader  -list  -csv  -separator TEXT\n"
    "  -version  -help\n"
    "Without commands, read SQL from stdin. End a statement with ';'.\n"
    "  .tables          List tables and views\n"
    "  .schema          Print schema SQL\n"
    "  .headers on|off  Show column names\n"
    "  .mode list|csv   Choose output format\n"
    "  .save FILE       Export main to a new file (64 MiB maximum)\n"
    "  .help  .quit\n";

static bool error(const char *message)
{
    os64_hprintf(OS64_STDERR, "sqlite3: %s\n", message);
    return false;
}

static bool write_all(int fd, const void *data, size_t len)
{
    const char *p = data;
    while (len) {
        int64_t n = os64_write(fd, p, len);
        if (n <= 0) return false;
        p += n;
        len -= n;
    }
    return true;
}

static bool output(const char *s)
{
    return write_all(OS64_STDOUT, s, os64_strlen(s));
}

static bool field(const char *s, size_t len, bool csv)
{
    if (!csv || !(os64_memchr(s, ',', len) || os64_memchr(s, '"', len) ||
                  os64_memchr(s, '\n', len) || os64_memchr(s, '\r', len)))
        return write_all(OS64_STDOUT, s, len);
    if (!output("\"")) return false;
    const char *end = s + len;
    while (s < end) {
        const char *quote = os64_memchr(s, '"', end - s);
        if (!quote) quote = end;
        if (!write_all(OS64_STDOUT, s, quote - s)) return false;
        if (quote == end) break;
        if (!output("\"\"")) return false;
        s = quote + 1;
    }
    return output("\"");
}

static bool row(Shell *sh, sqlite3_stmt *stmt, bool names)
{
    int count = sqlite3_column_count(stmt);
    for (int i = 0; i < count; ++i) {
        if (i && !output(sh->separator)) return error("output failed");
        if (!names && sqlite3_column_type(stmt, i) == SQLITE_NULL) continue;
        const char *s = names ? sqlite3_column_name(stmt, i)
                              : (const char *)sqlite3_column_text(stmt, i);
        if (!s) return error("cannot format column");
        size_t len = names ? os64_strlen(s) : (size_t)sqlite3_column_bytes(stmt, i);
        if (!field(s, len, sh->csv)) return error("output failed");
    }
    return output(sh->csv ? "\r\n" : "\n") || error("output failed");
}

static bool query(Shell *sh, const char *sql)
{
    while (*sql) {
        const char *tail;
        sqlite3_stmt *stmt;
        if (sqlite3_prepare_v2(sh->db, sql, -1, &stmt, &tail) != SQLITE_OK)
            return error(sqlite3_errmsg(sh->db));
        sql = tail;
        if (!stmt) continue; // whitespace or comment
        bool names = sh->headers;
        int rc;
        while ((rc = sqlite3_step(stmt)) == SQLITE_ROW) {
            if ((names && !row(sh, stmt, true)) || !row(sh, stmt, false)) {
                sqlite3_finalize(stmt);
                return false;
            }
            names = false;
        }
        int done = sqlite3_finalize(stmt);
        if (rc != SQLITE_DONE || done != SQLITE_OK) return error(sqlite3_errmsg(sh->db));
    }
    return true;
}

// Publish a complete snapshot by a no-replace rename in its own directory.
// A failed export must leave an existing destination alone.
static bool save(sqlite3 *db, const char *path)
{
    if (!sqlite3_get_autocommit(db)) return error("commit or roll back before .save");
    char temp[OS64_PATH_MAX];
    int n = os64_snprintf(temp, sizeof(temp), "%s.%lu.tmp", path, os64_taskid());
    if (n < 0 || (size_t)n >= sizeof(temp)) return error("snapshot path too long");
    sqlite3_int64 size = 0;
    // NOCOPY reports the size even when the pages are not contiguous.
    // Refuse an oversized database before allocating a second copy.
    sqlite3_serialize(db, "main", &size, SQLITE_SERIALIZE_NOCOPY);
    if (size <= 0 || size > SNAPSHOT_LIMIT) return error("cannot serialize main within 64 MiB");
    unsigned char *bytes = sqlite3_serialize(db, "main", &size, 0);
    if (!bytes || size <= 0 || size > SNAPSHOT_LIMIT) {
        sqlite3_free(bytes);
        return error("cannot serialize main within 64 MiB");
    }
    int64_t fd = os64_open(temp, "x");
    bool ok = fd >= 0 && write_all(fd, bytes, size) && os64_sync(fd) == 0;
    sqlite3_free(bytes);
    if (fd < 0) return error("cannot create snapshot temporary file");
    if (os64_close(fd) != 0) ok = false;
    if (ok && os64_rename_with_flags(temp, path, OS64_RENAME_NOREPLACE) == 0) return true;
    os64_unlink(temp);
    return error("cannot save snapshot (destination must be new)");
}

// The caller keeps the image alive until the connection closes. It belongs
// to libos64's heap, so SQLite must not free or resize it.
static bool load(sqlite3 *db, const char *path, uint8_t **image)
{
    size_t n;
    os64_slurp_status_t status = os64_slurp(path, SNAPSHOT_LIMIT, image, &n);
    if (status != OS64_SLURP_OK) return error(os64_slurp_status_name(status));
    if (n < 100 || os64_memcmp(*image, "SQLite format 3", 16) ||
        (*image)[18] != 1 || (*image)[19] != 1)
        return error("expected a standalone SQLite 3 database (no WAL)");
    int rc = sqlite3_deserialize(db, "main", *image, n, n, SQLITE_DESERIALIZE_READONLY);
    if (rc != SQLITE_OK) return error(sqlite3_errstr(rc));
    // Force a schema read even for queries that never touch a table.
    rc = sqlite3_exec(db, "SELECT count(*) FROM sqlite_schema", NULL, NULL, NULL);
    return rc == SQLITE_OK || error(sqlite3_errmsg(db));
}

static bool command(Shell *sh, const char *text)
{
    if (text[0] != '.') return query(sh, text);
    if (os64_streq(text, ".quit") || os64_streq(text, ".exit")) sh->quit = true;
    else if (os64_streq(text, ".help")) return output(help);
    else if (os64_streq(text, ".tables"))
        return query(sh, "SELECT name FROM sqlite_schema WHERE type IN ('table','view') "
                         "AND name NOT GLOB 'sqlite_*' ORDER BY name");
    else if (os64_streq(text, ".schema"))
        return query(sh, "SELECT sql || ';' FROM sqlite_schema WHERE sql IS NOT NULL "
                         "AND name NOT GLOB 'sqlite_*' ORDER BY rowid");
    else if (os64_streq(text, ".headers on")) sh->headers = true;
    else if (os64_streq(text, ".headers off")) sh->headers = false;
    else if (os64_streq(text, ".mode csv")) { sh->csv = true; sh->separator = ","; }
    else if (os64_streq(text, ".mode list")) { sh->csv = false; sh->separator = "|"; }
    else if (os64_strlen(text) > 6 && !os64_memcmp(text, ".save ", 6)) return save(sh->db, text + 6);
    else return error("unknown command or arguments, try .help");
    return true;
}

// /proc reports handle 0 separately from the controlling terminal, which
// can still be present when Husk feeds us a pipe or a redirected script.
static bool console_input(void)
{
    char path[64], line[128];
    os64_snprintf(path, sizeof(path), "/proc/%lu/handles", os64_taskid());
    int64_t fd = os64_open(path, "r");
    if (fd < 0) return false;
    bool console = os64_readline(fd, line, sizeof(line)) == 1 &&
                   os64_readline(fd, line, sizeof(line)) == 1 &&
                   os64_streq(line, "0\tconsole-in");
    os64_close(fd);
    return console;
}

static bool prompt(bool pending)
{
    const char *s = pending ? "   ...> " : "sqlite> ";
    return write_all(OS64_STDERR, s, os64_strlen(s));
}

// Keep complete lines together for sqlite3_complete(). A newline inside a
// quoted value or trigger is data. Never execute a truncated input prefix.
static bool input(Shell *sh, bool interactive)
{
    char chunk[4096];
    size_t used = 0, start = 0;
    char *sql = os64_malloc(INPUT_LIMIT + 1);
    if (!sql) return error("out of memory");
    bool ok = true;
    int escape = 0;
    if (interactive) {
        os64_hprintf(OS64_STDERR, "SQLite %s  (.help for commands)\n", sqlite3_libversion());
        ok = prompt(false);
    }
    while (ok && !sh->quit) {
        int64_t got = os64_read(OS64_STDIN, chunk, sizeof(chunk));
        if (got < 0) { ok = error("input failed"); break; }
        if (!got) {
            if (interactive) os64_hprintf(OS64_STDERR, "\n");
            sql[used] = 0;
            if (used) ok = command(sh, sql);
            break;
        }
        for (int64_t i = 0; i < got && !sh->quit; ++i) {
            unsigned char c = chunk[i];
            if (!c) { ok = error("NUL byte in input"); break; }
            if (interactive) {
                // Consume cursor-key sequences without inserting their tails.
                if (escape) {
                    if (escape == 1 && c == '[') escape = 2;
                    else if (escape == 1 || c >= 0x40) escape = 0;
                    continue;
                }
                if (c == 27) { escape = 1; continue; }
                if (c == '\b' || c == 127) {
                    if (used > start) {
                        --used;
                        write_all(OS64_STDERR, "\b \b", 3);
                    }
                    continue;
                }
                if (c == '\r') c = '\n';
                if (c == '\t') c = ' ';
                if (c < 32 && c != '\n') continue;
                if (!write_all(OS64_STDERR, &c, 1)) { ok = false; break; }
            }
            if (used == INPUT_LIMIT) { ok = error("input exceeds 4 MiB"); break; }
            sql[used++] = c;
            if (c != '\n') continue;
            sql[used] = 0;
            if (sql[0] == '.') {
                sql[used - 1] = 0;
                if (used > 1 && sql[used - 2] == '\r') sql[used - 2] = 0;
            } else if (!start) {
                const char *p = sql;
                while (*p == ' ' || *p == '\t' || *p == '\r') ++p;
                if (*p == '\n' || (p[0] == '-' && p[1] == '-')) used = 0;
            }
            if (used && (sql[0] == '.' || sqlite3_complete(sql))) {
                if (!command(sh, sql) && !interactive) { ok = false; break; }
                used = 0;
            }
            start = used;
            if (interactive && !sh->quit && !prompt(used != 0)) { ok = false; break; }
        }
    }
    os64_free(sql);
    return ok;
}

int main(int argc, char **argv)
{
    Shell sh = { .separator = "|" };
    int mode = -1;
    bool readonly = false, snapshot = false;
    int i = 1;
    for (; i < argc && argv[i][0] == '-'; ++i) {
        const char *opt = argv[i] + 1;
        if (*opt == '-') ++opt;
        if (os64_streq(opt, "help")) return output(help) ? 0 : 1;
        if (os64_streq(opt, "version")) return output(sqlite3_libversion()) && output("\n") ? 0 : 1;
        if (os64_streq(opt, "readonly")) readonly = true;
        else if (os64_streq(opt, "snapshot")) snapshot = true;
        else if (os64_streq(opt, "batch")) mode = 0;
        else if (os64_streq(opt, "interactive")) mode = 1;
        else if (os64_streq(opt, "header") || os64_streq(opt, "headers")) sh.headers = true;
        else if (os64_streq(opt, "noheader")) sh.headers = false;
        else if (os64_streq(opt, "csv")) { sh.csv = true; sh.separator = ","; }
        else if (os64_streq(opt, "list")) { sh.csv = false; sh.separator = "|"; }
        else if (os64_streq(opt, "separator") && i + 1 < argc) {
            sh.csv = false;
            sh.separator = argv[++i];
        } else {
            error("invalid option or missing argument, try -help");
            return 2;
        }
    }
    const char *file = i < argc ? argv[i++] : NULL;
    if ((readonly && snapshot) || ((readonly || snapshot) && (!file || os64_streq(file, ":memory:")))) {
        error("use -readonly FILE or -snapshot FILE");
        return 2;
    }
    uint8_t *image = NULL;
    int flags = readonly ? SQLITE_OPEN_READONLY : SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE;
    int rc = sqlite3_open_v2(file && !snapshot ? file : ":memory:", &sh.db, flags, NULL);
    bool ok = rc == SQLITE_OK || error(sqlite3_errstr(rc));
    // Keep transactions on one writable database. SQLite enables its
    // own temporary attachment internally while running VACUUM.
    if (ok && sqlite3_db_config(sh.db, SQLITE_DBCONFIG_ENABLE_ATTACH_WRITE, 0, NULL) != SQLITE_OK)
        ok = error("cannot restrict attached databases");
    if (ok && snapshot) ok = load(sh.db, file, &image);
    // Trigger recovery even when the first command does not read a table.
    if (ok && file && !snapshot && !os64_streq(file, ":memory:") &&
        sqlite3_exec(sh.db, "SELECT count(*) FROM sqlite_schema", NULL, NULL, NULL) != SQLITE_OK)
        ok = error(sqlite3_errmsg(sh.db));
    if (ok && i == argc) ok = input(&sh, mode < 0 ? console_input() : mode != 0);
    while (ok && !sh.quit && i < argc) ok = command(&sh, argv[i++]);
    if (sqlite3_close(sh.db) != SQLITE_OK) return 1;
    os64_free(image);
    return ok ? 0 : 1;
}
