#ifndef QUARRY_STARTUP_H
#define QUARRY_STARTUP_H

typedef struct {
    const char *database;
    const char *script;
} q_startup;

// Paths borrow argv. Returns zero, OS64_ARG_HELP or OS64_ARG_ERROR.
int q_parse_startup(int argc, char **argv, q_startup *out);
#endif
