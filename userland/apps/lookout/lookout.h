#ifndef LOOKOUT_H
#define LOOKOUT_H
#include "os64/os64.h"
#include "os64/ui.h"
#include "os64/alerts.h"

#define LOOKOUT_SLOTS 24
enum module { TOWER, WIRED, WIFI, AUDIO, CLOCK, POWER, MODULE_COUNT, DIVIDER = MODULE_COUNT };
typedef struct {
    const char *name;
    char key;
    bool compact;
    void (*refresh)(void);
} module_info_t;
extern const module_info_t modules[MODULE_COUNT];
typedef struct {
    char order[LOOKOUT_SLOTS + 1], enabled[MODULE_COUNT + 1];
    bool pinned, switcher, sounds;
} layout_t;
typedef struct {
    char clock[8], date[40], ethernet[256], wifi[96], readonly[256];
    int volume;
    bool link, alerts_available;
    os64_alert_snapshot_t history;
    uint64_t pending;
} status_t;

extern layout_t layout;
extern status_t status;
extern uint32_t critical_ink;
void lookout_load(void);
bool lookout_save(const layout_t *draft);
bool module_enabled(const layout_t *cfg, enum module mod);
int module_from_key(char key);
void lookout_refresh(bool mounts);
bool lookout_write(const char *path, const void *data, size_t len);
int strip_width(os64_ui_t *ui, const layout_t *cfg, uint64_t pending, bool tower_only);
int strip_height(os64_ui_t *ui);
int strip_slot_at(os64_ui_t *ui,const layout_t *cfg,int x,uint64_t pending);
void strip_paint(os64_ui_widget_t *widget, os64_draw_ctx_t *ctx,
                 const layout_t *cfg, const status_t *state, int selected, bool tower_only);
#endif
