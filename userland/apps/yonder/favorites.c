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
                      bool top_level)
{
    /* Chrome leaves DT open around a folder's DL. Writers that close the DT
     * put the DL beside it instead. A pending folder belongs to this list. */
    yonder_favorite_t *pending = NULL;
    for (const Node *n = list->first_child; n; n = n->next) {
        if (n->kind != OS64_HTML_ELEMENT || n->ns != OS64_HTML_NS_HTML)
            continue;
        if (n->tag == OS64_HTML_TAG_DL && pending) {
            if (!read_list(n, tree, &pending->children, false))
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
            if (top_level && !tree->bar && marker && os64_streq_nocase(marker->value, "true"))
                tree->bar = entry;
            const Node *nested = child(n, OS64_HTML_TAG_DL);
            if (nested) {
                if (!read_list(nested, tree, &entry->children, false))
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
            if (tree && !read_list(list, tree, &tree->first, true)) {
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
    incoming->first = incoming->bar = NULL;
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

static bool write_list(Writer *w, const yonder_favorite_t *entry, const yonder_favorite_t *bar)
{
    if (!LITERAL(w, "<DL><p>\n"))
        return false;
    for (; entry; entry = entry->next) {
        if (!entry->url) {
            if (!LITERAL(w, "<DT><H3") ||
                (entry == bar && !LITERAL(w, " PERSONAL_TOOLBAR_FOLDER=\"true\"")) ||
                !LITERAL(w, ">") || !escaped(w, entry->title) || !LITERAL(w, "</H3>\n") ||
                !write_list(w, entry->children, bar))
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
           write_list(w, tree->first, tree->bar);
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
