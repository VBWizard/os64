#ifndef OS64_THREAD_H
#define OS64_THREAD_H

// os64/thread.h — a second line of execution inside one program.
//
// os64's first ring-3 threads (2026-08-02). A thread shares EVERYTHING
// with the program that started it: the same address space, the same
// heap, the same globals, the same open handles. That sharing is the
// definition, and it is also the whole danger — two threads touching one
// variable need synchronization. <os64/lock.h> provides a spin-and-yield
// lock for bounded critical sections; <os64/work.h> owns worker jobs.
//
//     int64_t burn(void *arg) { ...spin... return 0; }
//
//     int64_t h = os64_thread(burn, (void *)1);
//     ...
//     int64_t answer;
//     os64_thread_join((int32_t)h, &answer);   // blocks
//
// WHAT YOU GET BACK IS A HANDLE, not a thread id, and that is the design:
//   read(h)   blocks until the thread finishes, and yields its return
//             value — os64_thread_join is a two-line wrapper around it
//   close(h)  detaches: the thread runs on, nobody collects its answer
// So threads need no verbs of their own. (The numeric thread id still
// exists and shows up in /proc and top — the handle is for WAITING, the
// id is for NAMING.)
//
// EXIT MEANS EXIT: if the program's main thread returns, the task ends
// and its threads end with it. A program that wants to wait must say so
// by reading the handles. (Chris's ruling, 2026-08-02 — adjustable if a
// burning need for daemon threads ever turns up, which we doubt.)

#include <stdint.h>
#include "os64/thread_name.h"   // OS64_THREAD_NAME_MAX, os64_thread_name_valid

// Start a thread running fn(arg). Returns a HANDLE (>= 0), or negative.
// Negative means no thread was made and fn never runs: the kernel reserves
// the handle before it makes the thread, so a full handle table refuses
// the start rather than running it unanswered.
int64_t os64_thread(int64_t (*fn)(void *), void *arg);

// The same, naming the thread for its job ("decode", "worker-03"): its
// /proc/<id>/thread/<tid>/status says so and a monitor's row shows it.
// NULL or "" is unnamed. A name must be printable ASCII and at most 63
// bytes (os64/thread_name.h); one that is not is refused, no thread made.
// The name is copied: the caller's buffer is its own again on return.
int64_t os64_thread_named(int64_t (*fn)(void *), void *arg, const char *name);

// The same, with a stack of `stack_bytes` for the thread (the others give
// it 1 MiB): 0 for that default, or from 1 MiB up to 16 MiB, which the
// thread gets exactly, rounded up to a page — /proc/self/maps' row for it
// says so. Any other size, or one the machine cannot give now, is refused
// (negative) and no thread is made: what runs on the thread may be sized by
// what was asked, so it is never given less. A stack is real memory from
// the thread's start to its end.
int64_t os64_thread_sized(int64_t (*fn)(void *), void *arg, const char *name,
                          uint64_t stack_bytes);

// Wait for a thread and collect its value. Returns 0, or negative if the
// handle isn't a thread. (Convenience only — os64_read on the handle does
// exactly this.) retval may be NULL if you only want the wait.
int64_t os64_thread_join(int32_t handle, int64_t *retval);

// End the CALLING thread now, with this value. A thread that simply
// returns from fn does this automatically, via the trampoline the kernel
// seeded on its stack — so most programs never call it.
void os64_thread_exit(int64_t retval);

#endif // OS64_THREAD_H
