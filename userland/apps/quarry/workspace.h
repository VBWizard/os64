#ifndef QUARRY_WORKSPACE_H
#define QUARRY_WORKSPACE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum { Q_RECENTS = 10, Q_PATH = 256, Q_HISTORY = 20, Q_SQL_LIMIT = 1024 * 1024 };
typedef struct {
    size_t count;
    char paths[Q_RECENTS][Q_PATH];
} q_recents;

// Database paths are absolute. File-based calls take a short workspace lease.
bool q_remember_db(const char *workspace, const char *provider, const char *path);
bool q_recent_dbs(const char *workspace, const char *provider, q_recents *out);

// Record the workspace path once on connect. Menu reads are separate and
// leave the active connection untouched. Both refuse an open transaction.
struct sqlite3;
bool q_sqlite_remember_workspace(struct sqlite3 *session, const char *path);
bool q_sqlite_workspace_recents(struct sqlite3 *session, q_recents *out);

// Rows are borrowed during the callback. Discard partial output if a read
// fails. An absent scratchpad succeeds with no callback. Empty text clears it.
typedef bool (*q_text_reader)(void *user, int64_t id, const char *sql, size_t bytes);
bool q_load_scratchpad(const char *workspace, const char *provider, const char *path,
                       q_text_reader read, void *user);
// Compare against the last loaded text while holding the write lease.
// An empty previous value means no row. Recording off forbids saving new SQL.
bool q_save_scratchpad(const char *workspace, const char *provider, const char *path,
                       const char *previous, const char *sql);

// Stable workspace codes. A missing policy keeps history indefinitely.
enum q_period { Q_FOREVER, Q_DAY, Q_WEEK, Q_MONTH, Q_QUARTER, Q_HALF_YEAR, Q_YEAR, Q_PERIODS };
typedef struct {
    const char *search;
    int64_t offset;
    bool pins_only;
    // Outputs correspond to the returned rows in callback order.
    bool enabled, more, pinned[Q_HISTORY];
    enum q_period period;
} q_history_page;

// Disabled history returns an empty list and a zero ID for new runs.
// Return up to Q_HISTORY distinct SQL texts, most recently run first.
// Rerunning older SQL gives it a fresh ID. Recall updates last_used in place.
bool q_load_history(const char *workspace, const char *provider, const char *path,
                    q_history_page *page, q_text_reader read, void *user);
// Match the newest exact copy and the pin state the user saw. Changes
// apply to older duplicate copies of that SQL within the same target.
bool q_edit_history(const char *workspace, const char *provider, const char *path,
                    int64_t id, const char *sql, bool was_pinned, bool remove);
bool q_set_retention(const char *workspace, const char *provider, const char *path,
                     enum q_period previous, enum q_period next);
bool q_record_run(const char *workspace, const char *provider, const char *path,
                  const char *sql, int64_t *id);
bool q_touch_run(const char *workspace, const char *provider, const char *path,
                 int64_t id, const char *sql);

#endif
