#include "os64/app_icon.h"
#include "os64/conf.h"
#include "os64/mem.h"
#include "os64/str.h"
#include "os64/ui_icon.h"

static void defaults(os64_app_icons_t *map)
{
    map->count=1;
    map->rules[0]=(os64_app_icon_rule_t){.key="app"};
}

static uint32_t lookup(const os64_app_icons_t *map,const char *name)
{
    for (uint32_t i=1;i<map->count;++i)
        if (os64_streq(map->rules[i].name,name)) return i;
    return 0;
}

static bool rule(const char *name,const char *key,void *context)
{
    os64_app_icons_t *map=context;
    if (!name || !*name || os64_strlen(name)>=OS64_SWITCHER_NAME ||
        !os64_ui_icon_key_valid(key)) goto invalid;
    uint32_t i=0;
    if (!os64_streq(name,"*")) {
        for (const char *p=name;*p;++p)
            if (*p=='/' || *p=='*') goto invalid;
        i=lookup(map,name);
        if (!i) {
            if (map->count>=OS64_SWITCHER_ICONS_MAX) goto invalid;
            i=map->count++;
            os64_strcopy(map->rules[i].name,sizeof(map->rules[i].name),name);
        }
    }
    os64_strcopy(map->rules[i].key,sizeof(map->rules[i].key),key);
    return true;

invalid:
    map->count=0;
    return false;
}

bool os64_app_icons_load(os64_app_icons_t *map)
{
    defaults(map);
    char *text=NULL;
    size_t length=0;
    int64_t rc=os64_conf_find_bytes("appicon.conf",&text,&length);
    if (rc==OS64_CONF_NO_FILE) return true;
    bool ok=rc==0 && os64_conf_parse(text,length,rule,map)>=0 && map->count;
    os64_free(text);
    if (!ok) defaults(map);
    return ok;
}

const char *os64_app_icon_key(const os64_app_icons_t *map,const char *path)
{
    const char *name=path;
    for (;*path;++path) if (*path=='/') name=path+1;
    return map->rules[lookup(map,name)].key;
}
