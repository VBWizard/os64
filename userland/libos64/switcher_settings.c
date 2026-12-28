#include "os64/switcher_settings.h"
#include "os64/conf.h"
#include "os64/io.h"
#include "os64/mem.h"
#include "os64/str.h"

int os64_switcher_read(os64_switcher_status_t *out)
{
    int64_t fd=os64_open(OS64_SWITCHER_PATH,"r");
    if (fd<0) return -1;
    os64_switcher_status_t state;
    int64_t n=os64_read(fd,&state,sizeof(state));
    os64_close(fd);
    if (n!=sizeof(state) || state.version!=OS64_SWITCHER_VERSION ||
        (state.flags&~OS64_SWITCHER_FLAGS)) return -1;
    *out=state;
    return 0;
}

int os64_switcher_apply(const os64_switcher_status_t *state)
{
    int64_t fd=os64_open(OS64_SWITCHER_PATH,"w");
    if (fd<0) return -1;
    int64_t n=os64_write(fd,state,sizeof(*state));
    os64_close(fd);
    return n==sizeof(*state)?0:-1;
}

typedef struct { uint32_t flags; bool valid; } prefs_t;
static bool setting(const char *key,const char *value,void *user)
{
    prefs_t *p=user;
    if (key && os64_streq(key,"style")) {
        if (os64_streq(value,"gallery")) p->flags|=OS64_SWITCHER_GALLERY;
        else if (os64_streq(value,"classic")) p->flags&=~OS64_SWITCHER_GALLERY;
        else p->valid=false;
    } else if (key && os64_streq(key,"icons")) {
        if (os64_streq(value,"on")) p->flags|=OS64_SWITCHER_ICONS;
        else if (os64_streq(value,"off")) p->flags&=~OS64_SWITCHER_ICONS;
        else p->valid=false;
    } else p->valid=false;
    return p->valid;
}

static bool parse(const char *text,size_t n,void *user)
{
    prefs_t prefs={OS64_SWITCHER_ICONS,true};
    if (os64_conf_parse(text,n,setting,&prefs)<0 || !prefs.valid) return false;
    if (user) *(uint32_t *)user=prefs.flags;
    return true;
}

int os64_switcher_startup(void)
{
    os64_switcher_status_t live;
    if (os64_switcher_read(&live)) return -1;
    if (live.settings_generation) return 0;
    char *text=NULL;
    size_t n=0;
    int64_t rc=os64_conf_find_bytes("switcher.conf",&text,&n);
    if (rc==OS64_CONF_NO_FILE) return 0;
    if (rc<0) return -1;
    bool valid=parse(text,n,&live.flags);
    os64_free(text);
    return valid ? os64_switcher_apply(&live) : -1;
}

int os64_switcher_save(uint32_t flags)
{
    os64_conf_pair_t pairs[]={
        {"style",flags&OS64_SWITCHER_GALLERY?"gallery":"classic"},
        {"icons",flags&OS64_SWITCHER_ICONS?"on":"off"}
    };
    return os64_conf_write_checked("switcher.conf",pairs,2,parse,NULL)<0 ? -1 : 0;
}
