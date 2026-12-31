#ifndef QUARRY_WORKBENCH_H
#define QUARRY_WORKBENCH_H

#include "os64/os64.h"
#include "os64/ui_dataview.h"
#include "os64/ui_file_dialog.h"
#include "../scribe/scribe_buf.h"
#include "provider.h"

typedef struct {
    os64_ui_dataview_t view;
    os64_ui_selection_t selection;
    uint64_t revision;
} grid;
bool grid_show(grid *, const q_result *, const char *message);
char *editor_sql(const sbuf_t *, const os64_ui_textview_t *);
bool recall_sql(sbuf_t *, const char *);
bool load_sql(sbuf_t *, const char *, char *);
bool save_document(sbuf_t *, const q_result *, const char *, bool replace);
#endif
