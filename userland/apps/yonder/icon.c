// icon.c: which of a page's icons to ask for, and which to show (icon.h).

#include "icon.h"

#include "os64/str.h"

static bool is_space(char c)
{
    return c == ' ' || c == '\t' || c == '\n' || c == '\f' || c == '\r';
}

// Whether the `n` bytes at `s` are `word` (lower case), in any case.
static bool is_word(const char *s, size_t n, const char *word)
{
    size_t i = 0;
    for (; i < n && word[i] != '\0'; i++) {
        char c = s[i];
        if (c >= 'A' && c <= 'Z')
            c = (char)(c - 'A' + 'a');
        if (c != word[i])
            return false;
    }
    return i == n && word[i] == '\0';
}

// The next word of `*at`, its length through `n`; NULL at the end.
static const char *next_word(const char **at, size_t *n)
{
    const char *s = *at;
    while (is_space(*s))
        s++;
    if (*s == '\0')
        return NULL;
    const char *end = s;
    while (*end != '\0' && !is_space(*end))
        end++;
    *n = (size_t)(end - s);
    *at = end;
    return s;
}

bool yonder_icon_rel(const char *rel)
{
    size_t n;
    if (rel == NULL)
        return false;
    for (const char *w; (w = next_word(&rel, &n)) != NULL;)
        if (is_word(w, n, "icon"))
            return true;
    return false;
}

// How well a picture `c` pixels across serves `d` (16 or 32), of
// YONDER_ICON_MARK_FULL. Two ladders of 34 sizes from Chrome 159, in either
// document order, and the "got this size, then that link" rows fix the order
// these give; the kit's icon/ic3 holds them. They fix 16 for 32 only between
// .58 and .70.
static uint32_t mark_for(uint32_t c, uint32_t d)
{
    if (c == d)
        return YONDER_ICON_MARK_FULL;
    if (c >= 128)
        return 50000 * 128 / c + 1;     // never 0: a link that says a huge size is still a link
    if (c > d)
        return 500000 + 400000 * d / c;
    if (c == 16)
        return 600000;
    return 400000 * c / d;
}

// The better of a mark for each of the two wanted sizes and `s`'s. A size
// that is not square serves neither better than any other: the captures show
// a link that says one tried after every link of a full mark that does not,
// and fix no number for it.
static void better(uint32_t mark[2], yonder_icon_size_t s)
{
    for (int i = 0; i < 2; i++) {
        uint32_t m = s.w != s.h ? 1 : mark_for(s.w, i == 0 ? 16 : 32);
        if (m > mark[i])
            mark[i] = m;
    }
}

// Digits with no leading zero, held at a size past any picture's. The count
// of bytes read, 0 for none.
static size_t number(const char *s, size_t n, uint32_t *out)
{
    size_t i = 0;
    uint32_t v = 0;
    if (n == 0 || s[0] == '0')
        return 0;
    for (; i < n && s[i] >= '0' && s[i] <= '9'; i++)
        if (v < 1000000)
            v = v * 10 + (uint32_t)(s[i] - '0');
    *out = v;
    return i;
}

uint32_t yonder_icon_sizes_mark(const char *sizes)
{
    uint32_t mark[2] = {0, 0};
    bool named = false;
    size_t n;
    if (sizes == NULL)
        return YONDER_ICON_MARK_FULL;
    for (const char *w; (w = next_word(&sizes, &n)) != NULL;) {
        yonder_icon_size_t s;
        if (is_word(w, n, "any"))
            return YONDER_ICON_MARK_FULL;
        size_t at = number(w, n, &s.w);
        if (at == 0 || at == n || (w[at] != 'x' && w[at] != 'X'))
            continue;
        size_t rest = number(w + at + 1, n - at - 1, &s.h);
        if (rest == 0 || at + 1 + rest != n)
            continue;
        better(mark, s);
        named = true;
    }
    return named ? (mark[0] + mark[1]) / 2 : YONDER_ICON_MARK_FULL;
}

uint32_t yonder_icon_mark(const yonder_icon_size_t *sizes, size_t n)
{
    uint32_t mark[2] = {0, 0};
    for (size_t i = 0; i < n; i++)
        better(mark, sizes[i]);
    return (mark[0] + mark[1]) / 2;
}

// Chrome draws one at 32 (rows plainany, sizeany and svgico: a link of a full
// mark is still asked for after it, one that says 32x32 is not).
uint32_t yonder_icon_svg_mark(void)
{
    return yonder_icon_mark(&(yonder_icon_size_t){32, 32}, 1);
}

void yonder_icon_walk_begin(yonder_icon_walk_t *w, yonder_icon_link_t *links, size_t n,
                            const char *shown, uint32_t mark)
{
    *w = (yonder_icon_walk_t){.links = links, .n = n};
    for (size_t i = 0; i < n; i++) {
        links[i].tried = shown != NULL && os64_streq(links[i].url, shown);
        if (links[i].tried)
            w->best = mark;
    }
}

const yonder_icon_link_t *yonder_icon_walk_next(yonder_icon_walk_t *w)
{
    yonder_icon_link_t *next = NULL;
    for (size_t i = 0; i < w->n; i++)
        if (!w->links[i].tried && w->links[i].mark > w->best &&
            (next == NULL || w->links[i].mark >= next->mark))
            next = &w->links[i];
    for (size_t i = 0; next != NULL && i < w->n; i++)
        if (os64_streq(w->links[i].url, next->url))
            w->links[i].tried = true;
    return next;
}

bool yonder_icon_walk_came(yonder_icon_walk_t *w, uint32_t mark)
{
    if (mark <= w->best)
        return false;
    w->best = mark;
    return true;
}
