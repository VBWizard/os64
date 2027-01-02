#include "workbench.h"

// DataView cells are single-line. Keep the original text for CSV.
static os64_ui_data_text_t display(const char *s, char **pool)
{
    size_t n = os64_strlen(s);
    for (size_t i = 0; i < n; i++) {
        if ((unsigned char)s[i] >= 32) continue;
        char *copy = *pool;
        *pool += n;
        for (size_t j = 0; j < n; j++) copy[j] = (unsigned char)s[j] < 32 ? ' ' : s[j];
        return (os64_ui_data_text_t){copy, n};
    }
    return (os64_ui_data_text_t){s, n};
}

// Include the first column's icon slot even on rows with no icon.
// Bound measurement work for long values. DataView caps columns at 4096 px.
static uint32_t fit(grid *g, uint32_t width, os64_ui_data_text_t text, bool first)
{
    if (width >= 4096 || !text.length) return width;
    if (text.length > 1024) return 4096;
    os64_ui_t *ui = g->view.w.ui;
    int32_t pixels;
    if (os64_ui_text_measure(ui, OS64_FONT_ROLE_DOCUMENT, text.bytes, text.length, &pixels))
        return width;
    uint32_t pad = first ? 18 + os64_ui_icon_menu_size(os64_ui_font_row_height(ui, OS64_FONT_ROLE_DOCUMENT)) : 24;
    uint32_t want = pixels + pad;
    if (want > 4096) return 4096;
    return want > width ? want : width;
}

void grid_refit(grid *g)
{
    // Keep the selection and projection, including any sorted rows.
    if (os64_ui_dataview_layout(&g->view)) return;
    os64_ui_data_t *data = os64_ui_data_projection_snapshot(os64_ui_selection_projection(&g->selection));
    for (size_t pos = 0; pos < os64_ui_data_columns(data); ++pos) {
        os64_ui_dataview_column_t col;
        if (!os64_ui_dataview_column(&g->view, pos, &col)) continue;
        size_t c = col.id-1;
        uint32_t width = fit(g, 152, os64_ui_data_column(data, c)->title, false);
        for (size_t i = 0; width < 4096 && i < os64_ui_data_count(data); ++i)
            width = fit(g, width, os64_ui_data_row_at(data, i)->cells[c].display, !c);
        if (width != col.width)
            (void)os64_ui_dataview_column_set(&g->view, col.id, width, col.visible, pos);
    }
}

bool grid_show(grid *g, const q_result *r, const char *message)
{
    os64_ui_data_column_t cols[Q_COLUMNS];
    unsigned nc = r ? r->columns : 1, nr = r ? r->rows : 1;
    if (!nc) return false;
    os64_ui_data_row_t *rows = nr ? os64_malloc(nr * sizeof(*rows)) : NULL;
    os64_ui_data_cell_t *cells = nr ? os64_malloc(nr * nc * sizeof(*cells)) : NULL;
    char *buf = os64_malloc(r ? r->used + 1 : Q_ERROR);
    bool ok = false;
    if (!buf || (nr && (!rows || !cells))) goto done;
    char *next = buf;
    for (unsigned c = 0; c < nc; c++) {
        cols[c] = (os64_ui_data_column_t){
            .id = c + 1, .title = display(r ? r->heading[c].text : "Messages", &next),
            .width = 152, .search = !c, .required = !c
        };
        cols[c].width = fit(g, cols[c].width, cols[c].title, false);
    }
    for (unsigned i = 0; i < nr; i++) {
        os64_ui_data_cell_t *row = cells + i * nc;
        for (unsigned c = 0; c < nc; c++) {
            const char *s = r ? r->cells[i][c].text : message;
            row[c] = (os64_ui_data_cell_t){.display = display(s, &next)};
            cols[c].width = fit(g, cols[c].width, row[c].display, !c);
        }
        rows[i] = (os64_ui_data_row_t){.id=i+1, .cells=row, .search=row[0].display};
    }

    os64_ui_data_t *snapshot = NULL;
    os64_ui_data_projection_t *p = NULL;
    if (os64_ui_data_create(++g->revision, cols, nc, rows, nr, &snapshot)) goto done;
    if (!os64_ui_data_projection_identity(snapshot, &p)) {
        if (!g->view.state) {
            ok = !os64_ui_selection_bind(&g->selection, p, OS64_UI_DATA_RESET) &&
                 !os64_ui_dataview_attach(&g->view, &g->selection, NULL);
        } else {
            ok = !os64_ui_dataview_bind(&g->view, p, OS64_UI_DATA_RESET);
        }
        os64_ui_data_projection_release(p);
    }
    os64_ui_data_release(snapshot);
done:
    os64_free(buf);
    os64_free(rows);
    os64_free(cells);
    return ok;
}
