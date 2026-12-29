// settings.c — yonder's Settings window (settings.h).

#include <stddef.h>

#include "settings.h"
#include "census.h"
#include "download.h"
#include "agent.h"
#include "os64/conf.h"
#include "os64/fmt.h"
#include "os64/gui.h"
#include "os64/io.h"
#include "os64/mem.h"
#include "os64/proc.h"
#include "os64/str.h"
#include "os64/ui_settings.h"

#define CONF_NAME "yonder.conf"
#define CONF_AGENT "agent"
#define CONF_SCRIPTS "scripts"
#define CONF_CACHE "cache"
#define CONF_CACHE_DIR "cache_dir"
#define CONF_CACHE_MB "cache_mb"

#define CONF_ZOOM "zoom"
#define CONF_DIAGNOSTICS "diagnostics"
#define CONF_KEEP_PAGES "keep_pages"
#define CONF_DIAGNOSTICS_NETWORK "diagnostics_network"
#define CONF_APPEARANCE "appearance"
#define CONF_SCRIPT_SECONDS "script_seconds"
#define CONF_SCRIPT_MEMORY_MB "script_memory_mb"
#define CONF_PAGE_MEMORY_MB "page_memory_mb"
#define CONF_CENSUS "census"
#define CONF_ANIMATIONS "animations"
#define CONF_MOTION "motion"
#define CONF_MODERN "modern"
#define CONF_SHADOW_DOM "shadow_dom"
#define CONF_RANGES "ranges"
#define CONF_PLANES "planes"
#define CONF_MSE "mse"
#define CONF_FRAMES "frames"
#define CONF_WEB_AUDIO "web_audio"
#define CONF_LEDGER "ledger"
#define CONF_PROFILE "profile"
#define CONF_DOWNLOADS "downloads"
#define CONF_COOKIES "cookies"
#define CONF_POPUPS "popups"

// The list's height, in rows; the dialog's rows are a line of words, the
// list, field, cache row, zoom row, the page-script switch with the
// script time limit beside it, the animations' two switches, the
// modern switch with Clear page storage beside it, the cookies' two
// switches with Clear cookies beside them, and the windows' two switches.
// Cache usage appears on
// the dialog's status line; a body
// must fit the helper's window, which is sized for this many rows and no
// more.
#define LIST_ROWS 6
#define BODY_ROWS (LIST_ROWS + 9)

// Whole-percent zoom limits; yonder's keyboard steps lie between them.
#define ZOOM_MIN 25
#define ZOOM_MAX 500

static struct {
    os64_ui_settings_t d;
    os64_ui_widget_t heading;
    os64_ui_listbox_t list;
    os64_ui_textfield_t field;
    char field_buf[YONDER_AGENT_MAX];
    void (*use)(const char *agent, bool scripts, uint32_t script_seconds);
    os64_ui_checkbox_t scripts;
    // "Script time limit: [----o----] 5 s", beside the switch: the slider,
    // and its value in words.
    os64_ui_widget_t limit_words, limit_value;
    os64_ui_slider_t limit;
    char limit_text[16];
    way_cache_t *cache;
    bool usable;                    // the cache has a directory it can keep things in
    os64_ui_checkbox_t keep;
    os64_ui_textfield_t size;       // megabytes the cache may hold
    char size_buf[8];
    os64_ui_widget_t mb, empty;
    os64_ui_widget_t zoom_words, percent;
    os64_ui_textfield_t zoom;       // the default zoom, in whole percent
    char zoom_buf[8];
    void (*zoom_use)(uint32_t thousandths);
    // Dark pages, at the zoom row's right end.
    os64_ui_checkbox_t dark;
    void (*dark_use)(bool dark);
    // Run animations and Reduce motion, on a row of their own.
    os64_ui_checkbox_t run, reduce;
    void (*motion_use)(bool run, bool reduce);
    // The Modern Web arc's surface, on a row of its own.
    os64_ui_checkbox_t modern;
    void (*modern_use)(bool modern);
    // "Clear page storage", at the modern row's right end: it acts at once
    // (yonder_settings_on_clear_storage), as Empty the cache does.
    os64_ui_widget_t clear;
    void (*clear_storage)(char *line, size_t cap);
    // Cookies, on a row of their own: whether any are taken, and whether
    // they outlive the window (`cookies = on | session | off`, the second
    // switch meaning nothing while the first is off); "Clear cookies" at
    // its right end acts at once.
    os64_ui_checkbox_t accept, outlive;
    void (*cookies_use)(yonder_cookies_mode_t mode);
    os64_ui_widget_t clear_cookies;
    void (*clear_jar)(char *line, size_t cap);
    // Why the cookie file is not kept, NULL while it is (opening_say).
    const char *(*cookies_problem)(void);
    // Windows a page asks for, on a row of their own: whether any open, and
    // whether each is asked about (`popups = allow | ask | off`, the second
    // switch meaning nothing while the first is off).
    os64_ui_checkbox_t windows, ask;
    void (*popups_use)(yonder_popups_t popups);
} s;

// Every typed agent ever applied, newest first (yonder_agent_keep).
typedef struct Kept {
    struct Kept *next;
    char agent[];
} Kept;
static Kept *s_kept;

const char *yonder_agent_keep(const char *agent)
{
    for (size_t i = 0; i < yonder_agent_npresets(); i++)
        if (os64_streq(agent, yonder_agent_preset(i)->agent))
            return yonder_agent_preset(i)->agent;
    for (Kept *k = s_kept; k != NULL; k = k->next)
        if (os64_streq(agent, k->agent))
            return k->agent;
    size_t n = os64_strlen(agent) + 1;
    Kept *k = os64_malloc(sizeof(*k) + n);
    if (k == NULL)
        return NULL;
    os64_memcpy(k->agent, agent, n);
    k->next = s_kept;
    s_kept = k;
    return k->agent;
}

void yonder_agents_release(void)
{
    while (s_kept != NULL) {
        Kept *k = s_kept;
        s_kept = k->next;
        os64_free(k);
    }
}

bool yonder_settings_saved_dark(void)
{
    char value[8];
    return os64_conf_get(CONF_NAME, CONF_APPEARANCE, value, sizeof(value)) == 0 &&
           os64_streq_nocase(value, "dark");
}

bool yonder_settings_saved_animations(void)
{
    char value[8];
    return !(os64_conf_get(CONF_NAME, CONF_ANIMATIONS, value, sizeof(value)) == 0 &&
             os64_streq_nocase(value, "off"));
}

bool yonder_settings_saved_reduce_motion(void)
{
    char value[16];
    return os64_conf_get(CONF_NAME, CONF_MOTION, value, sizeof(value)) == 0 &&
           os64_streq_nocase(value, "reduce");
}

bool yonder_settings_saved_modern(const char **refused)
{
    char value[8];
    if (refused != NULL)
        *refused = NULL;
    int64_t rc = os64_conf_get(CONF_NAME, CONF_MODERN, value, sizeof(value));
    if (rc == OS64_CONF_NO_FILE || rc == OS64_CONF_NO_KEY)
        return true;
    if (rc == 0 && os64_streq_nocase(value, "off"))
        return false;
    if (rc != 0 || !os64_streq_nocase(value, "on")) {
        static const char kRefused[] = "yonder.conf's modern is not on or off; the modern web surface is on.";
        os64_debug_log("yonder: yonder.conf's modern is not on or off; using on");
        if (refused != NULL)
            *refused = kRefused;
    }
    return true;
}

bool yonder_settings_saved_shadow_dom(void)
{
    char value[8];
    return os64_conf_get(CONF_NAME, CONF_SHADOW_DOM, value, sizeof(value)) != 0 ||
           !os64_streq_nocase(value, "off");
}

bool yonder_settings_saved_ranges(void)
{
    char value[8];
    return os64_conf_get(CONF_NAME, CONF_RANGES, value, sizeof(value)) != 0 || !os64_streq_nocase(value, "off");
}

bool yonder_settings_saved_planes(void)
{
    char value[8];
    return os64_conf_get(CONF_NAME, CONF_PLANES, value, sizeof(value)) != 0 || !os64_streq_nocase(value, "off");
}

bool yonder_settings_saved_mse(void)
{
    char value[8];
    return os64_conf_get(CONF_NAME, CONF_MSE, value, sizeof(value)) == 0 && os64_streq_nocase(value, "on");
}

static const char *popups_word(yonder_popups_t popups)
{
    return popups == YONDER_POPUPS_OFF ? "off" : popups == YONDER_POPUPS_ALLOW ? "allow" : "ask";
}

yonder_popups_t yonder_settings_saved_popups(const char **refused)
{
    char value[8];
    if (refused != NULL)
        *refused = NULL;
    int64_t rc = os64_conf_get(CONF_NAME, CONF_POPUPS, value, sizeof(value));
    if (rc == OS64_CONF_NO_FILE || rc == OS64_CONF_NO_KEY)
        return YONDER_POPUPS_ASK;
    if (rc == 0 && os64_streq_nocase(value, "allow"))
        return YONDER_POPUPS_ALLOW;
    if (rc == 0 && os64_streq_nocase(value, "off"))
        return YONDER_POPUPS_OFF;
    if (rc == 0 && os64_streq_nocase(value, "ask"))
        return YONDER_POPUPS_ASK;
    const char *said = rc == 0 ? "yonder.conf's popups is not allow, ask or off; each window a page asks for is asked about."
                               : "yonder.conf's popups could not be read; each window a page asks for is asked about.";
    os64_debug_log(said);
    if (refused != NULL)
        *refused = said;
    return YONDER_POPUPS_ASK;
}

bool yonder_settings_saved_frames(void)
{
    char value[8];
    return os64_conf_get(CONF_NAME, CONF_FRAMES, value, sizeof(value)) == 0 && os64_streq_nocase(value, "on");
}

bool yonder_settings_saved_web_audio(void)
{
    char value[8];
    return os64_conf_get(CONF_NAME, CONF_WEB_AUDIO, value, sizeof(value)) == 0 &&
           os64_streq_nocase(value, "on");
}

bool yonder_settings_saved_scripts(void)
{
    char value[8];
    return os64_conf_get(CONF_NAME, CONF_SCRIPTS, value, sizeof(value)) == 0 &&
           os64_streq(value, "on");
}

yonder_ledger_t yonder_settings_saved_ledger(void)
{
    char value[16];
    if (os64_conf_get(CONF_NAME, CONF_LEDGER, value, sizeof(value)) != 0)
        return YONDER_LEDGER_OFF;
    return os64_streq_nocase(value, "profile") ? YONDER_LEDGER_PROFILE
         : os64_streq_nocase(value, "on") ? YONDER_LEDGER_ON : YONDER_LEDGER_OFF;
}

uint32_t yonder_settings_saved_script_seconds(void)
{
    char v[16];
    uint64_t seconds;
    if (os64_conf_get(CONF_NAME, CONF_SCRIPT_SECONDS, v, sizeof(v)) != 0)
        return YONDER_SCRIPT_SECONDS_DEFAULT;
    if (!os64_parse_u64(v, &seconds) || seconds < YONDER_SCRIPT_SECONDS_MIN ||
        seconds > YONDER_SCRIPT_SECONDS_MAX) {
        os64_debug_log("yonder: yonder.conf's script_seconds is not 1 to 60; using 5");
        return YONDER_SCRIPT_SECONDS_DEFAULT;
    }
    return (uint32_t)seconds;
}

uint32_t yonder_settings_saved_script_memory_mb(void)
{
    char v[16];
    uint64_t mb;
    if (os64_conf_get(CONF_NAME, CONF_SCRIPT_MEMORY_MB, v, sizeof(v)) != 0)
        return YONDER_SCRIPT_MEMORY_MB_DEFAULT;
    if (!os64_parse_u64(v, &mb) || mb < YONDER_SCRIPT_MEMORY_MB_MIN || mb > YONDER_SCRIPT_MEMORY_MB_MAX) {
        os64_debug_log("yonder: yonder.conf's script_memory_mb is not 16 to 2048; using 512");
        return YONDER_SCRIPT_MEMORY_MB_DEFAULT;
    }
    return (uint32_t)mb;
}

uint32_t yonder_settings_saved_page_memory_mb(void)
{
    char v[16];
    uint64_t mb;
    if (os64_conf_get(CONF_NAME, CONF_PAGE_MEMORY_MB, v, sizeof(v)) != 0)
        return YONDER_PAGE_MEMORY_MB_DEFAULT;
    if (!os64_parse_u64(v, &mb) || mb < YONDER_PAGE_MEMORY_MB_MIN || mb > YONDER_PAGE_MEMORY_MB_MAX) {
        os64_debug_log("yonder: yonder.conf's page_memory_mb is not 64 to 4096; using 1024");
        return YONDER_PAGE_MEMORY_MB_DEFAULT;
    }
    return (uint32_t)mb;
}

yonder_page_memory_t yonder_page_memory_split(uint32_t mb)
{
    size_t ninth = ((size_t)mb << 20) / 9;
    return (yonder_page_memory_t){.tree = 2 * ninth, .layout = 2 * ninth, .cascade = 3 * ninth, .dom = 2 * ninth};
}

typedef struct {
    const char *host;
    bool censused;
} CensusAsk;

static bool census_line(const char *key, const char *value, void *user)
{
    CensusAsk *ask = user;
    if (key != NULL && os64_streq_nocase(key, CONF_CENSUS) && yonder_census_matches(value, ask->host))
        ask->censused = true;
    return true;
}

bool yonder_settings_censused(const char *host)
{
    CensusAsk ask = {host, false};
    if (host == NULL) return false;
    os64_conf_find_read(CONF_NAME, census_line, &ask, NULL, 0);
    return ask.censused;
}

bool yonder_settings_saved_agent(char *out, size_t cap)
{
    int64_t rc = os64_conf_get(CONF_NAME, CONF_AGENT, out, cap);
    if (rc == OS64_CONF_NO_FILE || rc == OS64_CONF_NO_KEY)
        return false;
    if (rc != 0 || !yonder_agent_valid(out)) {
        os64_debug_log("yonder: yonder.conf's agent is unreadable or not an agent; using yonder's");
        return false;
    }
    return true;
}

// A whole percent from ZOOM_MIN to ZOOM_MAX, in thousandths; 0 for
// anything else.
static uint32_t zoom_of(const char *percent)
{
    uint64_t pct;
    if (!os64_parse_u64(percent, &pct) || pct < ZOOM_MIN || pct > ZOOM_MAX)
        return 0;
    return (uint32_t)pct * 10;
}

uint32_t yonder_settings_saved_zoom(void)
{
    char v[16];
    if (os64_conf_get(CONF_NAME, CONF_ZOOM, v, sizeof(v)) != 0)
        return 1000;
    uint32_t zoom = zoom_of(v);
    if (zoom == 0)
        os64_debug_log("yonder: yonder.conf's zoom is not a percent from 25 to 500; using 100");
    return zoom != 0 ? zoom : 1000;
}

bool yonder_settings_saved_diagnostics(char *out, size_t cap)
{
    int64_t rc = os64_conf_get(CONF_NAME, CONF_DIAGNOSTICS, out, cap);
    if (rc == OS64_CONF_NO_FILE || rc == OS64_CONF_NO_KEY)
        return false;
    size_t n = rc == 0 ? os64_strlen(out) : 0;
    while (n > 1 && out[n - 1] == '/')
        out[--n] = '\0';
    if (n == 0 || out[0] != '/') {
        os64_debug_log("yonder: yonder.conf's diagnostics is not a directory's full path; no page files");
        return false;
    }
    return true;
}

// A folder setting: `key`'s full path into `out` without a trailing slash,
// or `fallback` when it is absent, unreadable, too long or not a full path.
// NULL when the setting stands as written or is absent; else the sentence
// saying what was used instead, written into `said`.
static const char *folder_setting(const char *key, const char *fallback, char *out, size_t cap,
                                  char *said, size_t said_cap)
{
    int64_t rc = os64_conf_get(CONF_NAME, key, out, cap);
    if (rc == OS64_CONF_NO_FILE || rc == OS64_CONF_NO_KEY) {
        os64_strcopy(out, cap, fallback);
        return NULL;
    }
    if (rc != 0) {
        if (rc == OS64_CONF_TRUNCATED)
            os64_snprintf(said, said_cap, "yonder.conf's %s is too long for a path; using %s.", key, fallback);
        else
            os64_snprintf(said, said_cap, "yonder.conf could not be read for its %s; using %s.", key, fallback);
        os64_debug_log(said);
        os64_strcopy(out, cap, fallback);
        return said;
    }
    size_t n = os64_strlen(out);
    while (n > 1 && out[n - 1] == '/')
        out[--n] = '\0';
    if (n == 0 || out[0] != '/') {
        os64_snprintf(said, said_cap, "yonder.conf's %s is not a folder's full path; using %s.", key, fallback);
        char logged[160];
        os64_snprintf(logged, sizeof(logged), "yonder: %s", said);
        os64_debug_log(logged);
        os64_strcopy(out, cap, fallback);
        return said;
    }
    return NULL;
}

const char *yonder_settings_saved_profile(char *out, size_t cap)
{
    static char said[160];
    return folder_setting(CONF_PROFILE, YONDER_PROFILE_DEFAULT, out, cap, said, sizeof(said));
}

const char *yonder_settings_saved_downloads(char *out, size_t cap)
{
    static char said[160];
    return folder_setting(CONF_DOWNLOADS, YONDER_DOWNLOADS_DEFAULT, out, cap, said, sizeof(said));
}

yonder_cookies_mode_t yonder_settings_saved_cookies(const char **refused)
{
    char value[16];
    yonder_cookies_mode_t mode = YONDER_COOKIES_ON;
    if (refused != NULL)
        *refused = NULL;
    int64_t rc = os64_conf_get(CONF_NAME, CONF_COOKIES, value, sizeof(value));
    if (rc == OS64_CONF_NO_FILE || rc == OS64_CONF_NO_KEY)
        return mode;
    if (rc != 0 || !yonder_cookies_mode_of(value, &mode)) {
        static const char kRefused[] = "yonder.conf's cookies is not on, session or off; cookies are kept.";
        os64_debug_log("yonder: yonder.conf's cookies is not on, session or off; using on");
        if (refused != NULL)
            *refused = kRefused;
        return YONDER_COOKIES_ON;
    }
    return mode;
}

bool yonder_settings_saved_keep_pages(void)
{
    char value[8];
    int64_t rc = os64_conf_get(CONF_NAME, CONF_KEEP_PAGES, value, sizeof(value));
    if (rc == OS64_CONF_NO_FILE || rc == OS64_CONF_NO_KEY)
        return false;
    if (rc == 0 && os64_streq_nocase(value, "on"))
        return true;
    if (rc != 0 || !os64_streq_nocase(value, "off"))
        os64_debug_log("yonder: yonder.conf's keep_pages is neither on nor off; pages are not kept");
    return false;
}

bool yonder_settings_saved_diagnostics_network(void)
{
    char value[8];
    int64_t rc = os64_conf_get(CONF_NAME, CONF_DIAGNOSTICS_NETWORK, value, sizeof(value));
    if (rc == OS64_CONF_NO_FILE || rc == OS64_CONF_NO_KEY)
        return false;
    if (rc == 0 && os64_streq_nocase(value, "on"))
        return true;
    if (rc != 0 || !os64_streq_nocase(value, "off"))
        os64_debug_log("yonder: yonder.conf's diagnostics_network is neither on nor off; messages are not kept");
    return false;
}

way_cache_t *yonder_settings_cache_open(void)
{
    char dir[OS64_PATH_MAX], v[32];
    if (os64_conf_get(CONF_NAME, CONF_CACHE_DIR, dir, sizeof(dir)) != 0 || dir[0] != '/')
        os64_strcopy(dir, sizeof(dir), WAY_CACHE_DIR);
    uint64_t mb = WAY_CACHE_MB_DEFAULT;
    if (os64_conf_get(CONF_NAME, CONF_CACHE_MB, v, sizeof(v)) == 0 &&
        (!os64_parse_u64(v, &mb) || mb == 0 || mb > WAY_CACHE_MB_MAX)) {
        os64_debug_log("yonder: yonder.conf's cache_mb is not a size from 1 to 65536; using 256");
        mb = WAY_CACHE_MB_DEFAULT;
    }
    way_cache_t *cache = way_cache_open(dir, mb * 1024 * 1024);
    if (cache != NULL && os64_conf_get(CONF_NAME, CONF_CACHE, v, sizeof(v)) == 0 &&
        os64_streq_nocase(v, "off"))
        way_cache_enable(cache, false);
    return cache;
}

// What the cache holds, on the dialog's status line, and whether it can
// hold anything at all.
static void holds_say(void)
{
    way_cache_stats_t st = {0};
    if (s.cache != NULL)
        way_cache_stats(s.cache, &st);
    s.usable = st.usable;
    char line[160];
    if (s.cache == NULL) {
        os64_strcopy(line, sizeof(line), "There was no memory for a cache.");
    } else if (!st.usable) {
        os64_snprintf(line, sizeof(line), "The cache cannot be kept: %s cannot be made or written.",
                      way_cache_dir(s.cache));
    } else {
        char size[32];
        yonder_download_size(st.bytes, size, sizeof(size));
        os64_snprintf(line, sizeof(line),
                      "The cache holds %d files, %s of %lu MB; this window took %lu from it.",
                      (int)st.entries, size, (unsigned long)(st.cap / (1024 * 1024)),
                      (unsigned long)(st.hits + st.confirmed + st.stale));
    }
    os64_ui_settings_report(&s.d, line);
}

// The dialog's status line as it opens: what the cache holds, or, when the
// cookie file is not kept, why. A login lost at the next restart is the
// worse news, and yonder's own status line says it only once, where the
// next page writes over it.
static void opening_say(void)
{
    holds_say();
    const char *problem = s.cookies_problem != NULL ? s.cookies_problem() : NULL;
    if (problem != NULL)
        os64_ui_settings_report(&s.d, problem);
}

static void emptied(os64_ui_widget_t *w, void *user)
{
    (void)w;
    (void)user;
    if (s.cache == NULL)
        return;
    char line[160];
    os64_snprintf(line, sizeof(line), "Emptied the cache: %d files gone.",
                  (int)way_cache_clear(s.cache));
    os64_ui_settings_report(&s.d, line);
}

// ── The dialog ──────────────────────────────────────────────────────────

static const char *preset_label(size_t i, void *user)
{
    (void)user;
    const yonder_agent_preset_t *p = yonder_agent_preset(i);
    return p != NULL ? p->name : "";
}

static void picked(os64_ui_listbox_t *list, void *user)
{
    (void)user;
    const yonder_agent_preset_t *p = list->selected >= 0 ? yonder_agent_preset((size_t)list->selected)
                                                        : NULL;
    if (p != NULL)
        os64_ui_textfield_set(&s.d.ui, &s.field, p->agent);
}

static void place(os64_ui_widget_t *w, os64_gui_rect_t r, bool staged)
{
    if (staged)
        os64_ui_widget_stage_bounds(w, r);
    else
        w->bounds = r;
}

static bool arrange(os64_ui_settings_t *d, os64_gui_rect_t b, int32_t row, bool staged)
{
    // The cache's row reads as a sentence — the box, its size, "MB" — with
    // the button at its right, and the zoom's as one too. Each field is as
    // wide as the largest number it takes.
    int32_t widths[8];
    const char *words[] = {s.heading.text, s.keep.w.text, s.empty.text,    s.mb.text,
                           "65536",        s.zoom_words.text, s.percent.text, "500"};
    for (size_t i = 0; i < sizeof(words) / sizeof(words[0]); i++)
        if (os64_ui_text_measure(&d->ui, OS64_FONT_ROLE_UI, words[i], os64_strlen(words[i]),
                                 &widths[i]) ||
            widths[i] > b.w)
            return false;
    int32_t box = widths[1] + 2 * row, size = widths[4] + row, mb = widths[3] + row / 2;
    int32_t button = widths[2] + 2 * row;
    if (box + size + mb + row + button > b.w)
        return false;
    int32_t last = b.y + (LIST_ROWS + 2) * row;
    place(&s.heading, (os64_gui_rect_t){b.x, b.y, b.w, row}, staged);
    place(&s.list.w, (os64_gui_rect_t){b.x, b.y + row, b.w, LIST_ROWS * row}, staged);
    place(&s.field.w, (os64_gui_rect_t){b.x, b.y + (LIST_ROWS + 1) * row, b.w, row}, staged);
    place(&s.keep.w, (os64_gui_rect_t){b.x, last, box, row}, staged);
    place(&s.size.w, (os64_gui_rect_t){b.x + box, last, size, row}, staged);
    place(&s.mb, (os64_gui_rect_t){b.x + box + size + row / 2, last, mb, row}, staged);
    place(&s.empty, (os64_gui_rect_t){b.x + b.w - button, last, button, row}, staged);
    int32_t words_w = widths[5] + row / 2, field = widths[7] + row, zoom_y = last + row;
    if (words_w + field + widths[6] + row > b.w)
        return false;
    place(&s.zoom_words, (os64_gui_rect_t){b.x, zoom_y, words_w, row}, staged);
    place(&s.zoom.w, (os64_gui_rect_t){b.x + words_w, zoom_y, field, row}, staged);
    place(&s.percent, (os64_gui_rect_t){b.x + words_w + field + row / 2, zoom_y,
                                        widths[6] + row / 2, row}, staged);
    int32_t dark_w = 0;
    if (os64_ui_text_measure(&d->ui, OS64_FONT_ROLE_UI, s.dark.w.text, os64_strlen(s.dark.w.text),
                             &dark_w))
        return false;
    dark_w += 2 * row;
    if (words_w + field + widths[6] + row + dark_w > b.w)
        return false;
    place(&s.dark.w, (os64_gui_rect_t){b.x + b.w - dark_w, zoom_y, dark_w, row}, staged);
    // The switch, and on the same row its time limit: "Script time limit:",
    // the slider, and the number it is at.
    int32_t switch_w = 0, limit_words = 0, limit_value = 0;
    if (os64_ui_text_measure(&d->ui, OS64_FONT_ROLE_UI, s.scripts.w.text,
                             os64_strlen(s.scripts.w.text), &switch_w) ||
        os64_ui_text_measure(&d->ui, OS64_FONT_ROLE_UI, s.limit_words.text,
                             os64_strlen(s.limit_words.text), &limit_words) ||
        os64_ui_text_measure(&d->ui, OS64_FONT_ROLE_UI, "60 s", 4, &limit_value))
        return false;
    switch_w += 2 * row;
    limit_words += row / 2;
    limit_value += row;
    int32_t slider = b.w - switch_w - limit_words - limit_value;
    if (slider < 3 * row)
        return false;
    int32_t script_y = last + 2 * row, at = b.x;
    place(&s.scripts.w, (os64_gui_rect_t){at, script_y, switch_w, row}, staged);
    at += switch_w;
    place(&s.limit_words, (os64_gui_rect_t){at, script_y, limit_words, row}, staged);
    at += limit_words;
    place(&s.limit.w, (os64_gui_rect_t){at, script_y, slider, row}, staged);
    at += slider;
    place(&s.limit_value, (os64_gui_rect_t){at + row / 2, script_y, limit_value - row / 2, row}, staged);
    // The animations' switches, side by side.
    int32_t run_w = 0, reduce_w = 0;
    if (os64_ui_text_measure(&d->ui, OS64_FONT_ROLE_UI, s.run.w.text, os64_strlen(s.run.w.text),
                             &run_w) ||
        os64_ui_text_measure(&d->ui, OS64_FONT_ROLE_UI, s.reduce.w.text,
                             os64_strlen(s.reduce.w.text), &reduce_w))
        return false;
    run_w += 2 * row;
    reduce_w += 2 * row;
    if (run_w + row + reduce_w > b.w)
        return false;
    int32_t motion_y = last + 3 * row;
    place(&s.run.w, (os64_gui_rect_t){b.x, motion_y, run_w, row}, staged);
    place(&s.reduce.w, (os64_gui_rect_t){b.x + run_w + row, motion_y, reduce_w, row}, staged);
    int32_t modern_w = 0, clear_w = 0;
    if (os64_ui_text_measure(&d->ui, OS64_FONT_ROLE_UI, s.modern.w.text, os64_strlen(s.modern.w.text),
                             &modern_w) ||
        os64_ui_text_measure(&d->ui, OS64_FONT_ROLE_UI, s.clear.text, os64_strlen(s.clear.text), &clear_w) ||
        modern_w + 2 * row + row + clear_w + 2 * row > b.w)
        return false;
    clear_w += 2 * row;
    place(&s.modern.w, (os64_gui_rect_t){b.x, last + 4 * row, modern_w + 2 * row, row}, staged);
    place(&s.clear, (os64_gui_rect_t){b.x + b.w - clear_w, last + 4 * row, clear_w, row}, staged);
    // The cookies' switches side by side, Clear cookies at the right.
    int32_t accept_w = 0, outlive_w = 0, forget_w = 0;
    if (os64_ui_text_measure(&d->ui, OS64_FONT_ROLE_UI, s.accept.w.text, os64_strlen(s.accept.w.text),
                             &accept_w) ||
        os64_ui_text_measure(&d->ui, OS64_FONT_ROLE_UI, s.outlive.w.text, os64_strlen(s.outlive.w.text),
                             &outlive_w) ||
        os64_ui_text_measure(&d->ui, OS64_FONT_ROLE_UI, s.clear_cookies.text, os64_strlen(s.clear_cookies.text),
                             &forget_w))
        return false;
    accept_w += 2 * row;
    outlive_w += 2 * row;
    forget_w += 2 * row;
    if (accept_w + row + outlive_w + row + forget_w > b.w)
        return false;
    int32_t cookies_y = last + 5 * row;
    place(&s.accept.w, (os64_gui_rect_t){b.x, cookies_y, accept_w, row}, staged);
    place(&s.outlive.w, (os64_gui_rect_t){b.x + accept_w + row, cookies_y, outlive_w, row}, staged);
    place(&s.clear_cookies, (os64_gui_rect_t){b.x + b.w - forget_w, cookies_y, forget_w, row}, staged);
    // The windows' switches side by side.
    int32_t windows_w = 0, ask_w = 0;
    if (os64_ui_text_measure(&d->ui, OS64_FONT_ROLE_UI, s.windows.w.text, os64_strlen(s.windows.w.text),
                             &windows_w) ||
        os64_ui_text_measure(&d->ui, OS64_FONT_ROLE_UI, s.ask.w.text, os64_strlen(s.ask.w.text), &ask_w))
        return false;
    windows_w += 2 * row;
    ask_w += 2 * row;
    if (windows_w + row + ask_w > b.w)
        return false;
    int32_t windows_y = last + 6 * row;
    place(&s.windows.w, (os64_gui_rect_t){b.x, windows_y, windows_w, row}, staged);
    place(&s.ask.w, (os64_gui_rect_t){b.x + windows_w + row, windows_y, ask_w, row}, staged);
    return true;
}

void yonder_settings_on_clear_cookies(void (*clear)(char *line, size_t cap))
{
    s.clear_jar = clear;
}

void yonder_settings_on_cookies_problem(const char *(*problem)(void))
{
    s.cookies_problem = problem;
}

static void cookies_cleared(os64_ui_widget_t *w, void *user)
{
    (void)w;
    (void)user;
    char line[160] = "This window keeps no cookies to clear.";
    if (s.clear_jar != NULL)
        s.clear_jar(line, sizeof(line));
    os64_ui_settings_report(&s.d, line);
}

void yonder_settings_on_clear_storage(void (*clear)(char *line, size_t cap))
{
    s.clear_storage = clear;
}

static void cleared(os64_ui_widget_t *w, void *user)
{
    (void)w;
    (void)user;
    char line[160] = "There is no page storage to clear.";
    if (s.clear_storage != NULL)
        s.clear_storage(line, sizeof(line));
    os64_ui_settings_report(&s.d, line);
}

static void limit_say(void)
{
    os64_snprintf(s.limit_text, sizeof(s.limit_text), "%d s", (int)s.limit.value);
}

static void limit_moved(os64_ui_slider_t *slider, void *user)
{
    (void)slider;
    (void)user;
    limit_say();
    os64_ui_mark_dirty(&s.d.ui, &s.limit_value);
}

static void apply(os64_ui_settings_t *d, bool save)
{
    const char *typed = s.field_buf;
    uint64_t mb = 0;
    if (s.usable && (!os64_parse_u64(s.size_buf, &mb) || mb == 0 || mb > WAY_CACHE_MB_MAX)) {
        os64_ui_settings_report(d, "The cache's size is a number of megabytes, 1 to 65536.");
        return;
    }
    uint32_t zoom = zoom_of(s.zoom_buf);
    if (zoom == 0) {
        os64_ui_settings_report(d, "The zoom is a whole percent, 25 to 500.");
        return;
    }
    if (!yonder_agent_valid(typed)) {
        os64_ui_settings_report(d, "An agent is printable ASCII, without #, under 256 characters.");
        return;
    }
    const char *agent = yonder_agent_keep(yonder_agent_named(typed));
    if (agent == NULL) {
        os64_ui_settings_report(d, "No memory to keep that agent; nothing changed.");
        return;
    }
    uint32_t seconds = (uint32_t)s.limit.value;
    char seconds_text[8];
    os64_snprintf(seconds_text, sizeof(seconds_text), "%u", (unsigned)seconds);
    s.use(agent, s.scripts.checked, seconds);
    s.zoom_use(zoom);
    s.dark_use(s.dark.checked);
    s.motion_use(s.run.checked, s.reduce.checked);
    s.modern_use(s.modern.checked);
    yonder_cookies_mode_t cookies = !s.accept.checked ? YONDER_COOKIES_OFF
                                    : s.outlive.checked ? YONDER_COOKIES_ON : YONDER_COOKIES_SESSION;
    if (s.cookies_use != NULL)
        s.cookies_use(cookies);
    yonder_popups_t popups = !s.windows.checked ? YONDER_POPUPS_OFF
                             : s.ask.checked    ? YONDER_POPUPS_ASK : YONDER_POPUPS_ALLOW;
    if (s.popups_use != NULL)
        s.popups_use(popups);
    const char *name = yonder_agent_name(agent);
    // A cache that cannot keep anything has no box to tick, and saves no
    // `cache = off` that would outlive whatever stopped it.
    bool keeping = s.usable && s.keep.checked;
    if (s.usable) {
        way_cache_enable(s.cache, keeping);
        way_cache_set_cap(s.cache, mb * 1024 * 1024);
    }
    char line[256], kept[40];
    os64_snprintf(kept, sizeof(kept), "keeping up to %lu MB", (unsigned long)mb);
    bool saved = !save || (os64_conf_set(CONF_NAME, CONF_AGENT, agent) == 0 &&
                           os64_conf_set(CONF_NAME, CONF_SCRIPTS,
                                          s.scripts.checked ? "on" : "off") == 0 &&
                           os64_conf_set(CONF_NAME, CONF_SCRIPT_SECONDS, seconds_text) == 0 &&
                           os64_conf_set(CONF_NAME, CONF_ZOOM, s.zoom_buf) == 0 &&
                           os64_conf_set(CONF_NAME, CONF_APPEARANCE,
                                          s.dark.checked ? "dark" : "light") == 0 &&
                           os64_conf_set(CONF_NAME, CONF_ANIMATIONS,
                                          s.run.checked ? "on" : "off") == 0 &&
                           os64_conf_set(CONF_NAME, CONF_MOTION,
                                          s.reduce.checked ? "reduce" : "no-preference") == 0 &&
                           os64_conf_set(CONF_NAME, CONF_MODERN, s.modern.checked ? "on" : "off") == 0 &&
                           os64_conf_set(CONF_NAME, CONF_COOKIES, yonder_cookies_mode_word(cookies)) == 0 &&
                           os64_conf_set(CONF_NAME, CONF_POPUPS, popups_word(popups)) == 0 &&
                           (!s.usable || (os64_conf_set(CONF_NAME, CONF_CACHE,
                                                        keeping ? "on" : "off") == 0 &&
                                          os64_conf_set(CONF_NAME, CONF_CACHE_MB,
                                                        s.size_buf) == 0)));
    if (!saved)
        os64_strcopy(line, sizeof(line), "Applied here, but yonder.conf could not be written.");
    else
        os64_snprintf(line, sizeof(line), "%s: zoom %d%%%s, asking as %s, %s, scripts %s (%u s)%s%s%s%s",
                      save ? "Saved" : "Applied", (int)(zoom / 10), s.dark.checked ? ", dark" : "",
                      name != NULL ? name : "the agent typed", keeping ? kept : "keeping nothing",
                      s.scripts.checked ? "on" : "off", (unsigned)seconds,
                      s.modern.checked ? "" : ", modern web off",
                      cookies == YONDER_COOKIES_OFF       ? ", no cookies"
                      : cookies == YONDER_COOKIES_SESSION ? ", cookies until yonder closes"
                                                          : "",
                      popups == YONDER_POPUPS_OFF     ? ", no new windows"
                      : popups == YONDER_POPUPS_ALLOW ? ", windows opened unasked once a page is used"
                                                      : "",
                      save ? ", here and in new windows." : ", here.");
    os64_ui_settings_report(d, line);
}

void yonder_settings_open(int64_t parent, os64_ui_dispatcher_t *dispatcher, const char *agent,
                          void (*use)(const char *agent, bool scripts, uint32_t script_seconds),
                          way_cache_t *cache, bool scripts, uint32_t script_seconds, uint32_t zoom,
                          void (*zoom_use)(uint32_t thousandths), bool dark,
                          void (*dark_use)(bool dark), bool run, bool reduce,
                          void (*motion_use)(bool run, bool reduce), bool modern,
                          void (*modern_use)(bool modern), yonder_cookies_mode_t cookies,
                          void (*cookies_use)(yonder_cookies_mode_t mode), yonder_popups_t popups,
                          void (*popups_use)(yonder_popups_t popups))
{
    // Open already: the helper brings it forward and keeps what was typed.
    if (!os64_ui_settings_open(&s.d, parent, "yonder Settings", BODY_ROWS, arrange, apply, NULL))
        return;
    s.use = use;
    s.zoom_use = zoom_use;
    s.dark_use = dark_use;
    s.motion_use = motion_use;
    s.modern_use = modern_use;
    s.cookies_use = cookies_use;
    s.popups_use = popups_use;
    s.cache = cache;
    s.usable = false;
    os64_ui_label(&s.heading, "Identify as - pick what every site is told, or type another:");
    int selected = -1;
    for (size_t i = 0; i < yonder_agent_npresets(); i++)
        if (os64_streq(agent, yonder_agent_preset(i)->agent))
            selected = (int)i;
    os64_ui_listbox(&s.list, yonder_agent_npresets(), preset_label, picked, NULL);
    os64_ui_textfield(&s.field, s.field_buf, sizeof(s.field_buf), NULL, NULL, NULL);
    os64_ui_checkbox(&s.keep, "Keep pictures and style sheets, up to", way_cache_enabled(cache),
                     NULL, NULL);
    os64_ui_textfield(&s.size, s.size_buf, sizeof(s.size_buf), NULL, NULL, NULL);
    os64_ui_checkbox(&s.scripts, "Run page scripts", scripts, NULL, NULL);
    // Enabled whether or not scripts are on: it is the limit they will
    // have when they are.
    os64_ui_label(&s.limit_words, "Script time limit:");
    os64_ui_slider(&s.limit, YONDER_SCRIPT_SECONDS_MIN, YONDER_SCRIPT_SECONDS_MAX, 1,
                   (int32_t)script_seconds, limit_moved, NULL);
    limit_say();
    os64_ui_label(&s.limit_value, s.limit_text);
    os64_ui_label(&s.mb, "MB");
    os64_ui_button(&s.empty, "Empty the cache", emptied, NULL);
    os64_ui_label(&s.zoom_words, "Zoom every page to");
    os64_ui_textfield(&s.zoom, s.zoom_buf, sizeof(s.zoom_buf), NULL, NULL, NULL);
    os64_ui_label(&s.percent, "%");
    os64_ui_checkbox(&s.dark, "Dark pages", dark, NULL, NULL);
    os64_ui_checkbox(&s.run, "Run animations", run, NULL, NULL);
    os64_ui_checkbox(&s.reduce, "Reduce motion", reduce, NULL, NULL);
    // It takes effect from the next page: a page's script surface is made
    // with its runtime, and its sheets are read with the same answer.
    os64_ui_checkbox(&s.modern, "Modern web surface (from the next page)", modern, NULL, NULL);
    os64_ui_button(&s.clear, "Clear page storage", cleared, NULL);
    os64_ui_checkbox(&s.accept, "Accept cookies", cookies != YONDER_COOKIES_OFF, NULL, NULL);
    os64_ui_checkbox(&s.outlive, "Keep them when yonder closes", cookies == YONDER_COOKIES_ON, NULL, NULL);
    os64_ui_button(&s.clear_cookies, "Clear cookies", cookies_cleared, NULL);
    os64_ui_checkbox(&s.windows, "Let pages open windows", popups != YONDER_POPUPS_OFF, NULL, NULL);
    os64_ui_checkbox(&s.ask, "Ask before each one", popups == YONDER_POPUPS_ASK, NULL, NULL);
    os64_ui_widget_t *kids[] = {&s.heading, &s.list.w,     &s.field.w, &s.keep.w,  &s.size.w,
                                &s.mb,      &s.empty,      &s.zoom_words, &s.zoom.w, &s.percent,
                                &s.scripts.w, &s.limit_words, &s.limit.w, &s.limit_value,
                                &s.dark.w, &s.run.w, &s.reduce.w, &s.modern.w, &s.clear,
                                &s.accept.w, &s.outlive.w, &s.clear_cookies, &s.windows.w, &s.ask.w};
    for (size_t i = 0; i < sizeof(kids) / sizeof(kids[0]); i++)
        os64_ui_add_child(&s.d.body, kids[i]);
    os64_ui_listbox_set(&s.d.ui, &s.list, yonder_agent_npresets(), selected);
    os64_ui_textfield_set(&s.d.ui, &s.field, agent);
    char pct[sizeof(s.zoom_buf)];
    os64_snprintf(pct, sizeof(pct), "%d", (int)((zoom + 5) / 10));
    os64_ui_textfield_set(&s.d.ui, &s.zoom, pct);
    os64_ui_settings_ready(&s.d);
    opening_say();
    os64_ui_set_enabled(&s.d.ui, &s.empty, s.usable);
    os64_ui_set_enabled(&s.d.ui, &s.keep.w, s.usable);
    os64_ui_set_enabled(&s.d.ui, &s.size.w, s.usable);
    if (s.usable) {
        way_cache_stats_t st;
        way_cache_stats(cache, &st);
        char now[sizeof(s.size_buf)];
        os64_snprintf(now, sizeof(now), "%lu", (unsigned long)(st.cap / (1024 * 1024)));
        os64_ui_textfield_set(&s.d.ui, &s.size, now);
    }
    os64_ui_set_focus(&s.d.ui, &s.list.w);
    os64_ui_paint(&s.d.ui);
    // Unregistered, the dialog would never hear an event: it is closed
    // rather than left half alive.
    if (!os64_ui_settings_attach(&s.d, dispatcher))
        os64_ui_settings_close(&s.d);
}

void yonder_settings_close(void)
{
    if (s.d.window > 0)
        os64_ui_settings_close(&s.d);
}
