#ifndef OS64_ALERTS_H
#define OS64_ALERTS_H
#include <stdint.h>

// /dev/alerts is a boot-local snapshot captured at open, newest event first.
// Write an event ID to /dev/alertack. For expired entries write the observed
// expired_through and set expired to 1. A stale summary cannot clear newer loss.
// Twelve detailed records bound both the per-open copy and the work of publication.
#define OS64_ALERT_CAPACITY 12
typedef struct {
    uint64_t id, epoch, uptime_seconds, acknowledged;
    char mount[128], detail[256];
} os64_storage_alert_t;
typedef struct {
    uint64_t count, expired_through, expired_pending;
    os64_storage_alert_t entries[OS64_ALERT_CAPACITY];
} os64_alert_snapshot_t;
typedef struct { uint64_t id, expired; } os64_alert_ack_t;
#endif
