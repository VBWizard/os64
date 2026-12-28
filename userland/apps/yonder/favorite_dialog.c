#include "favorite_dialog.h"
#include "favorites_file.h"
#include "os64/ui_settings.h"
#include "os64/mem.h"
#include "os64/str.h"

typedef struct {
    const yonder_favorite_t *folder;
    char label[192];
} FolderRow;

static struct {
    os64_ui_settings_t dialog;
    os64_ui_textfield_t name, address, folder_name;
    os64_ui_widget_t name_label, address_label, folders_label;
    os64_ui_listbox_t folders;
    os64_ui_checkbox_t create;
    FolderRow *rows;
    size_t count, capacity;
    char *title, *url;
    char *icon, *icon_url;  /* The page's picture and the address it is of, or NULL. */
    char new_name[256];
    const char *profile;
    yonder_favorite_edit_t edit;
    yonder_favorites_t *result;
} s;

static bool folder_row(const yonder_favorite_t *folder, size_t depth)
{
    if (s.count == s.capacity) {
        size_t more = s.capacity ? 2 * s.capacity : 16;
        FolderRow *p = os64_realloc(s.rows, more * sizeof(*p));
        if (!p)
            return false;
        s.rows = p;
        s.capacity = more;
    }
    FolderRow *row = &s.rows[s.count++];
    row->folder = folder;
    size_t indent = depth > 16 ? 32 : 2 * depth;
    os64_memset(row->label, ' ', indent);
    const char *label = !folder ? "Favorites" : folder->title[0] ? folder->title : "Untitled folder";
    size_t len = os64_strlen(label), room = sizeof(row->label) - indent;
    if (len >= room) {
        len = room - 4;
        while (len && ((unsigned char)label[len] & 0xc0) == 0x80)
            len--;
        os64_memcpy(row->label + indent, label, len);
        os64_strcopy(row->label + indent + len, room - len, "...");
    } else {
        os64_strcopy(row->label + indent, room, label);
    }
    return true;
}

static bool list_folders(const yonder_favorite_t *first, size_t depth)
{
    for (const yonder_favorite_t *f = first; f; f = f->next)
        if (!f->url && (!folder_row(f, depth) || !list_folders(f->children, depth + 1)))
            return false;
    return true;
}

static const char *label_at(size_t i, void *user)
{
    (void)user;
    return i < s.count ? s.rows[i].label : "";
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
    int32_t left = 0;
    if (os64_ui_button_width(&d->ui, OS64_FONT_ROLE_UI, "New folder", 10, &left) != OS64_FONT_OK)
        return false;
    left += row;
    if (b.w < left + 2 * row)
        return false;
    int32_t field_x = b.x + left, fw = b.w - left;
    place(&s.name_label, (os64_gui_rect_t){b.x,b.y,left,row}, staged);
    place(&s.name.w, (os64_gui_rect_t){field_x,b.y,fw,row}, staged);
    place(&s.address_label, (os64_gui_rect_t){b.x,b.y+row,left,row}, staged);
    place(&s.address.w, (os64_gui_rect_t){field_x,b.y+row,fw,row}, staged);
    place(&s.folders_label, (os64_gui_rect_t){b.x,b.y+2*row,b.w,row}, staged);
    place(&s.folders.w, (os64_gui_rect_t){b.x,b.y+3*row,b.w,4*row}, staged);
    place(&s.create.w, (os64_gui_rect_t){b.x,b.y+7*row,left,row}, staged);
    place(&s.folder_name.w, (os64_gui_rect_t){field_x,b.y+7*row,fw,row}, staged);
    return true;
}

static void new_folder(os64_ui_checkbox_t *c, void *user)
{
    (void)user;
    os64_ui_set_enabled(&s.dialog.ui, &s.folder_name.w, c->checked);
    if (c->checked)
        os64_ui_set_focus(&s.dialog.ui, &s.folder_name.w);
}

static void apply(os64_ui_settings_t *d, bool save)
{
    if (s.result)
        return;
    if (save && s.create.checked && !s.new_name[0]) {
        os64_ui_settings_report(d, "Enter a name for the new folder.");
        os64_ui_set_focus(&d->ui, &s.folder_name.w);
        return;
    }
    if (save && (s.folders.selected < 0 || (size_t)s.folders.selected >= s.count)) {
        os64_ui_settings_report(d, "Choose a destination folder.");
        return;
    }
    s.edit.remove = !save;
    s.edit.folder = save ? s.rows[s.folders.selected].folder : NULL;
    s.edit.title = s.title;
    s.edit.url = s.url;
    s.edit.new_folder = s.create.checked ? s.new_name : NULL;
    s.edit.icon = s.icon && os64_streq(s.url, s.icon_url) ? s.icon : NULL;
    const char *error = yonder_favorites_save(s.profile, &s.edit, &s.result);
    if (error)
        os64_ui_settings_report(d, error);
    else
        d->ui.quit = true;
}

static void submit(os64_ui_textfield_t *field, void *user)
{
    (void)field;
    (void)user;
    apply(&s.dialog, true);
}

static char *duplicate(const char *text)
{
    size_t bytes = os64_strlen(text) + 1;
    char *result = os64_malloc(bytes);
    if (result)
        os64_memcpy(result, text, bytes);
    return result;
}

static void release_fields(void)
{
    os64_free(s.rows);
    os64_free(s.title);
    os64_free(s.url);
    os64_free(s.icon);
    os64_free(s.icon_url);
    s.rows = NULL;
    s.title = s.url = s.icon = s.icon_url = NULL;
    s.count = s.capacity = 0;
}

int64_t yonder_favorite_dialog_window(void)
{
    return s.dialog.window;
}

yonder_favorites_t *yonder_favorite_dialog_result(void)
{
    if (s.dialog.window > 0)
        return NULL;
    release_fields();
    yonder_favorites_t *result = s.result;
    s.result = NULL;
    return result;
}

void yonder_favorite_dialog_close(void)
{
    os64_ui_settings_close(&s.dialog);
    yonder_favorites_free(yonder_favorite_dialog_result());
}

bool yonder_favorite_dialog_open(int64_t parent, os64_ui_dispatcher_t *dispatcher, const char *profile,
                                 yonder_favorites_t *tree, const yonder_favorite_t *original,
                                 const char *title, const char *url, const char *icon)
{
    if (original) {
        title = original->title;
        url = original->url;
    }
    if (icon) {
        // Without the memory for them the favorite is saved with no picture.
        s.icon = duplicate(icon);
        s.icon_url = s.icon ? duplicate(url) : NULL;
        if (!s.icon_url) {
            os64_free(s.icon);
            s.icon = NULL;
        }
    }
    size_t tc = os64_strlen(title) + 1025, uc = os64_strlen(url) + 2049;
    s.title = os64_malloc(tc);
    s.url = os64_malloc(uc);
    if (!s.title || !s.url || !folder_row(NULL, 0) || !list_folders(tree->first, 1) ||
        !os64_ui_settings_open(&s.dialog, parent, original ? "Edit favorite" : "Add favorite",
                               8, arrange, apply, NULL)) {
        release_fields();
        return false;
    }

    s.profile = profile;
    s.edit = (yonder_favorite_edit_t){.snapshot = tree, .original = original};
    os64_ui_settings_t *d = &s.dialog;
    d->actions[0].text = "Remove";
    d->actions[1].text = "Save";
    d->actions[2].text = "Cancel";
    os64_ui_set_hidden(&d->ui, &d->actions[0], !original);
    os64_ui_label(&s.name_label, "Name");
    os64_ui_label(&s.address_label, "Address");
    os64_ui_label(&s.folders_label, "Folder");
    os64_ui_textfield(&s.name, s.title, tc, submit, NULL, NULL);
    os64_ui_textfield(&s.address, s.url, uc, submit, NULL, NULL);
    os64_ui_listbox(&s.folders, s.count, label_at, NULL, NULL);
    os64_ui_checkbox(&s.create, "New folder", false, new_folder, NULL);
    os64_ui_textfield(&s.folder_name, s.new_name, sizeof(s.new_name), submit, NULL, NULL);
    os64_ui_widget_t *kids[] = {&s.name_label, &s.name.w, &s.address_label, &s.address.w,
        &s.folders_label, &s.folders.w, &s.create.w, &s.folder_name.w};
    for (size_t i = 0; i < sizeof(kids)/sizeof(kids[0]); i++)
        os64_ui_add_child(&d->body, kids[i]);
    os64_ui_textfield_set(&d->ui, &s.name, title);
    os64_ui_textfield_set(&d->ui, &s.address, url);
    os64_ui_set_enabled(&d->ui, &s.folder_name.w, false);
    os64_ui_settings_ready(d);
    const yonder_favorite_t *dest = original ? original->parent :
        tree->last_at_root ? NULL : tree->last_folder ? tree->last_folder : tree->bar;
    size_t index = 0;
    while (index + 1 < s.count && s.rows[index].folder != dest)
        index++;
    os64_ui_listbox_set(&d->ui, &s.folders, s.count, (int)index);
    os64_ui_set_focus(&d->ui, &s.name.w);
    os64_ui_textfield_select_all(&d->ui, &s.name);
    os64_ui_paint(&d->ui);
    if (!os64_ui_settings_attach(d, dispatcher)) {
        yonder_favorite_dialog_close();
        return false;
    }
    return true;
}
