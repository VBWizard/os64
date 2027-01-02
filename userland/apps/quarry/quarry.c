#include "workbench.h"
#include "startup.h"
#include "os64/args.h"
#include "workspace.h"
#include "os64/ui_menu.h"
#include "os64/ui_message_box.h"
#include "os64/ui_window.h"
#include "os64/ui_action.h"

#include "layout.h"
static const char *const commands[QUIT] = {
    NULL, "Open DB", "", "New DB", "Open SQL", "Save SQL", "CSV", "Begin", "Commit",
    "Rollback", "Inspect", "Recall", "Run  F5", "Stop", "Close DB", "Scratchpad", "Discard", "Keep",
    "", "Find", "X", "Pin", "Remove", "<", ">"
};
typedef struct { char *sql; int64_t id; bool pinned; } history_entry;
typedef struct { history_entry rows[Q_HISTORY]; size_t count; } history_rows;
static const char *const periods[Q_PERIODS] = {
    "Never expire", "1 day", "1 week", "1 month", "3 months", "6 months", "1 year"
};
static struct {
    os64_ui_t ui;
    os64_draw_ctx_t draw;
    q_metrics metrics, candidate;
    bool font_changed;
    int64_t window;
    os64_ui_dispatcher_t dispatcher;
    os64_ui_file_dialog_t dialog;
    os64_ui_widget_t root, buttons[QUIT], connection, status, schema, history, query, results;
    os64_ui_class_t banner, arrow;
    os64_ui_menu_session_t *menus;
    q_recents recents;
    char workspace[OS64_DIRECTORY_PATH], reopen[Q_PATH];
    os64_ui_listbox_t objects, recent;
    os64_ui_textview_t editor;
    os64_ui_scrollbar_t vertical, horizontal;
    os64_ui_textbuf_t text;
    sbuf_t buffer;
    q_pad pad;
    grid table;
    const q_provider *provider;
    void *db;
    q_catalog catalog;
    q_result *result;
    history_rows saved, temporary;
    history_entry *entries[Q_HISTORY];
    q_history_page page;
    bool session;
    os64_ui_textfield_t search;
    char input[160], filter[160], history_title[48];
    enum q_period proposed;
    os64_ui_message_box_t *box;
    enum action decision;
    os64_ui_reply_t reply;
    size_t removal;
    char previews[Q_HISTORY][80];
    enum { NO_WORKSPACE, SEPARATE_WORKSPACE, ACTIVE_WORKSPACE } workspace_mode;
    size_t count;
    char path[OS64_DIRECTORY_PATH], heading[384], message[Q_ERROR], query_name[300];
    char script[OS64_DIRECTORY_PATH];
    enum action pending, picking, confirm;
    bool closing_dialog, running, busy, cancel, exportable, transaction;
    // Track physical key edges so autorepeat cannot run a write twice.
    bool held[512];
    int64_t last_pump;
} app;

static void note(const char *s)
{
    os64_strcopy(app.message, sizeof(app.message), s);
    os64_ui_mark_dirty(&app.ui, &app.status);
}

static void captions(void)
{
    os64_snprintf(app.heading, sizeof(app.heading), "%s   /   %s%s",
        app.provider->name, app.transaction ? "[ Transaction open ]   " : "",
        app.db ? app.path : "Choose Open DB or New DB");
    os64_snprintf(app.query_name, sizeof(app.query_name), "SQL%s %s",
                  app.buffer.dirty ? "*" : "",
                  *app.script ? app.script :
                  app.workspace_mode == ACTIVE_WORKSPACE ? "Session" : "Scratchpad");
    os64_ui_mark_dirty(&app.ui, &app.connection);
    os64_ui_mark_dirty(&app.ui, &app.query);
}

static void banner(os64_ui_widget_t *w, os64_draw_ctx_t *d, const os64_ui_theme_t *t)
{
    os64_gui_rect_t b = w->bounds;
    os64_draw_fill_rect(&d->surf, b, t->menu_hi_bg);
    int h = os64_ui_font_row_height(&app.ui, OS64_FONT_ROLE_UI);
    os64_ui_draw_text(&app.ui, &w->run, OS64_FONT_ROLE_UI, &d->surf, b,
        b.x+9, b.y+(b.h-h)/2, w->text, os64_strlen(w->text), t->menu_hi_fg, t->menu_hi_bg);
}

static void arrow(os64_ui_widget_t *w, os64_draw_ctx_t *d, const os64_ui_theme_t *t)
{
    app.buttons[OPEN_DB].cls->paint(w, d, t);
    int x = w->bounds.x + w->bounds.w/2, y = w->bounds.y + w->bounds.h/2 - 2;
    for (int i = 0; i < 4; i++)
        os64_draw_hline(&d->surf, x-3+i, y+i, 7-2*i, w->disabled ? t->disabled_fg : t->button_fg);
}

static history_entry *selected_run(void)
{
    int i = app.recent.selected;
    return i >= 0 && (size_t)i < app.count ? app.entries[i] : NULL;
}

static bool show_pad(void)
{
    return *app.script || (!app.pad.ready && app.workspace_mode != ACTIVE_WORKSPACE);
}

static bool enabled(enum action a)
{
    if (app.picking || app.decision) return false;
    if (app.busy) return a == STOP || a == QUIT;
    if (app.confirm) return a == DISCARD || a == KEEP;
    switch (a) {
    case RECENT_DBS: return !app.transaction && app.menus && *app.workspace;
    case OPEN_DB: case NEW_DB: case REOPEN: case CREATE: return !app.transaction;
    case PAD: return show_pad();
    case DISCONNECT: case BEGIN: return app.db && !app.transaction;
    case COMMIT: case ROLLBACK: return app.transaction;
    case DESCRIBE: return app.db && app.objects.selected >= 0;
    case RECALL: case REMOVE: return selected_run() != NULL;
    case PIN: return selected_run() && !app.session;
    case HISTORY_MENU: return app.db && app.menus && app.workspace_mode == SEPARATE_WORKSPACE;
    case SWITCH_HISTORY: return app.db && app.workspace_mode == SEPARATE_WORKSPACE;
    case FILTER_PINS: case RETENTION: return app.db && !app.session;
    case FIND: case CLEAR: return app.db != NULL;
    case NEWER: return !app.session && app.page.offset > 0;
    case OLDER: return !app.session && app.page.more;
    case RUN: return app.db != NULL;
    case EXPORT: return app.exportable;
    case STOP: case DISCARD: case KEEP: return false;
    default: return true;
    }
}

static void controls(void)
{
    bool edit = !app.confirm && !app.picking && !app.busy && !app.decision;
    history_entry *entry = selected_run();
    app.buttons[PIN].text = entry && entry->pinned ? "Unpin" : "Pin";
    os64_ui_mark_dirty(&app.ui, &app.buttons[PIN]);
    os64_ui_set_enabled(&app.ui, &app.search.w, edit && app.db);
    for (int i = 1; i < QUIT; i++)
        os64_ui_set_enabled(&app.ui, &app.buttons[i], enabled(i));
    os64_ui_set_enabled(&app.ui, &app.editor.w, edit);
    os64_ui_set_enabled(&app.ui, &app.objects.w, edit);
    os64_ui_set_enabled(&app.ui, &app.recent.w, edit);
    os64_ui_set_hidden(&app.ui, &app.buttons[PAD], !show_pad());
    os64_ui_set_hidden(&app.ui, &app.buttons[DISCARD], !app.confirm);
    os64_ui_set_hidden(&app.ui, &app.buttons[KEEP], !app.confirm);
}

static void sync_scroll(os64_ui_textview_t *v, void *user)
{
    (void)user;
    int64_t width = 0;
    os64_ui_scrollbar_set(&app.ui, &app.vertical, app.buffer.count,
                          os64_ui_textview_rows(v, &app.ui.theme), v->top);
    if (os64_ui_textview_shown_width(&app.ui, v, &width) == OS64_FONT_OK)
        os64_ui_scrollbar_set(&app.ui, &app.horizontal, width,
                              os64_ui_textview_width(v), v->left_px);
}

static void changed(os64_ui_textview_t *v, void *user)
{
    sync_scroll(v, user);
    captions();
}

static void scroll(os64_ui_scrollbar_t *s, void *user)
{
    (void)user;
    if (s->horizontal) os64_ui_textview_scroll_left(&app.ui, &app.editor, s->pos);
    else os64_ui_textview_scroll_to(&app.ui, &app.editor, s->pos);
}

static os64_font_status_t measure(os64_ui_t *ui, q_metrics *m)
{
    m->control = os64_ui_control_min_height(ui);
    m->line = os64_ui_font_row_height(ui, OS64_FONT_ROLE_UI);
    m->document = os64_ui_font_row_height(ui, OS64_FONT_ROLE_DOCUMENT);
    m->bar = ui->theme.scroll_w;
    for (int i = 1; i < QUIT; ++i) {
        const char *text = i == PIN ? "Unpin" : commands[i];
        int32_t width = 0;
        os64_font_status_t rc = os64_ui_button_width(ui, OS64_FONT_ROLE_UI,
                                                     text, os64_strlen(text), &width);
        if (rc) return rc;
        m->button[i] = width > m->control ? width : m->control;
    }
    os64_font_status_t rc = os64_ui_text_measure(ui, OS64_FONT_ROLE_UI, "SQL*", 4, &m->sql);
    if (rc) return rc;
    return os64_ui_button_width(ui, OS64_FONT_ROLE_UI, "History 99", 10, &m->history);
}

static void position(os64_ui_widget_t *w, os64_gui_rect_t bounds, bool stage)
{
    if (stage) os64_ui_widget_stage_bounds(w, bounds);
    else w->bounds = bounds;
}

static void arrange(const q_metrics *m, bool stage)
{
    int w = app.draw.surf.width, h = app.draw.surf.height;
    os64_gui_rect_t b[PANE_COUNT];
    q_arrange(m, w, h, show_pad(), app.confirm, b);
    position(&app.root, (os64_gui_rect_t){0,0,w,h}, stage);
    for (int i = 1; i < QUIT; ++i) position(&app.buttons[i], b[i], stage);
    os64_ui_widget_t *panes[PANE_COUNT] = {
        [CONNECTION] = &app.connection, [SCHEMA] = &app.schema, [OBJECTS] = &app.objects.w,
        [HISTORY] = &app.history, [SEARCH] = &app.search.w, [RECENT] = &app.recent.w,
        [QUERY] = &app.query, [EDITOR] = &app.editor.w, [VERTICAL] = &app.vertical.w,
        [HORIZONTAL] = &app.horizontal.w, [RESULTS] = &app.results, [TABLE] = &app.table.view.w,
        [STATUS] = &app.status
    };
    for (int i = CONNECTION; i < PANE_COUNT; ++i) position(panes[i], b[i], stage);
}

static void layout(os64_ui_t *ui)
{
    arrange(&app.metrics, false);
    sync_scroll(&app.editor, NULL);
    if (app.table.view.state) (void)os64_ui_dataview_layout(&app.table.view);
    os64_ui_mark_dirty(ui, &app.root);
}

static os64_font_status_t plan_font(os64_ui_t *ui, void *user, void **out)
{
    (void)user;
    *out = NULL;
    os64_font_status_t rc = measure(ui, &app.candidate);
    if (!rc) arrange(&app.candidate, true);
    return rc;
}

static void discard_font(os64_ui_t *ui, void *user, void *plan)
{
    (void)ui; (void)user; (void)plan;
}

static void commit_font(os64_ui_t *ui, void *user, void *plan)
{
    (void)ui; (void)user; (void)plan;
    app.metrics = app.candidate;
    app.font_changed = true;
}

static void minimum_size(void)
{
    os64_gui_window_state_t state;
    os64_gui_rect_t content;
    uint32_t sw, sh;
    if (os64_gui_screen_info(&sw, &sh) || os64_gui_window_get_state(app.window, &state) ||
        os64_gui_window_get_content_rect(app.window, &content)) return;
    int w, h;
    q_minimum(&app.metrics, &w, &h);
    int available_w = (int)sw - (int)state.width + content.w;
    int available_h = (int)sh - (int)state.height + content.h;
    if (available_w < 760 || available_h < 430) return;
    os64_gui_window_set_min_size(app.window, w < available_w ? w : available_w,
                                 h < available_h ? h : available_h);
}

// The text view uses Document directly. DataView uses the window's lent face.
// Rebuild its runs after adoption, outside the allocation-free commit callback.
static void finish_font(void)
{
    if (!app.font_changed) return;
    app.font_changed = false;
    os64_ui_t *ui = &app.ui;
    if (os64_ui_font_app(ui, os64_ui_font_set(ui), OS64_FONT_ROLE_DOCUMENT) == OS64_FONT_OK)
        os64_ui_widget_app_face(ui, &app.table.view.w, true);
    sync_scroll(&app.editor, NULL);
    os64_ui_listbox_set(ui, &app.recent, app.recent.count, app.recent.selected);
    os64_ui_listbox_set(ui, &app.objects, app.objects.count, app.objects.selected);
    if (app.table.view.state) grid_refit(&app.table);
    minimum_size();
}

static void reset_editor(const char *path)
{
    os64_strcopy(app.script, sizeof(app.script), path);
    app.editor.sel = false;
    app.editor.seq = 0;
    app.editor.sel_line = app.editor.sel_col = 0;
    app.editor.top = app.editor.cur_line = app.editor.cur_col = 0;
    app.editor.win_line = app.editor.win_from = 0;
    app.editor.left_px = app.editor.goal_x = 0;
    os64_ui_textview_goto(&app.ui, &app.editor, 0, 0, false);
    os64_ui_mark_dirty(&app.ui, &app.editor.w);
    changed(&app.editor, NULL);
}

static const char *list_label(size_t i, void *user)
{
    return user == &app.objects ? app.catalog.objects[i].label : app.previews[i];
}

static void selected(os64_ui_listbox_t *list, void *user)
{
    (void)list; (void)user;
    controls();
}

static void free_rows(history_rows *list)
{
    while (list->count) os64_free(list->rows[--list->count].sql);
}

static void clear_history(void)
{
    free_rows(&app.saved);
    free_rows(&app.temporary);
    app.page = (q_history_page){0};
    app.session = false;
    app.count = 0;
    app.filter[0] = 0;
    os64_ui_textfield_set(&app.ui, &app.search, "");
}

static bool load_entry(void *user, int64_t id, const char *sql, size_t bytes)
{
    history_rows *list = user;
    if (list->count == Q_HISTORY) return false;
    char *copy = os64_malloc(bytes + 1);
    if (!copy) return false;
    os64_memcpy(copy, sql, bytes + 1);
    list->rows[list->count++] = (history_entry){.sql=copy, .id=id};
    return true;
}

// Match SQLite's built-in lower() for the in-memory list.
static char fold(char c) { return c >= 'A' && c <= 'Z' ? c + ('a'-'A') : c; }

static bool contains(const char *sql, const char *needle)
{
    if (!*needle) return true;
    for (; *sql; ++sql) {
        size_t i = 0;
        while (needle[i] && fold(needle[i]) == fold(sql[i])) ++i;
        if (!needle[i]) return true;
    }
    return false;
}

static void history_list(int select)
{
    history_rows *list = app.session ? &app.temporary : &app.saved;
    app.count = 0;
    for (size_t i = 0; i < list->count; ++i) {
        history_entry *entry = &list->rows[i];
        if (app.session && !contains(entry->sql, app.filter)) continue;
        size_t row = app.count++;
        app.entries[row] = entry;
        char *out = app.previews[row];
        size_t n = 0;
        if (entry->pinned) { out[n++] = '*'; out[n++] = ' '; }
        for (const char *p = entry->sql; *p && n+1 < sizeof(app.previews[row]); ++p)
            out[n++] = (unsigned char)*p < 32 ? ' ' : *p;
        out[n] = 0;
    }
    const char *title = app.session ?
        (app.workspace_mode == ACTIVE_WORKSPACE ? "Session" : "History *") :
        app.page.pins_only ? "Pinned" : "History";
    if (!app.session && app.page.offset)
        os64_snprintf(app.history_title, sizeof(app.history_title), "%s %ld", title, 1+app.page.offset/Q_HISTORY);
    else os64_strcopy(app.history_title, sizeof(app.history_title), title);
    if (select < 0 || (size_t)select >= app.count) select = 0;
    os64_ui_listbox_set(&app.ui, &app.recent, app.count, app.count ? select : -1);
    if (!select) os64_ui_listbox_scroll_to(&app.ui, &app.recent, 0);
    os64_ui_mark_dirty(&app.ui, &app.recent.w);
    os64_ui_mark_dirty(&app.ui, &app.history);
}

// Stage a complete page before replacing the rows borrowed by the list.
// Keep temporary SQL separate so refreshing cannot persist it.
static bool browse(const char *search, bool pins, int64_t offset, int select)
{
    history_rows next = {0};
    q_history_page page = {.search=search, .pins_only=pins, .offset=offset};
    if (!q_load_history(app.workspace, app.provider->name, app.path, &page, load_entry, &next)) {
        free_rows(&next);
        note("Cannot read saved history. Check the workspace and retry.");
        return false;
    }
    // Removing the final match on a later page can leave it empty.
    if (!next.count && offset && page.enabled)
        return browse(search, pins, 0, 0);
    free_rows(&app.saved);
    app.saved = next;
    app.session = !page.enabled;
    for (size_t i = 0; i < next.count; ++i) app.saved.rows[i].pinned = page.pinned[i];
    if (search != app.filter) os64_strcopy(app.filter, sizeof(app.filter), search);
    app.page = page;
    app.page.search = app.filter;
    history_list(select);
    return true;
}

static void show_session(void)
{
    app.session = true;
    app.filter[0] = 0;
    os64_ui_textfield_set(&app.ui, &app.search, "");
    history_list(0);
}

static void remember(char *sql)
{
    if (!*sql) { os64_free(sql); return; }
    int64_t id = 0;
    // A busy workspace must not mask a query result or undo a target write.
    if (app.workspace_mode == SEPARATE_WORKSPACE)
        (void)q_record_run(app.workspace, app.provider->name, app.path, sql, &id);
    os64_ui_textfield_set(&app.ui, &app.search, "");
    if (id && browse("", false, 0, 0)) {
        os64_free(sql);
        return;
    }
    history_rows *list = &app.temporary;
    size_t pos = 0;
    while (pos < list->count && !os64_streq(sql, list->rows[pos].sql)) ++pos;
    if (pos == list->count && list->count < Q_HISTORY) ++list->count;
    else {
        if (pos == Q_HISTORY) --pos;
        os64_free(list->rows[pos].sql);
    }
    for (; pos; --pos) list->rows[pos] = list->rows[pos-1];
    list->rows[0] = (history_entry){.sql=sql};
    show_session();
}

static void refresh(void)
{
    app.transaction = app.db && app.provider->transaction(app.db);
    app.catalog.count = 0;
    app.catalog.clipped = false;
    app.catalog.error[0] = 0;
    if (app.db) app.provider->catalog(app.db, &app.catalog);
    app.schema.text = app.catalog.clipped ? "Schema +" : "Schema";
    os64_ui_listbox_set(&app.ui, &app.objects, app.catalog.count, -1);
    os64_ui_mark_dirty(&app.ui, &app.objects.w);
    os64_ui_mark_dirty(&app.ui, &app.schema);
    captions();
    if (*app.catalog.error) note(app.catalog.error);
}

static void show(const char *msg, bool rows)
{
    app.exportable = false;
    if (!grid_show(&app.table, rows ? app.result : NULL, msg)) {
        note("Grid unavailable. Previous display is stale.");
        return;
    }
    note(msg);
    app.exportable = rows && !app.result->clipped;
}

// The root directory cannot be a SQLite file. Reserve it for the editor
// shown before connecting and after Close DB.
static const char *pad_path(void)
{
    return app.db ? app.path : "/";
}

static bool pad_available(void)
{
    return *app.workspace && (!app.db || app.workspace_mode == SEPARATE_WORKSPACE);
}

static bool empty_editor(sbuf_t *next)
{
    if (sbuf_init(next)) return true;
    note("Cannot allocate an editor. Current document unchanged.");
    return false;
}

// Stage a blank buffer before giving up the previous connection. If loading
// fails, the new database opens without SQL intended for the old one.
static void switch_pad(sbuf_t *next)
{
    pad_release(&app.pad);
    if (app.workspace_mode != ACTIVE_WORKSPACE) {
        // A search result or a later page is not necessarily the newest run.
        const char *head = !app.session && !*app.filter && !app.page.offset &&
            !app.page.pins_only && app.count ? app.entries[0]->sql : NULL;
        if (!pad_available() ||
            !pad_read(&app.pad, app.workspace, app.provider->name, pad_path()) ||
            !pad_restore(&app.pad, next, head)) {
            pad_release(&app.pad);
            note("Scratchpad unavailable. Retry with Scratchpad or use Save SQL.");
        }
    }
    sbuf_free(&app.buffer);
    app.buffer = *next;
    reset_editor("");
    layout(&app.ui);
}

static bool save_pad(void)
{
    if (!pad_available() ||
        !pad_write(&app.pad, app.workspace, app.provider->name, pad_path(), &app.buffer))
        return false;
    captions();
    return true;
}

static void connect_to(const char *path, bool create)
{
    sbuf_t blank = {0};
    if (!*app.script && !empty_editor(&blank)) return;
    char error[Q_ERROR];
    void *next = app.provider->connect(path, create, error);
    if (!next) {
        sbuf_free(&blank);
        char message[Q_ERROR];
        os64_snprintf(message, sizeof(message), "%s%s",
                      app.db ? "Connection unchanged. " : "Open failed. ", error);
        note(message);
        return;
    }
    if (app.db) app.provider->disconnect(app.db);
    app.db = next;
    char cwd[OS64_DIRECTORY_PATH] = "";
    bool resolved = (*path == '/' || os64_getcwd(cwd, sizeof(cwd)) >= 0) &&
                    !os64_directory_path(cwd, path, app.path);
    if (!resolved) os64_strcopy(app.path, sizeof(app.path), path);
    show("Connected. Run the selection or the entire script with F5.", false);
    refresh();
    clear_history();
    if (!resolved || !*app.workspace) app.workspace_mode = NO_WORKSPACE;
    else if (app.provider == &q_sqlite && os64_streq(app.path, app.workspace))
        app.workspace_mode = ACTIVE_WORKSPACE;
    else app.workspace_mode = SEPARATE_WORKSPACE;
    if (app.workspace_mode != SEPARATE_WORKSPACE || !browse("", false, 0, 0))
        show_session();
    if (!*app.catalog.error) {
        bool saved = app.workspace_mode == ACTIVE_WORKSPACE ?
            q_sqlite_remember_workspace(app.db, app.path) :
            app.workspace_mode == SEPARATE_WORKSPACE &&
            q_remember_db(app.workspace, app.provider->name, app.path);
        if (!saved) note("Connected. Could not update recent databases.");
    }
    if (!*app.script) switch_pad(&blank);
}

// SQL runs between dispatcher turns. Progress calls can repaint and
// request cancellation, but cannot start a second provider operation.
static bool pump(void *user)
{
    (void)user;
    int64_t now = os64_micros();
    if (now - app.last_pump >= 16000) {
        app.last_pump = now;
        if (os64_ui_dispatcher_turn(&app.dispatcher, false) < 0) app.cancel = true;
    }
    return app.cancel;
}

static void run(enum action a)
{
    char *sql = a == RUN ? editor_sql(&app.buffer, &app.editor) : NULL;
    if (a == RUN && !sql) { note("Cannot read SQL. Select up to 1 MiB of text."); return; }
    const q_object *obj = a == DESCRIBE ? &app.catalog.objects[app.objects.selected] : NULL;
    q_operation op = a == BEGIN ? Q_BEGIN : a == COMMIT ? Q_COMMIT :
                     a == ROLLBACK ? Q_ROLLBACK : a == DESCRIBE ? Q_DESCRIBE : Q_SQL;
    app.busy = true;
    app.cancel = false;
    controls();
    note("Running...   Esc to stop");
    os64_ui_paint(&app.ui);
    int64_t start = app.last_pump = os64_micros();
    bool ok = app.provider->execute(app.db, op, sql, obj, app.result, pump, NULL);
    int64_t elapsed = os64_micros() - start;
    app.busy = false;
    if (sql) remember(sql);
    q_result *r = app.result;
    char summary[Q_ERROR];
    if (ok) {
        os64_snprintf(summary, sizeof(summary),
            "%s%lu row%s    %lu change%s    %u statement%s    %ld.%03ld ms",
            r->clipped ? "Limited preview / " : "", r->total, r->total == 1 ? "" : "s",
            r->changes, r->changes == 1 ? "" : "s", r->statements, r->statements == 1 ? "" : "s",
            elapsed/1000, elapsed%1000);
        show(summary, r->columns != 0);
    } else show(r->error, false);
    if (a != DESCRIBE) refresh();
}

static void request(enum action a)
{
    if (!enabled(a)) return;
    if (app.busy) {
        app.cancel = true;
        return;
    }
    if (!app.pending) app.pending = a;
}

// Freeze the paths for this popup. Another window may reorder the workspace
// before the pick arrives. Open the chosen file between dispatcher turns.
static void picked(void *user, size_t row)
{
    (void)user;
    if (!row || row > app.recents.count) return;
    os64_strcopy(app.reopen, sizeof(app.reopen), app.recents.paths[row-1]);
    request(REOPEN);
}

static void recent_menu(void)
{
    bool loaded = app.workspace_mode == ACTIVE_WORKSPACE ?
        q_sqlite_workspace_recents(app.db, &app.recents) :
        q_recent_dbs(app.workspace, app.provider->name, &app.recents);
    if (!loaded) {
        note("Cannot read recent databases. Check the workspace is available.");
        return;
    }
    const char *labels[Q_RECENTS + 1] = {"Recent databases"};
    bool available[Q_RECENTS + 1] = {false};
    char shortened[Q_RECENTS][128];
    size_t count = app.recents.count + 1;
    if (!app.recents.count) labels[0] = "No recent databases";
    for (size_t i = 1; i < count; i++) {
        const char *path = app.recents.paths[i-1];
        available[i] = !app.db || !os64_streq(path, app.path);
        labels[i] = path;
        // Menu labels fit 127 bytes. Keep the filename when shortening a
        // deep path and use the complete snapshot for the actual open.
        size_t len = os64_strlen(path);
        if (len >= sizeof(shortened[0])) {
            const char *tail = path + len - (sizeof(shortened[0]) - 4);
            while (((unsigned char)*tail & 0xc0) == 0x80) tail++;
            os64_snprintf(shortened[i-1], sizeof(shortened[0]), "...%s", tail);
            labels[i] = shortened[i-1];
        }
    }
    os64_ui_widget_t *button = &app.buttons[RECENT_DBS];
    os64_ui_menu_list_t list = {
        .labels = labels, .enabled = available, .count = count, .selected = count,
        .min_width = 240, .widget = button, .pick = picked
    };
    os64_gui_rect_t anchor = app.buttons[OPEN_DB].bounds;
    anchor.w = button->bounds.x + button->bounds.w - anchor.x;
    os64_ui_status_code_t rc = os64_ui_menu_open_list(app.menus, &list, anchor);
    if (rc != OS64_UI_OK && rc != OS64_UI_BUSY) note("Cannot open the recent databases menu.");
}

static void search_submit(os64_ui_textfield_t *field, void *user)
{
    (void)field; (void)user;
    request(FIND);
}

static void search_cancel(os64_ui_textfield_t *field, void *user)
{
    (void)field; (void)user;
    request(CLEAR);
}

static void history_pick(void *user, size_t row)
{
    (void)user;
    if (row == 0) request(FILTER_PINS);
    else if (row == 1) request(SWITCH_HISTORY);
    else if (row >= 3 && row < 3+Q_PERIODS) {
        app.proposed = (enum q_period)(row-3);
        if (app.proposed != app.page.period) request(RETENTION);
    }
}

static void history_menu(void)
{
    const char *labels[3+Q_PERIODS] = {
        app.page.pins_only ? "Show all queries" : "Pinned only",
        app.session ? "Retry saved history" : "Temporary queries",
        "Expire unpinned queries after"
    };
    bool active[3+Q_PERIODS] = {!app.session, app.session || app.temporary.count, false};
    for (size_t i = 0; i < Q_PERIODS; ++i) {
        labels[i+3] = periods[i];
        active[i+3] = !app.session;
    }
    os64_ui_widget_t *button = &app.buttons[HISTORY_MENU];
    os64_ui_menu_list_t list = {
        .labels=labels, .enabled=active, .count=3+Q_PERIODS,
        .selected=app.session ? 3+Q_PERIODS : 3+app.page.period,
        .min_width=250, .widget=button, .pick=history_pick
    };
    if (os64_ui_menu_open_list(app.menus, &list, button->bounds))
        note("Cannot open History settings.");
}

static void update_history(enum action a)
{
    int index = app.recent.selected;
    if (a == RETENTION) {
        if (!q_set_retention(app.workspace, app.provider->name, app.path, app.page.period, app.proposed)) {
            note("Could not change retention. Refresh history and retry.");
            return;
        }
        note("History retention updated for this database.");
    } else {
        history_entry *entry = a == REMOVE ? app.entries[app.removal] : selected_run();
        if (!entry) return;
        if (app.session) {
            history_rows *list = &app.temporary;
            size_t pos = (size_t)(entry-list->rows);
            os64_free(entry->sql);
            for (++pos; pos < list->count; ++pos) list->rows[pos-1] = list->rows[pos];
            --list->count;
            history_list(index);
            note("Removed from session history.");
            return;
        }
        if (!q_edit_history(app.workspace, app.provider->name, app.path, entry->id,
                            entry->sql, entry->pinned, a == REMOVE)) {
            note("Could not change this entry. Refresh history and retry.");
            return;
        }
        note(a == REMOVE ? "Removed from history." : entry->pinned ? "Unpinned query." : "Pinned query.");
    }
    if (!browse(app.filter, app.page.pins_only, app.page.offset, index))
        note("Change saved. Use Find to refresh history.");
}

// Hold the selected row and connection fixed until the modal child has
// drained. The write transaction rechecks the saved ID, SQL and pin state.
static bool decision_step(void)
{
    bool remove = app.decision == REMOVE;
    if (!app.box) {
        if (!os64_ui_dispatcher_can_create(&app.dispatcher)) return true;
        char message[192];
        if (remove) {
            // The dialog accepts single-line Western text. A preview with
            // arbitrary SQL bytes must not prevent removal.
            history_entry *entry = app.entries[app.removal];
            char preview[80];
            size_t n = 0;
            while (n < sizeof(preview)-4 && entry->sql[n]) {
                unsigned char c = (unsigned char)entry->sql[n];
                preview[n++] = c < 32 ? ' ' : c < 127 ? (char)c : '?';
            }
            preview[n] = 0;
            os64_snprintf(message, sizeof(message), "Remove this %squery from history?  %s%s",
                          entry->pinned ? "pinned " : "", preview, entry->sql[n] ? "..." : "");
        } else
            os64_snprintf(message, sizeof(message),
                "Expire unpinned queries after %s of inactivity for this database?", periods[app.proposed]);
        os64_ui_message_options_t opts = {
            .title=remove ? "Remove query" : "History retention", .message=message,
            .detail=remove ? "The SQL editor, scratchpad and files will stay unchanged." :
                "Older entries will be removed now. Running or recalling a query resets its timer.",
            .icon=OS64_UI_MESSAGE_WARNING, .buttons=OS64_UI_MESSAGE_CUSTOM,
            .labels={remove ? "Remove" : "Apply", "Cancel"}, .cancel=OS64_UI_REPLY_SECOND
        };
        if (!os64_ui_message_box_open(&app.box, &app.dispatcher, app.window, &opts)) return true;
        app.reply = OS64_UI_REPLY_CANCEL;
        note("Could not open the confirmation. Nothing changed.");
    }
    if (!app.reply) app.reply = os64_ui_message_box_result(app.box);
    if (!app.reply) return true;
    os64_ui_status_code_t rc = os64_ui_message_box_close(&app.box);
    if (rc == OS64_UI_BUSY) return true;
    if (rc) return false;
    if (app.reply == OS64_UI_REPLY_FIRST) update_history(app.decision);
    else if (app.reply == OS64_UI_REPLY_SECOND) note("History unchanged.");
    app.decision = NONE;
    app.reply = OS64_UI_REPLY_PENDING;
    return true;
}

static void find_history(enum action a)
{
    bool pins = !app.session && app.page.pins_only;
    if (a == CLEAR) os64_ui_textfield_set(&app.ui, &app.search, "");
    if (a == FILTER_PINS) pins = !pins;
    if (a == CLEAR) pins = false;
    int64_t offset = a == NEWER ? app.page.offset-Q_HISTORY :
                     a == OLDER ? app.page.offset+Q_HISTORY : 0;
    if (app.session) {
        os64_strcopy(app.filter, sizeof(app.filter), app.input);
        history_list(0);
    } else {
        if (!os64_streq(app.input, app.filter)) offset = 0;
        if (!browse(app.input, pins, offset, 0)) {
            os64_ui_textfield_set(&app.ui, &app.search, app.filter);
            return;
        }
    }
    if (!app.count) note("No matching queries.");
    else note("Select a query and choose Recall. F5 runs the editor.");
}

static void clicked(os64_ui_widget_t *w, void *user)
{
    (void)user;
    request(w - app.buttons);
}

static void close_window(os64_ui_t *ui)
{
    (void)ui;
    request(QUIT);
}

static void perform(enum action a, bool discard)
{
    if (!enabled(a)) return;
    if (a == KEEP || a == DISCARD) {
        enum action saved = app.confirm;
        app.confirm = NONE;
        layout(&app.ui);
        if (a == DISCARD) perform(saved, true);
        else note("Kept current SQL");
        return;
    }
    if (a == QUIT && app.transaction) {
        note("Commit or roll back the open transaction before closing.");
        return;
    }
    bool leaving = a == QUIT || a == REOPEN || a == CREATE || a == DISCONNECT;
    bool replaces = a == OPEN_SQL || a == PAD || a == RECALL;
    bool named = *app.script != 0;
    if (!discard && (replaces || leaving)) {
        const char *question = NULL;
        if (a == RECALL && (named || app.buffer.dirty ||
                            (app.pad.stored && (app.buffer.count > 1 || app.buffer.lines[0].len))))
            question = named ? "Replace script and scratchpad with recalled SQL?" :
                               "Replace current SQL with recalled SQL?";
        else if (app.buffer.dirty && named && (replaces || a == QUIT))
            question = "Discard unsaved SQL file edits?";
        else if (app.buffer.dirty && !named && (a == PAD || !save_pad()))
            question = app.workspace_mode == ACTIVE_WORKSPACE ? "Discard unsaved session SQL?" :
                       "Scratchpad not saved. Discard SQL? Keep to save a file.";
        if (question) {
            app.confirm = a;
            note(question);
            layout(&app.ui);
            return;
        }
    }
    switch (a) {
    case QUIT: app.running = false; break;
    case HISTORY_MENU: history_menu(); break;
    case SWITCH_HISTORY:
        if (!app.session) show_session();
        else if (browse("", false, 0, 0)) {
            os64_ui_textfield_set(&app.ui, &app.search, "");
            note(app.session ? "History recording is off." : "Showing saved queries.");
        }
        break;
    case FILTER_PINS: case FIND: case CLEAR: case NEWER: case OLDER:
        find_history(a);
        break;
    case PIN: update_history(a); break;
    case REMOVE: case RETENTION:
        if (a == RETENTION && app.proposed == Q_FOREVER) update_history(a);
        else {
            if (a == REMOVE) app.removal = (size_t)app.recent.selected;
            app.decision = a;
        }
        break;
    case RECENT_DBS: recent_menu(); break;
    case REOPEN: case CREATE: connect_to(app.reopen, a == CREATE); break;
    case PAD: {
        sbuf_t blank;
        if (!empty_editor(&blank)) break;
        if (app.workspace_mode == SEPARATE_WORKSPACE && !app.session &&
            browse("", false, 0, 0)) os64_ui_textfield_set(&app.ui, &app.search, "");
        note("Returned to the scratchpad.");
        switch_pad(&blank);
        break;
    }
    case OPEN_DB: case NEW_DB: case OPEN_SQL: case SAVE_SQL: case EXPORT:
        os64_ui_cancel_interaction(&app.ui);
        app.picking = a;
        break;
    case DISCONNECT: {
        sbuf_t blank = {0};
        if (!*app.script && !empty_editor(&blank)) break;
        app.provider->disconnect(app.db);
        app.db = NULL;
        app.workspace_mode = NO_WORKSPACE;
        clear_history();
        history_list(0);
        show("Disconnected. Open or create a database to run SQL.", false);
        refresh();
        if (!*app.script) switch_pad(&blank);
        break;
    }
    case RECALL: {
        history_entry entry = *selected_run();
        if (recall_sql(&app.buffer, entry.sql)) {
            if (named && pad_available())
                (void)pad_read(&app.pad, app.workspace, app.provider->name, pad_path());
            reset_editor("");
            layout(&app.ui);
            if (entry.id && !q_touch_run(app.workspace, app.provider->name, app.path, entry.id, entry.sql))
                note("Recalled SQL. Could not update history.");
            else note("Recalled SQL. Press F5 to run.");
        } else note("Cannot recall SQL");
        break;
    }
    case RUN: case DESCRIBE: case BEGIN: case COMMIT: case ROLLBACK: run(a); break;
    default: break;
    }
}

static void file_step(void)
{
    os64_ui_file_dialog_t *d = &app.dialog;
    enum action a = app.picking;
    if (!d->window && !app.closing_dialog) {
        if (!os64_ui_dispatcher_can_create(&app.dispatcher)) return;
        os64_ui_file_options_t opts = {
            .title = commands[a],
            .mode = a == OPEN_DB || a == OPEN_SQL ? OS64_UI_FILE_OPEN : OS64_UI_FILE_SAVE,
            .filename = a == EXPORT ? "results.csv" : a == SAVE_SQL ? "query.sql" :
                        a == NEW_DB ? "quarry.db" : NULL
        };
        if (!os64_ui_file_dialog_open(d, &app.dispatcher, app.window, &opts)) return;
        note("Cannot open file dialog");
        app.closing_dialog = true;
    }
    if (!app.closing_dialog && d->result == OS64_UI_FILE_PENDING) return;
    bool accepted = !app.closing_dialog && d->result == OS64_UI_FILE_ACCEPTED;
    bool replace = d->replace_existing;
    char path[OS64_DIRECTORY_PATH];
    os64_strcopy(path, sizeof(path), d->path);
    if (os64_ui_file_dialog_close(d)) return;
    app.closing_dialog = false;
    app.picking = NONE;
    if (!accepted) return;
    char error[Q_ERROR];
    if (a == OPEN_DB || a == NEW_DB) {
        if (a == NEW_DB && replace) note("File exists. Use Open DB to open it.");
        else {
            os64_strcopy(app.reopen, sizeof(app.reopen), path);
            perform(a == NEW_DB ? CREATE : REOPEN, false);
        }
    } else if (a == OPEN_SQL) {
        if (!load_sql(&app.buffer, path, error)) note(error);
        else {
            pad_release(&app.pad);
            reset_editor(path);
            layout(&app.ui);
            note("Loaded SQL. Press F5 to run.");
        }
    } else {
        bool csv = a == EXPORT;
        if (!save_document(&app.buffer, csv ? app.result : NULL, path, replace)) {
            note("Cannot save file. Check the path, permissions and available space.");
            return;
        }
        if (!csv) {
            bool cleared = !app.pad.stored ||
                q_save_scratchpad(app.workspace, app.provider->name, pad_path(), app.pad.stored, "");
            pad_release(&app.pad);
            os64_strcopy(app.script, sizeof(app.script), path);
            layout(&app.ui);
            captions();
            if (!cleared) {
                note("SQL saved. The older scratchpad could not be cleared.");
                return;
            }
        }
        note(csv ? "CSV exported" : "SQL saved");
    }
}

static void event(void *user, const os64_gui_event_t *e)
{
    (void)user;
    if (e->type == OS64_GUI_EVENT_INPUT_LOST || e->type == OS64_GUI_EVENT_WINDOW_FOCUS ||
        e->type == OS64_GUI_EVENT_WINDOW_COVERED)
        os64_memset(app.held, 0, sizeof(app.held));
    unsigned key = 0;
    if (e->type == OS64_GUI_EVENT_KEY_DOWN || e->type == OS64_GUI_EVENT_KEY_UP) {
        key = e->key.scancode + ((e->key.modifiers & OS64_GUI_MOD_HID) ? 256u : 0u);
        if (app.held[key]) {
            if (e->type == OS64_GUI_EVENT_KEY_UP) app.held[key] = false;
            return;
        }
    }
    if (app.picking && e->type != OS64_GUI_EVENT_WINDOW_RESIZE &&
        e->type != OS64_GUI_EVENT_APPEARANCE && e->type != OS64_GUI_EVENT_WINDOW_FOCUS &&
        e->type != OS64_GUI_EVENT_WINDOW_COVERED && e->type != OS64_GUI_EVENT_WINDOW_UNCOVERED &&
        e->type != OS64_GUI_EVENT_INPUT_LOST) return;
    if (e->type == OS64_GUI_EVENT_SETTINGS && !app.busy && !app.decision &&
        !os64_ui_menu_active(app.menus)) {
        if (enabled(HISTORY_MENU)) request(HISTORY_MENU);
        else if (!app.confirm) note("Open a database with saved history to change its settings.");
        return;
    }
    if (e->type == OS64_GUI_EVENT_KEY_DOWN && !os64_ui_menu_active(app.menus)) {
        if (os64_ui_key_is_esc(e) && (app.confirm || app.busy)) {
            request(app.confirm ? KEEP : STOP);
            return;
        }
        if (enabled(FIND) && os64_ui_shortcut_match((os64_ui_shortcut_t){'f', OS64_GUI_MOD_CTRL}, e)) {
            app.held[key] = true;
            os64_ui_set_focus(&app.ui, &app.search.w);
            os64_ui_textfield_select_all(&app.ui, &app.search);
            return;
        }
        static const struct { os64_ui_shortcut_t key; enum action action; } keys[] = {
            {{'r', OS64_GUI_MOD_CTRL}, RECENT_DBS},
            {{OS64_UI_KEY_F5, 0}, RUN}, {{OS64_UI_KEY_ENTER, OS64_GUI_MOD_CTRL}, RUN},
            {{'o', OS64_GUI_MOD_CTRL}, OPEN_SQL}, {{'s', OS64_GUI_MOD_CTRL}, SAVE_SQL},
            {{'w', OS64_GUI_MOD_CTRL}, PAD},
            {{'q', OS64_GUI_MOD_CTRL}, QUIT}
        };
        for (size_t i = 0; i < sizeof(keys)/sizeof(keys[0]); i++) {
            if (os64_ui_shortcut_match(keys[i].key, e)) {
                app.held[key] = true;
                request(keys[i].action);
                return;
            }
        }
    }
    os64_ui_dispatch(&app.ui, e);
    finish_font();
}

static void label(os64_ui_widget_t *w, const char *title)
{
    os64_ui_label(w, title);
    os64_ui_add_child(&app.root, w);
}

static bool build(void)
{
    app.result = os64_malloc(sizeof(*app.result));
    if (!app.result || !sbuf_init(&app.buffer)) return false;
    app.ui.on_resize = layout;
    app.ui.on_close = close_window;
    os64_ui_panel(&app.root);
    app.text = sbuf_textbuf_template;
    app.text.user = &app.buffer;
    os64_ui_textview(&app.editor, &app.text, changed, sync_scroll, NULL);
    os64_ui_scrollbar(&app.vertical, scroll, NULL);
    os64_ui_scrollbar(&app.horizontal, scroll, NULL);
    app.horizontal.horizontal = true;
    os64_ui_listbox(&app.objects, 0, list_label, selected, &app.objects);
    os64_ui_textfield(&app.search, app.input, sizeof(app.input), search_submit, search_cancel, NULL);
    os64_ui_listbox(&app.recent, 0, list_label, selected, &app.recent);
    os64_ui_selection_init(&app.table.selection);
    os64_ui_dataview_init(&app.table.view);
    label(&app.connection, app.heading);
    app.banner = *app.connection.cls;
    app.banner.paint = banner;
    app.connection.cls = &app.banner;
    label(&app.query, app.query_name);
    label(&app.schema, "Schema");
    label(&app.history, app.history_title);
    os64_strcopy(app.history_title, sizeof(app.history_title), "History");
    label(&app.results, "Results");
    label(&app.status, app.message);
    for (int i = 1; i < QUIT; i++) {
        os64_ui_button(&app.buttons[i], commands[i], clicked, NULL);
        os64_ui_add_child(&app.root, &app.buttons[i]);
    }
    // Borrow the runtime button class. A direct reference to the shared
    // data symbol would make the linker emit a copy relocation.
    app.arrow = *app.buttons[OPEN_DB].cls;
    app.arrow.paint = arrow;
    app.buttons[HISTORY_MENU].cls = &app.arrow;
    app.buttons[RECENT_DBS].cls = &app.arrow;
    char home[OS64_DIRECTORY_PATH];
    if (!os64_directory_home(home))
        os64_directory_join(home, ".quarry.db", app.workspace);
    (void)os64_ui_menu_session_create(&app.dispatcher, &app.ui, app.window, NULL, NULL, NULL, &app.menus);
    os64_ui_add_child(&app.root, &app.editor.w);
    os64_ui_add_child(&app.root, &app.vertical.w);
    os64_ui_add_child(&app.root, &app.horizontal.w);
    os64_ui_add_child(&app.root, &app.objects.w);
    os64_ui_add_child(&app.root, &app.search.w);
    os64_ui_add_child(&app.root, &app.recent.w);
    os64_ui_add_child(&app.root, &app.table.view.w);
    os64_ui_set_root(&app.ui, &app.root);
    if (measure(&app.ui, &app.metrics) ||
        os64_ui_font_planner(&app.ui, plan_font, commit_font, discard_font, NULL)) return false;
    (void)os64_ui_font_follow(&app.ui);
    finish_font();
    layout(&app.ui);
    controls();
    captions();
    note("F5 runs the selection or script. Esc stops a running query.");
    os64_ui_set_focus(&app.ui, &app.editor.w);
    return grid_show(&app.table, NULL, "Open a database or create one to get started.");
}

int main(int argc, char **argv)
{
    q_startup startup;
    int parsed = q_parse_startup(argc, argv, &startup);
    if (parsed) return parsed == OS64_ARG_HELP ? 0 : 2;
    app.provider = &q_sqlite;
    os64_ui_window_options_t opts = {
        .title="Quarry", .x=60, .y=48, .content_width=980, .content_height=640,
        .flags=OS64_GUI_WINDOW_HAS_SETTINGS,
        .remember={"quarry-window.conf", OS64_WINDOW_REMEMBER_POSITION_AND_SIZE}
    };
    if (os64_ui_window_open(&app.ui, &app.draw, &app.window, &opts)) {
        os64_hprintf(OS64_STDERR, "Quarry requires the Os64 desktop.\n");
        if (app.window > 0) os64_gui_window_destroy(app.window);
        return 1;
    }
    os64_gui_window_set_min_size(app.window, 760, 430);
    os64_ui_dispatcher_init(&app.dispatcher, NULL);
    bool registered = !os64_ui_dispatcher_add(&app.dispatcher, app.window, &app.ui, event, NULL, NULL);
    int rc = 1;
    if (registered && build()) {
        rc = 0;
        char error[Q_ERROR];
        if (startup.script && !load_sql(&app.buffer, startup.script, error)) {
            // A failed explicit load must not silently substitute another query.
            note(error);
        } else {
            if (startup.script) {
                reset_editor(startup.script);
                layout(&app.ui);
                note("Loaded SQL. Choose a database to run it.");
            }
            if (startup.database) connect_to(startup.database, false);
            else if (!startup.script) {
                sbuf_t blank;
                if (empty_editor(&blank)) switch_pad(&blank);
            }
        }
        controls();
        app.running = true;
        os64_ui_paint(&app.ui);
        while (app.running && !app.ui.quit) {
            bool wait = !app.decision || (app.box && !app.reply);
            if (os64_ui_dispatcher_turn(&app.dispatcher, wait) < 0) { rc = 1; break; }
            if (!app.pending && !app.picking && !app.decision) continue;
            if (app.pending) {
                enum action a = app.pending;
                app.pending = NONE;
                perform(a, false);
            }
            if (app.decision) {
                if (!decision_step()) return 1;
                if (app.decision) continue;
            }
            if (app.picking) file_step();
            controls();
            if (!app.picking && !app.confirm && !os64_ui_menu_active(app.menus))
                os64_ui_set_focus(&app.ui, &app.editor.w);
            os64_ui_paint(&app.ui);
        }
    } else os64_hprintf(OS64_STDERR, "Quarry could not initialize the workbench.\n");
    if (app.db) app.provider->disconnect(app.db);
    if (os64_ui_message_box_close(&app.box)) return 1;
    if (os64_ui_file_dialog_close(&app.dialog)) return 1;
    if (app.menus && os64_ui_menu_session_dispose(app.menus)) return 1;
    if (os64_ui_font_release(&app.ui) != OS64_FONT_OK) return 1;
    os64_ui_selection_dispose(&app.table.selection);
    pad_release(&app.pad);
    sbuf_free(&app.buffer);
    free_rows(&app.saved);
    free_rows(&app.temporary);
    os64_free(app.result);
    if (registered) os64_ui_dispatcher_destroy(&app.dispatcher, app.window);
    else os64_gui_window_destroy(app.window);
    return rc;
}
