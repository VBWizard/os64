#ifndef OS64_APP_ICON_H
#define OS64_APP_ICON_H

/* Semantic keys are shared by launchers and window owners. Use the executable
 * basename, since a title can change and several windows can share a program. */
typedef enum {
    OS64_APP_GENERIC, OS64_APP_DOCUMENT, OS64_APP_SETTINGS, OS64_APP_FOLDER,
    OS64_APP_BROWSER, OS64_APP_TERMINAL, OS64_APP_PREVIEW, OS64_APP_ICON_COUNT
} os64_app_icon_t;

static inline os64_app_icon_t os64_app_icon(const char *path)
{
    static const struct { const char *name; os64_app_icon_t icon; } apps[] = {
        {"scribe", OS64_APP_DOCUMENT}, {"controlcenter", OS64_APP_SETTINGS},
        {"appearance", OS64_APP_SETTINGS}, {"mousesettings", OS64_APP_SETTINGS},
        {"taskswitcher", OS64_APP_SETTINGS}, {"framestudio", OS64_APP_SETTINGS},
        {"roam", OS64_APP_FOLDER}, {"yonder", OS64_APP_BROWSER},
        {"gterm", OS64_APP_TERMINAL}, {"gview", OS64_APP_PREVIEW}
    };
    const char *name = path;
    for (; *path; ++path) if (*path == '/') name = path+1;
    for (unsigned i=0; i<sizeof(apps)/sizeof(apps[0]); ++i) {
        const char *a=name, *b=apps[i].name;
        while (*a && *a==*b) { ++a; ++b; }
        if (*a==*b) return apps[i].icon;
    }
    return OS64_APP_GENERIC;
}

static inline const char *os64_app_icon_key(os64_app_icon_t icon)
{
    static const char *const keys[OS64_APP_ICON_COUNT] = {
        "app", "file", "settings", "folder", "search", "view-details", "view-preview"
    };
    return keys[(unsigned)icon < OS64_APP_ICON_COUNT ? icon : OS64_APP_GENERIC];
}
#endif
