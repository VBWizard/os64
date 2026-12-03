#ifndef STORAGE_ALERTS_H
#define STORAGE_ALERTS_H
#include <stdbool.h>
#include "os64/alerts.h"
void storage_alert_publish(const char *mount, const char *detail);
void storage_alert_snapshot(os64_alert_snapshot_t *out);
bool storage_alert_pending(void);
bool storage_alert_ack(os64_alert_ack_t request);
#endif
