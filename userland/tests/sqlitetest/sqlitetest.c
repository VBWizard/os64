// Run in a fresh disposable working directory. The parent kills a writer
// after dirty pages have reached the database, before SQLite can roll back.
#include <os64/os64.h>
#include <sqlite3.h>

extern int sqlite_timing(void);

#define CHECK(expr) do { if (!(expr)) { \
    os64_hprintf(OS64_STDERR, "sqlitetest line %d failed: %s\n", __LINE__, #expr); \
    return 1; \
} } while (0)

#define DB "scratch/crash.db"
#define JOURNAL DB "-journal"

#define FIRST "scratch/first.db"

static int writer(bool first)
{
    sqlite3 *db = NULL;
    CHECK(sqlite3_open(first ? FIRST : DB, &db) == SQLITE_OK);
    CHECK(sqlite3_exec(db, first ? "BEGIN IMMEDIATE; CREATE TABLE t(v)"
                               : "BEGIN IMMEDIATE; UPDATE t SET v='uncommitted'",
                       NULL, NULL, NULL) == SQLITE_OK);
    CHECK(sqlite3_exec(db, "INSERT INTO t VALUES(zeroblob(400000))", NULL, NULL, NULL) == SQLITE_OK);
    CHECK(sqlite3_db_cacheflush(db) == SQLITE_OK);
    CHECK(os64_write(OS64_STDOUT, "!", 1) == 1);
    os64_sleep(30000);
    return 1;
}

static int resize_test(void)
{
    // Exercise a partially retained indirect tree and a partial block,
    // then extend through the old tail. The cursor must survive resize.
    static unsigned char block[4096];
    int fd = os64_open("scratch/resize", "X");
    CHECK(fd >= 0);
    os64_memset(block, 0xab, sizeof(block));
    for (int i = 0; i < 100; i++)
        CHECK(os64_write(fd, block, sizeof(block)) == sizeof(block));
    CHECK(os64_ftruncate(fd, 300001) == 0);
    CHECK(os64_seek(fd, 0, OS64_SEEK_CUR) == 409600);
    CHECK(os64_ftruncate(fd, 60001) == 0);
    CHECK(os64_ftruncate(fd, 409600) == 0);
    CHECK(os64_seek(fd, 60000, OS64_SEEK_SET) == 60000);
    CHECK(os64_read(fd, block, sizeof(block)) == sizeof(block));
    CHECK(block[0] == 0xab);
    for (unsigned i = 1; i < sizeof(block); i++) CHECK(!block[i]);
    CHECK(os64_ftruncate(fd, 0) == 0 && os64_sync(fd) == 0 && os64_close(fd) == 0);
    fd = os64_open("scratch/resize", "u");
    CHECK(fd >= 0 && os64_ftruncate(fd, 100) < 0);
    CHECK(os64_open("scratch/resize", "L") == OS64_OPEN_BUSY);
    CHECK(os64_close(fd) == 0);
    return 0;
}

static int spill_and_kill(bool first)
{
    const char *path = first ? FIRST : DB;
    const char *journal = first ? FIRST "-journal" : JOURNAL;
    sqlite3 *db = NULL;
    int32_t pipe[2];
    CHECK(os64_pipe(pipe) == 0);
    char *args[] = {"/tests/sqlitetest", first ? "first" : "writer", NULL};
    int64_t child = os64_spawn_redirected(args[0], args, -1, pipe[1], -1, 0);
    CHECK(child > 0 && os64_close(pipe[1]) == 0);
    char ready;
    CHECK(os64_read(pipe[0], &ready, 1) == 1 && ready == '!');
    CHECK(os64_close(pipe[0]) == 0);

    CHECK(sqlite3_open(path, &db) == SQLITE_BUSY);
    CHECK(sqlite3_close(db) == SQLITE_OK);
    CHECK(os64_open(path, "r") < 0 && os64_open(path, "w") < 0);
    CHECK(os64_open(journal, "u") < 0 && os64_unlink(journal) < 0);
    CHECK(os64_rename(path, "scratch/new") < 0);
    CHECK(os64_rename("scratch/resize", path) < 0);
    CHECK(os64_rename("scratch", "moved") < 0);
    char ctl[64];
    os64_snprintf(ctl, sizeof(ctl), "/proc/%ld/ctl", child);
    int fd = os64_open(ctl, "w");
    CHECK(fd >= 0 && os64_write(fd, "kill", 4) == 4 && os64_close(fd) == 0);
    int32_t status;
    CHECK(os64_wait(child, &status) == child && status != 0);

    fd = os64_open(path, "r");
    CHECK(fd >= 0 && os64_seek(fd, 0, OS64_SEEK_END) > 400000);
    if (first) {
        unsigned char header[20];
        CHECK(os64_seek(fd, 0, OS64_SEEK_SET) == 0);
        CHECK(os64_read(fd, header, sizeof(header)) == sizeof(header));
        for (unsigned i = 0; i < sizeof(header); i++) CHECK(header[i] == 0);
    }
    CHECK(os64_close(fd) == 0);
    fd = os64_open(journal, "r");
    unsigned char magic[8];
    CHECK(fd >= 0 && os64_read(fd, magic, 8) == 8 && os64_close(fd) == 0);
    CHECK(!os64_memcmp(magic, "\xd9\xd5\x05\xf9\x20\xa1\x63\xd7", 8));
    return 0;
}

static int attachment_test(void)
{
    // A memory main bypasses the disk VFS's unqualified PRAGMA hook.
    // A native caller without shell setup still needs a read-only attachment.
    sqlite3 *db = NULL;
    CHECK(sqlite3_open(":memory:", &db) == SQLITE_OK);
    CHECK(sqlite3_exec(db, "ATTACH '" DB "' AS x; PRAGMA journal_mode=OFF",
                       NULL, NULL, NULL) == SQLITE_OK);
    CHECK(sqlite3_db_readonly(db, "x") == 1);
    CHECK(sqlite3_exec(db, "DELETE FROM x.t", NULL, NULL, NULL) == SQLITE_READONLY);
    CHECK(sqlite3_close(db) == SQLITE_OK);
    return 0;
}

int main(int argc, char **argv)
{
    if (argc == 2 && os64_streq(argv[1], "--timing")) return sqlite_timing();
    if (argc == 2 && os64_streq(argv[1], "writer")) return writer(false);
    if (argc == 2 && os64_streq(argv[1], "first")) return writer(true);
    CHECK(argc == 1 && os64_mkdir("scratch") == 0);
    CHECK(resize_test() == 0);
    sqlite3 *db = NULL;
    CHECK(sqlite3_open(DB, &db) == SQLITE_OK);
    // Keep the same connection usable for commits after rejecting the
    // pager mode that would erase the rollback header on invalidation.
    CHECK(sqlite3_exec(db, "PRAGMA locking_mode=EXCLUSIVE", NULL, NULL, NULL) == SQLITE_ERROR);
    CHECK(sqlite3_exec(db, "PRAGMA main.locking_mode('Exclusive')", NULL, NULL, NULL) == SQLITE_ERROR);
    CHECK(sqlite3_exec(db, "PRAGMA locking_mode=NORMAL", NULL, NULL, NULL) == SQLITE_OK);
    CHECK(sqlite3_exec(db, "CREATE TABLE t(v); INSERT INTO t VALUES('committed')",
                       NULL, NULL, NULL) == SQLITE_OK);
    CHECK(sqlite3_close(db) == SQLITE_OK);
    CHECK(attachment_test() == 0);
    // Leave both hot journals for fresh CLI processes.
    CHECK(spill_and_kill(false) == 0);
    CHECK(spill_and_kill(true) == 0);
    os64_puts("spilled and killed\n");
    return 0;
}
