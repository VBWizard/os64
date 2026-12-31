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
            .width = r ? 152 : 700, .search = !c, .required = !c
        };
    }
    for (unsigned i = 0; i < nr; i++) {
        os64_ui_data_cell_t *row = cells + i * nc;
        for (unsigned c = 0; c < nc; c++) {
            const char *s = r ? r->cells[i][c].text : message;
            row[c] = (os64_ui_data_cell_t){.display = display(s, &next)};
            size_t width = row[c].display.length * 9 + 24;
            if (width > cols[c].width) cols[c].width = width > 1600 ? 1600 : width;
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
