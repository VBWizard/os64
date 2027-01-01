#include "syscall.h"
#include "driver/net/ax210.h"
#include "crypto/wipe.h"
#include "syscall_numbers.h"

#include <stddef.h>
#include <stdint.h>

#include "BasicRenderer.h"
#include "panic.h"
#include "printd.h"
#include "serial_logging.h"   // serial_print_string — debug_log's SERIAL beacon flag
#include "strings/sprintf.h"  // snprintf — stitches the beacon line for one wire write
#include "scheduler.h"
#include "smp_core.h"
#include "task.h"
#include "memory/memcpy.h"
#include "memory/paging.h"
#include "memory/kmalloc.h"
#include "memory/vma.h"   // call_in_kernel_context
#include "memory/frame_batch.h"   // unmap releases its frames a batch at a time
#include "log.h"
#include "os64/klog.h"     // os64_logent_t — klog_read's out-struct (abi)
#include "thread_join.h"   // the object behind HANDLE_THREAD
#include "thread_reap.h"   // THREAD_REAP_BACKLOG — the creator's wait
#include "console.h"
#include "gui/gui_client.h"   // the GUI client API rows 16-21 dispatch into
#include "strings/strlen.h"   // the dir canonical-path copy measures with it
#include "gui/window.h"       // GUI_WINDOW_TITLE_MAX — the title copy's bound
#include "tty.h"           // console writes land on the CALLER's terminal now
#include "conf.h"          // conf_find — the config search path, walked in one place
#include "handle.h"
#include "driver/filesystem/dev/devfs.h"   // devfs_handle_alias — the /dev/tty door
#include "pipe.h"
#include "signals.h"
#include "gdt.h"     // GDT_USER_* — sigreturn's full path rebuilds ring-3 selectors from constants
#include "fpu.h"
#include "os64/signal.h"   // OS64_SIG_ERR_* — the errors ring 3 is told
#include "vfs.h"     // kRootFilesystem + vfs_file_t (open/seek/file read/write)
#include "shutdown.h"   // shutdown_system — SYSCALL_SHUTDOWN's engine
#include "allocator.h"  // free_memory — unmap returns pages at the choke point
#include "dlist.h"      // dlist_remove (unmap drops the region's VMA node)
#include "memory/mmap.h"   // MAP_ANONYMOUS (map()'s regions are anonymous)
#include "CONFIG.h"        // TICKS_PER_SECOND — sleep()'s ms→ticks boundary
#include "os64/ticks.h"    // os64_ticks_t — the ticks() out-struct (abi)
#include "driver/system/x86_64.h"   // rdtsc — micros() reads the counter
#include "os64/memory.h"   // os64_memory_t — the memory() out-struct (abi)
#include "os64/time.h"     // os64_time_t — the time() out-struct (abi)
#include "os64/pty.h"      // os64_pty_header_t/_cell_t — pty_snapshot's out-structs (abi)
#include "env.h"           // env_set/env_unset — setenv() mutates the task's env block
#include "os64/net.h"      // os64_netdest_t — net_dial's in-struct (abi)
#include "os64/file.h"     // OS64_CLOSE_NOT_COMMITTED — close's third answer (abi)
#include "os64/mount.h"    // OS64_MOUNT_BAD_ARGS — namespace verbs preserve this ABI verdict
#include "driver/net/ipv4.h"
#include "driver/net/net_device.h"
#include "driver/net/net_wire.h"     // NET_IPV4_OCTETS — address logging
#include "driver/net/loopback.h"     // kNetLoopback — where a dial to 127/8 goes
#include "driver/net/udp_conn.h"     // the object behind HANDLE_NET_UDP
#include "driver/net/tcp.h"          // ...and HANDLE_NET_TCP
#include "driver/net/icmp_conn.h"    // ...and HANDLE_NET_ICMP
#include "gui/glass.h"               // glass_view_read — the object behind HANDLE_GLASS
#include "bell.h"                    // bell_wait / bell_ring — the object behind HANDLE_BELL
#include "micros.h"                  // micros_now — the clock micros() hands out
#include "audio/audio.h"             // audio_write and the reads — the object behind HANDLE_AUDIO
#include "audio/media_session.h"     // a media-key session — the object behind HANDLE_MEDIA_KEYS
#include "user_copy.h"            // user_copy_in/out — the only instructions that touch user memory
#include "user_refusal.h"         // the doors and tests a refusal is kept by
#include "os64/audio.h"              // OS64_AUDIO_* — the answers ring 3 is given
#include "wait_if.h"                 // the last stretch after a wait ends as the handler returns

// The monotonic tick counter (kernel.h) — read by sleep()'s deadline math
// and handed to ring 3 by ticks().
extern volatile uint64_t kTicksSinceStart;
extern volatile uint64_t kSystemCurrentTime;   // UTC epoch seconds (timer IRQ advances it)
extern volatile uint64_t irq0_current_count;   // ticks into the current second (same IRQ)
extern uint64_t kTicksPerSecond;
extern uint64_t kCPUCyclesPerSecond;   // the TSC's rate, fixed at boot — micros() converts at it
extern uint64_t kBootTSC;              // micros()'s zero (kernel.c stamps it first thing)
extern int kTimeZoneOffsetMinutes;             // configured standard offset, east of UTC
extern task_t *kKernelTask;        // never a pty seat — pty_resize's walk skips it
extern uint64_t kTotalMemory;      // installed RAM (memmap.c, Limine map sum)
extern uint64_t kAvailableMemory;  // USABLE entries only — what the allocator governs

// spawn: cap on argv length. A command line's worth of args is plenty; each
// one's length is capped by OS64_SPAWN_ARG_MAX and all of them together by
// the child's argument block (TASK_ARGV_MAX_BYTES).
#define SPAWN_MAX_ARGS TASK_ARGV_MAX_ARGS

#define SYSCALL_RESULT_INVALID UINT64_C(0xFFFFFFFFFFFFFFFF)
#define SYSCALL_RESULT_BAD_USER_DATA UINT64_C(0xFFFFFFFFFFFFFFFE)

static uint64_t g_saved_cr3[MAX_CPUS];
static bool g_saved_cr3_valid[MAX_CPUS];

static inline uint32_t get_current_cpu_index(void);
static bool prepare_syscall_args(const syscall_entry_t *entry, const uint64_t incoming[6], uint64_t prepared[6]);
static void raise_terminating_signal_and_die(task_t *task, thread_t *thread);   // defined with its SIGPIPE twin below
static bool copy_user_string(const char *user_str, char *buffer, size_t buffer_len);
static bool copy_user_buffer(const void *user_src, void *kernel_dst, size_t length);
static bool copy_to_user_buffer(void *user_dst, const void *kernel_src, size_t length);

static uint64_t syscall_yield(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5);
static uint64_t syscall_read(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5);
static uint64_t syscall_spawn(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5);
static uint64_t syscall_wait(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5);
static uint64_t syscall_debug_log(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5);
static uint64_t syscall_exit(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5);
static uint64_t syscall_write(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5);
static uint64_t syscall_pipe(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5);
static uint64_t syscall_bell(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5);
static uint64_t syscall_pty_create(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5);
static uint64_t syscall_pty_create_stream(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5);
static uint64_t syscall_pty_history(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
static uint64_t syscall_pty_viewport(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
static uint64_t syscall_pty_snapshot(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5);
static uint64_t syscall_pty_resize(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5);
static uint64_t syscall_close(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5);
static uint64_t syscall_open(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5);
static uint64_t syscall_seek(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5);
static uint64_t syscall_readdir(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5);
static uint64_t syscall_map(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5);
static uint64_t syscall_unmap(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5);
static uint64_t syscall_getcwd(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5);
static uint64_t syscall_chdir(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5);
static uint64_t syscall_unlink(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5);
static uint64_t syscall_mkdir(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5);
static uint64_t syscall_rename(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5);
static uint64_t syscall_rename_with_flags(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5);
static uint64_t syscall_mount(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5);
static uint64_t syscall_unmount(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5);
static uint64_t syscall_stat(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5);
static uint64_t syscall_reap(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5);
static uint64_t syscall_sleep(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5);
static uint64_t syscall_ticks(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5);
static uint64_t syscall_micros(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5);
static uint64_t syscall_memory(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5);
static uint64_t syscall_printat(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5);
static uint64_t syscall_time(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5);
static uint64_t syscall_set_time(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5);
static uint64_t syscall_setenv(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5);
static uint64_t syscall_wifi_station(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5);
static uint64_t syscall_klog_read(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5);
static uint64_t syscall_sync(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5);
static uint64_t syscall_thread(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5);
static uint64_t syscall_thread_exit(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5);
static uint64_t syscall_net_dial(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5);
static uint64_t syscall_net_announce(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5);
static uint64_t syscall_sync_all(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5);
static uint64_t syscall_shutdown(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5);
static uint64_t syscall_taskid(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5);
static uint64_t syscall_heap_report(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5);
static uint64_t syscall_tty_handle(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5);
static uint64_t syscall_conf_resolve(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5);
static uint64_t syscall_gui_window_create(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5);
static uint64_t syscall_gui_window_destroy(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5);
static uint64_t syscall_gui_window_set_title(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5);
static uint64_t syscall_gui_window_get_surface(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5);
static uint64_t syscall_gui_window_get_state(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5);
static uint64_t syscall_gui_corner_place(uint64_t h,uint64_t options,uint64_t right,
    uint64_t top,uint64_t unused4,uint64_t unused5)
{
    (void)unused4; (void)unused5;
    return gui_corner_place((int64_t)h,options,right,top);
}
static uint64_t syscall_gui_window_set_pinned(uint64_t a0,uint64_t a1,uint64_t a2,
    uint64_t a3,uint64_t a4,uint64_t a5)
{
    (void)a2;(void)a3;(void)a4;(void)a5;
    // Keep raw arg1 intact: values outside 0/1 must be refused, not narrowed.
    return (uint64_t)gui_window_set_pinned((int64_t)a0,a1);
}
static uint64_t syscall_gui_window_set_full_screen(uint64_t a0,uint64_t a1,uint64_t a2,
    uint64_t a3,uint64_t a4,uint64_t a5)
{
    (void)a2;(void)a3;(void)a4;(void)a5;
    // Raw arg1, as set_pinned: a value other than 0 or 1 is refused there.
    return (uint64_t)gui_window_set_full_screen((int64_t)a0,a1);
}
static uint64_t syscall_gui_window_set_content_size(uint64_t a0,uint64_t a1,uint64_t a2,
    uint64_t a3,uint64_t a4,uint64_t a5)
{
    (void)a3;(void)a4;(void)a5;
    return (uint64_t)gui_window_set_content_size((int64_t)a0,a1,a2);
}
static uint64_t syscall_gui_window_focus(uint64_t a0,uint64_t a1,uint64_t a2,
    uint64_t a3,uint64_t a4,uint64_t a5)
{
    (void)a1;(void)a2;(void)a3;(void)a4;(void)a5;
    return (uint64_t)gui_window_focus((int64_t)a0);
}
static uint64_t syscall_gui_window_set_min_size(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5);
static uint64_t syscall_signal_handler(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5);
static uint64_t syscall_sigreturn(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5);
static uint64_t syscall_gui_window_publish(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5);
static uint64_t syscall_gui_event_poll(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5);
static uint64_t syscall_gui_screen_info(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5);
static uint64_t syscall_gui_event_wait(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5);
static uint64_t syscall_gui_event_wait_any(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
static uint64_t syscall_gui_window_get_content_rect(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
static uint64_t syscall_gui_event_ring(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5);
static uint64_t syscall_gui_frame_request(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
static uint64_t syscall_gui_frame_take(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
static uint64_t syscall_gui_plane_create(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
static uint64_t syscall_gui_plane_surface(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
static uint64_t syscall_gui_plane_publish(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
static uint64_t syscall_gui_plane_destroy(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
static uint64_t syscall_gui_window_publish_edits(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
static uint64_t syscall_gui_plane_frame_wait(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
static uint64_t syscall_gui_plane_poke(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);

// NOTE: syscall.S marshals the syscall registers straight into
// _syscall_dispatch()'s C arguments — there is deliberately no C-level entry
// shim here (the old register-pinned-locals version relied on behavior GCC
// only guarantees for inline-asm operands).
// Last column is user_ptr_arg_mask: bit i = "arg i is a user pointer, range-
// check it at the boundary".  Non-pointer args (handles, lengths, exit codes)
// and unused arg registers (ring-3 garbage!) must NOT be checked.
//
// needs_cr3_switch is FALSE for every current entry, on purpose.  Handlers run
// on the calling task's CR3, which maps BOTH the user's buffers (lower half)
// AND the whole kernel (upper half is shared into every task PML4) — there is
// nothing a syscall needs that the user CR3 can't see.  Switching to
// kKernelPML4 mid-syscall is actively fatal: the thread's syscall kernel stack
// is a task-local VA that kKernelPML4 does NOT map, so the first C statement
// after the switch touches an unmapped stack -> #PF -> the #PF handler pushes
// onto the same unmapped stack -> double -> TRIPLE FAULT (write() proved this
// the very first time the flag was ever exercised).  If a future syscall
// genuinely needs kernel context, it must switch STACK and CR3 together — see
// call_in_kernel_context in task_exit_asm.S for the proven pattern.
syscall_entry_t syscall_table[MAX_SYSCALLS] = {
	SYSCALL_DEFINE(SYSCALL_YIELD,     "yield",     syscall_yield,     false, 0x00),
	SYSCALL_DEFINE(SYSCALL_DEBUG_LOG, "debug_log", syscall_debug_log, false, 0x01),  // arg0 = message
	SYSCALL_DEFINE(SYSCALL_EXIT,      "exit",      syscall_exit,      false, 0x00),
	SYSCALL_DEFINE(SYSCALL_WRITE,     "write",     syscall_write,     false, 0x02),  // arg1 = buffer
	SYSCALL_DEFINE(SYSCALL_READ,      "read",      syscall_read,      false, 0x02),  // arg1 = buffer (written)
	SYSCALL_DEFINE(SYSCALL_SPAWN,     "spawn",     syscall_spawn,     false, 0x03),  // arg0 = path, arg1 = argv (args 2-4 = in/out/err handles, NOT pointers)
	SYSCALL_DEFINE(SYSCALL_WAIT,      "wait",      syscall_wait,      false, 0x02),  // arg1 = exit-code out ptr
	SYSCALL_DEFINE(SYSCALL_PIPE,      "pipe",      syscall_pipe,      false, 0x01),  // arg0 = int[2] out
	SYSCALL_DEFINE(SYSCALL_BELL,      "bell",      syscall_bell,      false, 0x00),  // no args — the answer is the new handle
	SYSCALL_DEFINE(SYSCALL_CLOSE,     "close",     syscall_close,     false, 0x00),  // arg0 = handle (an int, not a pointer)
	SYSCALL_DEFINE(SYSCALL_OPEN,      "open",      syscall_open,      false, 0x03),  // arg0 = path, arg1 = mode (both strings)
	SYSCALL_DEFINE(SYSCALL_SEEK,      "seek",      syscall_seek,      false, 0x00),  // args: handle, offset, whence — no pointers
	SYSCALL_DEFINE(SYSCALL_READDIR,   "readdir",   syscall_readdir,   false, 0x02),  // arg1 = os64_dirent_t out ptr
	SYSCALL_DEFINE(SYSCALL_MAP,       "map",       syscall_map,       false, 0x00),  // arg0 = length (not a pointer)
	SYSCALL_DEFINE(SYSCALL_UNMAP,     "unmap",     syscall_unmap,     false, 0x01),  // arg0 = region base (user VA)
	SYSCALL_DEFINE(SYSCALL_GETCWD,    "getcwd",    syscall_getcwd,    false, 0x01),  // arg0 = out buffer
	SYSCALL_DEFINE(SYSCALL_CHDIR,     "chdir",     syscall_chdir,     false, 0x01),  // arg0 = path
	SYSCALL_DEFINE(SYSCALL_UNLINK,    "unlink",    syscall_unlink,    false, 0x01),  // arg0 = path
	SYSCALL_DEFINE(SYSCALL_STAT,      "stat",      syscall_stat,      false, 0x03),  // arg0 = path, arg1 = dirent out ptr
	SYSCALL_DEFINE(SYSCALL_REAP,      "reap",      syscall_reap,      false, 0x01),  // arg0 = exit-code out ptr
	SYSCALL_DEFINE(SYSCALL_SLEEP,     "sleep",     syscall_sleep,     false, 0x00),  // arg0 = milliseconds (a value, no pointers)
	SYSCALL_DEFINE(SYSCALL_TICKS,     "ticks",     syscall_ticks,     false, 0x01),  // arg0 = os64_ticks_t out ptr
	SYSCALL_DEFINE(SYSCALL_MICROS,    "micros",    syscall_micros,    false, 0x00),  // no args; the count comes back in RAX
	SYSCALL_DEFINE(SYSCALL_MEMORY,    "memory",    syscall_memory,    false, 0x01),  // arg0 = os64_memory_t out ptr
	SYSCALL_DEFINE(SYSCALL_PRINTAT,   "printat",   syscall_printat,   false, 0x04),  // arg0 = x cell, arg1 = y cell, arg2 = string
	SYSCALL_DEFINE(SYSCALL_TIME,      "time",      syscall_time,      false, 0x01),  // arg0 = os64_time_t out ptr
	SYSCALL_DEFINE(SYSCALL_SETENV,    "setenv",    syscall_setenv,    false, 0x01),  // arg0 = key; arg1 = value OR NULL, which means unset (the handler's guarded copy vets it, so the mask leaves it out)
	SYSCALL_DEFINE(SYSCALL_KLOG_READ, "klog_read", syscall_klog_read, false, 0x01),  // arg0 = os64_logent_t[] out, arg1 = max entries
	SYSCALL_DEFINE(SYSCALL_WIFI_STATION, "wifi_station", syscall_wifi_station, false, 0x00),
	SYSCALL_DEFINE(SYSCALL_SYNC,      "sync",      syscall_sync,      false, 0x00),  // arg0 = handle (an int, not a pointer)
	// arg0/arg2 are CODE addresses in the caller's own text, not buffers —
	// they are not in the pointer mask because user_range_accessible checks
	// data reachability, and the only thing written for them is the exit
	// stub, through the new stack's own frames (thread_join_create). The
	// handler bounds both by USER_CANONICAL_MAX. arg3, the name, is a
	// buffer the mask leaves out: the handler copies it through the guarded
	// string reads, which vet every page it touches, ceiling included, so
	// the mask's check would only repeat the first part of theirs.
	SYSCALL_DEFINE(SYSCALL_THREAD,      "thread",      syscall_thread,      false, 0x00),
	SYSCALL_DEFINE(SYSCALL_THREAD_EXIT, "thread_exit", syscall_thread_exit, false, 0x00),
	SYSCALL_DEFINE(SYSCALL_MKDIR,       "mkdir",       syscall_mkdir,       false, 0x01),  // arg0 = path
	SYSCALL_DEFINE(SYSCALL_RENAME,      "rename",      syscall_rename,      false, 0x03),  // legacy arg0/1 = paths; every trailing register is ignored
	SYSCALL_DEFINE(SYSCALL_PTY_CREATE,   "pty_create",   syscall_pty_create,   false, 0x00),  // args: cols, rows — values, no pointers (GRID)
	SYSCALL_DEFINE(SYSCALL_PTY_CREATE_STREAM, "pty_create_stream", syscall_pty_create_stream, false, 0x00),  // args: cols, rows (STREAM)
    SYSCALL_DEFINE(SYSCALL_PTY_HISTORY, "pty_history", syscall_pty_history, false, 0),
    SYSCALL_DEFINE(SYSCALL_PTY_VIEWPORT, "pty_viewport", syscall_pty_viewport, false, 0x02),
	SYSCALL_DEFINE(SYSCALL_PTY_SNAPSHOT, "pty_snapshot", syscall_pty_snapshot, false, 0x02),  // arg1 = header out; arg2 = cells out, NULLABLE (max_cells 0 = header-only probe — handler validates)
	SYSCALL_DEFINE(SYSCALL_PTY_RESIZE,   "pty_resize",   syscall_pty_resize,   false, 0x00),  // args: master handle, cols, rows — values, no pointers
	SYSCALL_DEFINE(SYSCALL_NET_DIAL,  "net_dial",  syscall_net_dial,  false, 0x01),  // arg0 = os64_netdest_t in ptr
	SYSCALL_DEFINE(SYSCALL_SYNC_ALL,  "sync_all",  syscall_sync_all,  false, 0x00),  // no args — the broom sweeps the whole floor
	SYSCALL_DEFINE(SYSCALL_SHUTDOWN,  "shutdown",  syscall_shutdown,  false, 0x00),  // no args, no return — the ordered descent (shutdown.c)
	SYSCALL_DEFINE(SYSCALL_TASKID,    "taskid",    syscall_taskid,    false, 0x00),  // no args — who am I? (V1's question, V1's answer: a number in a register; os64's noun)
	SYSCALL_DEFINE(SYSCALL_SET_TIME,  "set_time",  syscall_set_time,  false, 0x00),  // arg0 = UTC epoch bits; monotonic clock is untouched
	SYSCALL_DEFINE(SYSCALL_HEAP_REPORT, "heap_report", syscall_heap_report, false, 0x01),  // arg0 = user VA of an os64_heap_report_t (0 withdraws)
	SYSCALL_DEFINE(SYSCALL_TTY_HANDLE, "tty_handle", syscall_tty_handle, false, 0x00),  // no args — the answer is a property of the ASKER
	SYSCALL_DEFINE(SYSCALL_CONF_RESOLVE, "conf_resolve", syscall_conf_resolve, false, 0x03),  // arg0 = name in, arg1 = path out; arg4 = don't probe
	SYSCALL_DEFINE(SYSCALL_MOUNT,   "mount",   syscall_mount,   false, 0x03),  // arg0 = partition name/GUID, arg1 = mount point, arg2 = OS64_MOUNT_* flags
	SYSCALL_DEFINE(SYSCALL_UNMOUNT, "unmount", syscall_unmount, false, 0x01),  // arg0 = mount point
	SYSCALL_DEFINE(SYSCALL_RENAME_WITH_FLAGS, "rename_with_flags", syscall_rename_with_flags, false, 0x03),  // arg0/1 = paths, arg2 = OS64_RENAME_*
	SYSCALL_DEFINE(SYSCALL_NET_ANNOUNCE, "net_announce", syscall_net_announce, false, 0x01),  // arg0 = os64_netdest_t in ptr (ip 0)
	// ── GUI (16-21): GRAPHICS.md's userland boundary, live 2026-08-17.
	// Ownership (migration step 1) went in BEFORE these doors opened: every
	// handle below is checked against its owner inside gui_client.c, so a
	// task can never touch a window it did not create. 22 (event_wait) ships
	// LAST with the block/wake plumbing (migration step 5). Nullable
	// pointers stay OUT of the masks per the SETENV precedent — their
	// handlers validate the copy instead.
	SYSCALL_DEFINE(SYSCALL_GUI_WINDOW_CREATE,      "gui_window_create",      syscall_gui_window_create,      false, 0x01),  // arg0 = title string
	SYSCALL_DEFINE(SYSCALL_GUI_WINDOW_DESTROY,     "gui_window_destroy",     syscall_gui_window_destroy,     false, 0x00),  // arg0 = handle (a number, not a pointer)
	SYSCALL_DEFINE(SYSCALL_GUI_WINDOW_SET_TITLE,   "gui_window_set_title",   syscall_gui_window_set_title,   false, 0x00),  // arg1 = title string, validated by the handler's copy (see there for why not the mask)
	SYSCALL_DEFINE(SYSCALL_GUI_WINDOW_GET_SURFACE, "gui_window_get_surface", syscall_gui_window_get_surface, false, 0x02),  // arg1 = surface_t out
	SYSCALL_DEFINE(SYSCALL_GUI_WINDOW_PUBLISH,     "gui_window_publish",     syscall_gui_window_publish,     false, 0x00),  // arg1 = rect_t in OR NULL (nullable — handler validates)
	SYSCALL_DEFINE(SYSCALL_GUI_EVENT_POLL,         "gui_event_poll",         syscall_gui_event_poll,         false, 0x02),  // arg1 = input_event_t out
	SYSCALL_DEFINE(SYSCALL_GUI_SCREEN_INFO,        "gui_screen_info",        syscall_gui_screen_info,        false, 0x00),  // arg0/arg1 = uint32_t outs, EITHER may be NULL (handler validates)
	SYSCALL_DEFINE(SYSCALL_GUI_EVENT_WAIT,         "gui_event_wait",         syscall_gui_event_wait,         false, 0x00),  // arg1 = input_event_t out OR NULL (nullable: NULL = wait, don't take — handler validates); BLOCKS (like read)
    SYSCALL_DEFINE(SYSCALL_GUI_WINDOW_SET_CONTENT_SIZE,"gui_window_set_content_size",syscall_gui_window_set_content_size,false,0),
    SYSCALL_DEFINE(SYSCALL_GUI_CORNER_PLACE,"gui_corner_place",syscall_gui_corner_place,false,0),
    SYSCALL_DEFINE(SYSCALL_GUI_WINDOW_SET_PINNED,"gui_window_set_pinned",syscall_gui_window_set_pinned,false,0),
    SYSCALL_DEFINE(SYSCALL_GUI_WINDOW_SET_FULL_SCREEN,"gui_window_set_full_screen",syscall_gui_window_set_full_screen,false,0),
    SYSCALL_DEFINE(SYSCALL_GUI_WINDOW_FOCUS,"gui_window_focus",syscall_gui_window_focus,false,0),
    SYSCALL_DEFINE(SYSCALL_GUI_EVENT_WAIT_ANY,"gui_event_wait_any",syscall_gui_event_wait_any,false,0),
    SYSCALL_DEFINE(SYSCALL_GUI_WINDOW_GET_CONTENT_RECT,"gui_window_get_content_rect",syscall_gui_window_get_content_rect,false,0),
	SYSCALL_DEFINE(SYSCALL_GUI_WINDOW_SET_MIN_SIZE, "gui_window_set_min_size", syscall_gui_window_set_min_size, false, 0x00),
	SYSCALL_DEFINE(SYSCALL_GUI_WINDOW_GET_STATE,   "gui_window_get_state",   syscall_gui_window_get_state,   false, 0x02),  // arg1 = os64_gui_window_state_t out
	SYSCALL_DEFINE(SYSCALL_GUI_EVENT_RING,         "gui_event_ring",         syscall_gui_event_ring,         false, 0x00),  // scalar window handle and mask
	SYSCALL_DEFINE(SYSCALL_GUI_FRAME_REQUEST,      "gui_frame_request",      syscall_gui_frame_request,      false, 0x00),  // scalar handle and flags; never blocks (the answer is an event), resolves no path
	SYSCALL_DEFINE(SYSCALL_GUI_FRAME_TAKE,         "gui_frame_take",         syscall_gui_frame_take,         false, 0x02),  // arg1 = input_event_t out; never blocks, resolves no path
	SYSCALL_DEFINE(SYSCALL_GUI_PLANE_CREATE,       "gui_plane_create",       syscall_gui_plane_create,       false, 0x00),  // scalars: handle, width, height
	SYSCALL_DEFINE(SYSCALL_GUI_PLANE_SURFACE,      "gui_plane_surface",      syscall_gui_plane_surface,      false, 0x04),  // arg2 = os64_gui_plane_surface_t out
	SYSCALL_DEFINE(SYSCALL_GUI_PLANE_PUBLISH,      "gui_plane_publish",      syscall_gui_plane_publish,      false, 0x00),  // scalars: handle, plane, width, height
	SYSCALL_DEFINE(SYSCALL_GUI_PLANE_DESTROY,      "gui_plane_destroy",      syscall_gui_plane_destroy,      false, 0x00),  // scalars: handle, plane
	SYSCALL_DEFINE(SYSCALL_GUI_WINDOW_PUBLISH_EDITS, "gui_window_publish_edits", syscall_gui_window_publish_edits, false, 0x00),  // arg1 damage OR NULL, arg2 edits (NULL when none): both copied by the handler
	SYSCALL_DEFINE(SYSCALL_GUI_PLANE_FRAME_WAIT,   "gui_plane_frame_wait",   syscall_gui_plane_frame_wait,   false, 0x08),  // arg3 = os64_gui_plane_frame_t out; blocks, resolves no path
	SYSCALL_DEFINE(SYSCALL_GUI_PLANE_POKE,         "gui_plane_poke",         syscall_gui_plane_poke,         false, 0x00),  // scalars: handle, plane
	// arg1 is a CODE address the kernel will one day jump to, not a buffer it
	// reads — so it stays OUT of the pointer mask (which validates readable
	// user memory) and the handler range-checks it itself.
	SYSCALL_DEFINE(SYSCALL_SIGNAL_HANDLER,         "signal_handler",         syscall_signal_handler,         false, 0x00),  // arg0 = signo, arg1 = handler
	// arg0 is the frame, VALIDATED by the handler itself (magic + the running
	// handler check) rather than by the pointer mask — the mask proves a buffer
	// is readable, which is the least of what this one has to prove.
	SYSCALL_DEFINE(SYSCALL_SIGRETURN,              "sigreturn",              syscall_sigreturn,              false, 0x00),  // arg0 = the signal frame
};

// ── mount/unmount (the namespace verbs, 2026-08-30) ─────────────────────────
// Thin couriers: strings in, one vfs call in kernel context, the verdict out
// verbatim (os64/mount.h's vocabulary — the caller's next move depends on
// WHICH refusal it was, so the code travels instead of collapsing to -1).
// Neither verb takes a reader ticket in the dispatcher. Their VFS entry
// points serialize namespace mutations and close the path gate as writers.
//
// AN ARGUMENT REFUSAL ANSWERS IN mount.h's VOCABULARY, including the ones
// raised here before the vfs call is ever made. The two vocabularies
// OVERLAP NUMERICALLY and neither knows about the other:
// SYSCALL_RESULT_BAD_USER_DATA is -2, which mount(1) reads as
// OS64_MOUNT_NOT_FOUND and prints as "no partition wears that name or GUID
// (see /sys/block)" — blaming a missing partition for an argument that was
// merely unreadable or too long, and sending the reader to the wrong file.
// An argument this layer cannot even copy IS a bad argument, which is what
// mount.h's BAD_ARGS already says it covers. (The SYSCALL_RESULT_INVALID
// returns that remain below are -1, which IS BAD_ARGS numerically: they
// answer "no task" and "out of memory", for which mount.h has no word, and
// -1 at least does not accuse the disk.)
typedef struct {
	char what[64];                   // a GPT name (≤36) or a dashed GUID (36)
	char where[TASK_MAX_PATH_LEN];
	uint64_t flags;                  // OS64_MOUNT_* bits, validated in vfs_mount_explicit
	int  result;
} mountop_params_t;

static void mount_do(void *arg)
{
	mountop_params_t *p = (mountop_params_t *)arg;
	p->result = vfs_mount_explicit(p->what, p->where, p->flags);
}

static void unmount_do(void *arg)
{
	mountop_params_t *p = (mountop_params_t *)arg;
	p->result = vfs_unmount(p->where);
}

static bool resolve_user_path(task_t *task, const char *in, char *out, size_t outlen);

static uint64_t syscall_mount(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5)
{
	(void)arg3; (void)arg4; (void)arg5;
	core_local_storage_t *cls = get_core_local_storage();
	task_t *task = cls ? cls->task : NULL;
	if (task == NULL)
		return SYSCALL_RESULT_INVALID;

	mountop_params_t *p = kmalloc(sizeof(*p));
	if (p == NULL)
		return SYSCALL_RESULT_INVALID;

	if (!copy_user_string((const char *)arg0, p->what, sizeof(p->what)))
	{
		kfree(p);
		return (uint64_t)(int64_t)OS64_MOUNT_BAD_ARGS;
	}
	// A NULL `where` asks for the partition's own label (`mount fat` at the
	// shell = a one-token mounts.conf line). It must not touch the resolver:
	// an empty path would resolve to the caller's cwd, and "mount it at my
	// label" would quietly become "mount it wherever I happen to be".
	if (arg1 == 0)
		p->where[0] = '\0';
	else
	{
		char raw_where[TASK_MAX_PATH_LEN];
		if (!copy_user_string((const char *)arg1, raw_where, sizeof(raw_where)))
		{
			kfree(p);
			return (uint64_t)(int64_t)OS64_MOUNT_BAD_ARGS;
		}
		// WHERE names the machine-wide namespace, not a place relative to one
		// caller. Reject it before the resolver can erase that distinction.
		if (raw_where[0] == '\0')   // "" is the same ask as NULL, same resolver dodge
			p->where[0] = '\0';
		else if (raw_where[0] != '/')
		{
			kfree(p);
			return (uint64_t)(int64_t)OS64_MOUNT_BAD_ARGS;
		}
		else if (!resolve_user_path(task, raw_where, p->where, sizeof(p->where)))
		{
			kfree(p);
			return (uint64_t)(int64_t)OS64_MOUNT_BAD_ARGS;
		}
	}
	p->flags = arg2;   // a value, not a pointer — vfs_mount_explicit refuses unknown bits

	call_in_kernel_context(mount_do, p);
	int64_t r = p->result;
	kfree(p);
	return (uint64_t)r;
}

static uint64_t syscall_unmount(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5)
{
	(void)arg1; (void)arg2; (void)arg3; (void)arg4; (void)arg5;
	core_local_storage_t *cls = get_core_local_storage();
	task_t *task = cls ? cls->task : NULL;
	if (task == NULL)
		return SYSCALL_RESULT_INVALID;

	mountop_params_t *p = kmalloc(sizeof(*p));
	if (p == NULL)
		return SYSCALL_RESULT_INVALID;

	char raw_where[TASK_MAX_PATH_LEN];
	if (!copy_user_string((const char *)arg0, raw_where, sizeof(raw_where)))
	{
		kfree(p);
		return (uint64_t)(int64_t)OS64_MOUNT_BAD_ARGS;
	}
	// Unmount has the same namespace-wide path contract as mount. An empty or
	// relative name is malformed rather than an instruction involving cwd.
	if (raw_where[0] != '/')
	{
		kfree(p);
		return (uint64_t)(int64_t)OS64_MOUNT_BAD_ARGS;
	}
	if (!resolve_user_path(task, raw_where, p->where, sizeof(p->where)))
	{
		kfree(p);
		return (uint64_t)(int64_t)OS64_MOUNT_BAD_ARGS;
	}

	call_in_kernel_context(unmount_do, p);
	int64_t r = p->result;
	kfree(p);
	return (uint64_t)r;
}

// Which syscalls are PATH OPERATIONS — the readers of the vfs path gate
// (vfs.h). One list, consulted by the dispatcher, so the enter/exit pairing
// lives in exactly one place instead of threading through eight handlers'
// dozen return paths. A path op is anything that resolves a path and then
// acts on the filesystem it resolved to: unmount closes the gate, and this
// list is what it is closing against. SPAWN covers the ELF loader's and the
// shared-object registry's opens (they run inside task_create, inside the
// spawn call).
//
// NEITHER NAMESPACE VERB APPEARS HERE. Mount stats a parent, so it looked
// like a reader and rode as one — but a reader is something the namespace
// may change underneath, and mount CHANGES the namespace. It and unmount
// exclude each other (and themselves) through vfs.c's kNamespaceLock; a
// reader ticket would have let two of them run at once, which is the whole
// bug. Nor does CLOSE belong here: it resolves no path, and its race with
// unmount is answered by `closing` in struct file.
static bool syscall_is_path_op(uint64_t nr)
{
	switch (nr)
	{
		case SYSCALL_SPAWN:
		case SYSCALL_OPEN:
		case SYSCALL_CHDIR:
		case SYSCALL_STAT:
		case SYSCALL_UNLINK:
		case SYSCALL_MKDIR:
		case SYSCALL_RENAME:
		case SYSCALL_RENAME_WITH_FLAGS:
		case SYSCALL_CONF_RESOLVE:
			return true;
		default:
			return false;
	}
}

uint64_t _syscall_dispatch(
	uint64_t syscall_number,
	uint64_t arg0, uint64_t arg1, uint64_t arg2,
	uint64_t arg3, uint64_t arg4, uint64_t arg5)
{
	const uint64_t raw_args[6] = { arg0, arg1, arg2, arg3, arg4, arg5 };
	uint64_t prepared_args[6] = {0};
	bool switched_cr3 = false;
	uint64_t entry_cr3 = 0;

	// The terminate checkpoint. Every task that is DOING anything passes
	// through here constantly (cat's write loop = thousands of crossings a
	// second), so a pending terminate — set at a keystroke (Ctrl+C) or by a
	// write to /proc/<id>/ctl — is enforced within microseconds, and in the
	// victim's own context, where task_exit is safe. Tasks that are BLOCKED
	// instead get here via their woken blocking loops (see
	// raise_terminating_signal_and_die). Only a syscall-free ring-3 spin
	// evades this boundary entirely — and the forced-syscall push in
	// scheduler.c closes that gap.
	// Hoisted out of the block below so the DELIVERY hook at the end of this
	// function can reuse them — one lookup, and the two halves of the signal
	// story (default action on the way in, handler on the way out) provably
	// talk about the same thread.
	core_local_storage_t *sig_cls = get_core_local_storage();
	thread_t *sig_thread = sig_cls ? sig_cls->currentThread : NULL;
	// THE TASK COMES FROM THE THREAD, NEVER FROM CLS — and this is not
	// pedantry, it is a bug that shipped and was caught on glass the same day
	// (2026-08-23). cls->task and cls->currentThread are not updated
	// atomically, so for a window right after a thread MIGRATES CORES they
	// disagree: the core has the new thread but still names the task it was
	// idling for. Reading the handler table out of cls->task then asks the
	// IDLE task whether it installed a handler, gets "no", and kills a
	// program that had one — intermittently, depending on whether the thread
	// happened to move. thread->ownerTask cannot be out of sync with the
	// thread, because it IS part of the thread.
	//
	// (The old code passed cls->task here too, but only ever on the way to
	// dying anyway. Making a DECISION depend on it is what turned a cosmetic
	// staleness into a lost program.)
	task_t *sig_task = sig_thread ? (task_t *)sig_thread->ownerTask : NULL;
	{
		// A pending terminate kills only when NOTHING will catch it. A task
		// that installed a handler for this signal gets it delivered on the
		// way out instead — which is the whole point of the registration
		// syscall, and why the default action has to ask first.
		if (sig_thread && (sigset_any(sig_thread->signals.sigind, SIGNALS_TERMINATING)) &&
		    !signal_has_handler_for_pending(sig_task, sig_thread))
			raise_terminating_signal_and_die(sig_task, sig_thread);
	}

	// Remember the address space we arrived on for the exit tripwire below.
	asm volatile("mov %0, cr3" : "=r"(entry_cr3));

	// EVERY WAY OUT OF THIS FUNCTION GOES THROUGH THE DELIVERY EPILOGUE
	// (Codex #29 rd26). The three refusals below used to `return` directly,
	// which skipped the one place a handler gets armed — so a program looping
	// on a rejected call (bad number, empty slot, an argument that fails
	// validation) had a pending, handled signal that nothing ever delivered:
	// the entry checkpoint granted the reprieve, the exit hook never ran.
	// The scheduler's §10 visit would catch the loop eventually, when it found
	// the thread in ring 3 — but "the other path will probably get it" is not
	// the contract, and SIGNALS.md promises the dispatcher covers every
	// syscall return. So a refusal is a RESULT, and results are delivered on.
	uint64_t result;
	syscall_entry_t *entry = NULL;

	if (syscall_number >= MAX_SYSCALLS)
	{
        printd(DEBUG_SYSCALL, "SYSCALL: invalid number %lu\n", syscall_number);
        result = SYSCALL_RESULT_INVALID;
        goto deliver_and_return;
	}

	entry = &syscall_table[syscall_number];
	if (!entry->func)
	{
        printd(DEBUG_SYSCALL, "SYSCALL: unimplemented number %lu\n", syscall_number);
        result = SYSCALL_RESULT_INVALID;
        goto deliver_and_return;
	}

	if (!prepare_syscall_args(entry, raw_args, prepared_args))
	{
        printd(DEBUG_SYSCALL, "SYSCALL: user argument validation failed for %lu\n", syscall_number);
        result = SYSCALL_RESULT_BAD_USER_DATA;
        goto deliver_and_return;
	}

	if (entry->needs_cr3_switch)
	{
		switch_to_kernel_cr3();
		switched_cr3 = true;
	}

	if (entry->trace_enabled)
	{
		log_syscall_invocation(entry, prepared_args);
	}

	// The path gate's reader bracket (vfs.h): whole-handler, so "resolved but
	// not yet opened" is a state unmount can never observe.
	bool path_op = syscall_is_path_op(syscall_number);
	if (path_op)
		vfs_path_enter();

	// The call a refused user copy records (thread.h syscallNow); the
	// thread's, since a handler that parks may wake on another CPU. It is
	// also what makes a wait inside the handler time the stretch after it
	// (wait_if.h), whose last one ends here, as the handler returns.
	thread_t *caller = current_thread();
	if (caller != NULL)
	{
		caller->syscallNow = (int64_t)syscall_number;
		// No stretch is inherited from outside the call, whatever path
		// left one open.
		caller->waitStretchUs = 0;
	}
	result = entry->func(
		prepared_args[0], prepared_args[1], prepared_args[2],
		prepared_args[3], prepared_args[4], prepared_args[5]);
	wait_if_syscall_done(syscall_number);
	if (caller != NULL)
		caller->syscallNow = -1;

	if (path_op)
		vfs_path_exit();

	if (switched_cr3)
	{
		restore_user_cr3();
	}

	// Boundary tripwire (a keeper from the 32-bit OS): a syscall must leave on
	// the same address space it arrived on.  Escaping to ring 3 with the kernel
	// CR3 still loaded "works" (kernel maps are a superset) right up until it
	// corrupts something unrelated, so catch it here where the cause is obvious.
	// (Threads that legitimately ARRIVED on the kernel CR3 are exempt.)
	uint64_t exit_cr3 = 0;
	asm volatile("mov %0, cr3" : "=r"(exit_cr3));
	if (exit_cr3 != entry_cr3)
	{
		panic("_syscall_dispatch: syscall %lu (%s) entered on CR3 %#lx but is leaving on %#lx\n",
		      syscall_number, entry->name ? entry->name : "(unnamed)", entry_cr3, exit_cr3);
	}

	// ── SIGNAL DELIVERY, on the way out ─────────────────────────────────────
	//
	// The refusals above jump straight here (rd26): no CR3 switch happened for
	// them, so the tripwire has nothing to say, and `result` is the refusal.
deliver_and_return:
	// HERE, and not at the checkpoint on the way IN, because the syscall's
	// return value has to survive the handler. Delivering before the body ran
	// would skip the syscall entirely and resume afterwards as though it had
	// happened — a `read` that silently never read. Delivering here means the
	// call completes, its answer goes into the frame, and sigreturn puts it
	// back in RAX.
	//
	// One place, not nine: the nine checkpoints exist so a PARKED thread
	// notices a terminate in its own context, and they still do. Every one of
	// them returns through here, so this is where a handler gets armed.
	//
	// Deliberately last: after the CR3 tripwire, so a delivery can never be
	// blamed for an address-space escape it did not cause, and after the
	// syscall body, so `result` is the real answer.
	// Same rule as the entry checkpoint: the task comes from the THREAD.
	// Delivering against cls->task would build a frame from one program's
	// handler table onto another program's stack.
	if (sig_thread != NULL && sig_task != NULL &&
	    signal_deliver_pending(sig_task, sig_thread, result) == SIGNAL_DELIVER_FAILED)
	{
		// A handled signal is pending and the frame could not be written —
		// the stack is unusable (SIGNALS.md §9). The handler cannot run, so
		// the DEFAULT ACTION does, here in the victim's own context, exactly
		// as if no handler had been installed. The alternative — shrugging —
		// leaves a signal that neither delivers nor kills, and a program
		// livelocked on INTERRUPTED (see signal_deliver_result_t).
		raise_terminating_signal_and_die(sig_task, sig_thread);
		__builtin_unreachable();
	}

	return result;
}

void switch_to_kernel_cr3(void)
{
	uint64_t current_cr3 = 0;
	asm volatile("mov %0, cr3" : "=r"(current_cr3));

	uint32_t cpu_index = get_current_cpu_index();
	g_saved_cr3[cpu_index] = current_cr3;
	g_saved_cr3_valid[cpu_index] = true;

	if (current_cr3 != (uint64_t)kKernelPML4)
	{
		asm volatile("mov cr3, %0" :: "r"((uint64_t)kKernelPML4) : "memory");
	}
}

void restore_user_cr3(void)
{
	uint32_t cpu_index = get_current_cpu_index();
	if (!g_saved_cr3_valid[cpu_index])
	{
		return;
	}

	uint64_t user_cr3 = g_saved_cr3[cpu_index];
	g_saved_cr3_valid[cpu_index] = false;

	if (user_cr3 && user_cr3 != (uint64_t)kKernelPML4)
	{
		asm volatile("mov cr3, %0" :: "r"(user_cr3) : "memory");
	}
}

// ── User-range pre-validation ────────────────────────────────────────────────
// The copy helpers below memcpy through user VAs in ring 0.  A fault during
// that copy is FINE when the page is demand-pageable — the #PF handler maps it
// and the access retries — but a WILD pointer (no VMA, nothing mapped) faults
// in KERNEL mode, and a kernel-mode fault with no VMA is, correctly, a panic.
// An app must not be able to panic the OS by handing a syscall a garbage
// pointer (ls did exactly that, 2026-07-22), so every page of a user range is
// vetted before the memcpy touches it:
//   - Any byte at or above USER_CANONICAL_MAX → reject the whole range. That
//     is the ceiling of a USER address, and this function enforces it itself
//     so no caller can forget it. Above it lies non-canonical space, where a
//     ring-0 access is a #GP with no fixup — a panic — and then the kernel's
//     own half. The page walk below cannot be trusted with either: it indexes
//     with bits 39-47 and never looks at 48-63, so a non-canonical address
//     walks SOME real table (a shared kernel-half one when bit 47 is set, the
//     task's own when it is clear) and comes back "present".
//   - First virtual page → reject: the pager cannot resolve the NULL guard,
//     even if a VMA covers it.
//   - A page ring 3 could reach right now → legal, on the page table's word
//     alone (paging_user_page_reachable: present and USER down the whole
//     walk, and WRITE for copy-OUT). This comes first because it is cheap
//     and it is the common case: most buffers are pages already there, many
//     on a thread's stack, which no mapping covers, so asking the list of
//     mappings first walked all of it to find nothing. It also covers the
//     kernel's own eager pages for the task (stacks, argv, env).
//   - A page PRESENT without USER → reject, whatever covers it: that is a
//     supervisor page in the task's half, a thread's kernel stack, and the
//     kernel must never copy to or from one on a program's say-so.
//   - Otherwise a VMA covering it → legal: a not-present page is demand
//     paging waiting to happen. For copy-OUT the VMA must also be writable —
//     a store to a read-only page would be a ring-0 protection violation,
//     another panic door. (CoW pages pass correctly: their VMA says
//     PROT_WRITE and the write fault resolves through the CoW branch.) Each
//     such page is looked up on its own: where mappings overlap (an ELF
//     image's segments sharing a page) the next page may be another
//     mapping's, and a lookup of the mapping just found is a step or two,
//     since it was just moved to the head.
//   - Neither → wild pointer; reject, so the syscall fails with
//     SYSCALL_RESULT_BAD_USER_DATA instead of the kernel faulting.
// A REFUSAL IS KEPT (user_copy_refused; /sys/memory/usercopy; one whose
// slot another writer still holds is counted instead): which
// test failed, the page, the entries the reachability walk read on it (the
// walk hands back what it judged, rather than a second walk reading
// something else), and, when the table and the mappings both said no, a
// second walk of that page read right there, whose "reachable" is the race
// caught. Kept in a fixed ring, with no lock and no log line, so a program
// passing wild pointers in a loop costs a slot write each. The answer is
// the same refusal either way.
// WHAT IT DOES NOT PROMISE: what it reads is true AT THE CHECK and not
// after: the page table's entries, read with no lock, and the mapping's
// facts, copied under the task's mapLock. A sibling's unmap between the
// check and the copy, or a sibling's exit whose stack held the buffer, is
// the program's own race, and its cost is the program's: the copy faults in
// ring 0 on a page no longer there, and the fault resumes at the copy's
// failure exit (user_copy.S; USER_COPY.md), so the call answers not copied.
// This check stays the gate all the same: a copy given an address on the
// kernel's half or page zero still panics, and a supervisor page in the
// user range (a kernel stack) does not fault in ring 0 at all, so this
// check is the only thing that refuses it.
static bool user_range_accessible(const void *user_ptr, size_t length, bool for_write, uint8_t door)
{
	uintptr_t addr = (uintptr_t)user_ptr;
	if (addr < PAGE_SIZE)
	{
		user_copy_refused(NULL, door, USER_REFUSAL_FIRST_PAGE, user_ptr, length, for_write, 0, NULL, 0,
		                  USER_REFUSAL_SECOND_NONE);
		return false;
	}

	// The subtraction form, so a length that would wrap addr + length past
	// zero is refused rather than turned into a small end.
	if (addr >= USER_CANONICAL_MAX || length > USER_CANONICAL_MAX - addr)
	{
		user_copy_refused(NULL, door, USER_REFUSAL_CEILING, user_ptr, length, for_write, 0, NULL, 0,
		                  USER_REFUSAL_SECOND_NONE);
		return false;
	}

	// THE TASK IS THE RUNNING THREAD'S OWN, read in ONE load (smp_core.h
	// current_thread). Never through a stored pointer to this CPU's storage:
	// a park can resume the thread on another CPU, and on a WAITSTI boot it
	// runs with interrupts on after one (wait_if.h), so it can be moved
	// between reading that pointer and reading its `task`, and
	// would then walk the tables of whatever task the CPU it left is running.
	// Nothing is mapped there at this task's addresses, so the check refuses,
	// and nothing faults. The old two-load read is kept beside it as a
	// tripwire, counting the times it would have named another task
	// (user_copy_moved_check; /sys/memory/usercopy's `moved mid-check`).
	thread_t *thread = current_thread();
	task_t *task = thread != NULL ? (task_t *)thread->ownerTask : NULL;
	user_copy_moved_check(task);
	if (task == NULL)
	{
		user_copy_refused(NULL, door, USER_REFUSAL_NO_TASK, user_ptr, length, for_write, 0, NULL, 0,
		                  USER_REFUSAL_SECOND_NONE);
		return false;
	}

	uintptr_t end = addr + length;   // <= USER_CANONICAL_MAX: no overflow, nothing above the ceiling

	uint64_t by_table = 0;
	bool ok = true;
	for (uintptr_t page = addr & ~(uintptr_t)(PAGE_SIZE - 1); page < end; page += PAGE_SIZE)
	{
		uint64_t walk[4];
		uint8_t walked;
		if (paging_user_page_walk((pt_entry_t *)task->pml4v, page, for_write, walk, &walked))
		{
			by_table++;
			continue;
		}
		uintptr_t leaf = paging_walk_paging_table_keep_flags((pt_entry_t *)task->pml4v, page, true);
		if (leaf != 0xbadbadba && (leaf & PAGE_PRESENT) && !(leaf & PAGE_USER))
		{
			user_copy_refused(task, door, USER_REFUSAL_SUPERVISOR, user_ptr, length, for_write, page, walk, walked,
			                  USER_REFUSAL_SECOND_NONE);
			ok = false;
			break;
		}
		vma_facts_t facts;
		if (!vma_lookup_facts(task, page, &facts))
		{
			// The table and the mappings both say no: the walk read once
			// more, here, to tell a page that is not there from one a race
			// hid from the first read.
			uint64_t again[4];
			uint8_t read_again;
			bool now = paging_user_page_walk((pt_entry_t *)task->pml4v, page, for_write, again, &read_again);
			user_copy_refused(task, door, USER_REFUSAL_NO_MAPPING, user_ptr, length, for_write, page, walk, walked,
			                  now ? USER_REFUSAL_SECOND_REACHABLE : USER_REFUSAL_SECOND_STILL_NO);
			ok = false;
			break;
		}
		if (for_write && !(facts.prot & PROT_WRITE))
		{
			user_copy_refused(task, door, USER_REFUSAL_NOT_WRITABLE, user_ptr, length, for_write, page, walk, walked,
			                  USER_REFUSAL_SECOND_NONE);
			ok = false;
			break;
		}
	}
	if (by_table != 0)
		vma_note_table_answers(task, by_table);
	return ok;
}

// A NULL user pointer, refused before the check, kept as the check's own
// refusals are.
static void null_refused(uint8_t door, size_t length, bool for_write)
{
	user_copy_refused(NULL, door, USER_REFUSAL_IS_NULL, NULL, length, for_write, 0, NULL, 0, USER_REFUSAL_SECOND_NONE);
}

bool validate_and_copy_user_data(const void* user_ptr, size_t length, void* kernel_buffer)
{
	if (!user_ptr || !kernel_buffer || length == 0)
	{
		if (!user_ptr)
			null_refused(USER_REFUSAL_NULL, length, false);
		return false;
	}

	// The ceiling, the NULL guard and the mapping, all in one place.
	if (!user_range_accessible(user_ptr, length, false, USER_REFUSAL_COPY_IN))
	{
		return false;
	}

	// A page a sibling takes away between the check and the copy fails the
	// copy, not the machine (USER_COPY.md); the buffer is then partly
	// written, and the caller acts on none of it.
	return user_copy_in(kernel_buffer, user_ptr, length) == 0;
}

void log_syscall_invocation(const syscall_entry_t* entry, const uint64_t args[6])
{
	if (!entry)
	{
		return;
	}

	size_t index = (size_t)(entry - syscall_table);
	const char *name = entry->name ? entry->name : "(unnamed)";
    printd(DEBUG_SYSCALL,
           "SYSCALL: #%zu %s args=%#lx,%#lx,%#lx,%#lx,%#lx,%#lx\n",
           index, name,
           args[0], args[1], args[2], args[3], args[4], args[5]);
}

// This CPU's number in one load (smp_core.h current_cpu): the caller may run
// with interrupts on, and a pointer to the storage read first could be the
// storage of a CPU the thread has since left.
static inline uint32_t get_current_cpu_index(void)
{
	uint64_t cpu = current_cpu();
	if (cpu >= MAX_CPUS)
	{
		return 0;
	}

	return (uint32_t)cpu;
}

// Boundary validation of user-pointer arguments, driven by the entry's
// user_ptr_arg_mask.  Only args the table declares as pointers are checked —
// see the mask's comment in syscall.h for why checking all six is a bug, not
// extra safety.  NULL is allowed through here so handlers can give it a
// per-call meaning (the copy helpers reject NULL where it matters).  The
// bound is USER_CANONICAL_MAX, the same ceiling user_range_accessible
// enforces for the copy helpers; this is only the early refusal, before the
// handler runs.
static bool prepare_syscall_args(const syscall_entry_t *entry, const uint64_t incoming[6], uint64_t prepared[6])
{
	memcpy(prepared, incoming, sizeof(uint64_t) * 6);

	for (size_t i = 0; i < 6; ++i)
	{
		if (!(entry->user_ptr_arg_mask & (1u << i)))
		{
			continue;
		}

		if (prepared[i] == 0)
		{
			continue;
		}

		if (prepared[i] >= USER_CANONICAL_MAX)
		{
			return false;
		}
	}

	return true;
}

// ── User-copy CR3 window ─────────────────────────────────────────────────────
// The dispatcher may already have moved this core to the kernel CR3 (entries
// with needs_cr3_switch), but user pointers only resolve under the USER CR3.
// The copy helpers below therefore run inside a "window": open() drops back to
// the user CR3 the dispatcher saved for this core (when there is one), and
// close() restores whatever was loaded before. The CR3 a thread is preempted
// on is the one it resumes on (its regs), so a preemption inside the window
// is safe. The SAVED CR3 is the core's, though, and right only while the
// syscall stays on the core that saved it: from entry (SFMASK clears IF)
// until its first park, which may resume it on another core
// (scheduler_trigger; wait_if.h gives it back IF=0, but on that core). An
// entry with needs_cr3_switch that parks would need its saved CR3 kept on
// the thread, not the core.
static uint64_t user_cr3_window_open(bool *switched)
{
        uint64_t original_cr3 = 0;
        asm volatile("mov %0, cr3" : "=r"(original_cr3));

        *switched = false;
        if (original_cr3 == (uint64_t)kKernelPML4)
        {
                uint32_t cpu_index = get_current_cpu_index();
                if (g_saved_cr3_valid[cpu_index])
                {
                        uint64_t user_cr3 = g_saved_cr3[cpu_index];
                        if (user_cr3 && user_cr3 != (uint64_t)kKernelPML4)
                        {
                                asm volatile("mov cr3, %0" :: "r"(user_cr3) : "memory");
                                *switched = true;
                        }
                }
        }

        return original_cr3;
}

static void user_cr3_window_close(uint64_t original_cr3, bool switched)
{
        if (switched)
        {
                asm volatile("mov cr3, %0" :: "r"(original_cr3) : "memory");
        }
}

// Copy a NUL-terminated string from user space into a kernel buffer, walking
// byte-by-byte so an unterminated user string can't run past buffer_len.
// Returns false if the user range is invalid or no NUL appears within the
// buffer (the buffer is still NUL-terminated for safe logging either way).
static bool copy_user_string(const char *user_str, char *buffer, size_t buffer_len)
{
        if (!user_str || !buffer || buffer_len == 0)
        {
                if (!user_str)
                        null_refused(USER_REFUSAL_NULL, buffer_len, false);
                return false;
        }

        bool switched = false;
        uint64_t original_cr3 = user_cr3_window_open(&switched);

        bool success = false;
        size_t written = 0;
        while (written < buffer_len)
        {
                char ch = 0;
                if (!validate_and_copy_user_data(user_str + written, sizeof(char), &ch))
                {
                        goto out;
                }

                buffer[written++] = ch;
                if (ch == '\0')
                {
                        success = true;
                        goto out;
                }
        }

        buffer[buffer_len - 1] = '\0';

out:
        if (!success)
                buffer[written < buffer_len ? written : buffer_len - 1] = '\0';
        user_cr3_window_close(original_cr3, switched);
        return success;
}

// How long a user string is, reading no further than `cap` bytes: 1 with
// *len set when its terminator lies within them, 0 when it does not, -1 when
// a byte before the terminator cannot be read (a page the check refused, or
// one a sibling took away during the scan). A page is vetted once, because a
// spawn measures up to a mebibyte of arguments with interrupts masked, and
// vetting that a byte at a time is a million VMA lookups; it is then read in
// pieces of at most 256 bytes through user_copy_in (USER_COPY.md: the copy
// routines are the only instructions that touch user memory), and a piece
// never crosses the end of the page the check just passed, so a string
// ending near the end of the last mapped page still measures. The answer is
// only as current as the scan: user memory can change after it, so a caller
// that copies bounds its copy by the length measured and refuses what does
// not arrive terminated.
static int user_string_length(const char *user_str, size_t cap, size_t *len)
{
        if (user_str == NULL)
        {
                null_refused(USER_REFUSAL_NULL, cap, false);
                return -1;
        }

        bool switched = false;
        uint64_t original_cr3 = user_cr3_window_open(&switched);

        int verdict = 0;
        size_t n = 0;
        while (n < cap)
        {
                uintptr_t at = (uintptr_t)user_str + n;
                size_t chunk = PAGE_SIZE - (at & (PAGE_SIZE - 1));
                if (chunk > cap - n)
                {
                        chunk = cap - n;
                }
                if (!user_range_accessible((const void *)at, chunk, false, USER_REFUSAL_STRING))
                {
                        verdict = -1;
                        break;
                }

                size_t k = 0;
                bool ended = false, unread = false;
                while (k < chunk && !ended)
                {
                        char piece[256];
                        size_t take = chunk - k < sizeof(piece) ? chunk - k : sizeof(piece);
                        if (user_copy_in(piece, (const char *)at + k, take) != 0)
                        {
                                unread = true;
                                break;
                        }
                        size_t i = 0;
                        while (i < take && piece[i] != '\0')
                        {
                                i++;
                        }
                        k += i;
                        ended = i < take;
                }
                if (unread)
                {
                        verdict = -1;
                        break;
                }
                n += k;
                if (ended)
                {
                        *len = n;
                        verdict = 1;
                        break;
                }
        }

        user_cr3_window_close(original_cr3, switched);
        return verdict;
}

// Copy exactly `length` bytes from user space into a kernel buffer.  The
// length-based sibling of copy_user_string, for payloads that aren't strings
// (write() buffers may legally contain NUL bytes).
static bool copy_user_buffer(const void *user_src, void *kernel_dst, size_t length)
{
        if (!user_src || !kernel_dst || length == 0)
        {
                if (!user_src)
                        null_refused(USER_REFUSAL_NULL, length, false);
                return false;
        }

        bool switched = false;
        uint64_t original_cr3 = user_cr3_window_open(&switched);

        bool success = validate_and_copy_user_data(user_src, length, kernel_dst);

        user_cr3_window_close(original_cr3, switched);
        return success;
}

// Copy `length` bytes from a kernel buffer OUT to user space — the reverse of
// copy_user_buffer, for read()'s result. The destination is vetted the same
// way (user_range_accessible: below the ceiling, mapped, and writable).
static bool copy_to_user_buffer(void *user_dst, const void *kernel_src, size_t length)
{
        if (!user_dst || !kernel_src || length == 0)
        {
                if (!user_dst)
                        null_refused(USER_REFUSAL_NULL, length, true);
                return false;
        }

        if (!user_range_accessible(user_dst, length, true, USER_REFUSAL_COPY_OUT))
        {
                return false;
        }

        bool switched = false;
        uint64_t original_cr3 = user_cr3_window_open(&switched);

        // A page a sibling takes away between the check and the copy fails
        // the copy, not the machine (USER_COPY.md): what had been copied
        // stays where it landed, and the call answers not copied.
        bool copied = user_copy_out(user_dst, kernel_src, length) == 0;

        user_cr3_window_close(original_cr3, switched);
        return copied;
}

static uint64_t syscall_wifi_station(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5)
{
	(void)arg2; (void)arg3; (void)arg4; (void)arg5;
	thread_t *caller = current_thread();
	task_t *task = caller != NULL ? (task_t *)caller->ownerTask : NULL;
	if (!ax210_station_owns(task))
		return SYSCALL_RESULT_INVALID;

	switch (arg0) {
	case OS64_WIFI_START:
		return ax210_station_start(task);
	case OS64_WIFI_READ: {
		os64_wifi_event_t event;
		if (!user_range_accessible((void *)arg1, sizeof(event), true, USER_REFUSAL_COPY_OUT))
			return SYSCALL_RESULT_INVALID;
		int result = ax210_station_read(task, &event);
		if (result == 1 && !copy_to_user_buffer((void *)arg1, &event, sizeof(event)))
			return SYSCALL_RESULT_INVALID;
		return result;
	}
	case OS64_WIFI_SEND: {
		os64_wifi_reply_t reply;
		if (!copy_user_buffer((const void *)arg1, &reply, sizeof(reply)))
			return SYSCALL_RESULT_INVALID;
		return ax210_station_send(task, &reply, NULL);
	}
	case OS64_WIFI_COMMIT_KEYS: {
		os64_wifi_commit_t commit;
		int result = -1;
		if (copy_user_buffer((const void *)arg1, &commit, sizeof(commit)))
			result = ax210_station_send(task, &commit.reply, &commit.keys);
		crypto_wipe(&commit, sizeof(commit));
		return result;
	}
	default:
		return SYSCALL_RESULT_INVALID;
	}
}

static uint64_t syscall_yield(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5)
{
	(void)arg0;
	(void)arg1;
	(void)arg2;
	(void)arg3;
	(void)arg4;
	(void)arg5;

	// scheduler_trigger: genuine APIC self-IPI into the scheduler, same entry
	// semantics as the timer path (in-service bit, EOI discipline).  Returns
	// as soon as the scheduler decides — immediately if nothing else is
	// runnable, after a context-switch round trip if something was.
	// (Replaced scheduler_yield, whose direct software `int` bypassed APIC
	// nesting protection and whose empty-queue path slept a full tick.)
	scheduler_trigger(NULL);
	return 0;
}

static uint64_t syscall_debug_log(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5)
{
	(void)arg2;
	(void)arg3;
	(void)arg4;
	(void)arg5;

	const char *user_message = (const char*)arg0;
    char kernel_buffer[MAX_LOG_MESSAGE_SIZE];

    if (!copy_user_string(user_message, kernel_buffer, sizeof(kernel_buffer)))
	{
		return SYSCALL_RESULT_BAD_USER_DATA;
	}

	printd(DEBUG_APPLICATION,"[user] %s\n", kernel_buffer);

	// arg1 = flags (see abi syscall_numbers.h). SERIAL: put the line on the
	// wire NOW, directly — a beacon that no log claim can redirect. One
	// stitched buffer, one call, so concurrent beacons from other cores
	// interleave between lines rather than inside them. The ring copy above
	// still happens: a beacon is a log line too ("never drop a byte" cuts
	// both ways — the file must not be missing lines the wire showed).
	if (arg1 & OS64_DEBUG_LOG_SERIAL)
	{
		char wire[MAX_LOG_MESSAGE_SIZE + 16];
		snprintf(wire, sizeof(wire), "[user] %s\n", kernel_buffer);
		serial_print_string(wire);
	}
	return 0;
}

// exit(code) — terminate the calling task.  arg0 becomes the task's retVal
// (harvested by task_wait / the test harness) unless another thread has
// already claimed the task's teardown, in which case the code offered
// before that claim stands (task_offer_exit_code).  Everything after the
// offer is task_exit()'s problem: it switches to the per-core kernel interrupt
// stack and kKernelPML4 itself, marks task+thread exited, and yields away for
// good — which is why this entry runs with needs_cr3_switch=false (the
// dispatcher's save/restore bookkeeping would never get to run anyway).
static uint64_t syscall_exit(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5)
{
	(void)arg1;
	(void)arg2;
	(void)arg3;
	(void)arg4;
	(void)arg5;

	core_local_storage_t *cls = get_core_local_storage();
	task_t *task = cls ? cls->task : NULL;
	task_offer_exit_code(task, arg0);

	task_exit();
	__builtin_unreachable();
}

// Raise SIGPIPE on the calling task: it wrote to a pipe whose readers have all
// closed, i.e. it is producing into the void. DEFAULT ACTION IS TERMINATE, and
// that default is load-bearing — it is precisely what makes `yes | head -1`
// exit instead of spinning forever. We record the signal and then end the task
// through the normal exit path (retVal carries the signal so a waiting parent
// can see HOW the child died, not just that it did).
//
// A program that wants to SURVIVE a vanishing reader installs a SIGPIPE
// handler (delivery exists since 2026-08-23): the write path then raises
// SIGPIPE and returns OS64_INTERRUPTED instead of dying (Codex #29,
// 2026-08-24). This function is the default action for everyone who did NOT
// install one — which is the behavior every pipeline actually wants.
// ── The terminating signals: enforcing the default action (SIGINT.md, PROC.md)
// Same "the kernel applies the default for whoever did NOT install a handler"
// pattern as SIGPIPE below (ring 3 CAN catch these since the signals arc —
// the sentence here used to say it could not), same 128+signo retVal
// encoding for a waiting parent. The bit
// is set somewhere the victim is NOT running — at the KEYSTROKE
// (console_intr_intercept_tty, IRQ path — cat writing a huge file is not reading
// the console, so a buffered byte could never work), or by another task
// writing to /proc/<id>/ctl. The KILL happens here, at the victim's own
// syscall boundary, in its own context — free to sleep, safe to close handles,
// through the very same task_exit path a voluntary death takes. Three roads
// lead here:
//   1. the dispatcher check in _syscall_dispatch (a busy task's next syscall)
//   2. console_read returning CONSOLE_READ_INTERRUPTED (blocked on stdin)
//   3. pipe_read/pipe_write returning PIPE_ERR_INTERRUPTED (blocked on a pipe)
//
// SIGKILL and SIGINT both terminate BY DEFAULT, but they are NOT the same
// event, and the exit status must not pretend they are: a task killed through
// ctl did not die "interrupted from the keyboard". SIGKILL wins when both are
// pending — the uncatchable one always outranks the catchable one. And since
// the signals arc, SIGINT (with HUP, TERM, PIPE) IS catchable from ring 3:
// every road into this function first asks current_thread_will_catch (just
// below), and a thread with a handler installed is turned back with
// OS64_INTERRUPTED instead — so this function is reached only when nothing
// will catch what is pending. (This paragraph said "nothing in ring 3 can
// catch either yet" until Codex #29 rd21, one comment block above the
// function that made it false.)
// `thread` may be NULL: every call site runs in the VICTIM'S OWN context
// (that is the whole design), so the core's current thread is the right one
// to ask which bit is pending.
//
// ── current_thread_will_catch ───────────────────────────────────────────────
// Will something CATCH the terminate this thread is carrying? Asked by every
// blocking call before it applies the default action, so a program that
// installed a handler is told its wait was interrupted instead of being
// executed on the way to the signal it asked for.
//
// THE TASK COMES FROM THE THREAD. cls->task and cls->currentThread describe
// one thing but are two stores, and a decision made on the wrong one killed a
// program with a handler installed (2026-08-23 — see scheduler_load_thread,
// where the window itself is now closed). thread->ownerTask cannot lag,
// because it is part of the thread.
//
// SINCE THE SIGWINCH SLICE a park can also end for a signal whose default is
// NOT death (signal_park_must_end): the loop got up because a handler was
// installed for it. If that handler has been uninstalled by a sibling in the
// meantime, the honest answer is still "you will not die" — there is no
// terminate pending, so the ladder below would have nothing to name and
// would hang a SIGINT tag (130) on a program that merely had its window
// dragged. So: with nothing terminating pending, the wait was interrupted
// and that is all; the orphaned non-death bit is consumed at the pick.
static bool current_thread_will_catch(void)
{
	core_local_storage_t *c = get_core_local_storage();
	thread_t *th = c ? c->currentThread : NULL;
	if (th == NULL)
		return false;
	if (!sigset_any(th->signals.sigind, SIGNALS_TERMINATING))
		return true;
	return signal_has_handler_for_pending((task_t *)th->ownerTask, th);
}

static void raise_terminating_signal_and_die(task_t *task, thread_t *thread)
{
	if (thread == NULL)
	{
		core_local_storage_t *cls = get_core_local_storage();
		thread = cls ? cls->currentThread : NULL;
	}

	// WHICH signal killed it, in precedence order — the uncatchable one first,
	// then the two that name an ending world, then the keyboard's. The corpse
	// wears one tag and it should be the most specific true one.
	signal_set_t pending = (thread != NULL) ? thread->signals.sigind
	                                        : (signal_set_t){0};
	const char *why = "SIGINT";
	uint64_t code = SIGNALS_EXIT_SIGINT;

	if (sigset_has(pending, SIGKILL))      { why = "SIGKILL"; code = SIGNALS_EXIT_SIGKILL; }
	else if (sigset_has(pending, SIGTERM)) { why = "SIGTERM"; code = SIGNALS_EXIT_SIGTERM; }
	else if (sigset_has(pending, SIGHUP))  { why = "SIGHUP";  code = SIGNALS_EXIT_SIGHUP;  }
	// SIGPIPE joins the ladder (Codex #29 rd9). It never reached here before,
	// because an uncaught SIGPIPE dies at the write() site with its own tag —
	// but a HANDLED SIGPIPE whose delivery FAILS now falls through to this
	// function, and without this arm the corpse would have worn 130 (the
	// SIGINT default below) for a death SIGINT had nothing to do with. Last
	// of the four, because it is the most local: the others describe a world
	// ending, this one describes a pipe.
	else if (sigset_has(pending, SIGPIPE)) { why = "SIGPIPE"; code = SIGNALS_EXIT_SIGPIPE; }

	if (task != NULL)
	{
		task_offer_exit_code(task, code);
		printd(DEBUG_TASK, "%s: a thread of task %s terminating (the signal's exit code is %lu)\n",
			why, task->exename, code);
	}

	task_exit();
	__builtin_unreachable();
}

// (Here stood a private `#define TASK_EXIT_SIGPIPE 141`, a second copy of a
// number whose four siblings all live in signals.h. It went when rd9 gave the
// ladder above a SIGPIPE arm and needed the same constant: two spellings of
// one exit code is how the two paths out of a SIGPIPE come to disagree about
// what killed the program. SIGNALS_EXIT_SIGPIPE is now the only copy.)
static void raise_sigpipe_and_die(task_t *task)
{
	if (task != NULL)
	{
		// All threads: SIGPIPE's default action is to terminate the TASK,
		// so every thread has to learn it, not just the first one.
		task_signal_all_threads(task, SIGPIPE);
		task_offer_exit_code(task, SIGNALS_EXIT_SIGPIPE);
		printd(DEBUG_TASK, "SIGPIPE: task %s wrote to a pipe with no readers — terminating\n",
			task->exename);
	}

	task_exit();
	__builtin_unreachable();
}

// ── File I/O plumbing (HANDLE_FILE) ──────────────────────────────────────────
// Every actual file operation (read/write/seek — and open/close elsewhere)
// runs under kKernelPML4 via call_in_kernel_context, because the VFS bottoms
// out in NVMe/AHCI DMA structures that live in kernel-only mappings — calling
// the driver on a user CR3 faults in nvme_submit_command, the exact lesson
// spawn learned. Same rules as spawn_params_t: the params block AND the bounce
// buffer are kmalloc'd (HHDM-reachable from both address spaces); nothing the
// helper touches may live on the syscall's task-local kernel stack.
// One page per hop for read() and file-write bounce buffers. (Defined here,
// above BOTH read and write, because the file-write path below uses it too.)
#define READ_CHUNK_SIZE  (1024 * 1024)

typedef struct {
	vfs_file_t *file;
	void       *buf;       // kmalloc'd kernel bounce buffer (never a user ptr)
	size_t      len;
	long        offset;    // seek only
	int         whence;    // seek only
	volatile long result;  // bytes moved / new position, or negative
} file_io_params_t;

static void file_do_read(void *arg)
{
	file_io_params_t *p = (file_io_params_t *)arg;
	vfs_file_t *f = p->file;
	p->result = (f->fops != NULL && f->fops->read != NULL)
	                ? f->fops->read(f, p->buf, p->len) : -1;
}

static void file_do_write(void *arg)
{
	file_io_params_t *p = (file_io_params_t *)arg;
	vfs_file_t *f = p->file;
	p->result = (f->fops != NULL && f->fops->write != NULL)
	                ? f->fops->write(f, p->buf, p->len) : -1;
}

// Commit a file's written bytes AND its directory entry to the device.
// FatFs (like every FAT implementation) keeps the new length in its own
// structures and only writes the directory entry on sync or close — so
// until this runs, a file being appended to reads as ZERO BYTES to anyone
// else, which is exactly how a live log file looked empty while the daemon
// holding it was writing happily (Chris's screenshot, 2026-08-01).
static void file_do_sync(void *arg)
{
	file_io_params_t *p = (file_io_params_t *)arg;
	vfs_file_t *f = p->file;
	p->result = (f->fops != NULL && f->fops->sync != NULL)
	                ? f->fops->sync(f) : -1;
}

// The sync(1) engine's kernel-context half: no handle, no file — the VFS
// open-file registry walk reaches EVERY task's open files, which is the
// entire point (only the kernel can sync a handle some other task holds).
static void file_do_sync_all(void *arg)
{
	file_io_params_t *p = (file_io_params_t *)arg;
	p->result = (long)vfs_sync_all();
}

static void file_do_seek(void *arg)
{
	file_io_params_t *p = (file_io_params_t *)arg;
	vfs_file_t *f = p->file;

	if (f->fops == NULL || f->fops->seek == NULL ||
	    f->fops->seek(f, p->offset, p->whence) < 0)
	{
		p->result = -1;
		return;
	}

	// seek()'s contract is "return the NEW absolute position" — genuinely more
	// useful than Unix lseek's, and free: tell() already knows. (A filesystem
	// with no tell() still seeks fine; the caller just gets 0 back.)
	p->result = (f->fops->tell != NULL) ? f->fops->tell(f) : 0;
}

// The per-thread bounce block behind thread_t.syscallIOScratch: one
// file_io_params_t header followed by READ_CHUNK_SIZE data bytes, allocated on
// the thread's first read()/write() and reused for every one after. This
// replaced a kmalloc/kfree PER CALL — which, with a no-freelist allocator,
// meant a fresh zeroed page on the way in and a TLB-shootdown IPI to every
// core on the way out, per syscall. A program reading a file byte-at-a-time
// (os64_readline's pipe-safe mode) paid that toll per BYTE: the first top
// spent ~3 seconds printing 30 tasks, nearly all of it right here.
// kmalloc'd = upper half = visible under kKernelPML4 AND every task CR3,
// which is exactly what call_in_kernel_context demands of the params block
// and buffer anyway. Per-thread (not per-core) because console/pipe reads
// BLOCK while holding the data area — see the field's comment in thread.h.
// Reuse across calls is safe: a thread runs one syscall at a time, and both
// consumers (read's bounce, write's bounce) are done with the block before
// the syscall returns. Returns NULL only if the one-time allocation fails.
static file_io_params_t *syscall_io_scratch(char **data_out)
{
	core_local_storage_t *cls = get_core_local_storage();
	thread_t *thread = cls ? cls->currentThread : NULL;
	if (thread == NULL)
		return NULL;

	if (thread->syscallIOScratch == NULL)
		thread->syscallIOScratch = kmalloc(sizeof(file_io_params_t) + READ_CHUNK_SIZE);
	if (thread->syscallIOScratch == NULL)
		return NULL;

	if (data_out != NULL)
		*data_out = (char *)thread->syscallIOScratch + sizeof(file_io_params_t);
	return (file_io_params_t *)thread->syscallIOScratch;
}

// Lower finite I/O patience once. Round without overflowing the duration,
// then saturate the absolute deadline so a large request cannot wrap into
// the connection code's zero-means-forever sentinel or an expired deadline.
static uint64_t syscall_io_deadline(uint64_t timeout_ms)
{
	uint64_t ticks = timeout_ms / MS_PER_TICK + (timeout_ms % MS_PER_TICK != 0);
	uint64_t now = kTicksSinceStart;
	return ticks > UINT64_MAX - now ? UINT64_MAX : now + ticks;
}

// write(handle, buffer, length, timeout_ms) — write with caller patience.
//
// The handle is resolved through the CALLING TASK'S HANDLE TABLE — which is the
// entire point of handles. This function does not know or care whether handle 1
// is the console or the write end of a pipe; it asks the table and dispatches on
// the tag. That is why the shell can redirect a program's stdout into a pipeline
// without the program (or this syscall) changing by one line.
//
// Runs on the calling task's CR3 (user buffer in the lower half, console and
// pipe rings in the shared upper half — see the table comment).
#define WRITE_CHUNK_SIZE 512
// How much PCM crosses into the audio stream per hold of its lock: 85 ms of
// sound, a copy of a few microseconds.
#define AUDIO_WRITE_PIECE (16 * 1024)
typedef enum {
	WRITE_ALIVE,
	WRITE_TERMINATING,
	WRITE_SIGPIPE
} write_death_t;

// The console-out half of write, on a terminal the caller HOLDS when it is a
// pty slave (tty.h pty_seat_hold) and whose STREAM pipe the caller holds a
// writer's reference on — so neither can go away under the park a full ring
// costs. Ferries through a bounded kernel chunk so an arbitrary user length
// never maps to unbounded kernel stack use.
static uint64_t syscall_write_console(tty_t *tty, bool stream_pty,
    const char *user_buffer, size_t length, write_death_t *die)
{
	char chunk[WRITE_CHUNK_SIZE];
	size_t copied = 0;
	while (copied < length)
	{
		size_t this_chunk = length - copied;
		if (this_chunk > sizeof(chunk))
			this_chunk = sizeof(chunk);

		if (!copy_user_buffer(user_buffer + copied, chunk, this_chunk))
		{
			// Report progress if some bytes already made it to the
			// console; only fail outright when nothing was written.
			return copied ? copied : SYSCALL_RESULT_BAD_USER_DATA;
		}

		if (stream_pty)
		{
			long w = pipe_write(tty->stream, chunk, this_chunk);
			if (w == PIPE_ERR_INTERRUPTED)
			{
				// A signal ended the wait — the same rail as a pipe
				// write, and the same answer: caught means the call
				// was interrupted (return progress, or the sentinel),
				// uncaught means terminate.
				if (current_thread_will_catch())
					return copied ? copied : (uint64_t)(int64_t)OS64_INTERRUPTED;
				*die = WRITE_TERMINATING;   // unpin first, then the death: the wrapper does both
				return 0;
			}
			if (w == PIPE_ERR_CLOSED)
				return copied + this_chunk;  // terminal hung up: benign, absorbed
			if (w < 0)
				return copied ? copied : SYSCALL_RESULT_INVALID;
			copied += (size_t)w;
			continue;
		}

		tty_write(tty, chunk, this_chunk);
		copied += this_chunk;
	}
	return copied;
}

// The body of write, on a handle the wrapper below has PINNED (handle.c § The
// pin): `h` is the wrapper's private copy and the object stays alive until the
// wrapper unpins it. A path that must end in the caller's death sets *die and
// returns instead of dying here — raise_terminating_signal_and_die never
// returns, and a pin carried into the grave would keep the object alive
// forever (a pipe never destroyed, a pty never buried).
static uint64_t syscall_write_pinned(task_t *task, const handle_t *h,
    const char *user_buffer, size_t length, uint64_t timeout_ms, write_death_t *die)
{
	// An empty write succeeds and moves nothing, except on glass, where a
	// write is one record taken whole or refused (os64/glass.h), and an
	// empty one, or any write to a watch-only viewer, is refused.
	if (length == 0 && h->type != HANDLE_GLASS)
		return 0;

	// Like read, lower patience once for the complete call. TCP and the
	// audio stream honor finite waits; nonempty writes on other handle
	// types refuse them.
	uint64_t deadline = 0;
	if (timeout_ms != OS64_WAIT_FOREVER)
	{
		if (h->type != HANDLE_NET_TCP && h->type != HANDLE_AUDIO) return SYSCALL_RESULT_INVALID;
		deadline = syscall_io_deadline(timeout_ms);
	}

	switch (h->type)
	{
		case HANDLE_CONSOLE_OUT:
		case HANDLE_CONSOLE_ERR:
		{
			// The bytes go to the CALLER'S terminal (task_tty — the
			// controlling terminal, inherited at creation): husk-on-tty2's
			// children print to tty2's grid, on the glass only while tty2 is
			// focused. This is the seam the handle contract promised — the
			// program still just writes handle 1 and never asks what's
			// behind it; the routing grew, the contract didn't move.
			tty_t *tty = task_tty_hold(task);
			// A STREAM pty's output is its pipe, and a seated task's write
			// must BLOCK when it fills (backpressure — a remote terminal
			// reading slowly is the reader being slow, never a reason to
			// drop the program's output). So it goes through pipe_write,
			// not tty_write, whose STREAM branch is the NON-blocking path
			// for kernel text that may not park. A closed pipe means the
			// remote terminal hung up: the bytes are absorbed and the task
			// proceeds toward the SIGHUP it also received, exactly as a
			// write to an orphaned GRID slave is benign.
			// The terminal is HELD across the write (tty.h task_tty_hold),
			// for the reason console_read gives: a pty slave's seat keeps
			// it alive only until this task's own teardown, and a sibling
			// parked in a full ring can outlive that. A slave already
			// buried (NULL) is a terminal that hung up: the bytes are
			// absorbed, as they would be a moment later. The mode is read
			// only after the hold (Codex #101 rd6). The STREAM pipe gets a
			// writer's reference too — an in-flight write IS a writer
			// (pipe.h), so the master's EOF waits for it, and the pty's own
			// hold on the pipe is what makes the reference safe to take
			// whatever the ends have done.
			if (tty == NULL)
				return length;
			bool stream_pty = tty->is_pty && tty->pty_mode == PTY_MODE_STREAM;
			if (stream_pty)
				pipe_ref_write_end(tty->stream);
			uint64_t r = syscall_write_console(tty, stream_pty, user_buffer, length, die);
			if (stream_pty)
				pipe_close_write_end(tty->stream);
			task_tty_release(tty);
			return r;
		}

		case HANDLE_GLASS:
		{
			// One input record (os64/glass.h, THE HANDS): a keyboard report
			// or a pointer position, taken whole or refused. Copied in first,
			// because the record is delivered with interrupts off, where a
			// user page may not fault.
			uint8_t record[16];
			if (length > sizeof(record))
				return SYSCALL_RESULT_INVALID;
			if (length && !copy_user_buffer(user_buffer, record, length))
				return SYSCALL_RESULT_BAD_USER_DATA;
			long r = glass_view_write((glass_view_t *)h->object, record, length);
			return r < 0 ? SYSCALL_RESULT_INVALID : (uint64_t)r;
		}

		case HANDLE_PTY_MASTER:
		{
			// Keystrokes INTO the window (PTY.md): same bounded ferry as the
			// console case above, delivered to pty_master_write — which runs
			// the 0x03 intercept against the SLAVE (SIGINT aims at the
			// program in the window, never the terminal holding the master)
			// and rings the slave's input for its console_read.
			tty_t *slave = (tty_t *)h->object;
			char chunk[WRITE_CHUNK_SIZE];
			size_t copied = 0;
			while (copied < length)
			{
				size_t this_chunk = length - copied;
				if (this_chunk > sizeof(chunk))
					this_chunk = sizeof(chunk);

				if (!copy_user_buffer(user_buffer + copied, chunk, this_chunk))
					return copied ? copied : SYSCALL_RESULT_BAD_USER_DATA;

				// The master's write can stop SHORT when the slave's ring is
				// full (tty.h) — report how far it really got, exactly as a
				// pipe writer would. Pretending otherwise is how a paste lost
				// everything past its first 127 bytes until 2026-08-22.
				int64_t took = pty_master_write(slave, chunk, this_chunk);
				if (took < 0)
					return copied ? (int64_t)copied : took;
				copied += (size_t)took;
				if ((size_t)took < this_chunk)
					break;
			}
			return copied;
		}

		case HANDLE_MEDIA_KEYS:
		{
			// The program's state, one word (os64/mediakeys.h), applied
			// whole or refused whole. Copied in before the session's lock
			// is taken: a user page may fault, and nothing under that lock
			// may.
			char word[32];
			if (length > sizeof(word))
				return SYSCALL_RESULT_INVALID;   // longer than any state's word
			if (!copy_user_buffer(user_buffer, word, length))
				return SYSCALL_RESULT_BAD_USER_DATA;
			if (media_session_write((media_session_t *)h->object, word, length) != 0)
				return SYSCALL_RESULT_INVALID;
			return length;
		}

		case HANDLE_BELL:
			// A ring (bell.h). What the bytes say is not looked at: a bell
			// carries one bit, and the write is it. Refused only on a bell
			// a sibling closed while this write held its pin.
			if (bell_ring((bell_t *)h->object) != 0)
				return SYSCALL_RESULT_INVALID;
			return length;

		case HANDLE_AUDIO:
		{
			// PCM into the stream (os64/audio.h). The bytes cross in pieces
			// through the thread's scratch, each copied in before the
			// stream's lock is taken (a user page may fault; nothing under
			// that lock may). Every piece carries the generation the call
			// began under, so a flush between two of them retires the call.
			audio_open_t *o = (audio_open_t *)h->object;
			char *kbuf = NULL;
			if (syscall_io_scratch(&kbuf) == NULL)
				return SYSCALL_RESULT_INVALID;
			uint32_t generation = audio_write_begin(o);
			size_t written = 0;
			while (written < length)
			{
				size_t piece = length - written;
				if (piece > AUDIO_WRITE_PIECE)
					piece = AUDIO_WRITE_PIECE;
				if (!copy_user_buffer(user_buffer + written, kbuf, piece))
					return written ? written : SYSCALL_RESULT_BAD_USER_DATA;

				long w = audio_write(o, (const uint8_t *)kbuf, piece, generation, deadline);
				if (w == OS64_AUDIO_FLUSHED || w == OS64_AUDIO_FAILED)
					return (uint64_t)(int64_t)w;   // whatever was counted so far went with it
				if (w == AUDIO_ERR_INTERRUPTED)
				{
					if (current_thread_will_catch())
						return written ? written : (uint64_t)(int64_t)OS64_INTERRUPTED;
					*die = WRITE_TERMINATING;   // unpin first, then the death: the wrapper does both
					return 0;
				}
				if (w == AUDIO_ERR_TIMEOUT)
					return written ? written : (uint64_t)(int64_t)OS64_ERR_TIMEOUT;
				if (w == OS64_AUDIO_BUSY)
					return written ? written : (uint64_t)(int64_t)OS64_AUDIO_BUSY;
				if (w < 0)
					return written ? written : SYSCALL_RESULT_INVALID;   // closed under the call, or not the stream's face
				written += (size_t)w;
				if ((size_t)w < piece)
					return written;   // the wait ended early with some placed
			}
			return written;
		}

		case HANDLE_PIPE_WRITE:
		{
			pipe_t *p = (pipe_t *)h->object;

			// Copy the user bytes into kernel memory FIRST, in one piece, and
			// only THEN hand them to pipe_write. Two reasons, both load-bearing:
			//
			// 1. ATOMICITY. Our rule is that a write of <= PIPE_CAPACITY lands
			//    whole. If we chunked this through a 512-byte bounce buffer, a
			//    blocked write would interleave with another writer's bytes and
			//    the guarantee would be a lie.
			// 2. FAULTS. pipe_write copies into the ring while holding the pipe
			//    spinlock with interrupts OFF. Copying from USER memory there
			//    could demand-page — and faulting inside a spinlock with IF=0 is
			//    a deadlock (the fault handler wants locks the holder still has).
			//    Faulting out here, before any lock is taken, is perfectly safe.
			//
			// A write LARGER than the capacity can never fit in the ring, so it
			// is the one case that must chunk (documented in pipe.h) — we do it
			// at capacity granularity, which keeps each chunk atomic.
			size_t written = 0;
			while (written < length)
			{
				size_t this_chunk = length - written;
				if (this_chunk > PIPE_CAPACITY)
					this_chunk = PIPE_CAPACITY;

				// The common case — a line of text, a filter's buffer — fits
				// the thread's scratch block: no allocation at all. Only a
				// write bigger than the scratch kmallocs, because atomicity
				// demands ONE piece up to PIPE_CAPACITY (see above) and that
				// can genuinely exceed READ_CHUNK_SIZE. Safe to hold the
				// scratch across pipe_write's block: it's THIS thread's.
				char *scratch_data = NULL;
				char *kbuf;
				if (this_chunk <= READ_CHUNK_SIZE &&
				    syscall_io_scratch(&scratch_data) != NULL)
					kbuf = scratch_data;
				else
				{
					kbuf = kmalloc(this_chunk);
					if (kbuf == NULL)
						return written ? written : SYSCALL_RESULT_INVALID;
				}

				if (!copy_user_buffer(user_buffer + written, kbuf, this_chunk))
				{
					if (kbuf != scratch_data)
						kfree(kbuf);
					return written ? written : SYSCALL_RESULT_BAD_USER_DATA;
				}

				long n = pipe_write(p, kbuf, this_chunk);   // BLOCKS if full
				if (kbuf != scratch_data)
					kfree(kbuf);

				if (n == PIPE_ERR_CLOSED)
				{
					// Nobody is left to read this. Decide the disposition and
					// ACT ATOMICALLY under signalLock (Codex #29 rd7): a racy
					// check-then-publish let another thread restore the default
					// between the two, after which we returned INTERRUPTED with
					// no handler run AND no default death — a stuck pending
					// SIGPIPE on a live task (SIGPIPE is not in
					// SIGNALS_TERMINATING, so no checkpoint would ever action
					// it). Registration also holds signalLock, so under it the
					// handler cannot change beneath us.
					uint64_t spf = spinlock_acquire_irqsave(&task->signalLock);
					if (task->sighandler[SIGPIPE] != NULL)
					{
						// A handler is installed — publish SIGPIPE inline
						// (task_signal_all_threads would re-take this same
						// lock) so delivery arms it on this syscall's exit, and
						// tell the caller its write was cut short.
						// OS64_INTERRUPTED is the arc's one answer for "a
						// signal interrupted your call".
						for (thread_t *pth = task->threads; pth != NULL; pth = pth->taskNext)
							sigset_add(&pth->signals.sigind, SIGPIPE);
						spinlock_release_irqrestore(&task->signalLock, spf);
						// PROGRESS OUTRANKS THE SENTINEL (Codex #29 rd18). A write
						// bigger than PIPE_CAPACITY goes in chunks, and chunks
						// already delivered are not undone by the signal.
						// OS64_INTERRUPTED means "nothing was accomplished" (the
						// ABI says so in as many words), so answering it after N
						// bytes went would make a retrying caller send N twice.
						// Return the count; the bit is published either way, so
						// the handler still arms on the way out of this syscall
						// — delivery reads the pending set, not our return value.
						// (tcp_conn_write below us has always done exactly this.)
						return written ? written : (uint64_t)(int64_t)OS64_INTERRUPTED;
					}
					spinlock_release_irqrestore(&task->signalLock, spf);
					// Default disposition is decided here, but the wrapper
					// must release its writer pin before the non-returning
					// SIGPIPE death. Keep its identity separate from a pending
					// terminating signal so the exit status remains 141.
					*die = WRITE_SIGPIPE;
					return 0;
				}
				if (n == PIPE_ERR_INTERRUPTED)
				{
					// A signal ended the wait on (or the way into) this pipe
					// write — Ctrl+C on the same rail as the reads, default
					// terminate, 130; or one with a handler, WINCH included.
					// Caught? Then the wait was INTERRUPTED, not fatal — and
					// returning is what makes delivery possible at all: the
					// handler is armed on the way out of this syscall — if still
					// installed; a sibling can uninstall it first, and then nothing
					// runs and INTERRUPTED is still true (the wait DID end early). Progress
					// first (rd18): earlier chunks are on the pipe and stay
					// there, so INTERRUPTED — "nothing was accomplished" — is
					// only the truth when written is 0.
					if (current_thread_will_catch())
						return written ? written : (uint64_t)(int64_t)OS64_INTERRUPTED;
					*die = WRITE_TERMINATING;   // unpin first, then the death: the wrapper does both
					return 0;
				}
				if (n < 0)
					return written ? written : SYSCALL_RESULT_INVALID;

				written += (size_t)n;
			}
			return written;
		}

		case HANDLE_NET_TCP:
		{
			// A stream write: no atomicity promise and no size limit —
			// tcp_conn_write queues into the connection's send ring and
			// returns once the bytes are QUEUED (the ring, the ack clock
			// and the timer carry them from there), blocking only while
			// the ring is full. Bounce through kernel memory in bounded
			// chunks for the same fault discipline as every other write.
			size_t written = 0;
			while (written < length)
			{
				size_t this_chunk = length - written;
				if (this_chunk > READ_CHUNK_SIZE)
					this_chunk = READ_CHUNK_SIZE;

				char *kbuf = kmalloc(this_chunk);
				if (kbuf == NULL)
					return written ? written : SYSCALL_RESULT_INVALID;
				if (!copy_user_buffer(user_buffer + written, kbuf, this_chunk))
				{
					kfree(kbuf);
					return written ? written : SYSCALL_RESULT_BAD_USER_DATA;
				}

				long n = tcp_conn_write((tcp_conn_t *)h->object, kbuf, this_chunk, deadline);
				kfree(kbuf);

				if (n == TCP_ERR_INTERRUPTED)
				{
					// Caught? Then the wait was INTERRUPTED, not fatal — and
					// returning is what makes delivery possible at all: the
					// handler is armed on the way out of this syscall — if still
					// installed; a sibling can uninstall it first, and then nothing
					// runs and INTERRUPTED is still true (the wait DID end early). Progress
					// first (rd18): tcp_conn_write itself answers `sent` over
					// INTERRUPTED within a chunk; this loop owed its earlier
					// chunks the same honesty.
					if (current_thread_will_catch())
						return written ? written : (uint64_t)(int64_t)OS64_INTERRUPTED;
					*die = WRITE_TERMINATING;   // unpin first, then the death: the wrapper does both
					return 0;
				}
				if (n == TCP_ERR_TIMEOUT)
					return written ? written : (uint64_t)(int64_t)OS64_ERR_TIMEOUT;
				if (n < 0)
					return written ? written : SYSCALL_RESULT_INVALID;
				written += (size_t)n;
				if ((size_t)n < this_chunk)
					break;   // wait ended mid-write: report progress
			}
			return written;
		}

		case HANDLE_NET_ICMP:
		{
			// One write = ONE echo request carrying these bytes. Same
			// atomic-datagram contract as UDP; the payload comes home
			// echoed, which is the whole mechanism `ping` measures with.
			if (length > ICMP_CONN_MAX_PAYLOAD)
				return SYSCALL_RESULT_INVALID;

			char *kbuf = kmalloc(length);
			if (kbuf == NULL)
				return SYSCALL_RESULT_INVALID;
			if (!copy_user_buffer(user_buffer, kbuf, length))
			{
				kfree(kbuf);
				return SYSCALL_RESULT_BAD_USER_DATA;
			}
			long n = icmp_conn_write((icmp_conn_t *)h->object, kbuf, length);
			kfree(kbuf);
			// The send timed out waiting for a neighbor or TX queue space.
			if (n == ICMP_CONN_ERR_TIMEOUT)
				return (uint64_t)(int64_t)OS64_NET_ERR_TIMEOUT;
			return (n < 0) ? SYSCALL_RESULT_INVALID : (uint64_t)n;
		}

		case HANDLE_NET_UDP:
		{
			// One write = ONE datagram, atomic by protocol: an oversize
			// write is an ERROR, never a fragmenting loop (os64/net.h
			// states the contract; UDP_CONN_MAX_DGRAM is the physics).
			// Kernel-bounce first for the same fault-discipline as pipes.
			if (length > UDP_CONN_MAX_DGRAM)
				return SYSCALL_RESULT_INVALID;

			char *kbuf = kmalloc(length);
			if (kbuf == NULL)
				return SYSCALL_RESULT_INVALID;
			if (!copy_user_buffer(user_buffer, kbuf, length))
			{
				kfree(kbuf);
				return SYSCALL_RESULT_BAD_USER_DATA;
			}

			long n = udp_conn_write((udp_conn_t *)h->object, kbuf, length);
			kfree(kbuf);
			// UDP reports the same send timeout as ICMP.
			if (n == UDP_CONN_ERR_TIMEOUT)
				return (uint64_t)(int64_t)OS64_NET_ERR_TIMEOUT;
			return (n < 0) ? SYSCALL_RESULT_INVALID : (uint64_t)n;
		}

		case HANDLE_FILE:
		{
			// Ferry through the thread's bounce block, chunk by chunk. Unlike
			// the pipe path there is no cross-writer atomicity promise to
			// keep — a file write that lands in pieces is still one write —
			// so chunking costs nothing but loop iterations. The scratch is
			// kmalloc'd (once, at first use): file_do_write runs under
			// kKernelPML4, which cannot see this syscall's stack.
			char *kbuf = NULL;
			file_io_params_t *fp = syscall_io_scratch(&kbuf);
			if (fp == NULL)
				return SYSCALL_RESULT_INVALID;

			size_t written = 0;
			while (written < length)
			{
				size_t this_chunk = length - written;
				if (this_chunk > READ_CHUNK_SIZE)
					this_chunk = READ_CHUNK_SIZE;

				// Copy from user space HERE, on the caller's CR3, where the
				// user buffer actually resolves (and where a demand-page fault
				// is safe — no locks held, kernel context not yet entered).
				if (!copy_user_buffer(user_buffer + written, kbuf, this_chunk))
					return written ? written : SYSCALL_RESULT_BAD_USER_DATA;

				fp->file = (vfs_file_t *)h->object;
				fp->buf = kbuf;
				fp->len = this_chunk;
				fp->result = -1;
				call_in_kernel_context(file_do_write, fp);

				if (fp->result < 0)
					return written ? written : SYSCALL_RESULT_INVALID;

				written += (size_t)fp->result;
				if ((size_t)fp->result < this_chunk)
					break;   // short write: filesystem/device is full — report progress
			}
			return written;
		}

		default:
			// Reading-only handle (or the console's input side): not writable.
			return SYSCALL_RESULT_INVALID;
	}
}

static uint64_t syscall_write(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5)
{
	(void)arg4;
	(void)arg5;

	core_local_storage_t *cls = get_core_local_storage();
	task_t *task = cls ? cls->task : NULL;
	if (task == NULL)
		return SYSCALL_RESULT_INVALID;

	// Pinned for the whole call (handle.c § The pin), and unpinned on every
	// way out — the death included, which is why the body reports it
	// instead of performing it.
	handle_t pinned;
	if (!handle_pin(task, (int)(int64_t)arg0, &pinned))
		return SYSCALL_RESULT_INVALID;

	write_death_t die = WRITE_ALIVE;
	uint64_t r = syscall_write_pinned(task, &pinned, (const char *)arg1,
	                                  (size_t)arg2, arg3, &die);
	handle_unpin(&pinned);
	if (die == WRITE_SIGPIPE)
	{
		raise_sigpipe_and_die(task);
		__builtin_unreachable();
	}
	if (die == WRITE_TERMINATING)
	{
		raise_terminating_signal_and_die(task, NULL);
		__builtin_unreachable();
	}
	return r;
}

// read(handle, buffer, length) — read input bytes into a user buffer.
//
// Resolved through the calling task's handle table, exactly like write(): this
// syscall does not know whether handle 0 is the keyboard or the read end of a
// pipe. Both BLOCK (via SIGSLEEP, so the thread genuinely sleeps at zero CPU
// while other threads run) and both return SHORT — whatever is available right
// now, not a filled buffer. A pipe read returns 0 at EOF, which is what a
// filter uses to know its input is finished.
//
// Runs on the caller's CR3 (the user buffer, lower half, is directly writable);
// results are ferried through a kernel bounce buffer (READ_CHUNK_SIZE per hop).
// The body of read, on a handle the wrapper below has PINNED — the same
// division as write's, for the same reasons (see syscall_write_pinned).
static uint64_t syscall_read_pinned(task_t *task, const handle_t *h,
    void *user_buffer, size_t length, uint64_t timeout_ms, bool *die)
{
	// timeout_ms = the read's PATIENCE in MILLISECONDS (contract at SYSCALL_READ in
	// the abi header, ruled 2026-08-05): 0 = poll, N = deadline,
	// OS64_WAIT_FOREVER = block — what os64_read passes. This began as
	// ping's demand made syscall ("read, but I refuse to wait past X"); the
	// original spelling made 0 mean forever, which was SO_RCVTIMEO's wart —
	// zero's one honest meaning was unsayable — and the userland branch's
	// console poll (top's 'q') forced the ruling both branches now share.
	// Writing the SAME contract into both branches on the same day is what
	// made this merge reconcile code instead of law.
	// NOTE the stub contract: os64_read/os64_read_for ALWAYS set this
	// register — it used to be ring-3 garbage the handler ignored, and
	// reading garbage as a deadline would give every old binary a random
	// patience.

	if (length == 0)
		return 0;

	// Lower the deadline onto the tick clock once, here, so the console and
	// conn code below think only in ticks (sleep()'s ms→ticks doctrine).
	// Rounded UP: a 1ms deadline is a short wait, never "already expired" —
	// while 0ms stays exactly "already expired", which IS the poll gait
	// (every honoring path checks for data BEFORE the clock, so a poll still
	// delivers whatever already arrived).
	//
	// Only handle types with deadline-aware readers accept finite patience.
	// A refusal is safer than silently blocking past the caller's deadline.
	uint64_t deadline = 0;
	if (timeout_ms != OS64_WAIT_FOREVER)
	{
		if (h->type != HANDLE_CONSOLE_IN && h->type != HANDLE_PIPE_READ &&
		    h->type != HANDLE_NET_UDP && h->type != HANDLE_NET_TCP &&
		    h->type != HANDLE_NET_ICMP && h->type != HANDLE_NET_LISTENER &&
		    h->type != HANDLE_PTY_MASTER &&   // a STREAM master; GRID refuses the read itself
		    h->type != HANDLE_GLASS && h->type != HANDLE_BELL &&
		    h->type != HANDLE_AUDIO && h->type != HANDLE_MEDIA_KEYS)
			return SYSCALL_RESULT_INVALID;
		deadline = syscall_io_deadline(timeout_ms);
	}

	size_t want = length < READ_CHUNK_SIZE ? length : READ_CHUNK_SIZE;
	// The thread-owned bounce block (see syscall_io_scratch): no allocation,
	// no free, no per-call TLB shootdown — and therefore no kfree on ANY exit
	// path below, which is why the error paths got shorter.
	char *kbuf = NULL;
	file_io_params_t *fp = syscall_io_scratch(&kbuf);
	if (fp == NULL)
		return SYSCALL_RESULT_INVALID;

	long got = 0;
	switch (h->type)
	{
		case HANDLE_CONSOLE_IN:
			// Blocks until >=1 byte is available (terminal semantics) — or
			// until the caller's patience runs out, when there is any. The
			// scratch is safe to hold across the block — it's THIS thread's.
			got = console_read_deadline(kbuf, want, deadline);
			if (got == CONSOLE_READ_INTERRUPTED)
			{
				// A signal ended the wait on stdin (or arrived before it):
				// Ctrl+C, whose default is terminate — or one a handler will
				// catch, SIGWINCH on a shell at its prompt being the everyday
				// case. The sentinel never reaches ring 3.
				// Caught? Then the wait was INTERRUPTED, not fatal — and
				// returning is what makes delivery possible at all: the
				// handler is armed on the way out of this syscall — if still
				// installed; a sibling can uninstall it first, and then nothing
				// runs and INTERRUPTED is still true (the wait DID end early).
				if (current_thread_will_catch())
					return (uint64_t)(int64_t)OS64_INTERRUPTED;
				*die = true;   // unpin first, then the death: the wrapper does both
				return 0;
			}
			if (got == CONSOLE_READ_TIMEOUT)
			{
				// The deadline expired byteless. The kernel sentinel stays
				// kernel-side; ring 3 gets the ABI's named verdict — a value
				// no other read outcome shares, so "nothing yet" can never
				// impersonate EOF's 0 (the V7 O_NDELAY sin, refused).
				return (uint64_t)(int64_t)OS64_ERR_TIMEOUT;
			}
			break;

		case HANDLE_PTY_MASTER:
		{
			// STREAM: the child's bytes, out of the slave's pipe, with the
			// pipe read's whole contract — blocks for one byte, returns
			// short, 0 once the seats have emptied (the session ended).
			// GRID: the teaching error PTY.md promised — a grid has no
			// byte stream; the screen comes out through pty_snapshot.
			tty_t *slave = (tty_t *)h->object;
			if (slave->pty_mode != PTY_MODE_STREAM)
			{
				printd(DEBUG_SYSCALL,
				       "read(pty master): GRID mode has no byte stream — use pty_snapshot\n");
				return SYSCALL_RESULT_INVALID;
			}
			got = pipe_read(slave->stream, kbuf, want, deadline);
			if (got == PIPE_ERR_TIMEOUT)
				return (uint64_t)(int64_t)OS64_ERR_TIMEOUT;
			if (got == PIPE_ERR_INTERRUPTED)
			{
				// Caught? Then the wait was INTERRUPTED, not fatal — and
				// returning is what makes delivery possible at all: the
				// handler is armed on the way out of this syscall — if still
				// installed; a sibling can uninstall it first, and then nothing
				// runs and INTERRUPTED is still true (the wait DID end early).
				if (current_thread_will_catch())
					return (uint64_t)(int64_t)OS64_INTERRUPTED;
				*die = true;   // unpin first, then the death: the wrapper does both
				return 0;
			}
			break;
		}

		case HANDLE_NET_LISTENER:
		{
			// Accept IS a read (ruling #3): block until a handshake has
			// completed, then hand back one os64_netconn_t — the new
			// stream's handle, allocated in THIS task's table, plus the
			// peer's identity. A buffer too small for the struct is a
			// caller bug (half an answer names half a peer), not a short
			// read.
			if (want < sizeof(os64_netconn_t))
				return SYSCALL_RESULT_INVALID;
			// The return slot is RESERVED before the wait and COMMITTED
			// after it — the two-phase claim exclusive create uses, for a
			// sibling of the same hazard: a task table can be torn down by
			// a sibling thread while this thread is parked. A handle
			// allocated fresh after the park could be published into a
			// table handle_close_all had already swept, and a conn that is
			// no longer the listener's and never closed by anyone stays
			// listed with its buffers and its port forever (Codex #101
			// rd6). A reservation is its owner's alone (teardown's sweep
			// passes it by), and a commit that lands after teardown began
			// closes the handle itself. A full table is also discovered before the handshake
			// is spent, which the alloc-after could not do.
			int ch = handle_reserve(task);
			if (ch < 0)
				return (uint64_t)(int64_t)OS64_NET_ERR_NO_RESOURCES;
			long why = 0;
			tcp_conn_t *conn = tcp_listener_accept((tcp_listener_t *)h->object,
			                                       deadline, &why);
			if (conn == NULL)
			{
				(void)handle_cancel_reserved(task, ch);
				if (why == TCP_ERR_INTERRUPTED)
				{
					if (current_thread_will_catch())
						return (uint64_t)(int64_t)OS64_INTERRUPTED;
					*die = true;   // unpin first, then the death: the wrapper does both
					return 0;
				}
				if (why == TCP_ERR_TIMEOUT)
					return (uint64_t)(int64_t)OS64_NET_ERR_TIMEOUT;
				return SYSCALL_RESULT_INVALID;   // the listener was closed under us
			}
			// Capture the peer while this accept still owns the reference;
			// publication lets teardown close it and the reaper reclaim it.
			os64_netconn_t nc = { .handle = ch, .peer_ip = conn->peer_ip,
			                      .peer_port = conn->peer_port, ._reserved = 0 };
			if (!handle_commit_reserved(task, ch, HANDLE_NET_TCP, conn))
			{
				// Not this call's reservation any more (handle.h: commit):
				// this conn has no owner but us. Hang it up cleanly (the
				// peer gets a FIN) rather than strand it.
				tcp_conn_release(conn);
				return SYSCALL_RESULT_INVALID;
			}
			// Copy out HERE, not through the common tail, so a faulting
			// destination does not strand the handle we just installed
			// (Codex #101 P2): the connection is already off the accept
			// queue and owns only this handle, so a copyout failure that
			// returned without closing it would leak the conn and the slot,
			// and repeated failures would exhaust both.
			if (!copy_to_user_buffer(user_buffer, &nc, sizeof(nc)))
			{
				handle_close(task, ch);
				return SYSCALL_RESULT_BAD_USER_DATA;
			}
			return (uint64_t)sizeof(nc);
		}

		case HANDLE_GLASS:
			// One changed rectangle and its pixels (os64/glass.h), taken into
			// the thread's scratch and copied out by the common tail. The
			// scratch bounds a band: a taller rectangle comes back in bands.
			got = glass_view_read((glass_view_t *)h->object, kbuf, want, deadline);
			if (got == GLASS_ERR_TIMEOUT)
				return (uint64_t)(int64_t)OS64_ERR_TIMEOUT;
			if (got == GLASS_ERR_INTERRUPTED)
			{
				if (current_thread_will_catch())
					return (uint64_t)(int64_t)OS64_INTERRUPTED;
				*die = true;   // unpin first, then the death: the wrapper does both
				return 0;
			}
			if (got == GLASS_ERR_CLOSED)
				return 0;   // a sibling closed the handle under the wait: nothing more will come
			if (got < 0)
				return SYSCALL_RESULT_INVALID;   // too small for the header and one row
			break;

		case HANDLE_AUDIO:
		{
			audio_open_t *o = (audio_open_t *)h->object;
			if (audio_open_face(o) == AUDIO_FACE_POSITION)
			{
				// The position record, or as much of it as was asked for
				// (os64/audio.h). Never waits; the common tail copies it out.
				got = audio_position_read(o, kbuf, want);
				break;
			}
			if (audio_open_face(o) != AUDIO_FACE_TAP || want < OS64_AUDIO_TAP_READ_MIN)
				return SYSCALL_RESULT_INVALID;   // the stream is not read; a tap buffer must hold one full record
			got = audio_tap_read(o, (uint8_t *)kbuf, want, deadline);
			if (got == AUDIO_ERR_TIMEOUT)
				return (uint64_t)(int64_t)OS64_ERR_TIMEOUT;
			if (got == AUDIO_ERR_INTERRUPTED)
			{
				if (current_thread_will_catch())
					return (uint64_t)(int64_t)OS64_INTERRUPTED;
				*die = true;   // unpin first, then the death: the wrapper does both
				return 0;
			}
			if (got == AUDIO_ERR_CLOSED)
				return 0;   // a sibling closed the handle under the wait: nothing more will come
			if (got < 0)
				return (uint64_t)(int64_t)got;   // OS64_AUDIO_BUSY: another thread is already listening
			// Copied out here and not by the common tail, so that records
			// a bad pointer cost are counted as lost (the next record's
			// `dropped` says so) instead of vanishing.
			if (!copy_to_user_buffer(user_buffer, kbuf, (size_t)got))
			{
				audio_tap_undelivered((const uint8_t *)kbuf, (size_t)got);
				return SYSCALL_RESULT_BAD_USER_DATA;
			}
			return (uint64_t)got;
		}

		case HANDLE_MEDIA_KEYS:
		{
			// The next press (os64/mediakeys.h), one whole record a read.
			os64_media_key_t key;
			if (length < sizeof(key))
				return SYSCALL_RESULT_INVALID;   // never part of a record
			got = media_session_read((media_session_t *)h->object, &key, deadline);
			if (got == MEDIA_SESSION_ERR_TIMEOUT)
				return (uint64_t)(int64_t)OS64_ERR_TIMEOUT;
			if (got == MEDIA_SESSION_ERR_INTERRUPTED)
			{
				if (current_thread_will_catch())
					return (uint64_t)(int64_t)OS64_INTERRUPTED;
				*die = true;   // unpin first, then the death: the wrapper does both
				return 0;
			}
			if (got == MEDIA_SESSION_ERR_CLOSED)
				return 0;   // a sibling closed the handle under the wait: no press will come
			if (got < 0)
				return (uint64_t)(int64_t)got;   // OS64_MEDIA_KEYS_BUSY: another thread is already waiting here
			// Copied out here and not by the common tail, so that a press a
			// bad pointer cost is counted as lost instead of vanishing.
			if (!copy_to_user_buffer(user_buffer, &key, sizeof(key)))
			{
				media_session_undelivered((media_session_t *)h->object);
				return SYSCALL_RESULT_BAD_USER_DATA;
			}
			return sizeof(key);
		}

		case HANDLE_BELL:
			// Waits for a ring (bell.h): 1 and one byte when the bell was
			// rung, which the common tail copies out.
			got = bell_wait((bell_t *)h->object, deadline);
			if (got == BELL_ERR_TIMEOUT)
				return (uint64_t)(int64_t)OS64_ERR_TIMEOUT;
			if (got == BELL_ERR_INTERRUPTED)
			{
				if (current_thread_will_catch())
					return (uint64_t)(int64_t)OS64_INTERRUPTED;
				*die = true;   // unpin first, then the death: the wrapper does both
				return 0;
			}
			if (got == BELL_ERR_CLOSED)
				return 0;   // a sibling closed the handle under the wait: no ring will come
			if (got < 0)
				return SYSCALL_RESULT_INVALID;   // another thread is already waiting on it
			// The ring is consumed; the byte goes out here, not through the
			// common tail, so that a buffer the kernel cannot write gives
			// the ring back. A ring is never lost (the ABI's promise), and a
			// caller's bad pointer is no exception to it.
			kbuf[0] = 1;
			if (!copy_to_user_buffer(user_buffer, kbuf, 1))
			{
				(void)bell_ring((bell_t *)h->object);
				return SYSCALL_RESULT_BAD_USER_DATA;
			}
			return 1;

		case HANDLE_PIPE_READ:
			// Waits for bytes, EOF, a signal or the caller's deadline.
			// The last writer closing gives EOF once buffered bytes drain.
			// Copying into a KERNEL buffer, not straight to user space, for the
			// same reason write() does the reverse: pipe_read copies under the
			// pipe spinlock with interrupts off, and touching user memory there
			// could demand-page into a deadlock.
			got = pipe_read((pipe_t *)h->object, kbuf, want, deadline);
			if (got == PIPE_ERR_TIMEOUT)
				return (uint64_t)(int64_t)OS64_ERR_TIMEOUT;
			if (got == PIPE_ERR_INTERRUPTED)
			{
				// A signal ended the wait on (or the way into) a pipe read:
				// a terminate, or one a handler will catch.
				// Caught? Then the wait was INTERRUPTED, not fatal — and
				// returning is what makes delivery possible at all: the
				// handler is armed on the way out of this syscall — if still
				// installed; a sibling can uninstall it first, and then nothing
				// runs and INTERRUPTED is still true (the wait DID end early).
				if (current_thread_will_catch())
					return (uint64_t)(int64_t)OS64_INTERRUPTED;
				*die = true;   // unpin first, then the death: the wrapper does both
				return 0;
			}
			break;

		case HANDLE_NET_TCP:
			// A stream read: blocks for at least one byte, returns SHORT,
			// and returns 0 at EOF once the peer's FIN drains — the exact
			// contract a pipe read has, which is why `cat` over a socket
			// would need no new code at all.
			// (No kfree on ANY path here: kbuf is the thread-owned scratch,
			// and worse, an INTERIOR pointer into it — the kfrees that used
			// to sit on these exits were a fossil from when this buffer was
			// a per-call kmalloc, armed to wild-free on the first Ctrl+C.)
			got = tcp_conn_read((tcp_conn_t *)h->object, kbuf, want, deadline);
			if (got == TCP_ERR_INTERRUPTED)
			{
				// Caught? Then the wait was INTERRUPTED, not fatal — and
				// returning is what makes delivery possible at all: the
				// handler is armed on the way out of this syscall — if still
				// installed; a sibling can uninstall it first, and then nothing
				// runs and INTERRUPTED is still true (the wait DID end early).
				if (current_thread_will_catch())
					return (uint64_t)(int64_t)OS64_INTERRUPTED;
				*die = true;   // unpin first, then the death: the wrapper does both
				return 0;
			}
			if (got == TCP_ERR_TIMEOUT)
				return (uint64_t)(int64_t)OS64_NET_ERR_TIMEOUT;
			if (got < 0)
			{
				// RST or a dead connection — distinct from EOF's clean 0.
				return SYSCALL_RESULT_INVALID;
			}
			break;

		case HANDLE_NET_ICMP:
			// Blocks until an echo reply carrying OUR identifier comes
			// back, then returns the payload we sent, as the peer echoed
			// it. (What `ping` does with those bytes — a timestamp,
			// a pattern check — is `ping`'s business.)
			got = icmp_conn_read((icmp_conn_t *)h->object, kbuf, want, deadline);
			if (got == ICMP_CONN_ERR_INTERRUPTED)
			{
				// Caught? Then the wait was INTERRUPTED, not fatal — and
				// returning is what makes delivery possible at all: the
				// handler is armed on the way out of this syscall — if still
				// installed; a sibling can uninstall it first, and then nothing
				// runs and INTERRUPTED is still true (the wait DID end early).
				if (current_thread_will_catch())
					return (uint64_t)(int64_t)OS64_INTERRUPTED;
				*die = true;   // unpin first, then the death: the wrapper does both
				return 0;
			}
			if (got == ICMP_CONN_ERR_TIMEOUT)
				return (uint64_t)(int64_t)OS64_NET_ERR_TIMEOUT;
			if (got == ICMP_CONN_ERR_CLOSED)
				return SYSCALL_RESULT_INVALID;   // a sibling closed the handle under the wait
			break;

		case HANDLE_NET_UDP:
			// Blocks until one datagram arrives from the dialed peer, then
			// returns exactly that datagram (short if the buffer is smaller;
			// the tail drops — the truncation contract in os64/net.h).
			// `want` is already min(length, READ_CHUNK_SIZE=4096), which
			// exceeds UDP_CONN_MAX_DGRAM=1472, so no datagram is ever
			// clipped by the bounce buffer — only by the CALLER's length.
			got = udp_conn_read((udp_conn_t *)h->object, kbuf, want, deadline);
			if (got == UDP_CONN_ERR_INTERRUPTED)
			{
				// A signal ended the wait for a packet — same rail as the
				// console and pipe reads: a terminate (130 by default), or
				// one a handler will catch.
				// Caught? Then the wait was INTERRUPTED, not fatal — and
				// returning is what makes delivery possible at all: the
				// handler is armed on the way out of this syscall — if still
				// installed; a sibling can uninstall it first, and then nothing
				// runs and INTERRUPTED is still true (the wait DID end early).
				if (current_thread_will_catch())
					return (uint64_t)(int64_t)OS64_INTERRUPTED;
				*die = true;   // unpin first, then the death: the wrapper does both
				return 0;
			}
			if (got == UDP_CONN_ERR_TIMEOUT)
				return (uint64_t)(int64_t)OS64_NET_ERR_TIMEOUT;
			if (got == UDP_CONN_ERR_CLOSED)
				return SYSCALL_RESULT_INVALID;   // a sibling closed the handle under the wait
			break;

		case HANDLE_THREAD:
		{
			// Reading a thread blocks until it finishes and yields its
			// return value — an int64_t, nothing more. A short buffer is
			// a caller bug rather than a partial answer, because half a
			// return value means nothing.
			//
			// THE TWO kfree(kbuf) CALLS THAT USED TO SIT ON THESE EXITS
			// ARE GONE, removed at the merge of 2026-08-05 and worth the
			// paragraph: kbuf is the THREAD-OWNED scratch block, and an
			// INTERIOR pointer into it at that (the data area sits after
			// the params struct), so freeing it hands the allocator an
			// address it never issued. The net branch had already swept
			// this exact fossil out of its own read cases — a leftover
			// from when the bounce buffer was a per-call kmalloc — and
			// left a comment saying so; userland's copy survived only
			// because neither exit had ever been taken. A short buffer or
			// a Ctrl+C on a thread read would have found it.
			if (want < sizeof(int64_t))
				return SYSCALL_RESULT_INVALID;
			int64_t retval = 0;
			long jr = thread_join_read((thread_join_t *)h->object, &retval);
			if (jr == THREAD_JOIN_ERR_INTERRUPTED)
			{
				// Caught? Then the wait was INTERRUPTED, not fatal — and
				// returning is what makes delivery possible at all: the
				// handler is armed on the way out of this syscall — if still
				// installed; a sibling can uninstall it first, and then nothing
				// runs and INTERRUPTED is still true (the wait DID end early).
				if (current_thread_will_catch())
					return (uint64_t)(int64_t)OS64_INTERRUPTED;
				*die = true;   // unpin first, then the death: the wrapper does both
				return 0;
			}
			memcpy(kbuf, &retval, sizeof(retval));
			got = (long)sizeof(retval);
			break;
		}

		case HANDLE_FILE:
		{
			// Never blocks (a file always knows its bytes) and returns SHORT at
			// the end: fewer bytes than asked near EOF, then 0 AT EOF — so the
			// canonical filter loop works on a file with zero special-casing.
			// The actual read runs under kKernelPML4 (see file_do_read); the
			// scratch block is kmalloc'd (once), reachable from both worlds.
			fp->file = (vfs_file_t *)h->object;
			fp->buf = kbuf;
			fp->len = want;
			fp->result = -1;
			call_in_kernel_context(file_do_read, fp);
			got = fp->result;

			if (got < 0)
			{
				// A real device/filesystem error — distinct from EOF's clean 0.
				return SYSCALL_RESULT_INVALID;
			}
			break;
		}

		default:
			return SYSCALL_RESULT_INVALID;   // a write-only handle
	}

	if (got <= 0)
		return 0;   // EOF (pipe) or nothing (console)

	// THE TRUST BOUNDARY (added 2026-08-10). Every case above got `want` as its
	// limit and handed back a count, and until now the only thing asked of that
	// count was that it not be negative. It is about to become the LENGTH OF A
	// WRITE INTO RING-3 MEMORY — so a driver that returns more than it was given
	// does not produce a wrong answer, it produces a buffer overrun in whatever
	// called read(), which for the common `char line[N]` idiom means somebody's
	// stack. The count also over-reads kbuf on the way out, so the bytes doing
	// the smashing are whatever happened to be in the bounce block.
	//
	// This is NOT the "clamp everything, everywhere" reflex — it is the one
	// place where an integer returned by arbitrary filesystem code turns into a
	// memory write in another privilege level, and the house has already been
	// bitten by exactly this class once: nvme_vfs_write_disk was `void` behind a
	// (void*) cast, returning whatever RAX held, and the fingerprint it left is
	// still in SUCCESSION.md ("Root filesystem disk test failed: 4294967291").
	// Every filesystem in the tree is audited clean today (synthfs clamps to its
	// remaining bytes, and userland's readline is airtight); this makes the next
	// one that isn't a bounded short read instead of a stack smash.
	//
	// Clamped rather than fatal ON PURPOSE: the clamp already makes it safe, and
	// turning a survivable driver bug into a dead machine inside read() — the
	// syscall EVERYTHING uses — is a bad trade. It is loud instead. If Chris
	// would rather this panic, it is a one-line change.
	if ((size_t)got > want)
	{
		printd(DEBUG_VFS | DEBUG_SYSCALL,
		       "read: HANDLE TYPE %d RETURNED %ld BYTES FOR A %lu-BYTE REQUEST — "
		       "driver contract violated, clamping (this would have overrun the "
		       "caller's buffer)\n",
		       (int)h->type, got, (unsigned long)want);
		got = (long)want;
	}

	if (!copy_to_user_buffer(user_buffer, kbuf, (size_t)got))
		return SYSCALL_RESULT_BAD_USER_DATA;

	return (uint64_t)got;
}

static uint64_t syscall_read(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5)
{
	(void)arg4;
	(void)arg5;

	core_local_storage_t *cls = get_core_local_storage();
	task_t *task = cls ? cls->task : NULL;
	if (task == NULL)
		return SYSCALL_RESULT_INVALID;

	// Pinned across the whole read, park included (handle.c § The pin): a
	// sibling's close of this handle while we sleep drops the table's
	// reference and ours keeps the object — the pipe, the pty and its
	// stream, the conn — until we are out of it.
	handle_t pinned;
	if (!handle_pin(task, (int)(int64_t)arg0, &pinned))
		return SYSCALL_RESULT_INVALID;

	bool die = false;
	uint64_t r = syscall_read_pinned(task, &pinned, (void *)arg1, (size_t)arg2,
	                                 arg3, &die);
	handle_unpin(&pinned);
	if (die)
	{
		raise_terminating_signal_and_die(task, NULL);
		__builtin_unreachable();
	}
	return r;
}

// pipe(int out[2]) — create a pipe; out[0] = read end, out[1] = write end.
//
// The creator ends up holding BOTH ends (readers == writers == 1). A shell
// hands one end to each child (spawn refs them) and then MUST close its own two
// copies — if it doesn't, the writer count never reaches zero, the reader never
// sees EOF, and `a | b` hangs forever. That is the single most common way a
// hand-written shell breaks, so it is worth saying twice.
static uint64_t syscall_pipe(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5)
{
	(void)arg1; (void)arg2; (void)arg3; (void)arg4; (void)arg5;

	core_local_storage_t *cls = get_core_local_storage();
	task_t *task = cls ? cls->task : NULL;
	if (task == NULL)
		return SYSCALL_RESULT_INVALID;

	pipe_t *p = pipe_create();
	if (p == NULL)
		return SYSCALL_RESULT_INVALID;

	int rh = handle_alloc(task, HANDLE_PIPE_READ, p);
	int wh = handle_alloc(task, HANDLE_PIPE_WRITE, p);
	if (rh < 0 || wh < 0)
	{
		// Out of handles — unwind cleanly. Close whichever end we DID install
		// via the table (so its refcount drops), and the raw end we didn't.
		if (rh >= 0) handle_close(task, rh); else pipe_close_read_end(p);
		if (wh >= 0) handle_close(task, wh); else pipe_close_write_end(p);
		return SYSCALL_RESULT_INVALID;
	}

	int handles[2] = { rh, wh };
	if (!copy_to_user_buffer((void *)arg0, handles, sizeof(handles)))
	{
		handle_close(task, rh);
		handle_close(task, wh);
		return SYSCALL_RESULT_BAD_USER_DATA;
	}

	printd(DEBUG_PIPE, "pipe: task %s got handles r=%d w=%d\n", task->exename, rh, wh);
	return 0;
}

// bell() — a new bell, as a handle (contract at SYSCALL_BELL in the abi
// header; the object is bell.h's).
static uint64_t syscall_bell(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5)
{
	(void)arg0; (void)arg1; (void)arg2; (void)arg3; (void)arg4; (void)arg5;

	core_local_storage_t *cls = get_core_local_storage();
	task_t *task = cls ? cls->task : NULL;
	if (task == NULL)
		return SYSCALL_RESULT_INVALID;

	bell_t *b = bell_create();
	if (b == NULL)
		return SYSCALL_RESULT_INVALID;

	int h = handle_alloc(task, HANDLE_BELL, b);
	if (h < 0)
	{
		// The handle table is full: the bell never had a handle, so its
		// one hold is ours to give back.
		bell_release(b);
		return SYSCALL_RESULT_INVALID;
	}
	return (uint64_t)h;
}

// pty_snapshot copies grid rows directly into the ABI struct, so their sizes
// and field offsets must match. Catch layout drift before it reaches gterm.
_Static_assert(sizeof(tty_cell_t) == sizeof(os64_pty_cell_t),
               "pty cell ABI drifted from tty_cell_t (size)");
_Static_assert(__builtin_offsetof(tty_cell_t, ch) ==
               __builtin_offsetof(os64_pty_cell_t, ch),
               "pty cell ABI drifted from tty_cell_t (ch offset)");
_Static_assert(__builtin_offsetof(tty_cell_t, attrs) ==
               __builtin_offsetof(os64_pty_cell_t, attrs),
               "pty cell ABI drifted from tty_cell_t (attrs offset)");
_Static_assert(__builtin_offsetof(tty_cell_t, bg) ==
               __builtin_offsetof(os64_pty_cell_t, bg),
               "pty cell ABI drifted from tty_cell_t (bg offset)");
_Static_assert(__builtin_offsetof(tty_cell_t, charset) ==
               __builtin_offsetof(os64_pty_cell_t, charset),
               "pty cell ABI drifted from tty_cell_t (charset offset)");
_Static_assert(__builtin_offsetof(tty_cell_t, color) ==
               __builtin_offsetof(os64_pty_cell_t, color),
               "pty cell ABI drifted from tty_cell_t (color offset)");

// pty_create(cols, rows) -> master handle. The pipe handler above is this
// function's template; the difference is one object and one end — a pty has
// no slave handle at all (PTY.md: the slave is named THROUGH the master at
// spawn, and by task->tty everywhere else).
// The shared body of pty_create (44) and pty_create_stream (56). The flavor
// is the SYSCALL NUMBER, never an argument — 44 stays two-argument so an
// old GRID caller (RDX unspecified through os64_syscall2) is never re-read
// as a mode (Codex #101 P1).
static uint64_t syscall_pty_create_common(uint32_t cols, uint32_t rows, uint8_t mode)
{
	core_local_storage_t *cls = get_core_local_storage();
	task_t *task = cls ? cls->task : NULL;
	if (task == NULL)
		return SYSCALL_RESULT_INVALID;

	// The master's slot is RESERVED before the slave exists and COMMITTED
	// after — announce's and accept's rule (Codex #101 rd10): a sibling's
	// teardown between the create and a fresh alloc would sweep the table
	// first, and a master published into a swept table is a pty (grid,
	// stream pipe, registry row) nobody ever closes. A full table is also
	// discovered before anything is created.
	int mh = handle_reserve(task);
	if (mh < 0)
		return SYSCALL_RESULT_INVALID;

	tty_t *slave = pty_create_slave(cols, rows, mode);
	if (slave == NULL)
	{
		(void)handle_cancel_reserved(task, mh);
		return SYSCALL_RESULT_INVALID;
	}

	// Publishing transfers ownership to the table, which may immediately
	// close the master during teardown. Keep the allocation through the
	// diagnostic even when a successful commit has already closed it.
	pty_master_hold(slave);
	if (!handle_commit_reserved(task, mh, HANDLE_PTY_MASTER, slave))
	{
		// Not this call's reservation any more (handle.h: commit): release
		// the master's ownership and then our hold, which permits the
		// never-seated slave's burial.
		pty_master_close(slave);
		pty_master_unhold(slave);
		return SYSCALL_RESULT_INVALID;
	}

	printd(DEBUG_SYSCALL, "pty_create: task %s got master %d (pty%u, %ux%u, %s)\n",
	       task->exename, mh, slave->index, slave->cols, slave->rows,
	       mode == PTY_MODE_STREAM ? "stream" : "grid");
	pty_master_unhold(slave);
	return (uint64_t)mh;
}

static uint64_t syscall_pty_create(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5)
{
	(void)arg2; (void)arg3; (void)arg4; (void)arg5;
	return syscall_pty_create_common((uint32_t)arg0, (uint32_t)arg1, PTY_MODE_GRID);
}

static uint64_t syscall_pty_create_stream(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5)
{
	(void)arg2; (void)arg3; (void)arg4; (void)arg5;
	return syscall_pty_create_common((uint32_t)arg0, (uint32_t)arg1, PTY_MODE_STREAM);
}

static uint64_t syscall_pty_history(uint64_t master, uint64_t lines, uint64_t a2,
    uint64_t a3, uint64_t a4, uint64_t a5)
{
    (void)a2; (void)a3; (void)a4; (void)a5;
    task_t *task = get_core_local_storage()->task;
    handle_t pin;
    if (lines > OS64_PTY_HISTORY_MAX || !task || !handle_pin(task, (int)master, &pin))
        return SYSCALL_RESULT_INVALID;
    uint64_t result = SYSCALL_RESULT_INVALID;
    if (pin.type == HANDLE_PTY_MASTER) {
        int changed = tty_pty_history(pin.object, (uint32_t)lines);
        result = changed < 0 ? (uint64_t)(int64_t)changed : 0;
    }
    handle_unpin(&pin);
    return result;
}

static uint64_t syscall_pty_viewport(uint64_t master, uint64_t header, uint64_t cells,
    uint64_t max_cells, uint64_t first, uint64_t epoch)
{
    if (max_cells > 512 * 256 || (max_cells && !cells)) return SYSCALL_RESULT_INVALID;
    task_t *task = get_core_local_storage()->task;
    handle_t pin;
    if (!task || !handle_pin(task, (int)master, &pin)) return SYSCALL_RESULT_INVALID;
    uint64_t result = SYSCALL_RESULT_INVALID;
    os64_pty_cell_t *scratch = NULL;
    if (pin.type != HANDLE_PTY_MASTER) goto done;
    tty_t *t = pin.object;
    if (t->pty_mode != PTY_MODE_GRID) goto done;
    // Bound scratch by the caller's explicit capacity, then clamp the copy
    // under the grid lock. A concurrent resize cannot overrun this buffer.
    if (max_cells) {
        scratch = kmalloc_try(max_cells * sizeof(*scratch));
        if (!scratch) { result = (uint64_t)(int64_t)OS64_PTY_ERR_NO_MEMORY; goto done; }
    }
    os64_pty_viewport_t v;
    uint64_t flags = spinlock_acquire_irqsave(&t->lock);
    uint32_t n = tty_pty_view_locked(t, &v, scratch, (uint32_t)max_cells, first, epoch);
    spinlock_release_irqrestore(&t->lock, flags);
    result = n;
    if (!copy_to_user_buffer((void *)header, &v, sizeof(v)) ||
        (n && !copy_to_user_buffer((void *)cells, scratch, (size_t)n * sizeof(*scratch))))
        result = SYSCALL_RESULT_BAD_USER_DATA;
done:
    kfree(scratch);
    handle_unpin(&pin);
    return result;
}

// pty_snapshot(master, header out, cells out, max_cells) -> cells copied.
// max_cells == 0 is the cheap poll: header only (generation + HUNGUP), no
// cell traffic — what a terminal calls at frame cadence. The full copy goes
// through a kernel scratch, NOT straight to user memory: the linearization
// walks the grid under t->lock (irqsave), and touching user memory there
// could demand-page inside a spinlock — the same discipline pipe read/write
// document at length.
// The body of pty_snapshot, on a slave the wrapper below holds pinned through
// its master handle (handle.c § The pin) — `t` cannot be buried under us.
static uint64_t syscall_pty_snapshot_pinned(tty_t *t, uint64_t arg1, uint64_t arg2,
    uint64_t arg3)
{
	// A STREAM slave has no grid. Its output is read(master), not a snapshot.
	if (t->pty_mode == PTY_MODE_STREAM)
	{
		printd(DEBUG_SYSCALL, "pty_snapshot: a STREAM pty has no screen — read(master) instead\n");
		return SYSCALL_RESULT_INVALID;
	}

	uint32_t maxCells = (uint32_t)arg3;
	uint32_t want = t->cols * t->rows;
	uint32_t ncells = (maxCells < want) ? maxCells : want;
	if (ncells > 0 && arg2 == 0)
		return SYSCALL_RESULT_BAD_USER_DATA;   // asked for cells, gave no bucket

	os64_pty_cell_t *scratch = NULL;
	if (ncells > 0)
	{
		scratch = kmalloc((size_t)ncells * sizeof(*scratch));
		if (scratch == NULL)
			return SYSCALL_RESULT_INVALID;
	}

	os64_pty_header_t hdr;
	uint64_t flags = spinlock_acquire_irqsave(&t->lock);
	hdr.cols       = t->cols;
	hdr.rows       = t->rows;
	hdr.cur_row    = t->cur_row;
	hdr.cur_col    = t->cur_col;
	hdr.generation = t->generation;
	hdr.flags      = (t->everSeated && t->seats <= 0) ? OS64_PTY_HUNGUP : 0;
	hdr._reserved  = 0;
	if (ncells > 0)
	{
		// Linearize the LIVE screen out of the scrollback ring: visual row r
		// lives at ring line (screen_top + r) % total_lines. The copy is
		// legal as one memcpy per row because the static asserts above pin
		// the two cell layouts together.
		uint32_t copied = 0;
		for (uint32_t r = 0; r < t->rows && copied < ncells; r++)
		{
			uint32_t line = (t->screen_top + r) % t->total_lines;
			const tty_cell_t *src = &t->cells[(size_t)line * t->cols];
			uint32_t n = t->cols;
			if (copied + n > ncells)
				n = ncells - copied;
			memcpy(&scratch[copied], src, (size_t)n * sizeof(tty_cell_t));
			copied += n;
		}
		ncells = copied;
	}
	spinlock_release_irqrestore(&t->lock, flags);

	if (!copy_to_user_buffer((void *)arg1, &hdr, sizeof(hdr)))
	{
		if (scratch != NULL)
			kfree(scratch);
		return SYSCALL_RESULT_BAD_USER_DATA;
	}
	if (ncells > 0)
	{
		bool ok = copy_to_user_buffer((void *)arg2, scratch,
		                              (size_t)ncells * sizeof(os64_pty_cell_t));
		kfree(scratch);
		if (!ok)
			return SYSCALL_RESULT_BAD_USER_DATA;
	}
	return ncells;
}

static uint64_t syscall_pty_snapshot(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5)
{
	(void)arg4; (void)arg5;

	core_local_storage_t *cls = get_core_local_storage();
	task_t *task = cls ? cls->task : NULL;
	if (task == NULL)
		return SYSCALL_RESULT_INVALID;

	handle_t pinned;
	if (!handle_pin(task, (int)(int64_t)arg0, &pinned))
		return SYSCALL_RESULT_INVALID;
	uint64_t r = SYSCALL_RESULT_INVALID;
	if (pinned.type == HANDLE_PTY_MASTER)
		r = syscall_pty_snapshot_pinned((tty_t *)pinned.object, arg1, arg2, arg3);
	handle_unpin(&pinned);
	return r;
}

// pty_resize -> 0, INVALID, or OS64_PTY_ERR_HISTORY_BUDGET/NO_MEMORY/BUSY.
// Refused calls leave geometry and cells untouched and send no SIGWINCH.
// The SIGWINCH slice (PTY.md § Resize).
// The MASTER's verb, because the master owns the geometry: a terminal window
// that grew tells its slave the new size, and the slave learns — it does not
// decide. tty_resize changes geometry and generation, carrying text and
// clamping the cursor for GRID; STREAM has no cells to rebuild. Unchanged
// dimensions return without a signal. A change sends SIGWINCH at each task SEATED
// on the slave — of which only those with a handler installed get a bit
// (task_signal_and_nudge drops an ignored signal at the raise). Not at the
// caller: gterm is doing the telling, and it already
// heard about the resize as a WINDOW event. The two hops use two mechanisms
// on purpose — GRAPHICS.md § Event delivery has the rule (a signal tells a
// process something, an event tells a window something), and the program in
// the window has no window of its own, which is why Sun invented the signal.
//
// No lock-order hazard to reason about: this runs on the caller's syscall
// thread inside the pty layer; the compositor is nowhere in the call path
// and kGuiLock is never held. The seat walk is the hangup's
// (tty_task_departed) — kTaskList, every task whose terminal of record is
// this slave.
static uint64_t syscall_pty_resize(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5)
{
	(void)arg3; (void)arg4; (void)arg5;

	core_local_storage_t *cls = get_core_local_storage();
	task_t *task = cls ? cls->task : NULL;
	if (task == NULL)
		return SYSCALL_RESULT_INVALID;

	// Pinned (handle.c § The pin): the slave stays unburied through the
	// resize and the seat walk below, whatever a sibling closes meanwhile.
	handle_t pinned;
	if (!handle_pin(task, (int)(int64_t)arg0, &pinned))
		return SYSCALL_RESULT_INVALID;
	if (pinned.type != HANDLE_PTY_MASTER)
	{
		handle_unpin(&pinned);
		return SYSCALL_RESULT_INVALID;
	}
	tty_t *t = (tty_t *)pinned.object;

	if (arg1 > 512 || arg2 > 256) {
		handle_unpin(&pinned);
		return SYSCALL_RESULT_INVALID;
	}
	uint32_t cols = (uint32_t)arg1, rows = (uint32_t)arg2;
	int changed = tty_resize(t, cols, rows);
	if (changed <= 0)
	{
		handle_unpin(&pinned);
		return changed < 0 ? (uint64_t)(int64_t)changed : 0;
	}

	uint32_t seats = 0, told = 0;
	for (task_t *seat = kTaskList;
	     seat != NULL && seat != (task_t *)NO_TASK;
	     seat = seat->next)
	{
		if (seat->tty != (void *)t || seat == kKernelTask || seat->exited)
			continue;
		seats++;
		if (task_signal_and_nudge(seat, SIGWINCH))
			told++;   // only a seat with a handler is told; the rest ignore
	}
	printd(DEBUG_SYSCALL, "pty_resize: %s resized pty%u to %ux%u, SIGWINCH to %u of %u seat%s\n",
	       task->exename, t->index, cols, rows, told, seats, seats == 1 ? "" : "s");
	handle_unpin(&pinned);
	return 0;
}

// net_dial(dest) — open a network conversation and hand back a handle.
//
// The whole ratified API doctrine lands in this one handler: a TYPED STRUCT
// crosses the boundary (never a dial string — libos64 parses those, ruling
// #1), every field HOST-order (ruling #2), and what comes back is an
// ordinary handle whose read/write ARE the datagram verbs (ruling #4) —
// dispatched by the same switches that serve pipes and files, because a
// conversation is just one more thing a handle can name.
static uint64_t syscall_net_dial(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5)
{
	(void)arg1; (void)arg2; (void)arg3; (void)arg4; (void)arg5;

	core_local_storage_t *cls = get_core_local_storage();
	task_t *task = cls ? cls->task : NULL;
	if (task == NULL)
		return SYSCALL_RESULT_INVALID;

	os64_netdest_t dest;
	if (!copy_user_buffer((const void *)arg0, &dest, sizeof(dest)))
		return SYSCALL_RESULT_BAD_USER_DATA;

	// Refusals from here down are SPECIFIC (the OS64_NET_ERR_* table in
	// os64/net.h): a caller who dialed and got "no" is owed the reason —
	// a mangled struct, a netless boot, and a peer that said RST are three
	// different next moves, and collapsing them into -1 turns every one
	// of them into a debugging session.
	if (dest.ip == 0)
		return (uint64_t)(int64_t)OS64_NET_ERR_BAD_DEST;
	if (dest.protocol != OS64_NET_UDP && dest.protocol != OS64_NET_TCP &&
	    dest.protocol != OS64_NET_ICMP)
		return (uint64_t)(int64_t)OS64_NET_ERR_BAD_DEST;   // no wildcard: os64 says what it means
	// A port of 0 is meaningless for the port protocols; ICMP has no ports
	// at all (its identifier is kernel-assigned), so the field is ignored.
	if (dest.port == 0 && dest.protocol != OS64_NET_ICMP)
		return (uint64_t)(int64_t)OS64_NET_ERR_BAD_DEST;

	// Dial tone requires a line: no NIC, no conversation. (A netless boot
	// is a configuration, not an error — but dialing on one is an error.)
	// 127/8 is the one line every networked boot has: lo, TCP only
	// (REMOTE.md § 1 — a UDP or ICMP conversation with this machine has no
	// consumer yet, and saying no beats sending it to the gateway).
	bool loop = net_ip_is_loopback(dest.ip);
	if (loop && dest.protocol != OS64_NET_TCP)
		return (uint64_t)(int64_t)OS64_NET_ERR_BAD_DEST;
	net_device_t *dev = loop ? kNetLoopback : ipv4_route(dest.ip);
	if (dev == NULL)
		return (uint64_t)(int64_t)OS64_NET_ERR_NO_NIC;

	// One syscall, two protocols, two object types behind two handle tags —
	// and from the caller's side the difference shows up only in what
	// read/write MEAN (datagrams vs bytes), exactly as ruling #1 intended
	// when it made the protocol segment the verb of the call.
	void *conn;
	handle_type_t tag;
	// UDP and ICMP dials touch no wire — their only way to fail is running
	// out of something (memory, ports, identifiers). TCP actually converses,
	// so its dial carries the extra answers (REFUSED/TIMEOUT) back in `why`.
	int64_t why = OS64_NET_ERR_NO_RESOURCES;
	if (dest.protocol == OS64_NET_TCP)
	{
		// BLOCKS through the three-way handshake (or a refusal, or the
		// connect timeout) — a dial that returns has a live stream.
		conn = tcp_conn_dial(dev, dest.ip, dest.port, &why);
		tag = HANDLE_NET_TCP;
	}
	else if (dest.protocol == OS64_NET_ICMP)
	{
		// Nothing to negotiate: echo has no handshake, so the dial only
		// allocates the identifier that makes replies findable.
		conn = icmp_conn_dial(dev, dest.ip);
		tag = HANDLE_NET_ICMP;
	}
	else
	{
		conn = udp_conn_dial(dev, dest.ip, dest.port);
		tag = HANDLE_NET_UDP;
	}
	if (conn == NULL)
		return (uint64_t)why;

	int h = handle_alloc(task, tag, conn);
	if (h < 0)
	{
		// Out of handle slots — hang up cleanly on whichever we opened.
		if      (tag == HANDLE_NET_TCP)  tcp_conn_close((tcp_conn_t *)conn);
		else if (tag == HANDLE_NET_ICMP) icmp_conn_close((icmp_conn_t *)conn);
		else                             udp_conn_close((udp_conn_t *)conn);
		return (uint64_t)(int64_t)OS64_NET_ERR_NO_RESOURCES;
	}

	const char *proto_name = (dest.protocol == OS64_NET_TCP)  ? "tcp" :
	                         (dest.protocol == OS64_NET_ICMP) ? "icmp" : "udp";
	printd(DEBUG_NET, "net_dial: task %s -> %s!%u.%u.%u.%u!%u = handle %d\n",
	       task->exename, proto_name, NET_IPV4_OCTETS(dest.ip), dest.port, h);
	return (uint64_t)h;
}

// net_announce(local): the inbound door (SERVERS.md § 1). The same struct
// as dial, read as WHERE I AM — and the refusals are as specific as dial's,
// for the same reason: "that port is taken" and "there is no network" are
// different next moves.
static uint64_t syscall_net_announce(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5)
{
	(void)arg1; (void)arg2; (void)arg3; (void)arg4; (void)arg5;

	core_local_storage_t *cls = get_core_local_storage();
	task_t *task = cls ? cls->task : NULL;
	if (task == NULL)
		return SYSCALL_RESULT_INVALID;

	os64_netdest_t local;
	if (!copy_user_buffer((const void *)arg0, &local, sizeof(local)))
		return SYSCALL_RESULT_BAD_USER_DATA;

	// ip is 0 — "every address this machine has", loopback included — or a
	// 127/8 address, for a service this machine alone may reach (vncd, whose
	// safety rests on it: REMOTE.md). The machine's LAN address is not
	// accepted by name: external listeners use the wildcard on all configured
	// interfaces. TCP only, for want of a UDP
	// consumer. A port of 0 names no door.
	if ((local.ip != 0 && !net_ip_is_loopback(local.ip)) ||
	    local.protocol != OS64_NET_TCP || local.port == 0)
		return (uint64_t)(int64_t)OS64_NET_ERR_BAD_DEST;
	// With no card at all the machine still has loopback, and a door on it
	// is a door; only a boot with networking switched off has no address.
	if (kNetLoopback == NULL)
		return (uint64_t)(int64_t)OS64_NET_ERR_NO_NIC;

	// The slot is RESERVED before the listener is published and COMMITTED
	// after — accept's rule (Codex #101 rd7): a sibling's teardown between
	// the announce and a fresh alloc would sweep the table first and leave
	// a live listener, its port and its queue owned by nobody. A full table
	// is also refused before a port is claimed.
	int h = handle_reserve(task);
	if (h < 0)
		return (uint64_t)(int64_t)OS64_NET_ERR_NO_RESOURCES;

	int64_t why = OS64_NET_ERR_NO_RESOURCES;
	tcp_listener_t *l = tcp_listener_announce(local.ip, local.port, &why);
	if (l == NULL)
	{
		(void)handle_cancel_reserved(task, h);
		return (uint64_t)why;
	}
	if (!handle_commit_reserved(task, h, HANDLE_NET_LISTENER, l))
	{
		tcp_listener_close(l);   // not this call's reservation any more (handle.h: commit)
		return SYSCALL_RESULT_INVALID;
	}
	printd(DEBUG_NET, "net_announce: task %s <- tcp!%s!%u = handle %d\n",
	       task->exename, local.ip == 0 ? "*" : "loopback", local.port, h);
	return (uint64_t)h;
}

// close(handle) — give up one handle.
//
// For a pipe end this is not bookkeeping, it is SIGNALLING: dropping the last
// write end is what delivers EOF to the reader, and dropping the last read end
// is what delivers SIGPIPE to the writer. close() is how a program says "I am
// done with this end" — and in a pipeline, saying so is mandatory.
static uint64_t syscall_close(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5)
{
	(void)arg1; (void)arg2; (void)arg3; (void)arg4; (void)arg5;

	core_local_storage_t *cls = get_core_local_storage();
	task_t *task = cls ? cls->task : NULL;
	if (task == NULL)
		return SYSCALL_RESULT_INVALID;

	// Four answers (os64/file.h). The handle is gone in every case but the
	// first; what differs is what this close can honestly say about the
	// bytes: nothing left undone, not committed, or not its to know.
	int rc;
	bool deferred;
	if (!handle_close_rc(task, (int)(int64_t)arg0, &rc, &deferred))
		return SYSCALL_RESULT_INVALID;
	if (rc != 0)
		return (uint64_t)(int64_t)OS64_CLOSE_NOT_COMMITTED;
	if (deferred)
		return (uint64_t)(int64_t)OS64_CLOSE_DEFERRED;
	return 0;
}

// ── open / seek ──────────────────────────────────────────────────────────────

// Everything open's kernel-context helper needs, in one kmalloc'd (HHDM)
// block — spawn_params_t's little sibling. path_copy is special: the VFS
// stores the path POINTER it is given (f_path), so open must hand it a string
// with HANDLE lifetime, not syscall lifetime. handle_file_object_close frees
// it when the handle dies; this block itself dies with the syscall.
typedef struct {
	char        mode[4];      // "r"/"u"/"w"/"a"/"c"/"x"/"d" — validated before we get here
	char       *path_copy;    // kmalloc'd, becomes f_path, outlives the syscall
	vfs_filesystem_t *fs;     // mount-resolved BEFORE kernel context (pure
	                          // string matching); path_copy is the fs-local
	                          // TAIL, which is what the fs must see AND what
	                          // f_path must be (the handle closer kfree's
	                          // f_path — it has to be a base pointer)
	vfs_file_t *file;         // out: the opened file       (file modes)
	vfs_directory_t *dir;     // out: the opened directory  (mode "d")
	volatile long result;     // 0 on success, negative on failure
} open_params_t;

// Runs under kKernelPML4: the open walks directories, which is disk I/O.
static void open_do(void *arg)
{
	open_params_t *p = (open_params_t *)arg;

	// Mode "d" opens a DIRECTORY for readdir() — same syscall, same handle
	// table, different tag. "One handle type for everything" means opendir
	// is just open asking for a different thing back.
	if (p->mode[0] == 'd')
	{
		if (p->fs->dops == NULL || p->fs->dops->open == NULL)
		{
			p->result = -1;
			return;
		}
		p->result = p->fs->dops->open(&p->dir, p->path_copy, p->fs);
		return;
	}

	if (p->fs->fops == NULL || p->fs->fops->open == NULL)
	{
		p->result = -1;
		return;
	}

	p->result = p->fs->fops->open(&p->file, p->path_copy, p->mode, p->fs);
}

// Resolve a just-copied user path against the task's cwd into canonical
// absolute form. THE relative-path choke point: open (files AND dirs), spawn,
// and chdir all pass through here, which is what makes `cd /bin` + `hello`
// (or ls with a bare "dir1") work everywhere at once — and means no
// filesystem driver ever sees a "..". Returns false if the result overflows.
static bool resolve_user_path(task_t *task, const char *in, char *out, size_t outlen)
{
	const char *cwd = (task != NULL && task->cwd != NULL) ? task->cwd : "/";
	return vfs_canonicalize_path(cwd, in, out, outlen) == 0;
}

// readdir's kernel-context half: one dops->read per call, into the HHDM
// params block (see syscall_readdir below).
typedef struct {
	vfs_directory_t *dir;
	os64_dirent_t entry;    // out, when result == 1
	volatile long result;   // 1 = entry, 0 = end of directory, <0 = error
} readdir_params_t;

static void readdir_do(void *arg)
{
	readdir_params_t *p = (readdir_params_t *)arg;
	vfs_directory_t *d = p->dir;
	p->result = (d->dops != NULL && d->dops->read != NULL)
	                ? d->dops->read(d, &p->entry) : -1;
}

// open(path, mode) — open a file on the root filesystem, return a handle
// (>= 3, the standard streams are never displaced), or a SYSCALL_RESULT_*
// sentinel. mode is a 1-letter string, validated HERE at the boundary:
//   "r" read existing   "u" update existing without truncation
//   "w"/"c" create-or-truncate for writing   "a" append
//   "x" exclusively create a new file for writing
// NULL mode means "r". The handle then plugs into read/write/seek/close —
// and into spawn's redirection slots, where `upper < file` falls out for free.
static uint64_t syscall_open(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5)
{
	(void)arg2; (void)arg3; (void)arg4; (void)arg5;

	const char *user_path = (const char *)arg0;
	const char *user_mode = (const char *)arg1;

	core_local_storage_t *cls = get_core_local_storage();
	task_t *task = cls ? cls->task : NULL;
	if (task == NULL)
		return SYSCALL_RESULT_INVALID;

	open_params_t *p = kmalloc(sizeof(*p));
	if (p == NULL)
		return SYSCALL_RESULT_INVALID;

	// Marshal the path into a scratch buffer first (syscall lifetime), then
	// clone it into path_copy (handle lifetime) once we know its real length.
	// Between the two: resolve against the task's cwd — open("notes.txt")
	// means "here", and "here" is kernel state now.
	char raw[TASK_MAX_PATH_LEN];
	char path[TASK_MAX_PATH_LEN];
	if (!copy_user_string(user_path, raw, sizeof(raw)))
	{
		kfree(p);
		return SYSCALL_RESULT_BAD_USER_DATA;
	}
	if (!resolve_user_path(task, raw, path, sizeof(path)))
	{
		kfree(p);
		return SYSCALL_RESULT_BAD_USER_DATA;
	}

	if (user_mode == NULL)
	{
		p->mode[0] = 'r';
		p->mode[1] = '\0';
	}
	else if (!copy_user_string(user_mode, p->mode, sizeof(p->mode)))
	{
		kfree(p);
		return SYSCALL_RESULT_BAD_USER_DATA;
	}

	// Boundary validation: exactly one known mode letter. An unrecognized mode
	// would fall through the FAT glue as access-flags 0 — an open that succeeds
	// and then can't read, which is a miserable thing to debug from ring 3.
	// ("d" = directory, for readdir — see open_do.)
	if (p->mode[1] != '\0' ||
	    (p->mode[0] != 'r' && p->mode[0] != 'u' && p->mode[0] != 'w' &&
	     p->mode[0] != 'a' && p->mode[0] != 'c' && p->mode[0] != 'x' &&
	     p->mode[0] != 'd'))
	{
		kfree(p);
		return SYSCALL_RESULT_BAD_USER_DATA;
	}

	// Route the canonical path to its mounted filesystem HERE, before kernel
	// context — the resolver is pure string matching against the mount table
	// (kernel .data, visible from any CR3). What gets cloned below is the
	// fs-local TAIL: the fs stores that pointer as f_path and the handle
	// closer kfree's it, so it must be a base pointer, never path+offset.
	const char *tail = NULL;
	p->fs = vfs_resolve_mount(path, &tail);
	if (p->fs == NULL)
	{
		kfree(p);
		return SYSCALL_RESULT_INVALID;   // nothing mounted yet
	}

	// THE HANDLE ALIAS (devfs, 2026-08-20). Two paths in the namespace —
	// /dev/tty and /dev/glass — name a HANDLE KIND rather than a byte
	// container, and they are answered here, before any filesystem is asked
	// to open anything (devfs.h, THE ALIAS HOOK).
	//
	// It has to happen at this layer: both reads BLOCK (a console handle
	// late-binds to task_tty(caller) at every read and waits for a key; a
	// glass view waits for the screen to change). A fops->read could not do
	// it — HANDLE_FILE reads run through call_in_kernel_context on the core's
	// interrupt stack, and sleeping there is how this kernel gets corrupted
	// (the stack poisoner caught exactly that on 2026-08-13). For /dev/tty,
	// answering at open costs one branch and reuses the entire console path
	// downstream: Ctrl+C, EOF, tty focus, all unchanged.
	//
	// This is the promise the comment at syscall_tty_handle made — the verb
	// came first because a pager needed it before a devfs existed, and the
	// name now NAMES the verb instead of rivalling it. Both spellings mint the
	// same handle; only one of them can be written in husk.rc.
	handle_type_t alias_type;
	void *alias_object;
	long alias_refusal = (long)SYSCALL_RESULT_INVALID;
	if (devfs_handle_alias(p->fs, tail, p->mode, &alias_type, &alias_object, &alias_refusal))
	{
		kfree(p);
		if (alias_type == HANDLE_NONE)
			return (uint64_t)(int64_t)alias_refusal;   // a kind this boot cannot give (/dev/glass with no desktop), or one that said why (/dev/audio, busy)
		int ah = handle_alloc(task, alias_type, alias_object);
		if (ah < 0)
		{
			devfs_handle_alias_abandon(alias_type, alias_object);
			return SYSCALL_RESULT_INVALID;   // table full
		}
		printd(DEBUG_SYSCALL, "open: task %s: '%s' aliased to handle %d\n",
		       task->exename, path, ah);
		return (uint64_t)ah;
	}

	size_t plen = 0;
	while (tail[plen] != '\0')
		plen++;
	p->path_copy = kmalloc(plen + 1);
	if (p->path_copy == NULL)
	{
		kfree(p);
		return SYSCALL_RESULT_INVALID;
	}
	memcpy(p->path_copy, tail, plen + 1);

	p->file = NULL;
	p->dir = NULL;
	p->result = -1;
	bool is_dir = (p->mode[0] == 'd');
	int reserved_h = -1;
	if (p->mode[0] == 'x')
	{
		// Exclusive creation may publish a new name. Reserve the return slot
		// first so a full task table refuses without touching the filesystem.
		reserved_h = handle_reserve(task);
		if (reserved_h < 0)
		{
			kfree(p->path_copy);
			kfree(p);
			return SYSCALL_RESULT_INVALID;
		}
	}

	// The directory walk does disk I/O — kernel context required (see open_do).
	call_in_kernel_context(open_do, p);

	if (p->result != 0 || (is_dir ? (void *)p->dir : (void *)p->file) == NULL)
	{
		printd(DEBUG_SYSCALL, "open: task %s: '%s' mode '%s' failed\n",
		       task->exename, path, p->mode);   // full path — tail loses the mount
		if (reserved_h >= 0)
			(void)handle_cancel_reserved(task, reserved_h);
		kfree(p->path_copy);
		kfree(p);
		return SYSCALL_RESULT_INVALID;   // no such file/directory / bad path
	}

	int h;
	if (is_dir)
	{
		// Tag every directory for mount-aware readdir: the mount points
		// living directly under it are served as synthetic entries once the
		// fs's own end (vfs_readdir_child_mounts). The tag is the dir's own
		// CANONICAL path — a copy this handle owns (freed by
		// handle_dir_object_close), because mounts unmount now and a pointer
		// into the table would be a pointer into whatever claims the slot
		// next. Allocation failure just loses the synthetic entries: the
		// real ones still list.
		size_t canon_len = strlen(path);
		char *canon = kmalloc(canon_len + 1);
		if (canon != NULL)
		{
			memcpy(canon, path, canon_len + 1);
			p->dir->mount_prefix = canon;
			p->dir->mount_prefix_len = canon_len;
		}
		// The dir half of unmount's busy arithmetic (vfs.h open_dir_count):
		// counted here, uncounted in handle_dir_object_close — the two doors
		// every user-held directory passes through. owner is the glue's to
		// set; every filesystem's opendir does.
		if (p->dir->owner != NULL)
			__sync_fetch_and_add(&((vfs_filesystem_t *)p->dir->owner)->open_dir_count, 1);

		// The handle's reference (vfs.h handleRefCount): spawn redirection
		// rejects directories, so the only other holders this object will
		// ever have are pinned readdirs in flight (handle.c § The pin).
		p->dir->handleRefCount = 1;
		h = handle_alloc(task, HANDLE_DIR, p->dir);
		if (h < 0)
		{
			handle_dir_object_close(p->dir);   // also frees path_copy (f_path)
			kfree(p);
			return SYSCALL_RESULT_INVALID;
		}
	}
	else
	{
		// One handle references this file so far (see `holds` in
		// vfs.h) — set BEFORE handle_alloc so no close path can ever see it
		// uninitialized.
		p->file->holds = 1;

		h = reserved_h >= 0
		        ? (handle_commit_reserved(task, reserved_h, HANDLE_FILE, p->file)
		               ? reserved_h : -1)
		        : handle_alloc(task, HANDLE_FILE, p->file);
		if (h < 0)
		{
			// Table full — unwind the open. This also frees path_copy (it is
			// the file's f_path now; the closer owns it from here).
			handle_file_object_close(p->file);
			kfree(p);
			return SYSCALL_RESULT_INVALID;
		}
	}

	printd(DEBUG_SYSCALL, "open: task %s: '%s' mode '%s' -> handle %d\n",
	       task->exename, path, p->mode, h);   // full path — tail loses the mount
	kfree(p);
	return (uint64_t)h;
}

// readdir(handle, entry_out) — produce the next entry of an open directory
// (a handle from open(path, "d")). Returns 1 = *entry_out filled, 0 = end of
// directory, or a SYSCALL_RESULT_* sentinel. The entry is the fs-neutral
// os64_dirent_t (abi/include/os64/dirent.h): name, size, and a DIR flag in
// one call — no per-entry stat() dance.
static uint64_t syscall_readdir(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5)
{
	(void)arg2; (void)arg3; (void)arg4; (void)arg5;

	core_local_storage_t *cls = get_core_local_storage();
	task_t *task = cls ? cls->task : NULL;
	if (task == NULL)
		return SYSCALL_RESULT_INVALID;

	// Pinned (handle.c § The pin): a sibling closing this directory handle
	// during the disk read below drops the table's reference; ours holds
	// the vfs_directory_t until the unpin at the bottom runs the real close.
	handle_t pinned;
	if (!handle_pin(task, (int)(int64_t)arg0, &pinned))
		return SYSCALL_RESULT_INVALID;
	if (pinned.type != HANDLE_DIR)
	{
		handle_unpin(&pinned);
		return SYSCALL_RESULT_INVALID;   // not a directory handle
	}

	// Params + entry in one HHDM block: the dops->read runs under kKernelPML4
	// (directory entries come off the disk), the copy-out runs back on the
	// caller's CR3 — the block must be visible to both.
	uint64_t verdict = SYSCALL_RESULT_INVALID;
	readdir_params_t *p = kmalloc(sizeof(*p));
	if (p != NULL)
	{
		p->dir = (vfs_directory_t *)pinned.object;
		p->result = -1;

		call_in_kernel_context(readdir_do, p);

		long r = p->result;

		// The fs's real entries are done: if this dir is a mount root, the
		// mount points under it come next — namespace content no on-disk
		// filesystem can know about. Pure mount-table scan, fine on the
		// caller's CR3.
		if (r == 0)
			r = vfs_readdir_child_mounts(p->dir, &p->entry);

		if (r == 1 && !copy_to_user_buffer((void *)arg1, &p->entry, sizeof(p->entry)))
			verdict = SYSCALL_RESULT_BAD_USER_DATA;
		else if (r >= 0)
			verdict = (uint64_t)r;   // 1 = entry delivered, 0 = end of directory
		kfree(p);
	}

	handle_unpin(&pinned);
	return verdict;
}

// seek(handle, offset, whence) — move a file handle's position; returns the
// NEW absolute position (more useful than lseek's "whatever you passed in"),
// or a SYSCALL_RESULT_* sentinel. whence is OS64_SEEK_SET/CUR/END (the ABI
// header) which match the VFS's SEEK_* by design. Seeking a pipe or the
// console is an error — position is a property only files have.
static uint64_t syscall_seek(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5)
{
	(void)arg3; (void)arg4; (void)arg5;

	core_local_storage_t *cls = get_core_local_storage();
	task_t *task = cls ? cls->task : NULL;
	if (task == NULL)
		return SYSCALL_RESULT_INVALID;

	// Pinned (handle.c § The pin) across the kernel-context seek.
	handle_t pinned;
	if (!handle_pin(task, (int)(int64_t)arg0, &pinned))
		return SYSCALL_RESULT_INVALID;
	if (pinned.type != HANDLE_FILE)
	{
		handle_unpin(&pinned);
		return SYSCALL_RESULT_INVALID;
	}

	// The thread's bounce block (params header only; the data area is idle
	// here). Seek sits on readline's fast path now — probe + surplus
	// seek-back per line — so it sheds its per-call kmalloc/kfree too.
	long pos = -1;
	file_io_params_t *fp = syscall_io_scratch(NULL);
	if (fp != NULL)
	{
		fp->file = (vfs_file_t *)pinned.object;
		fp->offset = (long)(int64_t)arg1;
		fp->whence = (int)(int64_t)arg2;
		fp->result = -1;

		// A FAT seek can walk the cluster chain — disk I/O, kernel context.
		call_in_kernel_context(file_do_seek, fp);
		pos = fp->result;
	}
	handle_unpin(&pinned);

	if (pos < 0)
		return SYSCALL_RESULT_INVALID;   // no scratch, bad whence, or the seek itself failed
	return (uint64_t)pos;
}

// ── map / unmap ──────────────────────────────────────────────────────────────
// THE heap primitive — the ratified no-brk design (DEBTS): the kernel hands
// out whole demand-paged anonymous regions; userland's malloc carves them up.
// There is deliberately no brk/sbrk and never will be: regions are
// independent, so memory can be given back from the MIDDLE of the heap —
// the structural fix for brk's only-shrink-from-the-end flaw.

// map(len) — allocate a fresh anonymous region of at least `len` bytes
// (rounded up to whole pages), demand-paged and GUARANTEED ZEROED (the
// allocator zeroes at its choke point; the demand pager hands those pages
// straight over). Returns the region's base address, or a sentinel.
//
// This is almost embarrassingly thin, and that's the design: creating a
// mapping is just RECORDING INTENT (one VMA node). No pages move until the
// task actually touches memory — first touch faults, the demand pager
// resolves it, page by page, only for pages actually used.
static uint64_t syscall_map(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5)
{
	(void)arg1; (void)arg2; (void)arg3; (void)arg4; (void)arg5;

	size_t length = (size_t)arg0;

	core_local_storage_t *cls = get_core_local_storage();
	task_t *task = cls ? cls->task : NULL;
	if (task == NULL || length == 0)
		return SYSCALL_RESULT_INVALID;

	size_t rounded = (length + PAGE_SIZE - 1) & ~(size_t)(PAGE_SIZE - 1);

	// The heap VA allocator is a bump pointer: heapEnd starts at
	// TASK_HEAP_START and only ever advances. Freed regions' VAs are never
	// reused (v1) — with a 47-bit heap range, address space is the cheapest
	// resource this kernel owns, and never-reuse means a stale pointer into
	// an unmapped region ALWAYS faults instead of aliasing a new region.
	// (A use-after-unmap tripwire for free — same philosophy as the HHDM.)
	// The range and the permanently-unmapped guard page past it come from
	// the task's one door: running off the end of a region faults instead of
	// silently scribbling on the next one, and a sibling mapping (or making
	// a window) at the same moment gets a range of its own.
	uintptr_t base;
	if (!task_va_reserve(task, rounded, &base))
		return SYSCALL_RESULT_INVALID;   // out of heap VA (a 47-bit feat)

	vma_t *vma = vma_create(base, base + rounded, PROT_READ | PROT_WRITE,
	                        MAP_PRIVATE | MAP_ANONYMOUS, NULL, 0);
	if (vma == NULL)
		return SYSCALL_RESULT_INVALID;
	vma_add(task, vma);

	printd(DEBUG_SYSCALL, "map: task %s: %lu bytes at 0x%016lx\n",
	       task->exename, rounded, base);
	return (uint64_t)base;
}

// unmap(base) — release an ENTIRE region previously returned by map(). Whole
// regions only, by design: partial unmap invites split-VMA bookkeeping for a
// need malloc doesn't have (it gives back the regions it took). Frees every
// page the task actually touched (untouched pages were never allocated —
// that's demand paging's other half) and drops the VMA.
static uint64_t syscall_unmap(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5)
{
	(void)arg1; (void)arg2; (void)arg3; (void)arg4; (void)arg5;

	uintptr_t base = (uintptr_t)arg0;

	core_local_storage_t *cls = get_core_local_storage();
	task_t *task = cls ? cls->task : NULL;
	if (task == NULL || base < TASK_HEAP_START)
		return SYSCALL_RESULT_INVALID;

	// Find the region by EXACT base — and only accept regions map() made
	// (anonymous, heap-range). Without this gate, userland could unmap its
	// own code segment and the next instruction fetch becomes a kernel
	// panic; a bad handle should hurt the caller, not the kernel. Held, so
	// a sibling's unmap of the same base cannot free it under this one.
	vma_t *vma = vma_lookup_anon_start_hold(task, base);
	if (vma == NULL)
		return SYSCALL_RESULT_INVALID;

	// DELISTED FIRST (MAPPING_LIST.md): from here no fault can find it, and
	// one already holding it rechecks `listed` under the page lock before it
	// installs anything (page_publish_lock, simple_exceptions.c). Two unmaps
	// of one base can both get this far; the one that did not delist it
	// gives its hold back and is refused.
	if (!vma_delist(task, vma))
	{
		vma_release(task, vma);
		return SYSCALL_RESULT_INVALID;
	}

	// Give back every page that was actually faulted in. paging_unmap_page
	// invlpg's locally; pages never touched have no PTE and nothing to free.
	// The frames go back a batch at a time (frame_batch.h): one broadcast
	// tells the other CPUs to drop a batch's translations, cleared before
	// it, and the batch is released after it.
	//
	// EACH PAGE'S CLEAR UNDER signalLock (Codex #29 rd8). Signal delivery
	// writes a frame onto the target thread's user stack through the HHDM
	// alias, which is dereferenceable only while the page is ALLOCATED — so
	// a sibling thread that pivoted RSP into a map()'d region and then raced
	// unmap() here must never see a frame freed between delivery's resolve
	// and its store, or that store would take a ring-0 #PF. Ring 3 must not
	// be able to panic the kernel by racing its own address space. Delivery
	// resolves and stores inside one hold of the lock (see task.h), and
	// re-resolves before every 8-byte store: with the clear inside a hold of
	// its own, delivery either stores before the clear, into a frame that
	// stays the task's until its batch is released, or resolves nothing
	// after it. So the release needs no hold, and runs outside it, where a
	// full batch is made room for before the next page's hold is taken
	// (TLB_BATCH.md § 5 tables every reader that resolves a task's entry and
	// then touches the frame).
	//
	// PER PAGE, not around the loop: one hold around a large region would
	// keep signal delivery and every fault of the task's other threads
	// waiting for the whole walk. One uncontended spinlock round-trip per
	// page is noise next to the clear itself.
	//
	// What this deliberately does NOT prevent: a free landing BETWEEN two
	// deliveries, so a program that unmaps the stack it is about to be
	// signalled on resumes on a dead page and takes a clean ring-3
	// segfault. That is this function's own stated doctrine — a bad handle
	// should hurt the caller, not the kernel.
	//
	// AND EACH PAGE'S WALK AND REMOVAL UNDER THE TASK'S PAGE LOCK, inside
	// signalLock (the order task.h gives), so a fault's publish lands wholly
	// before the walk (and the page is freed here) or wholly after it (and
	// finds the mapping delisted).
	frame_batch_t batch;
	frame_batch_begin(&batch, &kFrameBatchOps);
	for (uintptr_t va = vma->start; va < vma->end; va += PAGE_SIZE)
	{
		frame_batch_make_room(&batch);
		uint64_t uf = spinlock_acquire_irqsave(&task->signalLock);
		uint64_t pf = counted_lock_acquire(&task->pageLock);
		uintptr_t phys = paging_walk_paging_table((pt_entry_t *)task->pml4v, va);
		bool present = phys != 0 && phys != 0xbadbadba;
		if (present)
			paging_unmap_page((pt_entry_t *)task->pml4v, va);
		counted_lock_release(&task->pageLock, pf);
		if (present)
			frame_batch_add(&batch, phys);   // a store: the batch has room
		spinlock_release_irqrestore(&task->signalLock, uf);
	}
	frame_batch_end(&batch);

	printd(DEBUG_SYSCALL, "unmap: task %s: region 0x%016lx-0x%016lx released\n",
	       task->exename, vma->start, vma->end);

	// This call's hold given back: whichever of it and a fault's hold is
	// the last frees the mapping.
	vma_release(task, vma);
	return 0;
}

// ── getcwd / chdir ───────────────────────────────────────────────────────────

// getcwd(buf, len) — copy the task's current working directory (a canonical
// absolute path — chdir guarantees it) into the user buffer. Returns the
// path's length, or a sentinel if the buffer is too small. The trivial half
// of the pair: the string is already sitting in the task struct.
static uint64_t syscall_getcwd(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5)
{
	(void)arg2; (void)arg3; (void)arg4; (void)arg5;

	core_local_storage_t *cls = get_core_local_storage();
	task_t *task = cls ? cls->task : NULL;
	if (task == NULL || task->cwd == NULL)
		return SYSCALL_RESULT_INVALID;

	size_t len = 0;
	while (task->cwd[len] != '\0')
		len++;
	if ((size_t)arg1 < len + 1)
		return SYSCALL_RESULT_INVALID;   // buffer too small (NUL included)

	if (!copy_to_user_buffer((void *)arg0, task->cwd, len + 1))
		return SYSCALL_RESULT_BAD_USER_DATA;
	return (uint64_t)len;
}

// chdir's kernel-context half: prove the target EXISTS and IS a directory by
// opening it through the real filesystem, then close it again. Existence
// checking at change time is the entire advantage of kernel-owned cwd over
// a writable environment string — a cwd can never hold garbage.
typedef struct {
	char path[TASK_MAX_PATH_LEN];  // FULL canonical path — this becomes cwd
	vfs_filesystem_t *fs;          // mount-resolved from path (task context)
	const char *fs_tail;           // fs-local remainder, points into path (or
	                               // at a static "/") — transient, never freed
	vfs_directory_t *dir;
	volatile long result;
} chdir_params_t;

static void chdir_do(void *arg)
{
	chdir_params_t *p = (chdir_params_t *)arg;

	if (p->fs->dops == NULL || p->fs->dops->open == NULL)
	{
		p->result = -1;
		return;
	}
	p->result = p->fs->dops->open(&p->dir, p->fs_tail, p->fs);
	if (p->result == 0 && p->dir != NULL)
		p->fs->dops->close(p->dir);   // frees what open allocated
}

// chdir(path) — resolve against the current cwd, canonicalize, validate,
// store. After this returns 0, every relative path in every syscall means
// the new place, and the string getcwd hands back is already clean ("cd
// ../../.." from /bin is stored as "/", not as a growing trail of dots).
static uint64_t syscall_chdir(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5)
{
	(void)arg1; (void)arg2; (void)arg3; (void)arg4; (void)arg5;

	core_local_storage_t *cls = get_core_local_storage();
	task_t *task = cls ? cls->task : NULL;
	if (task == NULL || task->cwd == NULL)
		return SYSCALL_RESULT_INVALID;

	char raw[TASK_MAX_PATH_LEN];
	if (!copy_user_string((const char *)arg0, raw, sizeof(raw)))
		return SYSCALL_RESULT_BAD_USER_DATA;

	chdir_params_t *p = kmalloc(sizeof(*p));
	if (p == NULL)
		return SYSCALL_RESULT_INVALID;

	if (!resolve_user_path(task, raw, p->path, sizeof(p->path)))
	{
		kfree(p);
		return SYSCALL_RESULT_BAD_USER_DATA;
	}

	// Route to the mounted filesystem (cwd may cross into "/fat", "/ext2"…).
	// The FULL canonical path is what cwd stores; the fs only validates its
	// own tail. A bare mount prefix ("cd /fat") yields tail "/" — the fs root
	// — which always exists, so mount prefixes are always enterable.
	p->fs_tail = NULL;
	p->fs = vfs_resolve_mount(p->path, &p->fs_tail);
	if (p->fs == NULL)
	{
		kfree(p);
		return SYSCALL_RESULT_INVALID;   // nothing mounted yet
	}

	p->dir = NULL;
	p->result = -1;
	// The existence check walks the directory tree — disk I/O, kernel context.
	call_in_kernel_context(chdir_do, p);

	if (p->result != 0)
	{
		printd(DEBUG_SYSCALL, "chdir: task %s: '%s' is not a directory\n",
		       task->exename, p->path);
		kfree(p);
		return SYSCALL_RESULT_INVALID;   // no such directory — cwd unchanged
	}

	// Committed: the canonical path becomes the task's "here".
	// (task->cwd is a PAGE_SIZE kmalloc from task_create; TASK_MAX_PATH_LEN
	// fits with room to spare.)
	memcpy(task->cwd, p->path, sizeof(p->path));
	printd(DEBUG_SYSCALL, "chdir: task %s: cwd = '%s'\n", task->exename, task->cwd);
	kfree(p);
	return 0;
}

// unlink's kernel-context half: one fops->rm. Deleting a file walks the
// directory and rewrites the FAT, so it is disk I/O like every other path
// operation here.
typedef struct {
	char path[TASK_MAX_PATH_LEN];  // full canonical path (kept for logging)
	vfs_filesystem_t *fs;          // mount-resolved in task context
	const char *fs_tail;           // fs-local remainder; points into path or
	                               // at a static "/" — transient, never freed
	volatile long result;
} unlink_params_t;

static void unlink_do(void *arg)
{
	unlink_params_t *p = (unlink_params_t *)arg;
	// The NULL check is the read-only answer: ext2 never installs rm, and
	// dispatching through a NULL fop would execute mapped page zero rather
	// than fail (fat_glue.c's disk_write learned this the hard way).
	p->result = (p->fs->fops != NULL && p->fs->fops->rm != NULL)
	                ? p->fs->fops->rm(p->fs_tail, p->fs)
	                : -1;
}

static uint64_t syscall_unlink(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5)
{
	(void)arg1; (void)arg2; (void)arg3; (void)arg4; (void)arg5;

	core_local_storage_t *cls = get_core_local_storage();
	task_t *task = cls ? cls->task : NULL;
	if (task == NULL)
		return SYSCALL_RESULT_INVALID;

	char raw[TASK_MAX_PATH_LEN];
	if (!copy_user_string((const char *)arg0, raw, sizeof(raw)))
		return SYSCALL_RESULT_BAD_USER_DATA;

	unlink_params_t *p = kmalloc(sizeof(*p));
	if (p == NULL)
		return SYSCALL_RESULT_INVALID;

	// Relative paths resolve against the task's cwd, same as open — `rm
	// notes.txt` has to mean the same file `cat notes.txt` just printed.
	if (!resolve_user_path(task, raw, p->path, sizeof(p->path)))
	{
		kfree(p);
		return SYSCALL_RESULT_BAD_USER_DATA;
	}

	p->fs_tail = NULL;
	p->fs = vfs_resolve_mount(p->path, &p->fs_tail);
	if (p->fs == NULL)
	{
		kfree(p);
		return SYSCALL_RESULT_INVALID;   // nothing mounted yet
	}

	// Refuse to delete a mount point itself. "/home" resolves to tail "/",
	// which is the filesystem's ROOT — handing that to f_unlink is asking a
	// driver to delete the volume it lives on. `rm /home` is a typo, always.
	if (p->fs_tail == NULL || p->fs_tail[0] == '\0' ||
	    (p->fs_tail[0] == '/' && p->fs_tail[1] == '\0'))
	{
		kfree(p);
		return SYSCALL_RESULT_INVALID;
	}

	// ...and refuse to delete a mount point's ANCESTOR. `/mnt` is an
	// ordinary empty directory to this syscall, and removing it while
	// /mnt/usb is mounted leaves a live filesystem whose point has no parent
	// — routing still finds it, every listing loses it. Ordered against a
	// concurrent mount by the path gate: this syscall holds a reader ticket
	// for its whole span, and mount closes the gate for its whole span.
	if (vfs_mount_under(p->path))
	{
		printd(DEBUG_SYSCALL, "unlink: task %s: '%s' holds a mount — unmount that first\n",
		       task->exename, p->path);
		kfree(p);
		return SYSCALL_RESULT_INVALID;
	}

	p->result = -1;
	call_in_kernel_context(unlink_do, p);

	if (p->result != 0)
	{
		printd(DEBUG_SYSCALL, "unlink: task %s: could not delete '%s' (read-only fs, missing file, or non-empty directory)\n",
		       task->exename, p->path);
		kfree(p);
		return SYSCALL_RESULT_INVALID;
	}

	printd(DEBUG_SYSCALL, "unlink: task %s: deleted '%s'\n", task->exename, p->path);
	kfree(p);
	return 0;
}

// mkdir's kernel-context half: one dops->mkdir. Creating a directory
// allocates a cluster and writes two directory entries, so it is disk I/O
// like every other path operation here. (mkdir lives in dops rather than
// fops for the same reason stat does: directories are directory-entry
// vocabulary.)
typedef struct {
	char path[TASK_MAX_PATH_LEN];  // full canonical path (kept for logging)
	vfs_filesystem_t *fs;          // mount-resolved in task context
	const char *fs_tail;           // fs-local remainder; points into path or
	                               // at a static "/" — transient, never freed
	volatile long result;
} mkdir_params_t;

static void mkdir_do(void *arg)
{
	mkdir_params_t *p = (mkdir_params_t *)arg;
	// The NULL check is the read-only answer: ext2 never installs mkdir, and
	// dispatching through a NULL dop would execute mapped page zero rather
	// than fail (fat_glue.c's disk_write learned this the hard way).
	// The cast: dops->mkdir takes char* because fat_mkdir copies-then-mangles
	// its own scratch buffer; the tail itself is never written through.
	p->result = (p->fs->dops != NULL && p->fs->dops->mkdir != NULL)
	                ? p->fs->dops->mkdir((char *)p->fs_tail, p->fs)
	                : -1;
}

static uint64_t syscall_mkdir(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5)
{
	(void)arg1; (void)arg2; (void)arg3; (void)arg4; (void)arg5;

	core_local_storage_t *cls = get_core_local_storage();
	task_t *task = cls ? cls->task : NULL;
	if (task == NULL)
		return SYSCALL_RESULT_INVALID;

	char raw[TASK_MAX_PATH_LEN];
	if (!copy_user_string((const char *)arg0, raw, sizeof(raw)))
		return SYSCALL_RESULT_BAD_USER_DATA;

	mkdir_params_t *p = kmalloc(sizeof(*p));
	if (p == NULL)
		return SYSCALL_RESULT_INVALID;

	// Relative paths resolve against the task's cwd, same as open — `mkdir
	// notes` has to make the directory `cd notes` will then enter.
	if (!resolve_user_path(task, raw, p->path, sizeof(p->path)))
	{
		kfree(p);
		return SYSCALL_RESULT_BAD_USER_DATA;
	}

	p->fs_tail = NULL;
	p->fs = vfs_resolve_mount(p->path, &p->fs_tail);
	if (p->fs == NULL)
	{
		kfree(p);
		return SYSCALL_RESULT_INVALID;   // nothing mounted yet
	}

	// Refuse to create a mount point itself. "/home" resolves to tail "/",
	// which is the filesystem's ROOT — it already exists by definition, and
	// handing "/" to f_mkdir is asking a driver to create the volume it
	// lives on. `mkdir /fat` is a typo, always.
	if (p->fs_tail == NULL || p->fs_tail[0] == '\0' ||
	    (p->fs_tail[0] == '/' && p->fs_tail[1] == '\0'))
	{
		kfree(p);
		return SYSCALL_RESULT_INVALID;
	}

	p->result = -1;
	call_in_kernel_context(mkdir_do, p);

	if (p->result != 0)
	{
		printd(DEBUG_SYSCALL, "mkdir: task %s: could not create '%s' (read-only fs, missing parent, or name taken)\n",
		       task->exename, p->path);
		kfree(p);
		return SYSCALL_RESULT_INVALID;
	}

	printd(DEBUG_SYSCALL, "mkdir: task %s: created '%s'\n", task->exename, p->path);
	kfree(p);
	return 0;
}

// rename's kernel-context half: one fops->rename. Both paths are already
// canonical and mount-resolved, and both were proven to belong to the SAME
// filesystem in task context — the driver below is handed two fs-local
// tails and never has to wonder whether they're on the same volume.
typedef struct {
	char oldpath[TASK_MAX_PATH_LEN];   // full canonical paths (kept for logging)
	char newpath[TASK_MAX_PATH_LEN];
	vfs_filesystem_t *fs;              // the one filesystem BOTH paths live on
	const char *old_tail;              // fs-local remainders; point into the
	const char *new_tail;              //   buffers above — transient, never freed
	uint64_t flags;                    // opt-in policy; zero is legacy behavior
	volatile long result;
} rename_params_t;

static void rename_do(void *arg)
{
	rename_params_t *p = (rename_params_t *)arg;
	// The NULL check is the read-only answer: a filesystem with no write
	// path leaves this slot NULL, and dispatching through it would execute
	// mapped page zero rather than fail (fat_glue.c's disk_write, again).
	p->result = (p->fs->fops != NULL && p->fs->fops->rename != NULL)
	                ? p->fs->fops->rename(p->old_tail, p->new_tail, p->fs,
	                                       p->flags)
	                : -1;
}

// Both rename ABI doors meet here after deciding the policy. This half owns
// exactly three jobs: get both strings
// safely out of user space, resolve both against the task's cwd and the
// mount table, and refuse the two cases no filesystem driver should ever be
// asked about (a cross-mount rename, and a mount point as either end).
static uint64_t syscall_rename_common(uint64_t arg0, uint64_t arg1,
                                      uint64_t flags)
{
	core_local_storage_t *cls = get_core_local_storage();
	task_t *task = cls ? cls->task : NULL;
	if (task == NULL)
		return SYSCALL_RESULT_INVALID;

	char raw_old[TASK_MAX_PATH_LEN];
	char raw_new[TASK_MAX_PATH_LEN];
	if (!copy_user_string((const char *)arg0, raw_old, sizeof(raw_old)))
		return SYSCALL_RESULT_BAD_USER_DATA;
	if (!copy_user_string((const char *)arg1, raw_new, sizeof(raw_new)))
		return SYSCALL_RESULT_BAD_USER_DATA;

	rename_params_t *p = kmalloc(sizeof(*p));
	if (p == NULL)
		return SYSCALL_RESULT_INVALID;

	// Relative paths resolve against the task's cwd, same as open and unlink
	// — `mv notes.txt old.txt` has to mean the files `ls` just listed.
	if (!resolve_user_path(task, raw_old, p->oldpath, sizeof(p->oldpath)) ||
	    !resolve_user_path(task, raw_new, p->newpath, sizeof(p->newpath)))
	{
		kfree(p);
		return SYSCALL_RESULT_BAD_USER_DATA;
	}

	p->old_tail = NULL;
	p->new_tail = NULL;
	p->flags = flags;
	p->fs = vfs_resolve_mount(p->oldpath, &p->old_tail);
	vfs_filesystem_t *new_fs = vfs_resolve_mount(p->newpath, &p->new_tail);
	if (p->fs == NULL || new_fs == NULL)
	{
		kfree(p);
		return SYSCALL_RESULT_INVALID;   // nothing mounted yet
	}

	// THE CROSS-MOUNT REFUSAL. Two paths on two filesystems have nothing in
	// common but the namespace they're spelled in; there is no directory
	// entry to move, only bytes to copy. Refusing here (rather than letting
	// a driver discover it) is what keeps every fops->rename implementation
	// free of the question. `mv` across mounts is copy-then-unlink, in
	// userland, where a half-finished copy can be reasoned about.
	if (new_fs != p->fs)
	{
		printd(DEBUG_SYSCALL, "rename: task %s: '%s' and '%s' are on different filesystems — refused (copy, don't rename)\n",
		       task->exename, p->oldpath, p->newpath);
		kfree(p);
		return SYSCALL_RESULT_INVALID;
	}

	// Refuse a mount point as either end, for the reason syscall_unlink
	// gives: "/home" resolves to the tail "/", which is the filesystem's
	// ROOT. Handing that to a driver is asking it to rename the volume it
	// lives on out of existence.
	if (p->old_tail == NULL || p->old_tail[0] == '\0' ||
	    (p->old_tail[0] == '/' && p->old_tail[1] == '\0') ||
	    p->new_tail == NULL || p->new_tail[0] == '\0' ||
	    (p->new_tail[0] == '/' && p->new_tail[1] == '\0'))
	{
		kfree(p);
		return SYSCALL_RESULT_INVALID;
	}

	// And a mount point's ANCESTOR as either end, for the reason
	// syscall_unlink gives: moving `/mnt` out from under a live /mnt/usb
	// orphans it as surely as deleting it does, and the destination end
	// matters too — an atomic replace lands ON the old name.
	if (vfs_mount_under(p->oldpath) || vfs_mount_under(p->newpath))
	{
		printd(DEBUG_SYSCALL, "rename: task %s: '%s' -> '%s' would move a mount's parent — unmount first\n",
		       task->exename, p->oldpath, p->newpath);
		kfree(p);
		return SYSCALL_RESULT_INVALID;
	}

	p->result = -1;
	call_in_kernel_context(rename_do, p);

	if (p->result != 0)
	{
		printd(DEBUG_SYSCALL, "rename: task %s: could not rename '%s' -> '%s' (read-only fs, missing source, open handle, or a refused replacement)\n",
		       task->exename, p->oldpath, p->newpath);
		kfree(p);
		return SYSCALL_RESULT_INVALID;
	}

	printd(DEBUG_SYSCALL, "rename: task %s: '%s' -> '%s'\n",
	       task->exename, p->oldpath, p->newpath);
	kfree(p);
	return 0;
}

// Syscall 43 is frozen as the original two-argument call. In particular,
// arg2 is ignored rather than treated as flags: old raw callers were never
// required to clear an unused register, so reading it here would silently
// change already-built programs.
static uint64_t syscall_rename(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5)
{
	(void)arg2; (void)arg3; (void)arg4; (void)arg5;
	return syscall_rename_common(arg0, arg1, 0);
}

// Syscall 54 is the explicit policy-bearing door. The two policies are
// mutually exclusive because "must not exist" and "replace atomically if it
// exists" ask opposite questions of the same destination.
static uint64_t syscall_rename_with_flags(uint64_t arg0, uint64_t arg1,
    uint64_t arg2, uint64_t arg3, uint64_t arg4, uint64_t arg5)
{
	(void)arg3; (void)arg4; (void)arg5;
	if ((arg2 & ~((uint64_t)OS64_RENAME_FLAG_MASK)) != 0 ||
	    arg2 == OS64_RENAME_FLAG_MASK)
		return SYSCALL_RESULT_INVALID;
	return syscall_rename_common(arg0, arg1, arg2);
}

// stat's kernel-context half: one dops->stat, into the HHDM params block.
typedef struct {
	char path[TASK_MAX_PATH_LEN];  // full canonical path (kept for logging)
	vfs_filesystem_t *fs;          // mount-resolved in task context
	const char *fs_tail;           // fs-local remainder; points into path or
	                               // at a static "/" — transient, never freed
	os64_dirent_t entry;           // out, when result == 0
	volatile long result;
} stat_params_t;

static void stat_do(void *arg)
{
	stat_params_t *p = (stat_params_t *)arg;
	p->result = (p->fs->dops != NULL && p->fs->dops->stat != NULL)
	                ? p->fs->dops->stat(p->fs_tail, &p->entry, p->fs) : -1;
}

// stat(path, entry_out) — fill one os64_dirent_t for the object at `path`,
// file or directory: the answer to "what is this one name?" without opening
// it. Same struct readdir delivers — stat is readdir for exactly one name —
// so callers speak ONE vocabulary for "an entry" (this is 1971's oldest
// surviving syscall idea, minus POSIX's stat-vs-dirent split). Returns 0
// with *entry_out filled, or a SYSCALL_RESULT_* sentinel / negative on
// absence. ls uses this to tell a file argument from a directory argument.
static uint64_t syscall_stat(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5)
{
	(void)arg2; (void)arg3; (void)arg4; (void)arg5;

	core_local_storage_t *cls = get_core_local_storage();
	task_t *task = cls ? cls->task : NULL;
	if (task == NULL)
		return SYSCALL_RESULT_INVALID;

	char raw[TASK_MAX_PATH_LEN];
	if (!copy_user_string((const char *)arg0, raw, sizeof(raw)))
		return SYSCALL_RESULT_BAD_USER_DATA;

	stat_params_t *p = kmalloc(sizeof(*p));
	if (p == NULL)
		return SYSCALL_RESULT_INVALID;

	if (!resolve_user_path(task, raw, p->path, sizeof(p->path)))
	{
		kfree(p);
		return SYSCALL_RESULT_BAD_USER_DATA;
	}

	p->fs_tail = NULL;
	p->fs = vfs_resolve_mount(p->path, &p->fs_tail);
	if (p->fs == NULL)
	{
		kfree(p);
		return SYSCALL_RESULT_INVALID;   // nothing mounted yet
	}

	p->result = -1;
	// Path resolution walks the directory tree — disk I/O, kernel context.
	call_in_kernel_context(stat_do, p);

	if (p->result != 0)
	{
		printd(DEBUG_SYSCALL, "stat: task %s: '%s' — no such path\n",
		       task->exename, p->path);
		kfree(p);
		return SYSCALL_RESULT_INVALID;
	}

	// THE SECOND DOOR ONTO A MOUNT POINT (dirent.h's OS64_DE_MOUNT). A
	// readdir of the parent says so because the namespace synthesized the
	// entry; a stat of the point itself resolves straight INTO the mounted
	// filesystem and asks it about its own root, which knows nothing about
	// being mounted. Left alone, the same path answers "mount" through one
	// door and "ordinary directory" through the other — and a walker that
	// stats before it descends would get the wrong one. A tail of exactly
	// "/" IS the answer: it means the path resolved to a filesystem's root,
	// which is what a mount point is.
	if (p->fs_tail != NULL && p->fs_tail[0] == '/' && p->fs_tail[1] == '\0')
		p->entry.flags |= OS64_DE_MOUNT;

	if (!copy_to_user_buffer((void *)arg1, &p->entry, sizeof(p->entry)))
	{
		kfree(p);
		return SYSCALL_RESULT_BAD_USER_DATA;
	}

	printd(DEBUG_SYSCALL, "stat: task %s: '%s' -> %s%s, size %lu\n",
	       task->exename, p->path,
	       (p->entry.flags & OS64_DE_DIR) ? "directory" : "file",
	       (p->entry.flags & OS64_DE_MOUNT) ? " (mount point)" : "",
	       p->entry.size);
	kfree(p);
	return 0;
}

// Measure a user argv[] before anything is allocated for it: how many
// entries, and how many bytes their strings take with their terminators.
// NULL user_argv means "no args" (argc 0).
//
// THE SPAWN BLOCK IS SIZED BY WHAT IS THERE, NOT BY WHAT COULD BE. The caps
// are generous — OS64_SPAWN_MAX_ARGS arguments, each up to
// OS64_SPAWN_ARG_MAX — so the theoretical product is huge, while an ordinary
// `ls` is a few hundred bytes.
// Measuring first is what lets both be true.
//
// The ANSWER TO "TOO MUCH" IS GIVEN HERE, before a byte is copied: an
// argument that does not end within the per-argument cap, more than
// OS64_SPAWN_MAX_ARGS arguments, or a running total past the child's argument
// block (pointer slots included, as task_create lays them out). The scan
// stops at the first excess, so a spawn asking for too much costs about one
// block's worth of
// reading, not everything it asked for.
typedef enum {
	ARGV_FITS,
	ARGV_UNREADABLE,     // an address in it could not be read
	ARGV_TOO_LONG,       // readable, and more than a spawn carries
} argv_measure_t;

static argv_measure_t measure_user_argv(char *const *user_argv,
                                        int *argc_out, size_t *bytes_out)
{
	*argc_out = 0;
	*bytes_out = 0;
	if (user_argv == NULL)
		return ARGV_FITS;

	size_t bytes = 0;
	for (int argc = 0; ; argc++)
	{
		char *uptr = NULL;
		if (!copy_user_buffer(&user_argv[argc], &uptr, sizeof(char *)))
			return ARGV_UNREADABLE;
		if (uptr == NULL)
		{
			*argc_out = argc;
			*bytes_out = bytes;
			return ARGV_FITS;
		}
		if (argc == SPAWN_MAX_ARGS)
			return ARGV_TOO_LONG;

		size_t len = 0;
		int ended = user_string_length(uptr, OS64_SPAWN_ARG_MAX, &len);
		if (ended < 0)
			return ARGV_UNREADABLE;
		if (ended == 0)
			return ARGV_TOO_LONG;
		bytes += len + 1;
		if ((size_t)(argc + 2) * sizeof(char *) + bytes > TASK_ARGV_MAX_BYTES)
			return ARGV_TOO_LONG;
	}
}

// Copy a measured user argv into kernel space: fills kargv[] (at most
// max_args entries, NULL-terminated) with pointers into strbuf. Returns argc,
// or -1 when the user memory no longer matches what was measured.
static int marshal_user_argv(char *const *user_argv, char *kargv[],
                             char *strbuf, size_t strbuf_len, int max_args)
{
	if (user_argv == NULL)
	{
		kargv[0] = NULL;
		return 0;
	}

	size_t used = 0;
	int argc = 0;
	// Bounded by max_args, NOT by SPAWN_MAX_ARGS, and every string by what is
	// left of strbuf: the caller sized both from the MEASURE PASS over this
	// same user memory, and userland can change its own argv between the two
	// passes (another thread, or a deliberately hostile program). Trusting
	// the second walk to agree with the first would let a racing user drive
	// writes past the end of the allocation — a kernel heap overflow from
	// ring 3. The measure is the contract; this walk stops there.
	for (argc = 0; argc < max_args; argc++)
	{
		// Read user_argv[argc] — a user-space char* — into the kernel.
		char *uptr = NULL;
		if (!copy_user_buffer(&user_argv[argc], &uptr, sizeof(char *)))
			return -1;
		if (uptr == NULL)
			break;   // NULL terminator: end of argv

		// Measured again, bounded by the room left and by the per-argument
		// cap, then copied in one piece, terminator and all. The room is what
		// the measure pass paid for, and the cap is the promise that nothing
		// is truncated later, so a string that has grown past either is
		// refused; within them, whatever the string holds now is what arrives.
		// The copy must carry its terminator where this measure found it,
		// because the memory can change again between the two reads.
		char *dst = strbuf + used;
		size_t avail = strbuf_len - used;
		size_t room = avail < OS64_SPAWN_ARG_MAX ? avail : OS64_SPAWN_ARG_MAX;
		size_t len = 0;
		if (user_string_length(uptr, room, &len) != 1)
			return -1;
		if (!copy_user_buffer(uptr, dst, len + 1) || dst[len] != '\0')
			return -1;

		kargv[argc] = dst;
		used += len + 1;
	}
	kargv[argc] = NULL;
	return argc;
}

// A path is published as OS64_PATH_MAX, so ring 3 can size a getcwd buffer
// without a guess. Two spellings of one number drift; this is what stops them.
_Static_assert(TASK_MAX_PATH_LEN == OS64_PATH_MAX,
               "the kernel's path length and the ABI's OS64_PATH_MAX disagree");

// All the state task_create() needs, in ONE kmalloc'd (HHDM) block so it is
// reachable from BOTH the syscall CR3 (to fill in) AND kKernelPML4 (where the
// helper below runs). Nothing here may live on the syscall's task-local kernel
// stack — kKernelPML4 doesn't map it. argv[] points into argvstrs[], both in
// this block.
typedef struct {
	char   path[TASK_MAX_PATH_LEN];
	int    argc;
	// Both point into `tail` below, which is sized at allocation time to the
	// arguments actually present (see measure_user_argv) — a worst case
	// would be tens of megabytes allocated and zeroed on every spawn, and
	// sized to fit, `pwd` costs a few hundred bytes.
	char **argv;
	char  *argvstrs;
	task_t *parent;
	// Redirection for the child's slots 0/1/2, RESOLVED from the parent's
	// handle numbers before we leave the caller's context (handle tables are
	// per-task, and in there we still know who the caller is). HANDLE_NONE
	// means "leave the child's default" — i.e. the console.
	handle_type_t redirType[3];
	void  *redirObject[3];
	// OS64_SPAWN_SET_TTY (PTY.md): the pty slave to seat the child on, or
	// NULL for plain inheritance. Resolved from the master handle in the
	// caller's context, like the redirections — same reasoning, same seam.
	tty_t *ttySlave;
	bool   background;                    // OS64_SPAWN_BACKGROUND (`&`)
	volatile long result;                 // child pid, -1, or OS64_SPAWN_TOO_LONG
	// [ (argc+1) pointer slots ][ the strings, packed, as measured ].
	// One allocation, so the whole thing stays HHDM-contiguous and reachable
	// from kKernelPML4 exactly as the comment above requires.
	char   tail[];
} spawn_params_t;

// Runs under kKernelPML4 (via call_in_kernel_context), because task_create
// does disk I/O — the ELF load touches NVMe/AHCI DMA regions that are mapped
// in the kernel tables but NOT in a user task's CR3 (which is why calling
// task_create directly from the syscall faulted in nvme_submit_command). Same
// discipline the demand-pager uses for kernel_read_file.
// Give back the CHILD's references on the redirections (handle_share, taken
// at resolve in syscall_spawn) when no child comes to own them. Slots not
// yet resolved are HANDLE_NONE, so every failure path may call this for all
// three; the console tags hold nothing and unshare as nothing. A file whose
// parent handle a sibling closed meanwhile is closed for real here, and the
// verdict goes to the log — that close was told "deferred" (os64/file.h).
static void spawn_unshare_all(spawn_params_t *p)
{
	for (int slot = 0; slot < 3; slot++)
	{
		if (p->redirType[slot] == HANDLE_NONE)
			continue;
		handle_t shared = { .type = p->redirType[slot], .object = p->redirObject[slot] };
		handle_unshare(&shared);
	}
}

static void spawn_do_create(void *arg)
{
	spawn_params_t *p = (spawn_params_t *)arg;
	// Reserve the seat before loading: a STREAM's last-seat close may win
	// this race, in which case no child is created. A reservation keeps the
	// writer open but does not arm EOF on an unused pty if the load fails.
	if (p->ttySlave != NULL && !tty_pty_reserve_seat(p->ttySlave))
	{
		spawn_unshare_all(p);
		p->result = -1;
		return;
	}
	int64_t create_error = -1;
	task_t *child = task_create_checked(p->path, p->argc, p->argv, p->parent,
	                                    false, THREAD_NO_AFFINITY, &create_error);
	if (child == NULL)
	{
		if (p->ttySlave != NULL)
			tty_pty_unref(p->ttySlave);
		spawn_unshare_all(p);   // the child never happened; its references go back
		p->result = create_error; // the master's pin goes back in syscall_spawn
		return;
	}

	// Marked BEFORE the child is submitted to the scheduler, for the same
	// reason redirection is applied below: it must not get one instruction of
	// CPU in the wrong state. A background job that ran even briefly as a
	// foreground one could steal a keystroke, and that race would be
	// spectacularly hard to see.
	//
	// AND IT IS INHERITED. The debt booked at this line said "the day husk
	// runs scripts, this is where the ruling lands" — husk runs scripts as of
	// this branch, so it lands now (Codex review, 2026-08-23): `myscript &`
	// ran its commands from a background interpreter, and every command
	// INSIDE the script was minted foreground, so a `cat` in a backgrounded
	// script rejoined the keyboard queue and took keystrokes the interactive
	// husk was owed — the exact hole `&` closes, reopened one generation down.
	//
	// Inheritance is also what the two mechanisms real shells use both do,
	// checked rather than assumed (bash + dash under a pty, 2026-08-23):
	// with job control OFF, POSIX assigns an asynchronous list's stdin to
	// /dev/null, and a background job's CHILD and GRANDCHILD both showed
	// fd 0 = /dev/null while a foreground child showed the terminal; with
	// job control ON, the background job gets its own process group and
	// reading the tty earns SIGTTIN — and a child inherits the process group.
	// Both are inherited BY CONSTRUCTION, because both are properties a fork
	// carries. os64's flag is a task field, so it has to say so out loud.
	//
	// Once background, always background, for the whole descendant tree ON
	// THE SAME TERMINAL. The boundary matters, and the first version of this
	// line (2026-08-23, a few hours old) missed it: `gterm &` made gterm a
	// background job — correct — and the husk it seated on a brand-new pty
	// inherited the flag, so every read of ITS OWN terminal came back EOF and
	// nothing typed into the window reached it. Chris found it on the P5 the
	// same morning. In Unix terms a job is background WITH RESPECT TO A TTY
	// (that is what a process group is — per-terminal, not per-tree), and a
	// child seated on a fresh terminal is that terminal's session leader,
	// foreground by definition there. `xterm &` is the oldest spelling of
	// this: the same `&` that keeps a `cat &` off the keyboard hands the
	// xterm's shell a keyboard of its own. So inheritance stops at a seat.
	// (The caller's OWN `&` is still honoured across one — that is an
	// explicit ask, not an inheritance.)
	child->backgroundJob = p->background ||
	                      (p->parent != NULL && p->parent->backgroundJob &&
	                       p->ttySlave == NULL);

	// THE FOREGROUND CHANGES HANDS AT THE SPAWN, not first at the wait
	// (task_wait re-affirms it). The child is runnable the moment it is
	// submitted below, and on SMP it can reach a syscall before the parent
	// ever calls wait — so anything that asks "am I the foreground?" at
	// startup (tty_set_raw: a telnet going raw as its first act) would be
	// answered by a race. Same test as task_wait's, same terminal: the
	// parent's own, and only when the child inherits it — a child seated on
	// a pty slave is that terminal's foreground already (tty_seat_shell,
	// next), and the parent's terminal must keep its own. A background
	// job never takes the console, here as at the wait. Test and store
	// under the terminal's foreground lock (tty.h): a sibling thread's wait
	// finishing at this instant restores the parent under the same lock,
	// so the two cannot interleave into "checked, then overwritten" — and
	// that finish asks "a live child of mine?" of the POINTER, not of
	// kTaskList, because the child is published here and joins the list
	// only at its submission below.
	if (p->ttySlave == NULL && !child->backgroundJob && p->parent != NULL)
	{
		// Held (tty.h task_tty_hold): the parent's slave can be buried by a
		// sibling's teardown under this spawn; a buried terminal has no
		// foreground to hand over.
		tty_t *console = task_tty_hold(p->parent);
		if (console != NULL)
		{
			uint64_t fgFlags = spinlock_acquire_irqsave(&console->fg_lock);
			if (p->parent->controllingShell || console->fgTask == p->parent)
				console->fgTask = child;
			spinlock_release_irqrestore(&console->fg_lock, fgFlags);
			task_tty_release(console);
		}
	}

	// Seat on a pty slave (PTY.md), BEFORE submission like everything else
	// here: the child must never run an instruction on the wrong terminal.
	// tty_seat_shell is the SAME seat the knock-summon gives a husk on a VT
	// — controlling shell, terminal of record, foreground, lights on — which
	// is deliberate: the seated child is the session, that is what seating
	// means, so seat a shell. The seat bookkeeping swaps the inherited
	// terminal's pty reference (taken in task_create) for the reserved seat.
	if (p->ttySlave != NULL)
	{
		tty_pty_unref((tty_t *)child->tty);
		tty_seat_shell(p->ttySlave, child);
	}

	// Apply redirection BEFORE the child is submitted to the scheduler — the
	// child must never get a single instruction of CPU with the wrong handles
	// in slots 0/1/2. It is born already reading from and writing to the right
	// places, and it will never know it was redirected. That is the whole trick
	// behind `a | b`: neither program contains one line of pipe-awareness.
	for (int slot = 0; slot < 3; slot++)
	{
		if (p->redirType[slot] == HANDLE_NONE)
			continue;   // the caller had closed that slot: keep the built-in default (console)

		// The child's OWN reference on the object — a pipe end's count, a
		// file's holds, a TCP conn's handle count — was taken at
		// RESOLVE by handle_share, in the same critical section that found
		// the parent's slot live (syscall_spawn says why nothing later is
		// early enough). Two tasks hold the object from that instant: the
		// shell closing its copy does not yank the pipe out from under the
		// child, `upper < file` survives the shell's immediate close of its
		// own handle (and the child inherits the file POSITION — shared FIL,
		// dup semantics — position 0 for a just-opened redirect, as
		// intended), and the FIN waits for the child's close.
		// handle_share_install hands that already-held reference over, and
		// a file's stops counting as an operation in flight: from here it
		// is the child's handle, and answers for its own close.
		handle_t shared = { .type = p->redirType[slot], .object = p->redirObject[slot] };
		handle_share_install(child, slot, &shared);
	}

	// Submission lets the child exit and a sibling reap it before this
	// thread resumes. Hold its storage through the terminal check and PID
	// capture; a terminal hold alone cannot protect the task pointer.
	task_hold(child);
	scheduler_submit_new_task(child);

	// Both inherited and explicit PTY seats exist before the child is
	// published. A master-close sweep in that interval misses the child.
	// Check its actual terminal after publication: an earlier close is
	// handled here, and a later sweep can find it in kTaskList. The child
	// may already have exited on another core, so hold by registry lookup
	// before inspecting the slave; its own seat may already be gone.
	tty_t *seat = task_tty_hold(child);
	if (seat != NULL)
	{
		if (seat->is_pty && seat->masterClosed)
			task_signal_and_nudge(child, SIGHUP);
		task_tty_release(seat);
	}

	p->result = (long)child->taskID;
	task_release(child);
}

// spawn(path, argv, in, out, err) — launch `path` as a child of the calling
// task and return its pid, or a SYSCALL_RESULT_* sentinel. Non-blocking: the
// child is submitted to the scheduler and runs concurrently; the caller reaps
// it with wait(). The child inherits the caller's environment (via task_create's
// parent).
//
// in/out/err are the CALLER'S handle numbers to install as the child's 0/1/2,
// or -1 for the caller's own slot 0/1/2 — the console when the caller is at
// the console, its redirect when it has one. This is how a shell builds a
// pipeline: spawn(a, ..., -1, pipeW, -1) and spawn(b, ..., pipeR, -1, -1). We
// deliberately do NOT blanket-inherit the parent's whole handle table the way
// Unix does — a child gets its parent's stdio plus exactly what was asked for,
// and can never accidentally hold some unrelated pipe end open (a classic
// pipeline hang).
static uint64_t syscall_spawn(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5)
{
	const char *user_path = (const char *)arg0;
	char *const *user_argv = (char *const *)arg1;

	// arg5 = flags (OS64_SPAWN_*). Zero is the everyday spawn, so every caller
	// written before this argument existed keeps working untouched — arg5 was
	// previously ignored, and "ignored" and "zero means normal" agree.
	// Unknown bits are REFUSED at the boundary rather than ignored: a flag the
	// kernel silently drops is a request that appeared to succeed and didn't,
	// the same reasoning that rejects unknown open() modes.
	uint64_t flags = arg5;
	// The LOW 32 bits are flags; the HIGH 32 carry SET_TTY's master handle
	// (syscall_numbers.h says why one register carries both). Only unknown
	// LOW bits are a caller bug — the high half is data, judged below.
	if ((flags & 0xFFFFFFFFull &
	     ~(uint64_t)(OS64_SPAWN_BACKGROUND | OS64_SPAWN_SET_TTY)) != 0)
		return SYSCALL_RESULT_BAD_USER_DATA;

	// Size the block to the arguments actually present, and refuse the ones
	// a spawn cannot carry before anything is allocated for them.
	int argcHint = 0;
	size_t argvStrBytes = 0;
	switch (measure_user_argv(user_argv, &argcHint, &argvStrBytes))
	{
		case ARGV_FITS:
			break;
		case ARGV_UNREADABLE:
			return SYSCALL_RESULT_BAD_USER_DATA;
		case ARGV_TOO_LONG:
			return (uint64_t)(int64_t)OS64_SPAWN_TOO_LONG;
	}
	size_t argvPtrBytes = (size_t)(argcHint + 1) * sizeof(char *);

	spawn_params_t *p = kmalloc(sizeof(*p) + argvPtrBytes + argvStrBytes);
	if (p == NULL)
		return SYSCALL_RESULT_INVALID;
	p->argv     = (char **)p->tail;
	p->argvstrs = p->tail + argvPtrBytes;
	p->background = (flags & OS64_SPAWN_BACKGROUND) != 0;

	// Marshal path + argv from user space into the HHDM block (runs on the
	// caller's CR3, which maps both the user args and the HHDM).
	if (!copy_user_string(user_path, p->path, sizeof(p->path)))
	{
		kfree(p);
		return SYSCALL_RESULT_BAD_USER_DATA;
	}
	int argc = marshal_user_argv(user_argv, p->argv, p->argvstrs, argvStrBytes, argcHint);
	if (argc < 0)
	{
		kfree(p);
		return SYSCALL_RESULT_BAD_USER_DATA;
	}
	p->argc = argc;

	core_local_storage_t *cls = get_core_local_storage();
	p->parent = cls ? cls->task : NULL;
	p->result = 0;

	// Resolve the program path against the caller's cwd, so `cd /bin` makes
	// a bare `hello` launchable. (The child then INHERITS that cwd — the
	// task_create plumbing for that predates these syscalls by a while.)
	{
		char canon[TASK_MAX_PATH_LEN];
		if (!resolve_user_path(p->parent, p->path, canon, sizeof(canon)))
		{
			kfree(p);
			return SYSCALL_RESULT_BAD_USER_DATA;
		}
		memcpy(p->path, canon, sizeof(canon));
	}

	// WHAT THE CHILD INHERITS IS TAKEN FOR IT AT THE RESOLVE, ATOMICALLY.
	// The load below blocks on the disk, and a sibling thread can close any
	// of the parent's handles while it does. For the three redirections the
	// answer is handle_share (handle.h): the CHILD's own reference — a pipe
	// end, a file's holds, a TCP conn's handle count — taken in the
	// same critical section that finds the slot live, so from that instant
	// the object has one more table holder and nothing a sibling closes can
	// hang it up or free it under the load. A pin was the wrong instrument
	// here: it keeps a net conn's row alive but not its line (tcp.h pins),
	// and a reference taken after the pin's lock dropped could land on a
	// conn already hung up (Codex #101 rd10, the third try at this window —
	// rd3 took the reference late, rd4 pinned, rd8 moved the reference
	// early but outside the lock). The SET_TTY master is different: the
	// child takes a SEAT on its slave, not a handle, so it is PINNED across
	// the load; spawn_do_create reserves its seat before loading and transfers
	// that seat to the child on success, or releases it on failure.
	handle_t ttyPin;
	bool ttyPinned = false;

	// Resolve the SET_TTY master FIRST, in the caller's context, where the
	// caller's handle table is in scope (PTY.md's seat) — first because the
	// redirection defaults below turn on whether this spawn seats the child.
	p->ttySlave = NULL;
	if (flags & OS64_SPAWN_SET_TTY)
	{
		int mh = (int)(flags >> OS64_SPAWN_TTY_SHIFT);
		if (p->parent == NULL || !handle_pin(p->parent, mh, &ttyPin))
		{
			kfree(p);
			return SYSCALL_RESULT_INVALID;   // not a handle you hold
		}
		ttyPinned = true;
		if (ttyPin.type != HANDLE_PTY_MASTER)
		{
			handle_unpin(&ttyPin);
			kfree(p);
			return SYSCALL_RESULT_INVALID;   // not a master
		}
		p->ttySlave = (tty_t *)ttyPin.object;
	}

	// Resolve the redirection handles HERE, in the caller's context, where the
	// caller's handle table is the one in scope. spawn_do_create runs under
	// kKernelPML4 and only ever sees the resolved (type, object) pairs.
	int64_t redir[3] = { (int64_t)arg2, (int64_t)arg3, (int64_t)arg4 };
	for (int slot = 0; slot < 3; slot++)
	{
		p->redirType[slot] = HANDLE_NONE;
		p->redirObject[slot] = NULL;

		// -1 = THE CALLER'S OWN SLOT. For a caller at the console that is a
		// console handle, same as the child's built-in default; for a caller
		// whose stdout is a file or a pipe it is that file or pipe — which is
		// how `testrun > log 2>&1` reaches the fixtures testrun spawns, and how
		// a script's every line lands where the script was pointed. Stdio flows
		// down; nothing else in the table does (the doctrine below). A caller
		// that has CLOSED its own slot hands the child the built-in default.
		//
		// ...UNLESS THIS SPAWN SEATS THE CHILD. Seating a program on a
		// terminal IS the statement about where its bytes go — the tty has
		// been the session's stdio since the modem era — so a seated child's
		// DEFAULTED slots take the built-in console (routed to its seat),
		// not the caller's. Learned from `testrun > log 2>&1`: the winchtest
		// terminal's seated child inherited the log file, printed its size
		// report into it, and the grid the test was polling stayed empty
		// (2026-08-31). An EXPLICIT redirection still wins — a caller that
		// wants a seated child writing elsewhere says so per slot.
		bool defaulted = redir[slot] < 0;
		int want = (int)redir[slot];
		if (defaulted)
		{
			if (p->ttySlave != NULL)
				continue;
			want = slot;
		}

		// WHAT CROSSES THE SPAWN BOUNDARY is what handle_share will share: a
		// child's 0/1/2 are byte streams two tasks can hold — the console
		// tags, pipe ends, open files, TCP connections and the audio
		// stream. Everything else
		// (a directory, a listener, a UDP or ICMP conversation, a thread's
		// join object, a pty master — one holder each by design, and two
		// closers of a master would hang up twice) is refused by the share
		// itself, and the caller gets a clean error instead of a haunted
		// handle. A caller's OWN slot that cannot be shared reads as closed.
		handle_t shared;
		if (p->parent == NULL || !handle_share(p->parent, want, &shared))
		{
			if (defaulted)
				continue;   // the caller closed its own slot: the built-in default
			spawn_unshare_all(p);
			if (ttyPinned)
				handle_unpin(&ttyPin);
			kfree(p);
			return SYSCALL_RESULT_INVALID;   // a bogus handle, or one a child cannot inherit
		}
		p->redirType[slot] = shared.type;
		p->redirObject[slot] = shared.object;   // the child's reference rides with it
	}

	// task_create runs under kKernelPML4 so its disk I/O sees the DMA mappings.
	call_in_kernel_context(spawn_do_create, p);

	long r = p->result;
	if (ttyPinned)
		handle_unpin(&ttyPin);   // the child holds its seat now, or never came to be
	kfree(p);
	// Preserve the post-rewrite size verdict from task creation.
	return (uint64_t)r;
}

// wait(pid, exit_code_out) — block until a child exits, reap it, return its
// pid. pid > 0 waits for that specific child; pid == 0 waits for the FIRST of
// any child to end (os64's own design, not POSIX). Writes the child's exit
// code to *exit_code_out (if non-NULL). Returns the ended pid, or a
// SYSCALL_RESULT_* sentinel (e.g. no matching child exists), or
// OS64_INTERRUPTED when a caught signal ended the wait with nothing collected
// (the child is still the caller's to wait for again). If the child has
// ALREADY exited, returns immediately without sleeping.
static uint64_t syscall_wait(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5)
{
	(void)arg2; (void)arg3; (void)arg4; (void)arg5;

	uint64_t targetPid = arg0;
	int *user_code = (int *)arg1;

	core_local_storage_t *cls = get_core_local_storage();
	task_t *parent = cls ? cls->task : NULL;
	if (parent == NULL)
		return SYSCALL_RESULT_INVALID;

	uint64_t exitCode = 0;
	// task_wait returns the ended child's ID, not a pointer — by the time we
	// are back here the corpse is collected and kworker may bury it any tick.
	uint64_t endedPid = task_wait(parent, targetPid, &exitCode);
	if (endedPid == 0)
		return SYSCALL_RESULT_INVALID;   // no such child
	if (endedPid == TASK_WAIT_INTERRUPTED)
	{
		// The same fork every park takes on the way out (sleep, the console
		// read, the pipes), and it has THREE outcomes, not two: a handler
		// runs on the way back (the usual case); or the park ended for a
		// handled non-death signal whose handler a sibling has since
		// uninstalled — nothing runs, nothing dies, and INTERRUPTED is still
		// the honest answer, because the wait DID end early
		// (current_thread_will_catch answers yes for both); or a terminate is
		// pending that nothing will catch, and the default action is death,
		// here, in the victim's own context.
		if (current_thread_will_catch())
			return (uint64_t)(int64_t)OS64_INTERRUPTED;
		raise_terminating_signal_and_die(parent, NULL);
		__builtin_unreachable();
	}

	if (user_code != NULL)
	{
		int code = (int)exitCode;
		if (!copy_to_user_buffer(user_code, &code, sizeof(code)))
			return SYSCALL_RESULT_BAD_USER_DATA;
	}
	return endedPid;
}

// reap(exit_code_out) — collect ONE finished child without ever blocking.
// Returns that child's task ID, or 0 for "nobody has died", or a
// SYSCALL_RESULT_* sentinel.
//
// A separate syscall rather than a flag on wait(), on purpose: a "wait" that
// does not wait is a name that lies, and this kernel has opinions about those.
// The three-way answer is readdir's, not Unix's — 0 means the perfectly
// ordinary "nothing to collect right now", not an error, so a shell can poll
// it at every prompt without treating the common case as a failure.
//
// This is what makes `&` clean. A shell that reports `[1]+ 57 Done` has to
// COLLECT that status, and collecting IS reaping — so the report and the
// cleanup are one act, and background jobs never pile up as zombies the way
// os32's did (its kshell forked, skipped the waitpid, and never spoke of the
// child again). The shell buries its own dead; kworker never has to care.
static uint64_t syscall_reap(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5)
{
	(void)arg1; (void)arg2; (void)arg3; (void)arg4; (void)arg5;

	int *user_code = (int *)arg0;

	core_local_storage_t *cls = get_core_local_storage();
	task_t *parent = cls ? cls->task : NULL;
	if (parent == NULL)
		return SYSCALL_RESULT_INVALID;

	uint64_t exitCode = 0;
	// Same ID-not-pointer contract as wait: collecting licenses the burial.
	uint64_t endedPid = task_reap_any_dead(parent, &exitCode);
	if (endedPid == 0)
		return 0;   // no finished children — the ordinary answer, not an error

	if (user_code != NULL)
	{
		int code = (int)exitCode;
		if (!copy_to_user_buffer(user_code, &code, sizeof(code)))
			return SYSCALL_RESULT_BAD_USER_DATA;
	}
	return endedPid;
}

// sleep(ms) — park the calling thread for AT LEAST `ms` milliseconds.
//
// The kernel half of this syscall is OLDER THAN THE SYSCALL: the signal
// struct has carried wake-ticks in sigdata[SIGSLEEP] since os32 (2012), and
// processSignals has both halves of the wake — the deadline sweep, and the
// terminate-outranks-the-nap cancel built for Ctrl+C. This handler is just
// the door that lets ring 3 ask for what the kernel already knew how to do.
//
// Units: the ABI speaks TIME (ms); the kernel speaks ticks. The conversion
// lives here, at the boundary, rounding UP against the ACTIVE rate — so a
// kernel rebuilt at 1ms ticks silently improves every existing binary's
// sleep(1) from 10ms to 1ms, and no tick constant ever calcifies into the
// ABI. "At least ms" is the only honest promise: park latency, another
// task's slice, and the signal sweep all land on top of the deadline.
//
// sleep(0) is the documented free yield — not folklore, not an accident.
//
// Interruption: a pending signal the park must end for (signal_park_must_end
// — a terminate, or one a handler will catch) wakes the sleeper (processSignals'
// nap-cancel) and the loop-top check below decides: a terminate nothing
// catches dies on the same rail as an interrupted console read; a caught
// signal answers OS64_INTERRUPTED with the nap abandoned (SIGNALS.md §8: no
// restart, the caller loops if it wanted the whole nap). Otherwise 0.
static uint64_t syscall_sleep(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5)
{
	(void)arg1; (void)arg2; (void)arg3; (void)arg4; (void)arg5;

	uint64_t ms = arg0;

	core_local_storage_t *cls = get_core_local_storage();
	thread_t *self = cls ? cls->currentThread : NULL;
	if (self == NULL)
		return SYSCALL_RESULT_INVALID;

	if (ms == 0)
	{
		// No time requested: the CPU goes back, nothing is parked. Same
		// trigger as syscall_yield — two honest doors onto one scheduler.
		scheduler_trigger(NULL);
		return 0;
	}

	// ms → ticks at the active rate, rounding UP; ms >= 1 guarantees at
	// least one tick without a separate floor. The clamp keeps absurd
	// requests from overflowing the multiply — capped, that's roughly
	// 2.9 billion years at 100 ticks/second, which is close enough to
	// "forever" that nobody will file a bug about the early wake.
	uint64_t ticks;
	if (ms > (UINT64_MAX - 999) / TICKS_PER_SECOND)
		ticks = UINT64_MAX / 2;
	else
		ticks = (ms * TICKS_PER_SECOND + 999) / 1000;

	uint64_t wakeTick = kTicksSinceStart + ticks;

	// Level-triggered like every park in this kernel: check, sleep, re-check.
	// processSignals wakes us for exactly two reasons — the deadline arrived,
	// or a signal is pending that this park must end for (a terminate, or
	// one a handler will catch) — and the loop top distinguishes them.
	for (;;)
	{
		if (signal_park_must_end(self))
		{
			// A CAUGHT signal cuts the nap short instead of ending the
			// program. Returning is what makes delivery possible at all: the
			// handler is armed at the DISPATCHER'S EXIT, so a loop that kept
			// parking would hold the signal forever and never reach it.
			// The nap is not resumed and the remaining time is not slept —
			// SIGNALS.md §8, no restart, no EINTR: an interrupted call says
			// so and the caller decides. os64_sleep answers INTERRUPTED and a
			// program that wanted the whole nap loops.
			// The same question every other park asks, through the same
			// door: current_thread_will_catch answers "yes" when NOTHING
			// TERMINATING is pending, not only when a handler is installed.
			// The difference matters here because the WINCH that got us up
			// is task-wide: a sibling waking for the same broadcast can
			// deliver it first and clear our bit, and a check that asked
			// only "is there a handler for what is pending?" would then
			// find nothing pending, decide nothing will catch it, and die
			// below wearing SIGINT's tag — for a window drag (Codex #32).
			// (The task comes from the THREAD inside that call, which is
			// right: a sleeper is exactly the thread most likely to wake on
			// a different core than it parked on, and cls->task can lag.)
			if (current_thread_will_catch())
				return (uint64_t)(int64_t)OS64_INTERRUPTED;

			// A terminate is pending and nothing will catch it. Ctrl+C (or
			// a ctl write) landed while we napped: die here, in our own
			// context.
			raise_terminating_signal_and_die((task_t *)self->ownerTask, self);
			__builtin_unreachable();
		}

		if (kTicksSinceStart >= wakeTick)
			return 0;

		// Park with the wake deadline in sigdata[SIGSLEEP] — sigaction
		// triggers the scheduler itself, so we genuinely leave the CPU here
		// and resume on the next line when woken.
		signal_raise(SIGSLEEP, wakeTick, self);
	}
}

// ticks(out) — hand ring 3 the monotonic clock: tick count since boot plus
// the ACTIVE tick rate, in one call (os64_ticks_t, abi os64/ticks.h — the
// stopwatch/calendar doctrine lives there). One call because the two numbers
// are only useful together: a count without its rate is a number wearing no
// units. First consumers: top's CPU%, sleep's help printing the live
// scheduler interval, uptime for whoever asks.
static uint64_t syscall_ticks(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5)
{
	(void)arg1; (void)arg2; (void)arg3; (void)arg4; (void)arg5;

	os64_ticks_t *user_out = (os64_ticks_t *)arg0;
	if (user_out == NULL)
		return SYSCALL_RESULT_BAD_USER_DATA;   // the whole point is the struct

	os64_ticks_t t;
	t.ticks = kTicksSinceStart;
	t.per_second = TICKS_PER_SECOND;

	if (!copy_to_user_buffer(user_out, &t, sizeof(t)))
		return SYSCALL_RESULT_BAD_USER_DATA;
	return 0;
}

// micros() — microseconds since boot, in RAX: micros_now() (micros.h),
// which is where the clock and its monotonic rule are written. No pointer
// and no struct, because one number in the unit the caller wants has
// nothing to fill in and nothing to get wrong (ARRIVAL_WAKE.md says why
// this is a new call and not a field on os64_ticks_t: the struct is sized
// by the caller at compile time, and growing it clobbers every binary
// built before the growth).
static uint64_t syscall_micros(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5)
{
	(void)arg0; (void)arg1; (void)arg2; (void)arg3; (void)arg4; (void)arg5;
	return micros_now();
}

// memory(out) — the physical memory picture, one atomic snapshot. free/used/
// largest come from a single walk of the allocator ledger under its lock
// (allocator_memory_snapshot), so they agree with each other; total/usable
// are boot-time memmap constants. `available` is summed HERE, in the kernel,
// so userland never reinvents Linux's wrong-column arithmetic — and
// `reclaimable` is the future page cache's seat at the table, honestly zero
// until one exists. free + used == usable is a LIVE INVARIANT (see
// os64/memory.h for the audit doctrine); the ring-3 fixture asserts it.
static uint64_t syscall_memory(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5)
{
	(void)arg1; (void)arg2; (void)arg3; (void)arg4; (void)arg5;

	os64_memory_t *user_out = (os64_memory_t *)arg0;
	if (user_out == NULL)
		return SYSCALL_RESULT_BAD_USER_DATA;   // the whole point is the struct

	os64_memory_t m;
	m.total  = kTotalMemory;
	m.usable = kAvailableMemory;
	allocator_memory_snapshot(&m.free, &m.used, &m.largest_free_extent);
	m.reclaimable = 0;                    // no page cache yet — the truth
	m.available   = m.free + m.reclaimable;
	m.page_size   = PAGE_SIZE;

	if (!copy_to_user_buffer(user_out, &m, sizeof(m)))
		return SYSCALL_RESULT_BAD_USER_DATA;
	return 0;
}

// printat(x, y, str) — the widget-plane syscall: park a string at an absolute
// character cell on the physical console. See the abi header for the doctrine
// (widget != console write; lives outside the future VT stack). The handler
// is a bounds check, a string copy, and a handoff to print_at(), which brings
// its own guarantees: no cursor motion, no wrap/scroll, clips at the screen
// edge under the renderer lock, and politely declines while the GUI owns the
// framebuffer.
static uint64_t syscall_printat(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5)
{
	(void)arg3; (void)arg4; (void)arg5;

	// One row of a widget, tops. print_at clips at the screen edge anyway, so
	// a bigger buffer would buy nothing but copy time; a "widget" longer than
	// this is console content that took a wrong turn at the API.
	char kernel_buffer[256];

	// Cap the CELL coordinates before print_at multiplies them into pixels:
	// its edge-clip compares px against the framebuffer width AFTER the
	// multiply, so an absurd x could wrap the 32-bit pixel math back onto the
	// screen. No display has 4096 columns; nothing legitimate is lost.
	if (arg0 > 4095 || arg1 > 4095)
		return SYSCALL_RESULT_INVALID;

	if (!copy_user_string((const char *)arg2, kernel_buffer, sizeof(kernel_buffer)))
		return SYSCALL_RESULT_BAD_USER_DATA;

	print_at(&kRenderer, (unsigned int)arg0, (unsigned int)arg1, kernel_buffer);
	return 0;
}

// time(out) — the wall clock's raw truth (see os64/time.h for the doctrine:
// the kernel keeps a counter, the library keeps the calendar). One consistent
// snapshot: epoch and the sub-second phase are advanced by the same timer IRQ,
// so we read epoch / phase / epoch-again and retry if the second rolled in
// between — otherwise a caller could see 12:00:00 paired with the last tick
// of 11:59:59. The loop runs at most twice a second per caller in practice;
// it exists for the once-a-day time a syscall straddles the boundary.
static uint64_t syscall_time(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5)
{
	(void)arg1; (void)arg2; (void)arg3; (void)arg4; (void)arg5;

	os64_time_t *user_out = (os64_time_t *)arg0;
	if (user_out == NULL)
		return SYSCALL_RESULT_BAD_USER_DATA;   // the whole point is the struct

	uint64_t epoch, phase;
	do {
		epoch = kSystemCurrentTime;
		phase = irq0_current_count;
	} while (epoch != kSystemCurrentTime);

	os64_time_t t;
	t.epoch             = (int64_t)epoch;
	t.tz_offset_minutes = kTimeZoneOffsetMinutes;
	t.ticks_into_second = (uint32_t)phase;
	t.ticks_per_second  = (uint32_t)kTicksPerSecond;
	t.reserved          = 0;

	if (!copy_to_user_buffer(user_out, &t, sizeof(t)))
		return SYSCALL_RESULT_BAD_USER_DATA;
	return 0;
}

// set_time(epoch) — adjust only the wall clock. An aligned 64-bit store is
// atomic on x86-64 and serializes cleanly with IRQ0's locked increment. We
// preserve the current sub-second phase: the date utility accepts whole
// seconds, and retaining phase avoids racing IRQ0 over a second shared word.
// Uptime and every duration remain on kTicksSinceStart and cannot jump.
static uint64_t syscall_set_time(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5)
{
	(void)arg1; (void)arg2; (void)arg3; (void)arg4; (void)arg5;

	__atomic_store_n(&kSystemCurrentTime, arg0, __ATOMIC_SEQ_CST);
	return 0;
}

// setenv(key, value|NULL) — mutate the calling task's environment (the abi
// header has the doctrine: same physical page the task reads, children
// snapshot at spawn). arg1 deliberately isn't in the dispatcher's pointer
// mask — NULL is a legal value meaning "unset", so the range check happens
// here, inside copy_user_string, only when a value is actually present.
static uint64_t syscall_setenv(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5)
{
	(void)arg2; (void)arg3; (void)arg4; (void)arg5;

	core_local_storage_t *cls = get_core_local_storage();
	task_t *task = cls ? cls->task : NULL;
	if (task == NULL || task->env == NULL)
		return SYSCALL_RESULT_INVALID;

	// A key is a NAME, not a novel; a value has to fit the block anyway
	// (one page minus header), so these bounds reject only the absurd.
	char key[128];
	char val[2048];

	if (!copy_user_string((const char *)arg0, key, sizeof(key)))
		return SYSCALL_RESULT_BAD_USER_DATA;
	if (key[0] == '\0')
		return SYSCALL_RESULT_INVALID;      // the empty key names nothing

	if (arg1 == 0)
	{
		uint64_t irq = spinlock_acquire_irqsave(&kTaskEnvLock);
		bool ok = env_unset(task->env, key);
		spinlock_release_irqrestore(&kTaskEnvLock, irq);
		return ok ? 0 : SYSCALL_RESULT_INVALID;
	}

	if (!copy_user_string((const char *)arg1, val, sizeof(val)))
		return SYSCALL_RESULT_BAD_USER_DATA;

	// The whole mutate path holds kTaskEnvLock: growth SWAPS task->env for a
	// bigger block, and env_inherit (a sibling thread spawning) must never
	// memcpy a block that's being freed under it.
	uint64_t irq = spinlock_acquire_irqsave(&kTaskEnvLock);
	bool ok = env_set(task->env, key, val);
	if (!ok)
	{
		// Full block. GROW AND RETRY (2026-08-14): double the block, capped at
		// the fixed-VA window task.h reserves for it — the same window
		// task_setup_entry maps below TASK_EXIT_TRAMPOLINE_VIRT. At the 64KB
		// ceiling env_grow returns NULL and the refusal below is honest AND
		// final, which is what SYSCALL_RESULT_INVALID meant here all along.
		envpage_t *bigger = env_grow(task->env, TASK_ENV_MAX_BYTES / PAGE_SIZE);
		if (bigger != NULL)
		{
			// Swap the task's read-only window over the new block. Only tasks
			// that run an ELF image have the window mapped (task_setup_entry);
			// probe rather than guess. The window's VA never changes, so
			// userland pointers into the environment stay valid as ADDRESSES —
			// content shifting under them is the documented setenv semantic
			// (proc.h: a set invalidates prior getenv/env_next results).
			envpage_t *old = task->env;
			if (task->pml4v != NULL)
			{
				uintptr_t mapped = paging_walk_paging_table((pt_entry_t *)task->pml4v, TASK_ENV_VIRT);
				if (mapped != 0 && mapped != 0xbadbadba)
				{
					// Unmap the OLD page count, map the NEW one — both fit the
					// 2MB page table the argv blob already forced into being,
					// so no table allocation happens under this lock.
					paging_unmap_pages((pt_entry_t *)task->pml4v, TASK_ENV_VIRT,
					                   (size_t)old->page_count * PAGE_SIZE);
					paging_map_pages((pt_entry_t *)task->pml4v, TASK_ENV_VIRT,
					                 (uintptr_t)bigger - kHHDMOffset,
					                 bigger->page_count, PAGE_PRESENT | PAGE_USER);
				}
			}
			task->env = bigger;
			// Freeing the old block rides the HHDM-unmap TLB shootdown, which
			// also flushes any sibling core's stale window translation. The
			// beat between remap and shootdown is benign: a stale entry still
			// points at the old block, whose bytes are an intact snapshot
			// until this kfree.
			kfree(old);
			ok = env_set(task->env, key, val);
		}
	}
	spinlock_release_irqrestore(&kTaskEnvLock, irq);

	// A false here now means the 64KB ceiling itself (or OOM) — surface it.
	return ok ? 0 : SYSCALL_RESULT_INVALID;
}

// klog_read(entries, max) — hand kernel log entries to a userland log
// daemon, oldest-first across every core. Returns the count taken; 0 means
// "nothing right now", which is an ordinary answer, not an error.
//
// This is the mechanism half of the logging split: the kernel keeps the
// rings and the merge order (both need locks and cross-core knowledge no
// program should have), and userland decides where the bytes live. The
// call also CLAIMS the log — see klog_dequeue and os64/klog.h for the
// heartbeat that makes the claim safe to lose.
#define KLOG_READ_MAX_BATCH 64
static uint64_t syscall_klog_read(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5)
{
	(void)arg2; (void)arg3; (void)arg4; (void)arg5;

	uint32_t want = (uint32_t)arg1;
	if (want == 0)
		return 0;
	// Bound the batch: the singleton staging buffers below are sized for
	// KLOG_READ_MAX_BATCH, and an unbounded `max` from ring 3 would run
	// straight off their end.
	if (want > KLOG_READ_MAX_BATCH)
		want = KLOG_READ_MAX_BATCH;

	// ONE reader at a time. Reading consumes entries, so a second daemon
	// wouldn't duplicate the log, it would deal it out — two files, each a
	// random half. Refuse the latecomer loudly instead (it should print and
	// exit); the claim lapses by heartbeat if the holder dies, so this can
	// never wedge logging behind a corpse.
	core_local_storage_t *ccls = get_core_local_storage();
	task_t *ctask = ccls ? ccls->task : NULL;
	if (ctask == NULL)
		return SYSCALL_RESULT_INVALID;
	if (!klog_sink_try_claim(ctask->taskID))
	{
		printd(DEBUG_SYSCALL, "klog_read: task %s (%lu) refused — the log sink is claimed by a live reader\n",
		       ctask->exename, ctask->taskID);
		return SYSCALL_RESULT_INVALID;
	}

	// Dequeue into KERNEL memory first, then copy out in one hop. Same
	// discipline as every other read: klog_dequeue runs under the log
	// work-lock, and touching user pages there could demand-page while
	// holding it.
	//
	// SINGLETON staging buffers (2026-08-04, the paging-pool exhaustion
	// hunt): this used to kmalloc/kfree BOTH arrays on EVERY call — and the
	// draining daemon calls this in a tight loop, so under a DEBUG_SCHEDULER
	// soak that was ~100 multi-page allocations a second feeding the
	// allocator's address march (see the pool-sizing comment in paging.c).
	// The exclusivity claim above is what makes a bare static safe: the CAS
	// guarantees ONE reader at a time, ever, so these buffers have exactly
	// one user by construction. Allocated once at max-batch size, kept for
	// the life of the system — a daemon's working set, not a leak.
	static log_entry_t *klogStaged = NULL;
	static os64_logent_t *klogOut = NULL;
	// Each buffer's init stands alone, and the refusal re-checks BOTH: a
	// first call that wins one kmalloc and loses the other to OOM must not
	// strand the loser NULL forever behind its partner's success (the retry
	// path below would otherwise skip init and write through NULL).
	if (klogStaged == NULL)
		klogStaged = kmalloc(KLOG_READ_MAX_BATCH * sizeof(log_entry_t));
	if (klogOut == NULL)
		klogOut = kmalloc(KLOG_READ_MAX_BATCH * sizeof(os64_logent_t));
	if (klogStaged == NULL || klogOut == NULL)
		return SYSCALL_RESULT_INVALID;
	log_entry_t *staged = klogStaged;

	uint32_t got = klog_dequeue(staged, want);
	if (got == 0)
	{
		// Shutdown's retire handshake (log.h): only an EMPTY poll may carry
		// the farewell — every logged byte has already been handed over, so
		// never-drop-a-byte holds to the end. Release the claim HERE, not in
		// some later cleanup: shutdown_system is watching it to know the
		// daemon has been told.
		if (kKlogRetireRequested)
		{
			klog_sink_release();
			return (uint64_t)OS64_KLOG_RETIRED;
		}
		return 0;   // nothing waiting — the daemon sleeps and asks again
	}

	// Translate to the ABI struct. The kernel's log_entry_t carries a TSC
	// and internal padding that userland has no business depending on;
	// this loop is the boundary where the internal shape stops mattering.
	os64_logent_t *out = klogOut;
	for (uint32_t i = 0; i < got; i++)
	{
		out[i].ticks     = staged[i].ticks;
		out[i].threadID  = staged[i].threadID;
		out[i].core      = staged[i].core_id;
		out[i].level     = staged[i].log_level;
		out[i].category  = staged[i].category;
		out[i].continued = staged[i].continued ? 1 : 0;
		out[i].reserved[0] = out[i].reserved[1] = out[i].reserved[2] = 0;
		memcpy(out[i].message, staged[i].message, OS64_LOG_MESSAGE_MAX);
		out[i].message[OS64_LOG_MESSAGE_MAX - 1] = '\0';
	}

	bool ok = copy_to_user_buffer((void *)arg0, out, got * sizeof(os64_logent_t));
	return ok ? (uint64_t)got : SYSCALL_RESULT_BAD_USER_DATA;
}

// thread(entry, arg, exit_stub, name, stack_bytes) — os64's first ring-3
// threads.
//
// Everything the new thread needs already existed: createThread gives it
// its own guarded user and kernel stacks at unique task-local addresses,
// and the scheduler has always scheduled THREADS. All that was missing
// was a way to ask. See os64/syscall_numbers.h for the API argument and
// thread_join.h for why the handle points at a join object. `name` (arg3)
// is os64/thread_name.h's, NULL for unnamed. `stack_bytes` (arg4) is the
// ring-3 stack's size: 0 for THREAD_USER_STACK_SIZE, or from that up to
// THREAD_USER_STACK_MAX, which the thread gets exactly (rounded up to a
// page) or no thread is made (WORKERS.md § The thread's stack).
static uint64_t syscall_thread(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5)
{
	(void)arg5;

	core_local_storage_t *cls = get_core_local_storage();
	task_t *task = cls ? cls->task : NULL;
	if (task == NULL)
		return SYSCALL_RESULT_INVALID;

	// A null entry or exit stub is a caller bug, not a thread.
	if (arg0 == 0 || arg2 == 0)
	{
		printd(DEBUG_THREAD, "syscall_thread: %s passed entry=0x%lx exit_stub=0x%lx — refused\n",
		       task->exename, arg0, arg2);
		return SYSCALL_RESULT_INVALID;
	}
	// Both must live in the caller's own (lower-half) address space, below
	// USER_CANONICAL_MAX. A ring-3 thread that starts executing in the
	// kernel's half is the whole reason ring 3 exists — and a NON-CANONICAL
	// entry is worse than refused by the hardware: IRETQ checks the new RIP
	// before it leaves ring 0, so the #GP would be the kernel's, a panic.
	// (QEMU's TCG does not model that check; there the thread dies in ring
	// 3 instead, so a QEMU boot surviving this proves nothing.)
	// (A bad exit stub would only fault the program, at its `ret`; it is the
	// same bound.)
	if (arg0 >= USER_CANONICAL_MAX || arg2 >= USER_CANONICAL_MAX)
	{
		printd(DEBUG_THREAD, "syscall_thread: %s passed a non-user address (entry=0x%lx stub=0x%lx) — refused\n",
		       task->exename, arg0, arg2);
		return SYSCALL_RESULT_BAD_USER_DATA;
	}

	// THE STACK'S SIZE, a rule like the name's, so it is refused before
	// anything is made. A caller sizes what it runs on the thread by what it
	// asked, so a size outside the rule is refused rather than given the
	// default: a thread with less stack than its caller believes is a guard
	// fault far from the cause.
	if (arg4 != 0 && (arg4 < THREAD_USER_STACK_SIZE || arg4 > THREAD_USER_STACK_MAX))
	{
		printd(DEBUG_THREAD, "syscall_thread: %s asked for a %lu-byte stack, outside %u..%u — refused\n",
		       task->exename, arg4, THREAD_USER_STACK_SIZE, THREAD_USER_STACK_MAX);
		return SYSCALL_RESULT_INVALID;
	}

	// THE NAME, before anything is made, so a refusal leaves nothing behind:
	// no park, no handle, no thread. It is copied once into the kernel and
	// checked there, so what is checked is what the thread keeps whatever
	// ring 3 does to its buffer meanwhile. The length scan only tells "too
	// long" (INVALID, a rule) from "cannot be read" (BAD_USER_DATA); the
	// copy checks its own terminator, because the buffer may change between
	// them.
	char name[OS64_THREAD_NAME_MAX];
	name[0] = '\0';
	if (arg3 != 0)
	{
		size_t len = 0;
		int scan = user_string_length((const char *)arg3, sizeof(name), &len);
		if (scan == 0)
		{
			printd(DEBUG_THREAD, "syscall_thread: %s passed a name with no end within %u bytes — refused\n",
			       task->exename, (unsigned)sizeof(name));
			return SYSCALL_RESULT_INVALID;
		}
		if (scan < 0 || !copy_user_string((const char *)arg3, name, sizeof(name)))
		{
			printd(DEBUG_THREAD, "syscall_thread: %s passed a name it cannot read — refused\n", task->exename);
			return SYSCALL_RESULT_BAD_USER_DATA;
		}
		if (!os64_thread_name_valid(name))
		{
			printd(DEBUG_THREAD, "syscall_thread: %s passed a name with a byte outside printable ASCII — refused\n",
			       task->exename);
			return SYSCALL_RESULT_INVALID;
		}
	}

	// THE REAP'S BACKLOG (THREAD_STACKS.md § The reap). Each ended thread
	// keeps its stacks until kworker releases them; a task that ends threads
	// faster than that would hold an ever larger pile. So while more than
	// THREAD_REAP_BACKLOG of this task's threads wait, it parks a tick at a
	// time instead of making another, for THREAD_REAP_PARK_MOST_US at most:
	// a thread's creation never hangs on a daemon, so past that it proceeds.
	// It waits for kworker rather than releasing them itself: the release
	// waits for every CPU to flush, and a syscall runs with interrupts off,
	// where that wait could deadlock (tlb_shootdown_wait). A signal ends the
	// wait as it ends a sleep.
	thread_t *self = cls->currentThread;
	uint64_t parked_since = 0;
	bool proceeded = false;
	while (__atomic_load_n(&task->reaps.pending, __ATOMIC_RELAXED) > THREAD_REAP_BACKLOG)
	{
		if (parked_since == 0)
			parked_since = micros_now();
		else if (micros_now() - parked_since >= THREAD_REAP_PARK_MOST_US)
		{
			proceeded = true;
			break;
		}
		if (signal_park_must_end(self))
		{
			thread_reap_note_park(micros_now() - parked_since, false);
			if (current_thread_will_catch())
				return (uint64_t)(int64_t)OS64_INTERRUPTED;
			raise_terminating_signal_and_die(task, self);
			__builtin_unreachable();
		}
		signal_raise(SIGSLEEP, kTicksSinceStart + 1, self);
	}
	if (parked_since != 0)
		thread_reap_note_park(micros_now() - parked_since, proceeded);

	// THE HANDLE BEFORE THE THREAD: thread_join_create submits the thread to
	// the scheduler, so a handle asked for afterwards could be refused with
	// the thread already running, and a caller told "no thread" would have
	// one. Reserved first, a refusal creates nothing; a create that fails
	// gives the reservation back; an error from this call means no thread.
	int h = handle_reserve(task);
	if (h < 0)
	{
		printd(DEBUG_THREAD, "syscall_thread: %s out of handles; no thread made\n", task->exename);
		return SYSCALL_RESULT_INVALID;
	}
	thread_join_t *j = thread_join_create(task, arg0, arg1, arg2, name[0] ? name : NULL, arg4);
	if (j == NULL)
	{
		(void)handle_cancel_reserved(task, h);
		return SYSCALL_RESULT_INVALID;
	}
	if (!handle_commit_reserved(task, h, HANDLE_THREAD, j))
	{
		// Cannot happen: commit refuses only a slot that is not this call's
		// reservation (handle.h), and nothing but this call writes it — a
		// close never writes a reserved slot, and teardown's sweep passes
		// it by. Were it ever to, the thread already runs: detached, with
		// no handle to answer for it.
		thread_join_close(j);
		return SYSCALL_RESULT_INVALID;
	}

	printd(DEBUG_THREAD, "syscall_thread: %s got handle %d for thread 0x%08lx\n",
	       task->exename, h, j->threadID);
	return (uint64_t)h;
}

// thread_exit(retval) — end THIS thread, leaving the task alive.
static uint64_t syscall_thread_exit(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5)
{
	(void)arg1; (void)arg2; (void)arg3; (void)arg4; (void)arg5;

	core_local_storage_t *cls = get_core_local_storage();
	thread_t *self = cls ? cls->currentThread : NULL;
	task_t *task = cls ? cls->task : NULL;
	if (self == NULL || task == NULL)
		return SYSCALL_RESULT_INVALID;

	printd(DEBUG_THREAD, "syscall_thread_exit: thread 0x%08lx of %s exiting with %ld\n",
	       self->threadID, task->exename, (int64_t)arg0);

	// The planes this thread created leave with it (os64/gui.h § Planes).
	// Here, first: syscall context, no spinlock held, the thread still
	// RUNNING and wakeable, so kGuiLock is taken as any GUI call takes it.
	// A thread's entry returning reaches this call through libos64's exit
	// stub; a thread ending any other way ends its task, whose death takes
	// every plane (gui_task_destroy_windows).
	gui_thread_planes_exit(self);

	// Publish the answer and drop the thread's reference BEFORE leaving the
	// run queue: after the state change below this thread never executes
	// another instruction, so anything left undone stays undone forever.
	thread_join_finish(self->threadID, (int64_t)arg0);

	// MARK, don't move. The scheduler takes the current thread off the CPU
	// itself and, seeing `exited`, files it under ZOMBIE (scheduler.c's
	// take-off-CPU branch). Doing the queue surgery here instead removed
	// this thread from qRunning BEFORE the scheduler went looking for it,
	// and it panicked: "Can't find thread with id 63 in running queue".
	// The thread that is currently executing must still BE in the running
	// queue when the scheduler takes over — that is how it finds itself.
	self->retVal = (uint64_t)arg0;
	// Its stacks are released while its task lives: the pass that files it
	// hands it to the reap (thread_reap.h). Set before `exited`, which is
	// what sends it there.
	self->reapOnExit = true;
	self->exited = true;

	// Off the run queue and never coming back: hand the core to someone
	// else. scheduler_trigger does not return for a thread in this state.
	scheduler_trigger(NULL);
	while (1)
		__asm__ volatile("hlt");   // unreachable; the scheduler owns us now
}

// sync(handle) — make what a program has written VISIBLE and durable.
// See the ABI header for why this is its own verb rather than something
// write() does implicitly: syncing on every write would tax every file
// writer in the system to serve the one program that actually needs its
// bytes readable by others while it still holds the file open.
static uint64_t syscall_sync(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5)
{
	(void)arg1; (void)arg2; (void)arg3; (void)arg4; (void)arg5;

	core_local_storage_t *cls = get_core_local_storage();
	task_t *task = cls ? cls->task : NULL;
	if (task == NULL)
		return SYSCALL_RESULT_INVALID;

	// Pinned (handle.c § The pin) across the kernel-context flush.
	handle_t pinned;
	if (!handle_pin(task, (int)(int64_t)arg0, &pinned))
		return SYSCALL_RESULT_INVALID;
	if (pinned.type != HANDLE_FILE)
	{
		handle_unpin(&pinned);
		return SYSCALL_RESULT_INVALID;   // pipes and consoles have nothing to commit
	}

	// Runs under kKernelPML4 like every other filesystem operation — the
	// FAT layer's DMA mappings live there.
	long rc = -1;
	file_io_params_t *fp = kmalloc(sizeof(*fp));
	if (fp != NULL)
	{
		fp->file = (vfs_file_t *)pinned.object;
		fp->buf = NULL;
		fp->len = 0;
		fp->result = -1;
		call_in_kernel_context(file_do_sync, fp);
		rc = fp->result;
		kfree(fp);
	}
	handle_unpin(&pinned);
	return (rc < 0) ? SYSCALL_RESULT_INVALID : 0;
}

// SYSCALL_SYNC_ALL — sync(1)'s engine. Takes nothing, syncs every open file
// on every mount via the VFS registry, returns the count synced (0 is an
// honest answer on an idle system). Same kernel-context recipe as the
// per-handle sync above, for the same reason: the FAT layer's DMA mappings
// live under kKernelPML4.
static uint64_t syscall_sync_all(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5)
{
	(void)arg0; (void)arg1; (void)arg2; (void)arg3; (void)arg4; (void)arg5;

	core_local_storage_t *cls = get_core_local_storage();
	task_t *task = cls ? cls->task : NULL;
	if (task == NULL)
		return SYSCALL_RESULT_INVALID;

	file_io_params_t *fp = kmalloc(sizeof(*fp));
	if (fp == NULL)
		return SYSCALL_RESULT_INVALID;
	fp->file = NULL;
	fp->buf = NULL;
	fp->len = 0;
	fp->result = -1;
	call_in_kernel_context(file_do_sync_all, fp);

	long rc = fp->result;
	kfree(fp);
	return (rc < 0) ? SYSCALL_RESULT_INVALID : (uint64_t)rc;
}

// shutdown(8)'s engine — the contract and lineage live in syscall_numbers.h,
// the ordered descent lives in shutdown.c. No arguments to validate, no
// return to marshal: this call ends with the power, not with sysret.
static uint64_t syscall_shutdown(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5)
{
	(void)arg1; (void)arg2; (void)arg3; (void)arg4; (void)arg5;

	// arg0 picks the door: 0 = power off, 1 = reboot. Anything else is
	// REFUSED rather than guessed — an unknown mode on a call that never
	// returns is the worst possible moment to be charitable about input.
	if (arg0 != OS64_SHUTDOWN_POWEROFF && arg0 != OS64_SHUTDOWN_REBOOT)
		return SYSCALL_RESULT_INVALID;

	shutdown_system((os64_shutdown_mode_t)arg0);
}

// taskid() — contract and lineage in syscall_numbers.h (including why it is
// no longer spelled getpid). The caller IS the current task, so the answer is
// sitting in CLS; the only care taken is the same no-task guard every
// introspective path carries (a ring-3 caller always has a task, but this
// handler must not be the one place that assumes it). Cannot fail: an
// identity crisis is not an errno.
static uint64_t syscall_taskid(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5)
{
	(void)arg0; (void)arg1; (void)arg2; (void)arg3; (void)arg4; (void)arg5;
	core_local_storage_t *cls = get_core_local_storage();
	return (cls != NULL && cls->task != NULL) ? cls->task->taskID : 0;
}

// tty_handle() — "a handle on MY terminal, whatever handle 0 became."
//
// The pagers' door (full contract at SYSCALL_TTY_HANDLE in the ABI header).
// `ps | less` needs its DOCUMENT from the pipe on handle 0 and its KEYS from
// the terminal; redirection can only point one slot at one thing, so the
// terminal needs a second name. Unix spells that name /dev/tty; os64 spells
// it as a verb until a devfs exists to make the name honest.
//
// Sibling of taskid above, and the resemblance is the point: both answer a
// question about the CALLER, take no arguments, and cannot fail for any
// reason except the handle table being full. There is no tty to look up here
// — a HANDLE_CONSOLE_IN carries no object, and the read path resolves
// task_tty(caller) at every read (console.c). That late binding is what makes
// one tag serve a VT and a pty slave alike: the handle means "my terminal",
// so a pager inside a terminal WINDOW reads the slave without one line of
// special case. Minting a second reference is therefore just handle_alloc();
// the hard part was true before this call existed.
//
// Not exclusive, and deliberately so: the caller now shares one input ring
// with whoever else holds a console handle on the same terminal. That is the
// same ring handle 0 has always read, and the same competition `cat | cat`
// could already arrange — the doorway is new, the room is not.
static uint64_t syscall_tty_handle(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5)
{
	(void)arg0; (void)arg1; (void)arg2; (void)arg3; (void)arg4; (void)arg5;

	core_local_storage_t *cls = get_core_local_storage();
	task_t *task = cls ? cls->task : NULL;
	if (task == NULL)
		return SYSCALL_RESULT_INVALID;

	// handle_alloc starts its search at slot 3, so this can never land on a
	// standard stream and silently redirect the caller's own stdin.
	int h = handle_alloc(task, HANDLE_CONSOLE_IN, NULL);
	if (h < 0)
		return SYSCALL_RESULT_INVALID;   // table full — the only failure there is

	printd(DEBUG_SYSCALL, "tty_handle: task %s got handle %d on its terminal\n",
	       task->exename, h);   // not named: naming a pty means holding it (tty.h)
	return (uint64_t)h;
}

// conf_resolve — where is the config file called <name>? Contract in
// abi/include/os64/syscall_numbers.h; the walk itself is conf.c's.
//
// The kernel does the walking because a ladder every reader obeys must be
// parsed by exactly one thing, and because the walker being the resolver is
// what lets /sys/conf report which file each reader actually took without a
// second channel for saying so.
//
// conf_find takes the kernel-context trampoline for its probe, so this
// handler needs no CR3 arrangement of its own — the SYSCALL_DEFINE row asks
// for none.
static uint64_t syscall_conf_resolve(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5)
{
	(void)arg5;

	const char *user_name = (const char *)arg0;
	char       *user_out  = (char *)arg1;
	size_t      cap       = (size_t)arg2;
	size_t      from      = (size_t)arg3;
	bool        any       = (arg4 != 0);   // don't probe — just build the path

	core_local_storage_t *cls = get_core_local_storage();
	task_t *task = cls ? cls->task : NULL;
	if (task == NULL)
		return SYSCALL_RESULT_INVALID;
	if (user_out == NULL || cap == 0)
		return SYSCALL_RESULT_BAD_USER_DATA;

	char name[CONF_NAME_MAX];
	if (!copy_user_string(user_name, name, sizeof(name)))
		return SYSCALL_RESULT_BAD_USER_DATA;

	char found[CONF_PATH_MAX];
	int matched;
	if (any) {
		// "Where WOULD this go?" — the writer's question. No probe, because
		// the file it is about to create does not exist yet by definition.
		if (!conf_path_at(from, name, found, sizeof(found)))
			return SYSCALL_RESULT_INVALID;
		matched = (int)from;
	} else {
		matched = conf_find_from(name, from, found, sizeof(found));
		if (matched < 0)
			return SYSCALL_RESULT_INVALID;   // nowhere left — caller uses its defaults
	}

	// Refuse rather than truncate. A HALF path is worse than no path: it
	// opens nothing, or — far worse on a system with a curated tree — opens
	// something else. The caller sized the buffer; tell it the size was wrong.
	size_t len = 0;
	while (found[len] != '\0')
		len++;
	if (len + 1 > cap)
		return SYSCALL_RESULT_BAD_USER_DATA;

	if (!copy_to_user_buffer(user_out, found, len + 1))
		return SYSCALL_RESULT_BAD_USER_DATA;

	printd(DEBUG_SYSCALL, "conf_resolve: task %s: '%s' -> '%s' (ladder %d)\n",
	       task->exename, name, found, matched);
	// The MATCHED INDEX PLUS ONE, so success is always >= 1 and can never be
	// confused with SYSCALL_RESULT_INVALID (all ones). Hand it straight back
	// as the next call's `from` to walk to the following copy — which is how
	// the resolver reads every hosts file instead of only the first.
	return (uint64_t)(matched + 1);
}

// heap_report(ptr) — "my heap's report card lives here."
//
// The kernel does nothing with the address but REMEMBER it. Nobody reads it
// until somebody opens /proc/<id>/heap, and that reader (procfs.c) walks this
// task's own page tables to get at it — never a bare dereference, because a
// user VA means nothing under any other CR3 and means something WRONG under
// the vestigial low identity window (the bug that once made husk's cmdline
// report "/idle7"; see proc_add_task_string's comment for the whole story).
//
// The dispatcher has already range-checked arg0 as a user pointer (mask 0x01),
// so all that remains is the alignment the struct's uint64 fields require.
static uint64_t syscall_heap_report(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5)
{
	(void)arg1; (void)arg2; (void)arg3; (void)arg4; (void)arg5;

	core_local_storage_t *cls = get_core_local_storage();
	task_t *task = cls ? cls->task : NULL;

	if (task == NULL)
		return SYSCALL_RESULT_INVALID;

	if ((arg0 & 0x7) != 0)
		return SYSCALL_RESULT_INVALID;   // an 8-aligned struct, or nothing

	task->heapReportVirt = (uintptr_t)arg0;

	printd(DEBUG_SYSCALL, "heap_report: task %s publishes its heap report at 0x%016lx\n",
	       task->exename, (uint64_t)arg0);
	return 0;
}

// ── The GUI rows (16-21) — GRAPHICS.md's userland boundary, step 2 ──────────
// Thin translation shims, deliberately: copy what crosses the ring boundary,
// then call the SAME gui_client.h functions the kernel's own clients
// (guicomp, the console, the demos) call directly — ownership checks,
// locking, and every piece of real logic live there, written once. Handlers
// run under the caller's CR3 like every row in this table
// (needs_cr3_switch=false): GUI state is upper-half and visible from any
// address space, and the user pointers being copied are lower-half and
// visible only from THIS one.

static uint64_t syscall_gui_window_create(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5)
{
	// arg0 = title (mask 0x01), arg1/arg2 = x/y (signed), arg3/arg4 = w/h,
	// arg5 = flags. A title longer than the window's own field is REFUSED,
	// not truncated — the same convention every string crossing this
	// boundary follows (a silently shortened name "succeeded" and didn't).
	char title[GUI_WINDOW_TITLE_MAX];
	if (!copy_user_string((const char *)arg0, title, sizeof(title)))
		return (uint64_t)GUI_ERR_BAD_ARGS;

	return (uint64_t)gui_window_create(title, (int32_t)arg1, (int32_t)arg2,
	                                   (uint32_t)arg3, (uint32_t)arg4, arg5);
}

static uint64_t syscall_gui_window_destroy(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5)
{
	(void)arg1; (void)arg2; (void)arg3; (void)arg4; (void)arg5;
	return (uint64_t)gui_window_destroy((int64_t)arg0);
}

// arg0 = handle, arg1 = title, arg2 = flags. The title is copied exactly as
// create copies its own — the same helper into the same capacity, so a title
// create would refuse is refused here — and the copy happens BEFORE
// gui_window_set_title takes kGuiLock, which is never held across a read of
// user memory.
//
// arg1 is OUT of the dispatcher's pointer mask, unlike create's: the mask's
// refusal is SYSCALL_RESULT_BAD_USER_DATA, which is -2, and -2 in this
// call's vocabulary is NO_RESOURCES. copy_user_string refuses a kernel-half
// address itself (validate_and_copy_user_data), so leaving the mask off
// refuses the same pointers and answers every one of them BAD_ARGS.
static uint64_t syscall_gui_window_set_title(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5)
{
	(void)arg3; (void)arg4; (void)arg5;
	char title[GUI_WINDOW_TITLE_MAX];
	if (!copy_user_string((const char *)arg1, title, sizeof(title)))
		return (uint64_t)GUI_ERR_BAD_ARGS;
	return (uint64_t)gui_window_set_title((int64_t)arg0, title, arg2);
}

static uint64_t syscall_gui_window_get_surface(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5)
{
	(void)arg2; (void)arg3; (void)arg4; (void)arg5;
	if (arg1 == 0)
		return (uint64_t)GUI_ERR_BAD_ARGS;

	surface_t s;
	int64_t rc = gui_window_get_surface((int64_t)arg0, &s);
	if (rc != 0)
		return (uint64_t)rc;

	// The surface pivot delivered: gui_window_get_surface answers per
	// window flavor, and for a ring-3 caller's (task-backed) window that
	// is the TASK's own VA for the canvas — a pointer it can finally draw
	// through. (This is where a NULL stood between steps 2 and 3.)
	if (!copy_to_user_buffer((void *)arg1, &s, sizeof(s)))
		return (uint64_t)GUI_ERR_BAD_ARGS;
	return 0;
}

// signal_handler — install a handler for a signal, answer with the previous.
// Contract in abi/include/os64/syscall_numbers.h; the argument for putting the table
// on the TASK is SIGNALS.md §2.
//
// AN INSTALLED HANDLER NOW ACTUALLY RUNS. This comment used to say
// "REGISTRATION ONLY. Nothing is delivered to ring 3 until the frame-and-
// trampoline half lands (step 3)" — which was true when the call shipped and
// false by the end of the same arc. Delivery arrived in three places:
// signal_deliver_pending (§5, the dispatcher exit rewrites where a syscall
// returns), signal_deliver_to_regs (§10, the scheduler catches a thread that
// makes no syscalls at all), and signal_deliver_segv (§9, a caught SIGSEGV
// resumes into its handler from the fault frame).
//
// The promise the old note made was kept, which is why it is worth recording
// rather than just deleting: a program written against registration-only —
// where an installed handler meant no more than "do not apply the default
// action" — did not have to change one line when delivery landed underneath
// it. The interface never moved.
static uint64_t syscall_signal_handler(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5)
{
	(void)arg2; (void)arg3; (void)arg4; (void)arg5;

	// The task comes from the THREAD (the arc's rule, and this is a DECISION
	// site — it writes a handler table; installing into cls->task during the
	// old staleness window would have armed the wrong program).
	core_local_storage_t *cls = get_core_local_storage();
	thread_t *thread = cls ? cls->currentThread : NULL;
	task_t *task = thread ? (task_t *)thread->ownerTask : NULL;
	if (task == NULL)
		return (uint64_t)(int64_t)OS64_SIG_ERR_BAD_SIGNAL;

	int signo = (int)(int64_t)arg0;
	void *handler = (void *)arg1;

	// MEMBERSHIP, not a range (Codex #29 rd13). "In range" accepted the gaps in
	// the numbering AND the scheduler's own markers at 24-27 — so a handler
	// could be registered on SIGSLEEP, which the scheduler raises through the
	// same sigind set delivery scans. signals.c's signal_is_known has the full
	// account of what that let a program do to its own sleep state.
	//
	// The two refusals stay distinct because they are not the same sentence:
	// BAD_SIGNAL is "no such signal" (so 3 and 25 land here), UNCATCHABLE is
	// "SIGKILL, and you may not". A caller handed the wrong one goes looking in
	// the wrong place.
	if (!signal_is_known((signals)signo))
		return (uint64_t)(int64_t)OS64_SIG_ERR_BAD_SIGNAL;
	if (!signal_is_catchable((signals)signo))
		return (uint64_t)(int64_t)OS64_SIG_ERR_UNCATCHABLE;

	// A handler must be an address ring 3 could actually execute. The kernel
	// is about to point a thread's RIP at this, so a higher-half value would
	// have the CPU attempt kernel text at CPL 3 — it faults harmlessly, but
	// refusing it here names the mistake instead of turning it into a
	// segfault three steps later. NULL is the exception: it means "default".
	//
	// The ceiling is USER_CANONICAL_MAX, NOT TASK_HEAP_END (Codex #29 rd5):
	// the whole userland is dynamically linked, so a handler is very often a
	// function in libos64.so, whose text lives in the shared-library window
	// (TASK_SHLIB_VIRT_BASE = 0x7F00...) — ABOVE the heap ceiling but still a
	// perfectly valid, executable ring-3 address. Rejecting at TASK_HEAP_END
	// refused every library-supplied handler. The real boundary is user space
	// vs. the kernel's upper half, which is exactly USER_CANONICAL_MAX. (A
	// canonical-but-unmapped or non-executable address still slips through
	// here — it faults in ring 3 as the program's own segfault, which the
	// program can now even catch.)
	if (handler != NULL && (uint64_t)handler >= USER_CANONICAL_MAX)
		return (uint64_t)(int64_t)OS64_SIG_ERR_BAD_HANDLER;

	void *previous = signal_set_handler(task, (signals)signo, handler);
	return (uint64_t)previous;
}

// sigreturn — resume what a handler interrupted. A program never calls this
// deliberately; the stub at TASK_SIGRETURN_VIRT does, when the handler `ret`s.
//
// THIS IS THE MOST ATTACKABLE CALL IN THE SIGNAL PATH, because it is a
// "restore register state" primitive reached from ring 3. So the frame is
// VALIDATED, never trusted:
//
//   - it must carry the kernel's magic (the cheap catch for an honest bug);
//   - a handler for that signal must actually be running (sigmask), which is
//     what stops a program calling sigreturn out of nowhere to install a
//     register state of its choosing;
//   - and RFLAGS is SANITIZED, never trusted. "The frame was written by us"
//     is not a defensible claim for any of its contents: the frame sits on
//     the user's own writable stack, so every word in it is ring 3's to
//     forge — and sysretq loads RFLAGS from R11 nearly verbatim, IF and
//     IOPL included. A forged IF=0 would park a core beyond the timer's
//     reach forever; IOPL=3 would hand ring 3 the I/O ports. So the frame's
//     rflags keeps only the bits a user program owns and the rest are
//     forced (SIGNAL_RFLAGS_* in signals.h, where §10's iretq-shaped
//     sigreturn is told to inherit the same mask).
//
// A stack-range check on the frame POINTER is deliberately absent: it would
// prove nothing, because the frame's CONTENTS are user-writable wherever it
// sits. The sanitization is the defence; the pointer's location is not.
//
//   - and the saved RIP/RSP must be CANONICAL LOWER-HALF addresses. This
//     corrects a claim an earlier version of this comment made — that RIP
//     and RSP "are not range-checked on purpose" because a bad one "faults
//     in ring 3 as its own segfault." That is FALSE for a NONCANONICAL
//     address: SYSRETQ (the short path) loads RIP from RCX and IRETQ (the
//     full path) pops it from the frame, and BOTH raise #GP in RING 0 when
//     handed a noncanonical value — before the privilege drop completes. So
//     a handler that forges saved.rip could crash the KERNEL on the next
//     signal it receives (the CVE-2012-0217 family). Requiring both below
//     the canonical boundary rejects the noncanonical range AND forces the
//     addresses into user space, where a genuinely bad-but-canonical one is
//     back to being the program's own ring-3 fault. (USER_CANONICAL_MAX,
//     the boundary constant, lives in paging.h — shared with the delivery
//     paths and paging_resolve_user_writable.)
static uint64_t syscall_sigreturn(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5)
{
	(void)arg1; (void)arg2; (void)arg3; (void)arg4; (void)arg5;

	core_local_storage_t *cls = get_core_local_storage();
	thread_t *thread = cls ? cls->currentThread : NULL;
	// The task comes from the THREAD — the arc's own rule, applied to its
	// own syscalls too. cls->task is coherent again since scheduler_load_thread
	// pairs the stores, but a decision site should not have to know that.
	task_t   *task   = thread ? (task_t *)thread->ownerTask : NULL;
	if (task == NULL || thread == NULL)
		return SYSCALL_RESULT_INVALID;

	// The THREAD's own frame pointer (see thread.h): we are inside the
	// sigreturn syscall right now, so this names sigreturn's own 40-byte
	// return frame — the one sysretq will rebuild this thread from.
	uint64_t *frame = (uint64_t *)thread->syscall_return_frame;
	if (frame == NULL)
		return SYSCALL_RESULT_INVALID;   // not on a syscall return path

	signal_frame_t saved;
	if (!copy_user_buffer((const void *)arg0, &saved, sizeof(saved)))
		return SYSCALL_RESULT_BAD_USER_DATA;

	if (saved.magic != SIGNAL_FRAME_MAGIC && saved.magic != SIGNAL_FRAME_MAGIC_FULL)
	{
		printd(DEBUG_SIGNALS, "sigreturn: %s handed a frame with no magic — refused\n",
		       task->exename);
		return SYSCALL_RESULT_BAD_USER_DATA;
	}
	if (saved.signo == 0 || saved.signo >= SIGNAL_COUNT ||
	    !sigset_has(thread->signals.sigmask, (signals)saved.signo))
	{
		// No handler for that signal is running on this thread, so there is
		// nothing to return FROM. This is the check that makes the call
		// useless to anyone who did not get here the intended way.
		printd(DEBUG_SIGNALS, "sigreturn: %s is not inside a handler for signal %lu — refused\n",
		       task->exename, saved.signo);
		return SYSCALL_RESULT_BAD_USER_DATA;
	}

	// CANONICAL LOWER-HALF or nothing (see the block comment). rip/rsp are the
	// §5 frame's fields and the full frame shares them by prefix, so this one
	// check guards both the sysretq and the iretq return. A noncanonical value
	// here is a KERNEL #GP waiting to happen, not a ring-3 segfault.
	if (saved.rip >= USER_CANONICAL_MAX ||
	    saved.rsp >= USER_CANONICAL_MAX)
	{
		printd(DEBUG_SIGNALS,
		       "sigreturn: %s handed a noncanonical rip/rsp (%p/%p) — refused\n",
		       task->exename, (void *)saved.rip, (void *)saved.rsp);
		return SYSCALL_RESULT_BAD_USER_DATA;
	}

	// ── The FULL frame (§10): the handler interrupted a SPIN, not a syscall ─
	//
	// The scheduler delivered this one (signal_deliver_to_regs), so the
	// interrupted context is an arbitrary instruction with every register
	// live, and the road home is the one a preempted thread always takes:
	// thread->regs, loaded by scheduler_load_thread, resumed by iretq. A
	// sysretq return is structurally impossible here — it cannot restore
	// fifteen registers — so THIS CALL NEVER RETURNS: it writes the file
	// into regs, marks them crafted (exec's own seam), and parks. The
	// kernel continuation below this frame is abandoned exactly as exec
	// abandons one.
	if (saved.magic == SIGNAL_FRAME_MAGIC_FULL)
	{
		signal_frame_full_t full;
		if (!copy_user_buffer((const void *)arg0, &full, sizeof(full)))
			return SYSCALL_RESULT_BAD_USER_DATA;

		// TOCTOU: the checks above ran on the FIRST copy (`saved`), but this is
		// a SECOND read of the same user-writable memory — and in a
		// multithreaded task a sibling can rewrite the frame in between,
		// substituting a noncanonical rip/rsp that the first validation never
		// saw (Codex #29 rd2). So re-validate everything we are about to trust
		// FROM THIS SNAPSHOT, and restore only from it. magic, the running-
		// handler signal, and the canonical target — all read out of `full`.
		if (full.base.magic != SIGNAL_FRAME_MAGIC_FULL ||
		    full.base.signo == 0 || full.base.signo >= SIGNAL_COUNT ||
		    !sigset_has(thread->signals.sigmask, (signals)full.base.signo) ||
		    full.base.rip >= USER_CANONICAL_MAX ||
		    full.base.rsp >= USER_CANONICAL_MAX)
		{
			printd(DEBUG_SIGNALS,
			       "sigreturn(full): %s frame changed under validation — refused\n",
			       task->exename);
			return SYSCALL_RESULT_BAD_USER_DATA;
		}
		fpu_state_from_user(&thread->fpuState, &full.base.fpuState);

		// Unblock the signal now that its handler has finished (§7) — the
		// signal named by the VALIDATED snapshot, not the earlier copy.
		sigset_del(&thread->signals.sigmask, (signals)full.base.signo);

		// The register file, wholesale — through the same RFLAGS mask as the
		// short path (the frame is the user's to forge; see the block
		// comment above), and with the selectors from GDT CONSTANTS, never
		// from the frame: this context resumes by iretq, which swallows
		// CS/SS whole, and there is exactly one correct answer for a ring-3
		// thread anyway.
		thread->regs.RAX    = full.base.rax;
		thread->regs.RBX    = full.rbx;
		thread->regs.RCX    = full.rcx;
		thread->regs.RDX    = full.rdx;
		thread->regs.RSI    = full.rsi;
		thread->regs.RDI    = full.rdi;
		thread->regs.RBP    = full.rbp;
		thread->regs.R8     = full.r8;
		thread->regs.R9     = full.r9;
		thread->regs.R10    = full.r10;
		thread->regs.R11    = full.r11;
		thread->regs.R12    = full.r12;
		thread->regs.R13    = full.r13;
		thread->regs.R14    = full.r14;
		thread->regs.R15    = full.r15;
		thread->regs.RIP    = full.base.rip;
		thread->regs.RSP    = full.base.rsp;
		thread->regs.RFLAGS = (full.base.rflags & SIGNAL_RFLAGS_USER_BITS) | SIGNAL_RFLAGS_FORCED;
		thread->regs.CS     = GDT_USER_CODE_ENTRY << 3 | 3;
		thread->regs.SS     = GDT_USER_DATA_ENTRY << 3 | 3;
		thread->regs.DS     = GDT_USER_DATA_ENTRY << 3 | 3;
		thread->regs.ES     = GDT_USER_DATA_ENTRY << 3 | 3;
		thread->regs.FS     = GDT_USER_DATA_ENTRY << 3 | 3;
		thread->regs.GS     = GDT_USER_DATA_ENTRY << 3 | 3;

		// This syscall's return frame dies with the abandoned continuation —
		// clear the pointer so nothing can ever trust it (syscall.S's own
		// exit clear will never run for us).
		thread->syscall_return_frame = 0;

		printd(DEBUG_SIGNALS, "sigreturn: %s resumes its spin at %p after signal %lu\n",
		       task->exename, (void *)full.base.rip, saved.signo);

		// Crafted regs must SURVIVE the next store pass — exec's seam: the
		// scheduler skips one save when this is set (see scheduler.c).
		thread->execDontSaveRegisters = true;

		// Park through the ordinary SIGSLEEP machinery with a wake tick of
		// NOW: the next pass takes us off the CPU (store skipped, regs
		// intact), the sleep sweep wakes us the same pass or the next, and
		// the dispatch after that loads the crafted context and iretqs into
		// the stub's caller — the interrupted spin. The loop is sleep's own
		// shape; it never logically exits, because the continuation standing
		// here is never resumed.
		//
		// This call never comes back through the dispatcher, so it leaves the
		// syscall here: from the park on, the thread runs in ring 3, and a
		// wait it takes there (a fault's shared-object spin) must not time a
		// stretch as though it were inside sigreturn (wait_if.h).
		thread->syscallNow = -1;
		for (;;)
			signal_raise(SIGSLEEP, kTicksSinceStart, thread);
		__builtin_unreachable();
	}

	// Unblock the signal now that its handler has finished (SIGNALS.md §7).
	fpu_state_from_user(&thread->fpuState, &saved.fpuState);
	sigset_del(&thread->signals.sigmask, (signals)saved.signo);

	// Put the interrupted context back where sysretq will find it, and hand
	// the original syscall's answer back in RAX — which is this syscall's
	// return value, because RAX is exactly what a syscall returns in.
	// RFLAGS goes through the mask (see the block comment above and
	// SIGNAL_RFLAGS_* in signals.h): user bits kept, IF forced on, IOPL
	// forced to 0 — sysretq would otherwise hand ring 3 whatever the frame
	// claims, and the frame is the user's to claim things in.
	frame[0] = (saved.rflags & SIGNAL_RFLAGS_USER_BITS) | SIGNAL_RFLAGS_FORCED;
	frame[1] = saved.rip;
	frame[2] = saved.rsp;

	printd(DEBUG_SIGNALS, "sigreturn: %s resumes %p after signal %lu\n",
	       task->exename, (void *)saved.rip, saved.signo);
	return saved.rax;
}

// Where is my window, and what state is it in? The readback half of create —
// see os64/gui.h for why an app needs it (everything the USER does to a
// window happens in the window system, and until this existed no app could
// learn any of it, so none could save what you had arranged).
static uint64_t syscall_gui_window_get_state(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5)
{
	(void)arg2; (void)arg3; (void)arg4; (void)arg5;
	if (arg1 == 0)
		return (uint64_t)GUI_ERR_BAD_ARGS;

	os64_gui_window_state_t st;
	int64_t rc = gui_window_get_state((int64_t)arg0, &st);
	if (rc != 0)
		return (uint64_t)rc;

	if (!copy_to_user_buffer((void *)arg1, &st, sizeof(st)))
		return (uint64_t)GUI_ERR_BAD_ARGS;
	return 0;
}

static uint64_t syscall_gui_window_set_min_size(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5)
{
	(void)arg3; (void)arg4; (void)arg5;
	// Validate raw registers before narrowing: high bits must not alias a
	// smaller, accepted limit when a caller bypasses the typed ABI wrapper.
	if (arg1 > UINT32_MAX || arg2 > UINT32_MAX)
		return (uint64_t)GUI_ERR_BAD_ARGS;
	return (uint64_t)gui_window_set_min_size((int64_t)arg0, (uint32_t)arg1, (uint32_t)arg2);
}

static uint64_t syscall_gui_window_publish(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5)
{
	(void)arg2; (void)arg3; (void)arg4; (void)arg5;

	// The damage rect is NULLABLE (NULL = the whole content), so arg1 stays
	// out of the dispatcher's pointer mask — the SETENV precedent — and the
	// copy below is the validation for the non-NULL case.
	rect_t local;
	const rect_t *damage = NULL;
	if (arg1 != 0) {
		if (!copy_user_buffer((const void *)arg1, &local, sizeof(local)))
			return (uint64_t)GUI_ERR_BAD_ARGS;
		damage = &local;
	}

	return (uint64_t)gui_window_publish((int64_t)arg0, damage);
}

static uint64_t syscall_gui_event_poll(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5)
{
	(void)arg2; (void)arg3; (void)arg4; (void)arg5;
	if (arg1 == 0)
		return (uint64_t)GUI_ERR_BAD_ARGS;

	// Popped into a kernel local FIRST, copied out only on success — the
	// queue must never lose an event to a bad destination pointer... which
	// is why the copy failing after a successful pop still returns
	// BAD_ARGS: the event is gone either way, and pretending otherwise
	// would be worse. A caller handing in an unmapped buffer has larger
	// problems than one dropped keystroke.
	input_event_t ev;
	int64_t rc = gui_event_poll((int64_t)arg0, &ev);
	if (rc == 1 && !copy_to_user_buffer((void *)arg1, &ev, sizeof(ev)))
		return (uint64_t)GUI_ERR_BAD_ARGS;
	return (uint64_t)rc;
}

static uint64_t syscall_gui_screen_info(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5)
{
	(void)arg2; (void)arg3; (void)arg4; (void)arg5;

	// Both out-pointers are nullable — ask for either dimension or both —
	// so neither sits in the mask; each copy validates its own target.
	uint32_t w = 0, h = 0;
	int64_t rc = gui_screen_info(&w, &h);
	if (rc != 0)
		return (uint64_t)rc;

	if (arg0 != 0 && !copy_to_user_buffer((void *)arg0, &w, sizeof(w)))
		return (uint64_t)GUI_ERR_BAD_ARGS;
	if (arg1 != 0 && !copy_to_user_buffer((void *)arg1, &h, sizeof(h)))
		return (uint64_t)GUI_ERR_BAD_ARGS;
	return 0;
}

static uint64_t syscall_gui_event_ring(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5)
{
	(void)arg2; (void)arg3; (void)arg4; (void)arg5;
	if (arg1 > UINT32_MAX)
		return (uint64_t)GUI_ERR_BAD_ARGS;
	return (uint64_t)gui_event_ring((int64_t)arg0, (uint32_t)arg1);
}

// gui_frame_request — ask for the display's next frame (os64/gui.h). Two
// scalars, no pointer, so nothing in the mask; it never blocks, so it has no
// patience to take, and it resolves no path, so it is not a path op.
static uint64_t syscall_gui_frame_request(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5)
{
	(void)arg2; (void)arg3; (void)arg4; (void)arg5;
	if (arg1 > UINT32_MAX)
		return (uint64_t)GUI_ERR_BAD_ARGS;
	return (uint64_t)gui_frame_request((int64_t)arg0, (uint32_t)arg1);
}

// gui_frame_take — the frame answer alone, if one waits (os64/gui.h). arg1 is
// in the mask (never NULL). Taken into a kernel local first and copied out
// only when there was one, as poll does; a bad destination after a take
// loses that one answer, which the next request replaces.
static uint64_t syscall_gui_frame_take(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5)
{
	(void)arg2; (void)arg3; (void)arg4; (void)arg5;
	input_event_t ev;
	int64_t rc = gui_frame_take((int64_t)arg0, &ev);
	if (rc == 1 && !copy_to_user_buffer((void *)arg1, &ev, sizeof(ev)))
		return (uint64_t)GUI_ERR_BAD_ARGS;
	return (uint64_t)rc;
}

// A window's planes (gui/plane.h, os64/gui.h § Planes). Every size is
// checked against 32 bits here, so a high word of garbage is refused rather
// than narrowed into a size nobody asked for.
static uint64_t syscall_gui_plane_create(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5)
{
	(void)arg3; (void)arg4; (void)arg5;
	if (arg1 > UINT32_MAX || arg2 > UINT32_MAX)
		return (uint64_t)GUI_ERR_BAD_ARGS;
	return (uint64_t)gui_plane_create((int64_t)arg0, (uint32_t)arg1, (uint32_t)arg2);
}

static uint64_t syscall_gui_plane_surface(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5)
{
	(void)arg3; (void)arg4; (void)arg5;
	if (arg1 > UINT32_MAX)
		return (uint64_t)OS64_GUI_ERR_NO_PLANE;
	os64_gui_plane_surface_t out;
	int64_t rc = gui_plane_surface((int64_t)arg0, (uint32_t)arg1, &out);
	if (rc != 0)
		return (uint64_t)rc;
	if (!copy_to_user_buffer((void *)arg2, &out, sizeof(out)))
		return (uint64_t)GUI_ERR_BAD_ARGS;
	return 0;
}

static uint64_t syscall_gui_plane_publish(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5)
{
	(void)arg4; (void)arg5;
	if (arg1 > UINT32_MAX)
		return (uint64_t)OS64_GUI_ERR_NO_PLANE;
	if (arg2 > UINT32_MAX || arg3 > UINT32_MAX)
		return (uint64_t)GUI_ERR_BAD_ARGS;
	return (uint64_t)gui_plane_publish((int64_t)arg0, (uint32_t)arg1, (uint32_t)arg2, (uint32_t)arg3);
}

static uint64_t syscall_gui_plane_destroy(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5)
{
	(void)arg2; (void)arg3; (void)arg4; (void)arg5;
	if (arg1 > UINT32_MAX)
		return (uint64_t)OS64_GUI_ERR_NO_PLANE;
	return (uint64_t)gui_plane_destroy((int64_t)arg0, (uint32_t)arg1);
}

// A plane's frame wait: the answer is filled in a kernel copy and copied
// out only when the wait ended with one (0); an interrupted wait copies
// nothing.
static uint64_t syscall_gui_plane_frame_wait(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5)
{
	(void)arg4; (void)arg5;
	if (arg1 > UINT32_MAX)
		return (uint64_t)OS64_GUI_ERR_NO_PLANE;
	if (arg2 > UINT32_MAX)
		return (uint64_t)GUI_ERR_BAD_ARGS;
	os64_gui_plane_frame_t out;
	int64_t rc = gui_plane_frame_wait((int64_t)arg0, (uint32_t)arg1, (uint32_t)arg2, &out);
	if (rc != 0)
		return (uint64_t)rc;
	if (!copy_to_user_buffer((void *)arg3, &out, sizeof(out)))
		return (uint64_t)GUI_ERR_BAD_ARGS;
	return 0;
}

static uint64_t syscall_gui_plane_poke(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5)
{
	(void)arg2; (void)arg3; (void)arg4; (void)arg5;
	if (arg1 > UINT32_MAX)
		return (uint64_t)OS64_GUI_ERR_NO_PLANE;
	return (uint64_t)gui_plane_poke((int64_t)arg0, (uint32_t)arg1);
}

// The damage is nullable (the publish precedent) and the edits are absent
// when there are none, so neither is in the dispatcher's pointer mask: both
// are copied into kernel memory here, BEFORE any lock, and the copies are
// all the GUI ever reads.
static uint64_t syscall_gui_window_publish_edits(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5)
{
	(void)arg4; (void)arg5;
	if (arg3 > OS64_GUI_PLANE_EDITS_MAX)
		return (uint64_t)GUI_ERR_BAD_ARGS;
	rect_t local;
	const rect_t *damage = NULL;
	if (arg1 != 0) {
		if (!copy_user_buffer((const void *)arg1, &local, sizeof(local)))
			return (uint64_t)GUI_ERR_BAD_ARGS;
		damage = &local;
	}
	os64_gui_plane_edit_t edits[OS64_GUI_PLANE_EDITS_MAX];
	if (arg3 > 0 && !copy_user_buffer((const void *)arg2, edits, (size_t)arg3 * sizeof(edits[0])))
		return (uint64_t)GUI_ERR_BAD_ARGS;
	return (uint64_t)gui_window_publish_edits((int64_t)arg0, damage, arg3 > 0 ? edits : NULL, (uint32_t)arg3);
}

static uint64_t syscall_gui_event_wait(uint64_t arg0, uint64_t arg1, uint64_t arg2,
    uint64_t arg3, uint64_t arg4, uint64_t arg5)
{
	(void)arg2; (void)arg3; (void)arg4; (void)arg5;

	// NULL out = wait until an event is THERE, and leave it there (the
	// frame clock's covered wait: it must sleep until the app has something
	// to service, and the app's own poll must be the one that takes it). So
	// arg1 is nullable, stays out of the dispatcher's pointer mask — the
	// publish precedent — and the copy-out below is the non-NULL case's
	// validation.
	if (arg1 == 0)
		return (uint64_t)gui_event_wait((int64_t)arg0, NULL);

	// Blocks inside the handler exactly the way read() does — sleeping in a
	// syscall on the caller's CR3 is long-established ground. Same
	// copy-out-after-pop rule as poll: the event left the queue either way,
	// and a caller with an unmapped buffer has larger problems than one
	// dropped keystroke.
	input_event_t ev;
	int64_t rc = gui_event_wait((int64_t)arg0, &ev);
	if (rc == 1 && !copy_to_user_buffer((void *)arg1, &ev, sizeof(ev)))
		return (uint64_t)GUI_ERR_BAD_ARGS;
	return (uint64_t)rc;
}

static uint64_t syscall_gui_event_wait_any(uint64_t out, uint64_t a1, uint64_t a2,
    uint64_t a3, uint64_t a4, uint64_t a5)
{
    (void)a1; (void)a2; (void)a3; (void)a4; (void)a5;
    // Validate writable output before parking. The final copy revalidates it;
    // a concurrent unmap can still fail without retaining a waiter or event.
    // A NULL `out` is refused by the copy, which keeps it beside the
    // check's refusals (/sys/memory/usercopy).
    int64_t handle = 0;
    if (!copy_to_user_buffer((void *)out, &handle, sizeof(handle)))
        return (uint64_t)GUI_ERR_BAD_ARGS;
    int64_t rc = gui_event_wait_any(&handle);
    if (rc == 1 && !copy_to_user_buffer((void *)out, &handle, sizeof(handle)))
        return (uint64_t)GUI_ERR_BAD_ARGS;
    return (uint64_t)rc;
}

static uint64_t syscall_gui_window_get_content_rect(uint64_t handle, uint64_t out,
    uint64_t a2, uint64_t a3, uint64_t a4, uint64_t a5)
{
    (void)a2; (void)a3; (void)a4; (void)a5;
    if (!out) return (uint64_t)GUI_ERR_BAD_ARGS;
    rect_t rect;
    int64_t rc = gui_window_get_content_rect((int64_t)handle, &rect);
    if (!rc && !copy_to_user_buffer((void *)out, &rect, sizeof(rect)))
        return (uint64_t)GUI_ERR_BAD_ARGS;
    return (uint64_t)rc;
}
