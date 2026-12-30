#include <limits.h>
#include <os64/date.h>
#include <os64/io.h>
#include <os64/proc.h>
#include <os64/str.h>
#include <sqlite3.h>

// SQLite handles :memory: and its TEMP_STORE=3 pages internally. A path
// reaching the OS would need real file locks, sync and recovery (SQLITE.md S.2).
static int no_open(sqlite3_vfs *vfs, const char *path, sqlite3_file *file, int flags, int *out)
{
    (void)vfs; (void)path; (void)flags; (void)out;
    file->pMethods = NULL;
    return SQLITE_CANTOPEN;
}

static int no_delete(sqlite3_vfs *vfs, const char *path, int sync_dir)
{
    (void)vfs; (void)path; (void)sync_dir;
    return SQLITE_IOERR_DELETE;
}

static int no_access(sqlite3_vfs *vfs, const char *path, int mode, int *result)
{
    (void)vfs; (void)path; (void)mode;
    *result = 0;
    return SQLITE_OK;
}

static int no_path(sqlite3_vfs *vfs, const char *path, int n, char *out)
{
    (void)vfs; (void)path;
    if (n > 0) out[0] = 0;
    return SQLITE_CANTOPEN;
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

static sqlite3_vfs memory_host = {
    .iVersion = 2, .szOsFile = sizeof(sqlite3_file), .mxPathname = OS64_PATH_MAX,
    .zName = "os64", .xOpen = no_open, .xDelete = no_delete, .xAccess = no_access,
    .xFullPathname = no_path, .xRandomness = random_bytes, .xSleep = sleep_us,
    .xCurrentTime = julian_day, .xCurrentTimeInt64 = julian_ms, .xGetLastError = last_error,
};

int sqlite3_os_init(void)
{
    return sqlite3_vfs_register(&memory_host, 1);
}

int sqlite3_os_end(void)
{
    return sqlite3_vfs_unregister(&memory_host);
}
