/* Declarative shadow roots in the fragment parser (html.h,
 * os64_html_parse_fragment_declarative) and getHTML's serializer
 * (os64_html_serialize_with). The trees are written as Chrome 159 described
 * the same markup through setHTMLUnsafe: an element's local name and
 * attributes, its root as #root(mode, then clonable, serializable,
 * delegatesFocus)[children], a template's content[...], then its children
 * in [...], text as JSON. A page cannot see a closed root, so Chrome's
 * description leaves those out; here they are shown, and the rows that have
 * one say so. */

static void dsd_dump(FILE *o, const HNode *n);
static void dsd_list(FILE *o, const HNode *first)
{
    for (const HNode *c = first; c; c = c->next) {
        if (c != first)
            fputc(',', o);
        dsd_dump(o, c);
    }
}
static void dsd_dump(FILE *o, const HNode *n)
{
    if (n->kind == OS64_HTML_TEXT) {
        fputc('"', o);
        for (size_t i = 0; i < n->text_len; i++) {
            if (n->text[i] == '"' || n->text[i] == '\\')
                fputc('\\', o);
            fputc(n->text[i], o);
        }
        fputc('"', o);
        return;
    }
    if (n->kind == OS64_HTML_COMMENT) {
        fprintf(o, "<!%.*s>", (int)n->text_len, n->text);
        return;
    }
    if (n->kind != OS64_HTML_ELEMENT) {
        fputs("?", o);
        return;
    }
    fputs(n->name, o);
    for (const HAttr *a = n->attrs; a; a = a->next)
        fprintf(o, a->value[0] ? " %s=%s" : " %s", a->name, a->value);
    if (n->shadow_root) {
        uint8_t s = n->shadow_root->shadow;
        fprintf(o, " #root(%s%s%s%s)[", s & OS64_HTML_SHADOW_OPEN ? "open" : "closed",
                s & OS64_HTML_SHADOW_CLONABLE ? ",clonable" : "", s & OS64_HTML_SHADOW_SERIALIZABLE ? ",serializable" : "",
                s & OS64_HTML_SHADOW_DELEGATES_FOCUS ? ",delegatesFocus" : "");
        dsd_list(o, n->shadow_root->first_child);
        fputc(']', o);
    }
    if (n->ns == OS64_HTML_NS_HTML && !strcmp(n->name, "template") && n->template_contents) {
        fputs(" content[", o);
        dsd_list(o, n->template_contents->first_child);
        fputc(']', o);
    }
    fputc('[', o);
    dsd_list(o, n->first_child);
    fputc(']', o);
}
static char *dsd_describe(const HNode *first)
{
    char *text = NULL;
    size_t len = 0;
    FILE *o = open_memstream(&text, &len);
    if (!o)
        exit(2);
    dsd_list(o, first);
    fclose(o);
    return text;
}

typedef struct {
    const char *refuse; /* the host name whose definition disables shadows */
    unsigned asked;
} DsdPolicy;
static bool dsd_refused(void *opaque, const os64_html_node_t *host)
{
    DsdPolicy *policy = opaque;
    policy->asked++;
    return policy->refuse && !strcmp(host->name, policy->refuse);
}

/* `markup` parsed in a `context` element through the declarative door
 * gives `want`; through os64_html_parse_fragment, no root at all. Either
 * way the host document keeps its version, its accounting holds and the
 * fragment frees with it. */
static void dsd_case(const char *name, const char *context_name, const char *markup, const char *want,
                     DsdPolicy *policy_state)
{
    for (int door = 0; door < 2; door++) {
        os64_html_document_t *doc = fragment_document();
        HNode *context = fragment_context(doc, context_name);
        uint64_t version = os64_html_version(doc);
        DsdPolicy own = {0};
        DsdPolicy *state = policy_state ? policy_state : &own;
        os64_html_declarative_t policy = {dsd_refused, state};
        int64_t why = INT64_MAX;
        HNode *fragment = door ? os64_html_parse_fragment(doc, context, markup, strlen(markup), false, &why)
                               : os64_html_parse_fragment_declarative(doc, context, markup, strlen(markup), false,
                                                                      &policy, &why);
        check(fragment && why == OS64_HTML_OK, "declarative %s (door %d) parsed (%lld)", name, door, (long long)why);
        if (fragment) {
            fragment_invariants(doc, context, fragment);
            char *got = dsd_describe(fragment->first_child);
            if (!door)
                check(!strcmp(got, want), "declarative %s: wanted [%s] got [%s]", name, want, got);
            else
                check(!strstr(got, "#root("), "declarative %s: the ordinary door made a root [%s]", name, got);
            free(got);
            free(serialization_check(fragment, true, false));
        }
        check(os64_html_version(doc) == version && !doc->refusal, "declarative %s: invisible to its host", name);
        os64_html_document_free(doc);
        check(!live, "declarative %s leak", name);
    }
}

/* The getHTML strings Chrome 159 wrote for the same trees. */
static void dsd_serialize_case(const char *name, const char *markup, bool serializable, int listed,
                               const char *want)
{
    os64_html_document_t *doc = fragment_document();
    HNode *context = fragment_context(doc, "div");
    os64_html_declarative_t policy = {NULL, NULL};
    int64_t why = 0;
    HNode *fragment = os64_html_parse_fragment_declarative(doc, context, markup, strlen(markup), false, &policy, &why);
    check(fragment && !why, "getHTML %s parsed", name);
    if (fragment) {
        /* `listed`: how many times the first host's root is in the list,
         * the rest of the list being nothing. */
        const os64_html_node_t *roots[2] = {fragment->first_child ? fragment->first_child->shadow_root : NULL,
                                            fragment->first_child ? fragment->first_child->shadow_root : NULL};
        os64_html_shadow_pick_t pick = {serializable, roots, (size_t)listed};
        size_t before = allocations;
        size_t len = os64_html_serialize_with(fragment, true, false, &pick, NULL, 0);
        char *got = malloc(len + 1);
        if (!got)
            exit(2);
        check(os64_html_serialize_with(fragment, true, false, &pick, got, len + 1) == len && strlen(got) == len,
              "getHTML %s: length and NUL", name);
        check(allocations == before, "getHTML %s allocated", name);
        check(!strcmp(got, want), "getHTML %s: wanted [%s] got [%s]", name, want, got);
        for (size_t cap = 0; cap <= len + 1; cap++) {
            char small[512];
            memset(small, 0x5a, sizeof small);
            if (cap + 8 > sizeof small)
                break;
            check(os64_html_serialize_with(fragment, true, false, &pick, small, cap) == len &&
                      (!cap || (strlen(small) == (len < cap - 1 ? len : cap - 1) &&
                                !memcmp(small, want, strlen(small)))) &&
                      (unsigned char)small[cap] == (cap ? (unsigned char)small[cap] : 0x5a),
                  "getHTML %s: a buffer of %zu holds a prefix", name, cap);
        }
        free(got);
        /* innerHTML, outerHTML: no root, whatever the root's flags. */
        char *inner = serialization_check(fragment, true, false);
        check(!strstr(inner, "shadowrootmode=\"open\"") && !strstr(inner, "shadowrootmode=\"closed\""),
              "getHTML %s: innerHTML wrote a root [%s]", name, inner);
        free(inner);
    }
    os64_html_document_free(doc);
    check(!live, "getHTML %s leak", name);
}

/* A declarative template leaves the open stack through each of its doors
 * with its root still on the host: closed by its end tag, by the end of
 * the input, and by its end tag reached from foreign content. A parse that
 * stops early leaves it there for the teardown (dsd_abort_checks). */
static void dsd_door_checks(void)
{
    dsd_case("closed by its end tag", "div", "<div><template shadowrootmode=open>a</template>b</div>",
             "div #root(open)[\"a\"][\"b\"]", NULL);
    dsd_case("closed by the end of input", "div", "<div><template shadowrootmode=open><p>a",
             "div #root(open)[p[\"a\"]][]", NULL);
    dsd_case("closed from foreign content", "div", "<div><template shadowrootmode=open><svg><g>a</template>b</div>",
             "div #root(open)[svg[g[\"a\"]]][\"b\"]", NULL);
}

/* The adoption agency and foster parenting with a declarative template
 * open: both work inside the root, and foster parenting puts text that a
 * table cannot hold into the root, the template's contents, never beside
 * the host. */
static void dsd_repair_checks(void)
{
    dsd_case("the adoption agency inside a root", "div",
             "<div><template shadowrootmode=open><b>1<p>2</b>3</p></template></div>",
             "div #root(open)[b[\"1\"],p[b[\"2\"],\"3\"]][]", NULL);
    dsd_case("foster parenting inside a root", "div",
             "<div><template shadowrootmode=open><table>x<tr><td>c</td></tr></table></template></div>",
             "div #root(open)[\"x\",table[tbody[tr[td[\"c\"]]]]][]", NULL);
    dsd_case("foster parenting to the root's own children", "div",
             "<table><tr><td><span><template shadowrootmode=open><tr>x</template></span></td></tr></table>",
             "table[tbody[tr[td[span #root(open)[tr[],\"x\"][]]]]]", NULL);
}

static void dsd_tree_checks(void)
{
    dsd_case("A1", "div", "<div><template shadowrootmode=open><p>in</p></template><span>light</span></div>",
             "div #root(open)[p[\"in\"]][span[\"light\"]]", NULL);
    /* The pinned words would attach a root to the fragment's context
     * element, a node outside the parse; Chrome leaves a top-level template
     * an ordinary one, and so does yonder (A2, A11, H5). */
    dsd_case("A2", "div", "<template shadowrootmode=open><p>in</p></template>x",
             "template shadowrootmode=open content[p[\"in\"]][],\"x\"", NULL);
    dsd_case("A3", "template", "<div><template shadowrootmode=open>a</template></div>",
             "div #root(open)[\"a\"][]", NULL);
    dsd_case("A4", "div", "<table><tr><td><span><template shadowrootmode=open>c</template></span></td></tr></table>",
             "table[tbody[tr[td[span #root(open)[\"c\"][]]]]]", NULL);
    dsd_case("A5", "div", "<table><template shadowrootmode=open>t</template></table>",
             "table[template shadowrootmode=open content[\"t\"][]]", NULL);
    dsd_case("A6", "div", "<table><tbody><template shadowrootmode=open>t</template></tbody></table>",
             "table[tbody[template shadowrootmode=open content[\"t\"][]]]", NULL);
    dsd_case("A7", "div", "<table><tr><template shadowrootmode=open>t</template></tr></table>",
             "table[tbody[tr[template shadowrootmode=open content[\"t\"][]]]]", NULL);
    dsd_case("A8", "div", "<select><template shadowrootmode=open><option>o</option></template></select>",
             "select[template shadowrootmode=open content[option[\"o\"]][]]", NULL);
    dsd_case("A9", "div", "<table><colgroup><template shadowrootmode=open>t</template></colgroup></table>",
             "table[colgroup[template shadowrootmode=open content[\"t\"][]]]", NULL);
    dsd_case("A10", "div", "<svg><template shadowrootmode=open>s</template></svg>",
             "svg[template shadowrootmode=open[\"s\"]]", NULL);
    dsd_case("A11", "head", "<template shadowrootmode=open>x</template>",
             "template shadowrootmode=open content[\"x\"][]", NULL);
    dsd_case("A12", "div", "<p><template shadowrootmode=open>pp</template>after</p>",
             "p #root(open)[\"pp\"][\"after\"]", NULL);
    dsd_case("A13", "table", "<tr><td><span><template shadowrootmode=open>z</template></span></td></tr>",
             "tbody[tr[td[span #root(open)[\"z\"][]]]]", NULL);
    dsd_case("A14", "div", "<frameset><div><template shadowrootmode=open>f</template></div></frameset>",
             "div #root(open)[\"f\"][]", NULL);
    dsd_case("A15", "div", "<table><caption><span><template shadowrootmode=open>cap</template></span></caption></table>",
             "table[caption[span #root(open)[\"cap\"][]]]", NULL);
    dsd_case("A16", "div", "<x-host><template shadowrootmode=open>ce</template></x-host>",
             "x-host #root(open)[\"ce\"][]", NULL);
    dsd_case("A17", "div", "<div><template shadowrootmode=open>r</template>light<template shadowrootmode=open>second</template></div>",
             "div #root(open)[\"r\"][\"light\",template shadowrootmode=open content[\"second\"][]]", NULL);
    dsd_case("B1", "div", "<div><template shadowrootmode=open>a</template><template shadowrootmode=closed>b</template></div>",
             "div #root(open)[\"a\"][template shadowrootmode=closed content[\"b\"][]]", NULL);
    dsd_case("C1", "div", "<div><template shadowrootmode=open><span><template shadowrootmode=open>deep</template>mid</span></template></div>",
             "div #root(open)[span #root(open)[\"deep\"][\"mid\"]][]", NULL);
    /* A closed root, which Chrome's description cannot show. */
    dsd_case("D1", "div", "<div><template shadowrootmode=closed><b>c</b></template></div>",
             "div #root(closed)[b[\"c\"]][]", NULL);
    dsd_case("E1", "div", "<div><template shadowrootmode=open shadowrootclonable shadowrootserializable shadowrootdelegatesfocus>f</template></div>",
             "div #root(open,clonable,serializable,delegatesFocus)[\"f\"][]", NULL);
    dsd_case("E2", "div", "<div><template shadowrootmode=OPEN>u</template></div>", "div #root(open)[\"u\"][]", NULL);
    dsd_case("E3", "div", "<div><template shadowrootmode=bogus>u</template></div>",
             "div[template shadowrootmode=bogus content[\"u\"][]]", NULL);
    dsd_case("E4", "div", "<div><template shadowrootmode>u</template></div>",
             "div[template shadowrootmode content[\"u\"][]]", NULL);
    dsd_case("E5", "div", "<div><template shadowrootmode=open shadowrootclonable=false>u</template></div>",
             "div #root(open,clonable)[\"u\"][]", NULL);
    /* Chrome reads shadowrootslotassignment; yonder attaches named
     * (DEBTS.md), which the description does not show. */
    dsd_case("E6", "div", "<div><template shadowrootmode=open shadowrootslotassignment=manual><slot></slot></template><b>l</b></div>",
             "div #root(open)[slot[]][b[\"l\"]]", NULL);
    dsd_case("E7", "div", "<div><template shadowrootmode=open shadowrootcustomelementregistry>r</template></div>",
             "div #root(open)[\"r\"][]", NULL);
    dsd_case("G1", "div", "<template><div><template shadowrootmode=open>x</template></div></template>",
             "template content[div #root(open)[\"x\"][]][]", NULL);
    dsd_case("G2", "div", "<div><template>plain</template><template shadowrootmode=open>root</template></div>",
             "div #root(open)[\"root\"][template content[\"plain\"][]]", NULL);
    dsd_case("H1", "div", "<button><template shadowrootmode=open>x</template></button>",
             "button[template shadowrootmode=open content[\"x\"][]]", NULL);
    dsd_case("H2", "div", "<a><template shadowrootmode=open>x</template></a>",
             "a[template shadowrootmode=open content[\"x\"][]]", NULL);
    dsd_case("H3", "div", "<label><template shadowrootmode=open>x</template></label>",
             "label[template shadowrootmode=open content[\"x\"][]]", NULL);
    dsd_case("H5", "div", "<body><template shadowrootmode=open>x</template></body>",
             "template shadowrootmode=open content[\"x\"][]", NULL);
    dsd_case("U8", "div",
             "<p><template shadowrootmode=open><p><template shadowrootmode=open><p><template shadowrootmode=open>3"
             "</template></p></template></p></template></p>",
             "p #root(open)[p #root(open)[p #root(open)[\"3\"][]][]][]", NULL);
    /* A form outside the parse owns nothing inside a root. */
    dsd_case("U10", "div", "<form id=f><div><template shadowrootmode=open><input></template></div></form>",
             "form id=f[div #root(open)[input[]][]]", NULL);

    /* The policy: asked once per template that passed every other test,
     * never for a page with none, and a refusal leaves the template. */
    DsdPolicy policy = {"no-shadow", 0};
    dsd_case("H4", "div", "<no-shadow><template shadowrootmode=open>x</template></no-shadow>",
             "no-shadow[template shadowrootmode=open content[\"x\"][]]", &policy);
    check(policy.asked == 1, "the policy asked once for H4, asked %u", policy.asked);
    policy = (DsdPolicy){NULL, 0};
    dsd_case("asked of a host only", "div",
             "<button><template shadowrootmode=open>a</template></button><div><template>b</template>"
             "<template shadowrootmode=bad>c</template><template shadowrootmode=open>d</template>"
             "<template shadowrootmode=open>e</template></div><template shadowrootmode=open>f</template>",
             "button[template shadowrootmode=open content[\"a\"][]],div #root(open)[\"d\"][template content[\"b\"][],"
             "template shadowrootmode=bad content[\"c\"][],template shadowrootmode=open content[\"e\"][]],"
             "template shadowrootmode=open content[\"f\"][]",
             &policy);
    check(policy.asked == 1, "the policy asked of one host, asked %u", policy.asked);
    policy = (DsdPolicy){NULL, 0};
    dsd_case("no template", "div", "<div><p>x</p></div>", "div[p[\"x\"]]", &policy);
    check(policy.asked == 0, "the policy asked of a page with no template, asked %u", policy.asked);
}

/* The roots reach the owner: its documents walk them, and a root's slot
 * assignment answers in the owner at once. */
static void dsd_owner_checks(void)
{
    os64_html_document_t *doc = fragment_document();
    HNode *context = fragment_context(doc, "div");
    os64_html_declarative_t policy = {NULL, NULL};
    const char *markup = "<div><template shadowrootmode=open><slot></slot></template><b>light</b></div>"
                         "<template><p><template shadowrootmode=open>inert</template></p></template>";
    int64_t why = 0;
    HNode *fragment = os64_html_parse_fragment_declarative(doc, context, markup, strlen(markup), false, &policy, &why);
    check(fragment && !why, "owner fixture parsed");
    if (fragment) {
        HNode *host = fragment->first_child, *slot = host ? host->shadow_root->first_child : NULL;
        check(host && os64_html_shadow_host(host->shadow_root) == host &&
                  os64_html_shadow_declarative(host->shadow_root) && os64_html_owns_node(doc, host->shadow_root),
              "a root reaches the owner attached and declarative");
        check(os64_html_has_shadow_roots(doc), "the owner has shadow roots");
        check(os64_html_slot_changes_pending(doc), "the root's first assignment waits to be reported");
        const os64_html_node_t *assigned = slot ? os64_html_slot_assigned(doc, slot, 0) : NULL;
        check(assigned && assigned == host->first_child, "the slot is assigned the host's child in the owner");
        HNode *template = host->next, *p = template ? template->template_contents->first_child : NULL;
        check(p && p->shadow_root &&
                  os64_html_node_document(p->shadow_root) == os64_html_node_document(template->template_contents),
              "a root inside template contents is the inert document's");
        os64_html_shadow_undeclare(doc, host->shadow_root);
        check(!os64_html_shadow_declarative(host->shadow_root), "undeclare clears the mark");
        int64_t status = 0;
        check(!os64_html_attach_shadow(doc, fragment_context(doc, "span"),
                                       OS64_HTML_SHADOW_OPEN | OS64_HTML_SHADOW_DECLARATIVE, &status) &&
                  status == OS64_HTML_BAD_ARGUMENT, "attach_shadow refuses the declarative mark");
        fragment_invariants(doc, context, fragment);
    }
    os64_html_document_free(doc);
    check(!live, "owner fixture leak");
}

/* A parse that ends by its work limit or by an allocation that fails, with
 * a declarative template open and a root made, nested once: refused, the
 * host document untouched, nothing leaked (the harness runs under ASan). */
static void dsd_abort_checks(void)
{
    const char *markup = "<div><template shadowrootmode=open><p><template shadowrootmode=open><b>deep</b>"
                         "</template></p><i>x</i></template>light</div>";
    os64_html_declarative_t policy = {NULL, NULL};
    uint64_t needed = 0;
    {
        os64_html_document_t *doc = fragment_document();
        HNode *context = fragment_context(doc, "div");
        int64_t why = 0;
        HNode *fragment = h_parse_fragment_declarative(doc, context, markup, strlen(markup), false, &policy,
                                                       UINT64_MAX, &needed, &why);
        check(fragment && !why && needed > 0, "abort fixture parses whole");
        os64_html_document_free(doc);
    }
    for (uint64_t limit = 1; limit < needed; limit++) {
        os64_html_document_t *doc = fragment_document();
        HNode *context = fragment_context(doc, "div");
        uint64_t version = os64_html_version(doc), hash = validate(doc);
        size_t arena = doc->arena_bytes, nodes = doc->node_count, base_live = live;
        int64_t why = 0;
        HNode *fragment = h_parse_fragment_declarative(doc, context, markup, strlen(markup), false, &policy,
                                                       limit, NULL, &why);
        check(!fragment && why == OS64_HTML_WORK_EXHAUSTED, "work %llu refused", (unsigned long long)limit);
        check(doc->arena_bytes == arena && doc->node_count == nodes && live == base_live &&
                  os64_html_version(doc) == version && validate(doc) == hash && !os64_html_has_shadow_roots(doc),
              "work %llu: the host document is untouched", (unsigned long long)limit);
        os64_html_document_free(doc);
        check(!live, "work %llu leak", (unsigned long long)limit);
    }
    bool whole = false;
    for (size_t n = 1; n < 100000 && !whole; n++) {
        os64_html_document_t *doc = fragment_document();
        HNode *context = fragment_context(doc, "div");
        uint64_t version = os64_html_version(doc), hash = validate(doc);
        size_t arena = doc->arena_bytes, nodes = doc->node_count, base_live = live;
        int64_t why = 0;
        allocations = 0;
        fail_at = n;
        HNode *fragment = os64_html_parse_fragment_declarative(doc, context, markup, strlen(markup), false, &policy, &why);
        fail_at = 0;
        if (fragment) {
            whole = !why;
            check(whole, "allocation %zu: a fragment with a status %lld", n, (long long)why);
        } else {
            check(why == OS64_HTML_NO_MEMORY || why == OS64_HTML_ARENA_EXHAUSTED,
                  "allocation %zu refused as memory (%lld)", n, (long long)why);
            check(doc->arena_bytes == arena && doc->node_count == nodes && live == base_live &&
                      os64_html_version(doc) == version && validate(doc) == hash,
                  "allocation %zu: the host document is untouched", n);
        }
        os64_html_document_free(doc);
        check(!live, "allocation %zu leak", n);
    }
    check(whole, "the allocation sweep reached a whole parse");
}

/* What the declarative door costs (the design state's count test). The
 * same markup with `shadowrootmode` renamed to a name of the same length
 * costs the document parser and os64_html_parse_fragment exactly what the
 * real name does, and costs the declarative door what it costs the
 * ordinary one. With roots made, a declarative template is not copied: the
 * owner gains one node fewer for each root, and the work is no more. */
typedef struct {
    uint64_t work;
    size_t nodes, bytes;
} DsdCost;
static DsdCost dsd_fragment_cost(const char *markup, const os64_html_declarative_t *policy)
{
    os64_html_document_t *doc = fragment_document();
    HNode *context = fragment_context(doc, "div");
    size_t nodes = doc->node_count, bytes = doc->arena_bytes;
    uint64_t work = 0;
    int64_t why = 0;
    HNode *fragment = policy ? h_parse_fragment_declarative(doc, context, markup, strlen(markup), false, policy,
                                                            UINT64_MAX, &work, &why)
                             : h_parse_fragment(doc, context, markup, strlen(markup), false, false, UINT64_MAX, &work, &why);
    check(fragment && !why, "count fixture parsed");
    DsdCost cost = {work, doc->node_count - nodes, doc->arena_bytes - bytes};
    os64_html_document_free(doc);
    return cost;
}
static DsdCost dsd_document_cost(const char *markup)
{
    char source[512];
    snprintf(source, sizeof source, "<!doctype html><body>%s", markup);
    os64_html_options_t opt = os64_html_options_default();
    opt.charset = "utf-8";
    os64_html_document_t *doc = parse_raw((const unsigned char *)source, strlen(source), 0, &opt);
    check(doc && !doc->refusal, "count document parsed");
    DsdCost cost = {doc ? doc->work : 0, doc ? doc->node_count : 0, doc ? doc->arena_bytes : 0};
    if (doc)
        os64_html_document_free(doc);
    return cost;
}
static bool dsd_cost_equal(DsdCost a, DsdCost b)
{
    return a.work == b.work && a.nodes == b.nodes && a.bytes == b.bytes;
}
static void dsd_count_checks(void)
{
    static const struct { const char *real, *renamed; size_t roots; } pairs[] = {
        {"<div><template shadowrootmode=open><p>a</p></template>b</div>",
         "<div><template shadowrootmodx=open><p>a</p></template>b</div>", 1},
        {"<p><template shadowrootmode=open>x</template></p><table><tr><td><span><template shadowrootmode=closed>z</template>",
         "<p><template shadowrootmodx=open>x</template></p><table><tr><td><span><template shadowrootmodx=closed>z</template>", 2},
    };
    os64_html_declarative_t policy = {NULL, NULL};
    for (size_t i = 0; i < H_ARRAY(pairs); i++) {
        DsdCost doc_real = dsd_document_cost(pairs[i].real), doc_renamed = dsd_document_cost(pairs[i].renamed);
        check(dsd_cost_equal(doc_real, doc_renamed), "count pair %zu: the document parser pays nothing for the name", i);
        DsdCost real = dsd_fragment_cost(pairs[i].real, NULL), renamed = dsd_fragment_cost(pairs[i].renamed, NULL);
        check(dsd_cost_equal(real, renamed), "count pair %zu: innerHTML's door pays nothing for the name", i);
        DsdCost declared_none = dsd_fragment_cost(pairs[i].renamed, &policy);
        check(dsd_cost_equal(declared_none, renamed),
              "count pair %zu: the declarative door with no declarative template costs what the ordinary one does", i);
        DsdCost declared = dsd_fragment_cost(pairs[i].real, &policy);
        check(declared.nodes + pairs[i].roots == real.nodes && declared.work <= real.work && declared.bytes <= real.bytes,
              "count pair %zu: roots save a node each and cost no work (nodes %zu/%zu work %llu/%llu bytes %zu/%zu)", i,
              declared.nodes, real.nodes, (unsigned long long)declared.work, (unsigned long long)real.work,
              declared.bytes, real.bytes);
    }
}

static void dsd_serialize_checks(void)
{
    dsd_serialize_case("J2", "<div><template shadowrootmode=open shadowrootserializable><b>s</b></template>l</div>",
                       false, 0, "<div>l</div>");
    dsd_serialize_case("J3", "<div><template shadowrootmode=open shadowrootserializable shadowrootclonable "
                       "shadowrootdelegatesfocus><b>s</b></template>l</div>", true, 0,
                       "<div><template shadowrootmode=\"open\" shadowrootdelegatesfocus=\"\" shadowrootserializable=\"\" "
                       "shadowrootclonable=\"\"><b>s</b></template>l</div>");
    dsd_serialize_case("J4", "<div><template shadowrootmode=open><b>s</b></template>l</div>", true, 0,
                       "<div>l</div>");
    dsd_serialize_case("J5", "<div><template shadowrootmode=open><b>s</b></template>l</div>", false, 1,
                       "<div><template shadowrootmode=\"open\"><b>s</b></template>l</div>");
    dsd_serialize_case("J6", "<div><template shadowrootmode=closed><i>c</i></template></div>", false, 1,
                       "<div><template shadowrootmode=\"closed\"><i>c</i></template></div>");
    dsd_serialize_case("J10", "<div><template shadowrootmode=open shadowrootserializable><span><template "
                       "shadowrootmode=closed shadowrootserializable>deep</template>m</span></template></div>", true, 0,
                       "<div><template shadowrootmode=\"open\" shadowrootserializable=\"\"><span><template "
                       "shadowrootmode=\"closed\" shadowrootserializable=\"\">deep</template>m</span></template></div>");
    /* Chrome writes the slot assignment and registry too; yonder's roots
     * have neither. */
    dsd_serialize_case("J19", "<div><template shadowrootmode=closed shadowrootslotassignment=manual shadowrootclonable "
                       "shadowrootserializable shadowrootdelegatesfocus shadowrootcustomelementregistry>r</template></div>",
                       true, 0,
                       "<div><template shadowrootmode=\"closed\" shadowrootdelegatesfocus=\"\" shadowrootserializable=\"\" "
                       "shadowrootclonable=\"\">r</template></div>");
    dsd_serialize_case("J20 twice", "<div><template shadowrootmode=open>r</template></div>", false, 2,
                       "<div><template shadowrootmode=\"open\">r</template></div>");
    dsd_serialize_case("J20 none", "<div><template shadowrootmode=open>r</template></div>", false, 0, "<div></div>");
    dsd_serialize_case("J23", "<div><template shadowrootmode=open shadowrootserializable><style>a>b{}</style>&amp;"
                       "</template></div>", true, 0,
                       "<div><template shadowrootmode=\"open\" shadowrootserializable=\"\"><style>a>b{}</style>&amp;"
                       "</template></div>");
    dsd_serialize_case("a host with no light children, last", "<p>a</p><div><template shadowrootmode=open "
                       "shadowrootserializable><b>s</b></template></div>", true, 0,
                       "<p>a</p><div><template shadowrootmode=\"open\" shadowrootserializable=\"\"><b>s</b>"
                       "</template></div>");
    dsd_serialize_case("an empty root", "<div><template shadowrootmode=open shadowrootserializable></template>l</div><i></i>",
                       true, 0, "<div><template shadowrootmode=\"open\" shadowrootserializable=\"\"></template>l</div><i></i>");
    dsd_serialize_case("an empty root on a host with no light children",
                       "<div><template shadowrootmode=open shadowrootserializable></template></div>x", true, 0,
                       "<div><template shadowrootmode=\"open\" shadowrootserializable=\"\"></template></div>x");

    /* The host itself (J8), a root's own getHTML (J9), template contents
     * (J17) and outerHTML: built with attach_shadow. */
    os64_html_document_t *doc = fragment_document();
    int64_t why = 0;
    HNode *host = fragment_context(doc, "div"), *u = fragment_context(doc, "u");
    HNode *root = os64_html_attach_shadow(doc, host, OS64_HTML_SHADOW_OPEN | OS64_HTML_SHADOW_SERIALIZABLE, &why);
    HNode *i = fragment_context(doc, "i"), *span = fragment_context(doc, "span");
    check(root && !os64_html_insert(doc, root, i, NULL) && !os64_html_insert(doc, host, u, NULL) &&
              !os64_html_insert(doc, root, span, NULL), "J8 fixture");
    HNode *inner = os64_html_attach_shadow(doc, span, OS64_HTML_SHADOW_CLOSED, &why);
    check(inner != NULL, "J9 fixture");
    os64_html_shadow_pick_t all = {true, NULL, 0};
    char out[256];
    os64_html_serialize_with(host, true, false, &all, out, sizeof out);
    check(!strcmp(out, "<template shadowrootmode=\"open\" shadowrootserializable=\"\"><i></i><span></span></template><u></u>"),
          "J8: the host's own root comes first [%s]", out);
    os64_html_serialize_with(host, false, false, &all, out, sizeof out);
    check(!strcmp(out, "<div><template shadowrootmode=\"open\" shadowrootserializable=\"\"><i></i><span></span></template>"
                       "<u></u></div>"), "outerHTML's walk with a pick [%s]", out);
    os64_html_serialize_with(root, true, false, &all, out, sizeof out);
    check(!strcmp(out, "<i></i><span></span>"), "J9: a root's own getHTML is its children [%s]", out);
    const os64_html_node_t *listed[] = {inner};
    os64_html_shadow_pick_t list = {false, listed, 1};
    os64_html_serialize_with(root, true, false, &list, out, sizeof out);
    check(!strcmp(out, "<i></i><span><template shadowrootmode=\"closed\"></template></span>"),
          "J9: a listed root inside a root [%s]", out);
    os64_html_serialize(host, true, false, out, sizeof out);
    check(!strcmp(out, "<u></u>"), "innerHTML of a host writes no root [%s]", out);
    HNode *br = fragment_context(doc, "br");
    os64_html_serialize_with(br, true, false, &all, out, sizeof out);
    check(!strcmp(out, ""), "J14: a void element is empty");
    HNode *template = fragment_context(doc, "template");
    HNode *contents_host = fragment_context(doc, "div");
    check(!os64_html_insert(doc, template->template_contents, contents_host, NULL), "J17 fixture");
    HNode *contents_root = os64_html_attach_shadow(doc, contents_host, OS64_HTML_SHADOW_OPEN | OS64_HTML_SHADOW_SERIALIZABLE, &why);
    check(contents_root && !os64_html_insert(doc, contents_root, fragment_context(doc, "b"), NULL), "J17 root");
    os64_html_serialize_with(template, true, false, &all, out, sizeof out);
    check(!strcmp(out, "<div><template shadowrootmode=\"open\" shadowrootserializable=\"\"><b></b></template></div>"),
          "J17: a root in template contents [%s]", out);
    os64_html_document_free(doc);
    check(!live, "serializer fixture leak");
}

static void declarative_checks(void)
{
    dsd_tree_checks();
    dsd_door_checks();
    dsd_repair_checks();
    dsd_owner_checks();
    dsd_abort_checks();
    dsd_count_checks();
    dsd_serialize_checks();
}
