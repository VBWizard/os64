#ifndef QUARRY_PROVIDER_H
#define QUARRY_PROVIDER_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// A provider owns its session, dialect and catalog queries. These snapshots
// contain no borrowed statement data. A future server provider can interpret
// the target as a connection profile and service progress while waiting.
enum { Q_COLUMNS = 16, Q_ROWS = 1000, Q_BYTES = 2 * 1024 * 1024,
       Q_OBJECTS = 512, Q_ERROR = 384 };
typedef struct {
    const char *text;
    bool null;
} q_cell;
typedef struct {
    unsigned columns, rows;
    uint64_t total, changes;
    unsigned statements;
    bool clipped;
    char error[Q_ERROR];
    q_cell heading[Q_COLUMNS], cells[Q_ROWS][Q_COLUMNS];
    size_t used;
    char bytes[Q_BYTES];
} q_result;

typedef struct {
    char label[288], name[256], kind[24];
    bool relation;
} q_object;
typedef struct {
    unsigned count;
    bool clipped;
    char error[Q_ERROR];
    q_object objects[Q_OBJECTS];
} q_catalog;

typedef enum { Q_SQL, Q_DESCRIBE, Q_BEGIN, Q_COMMIT, Q_ROLLBACK } q_operation;
typedef bool (*q_cancel)(void *user);
typedef struct {
    const char *name;
    void *(*connect)(const char *target, bool create, char error[Q_ERROR]);
    void (*disconnect)(void *session);
    bool (*transaction)(void *session);
    void (*catalog)(void *session, q_catalog *catalog);
    // Run synchronously. Poll cancel on this thread without reentering
    // the provider. Finish or release all statements before returning.
    bool (*execute)(void *session, q_operation op, const char *sql,
                    const q_object *object, q_result *result,
                    q_cancel cancel, void *user);
} q_provider;

extern const q_provider q_sqlite;
typedef bool (*q_write)(void *, const char *, size_t);
bool q_csv(const q_result *, q_write, void *);
#endif
