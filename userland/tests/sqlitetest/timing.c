// Optional guest measurement. Keep the stock SQLite library and time its
// callbacks in the calling task. This includes scheduling and syscall
// overhead, so the samples are elapsed time, not interrupt-off time.
#include <os64/os64.h>
#include <sqlite3.h>

typedef struct {
    uint64_t count, total, longest;
} Samples;

static Samples syncs, shrinks, invalidations;
static sqlite3_vfs *base;
static const sqlite3_io_methods *io;
static sqlite3_io_methods timed;

static void record(Samples *s, uint64_t start)
{
    uint64_t elapsed = os64_micros() - start;
    s->count++;
    s->total += elapsed;
    if (s->longest < elapsed) s->longest = elapsed;
}

static int timed_sync(sqlite3_file *file, int flags)
{
    uint64_t start = os64_micros();
    int rc = io->xSync(file, flags);
    record(&syncs, start);
    return rc;
}

static int timed_resize(sqlite3_file *file, sqlite3_int64 size)
{
    uint64_t start = os64_micros();
    int rc = io->xTruncate(file, size);
    record(&shrinks, start);
    return rc;
}

static int timed_delete(sqlite3_vfs *vfs, const char *name, int sync_dir)
{
    (void)vfs;
    uint64_t start = os64_micros();
    int rc = base->xDelete(base, name, sync_dir);
    record(&invalidations, start);
    return rc;
}

static int timed_open(sqlite3_vfs *vfs, const char *name, sqlite3_file *file, int flags, int *out)
{
    (void)vfs;
    int rc = base->xOpen(base, name, file, flags, out);
    if (rc != SQLITE_OK) return rc;
    if (!io) {
        io = file->pMethods;
        timed = *io;
        timed.xSync = timed_sync;
        timed.xTruncate = timed_resize;
    }
    if (file->pMethods != io) {
        file->pMethods->xClose(file);
        return SQLITE_IOERR;
    }
    file->pMethods = &timed;
    return SQLITE_OK;
}

static void report(const char *name, Samples *s)
{
    os64_printf("%s count=%lu total_us=%lu max_us=%lu\n", name, s->count, s->total, s->longest);
    *s = (Samples){0};
}

static void phase(const char *name, uint64_t start)
{
    os64_printf("%s elapsed_us=%lu\n", name, (uint64_t)os64_micros() - start);
    report("sync", &syncs);
    report("truncate", &shrinks);
    report("delete", &invalidations);
}

int sqlite_timing(void)
{
    base = sqlite3_vfs_find("os64");
    if (!base || os64_mkdir("timing") != 0) return 1;
    sqlite3_vfs vfs = *base;
    vfs.zName = "os64-timing";
    vfs.pNext = NULL;
    vfs.xOpen = timed_open;
    vfs.xDelete = timed_delete;
    if (sqlite3_vfs_register(&vfs, 0) != SQLITE_OK) return 1;
    sqlite3 *db = NULL;
    int rc = sqlite3_open_v2("timing/run.db", &db, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, vfs.zName);
    if (rc == SQLITE_OK) rc = sqlite3_exec(db, "CREATE TABLE t(i INTEGER)", NULL, NULL, NULL);
    syncs = shrinks = invalidations = (Samples){0};
    uint64_t start = os64_micros();
    for (int i = 0; i < 100 && rc == SQLITE_OK; i++)
        rc = sqlite3_exec(db, "INSERT INTO t VALUES(1)", NULL, NULL, NULL);
    if (rc == SQLITE_OK) {
        phase("100 commits", start);
        rc = sqlite3_exec(db, "CREATE TABLE bulk(v); INSERT INTO bulk VALUES(zeroblob(4194304))",
                          NULL, NULL, NULL);
    }
    if (rc == SQLITE_OK) {
        syncs = shrinks = invalidations = (Samples){0};
        start = os64_micros();
        rc = sqlite3_exec(db, "DROP TABLE bulk; VACUUM", NULL, NULL, NULL);
        if (rc == SQLITE_OK) phase("drop and vacuum", start);
    }
    if (rc != SQLITE_OK) os64_hprintf(OS64_STDERR, "timing failed: %s\n", sqlite3_errmsg(db));
    int closed = sqlite3_close(db);
    sqlite3_vfs_unregister(&vfs);
    return rc != SQLITE_OK || closed != SQLITE_OK;
}
