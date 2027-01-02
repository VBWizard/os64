#ifndef QUARRY_LAYOUT_H
#define QUARRY_LAYOUT_H

#include "os64/os64.h"

enum action {
    NONE, OPEN_DB, RECENT_DBS, NEW_DB, OPEN_SQL, SAVE_SQL, EXPORT, BEGIN, COMMIT, ROLLBACK,
    DESCRIBE, RECALL, RUN, STOP, DISCONNECT, PAD, DISCARD, KEEP,
    HISTORY_MENU, FIND, CLEAR, PIN, REMOVE, NEWER, OLDER, QUIT, REOPEN, CREATE,
    FILTER_PINS, SWITCH_HISTORY, RETENTION
};

enum pane {
    CONNECTION = QUIT, SCHEMA, OBJECTS, HISTORY, SEARCH, RECENT, QUERY,
    EDITOR, VERTICAL, HORIZONTAL, RESULTS, TABLE, STATUS, PANE_COUNT
};

typedef struct {
    int button[QUIT], control, line, document, bar, history, sql;
} q_metrics;

void q_minimum(const q_metrics *m, int *width, int *height);
void q_arrange(const q_metrics *m, int w, int h, bool pad, bool confirm,
               os64_gui_rect_t bounds[PANE_COUNT]);
#endif
