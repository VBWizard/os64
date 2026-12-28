#include "dom/dom.h"

/* One count for the program. What is queued for a page comes from its own
 * thread, from its workers' and from its links' readers, and each takes its
 * place by this. The add is atomic and orders nothing else: a queue two
 * threads share numbers its items under its own lock, so they rise along it,
 * and between two queues a number means only which was queued first. */
static uint64_t s_number;

uint64_t os64_dom_task_number(void)
{
    return __atomic_add_fetch(&s_number, 1, __ATOMIC_RELAXED);
}
