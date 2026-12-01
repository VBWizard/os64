#include "lookout.h"
#include "os64/conf.h"


layout_t layout = { "T|EWA|C", "TEWACP", true, false, true };
status_t status = { .volume = -1 };

static os64_alert_snapshot_t incoming;

int module_from_key(char key)
{
    for (int i = 0; i < MODULE_COUNT; ++i)
        if (modules[i].key == key) return i;
    return key == '|' ? DIVIDER : -1;
}

bool module_enabled(const layout_t *cfg, enum module mod)
{
    return os64_strchr(cfg->enabled, modules[mod].key) != NULL;
}

static bool valid_sequence(const char *str, bool strip)
{
    if (os64_strlen(str) > (strip ? LOOKOUT_SLOTS : MODULE_COUNT)) return false;
    int seen = 0;
    for (; *str; ++str) {
        int mod = module_from_key(*str);
        if (mod == DIVIDER && strip) continue;
        if (mod < 0 || mod >= MODULE_COUNT || (strip && !modules[mod].compact) ||
            (seen & (1 << mod))) return false;
        if (strip && !seen && mod != TOWER) return false;
        seen |= 1 << mod;
    }
    return !strip || (seen & (1 << TOWER));
}

static bool config_line(const char *key, const char *value, void *user)
{
    layout_t *cfg = user;
    if (os64_streq(key, "order") && valid_sequence(value, true))
        os64_strcopy(cfg->order, sizeof(cfg->order), value);
    if (os64_streq(key, "modules") && valid_sequence(value, false))
        os64_strcopy(cfg->enabled, sizeof(cfg->enabled), value);
    if (os64_streq(key, "modules") && os64_streq(value, "none")) cfg->enabled[0] = 0;
    bool on = os64_streq_nocase(value, "on");
    if (on || os64_streq_nocase(value, "off")) {
        if (os64_streq(key, "stay_on_top")) cfg->pinned = on;
        if (os64_streq(key, "switcher")) cfg->switcher = on;
        if (os64_streq(key, "alert_sounds")) cfg->sounds = on;
    }
    return true;
}

void lookout_load(void)
{
    os64_conf_find_read("lookout.conf", config_line, &layout, NULL, 0);
}

bool lookout_save(const layout_t *draft)
{
    os64_conf_pair_t pairs[] = {
        {"order", draft->order}, {"modules", draft->enabled[0] ? draft->enabled : "none"},
        {"stay_on_top", draft->pinned ? "on" : "off"},
        {"switcher", draft->switcher ? "on" : "off"},
        {"alert_sounds", draft->sounds ? "on" : "off"}
    };
    return os64_conf_write("lookout.conf", pairs, sizeof(pairs)/sizeof(*pairs)) == 0;
}

bool lookout_write(const char *path, const void *data, size_t len)
{
    int64_t fd = os64_open(path, "w");
    if (fd < 0) return false;
    int64_t n = os64_write(fd, data, len);
    os64_close(fd);
    return n == (int64_t)len;
}

static int read_bytes(const char *path, void *dst, size_t size)
{
    int64_t fd = os64_open(path, "r");
    if (fd < 0) return -1;
    size_t used = 0;
    while (used < size) {
        int64_t n = os64_read(fd, (char *)dst + used, size-used);
        if (n <= 0) {
            if (n < 0) { os64_close(fd); return -1; }
            break;
        }
        used += (size_t)n;
    }
    os64_close(fd);
    return (int)used;
}

static void read_network(void)
{
    int64_t dir=os64_opendir("/sys/net");
    os64_dirent_t entry;
    int64_t rc=-1;
    bool read_failed=false;
    status.link=false;
    status.ethernet[0]=0;
    while (dir>=0 && (rc=os64_readdir(dir,&entry))==1) {
        const char *name=entry.name;
        // Skip loopback and avoid generating known system reports on every poll.
        // A link line identifies adapters among the remaining entries.
        if ((entry.flags & OS64_DE_DIR) || os64_streq(name,"lo") || os64_streq(name,"wifi") ||
            os64_streq(name,"tcp") || os64_streq(name,"ip") || os64_streq(name,"dhcp") ||
            os64_streq(name,"knet")) continue;
        char path[320], report[512];
        os64_snprintf(path,sizeof(path),"/sys/net/%s",name);
        int n=read_bytes(path,report,sizeof(report)-1);
        if (n<0) { read_failed=true; continue; }
        report[n]=0;
        const char *link=NULL;
        for (char *line=report; line; ) {
            char *next=os64_strchr(line,'\n');
            if (next) *next++=0;
            if (os64_strlen(line)>=5 && !os64_memcmp(line,"link:",5)) link="unavailable";
            if (os64_streq(line,"link: down")) link="down";
            if (os64_streq(line,"link: up") || (os64_strlen(line)>=9 && !os64_memcmp(line,"link: up,",9))) {
                link="up";
                status.link=true;
            }
            line=next;
        }
        if (!link) continue;
        size_t used=os64_strlen(status.ethernet);
        os64_snprintf(status.ethernet+used,sizeof(status.ethernet)-used,"%s%s %s",used?", ":"",name,link);
    }
    if (dir>=0) os64_close(dir);
    if (!status.ethernet[0])
        os64_strcopy(status.ethernet,sizeof(status.ethernet),(rc<0 || read_failed)?"Unavailable":"No adapter");
}

static void read_mounts(void)
{
    static char mounts[8192];
    int n = read_bytes("/sys/mounts", mounts, sizeof(mounts)-1);
    status.readonly[0] = 0;
    if (n < 0) { os64_strcopy(status.readonly, sizeof(status.readonly), "Mount status unavailable"); return; }
    mounts[n] = 0;
    for (char *line = mounts, *next; line && *line; line = next) {
        next = os64_strchr(line, '\n');
        if (next) *next++ = 0;
        char *fields[7], *word = line;
        unsigned i = 0;
        while (i < 7 && *word) {
            while (*word == ' ') ++word;
            fields[i++] = word;
            while (*word && *word != ' ') ++word;
            if (*word) *word++ = 0;
        }
        if (i != 7 || !os64_streq(fields[1],"ext2") || !os64_streq(fields[6],"ro")) continue;
        os64_unescape_field(fields[0]);
        size_t len = os64_strlen(status.readonly);
        os64_snprintf(status.readonly+len,sizeof(status.readonly)-len,"%s%s",
                      len ? ", " : "Read-only: ", fields[0]);
    }
}

static void read_clock(void)
{
    os64_date_t date;
    if (os64_date_now(&date,NULL) == 0) {
        os64_snprintf(status.clock,sizeof(status.clock),"%02d:%02d",date.hour,date.minute);
        os64_snprintf(status.date,sizeof(status.date),"%04d-%02d-%02d",date.year,date.month,date.day);
    }
}

static void read_wifi(void)
{
    char report[160];
    int n = read_bytes("/sys/net/wifi", report, sizeof(report)-1);
    report[n < 0 ? 0 : n] = 0;
    char *end = os64_strchr(report,'\n');
    if (end) *end = 0;
    const char *value = os64_streq(report,"phase: absent") ? "No adapter" :
                        os64_streq(report,"phase: disabled") ? "Driver disabled" : "Association unavailable";
    os64_strcopy(status.wifi,sizeof(status.wifi),value);
}

static void read_audio(void)
{
    char level[12];
    int n = read_bytes("/dev/volume", level, sizeof(level)-1);
    level[n < 0 ? 0 : n] = 0;
    status.volume = n > 0 ? os64_atoi(level) : -1;
}

static void read_alerts(void)
{
    status.alerts_available = read_bytes("/dev/alerts",&incoming,sizeof(incoming)) == sizeof(incoming)
                           && incoming.count <= OS64_ALERT_CAPACITY;
    if (status.alerts_available) {
        status.history = incoming;
        status.pending = incoming.expired_pending;
        for (size_t i = 0; i < incoming.count; ++i)
            status.pending += !incoming.entries[i].acknowledged;
    }
}

const module_info_t modules[MODULE_COUNT] = {
    [TOWER] = {"Alerts", 'T', tower_slot, alerts_section, read_alerts},
    [WIRED] = {"Ethernet", 'E', wired_slot, wired_section, read_network},
    [WIFI]  = {"Wi-Fi", 'W', wifi_slot, wifi_section, read_wifi},
    [AUDIO] = {"Audio", 'A', audio_slot, audio_section, read_audio},
    [CLOCK] = {"Clock", 'C', clock_slot, clock_section, read_clock},
    [POWER] = {"Power", 'P', NULL, power_section, NULL}
};

void lookout_refresh(bool mounts)
{
    if (!module_enabled(&layout,TOWER)) status.pending=0;
    for (int i=0;i<MODULE_COUNT;++i)
        if (modules[i].refresh && module_enabled(&layout,i)) modules[i].refresh();
    if (mounts && module_enabled(&layout,TOWER)) read_mounts();
}
