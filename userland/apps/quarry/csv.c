#include "provider.h"

// Quote every non-NULL value, including an empty string. NULL is an
// unquoted empty field. Preserve line breaks inside quoted values.
bool q_csv(const q_result *r, q_write write, void *user)
{
    if (!r->columns || r->clipped || r->error[0]) return false;
    for (unsigned row = 0; row <= r->rows; row++) {
        const q_cell *cells = row ? r->cells[row - 1] : r->heading;
        for (unsigned i = 0; i < r->columns; i++) {
            if (i && !write(user, ",", 1)) return false;
            if (cells[i].null) continue;
            if (!write(user, "\"", 1)) return false;
            const char *s = cells[i].text;
            for (const char *p = s; ; p++) {
                if (!*p || *p == '"') {
                    if (p > s && !write(user, s, p - s)) return false;
                    if (!*p) break;
                    if (!write(user, "\"\"", 2)) return false;
                    s = p + 1;
                }
            }
            if (!write(user, "\"", 1)) return false;
        }
        if (!write(user, "\r\n", 2)) return false;
    }
    return true;
}
