#ifndef USER_REFUSAL_H
#define USER_REFUSAL_H

// user_refusal.h — the user-copy check's refusals, kept (syscall.c's
// user_range_accessible; /sys/memory/usercopy). Pure: no kernel headers, so
// tools/test_user_refusal_host.sh drives the ring and the line format.
//
// A FIXED RING of the last USER_REFUSAL_KEEP refusals, written from any
// syscall on any CPU with no lock: a writer claims the next sequence number
// with one atomic add and its slot with a compare-and-swap of the slot's
// stamp to an odd (being written) value, fills it, and publishes the stamp
// even. A slot a second writer still holds (USER_REFUSAL_KEEP refusals in
// flight at once), or one already holding a newer record (a writer that
// stalled between its add and its claim while the ring went round), is not
// overwritten: that refusal is counted dropped. A
// reader copies a slot between two reads of its stamp and keeps it only when
// both say the same finished sequence number, so it never shows a record
// half written. Nothing here allocates, takes a lock or logs: a program that
// passes wild pointers in a loop costs a slot write each, nothing more.

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define USER_REFUSAL_KEEP 32
#define USER_REFUSAL_NAME 16
// The longest a formatted refusal can be, both lines, with a name escaped
// to four bytes a byte and every number at its widest, and its terminator
// (tools/test_user_refusal_host.c formats that worst case).
#define USER_REFUSAL_LINE_MAX 640

// Which door refused.
enum {
    USER_REFUSAL_COPY_IN,       // a copy from user memory (validate_and_copy_user_data, a string copied)
    USER_REFUSAL_COPY_OUT,      // a copy to user memory (copy_to_user_buffer)
    USER_REFUSAL_STRING,        // a string's length scanned (user_string_length)
    USER_REFUSAL_NULL,          // a NULL pointer, refused before the check
};

// Which test failed.
enum {
    USER_REFUSAL_IS_NULL,       // the pointer was NULL
    USER_REFUSAL_FIRST_PAGE,    // inside the first page
    USER_REFUSAL_CEILING,       // at or above the user ceiling, or the range wraps past it
    USER_REFUSAL_NO_TASK,       // no task on this CPU
    USER_REFUSAL_SUPERVISOR,    // the page is present without USER
    USER_REFUSAL_NO_MAPPING,    // the page table does not reach it and no mapping covers it
    USER_REFUSAL_NOT_WRITABLE,  // a mapping covers it, but not writably, for a copy out
};

// The second walk, read once more when the table and the mappings both said
// no: the race, caught, if it now reaches the page.
enum { USER_REFUSAL_SECOND_NONE, USER_REFUSAL_SECOND_STILL_NO, USER_REFUSAL_SECOND_REACHABLE };

typedef struct {
    uint64_t at_us;             // micros_now()
    uint64_t cpu;
    uint64_t task, thread;      // the task whose tables the check walked (the thread's own, for a
                                // refusal before any walk), and the running thread
    uint64_t owner;             // the thread's own task (ownerTask), read at the refusal: the two
                                // disagreeing would be a walk of the wrong address space
    char name[USER_REFUSAL_NAME];   // the task's, cut, not terminated when full
    int64_t syscall;            // the call the thread was in (-1 none)
    uint8_t door, test, second;
    bool for_write;
    uint64_t addr, length;
    uint64_t page;              // the page that failed (0 for a refusal before the walk)
    uint64_t walk[4];           // the entries the reachability walk read on that page, PML4 first
    uint8_t walked;             // how many it read (0 to 4): the last is where it stopped
} user_refusal_t;

typedef struct {
    uint64_t stamp;             // 2 * (sequence + 1) once written; odd while being written; 0 never
    user_refusal_t r;
} user_refusal_slot_t;

typedef struct {
    uint64_t next;              // the next sequence number
    uint64_t total, since_read, dropped;
    user_refusal_slot_t slot[USER_REFUSAL_KEEP];
} user_refusal_ring_t;

// One refusal kept (or counted dropped). Any context, no lock.
void user_refusal_push(user_refusal_ring_t *ring, const user_refusal_t *r);
// The refusals kept, most recent first, into `out` (at most `cap`): how
// many. A slot being written or overwritten during the copy is left out.
size_t user_refusal_snapshot(user_refusal_ring_t *ring, user_refusal_t *out, size_t cap);
// The counts: since boot, since the last read (which this read clears), and
// those dropped.
void user_refusal_counts(user_refusal_ring_t *ring, uint64_t *total, uint64_t *since_read, uint64_t *dropped);

const char *user_refusal_door_name(uint8_t door);
const char *user_refusal_test_name(uint8_t test);
// One refusal as a line (and its walk's line), with `name` already escaped
// by the caller (a task's name is data: synth_text_escape's rule). Returns
// the length written, NUL-terminated, cut at `cap`.
size_t user_refusal_format(const user_refusal_t *r, const char *name, char *out, size_t cap);

#endif
