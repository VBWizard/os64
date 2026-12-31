// Run in a fresh disposable working directory. The parent kills a writer
// after dirty pages have reached the database, before SQLite can roll back.
#include <os64/os64.h>
#include <sqlite3.h>

#define CHECK(expr) do { if (!(expr)) { \
    os64_hprintf(OS64_STDERR, "sqlitetest line %d failed: %s\n", __LINE__, #expr); \
    return 1; \
} } while (0)

#define DB "scratch/crash.db"
#define JOURNAL DB "-journal"

static int writer(void)
{
    sqlite3 *db = NULL;
    CHECK(sqlite3_open_v2(DB, &db, SQLITE_OPEN_READWRITE, NULL) == SQLITE_OK);
    CHECK(sqlite3_exec(db, "BEGIN IMMEDIATE; UPDATE t SET v='uncommitted';"
                          "INSERT INTO t VALUES(zeroblob(400000))", NULL, NULL, NULL) == SQLITE_OK);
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

int main(int argc, char **argv)
{
    if (argc == 2 && os64_streq(argv[1], "writer")) return writer();
    CHECK(argc == 1 && os64_mkdir("scratch") == 0);
    CHECK(resize_test() == 0);
    sqlite3 *db = NULL;
    CHECK(sqlite3_open(DB, &db) == SQLITE_OK);
    CHECK(sqlite3_exec(db, "CREATE TABLE t(v); INSERT INTO t VALUES('committed')",
                       NULL, NULL, NULL) == SQLITE_OK);
    CHECK(sqlite3_close(db) == SQLITE_OK);
    int32_t pipe[2];
    CHECK(os64_pipe(pipe) == 0);
    char *args[] = {"/tests/sqlitetest", "writer", NULL};
    int64_t child = os64_spawn_redirected(args[0], args, -1, pipe[1], -1, 0);
    CHECK(child > 0 && os64_close(pipe[1]) == 0);
    char ready;
    CHECK(os64_read(pipe[0], &ready, 1) == 1 && ready == '!');
    CHECK(os64_close(pipe[0]) == 0);

    CHECK(sqlite3_open(DB, &db) == SQLITE_BUSY);
    CHECK(sqlite3_close(db) == SQLITE_OK);
    CHECK(os64_open(DB, "r") < 0 && os64_open(DB, "w") < 0);
    CHECK(os64_open(JOURNAL, "u") < 0 && os64_unlink(JOURNAL) < 0);
    CHECK(os64_rename(DB, "scratch/new") < 0);
    CHECK(os64_rename("scratch/resize", DB) < 0);
    CHECK(os64_rename("scratch", "moved") < 0);
    char ctl[64];
    os64_snprintf(ctl, sizeof(ctl), "/proc/%ld/ctl", child);
    int fd = os64_open(ctl, "w");
    CHECK(fd >= 0 && os64_write(fd, "kill", 4) == 4 && os64_close(fd) == 0);
    int32_t status;
    CHECK(os64_wait(child, &status) == child && status != 0);

    fd = os64_open(DB, "r");
    CHECK(fd >= 0 && os64_seek(fd, 0, OS64_SEEK_END) > 400000 && os64_close(fd) == 0);
    fd = os64_open(JOURNAL, "r");
    unsigned char magic[8];
    CHECK(fd >= 0 && os64_read(fd, magic, 8) == 8 && os64_close(fd) == 0);
    CHECK(!os64_memcmp(magic, "\xd9\xd5\x05\xf9\x20\xa1\x63\xd7", 8));
    // Leave the hot journal for a fresh sqlite3 process.
    os64_puts("spilled and killed\n");
    return 0;
}
