#include <limits.h>
#include <os64/date.h>
#include <os64/fmt.h>
#include <os64/io.h>
#include <os64/proc.h>
#include <os64/str.h>
#include <sqlite3.h>

// One calling thread per process (SQLITE_THREADSAFE=0). The kernel leases
// the main inode until xClose. Keep its journal descriptor across SQLite's
// shorter journal opens so that probing, playback and invalidation operate
// on the same inode. The list maps journal paths in xAccess and xDelete
// back to their owning connection.
typedef struct OsFile OsFile;
struct OsFile {
    sqlite3_file base;
    int fd, level;
    bool main, readonly;
    int journal;
    char sidecar[OS64_PATH_MAX];
    OsFile *next;
};

static OsFile *connections;

static OsFile *owner(const char *path)
{
    for (OsFile *f = connections; f; f = f->next)
        if (os64_streq(path, f->sidecar)) return f;
    return NULL;
}

static int close_file(sqlite3_file *file)
{
    OsFile *f = (OsFile *)file;
    int rc = SQLITE_OK;
    if (f->main) {
        OsFile **link = &connections;
        while (*link != f) link = &(*link)->next;
        *link = f->next;
        if (f->journal >= 0 && os64_close(f->journal)) rc = SQLITE_IOERR_CLOSE;
        if (os64_close(f->fd)) rc = SQLITE_IOERR_CLOSE;
    }
    file->pMethods = NULL;
    return rc;
}

static int read_at(sqlite3_file *file, void *data, int n, sqlite3_int64 offset)
{
    int fd = ((OsFile *)file)->fd;
    if (offset < 0 || os64_seek(fd, offset, OS64_SEEK_SET) != offset) return SQLITE_IOERR_SEEK;
    int64_t got = os64_read(fd, data, n);
    if (got == n) return SQLITE_OK;
    if (got < 0) return SQLITE_IOERR_READ;
    os64_memset((char *)data + got, 0, n - got);
    // A partial transfer before EOF may signal a block read failure.
    int64_t end = os64_seek(fd, 0, OS64_SEEK_END);
    if (end < 0 || end > offset + got) return SQLITE_IOERR_READ;
    return SQLITE_IOERR_SHORT_READ;
}

static int write_at(sqlite3_file *file, const void *data, int n, sqlite3_int64 offset)
{
    OsFile *f = (OsFile *)file;
    if (f->readonly) return SQLITE_READONLY;
    if (offset < 0 || os64_seek(f->fd, offset, OS64_SEEK_SET) != offset) return SQLITE_IOERR_SEEK;
    int64_t wrote = os64_write(f->fd, data, n);
    return wrote == n ? SQLITE_OK : wrote < 0 ? SQLITE_IOERR_WRITE : SQLITE_FULL;
}

static int resize(sqlite3_file *file, sqlite3_int64 n)
{
    OsFile *f = (OsFile *)file;
    if (f->readonly) return SQLITE_READONLY;
    return os64_ftruncate(f->fd, n) ? SQLITE_IOERR_TRUNCATE : SQLITE_OK;
}

static int flush(sqlite3_file *file, int flags)
{
    (void)flags;
    return os64_sync(((OsFile *)file)->fd) ? SQLITE_IOERR_FSYNC : SQLITE_OK;
}

static int file_size(sqlite3_file *file, sqlite3_int64 *size)
{
    *size = os64_seek(((OsFile *)file)->fd, 0, OS64_SEEK_END);
    return *size < 0 ? SQLITE_IOERR_FSTAT : SQLITE_OK;
}

// The kernel lease is stronger than the pager's logical lock. An unlock
// to NONE allows another transaction on this connection, not another open.
static int lock_level(sqlite3_file *file, int level)
{
    ((OsFile *)file)->level = level;
    return SQLITE_OK;
}

static int reserved(sqlite3_file *file, int *result)
{
    *result = ((OsFile *)file)->level >= SQLITE_LOCK_RESERVED;
    return SQLITE_OK;
}

static int control(sqlite3_file *file, int op, void *arg)
{
    if (op == SQLITE_FCNTL_LOCKSTATE) {
        *(int *)arg = ((OsFile *)file)->level;
        return SQLITE_OK;
    }
    if (op == SQLITE_FCNTL_PRAGMA) {
        char **p = arg;
        // Exclusive pager locking can invalidate a journal by zeroing
        // its whole header, erasing the geometry check_pair needs after
        // a killed writer. The kernel lease already excludes other opens.
        if (p[2] && !sqlite3_stricmp(p[1], "locking_mode") &&
            !sqlite3_stricmp(p[2], "exclusive")) {
            p[0] = sqlite3_mprintf("Os64 live files require normal SQLite locking mode");
            return SQLITE_ERROR;
        }
        if (p[2] && (!sqlite3_stricmp(p[1], "journal_mode") ||
                     !sqlite3_stricmp(p[1], "synchronous"))) {
            p[0] = sqlite3_mprintf("Os64 live files use rollback journals and full sync");
            return SQLITE_ERROR;
        }
    }
    return SQLITE_NOTFOUND;
}

static int sector(sqlite3_file *file) { (void)file; return 4096; }
static int capabilities(sqlite3_file *file) { (void)file; return 0; }

static const sqlite3_io_methods methods = {
    .iVersion = 1, .xClose = close_file, .xRead = read_at, .xWrite = write_at,
    .xTruncate = resize, .xSync = flush, .xFileSize = file_size,
    .xLock = lock_level, .xUnlock = lock_level, .xCheckReservedLock = reserved,
    .xFileControl = control, .xSectorSize = sector, .xDeviceCharacteristics = capabilities,
};

// Rollback headers store sector and page sizes as big-endian words.
// A cold journal starts with zeros, also common in unrelated binary files.
// Require plausible geometry before allowing SQLite to reuse that name.
static bool valid_size(const unsigned char *p)
{
    unsigned n = ((unsigned)p[0] << 24) | (p[1] << 16) | (p[2] << 8) | p[3];
    return n >= 512 && n <= 65536 && !(n & (n - 1));
}

// The main file owns both leases. A missed main and a successful journal
// probe do not form an atomic snapshot. After a lost create race, probe
// both names again in main-first order, with creation disabled.
static int lease_pair(OsFile *f, const char *path, int flags)
{
    bool create = (flags & SQLITE_OPEN_CREATE) != 0;
    for (;;) {
        f->fd = os64_open(path, "L");
        if (f->fd < 0 && !(create && f->fd == OS64_OPEN_ABSENT))
            return f->fd == OS64_OPEN_BUSY ? SQLITE_BUSY : SQLITE_CANTOPEN;

        f->journal = os64_open(f->sidecar, "L");
        if (f->journal < 0 && f->journal != OS64_OPEN_ABSENT)
            return f->journal == OS64_OPEN_BUSY ? SQLITE_BUSY : SQLITE_CANTOPEN;
        if (f->fd >= 0) return SQLITE_OK;

        // An empty journal is the normal result of xDelete. Retain its
        // lease through creation. Never adopt nonempty or unreadable data.
        if (f->journal >= 0 && os64_seek(f->journal, 0, OS64_SEEK_END) != 0)
            return SQLITE_CANTOPEN;
        f->fd = os64_open(path, "X");
        if (f->fd >= 0) return SQLITE_OK;
        if (flags & SQLITE_OPEN_EXCLUSIVE) return SQLITE_CANTOPEN;
        if (f->journal >= 0) {
            int fd = f->journal;
            f->journal = -1;
            if (os64_close(fd)) return SQLITE_IOERR_CLOSE;
        }
        create = false;
    }
}

static int check_pair(OsFile *f)
{
    static const unsigned char magic[] = {0xd9,0xd5,0x05,0xf9,0x20,0xa1,0x63,0xd7};
    static const unsigned char zeros[20] = {0};
    bool first_spill = false;
    if (f->journal >= 0) {
        int64_t bytes = os64_seek(f->journal, 0, OS64_SEEK_END);
        if (bytes < 0) return SQLITE_IOERR_FSTAT;
        if (bytes) {
            unsigned char prefix[28];
            if (bytes < 512 || os64_seek(f->journal, 0, OS64_SEEK_SET) ||
                os64_read(f->journal, prefix, sizeof(prefix)) != sizeof(prefix))
                return SQLITE_CANTOPEN;
            bool published = !os64_memcmp(prefix, magic, 8);
            if ((!published && os64_memcmp(prefix, zeros, 8)) ||
                !valid_size(prefix + 20) || !valid_size(prefix + 24))
                return SQLITE_CANTOPEN;
            if (f->readonly) return SQLITE_READONLY_RECOVERY;
            // Bytes 16..19 hold the original database length in pages.
            first_spill = published && !os64_memcmp(prefix + 16, zeros, 4);
        }
    }

    sqlite3_int64 size;
    int rc = file_size(&f->base, &size);
    if (rc || !size) return rc;
    unsigned char header[20];
    rc = read_at(&f->base, header, sizeof(header), 0);
    if (rc) return rc == SQLITE_IOERR_SHORT_READ ? SQLITE_NOTADB : rc;
    // A first transaction can spill pages past a still-sparse page one.
    // Let the pager roll back to zero without admitting a WAL header or
    // relaxing the signature check for an unrelated nonzero file.
    if (first_spill && !os64_memcmp(header, zeros, sizeof(header))) return SQLITE_OK;
    if (os64_memcmp(header, "SQLite format 3", 16) || header[18] != 1 || header[19] != 1)
        return SQLITE_NOTADB;
    return SQLITE_OK;
}

static int open_main(OsFile *f, const char *path, int flags)
{
    int n = os64_snprintf(f->sidecar, sizeof(f->sidecar), "%s-journal", path);
    if (n < 0 || (size_t)n >= sizeof(f->sidecar)) return SQLITE_CANTOPEN;
    f->readonly = (flags & SQLITE_OPEN_READONLY) != 0;
    f->journal = -1;
    int rc = lease_pair(f, path, flags);
    if (rc == SQLITE_OK) rc = check_pair(f);
    if (rc != SQLITE_OK) {
        if (f->journal >= 0) os64_close(f->journal);
        if (f->fd >= 0) os64_close(f->fd);
        return rc;
    }
    f->main = true;
    f->next = connections;
    connections = f;
    return SQLITE_OK;
}

static int open_file(sqlite3_vfs *vfs, const char *path, sqlite3_file *file, int flags, int *out)
{
    (void)vfs;
    OsFile *f = (OsFile *)file;
    os64_memset(f, 0, sizeof(*f));
    if (!path) return SQLITE_CANTOPEN;
    if (flags & SQLITE_OPEN_MAIN_DB) {
        int rc = open_main(f, path, flags);
        if (rc) return rc;
    } else if (flags & SQLITE_OPEN_MAIN_JOURNAL) {
        OsFile *db = owner(path);
        if (!db || db->readonly) return SQLITE_CANTOPEN;
        if (db->journal < 0 && (flags & SQLITE_OPEN_CREATE))
            db->journal = os64_open(path, "X");
        if (db->journal < 0) return SQLITE_CANTOPEN;
        f->fd = db->journal;
        f->readonly = (flags & SQLITE_OPEN_READONLY) != 0;
    } else return SQLITE_CANTOPEN;
    file->pMethods = &methods;
    if (out) *out = flags;
    return SQLITE_OK;
}

// Invalidate the journal in place. SQLite sees a zero-length journal as
// absent. Retaining the inode avoids a close/unlink race with another task.
static int delete_file(sqlite3_vfs *vfs, const char *path, int sync_dir)
{
    (void)vfs; (void)sync_dir;
    OsFile *db = owner(path);
    if (!db || db->readonly || db->journal < 0) return SQLITE_IOERR_DELETE;
    if (os64_ftruncate(db->journal, 0)) return SQLITE_IOERR_TRUNCATE;
    return os64_sync(db->journal) ? SQLITE_IOERR_FSYNC : SQLITE_OK;
}

static int access_file(sqlite3_vfs *vfs, const char *path, int mode, int *result)
{
    (void)vfs;
    *result = 0;
    OsFile *db = owner(path);
    if (!db || mode != SQLITE_ACCESS_EXISTS) return SQLITE_IOERR_ACCESS;
    if (db->journal < 0) return SQLITE_OK;
    int64_t n = os64_seek(db->journal, 0, OS64_SEEK_END);
    if (n < 0) return SQLITE_IOERR_ACCESS;
    *result = n != 0;
    return SQLITE_OK;
}

static int full_path(sqlite3_vfs *vfs, const char *path, int n, char *out)
{
    (void)vfs;
    char cwd[OS64_PATH_MAX] = "";
    if (*path != '/' && os64_getcwd(cwd, sizeof(cwd)) < 0) return SQLITE_CANTOPEN;
    int len = os64_snprintf(out, n, "%s%s%s", cwd, *cwd && !os64_streq(cwd, "/") ? "/" : "", path);
    if (len <= 0 || len >= n || len + 8 >= OS64_PATH_MAX || out[len-1] == '/')
        return SQLITE_CANTOPEN;
    const char *leaf = out;
    for (const char *p = out; *p; p++) if (*p == '/') leaf = p + 1;
    if (os64_streq(leaf, ".") || os64_streq(leaf, "..") ||
        (len >= 8 && os64_streq(out + len - 8, "-journal")) ||
        (len >= 4 && (os64_streq(out + len - 4, "-wal") || os64_streq(out + len - 4, "-shm"))))
        return SQLITE_CANTOPEN;
    return SQLITE_OK;
}

static int random_bytes(sqlite3_vfs *vfs, int n, char *out)
{
    (void)vfs;
    if (n <= 0) return 0;
    // SQLite consumes the whole seed buffer even on a short return.
    os64_memset(out, 0, n);
    int64_t fd = os64_open("/dev/random", "r");
    if (fd < 0) return 0;
    int used = 0;
    while (used < n) {
        int64_t got = os64_read(fd, out + used, n - used);
        if (got <= 0) break;
        used += (int)got;
    }
    os64_close(fd);
    return used;
}

static int sleep_us(sqlite3_vfs *vfs, int us)
{
    (void)vfs;
    if (us <= 0) return 0;
    int64_t start = os64_micros();
    os64_sleep(((uint64_t)us + 999) / 1000);
    int64_t elapsed = os64_micros() - start;
    return elapsed < 0 ? 0 : elapsed > INT_MAX ? INT_MAX : (int)elapsed;
}

static int julian_ms(sqlite3_vfs *vfs, sqlite3_int64 *out)
{
    (void)vfs;
    os64_time_t t;
    if (os64_time(&t) < 0 || !t.ticks_per_second) return SQLITE_ERROR;
    // Keep the wall clock within SQLite's Julian days 0 through 5373484
    // before scaling. set_time accepts a full signed epoch in seconds.
    if (t.epoch < -210866760000LL || t.epoch >= 253402300800LL) return SQLITE_ERROR;
    // Julian day 2440587.5 at 1970-01-01 00:00 UTC.
    *out = 210866760000000LL + t.epoch * 1000 +
           (int64_t)t.ticks_into_second * 1000 / t.ticks_per_second;
    return SQLITE_OK;
}

static int julian_day(sqlite3_vfs *vfs, double *out)
{
    sqlite3_int64 ms;
    int rc = julian_ms(vfs, &ms);
    if (rc == SQLITE_OK) *out = ms / 86400000.0;
    return rc;
}

static int last_error(sqlite3_vfs *vfs, int n, char *out)
{
    (void)vfs;
    if (n > 0) out[0] = 0;
    return 0;
}

static sqlite3_vfs os64_vfs = {
    .iVersion = 2, .szOsFile = sizeof(OsFile), .mxPathname = OS64_PATH_MAX,
    .zName = "os64", .xOpen = open_file, .xDelete = delete_file, .xAccess = access_file,
    .xFullPathname = full_path, .xRandomness = random_bytes, .xSleep = sleep_us,
    .xCurrentTime = julian_day, .xCurrentTimeInt64 = julian_ms, .xGetLastError = last_error,
};

// With an in-memory main database, an unqualified journal_mode assignment
// skips our file control but reaches attached pagers. Give native callers
// the same read-only attachment default as the shell. SQLite enables its
// own transient attachment during VACUUM.
static int connection_defaults(sqlite3 *db, char **error, const sqlite3_api_routines *api)
{
    (void)error; (void)api;
    return sqlite3_db_config(db, SQLITE_DBCONFIG_ENABLE_ATTACH_WRITE, 0, NULL);
}

int sqlite3_os_init(void)
{
    int rc = sqlite3_auto_extension((void (*)(void))connection_defaults);
    return rc == SQLITE_OK ? sqlite3_vfs_register(&os64_vfs, 1) : rc;
}

int sqlite3_os_end(void)
{
    return sqlite3_vfs_unregister(&os64_vfs);
}
