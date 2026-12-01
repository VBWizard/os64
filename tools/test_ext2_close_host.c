// Place a competing rm at the write-lock acquisition in close. A second
// unlinked file keeps the orphan chain nonempty throughout the race.
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>
#include "ext2_internal.h"
#include "ext2_vfs.h"
#include "CONFIG.h"

static FILE *disk;
static vfs_filesystem_t fs;
static spinlock_t *write_lock;
static bool remove_on_lock;
static unsigned fail_write;
static char alarm_line[1024];
bool kTestingExpectedNoise;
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

void *kmalloc(uint64_t n) { return calloc(1, n); }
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

static size_t read_sectors(void *dev, uint64_t sector, void *out, uint64_t n)
{
    (void)dev;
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
    fail_write = 5;
    assert(fs.fops->close(victim) == 0);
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
    block_operations_t ops = {.read = read_sectors, .write = write_sectors};
    ext2_rw_tables_init();
    fs = (vfs_filesystem_t){.block_device_info = &info, .bops = &ops,
                            .fops = &ext2_rw_fops, .dops = &ext2_rw_dops};
    assert(fs.fops->initialize(&fs) == 0);
    ext2_fs_t *e = fs.fs_specific;
    write_lock = &e->write_lock;
    uint32_t blocks = ext2_free_blocks(&fs), inodes = ext2_free_inodes(&fs);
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
    puts("ext2 concurrent last close and rm passed");
    return 0;
}
