// Place a competing rm at the write-lock acquisition in close. A second
// unlinked file keeps the orphan chain nonempty throughout the race.
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>
#include "syscall_numbers.h"
#include "ext2_internal.h"
#include "ext2_vfs.h"
#include "CONFIG.h"
#include "storage_alerts.h"

static FILE *disk;
static vfs_filesystem_t fs;
static spinlock_t *write_lock;
static bool remove_on_lock;
static unsigned fail_alloc;
static unsigned fail_read;
static int flush_result;
static unsigned fail_write;
static char alarm_line[1024];
bool kTestingExpectedNoise;
volatile uint64_t kTicksSinceStart;
volatile uint64_t kSystemCurrentTime = 1700000000;

uint64_t spinlock_acquire_irqsave(spinlock_t *lock)
{
    if (remove_on_lock && lock == write_lock) {
        remove_on_lock = false;
        assert(fs.fops->rm("/closing", &fs) == 0);
    }
    assert(*lock == 0);
    *lock = 1;
    return 0;
}
void spinlock_release_irqrestore(spinlock_t *lock, uint64_t flags)
{
    (void)flags;
    assert(*lock == 1);
    *lock = 0;
}

void *kmalloc(uint64_t n)
{
    if (fail_alloc && --fail_alloc == 0) return NULL;
    return calloc(1, n);
}
void kfree(void *p) { assert(p); free(p); }
void vfs_openfile_register(vfs_file_t *file) { (void)file; }
void vfs_openfile_mark_closing(vfs_file_t *file) { (void)file; }
void vfs_openfile_unregister(vfs_file_t *file) { (void)file; }
void vfs_demote_mount_readonly(vfs_filesystem_t *mount) { mount->read_only = true; }
bool vfs_prefix_for_fs(vfs_filesystem_t *mount, char *out, size_t cap)
{
    assert(mount == &fs && cap);
    out[0] = 0;
    return true;
}
void printd(__uint128_t level, const char *fmt, ...)
{
    if (level == DEBUG_EXCEPTIONS) {
        va_list args;
        va_start(args, fmt);
        vsnprintf(alarm_line, sizeof(alarm_line), fmt, args);
        va_end(args);
    }
}

static int flush_device(block_device_info_t *dev)
{
    assert(dev == fs.block_device_info);
    return flush_result;
}

static size_t read_sectors(void *dev, uint64_t sector, void *out, uint64_t n)
{
    (void)dev;
    if (fail_read && --fail_read == 0) return (size_t)-1;
    assert(fseek(disk, (long)(sector * 512), SEEK_SET) == 0);
    return fread(out, 512, n, disk) == n ? 0 : (size_t)-1;
}

static size_t write_sectors(void *dev, uint64_t sector, const void *data, uint64_t n)
{
    (void)dev;
    if (fail_write && --fail_write == 0)
        return (size_t)-1;
    assert(fseek(disk, (long)(sector * 512), SEEK_SET) == 0);
    return fwrite(data, 512, n, disk) == n ? 0 : (size_t)-1;
}

// Fail the final chain update after an empty inode's zero map, bitmap and
// two count writes. On a new mount, replay must finish from the durable link.
static void check_unlink_failure(bool interior, uint32_t blocks, uint32_t inodes)
{
    ext2_fs_t *e = fs.fs_specific;
    vfs_file_t *victim, *other = NULL;
    assert(fs.fops->open(&victim, "/victim", "x", &fs) == 0);
    assert(fs.fops->rm("/victim", &fs) == 0);
    if (interior) {
        assert(fs.fops->open(&other, "/other", "x", &fs) == 0);
        assert(fs.fops->rm("/other", &fs) == 0);
    }
    uint32_t head = e->sb.s_last_orphan;
    alarm_line[0] = 0;
    os64_alert_snapshot_t before, after;
    storage_alert_snapshot(&before);
    fail_write = 5;
    assert(fs.fops->close(victim) == 0);
    storage_alert_snapshot(&after);
    assert(after.count == before.count + 1 && storage_alert_pending());
    assert(!strcmp(after.entries[0].mount, "/"));
    assert(strstr(after.entries[0].detail, "could not unlink released orphan"));
    assert(storage_alert_ack((os64_alert_ack_t){.id = after.entries[0].id}));
    assert(!storage_alert_pending());
    assert(!fail_write && fs.read_only && e->sb.s_last_orphan == head);
    assert(strstr(alarm_line, "ext2 /: could not unlink released orphan"));
    assert(strstr(alarm_line, interior ? "predecessor update failed" : "superblock head update failed"));
    if (other)
        assert(fs.fops->close(other) == 0);
    assert(fs.fops->uninitialize(&fs) == 0);
    fs.read_only = false;
    assert(fs.fops->initialize(&fs) == 0);
    e = fs.fs_specific;
    write_lock = &e->write_lock;
    assert(fs.fops->mounted(&fs) == 0 && !fs.read_only && e->sb.s_last_orphan == 0);
    assert(ext2_free_blocks(&fs) == blocks && ext2_free_inodes(&fs) == inodes);
}

static void check_lease(uint32_t blocks, uint32_t inodes)
{
    vfs_file_t *file, *second;
    fs.block_device_info->bus = BUS_NVME;
    assert(fs.fops->open(&file, "/lease", "L", &fs) == OS64_OPEN_ABSENT);
    fail_read = 2;  // root inode succeeded, directory block failed
    assert(fs.fops->open(&file, "/lease", "L", &fs) == -1 && !fail_read);
    assert(fs.fops->open(&file, "/lease", "X", &fs) == 0);
    assert(fs.fops->open(&second, "/lease", "L", &fs) == OS64_OPEN_BUSY);
    assert(fs.fops->open(&second, "/lease", "r", &fs) < 0);
    assert(fs.fops->rm("/lease", &fs) < 0);
    flush_result = -1;
    assert(fs.fops->sync(file) < 0);
    flush_result = 0;
    assert(fs.fops->sync(file) == 0);

    // On this 1 KiB filesystem block 13 needs an indirect lookup.
    // Fail the cache allocation, the pointer read and the data read in turn.
    unsigned char input[13 * 1024], output[sizeof(input)];
    for (size_t i = 0; i < sizeof(input); i++) input[i] = (unsigned char)(i / 1024 + 1);
    assert(fs.fops->write(file, input, sizeof(input)) == sizeof(input));
    for (unsigned fault = 0; fault < 3; fault++) {
        assert(fs.fops->seek(file, 0, SEEK_SET) == 0);
        assert(fs.fops->read(file, output, 0) == 0);
        memset(output, 0, sizeof(output));
        if (!fault) fail_alloc = 2;  // scratch succeeds, indirect buffer fails
        else fail_read = fault == 1 ? 13 : 14;
        int got = fs.fops->read(file, output, sizeof(output));
        assert(!fail_alloc && !fail_read && got == 12 * 1024);
        assert(fs.fops->tell(file) == got && !memcmp(input, output, got));
        assert(fs.fops->read(file, output + got, sizeof(output) - got) == 1024);
        assert(!memcmp(input, output, sizeof(input)));
    }
    assert(fs.fops->truncate(file, 0) == 0);

    // A sparse triple-indirect write has a small physical footprint.
    const int offset = 80 * 1024 * 1024;
    assert(fs.fops->seek(file, offset, SEEK_SET) == 0);
    assert(fs.fops->write(file, "hello", 5) == 5);
    assert(fs.fops->seek(file, offset, SEEK_SET) == 0);
    char bytes[5];
    fail_read = 1;
    assert(fs.fops->read(file, bytes, 5) == -1 && !fail_read);
    assert(fs.fops->read(file, bytes, 5) == 5 && !memcmp(bytes, "hello", 5));
    fail_write = 1;
    assert(fs.fops->truncate(file, 0) < 0 && !fail_write);
    assert(fs.fops->seek(file, offset, SEEK_SET) == 0);
    assert(fs.fops->read(file, bytes, 5) == 5 && !memcmp(bytes, "hello", 5));
    assert(fs.fops->truncate(file, offset + 1) == 0);
    assert(fs.fops->truncate(file, offset + 5) == 0);
    assert(fs.fops->seek(file, offset, SEEK_SET) == 0);
    assert(fs.fops->read(file, bytes, 5) == 5 && !memcmp(bytes, "h\0\0\0\0", 5));
    assert(fs.fops->truncate(file, 0) == 0);
    assert(fs.fops->close(file) == 0);
    assert(fs.fops->rm("/lease", &fs) == 0);
    assert(ext2_free_blocks(&fs) == blocks && ext2_free_inodes(&fs) == inodes);
}

int main(int argc, char **argv)
{
    assert(argc == 2);
    setvbuf(stdout, NULL, _IONBF, 0);
    disk = fopen(argv[1], "r+b");
    assert(disk);
    partEntry_t partition = {0};
    vfs_partition_table_t table = {.parts = {&partition}};
    block_device_t device = {.partition_table = &table};
    block_device_info_t info = {.block_device = &device};
    block_operations_t ops = {.read = read_sectors, .write = write_sectors, .flush = flush_device};
    ext2_rw_tables_init();
    fs = (vfs_filesystem_t){.block_device_info = &info, .bops = &ops,
                            .fops = &ext2_rw_fops, .dops = &ext2_rw_dops};
    assert(fs.fops->initialize(&fs) == 0);
    ext2_fs_t *e = fs.fs_specific;
    write_lock = &e->write_lock;
    uint32_t blocks = ext2_free_blocks(&fs), inodes = ext2_free_inodes(&fs);
    check_lease(blocks, inodes);
    vfs_file_t *held, *closing;
    assert(fs.fops->open(&held, "/held", "x", &fs) == 0);
    assert(fs.fops->write(held, "held", 4) == 4);
    assert(fs.fops->rm("/held", &fs) == 0);
    assert(fs.fops->open(&closing, "/closing", "x", &fs) == 0);
    remove_on_lock = true;
    assert(fs.fops->close(closing) == 0);
    assert(!remove_on_lock && !fs.read_only && !alarm_line[0]);
    assert(e->sb.s_last_orphan == held->f_ident);
    char bytes[4];
    assert(fs.fops->seek(held, 0, SEEK_SET) == 0);
    assert(fs.fops->read(held, bytes, 4) == 4 && !memcmp(bytes, "held", 4));
    assert(fs.fops->close(held) == 0);
    assert(e->sb.s_last_orphan == 0 && ext2_free_blocks(&fs) == blocks);
    assert(ext2_free_inodes(&fs) == inodes);
    check_unlink_failure(false, blocks, inodes);
    check_unlink_failure(true, blocks, inodes);
    assert(fs.fops->uninitialize(&fs) == 0);
    assert(fclose(disk) == 0);
    os64_alert_snapshot_t snapshot;
    for (int i = 0; i <= OS64_ALERT_CAPACITY; ++i)
        storage_alert_publish("/test", "test transition");
    storage_alert_snapshot(&snapshot);
    uint64_t through = snapshot.expired_through;
    assert(snapshot.count == OS64_ALERT_CAPACITY && snapshot.expired_pending == 1);
    storage_alert_publish("/test", "later transition");
    assert(!storage_alert_ack((os64_alert_ack_t){through, 1}));
    storage_alert_snapshot(&snapshot);
    assert(snapshot.expired_pending == 2);
    for (size_t i = 0; i < snapshot.count; ++i)
        assert(storage_alert_ack((os64_alert_ack_t){snapshot.entries[i].id, 0}));
    assert(storage_alert_pending());
    assert(storage_alert_ack((os64_alert_ack_t){snapshot.expired_through, 1}));
    assert(!storage_alert_pending());
    puts("ext2 concurrent last close and rm passed");
    return 0;
}
