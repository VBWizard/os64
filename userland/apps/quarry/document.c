#include "workbench.h"

#include "workspace.h"

static bool contains_nul(const sbuf_line_t *line)
{
    for (size_t i = 0; i < line->len; i++) if (!line->bytes[i]) return true;
    return false;
}

// Textview anchors and carets are byte offsets. A backwards selection
// must yield the same SQL, including newlines, as a forwards selection.
char *editor_sql(const sbuf_t *b, const os64_ui_textview_t *v)
{
    size_t first = 0, start = 0, last = b->count - 1, end = b->lines[last].len;
    if (v && v->sel && (v->sel_line != v->cur_line || v->sel_col != v->cur_col)) {
        bool forward = v->sel_line < v->cur_line ||
                       (v->sel_line == v->cur_line && v->sel_col < v->cur_col);
        first = forward ? v->sel_line : v->cur_line;
        last = forward ? v->cur_line : v->sel_line;
        start = forward ? v->sel_col : v->cur_col;
        end = forward ? v->cur_col : v->sel_col;
    }
    size_t n = 0;
    for (size_t i = first; i <= last; i++) {
        size_t len = (i == last ? end : b->lines[i].len) - (i == first ? start : 0);
        if (len > Q_SQL_LIMIT - n || contains_nul(&b->lines[i])) return NULL;
        n += len + (i != last);
        if (n > Q_SQL_LIMIT) return NULL;
    }
    char *sql = os64_malloc(n + 1);
    if (!sql) return NULL;
    char *p = sql;
    for (size_t i = first; i <= last; i++) {
        size_t from = i == first ? start : 0;
        size_t len = (i == last ? end : b->lines[i].len) - from;
        if (len) os64_memcpy(p, b->lines[i].bytes + from, len);
        p += len;
        if (i != last) *p++ = '\n';
    }
    *p = 0;
    return sql;
}

bool recall_sql(sbuf_t *b, const char *sql)
{
    sbuf_t next;
    if (!sbuf_init(&next)) return false;
    const os64_ui_textbuf_t *ops = &sbuf_textbuf_template;
    const char *line = sql;
    for (const char *p = sql; ; p++) {
        if (*p && *p != '\n') continue;
        if (p > line && !ops->insert(&next, next.count - 1, 0, line, p-line)) goto fail;
        if (!*p) break;
        if (!ops->split(&next, next.count - 1, p-line)) goto fail;
        line = p + 1;
    }
    sbuf_free(b);
    *b = next;
    return true;
fail:
    sbuf_free(&next);
    return false;
}

void pad_release(q_pad *pad)
{
    os64_free(pad->stored);
    *pad = (q_pad){0};
}

static bool load_draft(void *user, int64_t id, const char *sql, size_t bytes)
{
    (void)id;
    q_pad *pad = user;
    if (pad->stored) return false;
    pad->stored = os64_malloc(bytes + 1);
    if (!pad->stored) return false;
    os64_memcpy(pad->stored, sql, bytes + 1);
    return true;
}

bool pad_read(q_pad *pad, const char *workspace, const char *provider, const char *path)
{
    pad_release(pad);
    if (!q_load_scratchpad(workspace, provider, path, load_draft, pad)) {
        pad_release(pad);
        return false;
    }
    pad->ready = true;
    return true;
}

bool pad_restore(const q_pad *pad, sbuf_t *empty, const char *history_head)
{
    if (!pad->ready) return false;
    if (!pad->stored || (history_head && os64_streq(pad->stored, history_head))) return true;
    if (!recall_sql(empty, pad->stored)) return false;
    empty->dirty = false;
    return true;
}

bool pad_write(q_pad *pad, const char *workspace, const char *provider, const char *path,
               sbuf_t *buffer)
{
    if (!pad->ready) return false;
    // Run may use a selection. A scratchpad holds the complete editor.
    char *sql = editor_sql(buffer, NULL);
    if (!sql) return false;
    bool ok = q_save_scratchpad(workspace, provider, path, pad->stored ? pad->stored : "", sql);
    if (ok) {
        os64_free(pad->stored);
        pad->stored = *sql ? sql : NULL;
        buffer->dirty = false;
    }
    if (!ok || !*sql) os64_free(sql);
    return ok;
}

bool load_sql(sbuf_t *b, const char *path, char *error)
{
    sbuf_t next;
    if (!sbuf_init(&next)) {
        os64_strcopy(error, Q_ERROR, "Out of memory");
        return false;
    }
    if (sbuf_load_existing(&next, path, error, Q_ERROR)) goto fail;
    for (size_t i = 0; i < next.count; i++) {
        if (contains_nul(&next.lines[i])) {
            os64_strcopy(error, Q_ERROR, "Not a SQL text file");
            goto fail;
        }
    }
    sbuf_free(b);
    *b = next;
    return true;
fail:
    sbuf_free(&next);
    return false;
}

typedef struct { int fd; size_t n; char data[8192]; } output;
static bool flush(output *o)
{
    if (o->n && os64_write(o->fd, o->data, o->n) != (int64_t)o->n) return false;
    o->n = 0;
    return true;
}

static bool append(void *user, const char *p, size_t n)
{
    output *o = user;
    while (n) {
        if (o->n == sizeof(o->data) && !flush(o)) return false;
        size_t space = sizeof(o->data) - o->n;
        size_t part = n < space ? n : space;
        os64_memcpy(o->data + o->n, p, part);
        o->n += part;
        p += part;
        n -= part;
    }
    return true;
}

// Publish a complete sibling file. An unconfirmed replacement must fail
// even if the destination appeared after the file dialog closed.
bool save_document(sbuf_t *b, const q_result *csv, const char *path, bool replace)
{
    char temp[OS64_DIRECTORY_PATH];
    int n = os64_snprintf(temp, sizeof(temp), "%s.%lu.tmp", path, os64_taskid());
    if (n < 0 || (size_t)n >= sizeof(temp)) return false;
    output o = {.fd = os64_open(temp, "x")};
    if (o.fd < 0) return false;
    bool ok = true;
    if (csv) ok = q_csv(csv, append, &o);
    else for (size_t i = 0; ok && i < b->count; i++) {
        ok = append(&o, b->lines[i].bytes, b->lines[i].len);
        if (ok && (i+1 < b->count || b->terminated)) ok = append(&o, "\n", 1);
    }
    ok = ok && flush(&o) && !os64_sync(o.fd);
    if (os64_close(o.fd)) ok = false;
    if (ok && !os64_rename_with_flags(temp, path, replace ? 0 : OS64_RENAME_NOREPLACE)) {
        if (!csv) b->dirty = false;
        return true;
    }
    os64_unlink(temp);
    return false;
}
