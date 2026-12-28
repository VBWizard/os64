/* The window owns the menu, bar buttons and import picker. A folder opens
 * one scrollable list at a time, so large collections need no action per URL. */
#define FAVORITES_SLOTS 16
static struct {
    yonder_favorites_t *tree;
    char profile[OS64_PATH_MAX];
    bool show, importing, picker_failed, filled, choosing_edit, editing, request;
    char *shown_url, *request_url, *request_icon;
    char request_title[512];
    yonder_favorite_t *original;
    os64_ui_file_dialog_t picker;
    os64_ui_widget_t menu, buttons[FAVORITES_SLOTS], more, star;
    char titles[FAVORITES_SLOTS][40];
    yonder_icon_pixels_t icons[FAVORITES_SLOTS];    // the bar's own pictures, where `pictured`
    bool pictured[FAVORITES_SLOTS];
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
    if (e->url && favorites.choosing_edit) {
        favorite_request(e->url, e->title, e);
    } else if (e->url) {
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
        if (row == 2) {
            favorites.choosing_edit = true;
            favorites.levels[favorites.depth].first = favorites.tree ? favorites.tree->first : NULL;
            favorites.levels[favorites.depth++].root = false;
            favorites_list();
            return;
        }
        row -= 3;
    } else if (level) {
        if (row == 0) {
            favorites.depth--;
            if (favorites.levels[favorites.depth-1].root)
                favorites.choosing_edit = false;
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
    size_t count = root ? 3 : (level ? 1 : 0);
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
            labels[i++] = "Edit a favorite...";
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
        if (root)
            enabled[2] = first != NULL;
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
    if (favorites.request || favorites.editing)
        return;
    favorites.choosing_edit = false;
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

static void favorite_star_sync(bool changed)
{
    const char *url = g.page.way.url;
    if (!changed && favorites.shown_url && os64_streq(url, favorites.shown_url))
        return;
    os64_free(favorites.shown_url);
    favorites.shown_url = copy_text(url);
    favorites.filled = url[0] && favorites.tree && yonder_favorite_by_url(favorites.tree->first, url);
    os64_ui_set_enabled(&g.ui, &favorites.star, url[0] != 0);
    os64_ui_mark_dirty(&g.ui, &favorites.star);
}

static void favorite_request(const char *url, const char *title, yonder_favorite_t *original)
{
    if (yonder_favorite_dialog_window() > 0) {
        (void)os64_gui_window_focus(yonder_favorite_dialog_window());
        return;
    }
    if (favorites.importing || favorites.request || favorites.editing || !url || !url[0])
        return;
    favorites.original = original;
    if (!original) {
        favorites.request_url = copy_text(url);
        if (!favorites.request_url) {
            status_rest("Out of memory opening the Favorites editor.");
            return;
        }
        os64_free(favorites.request_icon);
        // A link saved from its menu is another page, whose icon is not known.
        favorites.request_icon = os64_streq(url, g.page.way.url) ? page_icon_text(&g.page) : NULL;
        os64_strcopy(favorites.request_title, sizeof(favorites.request_title), title);
    }
    favorites.request = true;
}

static void favorite_page(os64_ui_widget_t *w, void *user)
{
    (void)w;
    (void)user;
    char title[512];
    title_of(page_doc(&g.page), title, sizeof(title));
    favorite_request(g.page.way.url, title, NULL);
}

static bool favorite_key(const os64_gui_event_t *ev)
{
    unsigned mods = ev->key.modifiers & (OS64_GUI_MOD_CTRL | OS64_GUI_MOD_SHIFT | OS64_GUI_MOD_ALT);
    char a = ev->key.ascii;
    if (ev->type != OS64_GUI_EVENT_KEY_DOWN || mods != OS64_GUI_MOD_CTRL ||
        (a != ('D' & 0x1f) && a != 'd' && a != 'D'))
        return false;
    fs_leave(true);
    favorite_page(NULL, NULL);
    return true;
}

/* The stock bitmap face has no outlined/filled star pair. Draw both from
 * one silhouette, in the button's theme color, at the address row's size. */
static void favorite_star_paint(os64_ui_widget_t *w, os64_draw_ctx_t *ctx, const os64_ui_theme_t *theme)
{
    static const uint16_t rows[] = {0x0080,0x0080,0x01c0,0x01c0,0x03e0,0x7fff,0x3ffe,
                                    0x1ffc,0x0ff8,0x07f0,0x07f0,0x0ff8,0x0e38,0x181c,0x1004};
    os64_ui_button_face(w, ctx, theme);
    int32_t size = w->bounds.h >= 40 && w->bounds.w >= 40 ? 2 : 1;
    int32_t x = w->bounds.x + (w->bounds.w - 15 * size)/2;
    int32_t y = w->bounds.y + (w->bounds.h - 15 * size)/2;
    for (int i = 0; i < 15; i++) {
        uint16_t bits = rows[i];
        if (!favorites.filled && i && i < 14)
            bits &= ~(rows[i-1] & rows[i+1] & (rows[i]<<1) & (rows[i]>>1));
        for (int j = 0; j < 15; j++)
            if (bits & (1u << j))
                os64_draw_fill_rect(&ctx->surf, (os64_gui_rect_t){x+j*size,y+i*size,size,size},
                                    w->disabled ? theme->disabled_fg : theme->button_fg);
    }
}

static void favorite_star_init(void)
{
    static os64_ui_class_t cls;
    os64_ui_button(&favorites.star, "Favorite", favorite_page, NULL);
    cls = *favorites.star.cls;
    cls.paint = favorite_star_paint;
    favorites.star.cls = &cls;
}

static void favorites_bind(void)
{
    yonder_favorite_t *e = favorites.tree && favorites.tree->bar ? favorites.tree->bar->children : NULL;
    for (size_t i = 0; i < FAVORITES_SLOTS; i++) {
        os64_ui_widget_t *w = &favorites.buttons[i];
        w->user = e;
        favorites.titles[i][0] = 0;
        favorites.pictured[i] = e && e->url && e->icon && yonder_icon_read(e->icon, &favorites.icons[i]);
        if (e) {
            favorite_label(favorites.titles[i], sizeof(favorites.titles[i]), e, false);
            e = e->next;
        }
        os64_ui_mark_dirty(&g.ui, w);
    }
    favorites.depth = 0;
    favorites.overflow = NULL;
    favorite_star_sync(true);
}

static void favorites_turn(void)
{
    favorite_star_sync(false);
    if (favorites.editing && yonder_favorite_dialog_window() <= 0) {
        favorites.editing = false;
        yonder_favorites_t *result = yonder_favorite_dialog_result();
        if (result) {
            os64_ui_menu_list_detach(g.menus, &favorites);
            yonder_favorites_free(favorites.tree);
            favorites.tree = result;
            favorites_bind();
            on_resize(&g.ui);
            status_rest("Favorites updated.");
        } else {
            const char *why = yonder_favorites_load(favorites.profile, &favorites.tree);
            if (why)
                status_rest(why);
            favorites_bind();
            on_resize(&g.ui);
        }
        (void)os64_gui_window_focus(g.win);
    }
    if (favorites.request && os64_ui_dispatcher_can_create(&g.dispatcher) && !os64_ui_menu_active(g.menus)) {
        favorites.request = false;
        const char *why = NULL;
        yonder_favorite_t *original = favorites.original;
        if (!original) {
            why = yonder_favorites_load(favorites.profile, &favorites.tree);
            if (!why) {
                favorites_bind();
                on_resize(&g.ui);
                original = yonder_favorite_by_url(favorites.tree->first, favorites.request_url);
            }
        }
        if (!why && !yonder_favorites_ensure_bar(favorites.tree))
            why = "Out of memory preparing Favorites.";
        if (!why) {
            favorites.editing = yonder_favorite_dialog_open(g.win, &g.dispatcher, favorites.profile,
                favorites.tree, original, favorites.request_title[0] ? favorites.request_title : favorites.request_url,
                favorites.request_url, favorites.request_icon);
            if (!favorites.editing)
                why = "Could not open the Favorites editor.";
        }
        favorites.original = NULL;
        os64_free(favorites.request_url);
        os64_free(favorites.request_icon);
        favorites.request_url = favorites.request_icon = NULL;
        if (why)
            status_rest(why);
    }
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
