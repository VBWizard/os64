#ifndef QUARRY_WORKSPACE_H
#define QUARRY_WORKSPACE_H

#include <stdbool.h>
#include <stddef.h>

enum { Q_RECENTS = 10, Q_PATH = 256 };
typedef struct {
    size_t count;
    char paths[Q_RECENTS][Q_PATH];
} q_recents;

// Database paths are absolute. The workspace is separate from the target
// session and holds a lease only for the duration of each call.
bool q_remember_db(const char *workspace, const char *provider, const char *path);
bool q_recent_dbs(const char *workspace, const char *provider, q_recents *out);

#endif
