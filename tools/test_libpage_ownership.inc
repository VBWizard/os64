/* Cross-document state is tested with old source models still borrowing its
 * value bytes, plus refusal at each allocation before the native commit. */
typedef struct {
    os64_html_document_t *a, *b;
    os64_html_group_t *html;
    os64_page_state_t *sa, *sb;
    os64_page_state_group_t *states;
} OwnershipFixture;

static OwnershipFixture ownership_fixture(size_t limit)
{
    OwnershipFixture f = {0};
    f.a = parse("<section id=move><input id=i value=markup><input id=r type=radio name=g checked>"
                "<textarea id=t>initial</textarea><select id=s><option id=o1>one<option id=o2>two</select></section>", "utf-8");
    f.b = parse("<input id=peer type=radio name=g checked><div id=destination></div>", "utf-8");
    f.html = os64_html_group_create(4u * 1024u * 1024u);
    rebuild_expect("ownership: native admission", f.html && f.a && f.b &&
        !os64_html_group_add(f.html, f.a, 1) && !os64_html_group_add(f.html, f.b, 2));
    f.sa = os64_page_state_create(f.a, 0);
    f.sb = os64_page_state_create(f.b, 0);
    f.states = os64_page_state_group_create(limit);
    rebuild_expect("ownership: state admission", f.sa && f.sb && f.states &&
        os64_page_state_group_add(f.states, f.sa) && os64_page_state_group_add(f.states, f.sb));
    rebuild_expect("ownership: dirty source input", !os64_page_node_set_value(f.sa, rebuild_id(f.a,"i"), "typed", 5));
    rebuild_expect("ownership: dirty source textarea", !os64_page_node_set_value(f.sa, rebuild_id(f.a,"t"), "edited", 6));
    rebuild_expect("ownership: source selection", !os64_page_node_set_selection(f.sa, rebuild_id(f.a,"i"), 1, 4, OS64_PAGE_DIRECTION_BACKWARD));
    rebuild_expect("ownership: source validity", !os64_page_node_set_custom_validity(f.sa, rebuild_id(f.a,"i"), "explain", 7));
    return f;
}
static void ownership_free(OwnershipFixture *f)
{
    os64_page_state_group_free(f->states);
    os64_html_group_free(f->html);
    rebuild_expect("ownership: group teardown balances allocations", live == 0);
}
static void ownership_state_move(void)
{
    OwnershipFixture f = ownership_fixture(2u * 1024u * 1024u);
    os64_html_node_t *root = rebuild_id(f.a,"move"), *input = rebuild_id(f.a,"i"),
        *textarea = rebuild_id(f.a,"t"), *radio = rebuild_id(f.a,"r"), *peer = rebuild_id(f.b,"peer");
    os64_page_t *old = os64_page_build(f.a, kPage, NULL, f.sa);
    rebuild_expect("ownership: retained source model", old && !os64_page_incomplete(old));
    const char *borrowed = NULL; size_t len = 0;
    rebuild_expect("ownership: borrowed source value", !os64_page_node_value(f.sa,input,&borrowed,&len) && len == 5);
    rebuild_expect("ownership: implicit state migration", !os64_page_node_insert(f.sb,f.b->body,root,NULL));
    rebuild_node_value("ownership: typed value follows", f.sb,input,"typed");
    rebuild_node_value("ownership: textarea value follows", f.sb,textarea,"edited");
    uint32_t start = 0, end = 0; os64_page_direction_t direction;
    rebuild_expect("ownership: selection follows", !os64_page_node_selection(f.sb,input,&start,&end,&direction) &&
        start == 1 && end == 4 && direction == OS64_PAGE_DIRECTION_BACKWARD);
    const char *custom = NULL;
    rebuild_expect("ownership: custom validity follows", !os64_page_node_custom_validity(f.sb,input,&custom,&len) &&
        len == 7 && !memcmp(custom,"explain",7));
    bool on = false;
    rebuild_expect("ownership: incoming radio wins", !os64_page_node_checked(f.sb,radio,&on) && on);
    rebuild_expect("ownership: destination radio cleared", !os64_page_node_checked(f.sb,peer,&on) && !on);
    rebuild_expect("ownership: destination changes moved value", !os64_page_node_set_value(f.sb,input,"replacement",11));
    rebuild_expect("ownership: source snapshot bytes survive replacement", !memcmp(borrowed,"typed",6));
    size_t retained = os64_page_state_group_bytes(f.states);
    os64_page_free(old);
    rebuild_expect("ownership: source model release reclaims shared value", os64_page_state_group_bytes(f.states) < retained);
    int64_t why = 0;
    os64_html_node_t *copy = os64_page_node_import(f.sa,f.sb,input,true,&why);
    rebuild_expect("ownership: import creates destination identity", copy && !why && copy != input &&
        os64_html_node_creation_realm(copy) == 1 && os64_html_node_document(copy) == f.a->document);
    rebuild_node_value("ownership: import copies dirty value", f.sa,copy,"replacement");
    rebuild_expect("ownership: import does not copy custom validity", !os64_page_node_custom_validity(f.sa,copy,&custom,&len) && !len);
    rebuild_expect("ownership: explicit readoption", !os64_page_node_adopt(f.sa,f.a->document,root) && !root->parent);
    rebuild_node_value("ownership: readopted value", f.sa,input,"replacement");
    size_t stable = 0;
    for (size_t round = 0; round < 25; round++) {
        rebuild_expect("ownership: repeated state exchange", !os64_page_node_adopt(f.sb,f.b->document,root) &&
            !os64_page_node_adopt(f.sa,f.a->document,root));
        if (!round) stable = os64_page_state_group_bytes(f.states);
        rebuild_expect("ownership: repeated moves keep charges stable", stable == os64_page_state_group_bytes(f.states));
    }
    ownership_free(&f);
}
static void ownership_failure_sweep(void)
{
    size_t successful_allocations = 0;
    OwnershipFixture probe = ownership_fixture(2u * 1024u * 1024u);
    os64_html_node_t *root = rebuild_id(probe.a,"move");
    size_t before = allocations;
    rebuild_expect("ownership: allocation probe", !os64_page_node_insert(probe.sb,probe.b->body,root,NULL));
    successful_allocations = allocations - before;
    ownership_free(&probe);
    rebuild_expect("ownership: migration has fallible preparation", successful_allocations > 0);
    for (size_t cut = 1; cut <= successful_allocations; cut++) {
        OwnershipFixture f = ownership_fixture(2u * 1024u * 1024u);
        root = rebuild_id(f.a,"move");
        os64_html_node_t *input = rebuild_id(f.a,"i");
        size_t bytes = os64_page_state_group_bytes(f.states), html = os64_html_group_bytes(f.html), heap = live;
        uint64_t av = os64_html_version(f.a), bv = os64_html_version(f.b),
            as = os64_page_state_version(f.sa), bs = os64_page_state_version(f.sb);
        fail_at = allocations + cut;
        int64_t status = os64_page_node_insert(f.sb,f.b->body,root,NULL);
        fail_at = 0;
        rebuild_expect("ownership: allocation refusal before commit", status == OS64_HTML_NO_MEMORY);
        rebuild_expect("ownership: both trees and revisions unchanged", root->parent == f.a->body &&
            os64_html_node_document(input) == f.a->document && av == os64_html_version(f.a) &&
            bv == os64_html_version(f.b) && as == os64_page_state_version(f.sa) && bs == os64_page_state_version(f.sb));
        rebuild_expect("ownership: refusal restores both ledgers and holds", bytes == os64_page_state_group_bytes(f.states) &&
            html == os64_html_group_bytes(f.html) && heap == live);
        rebuild_node_value("ownership: refusal preserves dirty input",f.sa,input,"typed");
        rebuild_expect("ownership: refusal retry succeeds", !os64_page_node_insert(f.sb,f.b->body,root,NULL));
        ownership_free(&f);
    }
    printf("ownership migration: %zu allocation refusal cuts\n", successful_allocations);
}
static void ownership_aggregate_cap(void)
{
    OwnershipFixture f = ownership_fixture(64u * 1024u);
    os64_html_node_t *root = rebuild_id(f.a,"move"), *input = rebuild_id(f.a,"i");
    os64_page_t *old = os64_page_build(f.a,kPage,NULL,f.sa);
    rebuild_expect("ownership cap: model and adoption", old && !os64_page_node_insert(f.sb,f.b->body,root,NULL));
    size_t start = os64_page_state_group_bytes(f.states), turns = 0;
    char value[4096]; memset(value,'x',sizeof(value));
    int64_t status = 0;
    for (; turns < 1000; turns++) {
        value[0] = (char)('a' + turns % 26);
        status = os64_page_node_set_value(f.sb,input,value,sizeof(value));
        if (status) break;
    }
    size_t stalled = os64_page_state_group_bytes(f.states);
    rebuild_expect("ownership cap: bounded shared retention refuses", turns > 0 && turns < 1000 && status != 0 &&
        stalled > start && os64_page_state_group_peak(f.states) <= 64u * 1024u);
    os64_page_free(old);
    size_t recovered = os64_page_state_group_bytes(f.states);
    rebuild_expect("ownership cap: release reclaims and retry succeeds", recovered < stalled &&
        !os64_page_node_set_value(f.sb,input,"recovered",9));
    printf("ownership state cap: %zu turns, %zu -> %zu -> %zu bytes; peak %zu\n",
        turns,start,stalled,recovered,os64_page_state_group_peak(f.states));
    ownership_free(&f);
}
static void ownership_source_form_repair(void)
{
    OwnershipFixture f = ownership_fixture(2u * 1024u * 1024u);
    os64_html_node_t *radio = rebuild_id(f.a,"r");
    os64_html_node_t *form = os64_html_create_element(f.a,OS64_HTML_NS_HTML,"form",NULL);
    os64_html_node_t *peer = os64_html_create_element(f.a,OS64_HTML_NS_HTML,"input",NULL);
    rebuild_expect("ownership source form: fixture", form && peer &&
        !os64_page_node_set_attr(f.sa,form,"id","external",8,false) &&
        !os64_page_node_insert(f.sa,f.a->body,form,NULL) &&
        !os64_page_node_set_attr(f.sa,radio,"form","external",8,false) &&
        !os64_page_node_set_attr(f.sa,peer,"type","radio",5,false) &&
        !os64_page_node_set_attr(f.sa,peer,"name","g",1,false) &&
        !os64_page_node_insert(f.sa,f.a->body,peer,NULL) &&
        !os64_page_node_set_checked(f.sa,peer,true));
    bool on = false;
    rebuild_expect("ownership source form: distinct groups start checked", !os64_page_node_checked(f.sa,radio,&on) && on);
    rebuild_expect("ownership source form: explicit adoption", !os64_page_node_adopt(f.sb,f.b->document,form));
    rebuild_expect("ownership source form: retargeted checked radio wins", !os64_page_node_checked(f.sa,radio,&on) && on);
    rebuild_expect("ownership source form: old source peer repaired", !os64_page_node_checked(f.sa,peer,&on) && !on);
    ownership_free(&f);
}
/* A FIRST member that joins with a model and a pin borrowing it, as yonder's
 * root joins at its first need after layout; then a second member with no
 * borrowers; a node adopted from the second into the first, a model listing
 * it published again so its value bytes are shared, replaced while the
 * models live, and every model freed in each order, the group's byte counts
 * back to where they began. `first_out` picks which model goes first. */
static void ownership_late_first_member(bool first_out)
{
    const char *order = first_out ? "first member's model freed first" : "second member's model freed first";
    char what[160];
    size_t heap = live;
    os64_html_document_t *a = parse("<section id=s><input id=i value=markup><p id=p title=old>text</p></section>", "utf-8");
    os64_html_document_t *b = parse("<div id=d><input id=m value=fromb></div>", "utf-8");
    os64_page_state_t *sa = os64_page_state_create(a, 0), *sb = os64_page_state_create(b, 0);
    rebuild_expect("late first member: fixture", a && b && sa && sb &&
        !os64_page_node_set_value(sa, rebuild_id(a,"i"), "typed", 5));
    // The model and a layout's pin borrow the first document before any group.
    os64_page_t *model_a = os64_page_build(a, kPage, NULL, sa);
    os64_html_pin_t layout = os64_html_pin(a);
    const char *typed = NULL; size_t len = 0;
    rebuild_expect("late first member: model and pin before the join", model_a && layout &&
        !os64_page_node_value(sa, rebuild_id(a,"i"), &typed, &len) && len == 5);
    os64_html_group_t *html = os64_html_group_create(4u << 20);
    os64_page_state_group_t *states = os64_page_state_group_create(4u << 20);
    size_t state_base = os64_page_state_group_bytes(states);
    rebuild_expect("late first member: HTML takes it with its borrowers", html && states && !os64_html_group_add(html, a, 0));
    rebuild_expect("late first member: the state joins with its model", os64_page_state_group_add(states, sa) &&
        os64_page_state_group_bytes(states) == state_base + os64_page_state_bytes(sa));
    rebuild_expect("late first member: the model still answers", os64_page_control_for(model_a, rebuild_id(a,"i")) >= 0);
    rebuild_node_value("late first member: the borrowed value reads after the join", sa, rebuild_id(a,"i"), "typed");

    // A private owner is refused, even as a group's first member.
    os64_html_document_t *c = parse("<input id=c value=later>", "utf-8");
    os64_page_t *private_model = os64_page_build(c, kPage, NULL, NULL);
    os64_page_state_group_t *empty = os64_page_state_group_create(1u << 20);
    rebuild_expect("late first member: a private owner is refused as a first member", private_model && empty &&
        !os64_page_state_group_check(empty, os64_page_shared_state(private_model)));
    os64_page_free(private_model);
    os64_page_state_group_free(empty);
    os64_html_document_free(c);

    // The second member joins with no borrowers, then its model is built.
    rebuild_expect("late first member: a second member joins", !os64_html_group_add(html, b, 1) &&
        os64_page_state_group_add(states, sb) && !os64_page_node_set_value(sb, rebuild_id(b,"m"), "dirty", 5));
    os64_html_node_t *moved = rebuild_id(b,"m");
    os64_page_t *model_b = os64_page_build(b, kPage, NULL, sb);
    rebuild_expect("late first member: the second member's model", model_b && !os64_page_incomplete(model_b));
    // Adopted from the second into the first: the record follows the node.
    rebuild_expect("late first member: adopted into the first member",
        !os64_page_node_insert(sa, rebuild_id(a,"s"), moved, NULL));
    rebuild_node_value("late first member: the adopted value follows", sa, moved, "dirty");
    // A value set on it publishes every model again; the second member's
    // still lists the node, which is not its document's now, so the bytes it
    // borrows are shared, and replacing them retires them while models live.
    rebuild_expect("late first member: published again", !os64_page_node_set_value(sa, moved, "shared", 6));
    const char *borrowed = NULL;
    rebuild_expect("late first member: the shared value", !os64_page_node_value(sa, moved, &borrowed, &len) && len == 6);
    size_t before_retire = os64_page_state_group_bytes(states);
    rebuild_expect("late first member: replaced while the models live", !os64_page_node_set_value(sa, moved, "next", 4));
    rebuild_expect("late first member: the shared bytes are retired, not freed",
        os64_page_state_group_bytes(states) > before_retire && !memcmp(borrowed, "shared", 6));
    // HTML bytes replaced while a pin older than the join stands are retired
    // too. The first set gives the element records of its own (the parser's
    // stay in its arena); the second replaces one of those.
    rebuild_expect("late first member: an attribute replaced under the pin",
        !os64_page_node_set_attr(sa, rebuild_id(a,"p"), "title", "new", 3, false) &&
        !os64_page_node_set_attr(sa, rebuild_id(a,"p"), "title", "newer", 5, false) &&
        os64_html_retired_bytes(a) > 0);
    size_t retained = os64_page_state_group_bytes(states);
    // The layout's pin goes last in one order and first in the other: the
    // HTML bytes wait for the last pin older than them, the model's or the
    // layout's.
    if (!first_out) {
        os64_html_unpin(a, layout);
        rebuild_expect("late first member: the model's own pin still holds the HTML bytes",
            os64_html_retired_bytes(a) > 0);
    }
    os64_page_t *first = first_out ? model_a : model_b, *second = first_out ? model_b : model_a;
    os64_page_free(first);
    snprintf(what, sizeof(what), "late first member (%s): a model left keeps the retired bytes", order);
    rebuild_expect(what, os64_page_state_group_bytes(states) == retained);
    os64_page_free(second);
    snprintf(what, sizeof(what), "late first member (%s): the last model reclaims them, the books balanced", order);
    rebuild_expect(what, os64_page_state_group_bytes(states) < retained &&
        os64_page_state_group_bytes(states) == state_base + os64_page_state_bytes(sa) + os64_page_state_bytes(sb));
    if (first_out) {
        rebuild_expect("late first member: the layout's pin still holds the HTML bytes", os64_html_retired_bytes(a) > 0);
        os64_html_unpin(a, layout);
    }
    snprintf(what, sizeof(what), "late first member (%s): the last pin's release reclaims the HTML bytes", order);
    rebuild_expect(what, os64_html_retired_bytes(a) == 0);
    os64_page_state_group_free(states);
    os64_html_group_free(html);
    snprintf(what, sizeof(what), "late first member (%s): every byte returned", order);
    rebuild_expect(what, live == heap);
}
/* A LATER member that joins with a model and a pin borrowing it, as a
 * frame's document joins with its parser's and its layout's borrowers. Its
 * borrowed value survives a publish after the join; a node adopted out of it
 * while its model lists the node makes the value shared, retired while the
 * model lives; every byte comes back when the model goes. */
static void ownership_later_member_with_model(void)
{
    size_t heap = live;
    os64_html_document_t *a = parse("<section id=s><input id=i value=root></section>", "utf-8");
    os64_html_document_t *c = parse("<div><input id=c value=later></div>", "utf-8");
    os64_page_state_t *sa = os64_page_state_create(a, 0), *sc = os64_page_state_create(c, 0);
    os64_html_node_t *input = rebuild_id(c, "c");
    rebuild_expect("later member with a model: fixture", a && c && sa && sc &&
        !os64_page_node_set_value(sc, input, "typed", 5));
    // Before any group, neither libpage nor libhtml puts a node of another
    // document under c.
    rebuild_expect("later member with a model: ungrouped, another document's node is refused",
        os64_page_node_insert(sc, input->parent, rebuild_id(a, "i"), NULL) == OS64_HTML_BAD_ARGUMENT &&
        os64_html_insert(c, input->parent, rebuild_id(a, "i"), NULL) == OS64_HTML_BAD_ARGUMENT &&
        os64_html_adopt(c, c->document, rebuild_id(a, "i")) == OS64_HTML_BAD_ARGUMENT &&
        os64_html_node_owner(rebuild_id(a, "i")) == a);
    os64_page_t *model_c = os64_page_build(c, kPage, NULL, sc);
    os64_html_pin_t layout = os64_html_pin(c);
    int32_t ci = model_c ? os64_page_control_for(model_c, input) : -1;
    rebuild_expect("later member with a model: the model borrows the value", ci >= 0 &&
        os64_page_control(model_c, ci)->value_len == 5 && !memcmp(os64_page_control(model_c, ci)->value, "typed", 5));
    os64_html_group_t *html = os64_html_group_create(4u << 20);
    os64_page_state_group_t *states = os64_page_state_group_create(4u << 20);
    size_t state_base = os64_page_state_group_bytes(states);
    rebuild_expect("later member with a model: the first member joins", html && states &&
        !os64_html_group_add(html, a, 0) && os64_page_state_group_add(states, sa));
    rebuild_expect("later member with a model: HTML takes it with its model's and the layout's pins",
        !os64_html_group_add(html, c, 1));
    rebuild_expect("later member with a model: the state joins with its model", os64_page_state_group_check(states, sc) &&
        os64_page_state_group_add(states, sc));
    rebuild_expect("later member with a model: the borrowed value reads after the join",
        !memcmp(os64_page_control(model_c, ci)->value, "typed", 5));
    rebuild_expect("later member with a model: a publish after the join",
        !os64_page_node_set_value(sc, input, "again", 5));
    rebuild_expect("later member with a model: the borrowed value survives the publish",
        os64_page_control(model_c, ci)->value_len == 5 && !memcmp(os64_page_control(model_c, ci)->value, "again", 5));
    rebuild_expect("later member with a model: adopted into the first member",
        !os64_page_node_insert(sa, rebuild_id(a, "s"), input, NULL) &&
        !os64_page_node_set_value(sa, input, "shared", 6));
    const char *borrowed = os64_page_control(model_c, ci)->value;
    rebuild_expect("later member with a model: the model lists the adopted node's shared value",
        os64_page_control(model_c, ci)->value_len == 6 && !memcmp(borrowed, "shared", 6));
    size_t before_retire = os64_page_state_group_bytes(states);
    rebuild_expect("later member with a model: the shared bytes are retired, not freed",
        !os64_page_node_set_value(sa, input, "next", 4) &&
        os64_page_state_group_bytes(states) > before_retire && !memcmp(borrowed, "shared", 6));
    os64_page_free(model_c);
    os64_html_unpin(c, layout);
    rebuild_expect("later member with a model: the model's going reclaims them, the books balanced",
        os64_page_state_group_bytes(states) == state_base + os64_page_state_bytes(sa) + os64_page_state_bytes(sc));
    rebuild_expect("later member with a model: nothing retired once every pin is gone",
        os64_html_retired_bytes(a) == 0 && os64_html_retired_bytes(c) == 0);
    os64_page_state_group_free(states);
    os64_html_group_free(html);
    rebuild_expect("later member with a model: every byte returned", live == heap);
}
/* A state not yet in a state group whose document already shares an HTML
 * group: libhtml moves another member's node under it while its model
 * stands, and the model, built over the moved node, publishes before the
 * join. No value block is marked shared, so after the join a value replaced
 * while the model stands is freed, not retired, and the model reads the new
 * one. */
static void ownership_ungrouped_state_in_html_group(void)
{
    size_t heap = live;
    os64_html_document_t *a = parse("<section id=s><input id=ai value=froma></section>", "utf-8");
    os64_html_document_t *c = parse("<div id=d><input id=ci value=later></div>", "utf-8");
    os64_html_group_t *html = os64_html_group_create(4u << 20);
    os64_page_state_group_t *states = os64_page_state_group_create(4u << 20);
    os64_page_state_t *sa = os64_page_state_create(a, 0), *sc = os64_page_state_create(c, 0);
    os64_html_node_t *ai = rebuild_id(a, "ai"), *ci = rebuild_id(c, "ci");
    rebuild_expect("ungrouped state in an HTML group: fixture", a && c && html && states && sa && sc &&
        !os64_html_group_add(html, a, 0) && !os64_html_group_add(html, c, 1) &&
        os64_page_state_group_add(states, sa) && !os64_page_node_set_value(sc, ci, "typed", 5));
    os64_page_t *model_c = os64_page_build(c, kPage, NULL, sc);
    rebuild_expect("ungrouped state in an HTML group: libpage refuses another document's node",
        model_c && os64_page_node_insert(sc, rebuild_id(c, "d"), ai, NULL) == OS64_HTML_BAD_ARGUMENT);
    rebuild_expect("ungrouped state in an HTML group: libhtml moves it under c with the model standing",
        !os64_html_insert(c, rebuild_id(c, "d"), ai, NULL) && ai->parent == rebuild_id(c, "d"));
    os64_page_t *model_moved = os64_page_build(c, kPage, NULL, sc);
    int32_t mi = model_moved ? os64_page_control_for(model_moved, ai) : -1;
    int32_t cc = os64_page_control_for(model_c, ci);
    rebuild_expect("ungrouped state in an HTML group: publishes before the join",
        mi >= 0 && cc >= 0 && !os64_page_node_set_value(sc, ci, "again", 5) &&
        !memcmp(os64_page_control(model_c, cc)->value, "again", 5));
    size_t state_base = os64_page_state_group_bytes(states);
    rebuild_expect("ungrouped state in an HTML group: the state joins with its models",
        os64_page_state_group_add(states, sc) &&
        os64_page_state_group_bytes(states) == state_base + os64_page_state_bytes(sc));
    rebuild_expect("ungrouped state in an HTML group: the borrowed value reads after the join",
        os64_page_control(model_c, cc)->value_len == 5 && !memcmp(os64_page_control(model_c, cc)->value, "again", 5));
    size_t before = os64_page_state_group_bytes(states);
    rebuild_expect("ungrouped state in an HTML group: a value replaced after the join is freed, not retired",
        !os64_page_node_set_value(sc, ci, "fresh", 5) && os64_page_state_group_bytes(states) == before);
    rebuild_expect("ungrouped state in an HTML group: the model reads the new value",
        os64_page_control(model_c, cc)->value_len == 5 && !memcmp(os64_page_control(model_c, cc)->value, "fresh", 5));
    os64_page_free(model_moved);
    os64_page_free(model_c);
    os64_page_state_group_free(states);
    os64_html_group_free(html);
    rebuild_expect("ungrouped state in an HTML group: every byte returned", live == heap);
}
static void test_libpage_ownership(void)
{
    ownership_late_first_member(true);
    ownership_late_first_member(false);
    ownership_later_member_with_model();
    ownership_ungrouped_state_in_html_group();
    ownership_state_move();
    ownership_failure_sweep();
    ownership_aggregate_cap();
    ownership_source_form_repair();
}
