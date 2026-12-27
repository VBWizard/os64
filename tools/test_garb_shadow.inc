// SHADOW_DOM.md § 6: the cascade over shadow trees — scopes, :host,
// ::slotted(), the context step, inheritance through the flat tree, and
// updates that cross into shadow trees. The trees are made with libhtml's
// verbs (no markup makes a shadow root).

static unsigned shadow_checks, shadow_failures;
static void shadow_check(bool ok, const char *what)
{
    ++shadow_checks;
    if (!ok) { ++shadow_failures; fprintf(stderr, "FAIL cascade shadow: %s\n", what); }
}

// An element by id anywhere in the document's shadow-including tree.
static os64_html_node_t *sh_find(const os64_html_document_t *doc, const char *id)
{
    for (const os64_html_node_t *x = doc->document; x; x = os64_html_shadow_including_next(doc->document, x)) {
        const os64_html_attr_t *a = x->kind == OS64_HTML_ELEMENT ? os64_html_attr(x, "id") : NULL;
        if (a && a->value && !strcmp(a->value, id)) return (os64_html_node_t *)x;
    }
    return NULL;
}

// Attaches a shadow root to `id` and fills it with `html`.
static os64_html_node_t *sh_attach(os64_html_document_t *doc, const char *id, const char *html)
{
    os64_html_node_t *host = sh_find(doc, id);
    os64_html_node_t *root = host ? os64_html_attach_shadow(doc, host, OS64_HTML_SHADOW_OPEN, NULL) : NULL;
    os64_html_node_t *frag = root ? os64_html_parse_fragment(doc, host, html, strlen(html), false, NULL) : NULL;
    if (!frag) return NULL;
    while (frag->first_child) os64_html_insert(doc, root, frag->first_child, NULL);
    return root;
}

// The winner of `prop` for `el` as the dump writes it ("" for none).
static const char *sh_win(const garb_cascade_t *c, const os64_html_node_t *el, const char *prop)
{
    static char text[256];
    garb_style_t st = garb_style_for(c, el);
    text[0] = '\0';
    for (int32_t i = 0; i < st.n; i++) {
        if (strcmp(garb_prop_name(st.sets[i].prop), prop)) continue;
        garb_val_dump(&st.sets[i].value, text, sizeof(text));
    }
    return text;
}

static void sh_expect(const garb_cascade_t *c, const os64_html_document_t *doc, const char *id,
                      const char *prop, const char *want, const char *what)
{
    const os64_html_node_t *el = sh_find(doc, id);
    const char *got = el ? sh_win(c, el, prop) : "(no element)";
    bool ok = !strcmp(got, want);
    if (!ok) fprintf(stderr, "  %s: #%s %s is \"%s\", not \"%s\"\n", what, id, prop, got, want);
    shadow_check(ok, what);
}

// The fixture: a host in the page with two light children, one slotted,
// and a shadow tree with a paragraph and a default slot. Sheet 0 is the
// page's, sheet 1 the shadow tree's. The `aside` keeps each change's dirty
// elements under half the page, past which an update asks for a fresh
// cascade instead.
#define SHADOW_PAD "<i></i><i></i><i></i><i></i><i></i><i></i><i></i><i></i><i></i><i></i>"
static const char kShadowPage[] =
    "<!doctype html><body><aside>" SHADOW_PAD SHADOW_PAD SHADOW_PAD "</aside>"
    "<div id=h class=page><span id=lt class=x></span>"
    "<b id=un slot=nowhere></b></div><p id=out class=x></p>";
static const char kShadowTree[] = "<p id=in class=x></p><slot id=sl></slot>";
static const char kPageSheet[] =
    ".x{z-index:1;opacity:.75 !important}.page .x{order:7}"
    "#h{z-index:5;flex-shrink:2 !important;--k:11px}span{width:var(--k)}";
static const char kTreeSheet[] =
    ".x{z-index:2}:host{order:3;z-index:6;flex-shrink:3 !important}"
    ":host(.page){flex-grow:9}:host(.nope){flex-basis:1px}"
    ":host(.page) .x{flex-grow:4}.page .x{flex-basis:2px}"
    "::slotted(span){z-index:9;opacity:.25 !important}"
    "::slotted(.x){order:8}::slotted(span){order:6}"
    "slot{--k:22px}";

typedef struct {
    os64_html_document_t *doc;
    os64_html_node_t *root;
    garb_parsed_t sheets[2];
    garb_sheet_in_t in[2];
    int32_t page_list[1], tree_list[1];
    garb_scope_in_t scopes[2];
} ShadowFixture;

static bool sh_open(ShadowFixture *f)
{
    memset(f, 0, sizeof(*f));
    f->doc = update_doc(kShadowPage);
    f->root = f->doc ? sh_attach(f->doc, "h", kShadowTree) : NULL;
    if (!f->root) return false;
    garb_parse_sheet_text(kPageSheet, strlen(kPageSheet), &f->sheets[0]);
    garb_parse_sheet_text(kTreeSheet, strlen(kTreeSheet), &f->sheets[1]);
    f->in[0] = (garb_sheet_in_t){.sheet = &f->sheets[0], .parent = -1};
    f->in[1] = (garb_sheet_in_t){.sheet = &f->sheets[1], .parent = -1};
    f->page_list[0] = 0;
    f->tree_list[0] = 1;
    f->scopes[0] = (garb_scope_in_t){f->doc->document, f->page_list, 1};
    f->scopes[1] = (garb_scope_in_t){f->root, f->tree_list, 1};
    return true;
}

static void sh_close(ShadowFixture *f)
{
    garb_free(&f->sheets[0]);
    garb_free(&f->sheets[1]);
    os64_html_document_free(f->doc);
}

static garb_cascade_t *sh_cascade(ShadowFixture *f)
{
    return garb_cascade_scoped(f->in, 2, f->scopes, 2, f->doc, (garb_env_t){.width = 800, .height = 600},
                               NULL);
}

// The winners an update left equal the winners a fresh cascade finds.
static void sh_same_as_fresh(garb_cascade_t *c, ShadowFixture *f, const char *what)
{
    garb_cascade_t *fresh = sh_cascade(f);
    static char a[65536], b[65536];
    size_t na = garb_cascade_dump(c, f->doc, a, sizeof(a)), nb = garb_cascade_dump(fresh, f->doc, b, sizeof(b));
    bool ok = fresh && !garb_cascade_incomplete(fresh) && na < sizeof(a) && na == nb && !strcmp(a, b);
    if (!ok) fprintf(stderr, "  %s:\n  updated: %s\n  fresh:   %s\n", what, a, b);
    shadow_check(ok, what);
    garb_cascade_free(fresh);
}

static void shadow_scoping(void)
{
    ShadowFixture f;
    if (!sh_open(&f)) { shadow_check(false, "fixture"); return; }
    garb_cascade_t *c = sh_cascade(&f);
    shadow_check(c && !garb_cascade_incomplete(c), "a scoped cascade builds whole");
    // Each tree's sheets, and only those.
    sh_expect(c, f.doc, "out", "z-index", "1", "the page's sheet styles the page");
    sh_expect(c, f.doc, "in", "z-index", "2", "the tree's sheet styles the tree, the page's does not");
    // A combinator never leaves the tree, but reaches the host, featureless.
    sh_expect(c, f.doc, "in", "order", "", "the page's descendant rule stops at the shadow root");
    sh_expect(c, f.doc, "in", "flex-basis", "", "a tree's `.page .x` cannot see the host's class");
    sh_expect(c, f.doc, "in", "flex-grow", "4", "`:host(.page) .x` climbs to the host");
    // :host and :host(), and the context step on a host.
    sh_expect(c, f.doc, "h", "order", "3", ":host styles the host");
    sh_expect(c, f.doc, "h", "flex-grow", "9", ":host(.page) tests the host's class");
    sh_expect(c, f.doc, "h", "flex-basis", "", ":host(.nope) does not match");
    sh_expect(c, f.doc, "h", "z-index", "5", "the page's normal rule beats :host's");
    sh_expect(c, f.doc, "h", "flex-shrink", "3", ":host's important rule beats the page's");
    // ::slotted(), the context step on a slotted element, and specificity.
    sh_expect(c, f.doc, "lt", "z-index", "1", "the page's normal rule beats ::slotted()'s");
    sh_expect(c, f.doc, "lt", "opacity", "0.25", "::slotted()'s important rule beats the page's");
    sh_expect(c, f.doc, "lt", "order", "7", "the page's rule beats every ::slotted(), whatever its weight");
    sh_expect(c, f.doc, "un", "z-index", "", "::slotted() reaches only an assigned element");
    // Inheritance of a custom property through the flat tree: the slot's.
    sh_expect(c, f.doc, "lt", "width", "22px", "a slotted element takes custom properties from its slot");
    garb_cascade_free(c);

    // Without scopes the page's sheets style the page alone.
    garb_cascade_t *plain = garb_cascade(f.in, 1, f.doc, (garb_env_t){.width = 800, .height = 600});
    sh_expect(plain, f.doc, "out", "z-index", "1", "no scopes: the page is styled");
    sh_expect(plain, f.doc, "in", "z-index", "", "no scopes: no shadow tree is");
    shadow_check(!garb_cascade_matches_scoped(plain, f.in, 1, f.scopes, 1,
                                              (garb_env_t){.width = 800, .height = 600}),
                 "a cascade without scopes does not match scoped input");
    garb_cascade_free(plain);

    // ::slotted()'s weight ranks rules within one tree.
    c = sh_cascade(&f);
    garb_parsed_t weights;
    const char *w = "::slotted(.x){order:8}::slotted(span){order:6}";
    garb_parse_sheet_text(w, strlen(w), &weights);
    garb_sheet_in_t only = {.sheet = &weights, .parent = -1};
    int32_t zero = 0;
    garb_scope_in_t tree = {f.root, &zero, 1};
    garb_cascade_t *weighed = garb_cascade_scoped(&only, 1, &tree, 1, f.doc,
                                                  (garb_env_t){.width = 800, .height = 600}, NULL);
    sh_expect(weighed, f.doc, "lt", "order", "8", "::slotted(.x) outweighs a later ::slotted(span)");
    garb_cascade_free(weighed);
    garb_free(&weights);

    // matches_scoped: the same scopes, another list, another root.
    garb_env_t env = garb_cascade_env(c);
    shadow_check(garb_cascade_matches_scoped(c, f.in, 2, f.scopes, 2, env), "the same scopes match");
    int32_t other[1] = {0};
    garb_scope_in_t changed[2] = {f.scopes[0], {f.root, other, 1}};
    shadow_check(!garb_cascade_matches_scoped(c, f.in, 2, changed, 2, env), "another list does not match");
    shadow_check(!garb_cascade_matches(c, f.in, 2, env), "no scopes do not match a scoped cascade");
    garb_cascade_free(c);
    sh_close(&f);
}

static void shadow_imports(void)
{
    // An imported sheet applies where its importer does, unlisted.
    ShadowFixture f;
    if (!sh_open(&f)) { shadow_check(false, "fixture"); return; }
    garb_parsed_t imported;
    const char *text = "p{z-index:42;max-width:5px}";
    garb_parse_sheet_text(text, strlen(text), &imported);
    garb_import_t via = {.url = "i.css", .len = 5};
    garb_sheet_in_t in[2] = {{.sheet = &imported, .via = &via, .parent = 1}, {.sheet = &f.sheets[1], .parent = -1}};
    int32_t list[1] = {1};
    garb_scope_in_t tree = {f.root, list, 1};
    garb_env_t env = {.width = 800, .height = 600};
    garb_cascade_t *c = garb_cascade_scoped(in, 2, &tree, 1, f.doc, env, NULL);
    sh_expect(c, f.doc, "in", "max-width", "5px", "an unlisted import applies where its importer does");
    sh_expect(c, f.doc, "in", "z-index", "2", "the importer's own rule follows its import's");
    sh_expect(c, f.doc, "out", "z-index", "", "neither applies in the page");
    garb_cascade_free(c);
    // Listed alone in the page, the import applies there and not in the tree.
    int32_t page_list[1] = {0}, none[1] = {7};
    garb_scope_in_t two[2] = {{f.doc->document, page_list, 1}, {f.root, none, 1}};
    c = garb_cascade_scoped(in, 2, two, 2, f.doc, env, NULL);
    sh_expect(c, f.doc, "out", "z-index", "42", "a listed import applies where it is listed");
    sh_expect(c, f.doc, "in", "z-index", "", "an index naming no sheet names nothing");
    garb_cascade_free(c);
    garb_free(&imported);
    sh_close(&f);
}

static void shadow_updates(void)
{
    ShadowFixture f;
    if (!sh_open(&f)) { shadow_check(false, "fixture"); return; }
    garb_cascade_t *c = sh_cascade(&f);
    os64_html_node_t *h = sh_find(f.doc, "h"), *sl = sh_find(f.doc, "sl"), *in = sh_find(f.doc, "in");
    os64_html_node_t *lt = sh_find(f.doc, "lt");

    // The host's class reaches :host() and the tree's `:host(.page) .x`.
    os64_html_set_attr(f.doc, h, "class", "plain", 5);
    shadow_check(garb_cascade_update(c), "a host's class updates incrementally");
    sh_expect(c, f.doc, "in", "flex-grow", "", "the tree's element follows its host's class");
    sh_expect(c, f.doc, "h", "flex-grow", "", ":host(.page) follows the host's class");
    sh_same_as_fresh(c, &f, "after the host's class");

    // A custom property on the slot reaches the element assigned to it.
    os64_html_set_attr(f.doc, sl, "style", "--k:33px", 8);
    shadow_check(garb_cascade_update(c), "a slot's style updates incrementally");
    sh_expect(c, f.doc, "lt", "width", "33px", "the slotted element inherits the slot's new value");
    sh_same_as_fresh(c, &f, "after the slot's style");

    // A custom property written on the host: its shadow tree is recomputed
    // (THE RECOMPUTE), the slot, declaring the name itself, prunes there,
    // and the element assigned to it keeps the slot's value.
    os64_html_set_attr(f.doc, h, "style", "--k:44px", 8);
    shadow_check(garb_cascade_update(c), "a host's custom property updates incrementally");
    garb_update_marks_t hm = garb_cascade_update_marks(c);
    shadow_check(hm.recomputed > 0 && hm.recompute_pruned > 0, "the host's tree is recomputed, the slot prunes");
    sh_expect(c, f.doc, "lt", "width", "33px", "the slotted element keeps the slot's own value");
    sh_same_as_fresh(c, &f, "after the host's custom property");

    // Renaming the slot unassigns the span: no ::slotted(), no slot to inherit from.
    os64_html_set_attr(f.doc, sl, "name", "other", 5);
    shadow_check(garb_cascade_update(c), "a slot's name updates incrementally");
    sh_expect(c, f.doc, "lt", "opacity", "0.75", "an unassigned element loses ::slotted()");
    sh_same_as_fresh(c, &f, "after the slot's name");
    // The span's own slot attribute assigns it again.
    os64_html_set_attr(f.doc, lt, "slot", "other", 5);
    shadow_check(garb_cascade_update(c), "a child's slot attribute updates incrementally");
    sh_expect(c, f.doc, "lt", "opacity", "0.25", "the reassigned element has ::slotted() again");
    sh_same_as_fresh(c, &f, "after the child's slot attribute");

    // An element added inside the shadow tree is styled by the tree's sheet.
    os64_html_node_t *em = os64_html_create_element(f.doc, OS64_HTML_NS_HTML, "em", NULL);
    os64_html_set_attr(f.doc, em, "id", "added", 5);
    os64_html_set_attr(f.doc, em, "class", "x", 1);
    os64_html_insert(f.doc, f.root, em, NULL);
    shadow_check(garb_cascade_update(c), "an element added to a shadow tree updates incrementally");
    sh_expect(c, f.doc, "added", "z-index", "2", "the added element takes the tree's sheet");
    sh_same_as_fresh(c, &f, "after an addition inside the tree");

    // A slot removed from the tree: its child is no longer slotted. A slot
    // leaving asks for a fresh cascade (the tree it left may be gone by the
    // time the log is read).
    os64_html_remove(f.doc, sl);
    shadow_check(!garb_cascade_update(c), "a slot leaving asks for a fresh cascade");
    garb_cascade_free(c);
    c = sh_cascade(&f);
    sh_expect(c, f.doc, "lt", "opacity", "0.75", "with its slot gone the element is not slotted");
    // A slot arriving assigns the element again, incrementally.
    os64_html_node_t *again = os64_html_create_element(f.doc, OS64_HTML_NS_HTML, "slot", NULL);
    os64_html_set_attr(f.doc, again, "name", "other", 5);
    os64_html_insert(f.doc, f.root, again, NULL);
    shadow_check(garb_cascade_update(c), "a slot arriving updates incrementally");
    sh_expect(c, f.doc, "lt", "opacity", "0.25", "a slot arriving takes its element");
    sh_same_as_fresh(c, &f, "after a slot's arrival");

    // A second host attached after the build: an update or a fresh cascade,
    // either way the same winners.
    os64_html_node_t *out = sh_find(f.doc, "out");
    os64_html_node_t *root2 = os64_html_attach_shadow(f.doc, out, OS64_HTML_SHADOW_OPEN, NULL);
    shadow_check(root2 != NULL, "a second root attaches");
    if (!garb_cascade_update(c)) {
        garb_cascade_free(c);
        c = sh_cascade(&f);
    }
    sh_same_as_fresh(c, &f, "after a second root");
    (void)in;
    garb_cascade_free(c);
    sh_close(&f);
}

// A cascade built before any shadow root asks for a fresh one once the
// document has one: every walk now crosses into shadow trees.
// THE RECOMPUTE across a slot move: a light child whose `slot` names
// another slot inherits that slot's map, and what is under it is
// recomputed against it (no name is known when what it inherits moved).
static void shadow_slot_move(void)
{
    os64_html_document_t *doc = update_doc("<!doctype html><body><aside>" SHADOW_PAD SHADOW_PAD SHADOW_PAD
                                           "</aside><div id=h><span id=c slot=a><b id=x></b></span></div>");
    os64_html_node_t *root = doc ? sh_attach(doc, "h", "<slot name=a style='--k:1px'></slot>"
                                                       "<slot name=b style='--k:2px'></slot>") : NULL;
    if (!root) { shadow_check(false, "slot move: fixture"); os64_html_document_free(doc); return; }
    const char *page = "b{width:var(--k)}";
    garb_parsed_t sheet;
    garb_parse_sheet_text(page, strlen(page), &sheet);
    garb_sheet_in_t in = {.sheet = &sheet, .parent = -1};
    int32_t list[1] = {0};
    garb_scope_in_t scope = {doc->document, list, 1};
    garb_cascade_t *c = garb_cascade_scoped(&in, 1, &scope, 1, doc, (garb_env_t){.width = 800, .height = 600}, NULL);
    sh_expect(c, doc, "x", "width", "1px", "slot move: under slot a");
    os64_html_set_attr(doc, sh_find(doc, "c"), "slot", "b", 1);
    shadow_check(garb_cascade_update(c), "slot move: updates incrementally");
    sh_expect(c, doc, "x", "width", "2px", "slot move: what is under the moved child takes slot b's value");
    garb_cascade_t *fresh = garb_cascade_scoped(&in, 1, &scope, 1, doc, (garb_env_t){.width = 800, .height = 600}, NULL);
    static char a1[65536], b1[65536];
    size_t na = garb_cascade_dump(c, doc, a1, sizeof(a1)), nb = garb_cascade_dump(fresh, doc, b1, sizeof(b1));
    shadow_check(na == nb && !strcmp(a1, b1), "slot move: same as a fresh cascade");
    garb_cascade_free(fresh);
    garb_cascade_free(c);
    garb_free(&sheet);
    os64_html_document_free(doc);
}

static void shadow_first_root(void)
{
    os64_html_document_t *doc = update_doc(kShadowPage);
    garb_parsed_t sheet;
    garb_parse_sheet_text(kPageSheet, strlen(kPageSheet), &sheet);
    garb_sheet_in_t in = {.sheet = &sheet, .parent = -1};
    garb_cascade_t *c = garb_cascade(&in, 1, doc, (garb_env_t){.width = 800, .height = 600});
    shadow_check(c && !os64_html_has_shadow_roots(doc), "a page with no shadow root cascades");
    shadow_check(sh_attach(doc, "h", kShadowTree) != NULL, "a root attaches after the cascade");
    shadow_check(!garb_cascade_update(c), "the first shadow root asks for a fresh cascade");
    garb_cascade_free(c);
    garb_free(&sheet);
    os64_html_document_free(doc);
}

// The context step follows the trees' roots in shadow-including order, not
// their depth: a slotted host's slot tree and its own shadow tree stand at
// one depth, and the slot tree comes first.
static void shadow_contexts(void)
{
    garb_env_t env = {.width = 800, .height = 600};
    // A slotted host: ::slotted() from its parent host's tree, :host from its own.
    os64_html_document_t *doc = update_doc("<!doctype html><body><div id=outer><span id=inner></span></div>");
    os64_html_node_t *outer = sh_attach(doc, "outer", "<slot></slot>");
    os64_html_node_t *inner = sh_attach(doc, "inner", "<p></p>");
    garb_parsed_t sheets[2];
    const char *slotted = "::slotted(*){z-index:1;order:1 !important}";
    const char *host = ":host{z-index:2;order:2 !important}";
    garb_parse_sheet_text(slotted, strlen(slotted), &sheets[0]);
    garb_parse_sheet_text(host, strlen(host), &sheets[1]);
    garb_sheet_in_t in[2] = {{.sheet = &sheets[0], .parent = -1}, {.sheet = &sheets[1], .parent = -1}};
    int32_t zero = 0, one = 1;
    garb_scope_in_t scopes[2] = {{outer, &zero, 1}, {inner, &one, 1}};
    garb_cascade_t *c = outer && inner ? garb_cascade_scoped(in, 2, scopes, 2, doc, env, NULL) : NULL;
    sh_expect(c, doc, "inner", "z-index", "1", "a slot's tree's normal rule beats the host's own tree's");
    sh_expect(c, doc, "inner", "order", "2", "the host's own tree's important rule beats a slot's tree's");
    garb_cascade_free(c);
    garb_free(&sheets[0]);
    garb_free(&sheets[1]);
    os64_html_document_free(doc);

    // A forwarding chain, one sheet applying in both trees on it: counted in
    // each, so its important rule from the inner tree wins.
    doc = update_doc("<!doctype html><body><div id=outer><b id=x></b></div>");
    outer = sh_attach(doc, "outer", "<div id=mid><slot></slot></div>");
    os64_html_node_t *mid = outer ? sh_attach(doc, "mid", "<slot></slot>") : NULL;
    const char *both = "::slotted(*){z-index:1 !important;order:5}";
    const char *first = "::slotted(*){z-index:2 !important;order:6}";
    garb_parse_sheet_text(both, strlen(both), &sheets[0]);
    garb_parse_sheet_text(first, strlen(first), &sheets[1]);
    in[0] = (garb_sheet_in_t){.sheet = &sheets[0], .parent = -1};
    in[1] = (garb_sheet_in_t){.sheet = &sheets[1], .parent = -1};
    int32_t outer_list[2] = {0, 1};
    scopes[0] = (garb_scope_in_t){outer, outer_list, 2};
    scopes[1] = (garb_scope_in_t){mid, &zero, 1};
    c = mid ? garb_cascade_scoped(in, 2, scopes, 2, doc, env, NULL) : NULL;
    sh_expect(c, doc, "x", "z-index", "1", "a shared sheet's important rule counts in the inner tree too");
    sh_expect(c, doc, "x", "order", "6", "along a chain the outer slot's tree's normal rules win");
    garb_cascade_free(c);
    garb_free(&sheets[0]);
    garb_free(&sheets[1]);
    os64_html_document_free(doc);
}

// One batch removes a slot from its wrapper and then the wrapper: by the
// time the log is read the tree the slot left is past finding.
static void shadow_batch_removal(void)
{
    ShadowFixture f;
    if (!sh_open(&f)) { shadow_check(false, "fixture"); return; }
    os64_html_node_t *w = os64_html_create_element(f.doc, OS64_HTML_NS_HTML, "div", NULL);
    os64_html_insert(f.doc, f.root, w, NULL);
    os64_html_node_t *sl = sh_find(f.doc, "sl");
    os64_html_insert(f.doc, w, sl, NULL);
    garb_cascade_t *c = sh_cascade(&f);
    sh_expect(c, f.doc, "lt", "opacity", "0.25", "the wrapped slot takes the element");
    os64_html_remove(f.doc, sl);
    os64_html_remove(f.doc, w);
    bool updated = garb_cascade_update(c);
    shadow_check(!updated, "a slot that left a removed wrapper asks for a fresh cascade");
    if (!updated) {
        garb_cascade_free(c);
        c = sh_cascade(&f);
    }
    sh_same_as_fresh(c, &f, "after a slot and its wrapper leave in one batch");
    garb_cascade_free(c);
    sh_close(&f);
}

// Many component roots, one shared sheet in every scope (Lit's shape): the
// last root is styled.
static void shadow_many(int roots, bool *styled)
{
    os64_html_document_t *doc = update_doc("<!doctype html><body>");
    garb_parsed_t sheet;
    const char *text = "p{z-index:7}";
    garb_parse_sheet_text(text, strlen(text), &sheet);
    garb_sheet_in_t in = {.sheet = &sheet, .parent = -1};
    int32_t zero = 0;
    garb_scope_in_t *scopes = calloc((size_t)roots, sizeof(*scopes));
    os64_html_node_t *last = NULL;
    for (int i = 0; scopes && i < roots; i++) {
        os64_html_node_t *host = os64_html_create_element(doc, OS64_HTML_NS_HTML, "x-c", NULL);
        os64_html_insert(doc, doc->body, host, NULL);
        os64_html_node_t *root = os64_html_attach_shadow(doc, host, OS64_HTML_SHADOW_OPEN, NULL);
        last = os64_html_create_element(doc, OS64_HTML_NS_HTML, "p", NULL);
        os64_html_insert(doc, root, last, NULL);
        scopes[i] = (garb_scope_in_t){root, &zero, 1};
    }
    garb_cascade_t *c = scopes ? garb_cascade_scoped(&in, 1, scopes, roots, doc,
                                                     (garb_env_t){.width = 800, .height = 600}, NULL) : NULL;
    *styled = c && last && !strcmp(sh_win(c, last, "z-index"), "7");
    garb_cascade_free(c);
    free(scopes);
    garb_free(&sheet);
    os64_html_document_free(doc);
}

// The time a cascade takes to take `n` scopes whose roots the document does
// not hold, so that taking them is all it costs: each is found by hashing,
// so four times the scopes cost about four times as much, not sixteen.
static double shadow_scopes_taken(int n)
{
    os64_html_document_t *doc = update_doc("<!doctype html><body>");
    garb_scope_in_t *scopes = calloc((size_t)n, sizeof(*scopes));
    for (int i = 0; scopes && i < n; i++)
        scopes[i] = (garb_scope_in_t){os64_html_create_fragment(doc, NULL), NULL, 0};
    clock_t began = clock();
    garb_cascade_t *c = scopes ? garb_cascade_scoped(NULL, 0, scopes, n, doc,
                                                     (garb_env_t){.width = 800, .height = 600}, NULL) : NULL;
    double spent = (double)(clock() - began) / CLOCKS_PER_SEC;
    bool built = c != NULL;
    garb_cascade_free(c);
    free(scopes);
    os64_html_document_free(doc);
    return built ? spent : 1e9;
}

static void shadow_scale(void)
{
    bool styled = false;
    shadow_many(2000, &styled);
    shadow_check(styled, "many roots: the last root's tree is styled");
    double small = shadow_scopes_taken(8000), large = shadow_scopes_taken(32000);
    bool linear = large < small * 10 + 0.05;
    if (!linear) fprintf(stderr, "  many scopes: 8000 took %.3f s, 32000 took %.3f s\n", small, large);
    shadow_check(linear, "many scopes: four times the scopes cost about four times as much");
}

// THE KEPT READ across a shadow host replaced (KEPT_READ.md, condition 3):
// a read names its scopes' roots by address and never follows them. A build
// offered a cascade with the same roots takes its read; once the host is
// removed and another attached, the new root's scopes differ and the build
// reads again; and a read held past its giver's free is taken whole (ASan).
static void shadow_kept_read(void)
{
    ShadowFixture f;
    if (!sh_open(&f)) { shadow_check(false, "kept read: the shadow fixture opens"); return; }
    garb_env_t env = {.width = 800, .height = 600};
    garb_cascade_limits_t limits = {GARB_ARENA_MAX, GARB_CASCADE_READ_MAX, GARB_ARENA_MAX, SIZE_MAX, NULL, NULL, true};
    garb_cascade_t *a = garb_cascade_scoped(f.in, 2, f.scopes, 2, f.doc, env, &limits);
    garb_read_t *held = garb_cascade_read_hold(a);
    limits.read_from = held;
    garb_cascade_t *b = garb_cascade_scoped(f.in, 2, f.scopes, 2, f.doc, env, &limits);
    garb_read_release(held);
    shadow_check(b && garb_cascade_read_refusal(b) == GARB_READ_KEPT, "kept read: the same roots take the read");
    // The host removed, another attached: a new root.
    os64_html_node_t *host = sh_find(f.doc, "h");
    os64_html_node_t *parent = host != NULL ? (os64_html_node_t *)host->parent : NULL;
    os64_html_node_t *next = os64_html_create_element(f.doc, OS64_HTML_NS_HTML, "div", NULL);
    bool moved = parent && next && os64_html_remove(f.doc, host) == 0 &&
                 os64_html_set_attr(f.doc, next, "id", "h2", 2) == 0 && os64_html_insert(f.doc, parent, next, NULL) == 0;
    os64_html_node_t *root = moved ? sh_attach(f.doc, "h2", kShadowTree) : NULL;
    shadow_check(root != NULL, "kept read: a new host takes a shadow tree");
    if (root == NULL) { garb_cascade_free(a); garb_cascade_free(b); sh_close(&f); return; }
    f.root = root;
    f.scopes[1].root = root;
    held = garb_cascade_read_hold(b);
    limits.read_from = held;
    garb_cascade_t *c = garb_cascade_scoped(f.in, 2, f.scopes, 2, f.doc, env, &limits);
    garb_read_release(held);
    shadow_check(c && garb_cascade_read_refusal(c) == GARB_READ_SCOPES, "kept read: a new root reads again, and says scopes");
    garb_cascade_free(a);
    garb_cascade_free(b);
    held = garb_cascade_read_hold(c);
    garb_cascade_free(c);
    limits.read_from = held;
    garb_cascade_t *d = garb_cascade_scoped(f.in, 2, f.scopes, 2, f.doc, env, &limits);
    garb_read_release(held);
    shadow_check(d && garb_cascade_read_refusal(d) == GARB_READ_KEPT && !garb_cascade_read_written(d),
                 "kept read: the new root's read, held past its cascade, is taken unwritten");
    sh_same_as_fresh(d, &f, "kept read: the taker matches as a fresh cascade with its giver gone");
    garb_cascade_free(d);
    sh_close(&f);
}

// :empty AT A SHADOW HOST OR A SLOT: `:host(:empty) .x` matches in the
// host's tree, and `slot:empty::slotted(span)` at the slot's assigned
// nodes, none of them added and none inheriting what turned, so a host or
// a slot whose :empty turns keeps its whole mark (cascade.c mark_turned).
// The turned element's own winners do not change here, so nothing but that
// mark reaches the element probed. `light` is the host #h's children,
// `tree` its shadow tree's, `turn` the element given a child and then
// emptied again.
static void shadow_empty_case(const char *light, const char *tree_html, const char *tree, const char *turn,
                              const char *probe, const char *what)
{
    size_t baseline = live;
    char page_html[1024];
    snprintf(page_html, sizeof(page_html), "<!doctype html><body><aside>" SHADOW_PAD SHADOW_PAD SHADOW_PAD
             "</aside><div id=h>%s</div><p id=out></p>", light);
    os64_html_document_t *doc = update_doc(page_html);
    os64_html_node_t *root = doc ? sh_attach(doc, "h", tree_html) : NULL;
    ShadowFixture f = {.doc = doc, .root = root};
    const char *page = "p{z-index:1}";
    char said[160];
    garb_parse_sheet_text(page, strlen(page), &f.sheets[0]);
    garb_parse_sheet_text(tree, strlen(tree), &f.sheets[1]);
    f.in[0] = (garb_sheet_in_t){.sheet = &f.sheets[0], .parent = -1};
    f.in[1] = (garb_sheet_in_t){.sheet = &f.sheets[1], .parent = -1};
    f.page_list[0] = 0;
    f.tree_list[0] = 1;
    f.scopes[0] = (garb_scope_in_t){doc ? doc->document : NULL, f.page_list, 1};
    f.scopes[1] = (garb_scope_in_t){root, f.tree_list, 1};
    garb_cascade_t *c = root ? sh_cascade(&f) : NULL;
    snprintf(said, sizeof(said), "%s: the fixture cascades", what);
    shadow_check(c != NULL, said);
    if (c) {
        snprintf(said, sizeof(said), "%s: the empty element's reach matches", what);
        sh_expect(c, doc, probe, "flex-grow", "5", said);
        os64_html_node_t *at = sh_find(doc, turn), *b = os64_html_create_element(doc, OS64_HTML_NS_HTML, "b", NULL);
        os64_html_insert(doc, at, b, NULL);
        snprintf(said, sizeof(said), "%s: a child for it updates", what);
        shadow_check(garb_cascade_update(c), said);
        snprintf(said, sizeof(said), "%s: its reach follows the turn to not empty", what);
        sh_expect(c, doc, probe, "flex-grow", "", said);
        sh_same_as_fresh(c, &f, said);
        os64_html_remove(doc, b);
        snprintf(said, sizeof(said), "%s: the child removed updates", what);
        shadow_check(garb_cascade_update(c), said);
        snprintf(said, sizeof(said), "%s: its reach follows the turn to empty", what);
        sh_expect(c, doc, probe, "flex-grow", "5", said);
        sh_same_as_fresh(c, &f, said);
    }
    garb_cascade_free(c);
    sh_close(&f);
    snprintf(said, sizeof(said), "%s: the fixture releases what it holds", what);
    shadow_check(live == baseline, said);
}

// A BACK INDEX AT A HOST OR A SLOTTED ELEMENT (cascade.c index_walk): a
// turn's subtree mark reaches the host's tree (`:host(:last-child) .x`),
// and a slotted element's turn is its own (`::slotted(:last-child)`). The
// host #h has #out after it; `light` is its children, `tree` its tree's.
// `host_turns`: #out is taken away and put back, so #h turns; otherwise a
// <b> is appended to #h and taken away, so its last light child turns.
static void shadow_back_case(const char *light, const char *tree_html, const char *tree, bool host_turns,
                             const char *probe, const char *what)
{
    size_t baseline = live;
    char page_html[1024], said[160];
    snprintf(page_html, sizeof(page_html), "<!doctype html><body><aside>" SHADOW_PAD SHADOW_PAD SHADOW_PAD
             "</aside><div id=h>%s</div><p id=out></p>", light);
    os64_html_document_t *doc = update_doc(page_html);
    os64_html_node_t *root = doc ? sh_attach(doc, "h", tree_html) : NULL;
    ShadowFixture f = {.doc = doc, .root = root};
    const char *page = "p{z-index:1}";
    garb_parse_sheet_text(page, strlen(page), &f.sheets[0]);
    garb_parse_sheet_text(tree, strlen(tree), &f.sheets[1]);
    f.in[0] = (garb_sheet_in_t){.sheet = &f.sheets[0], .parent = -1};
    f.in[1] = (garb_sheet_in_t){.sheet = &f.sheets[1], .parent = -1};
    f.page_list[0] = 0;
    f.tree_list[0] = 1;
    f.scopes[0] = (garb_scope_in_t){doc ? doc->document : NULL, f.page_list, 1};
    f.scopes[1] = (garb_scope_in_t){root, f.tree_list, 1};
    garb_cascade_t *c = root ? sh_cascade(&f) : NULL;
    snprintf(said, sizeof(said), "%s: the fixture cascades", what);
    shadow_check(c != NULL, said);
    if (c) {
        const char *before = host_turns ? "" : "5", *after = host_turns ? "5" : "";
        snprintf(said, sizeof(said), "%s: the reach as built", what);
        sh_expect(c, doc, probe, "flex-grow", before, said);
        os64_html_node_t *h = sh_find(doc, "h"), *out = sh_find(doc, "out"), *b = NULL;
        if (host_turns) os64_html_remove(doc, out);
        else os64_html_insert(doc, h, b = os64_html_create_element(doc, OS64_HTML_NS_HTML, "b", NULL), NULL);
        snprintf(said, sizeof(said), "%s: the turn updates", what);
        shadow_check(garb_cascade_update(c), said);
        snprintf(said, sizeof(said), "%s: the reach follows the turn", what);
        sh_expect(c, doc, probe, "flex-grow", after, said);
        sh_same_as_fresh(c, &f, said);
        if (host_turns) os64_html_insert(doc, h->parent, out, NULL);
        else os64_html_remove(doc, b);
        snprintf(said, sizeof(said), "%s: the turn back updates", what);
        shadow_check(garb_cascade_update(c), said);
        snprintf(said, sizeof(said), "%s: the reach follows the turn back", what);
        sh_expect(c, doc, probe, "flex-grow", before, said);
        sh_same_as_fresh(c, &f, said);
    }
    garb_cascade_free(c);
    sh_close(&f);
    snprintf(said, sizeof(said), "%s: the fixture releases what it holds", what);
    shadow_check(live == baseline, said);
}

// A SLOT'S PLACE MOVED (select.h § A READER): a compound in a selector
// ending in ::slotted() reaches the slot's subtree mark, which carries what
// is assigned to it, so the slotted <span id=sp> is restyled when an <i
// class=x> is put just before the slot in the host's tree (`tree` the
// tree's sheet).
static void shadow_slotted_case(const char *tree, const char *what)
{
    size_t baseline = live;
    char said[160];
    os64_html_document_t *doc = update_doc("<!doctype html><body><aside>" SHADOW_PAD SHADOW_PAD SHADOW_PAD
                                           "</aside><div id=h><span id=sp></span></div>");
    os64_html_node_t *root = doc ? sh_attach(doc, "h", "<i></i><slot></slot>") : NULL;
    ShadowFixture f = {.doc = doc, .root = root};
    const char *page = "p{z-index:1}";
    garb_parse_sheet_text(page, strlen(page), &f.sheets[0]);
    garb_parse_sheet_text(tree, strlen(tree), &f.sheets[1]);
    f.in[0] = (garb_sheet_in_t){.sheet = &f.sheets[0], .parent = -1};
    f.in[1] = (garb_sheet_in_t){.sheet = &f.sheets[1], .parent = -1};
    f.page_list[0] = 0;
    f.tree_list[0] = 1;
    f.scopes[0] = (garb_scope_in_t){doc ? doc->document : NULL, f.page_list, 1};
    f.scopes[1] = (garb_scope_in_t){root, f.tree_list, 1};
    garb_cascade_t *c = root ? sh_cascade(&f) : NULL;
    snprintf(said, sizeof(said), "%s: the fixture cascades", what);
    shadow_check(c != NULL, said);
    if (c) {
        snprintf(said, sizeof(said), "%s: the slotted element as built", what);
        sh_expect(c, doc, "sp", "flex-grow", "", said);
        os64_html_node_t *x = os64_html_create_element(doc, OS64_HTML_NS_HTML, "i", NULL);
        os64_html_set_attr(doc, x, "class", "x", 1);
        os64_html_insert(doc, root, x, root->last_child);
        snprintf(said, sizeof(said), "%s: the change updates", what);
        shadow_check(garb_cascade_update(c), said);
        snprintf(said, sizeof(said), "%s: the slotted element follows its slot", what);
        sh_expect(c, doc, "sp", "flex-grow", "5", said);
        sh_same_as_fresh(c, &f, said);
    }
    garb_cascade_free(c);
    sh_close(&f);
    snprintf(said, sizeof(said), "%s: the fixture releases what it holds", what);
    shadow_check(live == baseline, said);
}

// A SIBLING COMBINATOR INSIDE :host()'s ARGUMENT reaches the host: an
// .a put just before the host #h makes `:host(:is(.a + .b))` match, and its
// tree's #in is restyled.
static void shadow_host_sibling(void)
{
    size_t baseline = live;
    os64_html_document_t *doc = update_doc("<!doctype html><body><aside>" SHADOW_PAD SHADOW_PAD SHADOW_PAD
                                           "</aside><div id=h class=b></div>");
    os64_html_node_t *root = doc ? sh_attach(doc, "h", "<p id=in></p>") : NULL;
    ShadowFixture f = {.doc = doc, .root = root};
    const char *page = "p{z-index:1}", *tree = ":host(:is(.a + .b)) p{flex-grow:5}";
    garb_parse_sheet_text(page, strlen(page), &f.sheets[0]);
    garb_parse_sheet_text(tree, strlen(tree), &f.sheets[1]);
    f.in[0] = (garb_sheet_in_t){.sheet = &f.sheets[0], .parent = -1};
    f.in[1] = (garb_sheet_in_t){.sheet = &f.sheets[1], .parent = -1};
    f.page_list[0] = 0;
    f.tree_list[0] = 1;
    f.scopes[0] = (garb_scope_in_t){doc ? doc->document : NULL, f.page_list, 1};
    f.scopes[1] = (garb_scope_in_t){root, f.tree_list, 1};
    garb_cascade_t *c = root ? sh_cascade(&f) : NULL;
    shadow_check(c != NULL, ":host() sibling: the fixture cascades");
    if (c) {
        sh_expect(c, doc, "in", "flex-grow", "", ":host() sibling: as built");
        os64_html_node_t *h = sh_find(doc, "h"), *a = os64_html_create_element(doc, OS64_HTML_NS_HTML, "i", NULL);
        os64_html_set_attr(doc, a, "class", "a", 1);
        os64_html_insert(doc, h->parent, a, h);
        shadow_check(garb_cascade_update(c), ":host() sibling: the change updates");
        sh_expect(c, doc, "in", "flex-grow", "5", ":host() sibling: the host's tree follows its new neighbour");
        sh_same_as_fresh(c, &f, ":host() sibling: the host's tree follows its new neighbour");
    }
    garb_cascade_free(c);
    sh_close(&f);
    shadow_check(live == baseline, ":host() sibling: the fixture releases what it holds");
}

// THE FOCUS BITS ACROSS A SHADOW BOUNDARY (cascade.c's state gate, FOCUS.md
// § 6): a bit read at one element by a rule that styles another. A host's
// read by `:host(:focus)` and by `:host(:focus) .x` in its tree; a slotted
// element's by `::slotted(:focus)`; and a slot's by a rule whose subject
// compound is the slot's and whose `::slotted()` styles what is assigned
// to it, the bit read there plainly, inside :is(), or by a :has() of the
// slot's fallback. `bits` set at `turn`, then cleared, through
// os64_html_set_state, and the winners after each update equal a fresh
// cascade's. `marked`, when not -1, is how many elements the bits' change
// marks, which pins what a rule of the shape costs. `shadow` is the host's
// tree (shadow_focus_case's when NULL).
static garb_cascade_t *sh_focus_open(ShadowFixture *f, const char *shadow, const char *tree)
{
    os64_html_document_t *doc = update_doc("<!doctype html><body><aside>" SHADOW_PAD SHADOW_PAD SHADOW_PAD
                                           "</aside><div id=h><span id=lt></span></div>");
    os64_html_node_t *root =
        doc ? sh_attach(doc, "h", shadow ? shadow : "<p id=in class=x></p><slot id=sl><b id=fb></b></slot>")
            : NULL;
    *f = (ShadowFixture){.doc = doc, .root = root};
    const char *page = "p{z-index:1}";
    garb_parse_sheet_text(page, strlen(page), &f->sheets[0]);
    garb_parse_sheet_text(tree, strlen(tree), &f->sheets[1]);
    f->in[0] = (garb_sheet_in_t){.sheet = &f->sheets[0], .parent = -1};
    f->in[1] = (garb_sheet_in_t){.sheet = &f->sheets[1], .parent = -1};
    f->page_list[0] = 0;
    f->tree_list[0] = 1;
    f->scopes[0] = (garb_scope_in_t){doc ? doc->document : NULL, f->page_list, 1};
    f->scopes[1] = (garb_scope_in_t){root, f->tree_list, 1};
    return root ? sh_cascade(f) : NULL;
}
static void shadow_focus_case_in(const char *shadow, const char *tree, uint8_t bits, const char *turn,
                                 const char *check, const char *want, int marked, const char *what)
{
    size_t baseline = live;
    char said[200];
    ShadowFixture f;
    garb_cascade_t *c = sh_focus_open(&f, shadow, tree);
    os64_html_document_t *doc = f.doc;
    snprintf(said, sizeof(said), "%s: the fixture cascades", what);
    shadow_check(c != NULL, said);
    if (c) {
        snprintf(said, sizeof(said), "%s: as built", what);
        sh_expect(c, doc, check, "flex-grow", "", said);
        os64_html_node_t *x = sh_find(doc, turn);
        os64_html_set_state(doc, x, bits);
        snprintf(said, sizeof(said), "%s: the focus updates", what);
        shadow_check(garb_cascade_update(c), said);
        if (marked >= 0) {
            garb_update_marks_t m = garb_cascade_update_marks(c);
            snprintf(said, sizeof(said), "%s: the focus marks %d (got %llu)", what, marked,
                     (unsigned long long)m.marked);
            shadow_check((int)m.marked == marked, said);
        }
        snprintf(said, sizeof(said), "%s: focused", what);
        sh_expect(c, doc, check, "flex-grow", want, said);
        sh_same_as_fresh(c, &f, said);
        os64_html_set_state(doc, x, 0);
        snprintf(said, sizeof(said), "%s: the blur updates", what);
        shadow_check(garb_cascade_update(c), said);
        snprintf(said, sizeof(said), "%s: blurred", what);
        sh_expect(c, doc, check, "flex-grow", "", said);
        sh_same_as_fresh(c, &f, said);
    }
    garb_cascade_free(c);
    sh_close(&f);
    snprintf(said, sizeof(said), "%s: the fixture releases what it holds", what);
    shadow_check(live == baseline, said);
}
static void shadow_focus_case(const char *tree, uint8_t bits, const char *turn, const char *check,
                              const char *want, int marked, const char *what)
{
    shadow_focus_case_in(NULL, tree, bits, turn, check, want, marked, what);
}

// A STATE BIT READ LEFT OF A COMBINATOR ACROSS THE BOUNDARY (cascade.c
// mark_state, H0): a compound inside :host()'s argument, or holding :host,
// passes at a shadow host alone, and marks the host with its shadow tree; a
// compound left of a `::slotted()` rule's subject reaches what is assigned
// to the slot under it.
static void shadow_state_left(void)
{
    const uint8_t within = OS64_HTML_STATE_FOCUS_WITHIN;
    // Row 10: :host()'s argument filtered by its own id and the host test.
    shadow_focus_case(":host(#h:focus-within) .x{flex-grow:5}", within, "h", "in", "5", 5,
                      ":host(#h:focus-within) .x marks the host's trees");
    shadow_focus_case(":host(#h:focus-within) .x{flex-grow:5}", within, "in", "in", "", 0,
                      ":host(#h:focus-within) .x: an element inside marks nothing");
    // Row 10b: a bare argument, filtered by the host test alone.
    shadow_focus_case(":host(:focus-within) .x{flex-grow:5}", within, "h", "in", "5", 5,
                      ":host(:focus-within) .x marks the host's trees");
    shadow_focus_case(":host(:focus-within) .x{flex-grow:5}", within, "in", "in", "", 0,
                      ":host(:focus-within) .x: an element that hosts nothing marks nothing");
    // Row f: a state beside :host never matches the featureless host (as
    // Chrome 159), and its reader passes at a host alone: a superset there.
    shadow_focus_case(":host:focus-within .x{flex-grow:5}", within, "h", "in", "", 5,
                      ":host:focus-within .x matches nothing and marks the host's trees");
    shadow_focus_case(":host:focus-within .x{flex-grow:5}", within, "in", "in", "", 0,
                      ":host:focus-within .x: an element that hosts nothing marks nothing");
    // A reader found by another token still asks for the host.
    shadow_focus_case(":host(p:focus-within) .x{flex-grow:5}", within, "in", "in", "", 0,
                      ":host(p:focus-within) .x: a <p> that hosts nothing marks nothing");
    // Being a shadow host is a token (select.h § ITS TOKEN): readers with
    // no other lie together, are asked at a host while there are 16 or
    // fewer, and are not looked at for an element that hosts nothing.
    char css[2048];
    for (int n = 16; n <= 17; n++) {
        size_t at = 0;
        for (int i = 0; i < n; i++)
            at += (size_t)snprintf(css + at, sizeof(css) - at, ":host([data-k%d]:focus-within) .x{flex-grow:%d}", i, i + 1);
        shadow_check(at < sizeof(css), "readers of a host: the sheet fits");
        shadow_focus_case(css, within, "h", "in", "", n == 16 ? 0 : 5,
                          n == 16 ? "16 readers of a host are asked" : "17 readers of a host are marked unasked");
        shadow_focus_case(css, within, "in", "in", "", 0,
                          n == 16 ? "16 readers of a host: an element that hosts nothing"
                                  : "17 readers of a host: an element that hosts nothing");
    }
    // Row 9: a left compound of a `::slotted()` rule reaches the slot's
    // assigned elements.
    const char *wrapped = "<div id=wrap class=wrap><slot id=sl></slot></div><p id=in class=x></p>";
    shadow_focus_case_in(wrapped, ".wrap:focus-within ::slotted(span){flex-grow:5}", within, "wrap", "lt", "5", 3,
                         ".wrap:focus-within ::slotted() reaches the assigned element");
    shadow_focus_case_in(wrapped, ".wrap:focus-within ::slotted(span){flex-grow:5}", within, "in", "lt", "", 0,
                         ".wrap:focus-within ::slotted(): an element the filter turns away marks nothing");
}

// AN ATTRIBUTE'S READER AT A HOST ALONE: `attr` set on the host marks what
// `:host(...)` reaches, and on an element of the tree that hosts nothing,
// that element alone.
static void shadow_host_attribute(void)
{
    static const struct { const char *tree, *attr; } kCases[] = {
        {":host([data-on]) .x{flex-grow:5}", "data-on"},     // a filter of its own
        {":host(:required) .x{flex-grow:5}", "required"},    // none but the host's
    };
    const char *shadow = "<div id=wrap><p id=in class=x></p></div>";
    for (size_t i = 0; i < sizeof(kCases) / sizeof(kCases[0]); i++)
        for (int host = 0; host < 2; host++) {
            ShadowFixture f;
            char said[200];
            garb_cascade_t *c = sh_focus_open(&f, shadow, kCases[i].tree);
            snprintf(said, sizeof(said), "a host's reader: %s set on %s", kCases[i].attr, host ? "the host" : "another");
            os64_html_set_attr(f.doc, sh_find(f.doc, host ? "h" : "wrap"), kCases[i].attr, "", 0);
            bool ok = c != NULL && garb_cascade_update(c);
            uint64_t marked = ok ? garb_cascade_update_marks(c).marked : 0;
            if (!ok || (host ? marked <= 1 : marked != 1))
                fprintf(stderr, "  %s: updated %d, marked %llu\n", said, ok, (unsigned long long)marked);
            shadow_check(ok && (host ? marked > 1 : marked == 1), said);
            if (ok) sh_same_as_fresh(c, &f, said);
            garb_cascade_free(c);
            sh_close(&f);
        }
}

// THE DIFFERENTIAL ACROSS THE BOUNDARY (H0): each sheet, the bits moved on
// and off at every element of the page and of the host's tree in turn, the
// winners after each update against a fresh cascade's (a broad refusal
// cascades again, as the caller does).
static void shadow_state_left_every(void)
{
    size_t baseline = live;
    static const char *const sheets[] = {
        ":host(#h:focus-within) .x{flex-grow:5}", ":host(:focus-within) .x{flex-grow:5}",
        ":host:focus-within .x{flex-grow:5}", ".wrap:focus-within ::slotted(span){flex-grow:5}",
        ":host(:not(:focus-within)) .x{flex-grow:5}", ".wrap:focus-within .x{flex-grow:5}",
        ":host(:is(#h:focus-within)) .x{flex-grow:5}", ":host:not(.a:focus-within) .x{flex-grow:5}",
        ":not(:host:focus-within) .x{flex-grow:5}",
    };
    const char *shadow = "<div id=wrap class=wrap><slot id=sl><b id=fb></b></slot></div><p id=in class=x></p>";
    for (size_t s = 0; s < sizeof(sheets) / sizeof(sheets[0]); s++) {
        ShadowFixture f;
        garb_cascade_t *c = sh_focus_open(&f, shadow, sheets[s]);
        char said[200];
        snprintf(said, sizeof(said), "left state differential: %s: the fixture cascades", sheets[s]);
        shadow_check(c != NULL, said);
        for (const os64_html_node_t *x = c ? f.doc->document : NULL; x && c;
             x = os64_html_shadow_including_next(f.doc->document, x)) {
            if (x->kind != OS64_HTML_ELEMENT) continue;
            for (int turn = 0; turn < 2; turn++) {
                os64_html_set_state(f.doc, (os64_html_node_t *)x,
                                    turn == 0 ? OS64_HTML_STATE_FOCUS | OS64_HTML_STATE_FOCUS_WITHIN : 0);
                if (!garb_cascade_update(c)) {
                    bool broad = garb_cascade_update_refusal(c) == GARB_UPDATE_BROAD;
                    snprintf(said, sizeof(said), "left state differential: %s: refused only as broad", sheets[s]);
                    shadow_check(broad, said);
                    garb_cascade_free(c);
                    c = sh_cascade(&f);
                    snprintf(said, sizeof(said), "left state differential: %s: cascades again", sheets[s]);
                    shadow_check(c != NULL, said);
                    if (!c) break;
                    continue;
                }
                snprintf(said, sizeof(said), "left state differential: %s", sheets[s]);
                sh_same_as_fresh(c, &f, said);
            }
        }
        garb_cascade_free(c);
        sh_close(&f);
    }
    shadow_check(live == baseline, "left state differential: the fixtures release what they hold");
}

static int cascade_shadow(void)
{
    shadow_state_left();
    shadow_host_attribute();
    shadow_state_left_every();
    const uint8_t focused = OS64_HTML_STATE_FOCUS | OS64_HTML_STATE_FOCUS_WITHIN;
    const uint8_t within = OS64_HTML_STATE_FOCUS_WITHIN;
    shadow_focus_case(":host(:focus){flex-grow:5}", focused, "h", "h", "5", -1, ":host(:focus)");
    shadow_focus_case(":host(:focus) .x{flex-grow:5}", focused, "h", "in", "5", -1, ":host(:focus) .x");
    shadow_focus_case(":host(:focus-within) .x{flex-grow:5}", within, "h", "in", "5", -1,
                      ":host(:focus-within) .x");
    shadow_focus_case("::slotted(:focus){flex-grow:5}", focused, "lt", "lt", "5", -1, "::slotted(:focus)");
    shadow_focus_case("slot:focus-within::slotted(span){flex-grow:5}", within, "sl", "lt", "5", 1,
                      "slot:focus-within::slotted()");
    shadow_focus_case("slot:focus-visible::slotted(span){flex-grow:5}", OS64_HTML_STATE_FOCUS_VISIBLE, "sl",
                      "lt", "5", -1, "slot:focus-visible::slotted()");
    shadow_focus_case("slot:is(#sl:focus)::slotted(span){flex-grow:5}", focused, "sl", "lt", "5", -1,
                      "slot:is(:focus)::slotted()");
    shadow_focus_case("slot:has(:focus)::slotted(span){flex-grow:5}", focused, "fb", "lt", "5", -1,
                      "slot:has(:focus)::slotted()");
    shadow_focus_case("slot:focus-within{flex-grow:5}", within, "sl", "sl", "5", 1,
                      "slot:focus-within marks the slot alone");
    shadow_host_sibling();
    shadow_slotted_case(".x + slot::slotted(span){flex-grow:5}", "a slot's `+` pair made reaches what is slotted");
    shadow_slotted_case("slot:nth-child(3)::slotted(span){flex-grow:5}", "a slot's index turned reaches what is slotted");
    shadow_back_case("", "<p id=in class=x></p>", ":host(:last-child) .x{flex-grow:5}", true, "in",
                     "back index host");
    shadow_back_case("<span id=lt></span>", "<slot id=sl></slot>", "::slotted(:last-child){flex-grow:5}", false,
                     "lt", "back index slotted");
    shadow_empty_case("", "<p id=in class=x></p>", ":host(:empty) .x{flex-grow:5}", "h", "in", ":empty host");
    shadow_empty_case("<span id=lt></span>", "<slot id=sl></slot>", "slot:empty::slotted(span){flex-grow:5}", "sl",
                      "lt", ":empty slot");
    shadow_kept_read();
    shadow_scale();
    shadow_scoping();
    shadow_imports();
    shadow_updates();
    shadow_slot_move();
    shadow_first_root();
    shadow_contexts();
    shadow_batch_removal();
    printf("libgarb shadow: %u checks, %u failed\n", shadow_checks, shadow_failures);
    return shadow_failures != 0;
}
