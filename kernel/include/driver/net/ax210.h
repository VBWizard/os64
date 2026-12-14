#ifndef AX210_H
#define AX210_H
#include <stdbool.h>
#include <stddef.h>

#define AX210_SCAN_REPORT_SIZE (8192 + 512)  // Scan rows and the selected AP profile.
#define AX210_REPORT_SIZE (AX210_SCAN_REPORT_SIZE + 4096)  // Includes live counters.
#define AX210_MODE_SIZE 16
#define AX210_SSID_MAX 32
#define AX210_MSIX_VECTOR 0x48
extern char kWifiMode[AX210_MODE_SIZE];
extern char kWifiSSID[AX210_SSID_MAX + 2];
extern char kWifiCountry[4];
extern bool kWifiIndoor, kWifiCompat, kWifiPhyTest;

// Validate the image and map the boot-time PCI function.
void ax210_probe(void);
// Advance the probe in knet without waiting for hardware.
void ax210_service(void);
void ax210_isr(void);
long ax210_control_command(const char *line, size_t length);
size_t ax210_copy_report(char *out, size_t capacity);
void ax210_shutdown_begin(void);
bool ax210_shutdown_waiting(void);
bool ax210_shutdown_safe(void);

#include "os64/wifi_station.h"

struct task;
bool ax210_wants_uplink(void);
bool ax210_station_wants_service(void);
void ax210_station_bind(struct task *task);
void ax210_station_departed(const struct task *task);
bool ax210_station_owns(const struct task *task);
int ax210_station_start(const struct task *task);
int ax210_station_read(const struct task *task, os64_wifi_event_t *event);
int ax210_station_send(const struct task *task, const os64_wifi_reply_t *reply,
                       const os64_wifi_keys_t *keys);

#endif
