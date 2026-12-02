#ifndef SPINLOCK_H
#define SPINLOCK_H

#include <stdint.h>

typedef volatile uint32_t spinlock_t;

// Host tests exercise the mailbox without privileged interrupt instructions.
static inline uint64_t spinlock_acquire_irqsave(spinlock_t *lock)
{
    while (__sync_lock_test_and_set(lock, 1))
        __builtin_ia32_pause();
    return 0;
}

static inline uint64_t spinlock_acquire_irqsave_measured(spinlock_t *lock,
                                                         uint64_t (*clock)(void),
                                                         uint64_t *waited)
{
    (void)clock;
    *waited = 0;
    return spinlock_acquire_irqsave(lock);
}

static inline void spinlock_release_irqrestore(spinlock_t *lock, uint64_t flags)
{
    (void)flags;
    __sync_lock_release(lock);
}

static inline void spinlock_acquire(spinlock_t *lock)
{
    (void)spinlock_acquire_irqsave(lock);
}

static inline void spinlock_release(spinlock_t *lock)
{
    spinlock_release_irqrestore(lock, 0);
}

#endif
