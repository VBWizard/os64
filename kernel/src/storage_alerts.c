#include "storage_alerts.h"
#include "spinlock.h"
#include "kernel.h"
#include "CONFIG.h"
#include "strings/sprintf.h"

static spinlock_t lock;
// Publication can run under the filesystem write lock. Fixed storage bounds
// the work and avoids allocation. Keep the count of expired pending records
// so wrapping the history cannot silently acknowledge an alarm.
static os64_alert_snapshot_t history;

void storage_alert_publish(const char *mount, const char *detail)
{
    uint64_t flags = spinlock_acquire_irqsave(&lock);
    uint64_t id = history.entries[0].id + 1;
    if (history.count == OS64_ALERT_CAPACITY) {
        os64_storage_alert_t *old = &history.entries[history.count - 1];
        history.expired_through = old->id;
        history.expired_pending += !old->acknowledged;
    } else {
        ++history.count;
    }
    for (size_t i = history.count - 1; i > 0; --i)
        history.entries[i] = history.entries[i - 1];
    os64_storage_alert_t *entry = &history.entries[0];
    *entry = (os64_storage_alert_t){ .id = id, .epoch = kSystemCurrentTime,
                                     .uptime_seconds = kTicksSinceStart / TICKS_PER_SECOND };
    snprintf(entry->mount, sizeof(entry->mount), "%s", mount);
    snprintf(entry->detail, sizeof(entry->detail), "%s", detail);
    spinlock_release_irqrestore(&lock, flags);
}

void storage_alert_snapshot(os64_alert_snapshot_t *out)
{
    uint64_t flags = spinlock_acquire_irqsave(&lock);
    *out = history;
    spinlock_release_irqrestore(&lock, flags);
}

bool storage_alert_pending(void)
{
    uint64_t flags = spinlock_acquire_irqsave(&lock);
    bool pending = history.expired_pending != 0;
    for (size_t i = 0; !pending && i < history.count; ++i)
        pending = !history.entries[i].acknowledged;
    spinlock_release_irqrestore(&lock, flags);
    return pending;
}

bool storage_alert_ack(os64_alert_ack_t request)
{
    bool found = false;
    uint64_t flags = spinlock_acquire_irqsave(&lock);
    if (request.expired == 1 && request.id && request.id == history.expired_through) {
        history.expired_pending = 0;
        found = true;
    } else if (!request.expired) {
        for (size_t i = 0; i < history.count; ++i)
            if (history.entries[i].id == request.id) {
                history.entries[i].acknowledged = 1;
                found = true;
                break;
            }
    }
    spinlock_release_irqrestore(&lock, flags);
    return found;
}
