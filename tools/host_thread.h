// host_thread.h — os64/thread.h's sized thread and its join for the host
// harnesses (tools/host_thread.c).
//
// yonder's dedicated workers each run on a thread made with the stack they
// ask for (worker.c). On the host that thread is a pthread made with the
// same stack, so a harness runs the workers for real, beside the window,
// under the sanitizers. The harness also gets what only a stand-in can
// give: a refusal of the next thread, a thread made and kept from starting,
// the threads still open, and the name and stack the last one was made with.
//
// A HANDLE IS os64's: a join waits for the thread and leaves its handle
// open, and only a close gives it back (os64/thread.h), so a harness that
// never closes one sees it still open in host_thread_alive. A harness
// defines os64_close and passes a thread's handle to host_thread_close.
#ifndef HOST_THREAD_H
#define HOST_THREAD_H
#include <stdbool.h>
#include <stdint.h>
#include "os64/thread.h"

void host_thread_refuse_next(void);     // the next os64_thread_sized fails
void host_thread_hold(bool hold);       // while true, a thread made waits before its function; false lets them go
unsigned host_thread_alive(void);       // threads made and not closed
bool host_thread_close(int32_t handle); // a thread's handle given back; false when it names none
uint64_t host_thread_last_stack(void);  // the stack the last thread made asked for
const char *host_thread_last_name(void);        // its name, until the next is made
#endif
