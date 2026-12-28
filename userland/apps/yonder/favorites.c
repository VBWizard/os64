#include "favorites.h"
#include "html/html.h"
#include "os64/mem.h"
#include "os64/str.h"

typedef os64_html_node_t Node;

static const Node *child(const Node *parent, os64_html_tag_t tag)
{
    for (const Node *n = parent->first_child; n; n = n->next)
        if (n->kind == OS64_HTML_ELEMENT && n->ns == OS64_HTML_NS_HTML && n->tag == tag)
            return n;
    return NULL;
}

static char *copy(const char *s)
{
    size_t bytes = os64_strlen(s) + 1;
    char *result = os64_malloc(bytes);
    if (result)
        os64_memcpy(result, s, bytes);
    return result;
}

/* A title can span text nodes, including inline markup. The parser bounds
 * tree depth and input size before the bookmark walk begins. */
static size_t title_text(const Node *element, char *out)
{
    size_t length = 0;
    for (const Node *n = element->first_child; n; n = n->next) {
        if (n->kind == OS64_HTML_TEXT) {
            if (out)
                os64_memcpy(out + length, n->text, n->text_len);
            length += n->text_len;
        } else if (n->kind == OS64_HTML_ELEMENT) {
            length += title_text(n, out ? out + length : NULL);
        }
    }
    return length;
}

static void free_entries(yonder_favorite_t *entry)
{
    while (entry) {
        yonder_favorite_t *next = entry->next;
        free_entries(entry->children);
        os64_free(entry->title);
        os64_free(entry->url);
        os64_free(entry->icon);
        os64_free(entry);
        entry = next;
    }
}

void yonder_favorites_free(yonder_favorites_t *favorites)
{
    if (favorites) {
        free_entries(favorites->first);
        os64_free(favorites);
    }
}

static bool read_list(const Node *list, yonder_favorites_t *tree, yonder_favorite_t **tail,
                      yonder_favorite_t *parent)
{
    /* Chrome leaves DT open around a folder's DL. Writers that close the DT
     * put the DL beside it instead. A pending folder belongs to this list. */
    yonder_favorite_t *pending = NULL;
    for (const Node *n = list->first_child; n; n = n->next) {
        if (n->kind != OS64_HTML_ELEMENT || n->ns != OS64_HTML_NS_HTML)
            continue;
        if (n->tag == OS64_HTML_TAG_DL && pending) {
            if (!read_list(n, tree, &pending->children, pending))
                return false;
            pending = NULL;
        }
        if (n->tag != OS64_HTML_TAG_DT)
            continue;
        pending = NULL;
        const Node *label = child(n, OS64_HTML_TAG_H3);
        bool folder = label != NULL;
        if (!folder)
            label = child(n, OS64_HTML_TAG_A);
        if (!label)
            continue;
        const os64_html_attr_t *href = os64_html_attr(label, "href");
        if (!folder && (!href || !href->value[0]))
            continue;

        yonder_favorite_t *entry = os64_calloc(1, sizeof(*entry));
        if (!entry)
            return false;
        entry->parent = parent;
        *tail = entry;
        tail = &entry->next;
        size_t length = title_text(label, NULL);
        entry->title = os64_malloc(length + 1);
        if (!entry->title)
            return false;
        title_text(label, entry->title);
        entry->title[length] = 0;
        if (folder) {
            const os64_html_attr_t *marker = os64_html_attr(label, "personal_toolbar_folder");
            if (!parent && !tree->bar && marker && os64_streq_nocase(marker->value, "true"))
                tree->bar = entry;
            if (os64_html_attr(label, "data-yonder-last-folder"))
                tree->last_folder = entry;
            const Node *nested = child(n, OS64_HTML_TAG_DL);
            if (nested) {
                if (!read_list(nested, tree, &entry->children, entry))
                    return false;
            } else {
                pending = entry;
            }
        } else {
            entry->url = copy(href->value);
            const os64_html_attr_t *icon = os64_html_attr(label, "icon");
            if (icon)
                entry->icon = copy(icon->value);
            if (!entry->url || (icon && !entry->icon))
                return false;
        }
    }
    return true;
}

yonder_favorites_t *yonder_favorites_read(const void *bytes, size_t length)
{
    os64_html_options_t options = os64_html_options_default();
    options.max_bytes = YONDER_FAVORITES_MAX;
    options.charset = "utf-8";
    if (!bytes || !length || length > options.max_bytes)
        return NULL;
    os64_html_parser_t *parser = os64_html_parser_new(&options);
    if (!parser)
        return NULL;
    int64_t status = os64_html_parser_feed(parser, bytes, length);
    os64_html_document_t *doc = os64_html_parser_finish(parser);
    yonder_favorites_t *tree = NULL;
    const Node *type = doc->document->first_child;
    while (type && type->kind != OS64_HTML_DOCTYPE)
        type = type->next;
    if (status == OS64_HTML_OK && !doc->refusal && !doc->truncated && doc->body && type &&
        os64_streq_nocase(type->name, "netscape-bookmark-file-1")) {
        const Node *list = child(doc->body, OS64_HTML_TAG_DL);
        if (list) {
            tree = os64_calloc(1, sizeof(*tree));
            if (tree)
                tree->last_at_root = os64_html_attr(list, "data-yonder-last-folder") != NULL;
            if (tree && !read_list(list, tree, &tree->first, NULL)) {
                yonder_favorites_free(tree);
                tree = NULL;
            }
        }
    }
    os64_html_document_free(doc);
    return tree;
}

void yonder_favorites_merge(yonder_favorites_t *saved, yonder_favorites_t *incoming)
{
    yonder_favorite_t **tail = &saved->first;
    while (*tail)
        tail = &(*tail)->next;
    for (yonder_favorite_t *entry = incoming->first, *next; entry; entry = next) {
        next = entry->next;
        entry->next = NULL;
        if (entry == incoming->bar && saved->bar) {
            yonder_favorite_t **end = &saved->bar->children;
            while (*end)
                end = &(*end)->next;
            for (yonder_favorite_t *c = entry->children; c; c = c->next)
                c->parent = saved->bar;
            *end = entry->children;
            entry->children = NULL;
            incoming->bar = NULL;
            free_entries(entry);
        } else {
            if (entry == incoming->bar)
                saved->bar = entry;
            *tail = entry;
            tail = &entry->next;
        }
    }
    incoming->first = incoming->bar = incoming->last_folder = NULL;
}

typedef struct {
    char *bytes;
    size_t used;
} Writer;

static bool emit(Writer *w, const char *s, size_t length)
{
    if (length > YONDER_FAVORITES_MAX - w->used)
        return false;
    if (w->bytes)
        os64_memcpy(w->bytes + w->used, s, length);
    w->used += length;
    return true;
}

#define LITERAL(w, s) emit(w, s, sizeof(s) - 1)

static bool escaped(Writer *w, const char *s)
{
    const char *start = s;
    for (;; s++) {
        if (*s && *s != '&' && *s != '"' && *s != '<' && *s != '>')
            continue;
        if (!emit(w, start, (size_t)(s - start)))
            return false;
        if (!*s)
            return true;
        const char *entity = *s == '&' ? "&amp;" : *s == '"' ? "&quot;" :
                             *s == '<' ? "&lt;" : "&gt;";
        if (!emit(w, entity, os64_strlen(entity)))
            return false;
        start = s + 1;
    }
}

static bool write_list(Writer *w, const yonder_favorite_t *entry, const yonder_favorites_t *tree, bool root)
{
    if (!LITERAL(w, "<DL") || (root && tree->last_at_root && !LITERAL(w, " DATA-YONDER-LAST-FOLDER")) ||
        !LITERAL(w, "><p>\n"))
        return false;
    for (; entry; entry = entry->next) {
        if (!entry->url) {
            if (!LITERAL(w, "<DT><H3") ||
                (entry == tree->last_folder && !LITERAL(w, " DATA-YONDER-LAST-FOLDER")) ||
                (entry == tree->bar && !LITERAL(w, " PERSONAL_TOOLBAR_FOLDER=\"true\"")) ||
                !LITERAL(w, ">") || !escaped(w, entry->title) || !LITERAL(w, "</H3>\n") ||
                !write_list(w, entry->children, tree, false))
                return false;
        } else if (!LITERAL(w, "<DT><A HREF=\"") || !escaped(w, entry->url) ||
                   (entry->icon && (!LITERAL(w, "\" ICON=\"") || !escaped(w, entry->icon))) ||
                   !LITERAL(w, "\">") || !escaped(w, entry->title) || !LITERAL(w, "</A>\n")) {
            return false;
        }
    }
    return LITERAL(w, "</DL><p>\n");
}

static bool write_tree(Writer *w, const yonder_favorites_t *tree)
{
    return LITERAL(w, "<!DOCTYPE NETSCAPE-Bookmark-file-1>\n<META CHARSET=\"UTF-8\">\n"
                      "<TITLE>Favorites</TITLE>\n<H1>Favorites</H1>\n") &&
           write_list(w, tree->first, tree, true);
}

char *yonder_favorites_write(const yonder_favorites_t *tree, size_t *length)
{
    Writer w = {0};
    if (!write_tree(&w, tree))
        return NULL;
    w.bytes = os64_malloc(w.used + 1);
    if (!w.bytes)
        return NULL;
    w.used = 0;
    write_tree(&w, tree);
    w.bytes[w.used] = 0;
    *length = w.used;
    return w.bytes;
}

static yonder_favorite_t **siblings(yonder_favorites_t *tree, yonder_favorite_t *parent)
{
    return parent ? &parent->children : &tree->first;
}

static void append(yonder_favorites_t *tree, yonder_favorite_t *parent, yonder_favorite_t *entry)
{
    yonder_favorite_t **tail = siblings(tree, parent);
    while (*tail)
        tail = &(*tail)->next;
    *tail = entry;
    entry->parent = parent;
}

static yonder_favorite_t *make_entry(const char *title, const char *url)
{
    yonder_favorite_t *entry = os64_calloc(1, sizeof(*entry));
    if (entry) {
        entry->title = copy(title);
        entry->url = url ? copy(url) : NULL;
        if (!entry->title || (url && !entry->url)) {
            free_entries(entry);
            return NULL;
        }
    }
    return entry;
}

bool yonder_favorites_ensure_bar(yonder_favorites_t *tree)
{
    if (!tree->bar) {
        tree->bar = make_entry("Favorites Bar", NULL);
        if (!tree->bar)
            return false;
        append(tree, NULL, tree->bar);
    }
    return true;
}

/* An Os64 absolute file path and its displayed file URL open the same page. */
static const char *address_key(const char *url)
{
    return os64_strlen(url) >= 8 && !os64_memcmp(url, "file:///", 8) ? url + 7 : url;
}

yonder_favorite_t *yonder_favorite_by_url(yonder_favorite_t *first, const char *url)
{
    for (yonder_favorite_t *e = first; e; e = e->next) {
        if (e->url && os64_streq(address_key(e->url), address_key(url)))
            return e;
        if (e->children) {
            yonder_favorite_t *found = yonder_favorite_by_url(e->children, url);
            if (found)
                return found;
        }
    }
    return NULL;
}

static bool same_entry(const yonder_favorite_t *a, const yonder_favorite_t *b)
{
    return os64_streq(a->title, b->title) &&
           (a->url && b->url ? os64_streq(a->url, b->url) : a->url == b->url);
}

/* A folder is identified within its parent. For identical siblings keep the
 * selected occurrence and check the multiplicity before changing a copy.
 * An unrelated insertion or removal therefore does not retarget the edit. */
static yonder_favorite_t *resolve(yonder_favorites_t *disk, const yonder_favorites_t *snapshot,
                                  const yonder_favorite_t *item)
{
    if (item == snapshot->bar)
        return disk->bar;
    yonder_favorite_t *parent = item->parent ? resolve(disk, snapshot, item->parent) : NULL;
    if (item->parent && !parent)
        return NULL;
    size_t count = 0, index = 0;
    for (const yonder_favorite_t *s = item->parent ? item->parent->children : snapshot->first; s; s = s->next) {
        if (s == item)
            index = count;
        if (same_entry(s, item))
            count++;
    }
    size_t seen = 0;
    yonder_favorite_t *match = NULL;
    for (yonder_favorite_t *s = *siblings(disk, parent); s; s = s->next)
        if (same_entry(s, item) && seen++ == index)
            match = s;
    return seen == count ? match : NULL;
}

static void unlink_entry(yonder_favorites_t *tree, yonder_favorite_t *e)
{
    yonder_favorite_t **p = siblings(tree, e->parent);
    while (*p != e)
        p = &(*p)->next;
    *p = e->next;
    e->next = NULL;
}

const char *yonder_favorites_apply(yonder_favorites_t *tree, const yonder_favorite_edit_t *edit)
{
    const char *memory = "Out of memory editing Favorites.";
    if (!yonder_favorites_ensure_bar(tree))
        return memory;
    yonder_favorite_t *old = edit->original ? resolve(tree, edit->snapshot, edit->original) : NULL;
    if (edit->original && !old)
        return "This favorite changed in another window. Reopen it to edit the current version.";
    if (edit->remove) {
        if (!old || !old->url)
            return "Select a saved link to remove.";
        unlink_entry(tree, old);
        free_entries(old);
        return NULL;
    }
    if (!edit->url || !edit->url[0])
        return "Enter an address for this favorite.";
    if (!old && yonder_favorite_by_url(tree->first, edit->url) &&
        !yonder_favorite_by_url(edit->snapshot->first, edit->url))
        return "This address was saved in another window. Reopen it to edit that favorite.";
    yonder_favorite_t *parent = edit->folder ? resolve(tree, edit->snapshot, edit->folder) : NULL;
    if (edit->folder && !parent)
        return "The selected folder changed. Reopen the editor to choose a folder.";
    if (edit->new_folder && edit->new_folder[0]) {
        yonder_favorite_t *folder = make_entry(edit->new_folder, NULL);
        if (!folder)
            return memory;
        append(tree, parent, folder);
        parent = folder;
    }
    yonder_favorite_t *entry = make_entry(edit->title, edit->url);
    if (entry && edit->icon && !(entry->icon = copy(edit->icon))) {
        free_entries(entry);
        entry = NULL;
    }
    if (!entry)
        return memory;
    if (old) {
        if (!entry->icon && os64_streq(old->url, entry->url)) {
            entry->icon = old->icon;
            old->icon = NULL;
        }
        if (old->parent == parent) {
            yonder_favorite_t **p = siblings(tree, parent);
            while (*p != old)
                p = &(*p)->next;
            *p = entry;
            entry->parent = parent;
            entry->next = old->next;
            old->next = NULL;
        } else {
            unlink_entry(tree, old);
            append(tree, parent, entry);
        }
        free_entries(old);
    } else {
        append(tree, parent, entry);
    }
    tree->last_folder = parent;
    tree->last_at_root = parent == NULL;
    return NULL;
}
