#include "startup.h"
#include "workspace.h"
#include <os64/args.h>
#include <os64/fmt.h>
#include <os64/io.h>
#include <os64/str.h>

int q_parse_startup(int argc, char **argv, q_startup *out)
{
    static const os64_optspec_t options[] = {
        {.letter='d', .name="database", .takes_value=true, .help="Open FILE as a database"},
        {.letter='s', .name="sql", .takes_value=true, .help="Load FILE as SQL without running it"}
    };
    os64_args_t args;
    os64_args_init(&args, argc, argv, options, sizeof(options)/sizeof(options[0]));
    args.about = "Quarry SQL workbench";
    args.details = "A .sql path opens in the editor. Other paths open databases.";
    *out = (q_startup){0};
    int opt;
    while ((opt = os64_args_next(&args)) != OS64_ARG_END) {
        if (opt == OS64_ARG_HELP || opt == OS64_ARG_ERROR) goto usage;
        const char *path = args.value;
        if (!path || !*path || os64_strlen(path) >= Q_PATH) goto usage;
        if (opt == OS64_ARG_POSITIONAL) {
            const char *dot = os64_strrchr(path, '.');
            opt = dot && os64_streq_nocase(dot, ".sql") ? 's' : 'd';
        }
        const char **slot = opt == 's' ? &out->script : &out->database;
        if (*slot) goto usage;
        *slot = path;
    }
    return 0;
usage:
    if (opt != OS64_ARG_HELP)
        os64_hprintf(OS64_STDERR, "quarry: invalid or duplicate argument: %s\n",
                     args.value ? args.value : "");
    os64_args_help(&args, "quarry [-d database] [-s script] | quarry [database] [script.sql]");
    return opt == OS64_ARG_HELP ? opt : OS64_ARG_ERROR;
}
