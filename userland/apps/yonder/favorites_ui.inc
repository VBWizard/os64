/* The window owns the menu, bar buttons and import picker. A folder opens
 * one scrollable list at a time, so large collections need no action per URL. */
#define FAVORITES_SLOTS 16
static struct {
    yonder_favorites_t *tree;
    char profile[OS64_PATH_MAX];
    bool show, importing, picker_failed;
    os64_ui_file_dialog_t picker;
    os64_ui_widget_t menu, buttons[FAVORITES_SLOTS], more;
    char titles[FAVORITES_SLOTS][40];
    yonder_favorite_t *overflow;
    struct {
        yonder_favorite_t *first;
        bool root;
    } levels[512];
    size_t depth;
    os64_ui_widget_t *anchor;
} favorites;

static void on_resize(os64_ui_t *ui);
static void favorites_list(void);

static const char *favorite_title(const yonder_favorite_t *e)
{
    return e->title[0] ? e->title : e->url ? e->url : "Untitled folder";
}

static void favorite_label(char *out, size_t cap, const yonder_favorite_t *e, bool menu)
{
    const char *s = favorite_title(e);
    const char *suffix = menu && !e->url ? "  >" : "";
    size_t room = cap - 1 - os64_strlen(suffix), length = os64_strlen(s);
    if (length > room) {
        size_t cut = room - 3;
        while (cut && ((unsigned char)s[cut] & 0xc0) == 0x80)
            cut--;
        os64_memcpy(out, s, cut);
        os64_strcopy(out + cut, cap - cut, "...");
    } else {
        os64_strcopy(out, cap, s);
    }
    size_t used = os64_strlen(out);
    os64_strcopy(out + used, cap - used, suffix);
}

static void favorite_open(yonder_favorite_t *e)
{
    if (e->url) {
        g.chain = 0;
        open_address(e->url, NAV_GO, NULL, NULL);
        os64_ui_set_focus(&g.ui, &g.view);
    } else if (favorites.depth < sizeof(favorites.levels) / sizeof(favorites.levels[0])) {
        favorites.levels[favorites.depth].first = e->children;
        favorites.levels[favorites.depth++].root = false;
        favorites_list();
    }
}

static void favorite_pick(void *user, size_t row)
{
    (void)user;
    if (!favorites.depth)
        return;
    size_t level = favorites.depth - 1;
    if (favorites.levels[level].root) {
        if (row == 0) {
            favorites.importing = true;
            return;
        }
        if (row == 1) {
            bool show = !favorites.show;
            if (os64_conf_set("yonder.conf", "favorites_bar", show ? "on" : "off") != 0) {
                status_rest("Could not save the Favorites Bar setting.");
                return;
            }
            favorites.show = show;
            on_resize(&g.ui);
            return;
        }
        row -= 2;
    } else if (level) {
        if (row == 0) {
            favorites.depth--;
            favorites_list();
            return;
        }
        row--;
    }
    yonder_favorite_t *e = favorites.levels[level].first;
    while (row && e) {
        row--;
        e = e->next;
    }
    if (e)
        favorite_open(e);
}

static void favorites_list(void)
{
    if (!g.menus || !favorites.depth)
        return;
    size_t level = favorites.depth - 1;
    yonder_favorite_t *first = favorites.levels[level].first;
    bool root = favorites.levels[level].root;
    size_t count = root ? 2 : (level ? 1 : 0);
    for (yonder_favorite_t *e = first; e; e = e->next)
        count++;
    if (!first)
        count++;
    struct MenuRow { char label[128]; };
    struct MenuRow *rows = os64_malloc(count * sizeof(*rows));
    const char **labels = os64_malloc(count * sizeof(*labels));
    bool *enabled = os64_malloc(count * sizeof(*enabled));
    if (!rows || !labels || !enabled) {
        status_rest("Out of memory opening Favorites.");
    } else {
        size_t i = 0;
        if (root) {
            labels[i++] = "Import bookmarks...";
            labels[i++] = favorites.show ? "Hide Favorites Bar" : "Show Favorites Bar";
        } else if (level) {
            labels[i++] = "< Back";
        }
        for (yonder_favorite_t *e = first; e; e = e->next) {
            favorite_label(rows[i].label, sizeof(rows[i].label), e, true);
            labels[i] = rows[i].label;
            i++;
        }
        if (!first)
            labels[i++] = root ? "No favorites yet" : "Empty folder";
        for (i = 0; i < count; i++)
            enabled[i] = first || i + 1 < count;
        os64_ui_menu_list_t list = {
            .labels = labels, .enabled = enabled, .count = count, .selected = count,
            .widget = favorites.anchor, .pick = favorite_pick, .user = &favorites,
        };
        os64_ui_status_code_t rc = os64_ui_menu_open_list(g.menus, &list, favorites.anchor->bounds);
        if (rc != OS64_UI_OK && rc != OS64_UI_BUSY)
            status_rest("The Favorites menu could not open.");
    }
    os64_free(enabled);
    os64_free(labels);
    os64_free(rows);
}

static void favorite_click(os64_ui_widget_t *w, void *user)
{
    favorites.anchor = w;
    favorites.depth = 0;
    if (w == &favorites.menu || w == &favorites.more) {
        bool root = w == &favorites.menu;
        favorites.levels[0].root = root;
        favorites.levels[0].first = root ? (favorites.tree ? favorites.tree->first : NULL) : favorites.overflow;
        favorites.depth = 1;
        favorites_list();
    } else if (user) {
        favorite_open(user);
    }
}

static void favorites_bind(void)
{
    yonder_favorite_t *e = favorites.tree && favorites.tree->bar ? favorites.tree->bar->children : NULL;
    for (size_t i = 0; i < FAVORITES_SLOTS; i++) {
        os64_ui_widget_t *w = &favorites.buttons[i];
        w->user = e;
        favorites.titles[i][0] = 0;
        if (e) {
            favorite_label(favorites.titles[i], sizeof(favorites.titles[i]), e, false);
            e = e->next;
        }
        os64_ui_mark_dirty(&g.ui, w);
    }
    favorites.depth = 0;
    favorites.overflow = NULL;
}

static void favorites_turn(void)
{
    if (!favorites.importing)
        return;
    os64_ui_file_dialog_t *d = &favorites.picker;
    if (d->window <= 0 && !favorites.picker_failed) {
        if (!os64_ui_dispatcher_can_create(&g.dispatcher) || os64_ui_menu_active(g.menus))
            return;
        os64_ui_file_options_t options = {.mode = OS64_UI_FILE_OPEN, .title = "Import bookmarks - yonder"};
        if (os64_ui_file_dialog_open(d, &g.dispatcher, g.win, &options) == OS64_UI_OK)
            return;
        favorites.picker_failed = true;
        status_rest("Could not open the bookmarks file picker.");
    }
    if (!favorites.picker_failed && d->result == OS64_UI_FILE_PENDING)
        return;
    bool accepted = !favorites.picker_failed && d->result == OS64_UI_FILE_ACCEPTED;
    char path[OS64_DIRECTORY_PATH];
    os64_strcopy(path, sizeof(path), d->path);
    if (d->window > 0 && os64_ui_file_dialog_close(d) != OS64_UI_OK)
        return;
    favorites.importing = favorites.picker_failed = false;
    (void)os64_gui_window_focus(g.win);
    if (accepted) {
        /* A picker has its own window. The owner may have opened a new
         * folder list meanwhile. Its row pointers belong to the old tree. */
        os64_ui_menu_list_detach(g.menus, &favorites);
        const char *why = yonder_favorites_import(favorites.profile, path, &favorites.tree);
        if (!why) {
            favorites_bind();
            on_resize(&g.ui);
        }
        status_rest(why ? why : "Imported bookmarks into Favorites.");
    }
}
