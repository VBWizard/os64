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
void grid_refit(grid *);
bool grid_show(grid *, const q_result *, const char *message);
char *editor_sql(const sbuf_t *, const os64_ui_textview_t *);
bool recall_sql(sbuf_t *, const char *);
// Keep the stored bytes even when a duplicate is hidden in the editor.
// A failed read must not turn into permission to overwrite an unseen draft.
typedef struct {
    char *stored;
    bool ready;
} q_pad;
void pad_release(q_pad *pad);
bool pad_read(q_pad *pad, const char *workspace, const char *provider, const char *path);
bool pad_restore(const q_pad *pad, sbuf_t *empty, const char *history_head);
bool pad_write(q_pad *pad, const char *workspace, const char *provider, const char *path,
               sbuf_t *buffer);
bool load_sql(sbuf_t *, const char *, char *);
bool save_document(sbuf_t *, const q_result *, const char *, bool replace);
#endif
