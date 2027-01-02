/* Reuse the established target heap/syscall fixtures, not DOM expectations. */
#define main js_port_fixture_main
#include "test_js_port_host.c"
#undef main
#include <os64/js_engine.h>
#include "quickjs.h"
#include <dom/dom.h>
#include <dom/workers.h>
#include <dom/media.h>
#include <dom/fullscreen.h>
#include <html/html.h>
#include <page/page.h>
#include <math.h>
#include <garb/timing.h>
#include <garb/garb.h>

/* Count the binding's CSS parses independently of host timing. */
static size_t dom_value_parses;
garb_status_t dom_host_parse_values_limited(const char *s, size_t n, size_t limit, garb_parsed_t *out)
{
    dom_value_parses++;
    return garb_parse_values_limited(s, n, limit, out);
}

/* Internal allocator seam: a retained record can be released by a sibling. */
void *dom_host_private_alloc(os64_dom_t *, size_t);
void d_free(os64_dom_t *, void *);

void dom_frames_door_cases(void (*check)(int, const char *), bool (*settled)(void), void (*cut)(size_t),
                           bool (*cut_end)(void));

/* Which profile this probe is (tools/test_dom_host.sh links one answer into
 * each): true where every engine allocation reaches the count. */
extern const bool dom_host_engine_counts_every_allocation;

/* Internal installation seam, exercised without exposing child bindings in Yonder. */
os64_dom_t *d_create_in_realm(os64_js_runtime_t *, os64_js_realm_t *,
    os64_html_document_t *, os64_page_state_t *, const os64_dom_options_t *, os64_js_outcome_t *);

int64_t os64_open(const char *path, const char *mode)
{ (void)path; (void)mode; return -1; }
int64_t os64_read(int32_t handle, void *buffer, size_t size)
{ (void)handle; (void)buffer; (void)size; return -1; }
int64_t os64_close(int32_t handle)
{ (void)handle; return 0; }
/* libway's preflight cache lock yields under contention; one thread never
 * contends. */
void os64_yield(void) {}
/* A clock that stands still unless a case makes it step, so a deadline is
 * met only where a case means it to be; it counts its reads, so a case can
 * say how many a callback made. */
static int64_t dom_clock = 10000000, dom_clock_step;
static uint64_t dom_clock_reads;
int64_t os64_micros(void)
{ dom_clock_reads++; return dom_clock += dom_clock_step; }
static os64_js_config_t fixture_config(void)
{
    return (os64_js_config_t){.limits={16*1024*1024,256*1024,64*1024,1000,100}};
}
static os64_js_runtime_t *create_fixture(const os64_js_config_t *config)
{
    os64_js_runtime_t *runtime=NULL;
    os64_js_outcome_t outcome;
    check(os64_js_create(config,OS64_JS_ABI_ID,&runtime,&outcome)==OS64_JS_OK&&runtime,
          "runtime creation");
    return runtime;
}
static size_t dom_attempts, dom_live, dom_sweeps;
typedef struct DomAllocation {
    void *pointer;
    size_t size;
    struct DomAllocation *next;
} DomAllocation;
static DomAllocation *dom_allocations;
/* The binding's refusals are binding_cut's (test_js_port_host.c's CUTS). */
void *dom_host_malloc(size_t size)
{
    if (cut_refuses(&binding_cut, ++dom_attempts))
        return NULL;
    void *pointer = os64_malloc(size);
    if (!pointer)
        return NULL;
    DomAllocation *record = malloc(sizeof(*record));
    if (!record)
        abort();
    *record = (DomAllocation){pointer, os64_malloc_size(pointer), dom_allocations};
    dom_allocations = record;
    dom_live++;
    return pointer;
}
void *dom_host_calloc(size_t count, size_t size)
{
    if (size && count > SIZE_MAX / size)
        return NULL;
    void *pointer = dom_host_malloc(count * size);
    if (pointer)
        memset(pointer, 0, count * size);
    return pointer;
}
void dom_host_free(void *pointer)
{
    if (!pointer)
        return;
    DomAllocation **link = &dom_allocations;
    while (*link && (*link)->pointer != pointer)
        link = &(*link)->next;
    if (!*link) {
        fputs("binding freed storage outside its native allocation ledger\n", stderr);
        abort();
    }
    DomAllocation *record = *link;
    *link = record->next;
    dom_live--;
    os64_free(pointer);
    free(record);
}
size_t dom_host_malloc_size(const void *pointer)
{
    return pointer ? os64_malloc_size(pointer) : 0;
}
void *dom_host_realloc(void *pointer, size_t size)
{
    if (!pointer)
        return dom_host_malloc(size);
    if (!size) {
        dom_host_free(pointer);
        return NULL;
    }
    void *replacement = dom_host_malloc(size);
    if (replacement) {
        size_t old = dom_host_malloc_size(pointer);
        memcpy(replacement, pointer, old < size ? old : size);
        dom_host_free(pointer);
    }
    return replacement;
}
void *os64_calloc(size_t count, size_t size)
{
    if (size && count > SIZE_MAX / size)
        return NULL;
    void *pointer = os64_malloc(count * size);
    if (pointer)
        memset(pointer, 0, count * size);
    return pointer;
}
static char alert_text[512];
static size_t alert_length, alerts;
static void alert_capture(void *opaque, const char *text, size_t length)
{
    check(opaque == alert_text, "alert receives its borrowed host context");
    check(length < sizeof(alert_text), "alert bounded fixture message");
    if (length >= sizeof(alert_text))
        length = sizeof(alert_text) - 1;
    memcpy(alert_text, text, length);
    alert_text[length] = 0;
    alert_length = length;
    alerts++;
}
typedef struct {
    os64_js_runtime_t *runtime;
    os64_html_document_t *document;
    os64_page_state_t *state;
    os64_dom_t *binding;
} DomFixture;
static const char initial_html[] =
    "<!doctype html><html><head><title>fixture</title></head><body>"
    "<div id=box class=old><p id=one>one</p><p id=two>two</p></div>"
    "<form id=form><input id=field value=default><input id=check type=checkbox>"
    "<input id=r1 type=radio name=g checked><input id=r2 type=radio name=g>"
    "<select id=select><option id=o1>A</option><option id=o2>B</option></select></form>"
    "<template id=template><b>inside</b></template></body></html>";
/* The fixture's document and page state over a runtime built from `config`. */
static DomFixture fixture_configured(size_t arena, size_t state_cap, const os64_js_config_t *config)
{
    DomFixture fixture = {0};
    os64_html_options_t html_options = os64_html_options_default();
    html_options.charset = "utf-8";
    if (arena) html_options.max_arena_bytes=arena;
    os64_html_parser_t *parser = os64_html_parser_new(&html_options);
    if (!parser)
        return fixture;
    os64_html_parser_feed(parser, initial_html, sizeof(initial_html) - 1);
    fixture.document = os64_html_parser_finish(parser);
    fixture.state = os64_page_state_create(fixture.document, state_cap);
    fixture.runtime = create_fixture(config);
    return fixture;
}
static DomFixture fixture_base(size_t arena, size_t state_cap, size_t engine_cap)
{
    os64_js_config_t config = fixture_config();
    if(engine_cap) config.limits.memory_bytes=engine_cap;
    return fixture_configured(arena, state_cap, &config);
}
/* A binding over a runtime capped at `engine_cap` bytes (0: the fixture's
 * default). */
static DomFixture fixture_new_capped(const os64_dom_options_t *options, size_t engine_cap)
{
    DomFixture fixture=fixture_base(0,0,engine_cap);
    if(fixture.runtime&&fixture.state){
        os64_js_outcome_t outcome;
        fixture.binding=os64_dom_create(fixture.runtime,fixture.document,fixture.state,options,&outcome);
    }
    return fixture;
}
static DomFixture fixture_new(const os64_dom_options_t *options)
{
    return fixture_new_capped(options, 0);
}

/* MEMORY_CENSUS.md § 4: the kinds are a partition of os64_dom_bytes, live
 * blocks never exceed blocks made, and an unknown kind answers zero. */
static void memory_balanced(const os64_dom_t *dom, const char *when)
{
    size_t bytes = 0;
    bool sane = true;
    for (int k = 0; k < OS64_DOM_MEM_KINDS; k++) {
        os64_dom_mem_t m = os64_dom_memory(dom, (os64_dom_mem_kind_t)k);
        bytes += m.bytes;
        if (m.blocks > m.made || (m.blocks == 0) != (m.bytes == 0)) sane = false;
    }
    os64_dom_mem_t past = os64_dom_memory(dom, OS64_DOM_MEM_KINDS);
    if (bytes != os64_dom_bytes(dom))
        fprintf(stderr, "memory census %s: kinds %zu, bytes %zu\n", when, bytes, os64_dom_bytes(dom));
    check(bytes == os64_dom_bytes(dom) && sane && past.bytes == 0 && past.made == 0,
          "memory census: the kinds sum to the binding's bytes");
}

static void fixture_free(DomFixture *fixture)
{
    memory_balanced(fixture->binding, "before drain");
    os64_dom_drain(fixture->binding);
    memory_balanced(fixture->binding, "after drain");
    check(os64_dom_registry_count(fixture->binding) == 0, "drain releases retained engine values");
    os64_dom_drain(fixture->binding);
    os64_js_destroy(fixture->runtime);
    os64_dom_free(fixture->binding);
    os64_page_state_free(fixture->state);
    os64_html_document_free(fixture->document);
    memset(fixture, 0, sizeof(*fixture));
    if (live != 0 || dom_live != 0) fprintf(stderr, "teardown: live=%zu dom_live=%zu\n", live, dom_live);
    check(live == 0 && dom_live == 0 && !dom_allocations, "ordered teardown releases all native and engine storage");
}
static int dom_script(DomFixture *fixture, const char *source, const char *name)
{
    os64_js_outcome_t outcome;
    os64_js_status_t result = os64_js_run(fixture->runtime, source, strlen(source), name, &outcome);
    if (result != OS64_JS_OK)
        fprintf(stderr, "DOM script %s: status=%d limit=%d message=%s\n%s\n", name, result, outcome.limit, outcome.message, outcome.stack_trace);
    check(result == OS64_JS_OK, name);
    return result == OS64_JS_OK;
}
static os64_html_node_t *native_id(os64_html_node_t *node, const char *id)
{
    for (; node; node = node->next) {
        const os64_html_attr_t *attr = os64_html_attr(node, "id");
        if (attr && !strcmp(attr->value, id))
            return node;
        os64_html_node_t *child = native_id(node->first_child, id);
        if (child)
            return child;
        if (node->template_contents) {
            child = native_id(node->template_contents->first_child, id);
            if (child)
                return child;
        }
    }
    return NULL;
}
static char *native_serialized(const os64_html_node_t *node)
{
    size_t length = os64_html_serialize(node, false, true, NULL, 0);
    char *text = malloc(length + 1);
    if (!text)
        abort();
    check(os64_html_serialize(node, false, true, text, length + 1) == length,
          "native serialization sized independently");
    return text;
}

/* SETUP IS NOT A CASE. Work a family does to put the process in the state
 * it measures from runs between dom_setup_begin and dom_setup_end: the
 * assertions the fixtures make there are not counted as checks, so the
 * count does not depend on how many processes the family's parts run in,
 * and one that fails stops the probe, naming the family. */
typedef struct { unsigned checks, failures; } DomSetup;
static DomSetup dom_setup_begin(void)
{
    return (DomSetup){checks, failures};
}
static void dom_setup_end(DomSetup setup, const char *family)
{
    if (failures != setup.failures) {
        fprintf(stderr, "%s: its setup failed (above)\n", family);
        abort();
    }
    checks = setup.checks;
}

/* A FAMILY THAT COUNTS A BINDING'S ALLOCATIONS COUNTS THEM WARM. libdom
 * learns its shorthand table once per process, at the first binding
 * (view.c shorts_learn), through allocations no later binding makes. A
 * family that measures a binding's allocations and then refuses each in
 * turn measures that first binding differently when it runs first in its
 * process: the binding's own count has the scratch allocation in it, and a
 * script run in that binding's runtime finds the engine's arenas filled
 * differently, so it makes another number of engine allocations. Such a
 * family makes and frees one binding first, so it measures the same alone
 * as after any other family. That is setup, not a case. */
static void dom_warm_process(const char *family)
{
    DomSetup setup = dom_setup_begin();
    DomFixture warm = fixture_new(NULL);
    if (warm.binding == NULL) {
        fprintf(stderr, "%s: the binding made to warm the process failed\n", family);
        abort();
    }
    fixture_free(&warm);
    dom_setup_end(setup, family);
}
#include "test_dom_cases.inc"
#include "test_libpage_clone.inc"
#include "test_dom_reclaim.inc"
#include "test_dom_events.inc"
#include "test_dom_classic.inc"
#include "test_dom_modern.inc"
#include "test_dom_chrome.inc"
#include "test_dom_names.inc"
#include "test_dom_all.inc"
#include "test_dom_storage.inc"
#include "test_dom_text.inc"
#include "test_dom_canvas.inc"
#include "test_dom_shapes.inc"
#include "test_dom_canvas_images.inc"
#include "test_dom_turn_checks.inc"
#include "test_dom_canvas_paints.inc"
#include "test_dom_custom.inc"
#include "test_dom_observer.inc"
#include "test_dom_platform.inc"
#include "test_dom_view.inc"
#include "test_dom_inner_text.inc"
#include "test_dom_implementation.inc"
#include "test_dom_attributes.inc"
#include "test_dom_fetch.inc"
#include "test_dom_blob.inc"
#include "test_dom_file_reader.inc"
#include "test_dom_window.inc"
#include "test_dom_report.inc"
#include "test_dom_document.inc"
#include "test_dom_leaving.inc"
#include "test_dom_message.inc"
#include "test_dom_animation.inc"
#include "test_dom_webanimation.inc"
#include "test_dom_transition_names.inc"
#include "test_dom_intersection.inc"
#include "test_dom_resize.inc"
#include "test_dom_media.inc"
#include "test_dom_audio_buffer.inc"
#include "test_dom_mse.inc"
#include "test_dom_fullscreen.inc"
#include "test_dom_focus.inc"
#include "test_dom_walker.inc"
#include "test_dom_pointer.inc"
#include "test_dom_hover.inc"
#include "test_dom_importmap.inc"
#include "test_dom_shadow.inc"
#include "test_dom_ranges.inc"
#include "test_dom_realms.inc"
#include "test_dom_retirement.inc"
#include "test_dom_provider_retirement.inc"
#include "test_dom_transport_retirement.inc"
#include "test_dom_visitor_retirement.inc"
#include "test_dom_report_retirement.inc"
#include "test_dom_callback_reports.inc"
#include "test_dom_timer_settings.inc"
#include "test_dom_listener_settings.inc"
#include "test_dom_scheduled_settings.inc"
#include "test_dom_handler_settings.inc"
#include "test_dom_observer_settings.inc"
#include "test_dom_custom_settings.inc"
#include "test_dom_promise_settings.inc"
#include "test_dom_import_settings.inc"
#include "test_dom_neutral_promise.inc"
#include "test_dom_synchronous_settings.inc"
#include "test_dom_stream_callback_settings.inc"
#include "test_dom_stream_continuations.inc"
#include "test_dom_animation_retirement.inc"
#include "test_dom_animation_routing.inc"
#include "test_dom_departure.inc"
#include "test_dom_clone_pack.inc"
#include "test_dom_stream_realms.inc"
#include "test_dom_child_install.inc"
#include "test_dom_frame_birth.inc"
#include "test_dom_own_realm.inc"
#include "test_dom_fullscreen_frame.inc"
#include "test_dom_mse_frame.inc"
#include "test_dom_chrome_frame.inc"
#include "test_dom_script_elsewhere.inc"
#include "test_dom_frame_write.inc"
#include "test_dom_members.inc"
#include "test_dom_name_only.inc"
#include "test_dom_recovery.inc"
#include "test_dom_recovery_host.inc"
#include "test_dom_retention.inc"
#include "test_dom_browser_jobs.inc"
#include "test_dom_worker.inc"
#include "test_dom_binding_authority.inc"
#include "test_dom_window_authority.inc"
#include "test_dom_browsing_context.inc"
#include "test_dom_lifetime.inc"
#include "test_dom_navigation_authority.inc"
#include "test_dom_location_context.inc"
#include "test_dom_location_exotic.inc"
#include "test_dom_window_proxy.inc"
#include "test_dom_window_identity.inc"
#include "test_dom_window_names.inc"
#include "test_dom_window_name.inc"
/* The front door's case, its own translation unit (test_dom_frames_door.c):
 * it gets this probe's check and asks whether every allocation came back. */
static bool dom_settled(void) { return live == 0 && dom_live == 0 && !dom_allocations; }
/* The door's allocation cut: the binding's `after`th allocation from now
 * fails, a refusal the door's case needs met; 0 disarms it, and an arm no
 * allocation met by then fails the probe at exit. */
static void dom_cut(size_t after)
{
    if (after) cut_arm(&binding_cut, dom_attempts + after);
    else cut_disarm(&binding_cut);
}
/* Its end with no complaint, for a sweep: whether the arm was met. */
static bool dom_cut_end(void) { return cut_end(&binding_cut); }
#include "test_dom_frames_refusals.inc"
#include "test_dom_frame_message.inc"
#include "test_dom_storage_events.inc"
#include "test_dom_window_open.inc"
#include "test_dom_key_clone.inc"
#include "test_dom_port_transfer.inc"
#include "test_dom_made_write.inc"
#include "test_dom_sheet_rules.inc"
#include "test_dom_script_inside.inc"
#include "test_dom_gpu.inc"
#include "test_dom_notification.inc"
#include "test_dom_bitmap.inc"
#include "test_dom_video_picture.inc"
#include "test_dom_tt_enforce.inc"
#include "test_dom_tt.inc"
#include "test_dom_link_ask.inc"
#define GEOMETRY_ASSERT "function assert(x,m){if(!x)throw Error(m||'assertion');}" \
    "function throws(n,f){let ok=false;try{f()}catch(e){ok=e.name===n}assert(ok,n)}"

typedef struct {
    DomFixture *fixture;
    unsigned calls;
    unsigned needs[3];      // the provider asked for each os64_dom_geometry_need_t
    bool refuse, slow, unboxed;
} GeometryFixture;

static bool fake_geometry(void *opaque, const os64_html_node_t *node, os64_dom_geometry_t *out)
{
    GeometryFixture *fixture=opaque;
    check(node->kind==OS64_HTML_ELEMENT, "geometry provider receives a native element");
    fixture->calls++;
    if((unsigned)out->need<3) fixture->needs[out->need]++;
    *out=(os64_dom_geometry_t){.x=1.25,.y=-3.5,.width=20.5,.height=30.25,
        .offset_left=2,.offset_top=3,.offset_width=21,.offset_height=30,
        .client_left=1,.client_top=2,.client_width=19,.client_height=27,
        .offset_parent=fixture->fixture->document->body,.layouts=1,.elapsed_us=250,.boxed=!fixture->unboxed};
    if(fixture->slow) dom_clock+=2000000;
    return !fixture->refuse;
}

static void dom_geometry_cases(void)
{
    DomFixture f=fixture_new(NULL);
    if(!fixture_ready(&f)) return;
    dom_script(&f,GEOMETRY_ASSERT
        "throws('InvalidStateError',()=>document.body.offsetWidth);"
        "throws('InvalidStateError',()=>document.body.getBoundingClientRect());", "geometry-without-provider");
    dom_script(&f,GEOMETRY_ASSERT
        "var holder=document.createElement('div');holder.innerHTML='<svg><rect/></svg>';"
        "for(const foreign of [holder.firstChild,holder.firstChild.firstChild]){"
        "for(const name of ['offsetLeft','offsetTop','offsetWidth','offsetHeight',"
        "'clientLeft','clientTop','clientWidth','clientHeight'])assert(foreign[name]===0);"
        "assert(foreign.offsetParent===null);"
        "const r=foreign.getBoundingClientRect();assert(r instanceof DOMRect);"
        "for(const k of ['x','y','width','height','top','right','bottom','left'])assert(r[k]===0,k);"
        "assert(foreign.getClientRects().length===0,'a foreign element has no box');}",
        "foreign-geometry-without-provider");
    GeometryFixture provider={.fixture=&f};
    os64_dom_set_geometry(f.binding,fake_geometry,&provider);
    dom_script(&f,GEOMETRY_ASSERT
        "var node=document.getElementById('one');var rect=node.getBoundingClientRect();"
        "assert(rect instanceof DOMRect,'a DOMRect');"
        "assert(rect.x===1.25&&rect.y===-3.5&&rect.width===20.5&&rect.height===30.25);"
        "assert(rect.left===rect.x&&rect.top===rect.y&&rect.right===21.75&&rect.bottom===26.75);"
        "assert(node.offsetLeft===2&&node.offsetTop===3&&node.offsetWidth===21&&node.offsetHeight===30);"
        "assert(node.clientLeft===1&&node.clientTop===2&&node.clientWidth===19&&node.clientHeight===27);"
        "assert(node.offsetParent===document.body);"
        "Object.defineProperty(Object.prototype,'x',{set(){throw Error('setter ran')},configurable:true});"
        "assert(node.getBoundingClientRect().x===1.25);delete Object.prototype.x;"
        "let owner=Object.getPrototypeOf(node);"
        "while(!Object.prototype.hasOwnProperty.call(owner,'offsetWidth'))owner=Object.getPrototypeOf(owner);"
        "const getter=Object.getOwnPropertyDescriptor(owner,'offsetWidth').get;"
        "throws('TypeError',()=>getter.call(document));throws('TypeError',()=>getter.call(node.firstChild));"
        "throws('TypeError',()=>node.getBoundingClientRect.call({}));", "geometry-values-and-receivers");
    os64_dom_geometry_stats_t stats=os64_dom_geometry_stats(f.binding,true);
    check(stats.layouts==11&&stats.elapsed_us==2750&&os64_dom_geometry_stats(f.binding,false).layouts==0,
          "geometry telemetry counts provider work and resets independently");
    /* What each read asks the provider for (os64_dom_geometry_need_t): the
     * offset and client members and offsetParent BOXES, the scroll members
     * REACH, the rectangles ALL. */
    memset(provider.needs,0,sizeof(provider.needs));
    dom_script(&f,GEOMETRY_ASSERT
        "var n=document.getElementById('one');"
        "n.offsetLeft;n.offsetWidth;n.offsetParent;n.clientWidth;n.clientTop;",
        "geometry-needs-boxes");
    check(provider.needs[OS64_DOM_NEED_BOXES]==5&&provider.needs[OS64_DOM_NEED_REACH]==0&&provider.needs[OS64_DOM_NEED_ALL]==0,
          "geometry: offset and client reads ask for boxes");
    memset(provider.needs,0,sizeof(provider.needs));
    dom_script(&f,GEOMETRY_ASSERT
        "var n=document.getElementById('one');n.scrollTop;n.scrollLeft;n.scrollWidth;n.scrollHeight;",
        "geometry-needs-reach");
    check(provider.needs[OS64_DOM_NEED_REACH]==4&&provider.needs[OS64_DOM_NEED_BOXES]==0&&provider.needs[OS64_DOM_NEED_ALL]==0,
          "geometry: scroll reads ask for the reach");
    memset(provider.needs,0,sizeof(provider.needs));
    dom_script(&f,GEOMETRY_ASSERT
        "var n=document.getElementById('one');n.getBoundingClientRect();n.getClientRects();",
        "geometry-needs-all");
    check(provider.needs[OS64_DOM_NEED_ALL]==2&&provider.needs[OS64_DOM_NEED_BOXES]==0&&provider.needs[OS64_DOM_NEED_REACH]==0,
          "geometry: rectangles ask for everything");
    os64_dom_geometry_stats(f.binding,true);
    /* getClientRects (CSSOM View § 6.1): the border box an element with a
     * box has, in a DOMRectList; empty for one with none. */
    dom_script(&f,GEOMETRY_ASSERT
        "var node=document.getElementById('one'),list=node.getClientRects();"
        "assert(list instanceof DOMRectList&&list.length===1&&list.item(0)===list[0]&&list.item(1)===null);"
        "assert(list[0] instanceof DOMRect&&list[0].x===1.25&&list[0].width===20.5&&list[0].height===30.25);"
        "assert([...list].length===1&&list[0]!==node.getClientRects()[0],'iterable, and a new list each read');"
        "throws('TypeError',()=>new DOMRectList());throws('TypeError',()=>list.item());"
        "throws('TypeError',()=>DOMRectList.prototype.item.call({},0));"
        "throws('TypeError',()=>node.getClientRects.call(document));"
        "assert(Object.getOwnPropertyDescriptor(list,0).writable===false);",
        "geometry-client-rects");
    provider.unboxed=true;
    dom_script(&f,GEOMETRY_ASSERT
        "var empty=document.getElementById('one').getClientRects();"
        "assert(empty.length===0&&empty.item(0)===null&&empty[0]===undefined&&[...empty].length===0);",
        "geometry-client-rects-without-a-box");
    provider.unboxed=false;
    os64_dom_geometry_stats(f.binding,true);
    unsigned before_foreign=provider.calls;
    dom_script(&f,GEOMETRY_ASSERT
        "assert(holder.firstChild.clientWidth===0);assert(holder.firstChild.firstChild.getBoundingClientRect().width===0);",
        "foreign-geometry-with-provider");
    check(provider.calls==before_foreign,"foreign geometry does not ask the HTML layout provider");
    provider.refuse=true;
    dom_script(&f,GEOMETRY_ASSERT "throws('InvalidStateError',()=>document.body.offsetHeight);", "geometry-refusal");
    check(os64_dom_geometry_stats(f.binding,false).layouts==1,
          "failed geometry retains attempted-layout telemetry");
    /* 0f's P4a: a person's submission's validation runs its invalid
     * listeners through the wrapper's own call, so geometry has its budget,
     * as it has for a script's checkValidity(). */
    provider.refuse=false;
    dom_script(&f,GEOMETRY_ASSERT
        "var vf=document.createElement('form');vf.id='vf';vf.innerHTML='<input required>';document.body.appendChild(vf);"
        "globalThis.measured=null;vf.addEventListener('invalid',function(){"
        "try{measured=document.body.offsetWidth}catch(e){measured=String(e)}},true);",
        "validity-geometry-setup");
    bool form_valid=true, form_ran=false;
    os64_js_outcome_t validated;
    os64_html_node_t *vf=native_id(f.document->document,"vf");
    check(vf!=NULL&&os64_dom_form_validate(f.binding,vf,NULL,&form_valid,&form_ran,&validated)==OS64_JS_OK&&
          form_ran&&!form_valid,"a person's submission's validation runs as a task, and finds the form invalid");
    dom_script(&f,GEOMETRY_ASSERT "assert(measured===21,'measured '+measured);","validity-geometry-budget");
    provider.refuse=false;provider.slow=true;provider.calls=0;
    os64_js_outcome_t outcome;
    const char *source="try{document.body.offsetWidth}catch(e){};try{document.body.offsetWidth}catch(e){}";
    check(os64_js_run(f.runtime,source,strlen(source),"geometry-overrun",&outcome)==OS64_JS_LIMIT&&
          outcome.limit==OS64_JS_LIMIT_EXECUTION&&provider.calls==1,
          "caught native geometry overrun remains sticky and stops later provider work");
    dom_clock=10000000;
    fixture_free(&f);
    /* With the Modern Web's switch off there is no DOMRect: the same eight
     * numbers, as a plain object's own. */
    os64_dom_options_t classic=os64_dom_default_options();classic.modern=false;
    f=fixture_new(&classic);
    if(!fixture_ready(&f)) return;
    provider=(GeometryFixture){.fixture=&f};
    os64_dom_set_geometry(f.binding,fake_geometry,&provider);
    dom_script(&f,GEOMETRY_ASSERT
        "var r=document.getElementById('one').getBoundingClientRect();"
        "assert(typeof DOMRect==='undefined'&&Object.getPrototypeOf(r)===Object.prototype);"
        "assert(Object.keys(r).join()==='x,y,width,height,left,top,right,bottom'&&r.right===21.75);",
        "geometry-classic-rect");
    fixture_free(&f);
}

/* CSSOM View § 7: an element's scroll. A fake box `box` that can scroll
 * 300 across and 600 down, whose geometry reads where it is; the root's
 * scroll is the view's. */
typedef struct {
    DomFixture *fixture;
    double left, top;
    unsigned scrolls, untouched;
    bool refuse;
} ScrollFake;

static bool scroll_is_box(const os64_html_node_t *node)
{
    const os64_html_attr_t *id = os64_html_attr(node, "id");
    return id != NULL && !strcmp(id->value, "box");
}

static bool fake_scroll_geometry(void *opaque, const os64_html_node_t *node, os64_dom_geometry_t *out)
{
    ScrollFake *s = opaque;
    *out = (os64_dom_geometry_t){0};
    if (scroll_is_box(node))
        *out = (os64_dom_geometry_t){.client_width = 200, .client_height = 300, .scroll_left = (int32_t)s->left,
                                     .scroll_top = (int32_t)s->top, .scroll_width = 500, .scroll_height = 900};
    return true;
}

/* The view provider's opaque is the view fake's, so the box's door finds
 * its fake here. */
static ScrollFake *scroll_fake;

static bool fake_scroll_box(void *opaque, const os64_html_node_t *element, double x, double y, bool by,
                            os64_dom_geometry_stats_t *cost)
{
    (void)opaque; (void)cost;
    ScrollFake *s = scroll_fake;
    s->scrolls++;
    if (s->refuse) return false;
    if (!scroll_is_box(element)) return true;
    s->untouched += isnan(x) + isnan(y);
    if (by) {
        x += s->left;
        y += s->top;
    }
    if (!isnan(x)) s->left = x < 0 ? 0 : x > 300 ? 300 : x;
    if (!isnan(y)) s->top = y < 0 ? 0 : y > 600 ? 600 : y;
    return true;
}

static void dom_element_scroll_cases(void)
{
    os64_dom_options_t options = os64_dom_default_options();
    options.url = "http://scroll.test/";
    DomFixture f = fixture_new(&options);
    if (!fixture_ready(&f)) return;
    ScrollFake s = {.fixture = &f};
    scroll_fake = &s;
    os64_dom_set_geometry(f.binding, fake_scroll_geometry, &s);
    ViewFake v = {.view = {.width = 800, .height = 600}};
    os64_dom_view_provider_t view = {fake_view_read, fake_view_scroll, &v, fake_scroll_box, false, NULL, NULL, NULL, NULL};
    os64_dom_set_view(f.binding, &view);
    dom_script(&f, GEOMETRY_ASSERT
        "var box=document.getElementById('box');"
        "var d=Object.getOwnPropertyDescriptor(Element.prototype,'scrollTop');"
        "assert(typeof d.get==='function'&&typeof d.set==='function'&&d.enumerable&&d.configurable);"
        "assert(box.scrollWidth===500&&box.scrollHeight===900&&box.scrollTop===0);"
        "box.scrollTop=120;assert(box.scrollTop===120&&box.scrollLeft===0,'the setter scrolls its own box');"
        "box.scrollLeft=NaN;assert(box.scrollLeft===0,'NaN is 0');"
        "box.scrollTop=1e9;assert(box.scrollTop===600,'held to the range');"
        "box.scroll(10,20);assert(box.scrollLeft===10&&box.scrollTop===20,'two numbers');"
        "box.scrollTo({top:5});assert(box.scrollLeft===10&&box.scrollTop===5,'a missing member keeps its axis');"
        "box.scrollBy(1,2);assert(box.scrollLeft===11&&box.scrollTop===7,'scrollBy adds');"
        "box.scrollBy({left:4});assert(box.scrollLeft===15&&box.scrollTop===7);"
        "box.scrollTo();assert(box.scrollLeft===15&&box.scrollTop===7,'no arguments, no move');"
        "throws('TypeError',()=>box.scroll('x'));throws('TypeError',()=>box.scroll({behavior:'jump'}));"
        "assert(box.scroll.length===0&&box.scrollBy.name==='scrollBy');"
        "throws('TypeError',()=>Element.prototype.scrollBy.call({},1,1));"
        "document.getElementById('one').scrollTop=40;assert(document.getElementById('one').scrollTop===0,"
        "'an element that makes no container scrolls nothing');"
        "document.documentElement.scrollTop=50;assert(scrollY===50&&box.scrollTop===7,'the root is the view');"
        "document.documentElement.scrollBy({left:3});assert(scrollX===3&&scrollY===50);"
        "document.documentElement.scroll(0,0);"
        "var other=document.implementation.createHTMLDocument('').body;other.scrollTop=9;"
        "assert(scrollY===0,'an element of another document scrolls nothing');",
        "element scroll");
    check(s.scrolls > 0, "element scroll: the box's door was asked");
    unsigned untouched = s.untouched;
    dom_script(&f, GEOMETRY_ASSERT
        "var b=document.getElementById('box');b.scrollLeft=9;b.scrollTop=4;b.scrollBy({top:1});"
        "assert(b.scrollLeft===9&&b.scrollTop===5);",
        "element scroll: one axis");
    check(s.untouched == untouched + 3, "element scroll: the axis a call leaves alone is sent as NaN, not read back");
    /* The fake's place is fractional where its getter reads whole pixels:
     * scrollBy is the host's sum, so moving by 0 moves nothing. */
    dom_script(&f, GEOMETRY_ASSERT
        "var b=document.getElementById('box');b.scrollTop=0.5;assert(b.scrollTop===0);b.scrollBy(0,0);"
        "b.scrollBy({left:0.25});",
        "element scroll: by");
    check(s.top == 0.5 && s.left == 9.25, "element scroll: scrollBy adds to where the box is, not to its getter");
    s.refuse = true;
    dom_script(&f, GEOMETRY_ASSERT
        "throws('InvalidStateError',()=>{document.getElementById('box').scrollTop=3});",
        "element scroll: no current layout");
    s.refuse = false;
    fixture_free(&f);

    options.modern = false;
    f = fixture_new(&options);
    if (!fixture_ready(&f)) return;
    dom_script(&f, GEOMETRY_ASSERT
        "var owner=document.body;while(!Object.prototype.hasOwnProperty.call(owner,'scrollTop'))"
        "owner=Object.getPrototypeOf(owner);var d=Object.getOwnPropertyDescriptor(owner,'scrollTop');"
        "assert(typeof d.get==='function'&&d.set===undefined,'classic: a getter alone');"
        "assert(!('scrollBy' in document.body)&&!('scrollHeight' in document.body),'classic: none of the row');",
        "element scroll: classic");
    fixture_free(&f);
}

/* Patch 0008: what a lookup on the global object did not find, heard
 * without changing the answer the page gets (YONDER_DIAGNOSTICS.md). */
typedef struct { char names[2048]; unsigned heard; } MissFixture;
static void heard_miss(void *opaque, const char *name)
{
    MissFixture *m=opaque;
    size_t at=strlen(m->names);
    snprintf(m->names+at,sizeof(m->names)-at,"%s|",name);
    m->heard++;
}
/* One form of lookup, and the names it should be heard to miss. The cases'
 * missing name, noSuchGlobal, is one no row installs. */
static void miss_form(DomFixture *f, MissFixture *m, const char *source, const char *heard, const char *what)
{
    *m=(MissFixture){0};
    char script[4096];
    snprintf(script,sizeof(script),GEOMETRY_ASSERT "%s",source);
    dom_script(f,script,what);
    if(strcmp(m->names,heard)) fprintf(stderr,"%s: heard '%s', wanted '%s'\n",what,m->names,heard);
    check(!strcmp(m->names,heard),what);
}
/* Patch 0052 through os64_dom_set_member_miss: what a lookup on a platform
 * object did not find, heard as `Interface.name` (`Interface::name` for the
 * constructor itself), the answer unchanged. */
static void heard_member(void *opaque, const char *interface, const char *name, bool statics)
{
    MissFixture *m=opaque;
    size_t at=strlen(m->names);
    snprintf(m->names+at,sizeof(m->names)-at,"%s%s%s|",interface,statics?"::":".",name);
    m->heard++;
}
static void ignore_global(void *opaque, const char *name) { (void)opaque; (void)name; }
/* Patch 0063 through os64_dom_set_member_listed: a page listing window or a
 * watched object's own names, heard as `list Interface` (`list Interface::`
 * for the constructor itself), in the same string as the misses so the
 * order of both is checked. */
static void heard_listed(void *opaque, const char *interface, bool statics)
{
    MissFixture *m=opaque;
    size_t at=strlen(m->names);
    snprintf(m->names+at,sizeof(m->names)-at,"list %s%s|",interface,statics?"::":"");
    m->heard++;
}
/* Patch 0063 through os64_dom_set_global_asked and os64_dom_set_member_asked:
 * a page's question that found a name missing, heard as `?name` for window
 * and `?Interface.name` (`?Interface::name`) for a watched object, in the
 * same string as the reads' misses and the listings, so the kind of each
 * hearing and the order of all of them are checked. */
static void heard_asked(void *opaque, const char *name)
{
    MissFixture *m=opaque;
    size_t at=strlen(m->names);
    snprintf(m->names+at,sizeof(m->names)-at,"?%s|",name);
    m->heard++;
}
static void heard_asked_member(void *opaque, const char *interface, const char *name, bool statics)
{
    MissFixture *m=opaque;
    size_t at=strlen(m->names);
    snprintf(m->names+at,sizeof(m->names)-at,"?%s%s%s|",interface,statics?"::":".",name);
    m->heard++;
}
static void dom_member_miss_cases(void)
{
    DomFixture f=fixture_new(NULL);
    if(!fixture_ready(&f)) return;
    MissFixture m={0};
    /* Heard only while the global census runs. */
    os64_dom_set_member_miss(f.binding,heard_member,&m);
    miss_form(&f,&m,"assert(navigator.noSuchMember===undefined);","","member miss: nothing without the global census");
    os64_dom_set_global_miss(f.binding,ignore_global,NULL);
    os64_dom_set_member_miss(f.binding,heard_member,&m);
    miss_form(&f,&m,"assert(navigator.noSuchMember===undefined&&navigator['noSuchMember']===undefined);",
              "Navigator.noSuchMember|Navigator.noSuchMember|","member miss: navigator, by name and computed");
    miss_form(&f,&m,"assert(screen.noSuchMember===undefined&&performance.noSuchMember===undefined&&"
              "history.noSuchMember===undefined&&document.noSuchMember===undefined);",
              "Screen.noSuchMember|Performance.noSuchMember|History.noSuchMember|Document.noSuchMember|",
              "member miss: screen, performance, history and the document");
    miss_form(&f,&m,"assert(location.noSuchMember===undefined);","Location.noSuchMember|","member miss: location");
    miss_form(&f,&m,"assert(Navigator.prototype.noSuchMember===undefined&&Navigator.noSuchMember===undefined);",
              "Navigator.noSuchMember|Navigator::noSuchMember|","member miss: a prototype, and the constructor itself");
    miss_form(&f,&m,"assert(Event.noSuchMember===undefined&&Array.prototype.noSuchMember===undefined);",
              "Event::noSuchMember|Array.noSuchMember|","member miss: any constructor on window, the language's too");
    miss_form(&f,&m,"var p=document.createElement('p');p.noSuchMember;new Event('x').noSuchMember;"
              "({}).noSuchMember;Object.create(navigator).noSuchMember;",
              "","member miss: an element, an event, a plain object and an object over navigator are not heard");
    miss_form(&f,&m,"Reflect.get(Navigator.prototype,'noSuchMember',navigator);"
              "({m(){return super.noSuchMember;}}).m();"
              "assert(Reflect.get(Object.prototype,'noSuchMember')===undefined);",
              "Object.noSuchMember|","member miss: a lookup on a prototype for another receiver is a forward, not heard");
    miss_form(&f,&m,"assert(navigator.userAgent.length>0&&screen.width>=0);"
              "assert(navigator[Symbol.iterator]===undefined&&navigator[3]===undefined);"
              "assert(!('noSuchMember' in navigator)&&!navigator.hasOwnProperty('noSuchMember'));"
              "assert(Object.getOwnPropertyDescriptor(navigator,'noSuchMember')===undefined);",
              "","member miss: what is found, a symbol, an index, in, hasOwnProperty and a descriptor are not heard");
    miss_form(&f,&m,"window.Mine=function(){};Mine.noSuchMember;navigator.noSuchMember=1;navigator.noSuchMember;",
              "","member miss: a page's own constructor, and a member it made, are not heard");
    /* A name-only interface (name_only.c) is on window, so the census holds
     * it: its prototype's and its constructor's reads are heard by its
     * name; its element's are not, as no element's is. */
    miss_form(&f,&m,"assert(SVGCircleElement.prototype.cx===undefined&&SVGLength.noSuchMember===undefined);"
              "assert(SVGLength.SVG_LENGTHTYPE_PX===5&&SVGLength.prototype.SVG_LENGTHTYPE_PX===5);"
              "assert(document.createElementNS('http://www.w3.org/2000/svg','circle').cx===undefined);",
              "SVGCircleElement.cx|SVGLength::noSuchMember|",
              "member miss: a name-only interface's prototype and constructor, by its name; its element is not heard");
    /* An instance of a platform interface is heard as its interface, named
     * for its immediate prototype (libjs patch 0064, classic.c § THE
     * INSTANCES), and so is an object a page made over that prototype. */
    miss_form(&f,&m,"var c=document.createElement('canvas').getContext('2d');assert(c.noSuchA===undefined);"
              "assert(new DOMPoint().noSuchB===undefined&&new DOMPointReadOnly().noSuchB===undefined);"
              "assert(new EventTarget().noSuchC===undefined&&new URL('https://a.test/').noSuchD===undefined);"
              "assert(Object.create(DOMPoint.prototype).noSuchE===undefined);",
              "CanvasRenderingContext2D.noSuchA|DOMPoint.noSuchB|DOMPointReadOnly.noSuchB|EventTarget.noSuchC|"
              "URL.noSuchD|DOMPoint.noSuchE|",
              "member miss: an instance of a platform interface, by its own interface");
    /* The language's own lookups count as a page's: JSON.stringify asks
     * each instance it meets for toJSON. */
    miss_form(&f,&m,"JSON.stringify({q:new URLSearchParams('a=1'),e:new DOMException('x')});",
              "URLSearchParams.toJSON|DOMException.toJSON|",
              "member miss: JSON.stringify's toJSON on an instance whose interface has none");
    /* Three families are not: a node or an event, a style declaration, and
     * an interface with named properties; nor the language's instances, a
     * page's subclass, or a page's Proxy over an instance, whose traps the
     * census runs none of. */
    miss_form(&f,&m,"var p=document.getElementById('one');"
              "assert(p.noSuchF===undefined&&p.firstChild.noSuchF===undefined&&document.createComment('x').noSuchF===undefined);"
              "assert(new Event('x').noSuchF===undefined&&new CustomEvent('x').noSuchF===undefined);"
              "assert(p.style.noSuchF===undefined&&getComputedStyle(p).noSuchF===undefined);"
              "assert(p.dataset.noSuchF===undefined&&document.forms.noSuchF===undefined&&p.attributes.noSuchF===undefined);"
              "assert(navigator.plugins.noSuchF===undefined&&navigator.mimeTypes.noSuchF===undefined);",
              "","member miss: a node, an event, a style declaration and named properties are not heard");
    miss_form(&f,&m,"assert([].noSuchG===undefined&&(()=>1).noSuchG===undefined&&Promise.resolve().noSuchG===undefined);"
              "assert(new Map().noSuchG===undefined&&new TypeError('x').noSuchG===undefined&&/x/.noSuchG===undefined);"
              "assert(new Uint8Array(1).noSuchG===undefined&&[][Symbol.iterator]().noSuchG===undefined);"
              "class Mine extends DOMPoint{};assert(new Mine().noSuchG===undefined);"
              "var c=document.createElement('canvas').getContext('2d'),traps=[];"
              "var h={};for(const t of ['get','has','getOwnPropertyDescriptor','getPrototypeOf','ownKeys'])"
              "h[t]=function(...a){traps.push(t);return Reflect[t](...a)};"
              "assert(new Proxy(c,h).noSuchG===undefined&&traps.join()==='get','the page\\'s own trap alone: '+traps);",
              "","member miss: the language's instances, a page's subclass and a page's Proxy are not heard");
    /* A platform object handed as a dictionary is read for what it holds
     * (libjs patch 0069, d_dictionary_get): the members it lacks are not
     * heard, whoever reads it (DOMPointInit, DOMRectInit, DOMMatrixInit,
     * DOMMatrix2DInit, an event's init), and the page's own lookups around
     * it are heard as ever. */
    miss_form(&f,&m,"var r=new DOMRect(1,2,3,4),q=new DOMPoint(5,6);"
              "assert(DOMPoint.fromPoint(r).x===1&&DOMRect.fromRect(q).x===5);"
              "assert(new DOMPoint(1,2).matrixTransform(r).x===1);"
              "document.createElement('canvas').getContext('2d').setTransform(q);"
              "assert(new CustomEvent('x',new URL('https://a.test/')).detail===null);"
              "assert(r.noSuchH===undefined);",
              "DOMRect.noSuchH|","member miss: a platform object handed as a dictionary is not heard for its members");
    /* Only the dictionary's own lookup goes unheard: a getter on that object
     * is the page's code, and its reach for another platform object's
     * missing member is heard, as is a read after a getter that threw. */
    miss_form(&f,&m,"var p=new DOMPoint(7,8);"
              "Object.defineProperty(p,'x',{get(){return navigator.noSuchI===undefined?9:0;}});"
              "assert(DOMRect.fromRect(p).x===9);"
              "try{DOMRect.fromRect({get height(){throw Error('h')}});}catch(e){}"
              "assert(screen.noSuchJ===undefined);",
              "Navigator.noSuchI|Screen.noSuchJ|",
              "member miss: a getter on a dictionary reaching for another object's missing member is heard");
    /* A dictionary read that throws partway leaves the next one as it was:
     * the next platform object handed as a dictionary is still read unheard,
     * and the page's own miss after it is heard. */
    miss_form(&f,&m,"var t=new DOMPoint(1,2);"
              "Object.defineProperty(t,'x',{get(){throw Error('x')}});"
              "var threw=false;try{DOMRect.fromRect(t);}catch(e){threw=e.message==='x';}"
              "assert(threw,'the getter\\'s error reaches the page');"
              "assert(DOMRect.fromRect(new DOMPoint(3,4)).x===3);"
              "assert(screen.noSuchK===undefined);",
              "Screen.noSuchK|","member miss: a dictionary read that throws changes nothing for the next");
    /* A Proxy's own lookup, flag or none, answers through its hook and is
     * never heard; what it forwards is heard as the same forward is for the
     * page's own read. A trap's Reflect.get reads the DOMPoint behind it as
     * its own receiver, so its misses of DOMRectInit's height and width are
     * heard. With no trap the forward keeps the Proxy as its receiver, which
     * no census names, so neither the page's own miss through it nor the
     * dictionary's is heard. That target, an object over DOMPoint's
     * prototype holding its own x and y (a DOMPoint's accessors refuse the
     * Proxy as their receiver), is a DOMPoint instance to the census, so
     * handed as a dictionary itself it is read unheard. */
    miss_form(&f,&m,"var trapped=new Proxy(new DOMPoint(5,6),{get(t,k){return Reflect.get(t,k);}});"
              "assert(DOMRect.fromRect(trapped).y===6);"
              "var o=Object.create(DOMPoint.prototype,{x:{value:7},y:{value:8}}),bare=new Proxy(o,{});"
              "assert(bare.noSuchP===undefined);"
              "assert(DOMRect.fromRect(bare).y===8);"
              "assert(DOMRect.fromRect(o).x===7);",
              "DOMPoint.height|DOMPoint.width|",
              "member miss: a Proxy's forward is heard as the page's own read through it is");
    /* The window itself, its location and its document handed as an event's
     * init are read unheard: the window's misses go unheard by the global
     * census as the others' do by the member census, and the page's own read
     * of the window after them is heard. (Another window's proxy is not
     * this: DEBTS.md books it.) */
    os64_dom_set_global_miss(f.binding,heard_miss,&m);
    miss_form(&f,&m,"new Event('x',window);new Event('x',location);new Event('x',document);"
              "assert(window.noSuchQ===undefined);",
              "noSuchQ|","member miss: the window, its location and its document handed as a dictionary");
    os64_dom_set_global_miss(f.binding,ignore_global,NULL);
    os64_dom_set_member_miss(f.binding,NULL,NULL);
    miss_form(&f,&m,"assert(screen.anotherMember===undefined);","","member miss: nobody asked, nothing is heard");
    os64_dom_set_global_miss(f.binding,NULL,NULL);
    fixture_free(&f);
    /* A classic window has no screen and no performance: the census is
     * made without the global census hearing it look. */
    os64_dom_options_t classic=os64_dom_default_options();classic.modern=false;
    f=fixture_new(&classic);
    if(!fixture_ready(&f)) return;
    MissFixture g={0};
    os64_dom_set_global_miss(f.binding,heard_miss,&g);
    os64_dom_set_member_miss(f.binding,heard_member,&m);
    check(g.heard==0,"member miss: making the census on a classic window is no global miss");
    if(g.heard) fprintf(stderr,"member miss: the global census heard '%s'\n",g.names);
    miss_form(&f,&m,"assert(navigator.noSuchMember===undefined);","Navigator.noSuchMember|",
              "member miss: a classic window's navigator");
    os64_dom_set_member_miss(f.binding,NULL,NULL);
    os64_dom_set_global_miss(f.binding,NULL,NULL);
    fixture_free(&f);
}
/* The instance mark leaves the language's prototypes alone, as the engine
 * names them (JS_IsLanguagePrototype): driven from every constructor on
 * window, an object made over a language prototype is heard for nothing
 * and one over a platform interface's is heard, unless one of the three
 * families keeps it out, some of each side pinned by name. The browser's
 * own scripts, running a stream and a body to their ends, leave no
 * instance line. */
static void dom_member_instance_cases(void)
{
    DomFixture f=fixture_new(NULL);
    if(!fixture_ready(&f)) return;
    os64_js_outcome_t outcome;
    JSContext *ctx=os64_js_context(f.runtime,OS64_JS_ABI_ID,&outcome);
    MissFixture m={0};
    os64_dom_set_global_miss(f.binding,ignore_global,NULL);
    os64_dom_set_member_miss(f.binding,heard_member,&m);
    static const char *const kLanguage[]={"Object","Function","Array","Promise","Map","TypeError","Uint8Array",
                                          "ArrayBuffer","Date","RegExp"};
    JSValue global=JS_GetGlobalObject(ctx);
    for(size_t i=0;i<sizeof(kLanguage)/sizeof(kLanguage[0]);i++){
        JSValue constructor=JS_GetPropertyStr(ctx,global,kLanguage[i]);
        JSValue proto=JS_GetPropertyStr(ctx,constructor,"prototype");
        if(!JS_IsLanguagePrototype(ctx,proto)) fprintf(stderr,"instances: %s.prototype is not the language's\n",kLanguage[i]);
        check(JS_IsLanguagePrototype(ctx,proto),"instances: the engine names the language's prototypes");
        JS_FreeValue(ctx,proto);
        JS_FreeValue(ctx,constructor);
    }
    JSValue constructor=JS_GetPropertyStr(ctx,global,"DOMPoint");
    JSValue point=JS_GetPropertyStr(ctx,constructor,"prototype");
    check(JS_IsObject(point)&&!JS_IsLanguagePrototype(ctx,point),
          "instances: a platform interface's prototype is not the language's");
    JS_FreeValue(ctx,point);
    JS_FreeValue(ctx,constructor);
    JSPropertyEnum *own=NULL;
    uint32_t count=0;
    check(JS_GetOwnPropertyNames(ctx,&own,&count,global,JS_GPN_STRING_MASK)==0,"instances: window's own names");
    unsigned language=0,platform=0,quiet_platform=0;
    /* Some by name, so a family wrongly kept out, or let in, is caught. */
    static const struct { const char *name; bool heard; } kPinned[]={
        {"DOMPoint",true},{"URL",true},{"CanvasRenderingContext2D",true},{"URLSearchParams",true},
        {"DOMException",true},{"HTMLCollection",false},{"CSSStyleDeclaration",false},
        {"HTMLParagraphElement",false},{"Event",false}};
    bool pinned_met[sizeof(kPinned)/sizeof(kPinned[0])]={0};
    for(uint32_t i=0;i<count;i++){
        JSPropertyDescriptor desc;
        if(JS_GetOwnProperty(ctx,&desc,global,own[i].atom)<=0) continue;
        JSValue value=(desc.flags&JS_PROP_GETSET)?JS_UNDEFINED:desc.value;
        JS_FreeValue(ctx,desc.getter);
        JS_FreeValue(ctx,desc.setter);
        JSValue proto=JS_IsConstructor(ctx,value)?JS_GetPropertyStr(ctx,value,"prototype"):JS_UNDEFINED;
        if(JS_IsObject(proto)){
            const char *name=JS_AtomToCString(ctx,own[i].atom);
            bool is_language=JS_IsLanguagePrototype(ctx,proto);
            char script[256];
            snprintf(script,sizeof(script),"Object.create(globalThis['%s'].prototype).noSuchInstance;",name);
            m=(MissFixture){0};
            os64_js_status_t ran=os64_js_run(f.runtime,script,strlen(script),"instances: a window constructor",&outcome);
            check(ran==OS64_JS_OK,"instances: an object over each window constructor's prototype");
            if(is_language){
                language++;
                if(m.heard) fprintf(stderr,"instances: the language's %s heard as '%s'\n",name,m.names);
                check(m.heard==0,"instances: an object over a language prototype is not heard");
            }
            else if(m.heard) platform++;
            else quiet_platform++;
            for(size_t p=0;p<sizeof(kPinned)/sizeof(kPinned[0]);p++){
                if(strcmp(name,kPinned[p].name)) continue;
                pinned_met[p]=true;
                if((m.heard!=0)!=kPinned[p].heard)
                    fprintf(stderr,"instances: %s heard %u, wanted %s\n",name,m.heard,kPinned[p].heard?"heard":"quiet");
                check((m.heard!=0)==kPinned[p].heard,"instances: a pinned interface heard or quiet as named");
            }
            JS_FreeCString(ctx,name);
        }
        JS_FreeValue(ctx,proto);
        JS_FreeValue(ctx,value);
    }
    JS_FreePropertyEnum(ctx,own,count);
    JS_FreeValue(ctx,global);
    for(size_t p=0;p<sizeof(kPinned)/sizeof(kPinned[0]);p++){
        if(!pinned_met[p]) fprintf(stderr,"instances: %s is not on window\n",kPinned[p].name);
        check(pinned_met[p],"instances: each pinned interface is on window");
    }
    if(language<20||platform<20||quiet_platform<20)
        fprintf(stderr,"instances: language %u, platform heard %u, platform not heard %u\n",language,platform,quiet_platform);
    check(language>=20&&platform>=20&&quiet_platform>=20,
          "instances: window's constructors fall on both sides, and the three families keep some out");
    /* The browser's own scripts and bodies, run to their ends. */
    m=(MissFixture){0};
    dom_script(&f,"globalThis.ends=[];"
        "new ReadableStream({start(c){c.enqueue('a');c.close()}})"
        ".pipeTo(new WritableStream({write(){}})).then(()=>ends.push('piped'));"
        "new Response('body').text().then(t=>ends.push(t));"
        "(async()=>{const r=new Response('read').body.getReader();while(!(await r.read()).done);ends.push('read')})();"
        "new Blob(['blob']).text().then(t=>ends.push(t));",
        "instances: a stream piped and bodies read to their ends");
    dom_script(&f,"if(ends.length!==4)throw new Error('ends: '+ends.join());","instances: every end reached");
    if(m.heard) fprintf(stderr,"instances: the browser's own scripts were heard: '%s'\n",m.names);
    check(m.heard==0,"instances: the browser's own scripts leave no instance line");
    os64_dom_set_member_miss(f.binding,NULL,NULL);
    os64_dom_set_global_miss(f.binding,NULL,NULL);
    fixture_free(&f);
}
/* Patch 0063: a page's question that finds a name missing is heard by the
 * ask hooks (`?`), never by the miss hooks, which hear the page's reads
 * (no mark), and a page's listing by the list hook (`list`), with every
 * answer the page gets asserted beside what was heard. The questions are
 * each asked of `O` and `nothere` in the template below. */
#define ASKS_QUESTIONS \
    "assert(!('nothere' in O),'in');assert(!Reflect.has(O,'nothere'),'Reflect.has');" \
    "assert(!O.hasOwnProperty('nothere'),'hasOwnProperty');assert(!Object.hasOwn(O,'nothere'),'hasOwn');" \
    "assert(Object.getOwnPropertyDescriptor(O,'nothere')===undefined,'descriptor');" \
    "assert(Reflect.getOwnPropertyDescriptor(O,'nothere')===undefined,'Reflect descriptor');" \
    "assert(!Object.prototype.propertyIsEnumerable.call(O,'nothere'),'propertyIsEnumerable');"
#define ASKS_LISTINGS \
    "assert(Array.isArray(Object.keys(O))&&Array.isArray(Object.values(O))&&Array.isArray(Object.entries(O)),'keys');" \
    "assert(Object.getOwnPropertyNames(O).length===Reflect.ownKeys(O).filter(k=>typeof k==='string').length,'names');" \
    "assert(typeof Object.getOwnPropertyDescriptors(O)==='object','descriptors');" \
    "for(const k in O){}assert(typeof {...O}==='object'&&typeof Object.assign({},O)==='object','copies');"
static void asks_form(DomFixture *f, MissFixture *m, const char *object, const char *body, const char *heard,
                      const char *what)
{
    char script[3072];
    snprintf(script,sizeof(script),"(function(O){%s})(%s);",body,object);
    miss_form(f,m,script,heard,what);
}
static void dom_census_asks_cases(void)
{
    /* An address, so a listing that reads every member of window reads
     * localStorage and document.cookie without the opaque origin's refusal. */
    os64_dom_options_t at=os64_dom_default_options();at.url="https://example.test/page";
    DomFixture f=fixture_new(&at);
    if(!fixture_ready(&f)) return;
    MissFixture m={0};
    /* Installed listing hook first: making the member census lists window
     * through the C API, which is libdom's listing and not a page's. */
    os64_dom_set_global_miss(f.binding,heard_miss,&m);
    os64_dom_set_member_listed(f.binding,heard_listed,&m);
    m=(MissFixture){0};
    os64_dom_set_member_miss(f.binding,heard_member,&m);
    check(m.heard==0,"census asks: making the member census is neither a question nor a listing");
    if(m.heard) fprintf(stderr,"census asks: heard '%s' while the census was made\n",m.names);
    /* The miss hooks hear reads alone: with no ask hook a question is heard
     * by nobody, while the read beside it is the miss hook's. */
    miss_form(&f,&m,"assert(!('nothere' in window)&&!navigator.hasOwnProperty('nothere')&&!Reflect.has(Navigator,'nothere'));"
              "assert(navigator.nothere===undefined);",
              "Navigator.nothere|","census asks: with no ask hook, a question is heard by nobody, a read by the miss hook");
    os64_dom_set_global_asked(f.binding,heard_asked,&m);
    os64_dom_set_member_asked(f.binding,heard_asked_member,&m);
    static const char *const windows[]={"window","self","globalThis","frames","parent","top"};
    for(size_t i=0;i<sizeof(windows)/sizeof(windows[0]);i++){
        char what[128];
        snprintf(what,sizeof(what),"census asks: each question about %s, heard as a global's",windows[i]);
        asks_form(&f,&m,windows[i],ASKS_QUESTIONS,
                  "?nothere|?nothere|?nothere|?nothere|?nothere|?nothere|?nothere|",what);
        snprintf(what,sizeof(what),"census asks: each listing of %s, heard as Window",windows[i]);
        asks_form(&f,&m,windows[i],ASKS_LISTINGS,
                  "list Window|list Window|list Window|list Window|list Window|list Window|list Window|"
                  "list Window|list Window|",what);
    }
    asks_form(&f,&m,"navigator",ASKS_QUESTIONS,
              "?Navigator.nothere|?Navigator.nothere|?Navigator.nothere|?Navigator.nothere|?Navigator.nothere|"
              "?Navigator.nothere|?Navigator.nothere|","census asks: each question about an instance");
    asks_form(&f,&m,"Navigator.prototype",ASKS_QUESTIONS,
              "?Navigator.nothere|?Navigator.nothere|?Navigator.nothere|?Navigator.nothere|?Navigator.nothere|"
              "?Navigator.nothere|?Navigator.nothere|","census asks: each question about a prototype");
    asks_form(&f,&m,"Navigator",ASKS_QUESTIONS,
              "?Navigator::nothere|?Navigator::nothere|?Navigator::nothere|?Navigator::nothere|?Navigator::nothere|"
              "?Navigator::nothere|?Navigator::nothere|","census asks: each question about a constructor");
    asks_form(&f,&m,"SVGCircleElement.prototype","assert(!('cx' in O)&&!O.hasOwnProperty('r')&&'isPointInFill' in O);",
              "?SVGCircleElement.cx|?SVGCircleElement.r|","census asks: a question about a name-only interface's prototype");
    asks_form(&f,&m,"navigator",ASKS_LISTINGS,
              "list Navigator|list Navigator|list Navigator|list Navigator|list Navigator|list Navigator|"
              "list Navigator|list Navigator|list Navigator|","census asks: each listing of an instance");
    /* An instance of a platform interface is asked about as its interface,
     * and its listing is not heard; an element's style is not asked about. */
    asks_form(&f,&m,"document.createElement('canvas').getContext('2d')",ASKS_QUESTIONS,
              "?CanvasRenderingContext2D.nothere|?CanvasRenderingContext2D.nothere|?CanvasRenderingContext2D.nothere|"
              "?CanvasRenderingContext2D.nothere|?CanvasRenderingContext2D.nothere|?CanvasRenderingContext2D.nothere|"
              "?CanvasRenderingContext2D.nothere|","census asks: each question about a platform interface's instance");
    asks_form(&f,&m,"new DOMPoint()",ASKS_LISTINGS,"","census asks: an instance's listing is not heard");
    asks_form(&f,&m,"document.body.style","assert(!('nothere' in O)&&!O.hasOwnProperty('nothere'));",
              "","census asks: a question about an element's style is not heard");
    asks_form(&f,&m,"Navigator.prototype","assert(Object.keys(O).includes('userAgent')===O.propertyIsEnumerable('userAgent'));",
              "list Navigator|","census asks: a prototype's listing");
    asks_form(&f,&m,"Navigator","assert(!Object.getOwnPropertyNames(O).includes('nothere'));",
              "list Navigator::|","census asks: a constructor's listing");
    /* Array.prototype is a fast array, which for-in walks by its count
     * without asking it for names: it is listed all the same. */
    asks_form(&f,&m,"Array.prototype","for(const k in O){}assert(Object.keys(O).length===0);",
              "list Array|list Array|","census asks: a fast array's for-in is a listing, as its keys are");
    miss_form(&f,&m,"assert(JSON.stringify(navigator)==='{}');",
              "Navigator.toJSON|list Navigator|","census asks: JSON.stringify reads toJSON, then lists");
    miss_form(&f,&m,"assert(navigator.nothere===undefined&&!('nothere' in navigator));"
              "assert(window.noSuchG===undefined&&!window.hasOwnProperty('noSuchG'));",
              "Navigator.nothere|?Navigator.nothere|noSuchG|?noSuchG|",
              "census asks: a name read and asked is heard as each, a read and a question");
    /* What is not heard, each answer asserted. */
    miss_form(&f,&m,"assert('userAgent' in navigator&&Reflect.has(window,'document')&&'Navigator' in window);"
              "assert(Object.hasOwn(window,'Navigator')&&typeof window.propertyIsEnumerable('Navigator')==='boolean');",
              "","census asks: a question answered yes is not heard");
    miss_form(&f,&m,"assert(!navigator.hasOwnProperty('userAgent')&&!Object.hasOwn(navigator,'userAgent'));"
              "assert(Object.getOwnPropertyDescriptor(navigator,'userAgent')===undefined);"
              "assert(!navigator.propertyIsEnumerable('userAgent')&&!Navigator.hasOwnProperty('toString'));"
              "assert(!window.hasOwnProperty('addEventListener')&&!Object.hasOwn(window,'toString'));",
              "","census asks: an own question about a name the chain has is not heard");
    miss_form(&f,&m,"assert(!(Symbol.iterator in navigator)&&!navigator.hasOwnProperty(Symbol.iterator));"
              "assert(!Reflect.has(window,Symbol('x'))&&Object.getOwnPropertyDescriptor(window,Symbol.iterator)===undefined);",
              "","census asks: a symbol is no name");
    miss_form(&f,&m,"assert(!(3 in navigator)&&!('3' in navigator)&&!window.hasOwnProperty(0)&&!(7 in window));",
              "","census asks: an index is no name");
    miss_form(&f,&m,"var o={a:1};assert(!('nothere' in o)&&!o.hasOwnProperty('nothere'));"
              "assert(Object.keys(o).length===1&&JSON.stringify(o)==='{\"a\":1}');",
              "","census asks: a page's own object is not heard");
    miss_form(&f,&m,"var c=Object.create(navigator);assert(!('nothere' in c)&&!c.hasOwnProperty('nothere'));"
              "assert(Object.keys(c).length===0);for(const k in c){}",
              "","census asks: an object whose chain passes through a watched one is not heard");
    miss_form(&f,&m,"assert(Object.getOwnPropertySymbols(window).length>=0&&Object.getOwnPropertySymbols(navigator).length===0);",
              "","census asks: getOwnPropertySymbols is no listing of names");
    /* A serialization libdom makes with the language's JSON for a page's
     * call lists as JSON.stringify does, the page's script beneath it. */
    miss_form(&f,&m,"assert(Response.json(navigator).status===200);",
              "Navigator.toJSON|list Navigator|","census asks: Response.json lists what it serializes, as the page's");
    /* A builtin run as a promise's reaction has no script beneath it and is
     * not heard, as libdom's own call is not; the read of `then` that
     * resolving with navigator makes is the script's. The second script
     * holds that the reaction ran, whichever script's end ran it. */
    miss_form(&f,&m,"var jobRan=0;Promise.resolve(navigator).then(Object.keys).then(function(k){jobRan=1+k.length;});",
              "Navigator.then|","census asks: a builtin given to a promise as its reaction is not heard");
    miss_form(&f,&m,"assert(jobRan===1,'the reaction ran: '+jobRan);",
              "","census asks: the reaction ran, and nothing was heard for it");
    /* A page's Proxy is the page's: asked about or listed, through to a
     * watched target with no trap, it is not heard, as a read through it
     * is not; and a chain a page's Proxy answers for is not heard either,
     * with none of its traps run by the census. */
    miss_form(&f,&m,"var p=new Proxy(navigator,{}),w=new Proxy(window,{});"
              "assert(!('nothere' in p)&&!p.hasOwnProperty('nothere')&&!Reflect.has(w,'nothere'));"
              "assert(Object.getOwnPropertyDescriptor(p,'nothere')===undefined&&p.nothere===undefined);"
              "assert(Object.keys(p).length===0&&Object.keys(w).length>0);",
              "","census asks: a page's Proxy over a watched object is not heard");
    miss_form(&f,&m,"var n={has:0,proto:0,own:0},old=Object.getPrototypeOf(navigator);"
              "var trap=new Proxy(old,{has(t,k){n.has++;return false},getPrototypeOf(t){n.proto++;return null},"
              "getOwnPropertyDescriptor(t,k){n.own++;return undefined}});"
              "Object.setPrototypeOf(navigator,trap);"
              "var a='nothere' in navigator,b=navigator.hasOwnProperty('nothere'),"
              "c=Object.getOwnPropertyDescriptor(navigator,'nothere');"
              "Object.setPrototypeOf(navigator,old);"
              "assert(a===false&&b===false&&c===undefined,'answers');"
              "assert(n.has===1&&n.proto===0&&n.own===0,JSON.stringify(n));",
              "","census asks: a chain a page's Proxy answers for is not heard, and none of its traps run");
    os64_dom_set_member_listed(f.binding,NULL,NULL);
    miss_form(&f,&m,"assert(Object.keys(navigator).length===0&&!('nothere' in navigator));",
              "?Navigator.nothere|","census asks: with no listing hook, a question is still heard and a listing not");
    os64_dom_set_member_asked(f.binding,NULL,NULL);
    miss_form(&f,&m,"assert(navigator.nothere===undefined&&!('nothere' in navigator)&&!('nothere' in window));",
              "Navigator.nothere|?nothere|",
              "census asks: with no member ask hook, a question about a watched object is heard by nobody");
    os64_dom_set_global_asked(f.binding,NULL,NULL);
    miss_form(&f,&m,"assert(!('nothere' in window)&&window.noSuchG===undefined);",
              "noSuchG|","census asks: with no global ask hook, a question about window is heard by nobody");
    os64_dom_set_global_asked(f.binding,heard_asked,&m);
    os64_dom_set_member_asked(f.binding,heard_asked_member,&m);
    os64_dom_set_member_miss(f.binding,NULL,NULL);
    os64_dom_set_member_listed(f.binding,heard_listed,&m);
    miss_form(&f,&m,"assert(Object.keys(navigator).length===0&&!('nothere' in navigator)&&Object.keys(window).length>0);",
              "list Window|","census asks: with no member census, window is still listed and navigator is no one's");
    os64_dom_set_global_miss(f.binding,NULL,NULL);
    miss_form(&f,&m,"assert(Object.keys(window).length>0&&!('nothere' in window)&&!Reflect.has(Navigator,'nothere'));",
              "","census asks: nothing is heard while the global census is off, its ask hooks set or not");
    os64_dom_set_member_listed(f.binding,NULL,NULL);
    os64_dom_set_global_asked(f.binding,NULL,NULL);
    os64_dom_set_member_asked(f.binding,NULL,NULL);
    fixture_free(&f);
}
/* The global's misses with the Window's named properties object in the
 * global's chain (window_names.inc), frames off (a binding with no origin)
 * and on (an origin-bearing one): a miss is heard as the global's, with its
 * name, however the page reads it (libjs patch 0064 hears a walk that
 * resumed at that object), a question is heard as a question, a name named
 * access answers is no miss, and a bare name nothing answers still throws. */
static const struct { const char *source, *heard, *what; } kNamedMissForms[] = {
    {"assert(window.noSuchGlobal===undefined);", "noSuchGlobal|", "window.x"},
    {"assert(window['noSuchGlobal']===undefined);", "noSuchGlobal|", "window['x']"},
    {"assert(globalThis.noSuchGlobal===undefined);", "noSuchGlobal|", "globalThis.x"},
    {"assert(window.noSuchGlobal?.('x')===undefined);", "noSuchGlobal|", "window.x?.()"},
    {"var r;try{noSuchGlobal}catch(e){r=e.name}assert(r==='ReferenceError');", "noSuchGlobal|",
     "a bare name, which still throws ReferenceError"},
    {"assert(typeof noSuchGlobal==='undefined');", "noSuchGlobal|", "typeof a bare name"},
    {"assert(!('noSuchGlobal' in window));", "?noSuchGlobal|", "'x' in window is a question"},
    {"document.body.insertAdjacentHTML('beforeend','<div id=namedHere></div>');"
     "const el=document.getElementById('namedHere');"
     "assert(window.namedHere===el&&window['namedHere']===el&&globalThis.namedHere===el&&namedHere===el);"
     "assert('namedHere' in window&&typeof namedHere==='object'&&window.namedHere?.nodeName==='DIV');el.remove();",
     "", "a name named access answers is no miss"},
};
static void named_miss_forms(const char *profile, DomFixture *f, os64_js_realm_t *realm, os64_dom_t *binding)
{
    MissFixture m={0};
    os64_dom_set_global_miss(binding,heard_miss,&m);
    os64_dom_set_global_asked(binding,heard_asked,&m);
    for(size_t i=0;i<sizeof(kNamedMissForms)/sizeof(kNamedMissForms[0]);i++){
        char what[160], script[1024];
        snprintf(what,sizeof(what),"global miss, named access %s: %s",profile,kNamedMissForms[i].what);
        snprintf(script,sizeof(script),"{function assert(x,m){if(!x)throw Error(m||'assertion')}%s}",kNamedMissForms[i].source);
        m=(MissFixture){0};
        if(f) dom_script(f,script,what); else realm_script(realm,script,what);
        if(strcmp(m.names,kNamedMissForms[i].heard))
            fprintf(stderr,"%s: heard '%s', wanted '%s'\n",what,m.names,kNamedMissForms[i].heard);
        check(!strcmp(m.names,kNamedMissForms[i].heard),what);
    }
    os64_dom_set_global_asked(binding,NULL,NULL);
    os64_dom_set_global_miss(binding,NULL,NULL);
}
static void dom_global_miss_named_cases(void)
{
    DomFixture f=fixture_new(NULL);
    if(fixture_ready(&f)){
        check(f.binding->binding_origin==NULL,"global miss, named access frames off: the binding has no origin");
        named_miss_forms("frames off",&f,NULL,f.binding);
    }
    fixture_free(&f);
    for(int policy=OS64_JS_TEARDOWN_FATAL;policy<=OS64_JS_TEARDOWN_RECLAIM;policy++){
        CeFixture ce;
        if(!authority_bindings_open(&ce,policy,0)){check(false,"global miss, named access frames on: fixture");ce_close(&ce);continue;}
        check(ce.bindings[0]->binding_origin!=NULL,"global miss, named access frames on: the binding has an origin");
        named_miss_forms("frames on",NULL,ce_realms[0],ce.bindings[0]);
        ce_close(&ce);
    }
}
static void dom_global_miss_cases(void)
{
    dom_global_miss_named_cases();
    DomFixture f=fixture_new(NULL);
    if(!fixture_ready(&f)) return;
    os64_js_outcome_t outcome;
    JSContext *ctx=os64_js_context(f.runtime,OS64_JS_ABI_ID,&outcome);
    MissFixture m={0};
    JS_SetGlobalMissHandler(ctx,heard_miss,&m);
    miss_form(&f,&m,"assert(typeof noSuchGlobal==='undefined');","noSuchGlobal|","global miss: typeof a bare name");
    miss_form(&f,&m,"assert(window.noSuchGlobal===undefined);","noSuchGlobal|","global miss: a property of window");
    miss_form(&f,&m,"assert(window['noSuchGlobal']===undefined&&globalThis.noSuchGlobal===undefined);","noSuchGlobal|noSuchGlobal|",
              "global miss: a computed property, and globalThis");
    miss_form(&f,&m,"assert(window.noSuchGlobal?.('x')===undefined);","noSuchGlobal|","global miss: an optional call");
    miss_form(&f,&m,"throws('ReferenceError',()=>noSuchGlobal);","noSuchGlobal|",
              "global miss: a bare name in a closure, which still throws");
    miss_form(&f,&m,"var r;try{noSuchGlobal}catch(e){r=e.name}assert(r==='ReferenceError');","noSuchGlobal|",
              "global miss: a bare name at top level, which still throws");
    miss_form(&f,&m,"(function(){assert(typeof noSuchGlobal==='undefined')})();",
              "noSuchGlobal|","global miss: typeof inside a function");
    miss_form(&f,&m,"assert(window[Symbol.iterator]===undefined&&window[7]===undefined);","",
              "global miss: a symbol or an index is no name");
    miss_form(&f,&m,"assert(typeof document==='object'&&window.document===document);"
              "var mine=1;assert(window.mine===1);let scoped=2;assert(scoped===2);","",
              "global miss: what is found is not heard");
    miss_form(&f,&m,"assert(!('noSuchGlobal' in window)&&!window.hasOwnProperty('noSuchGlobal'));"
              "assert(Object.getOwnPropertyDescriptor(window,'noSuchGlobal')===undefined);","",
              "global miss: in, hasOwnProperty and a descriptor are feature tests, not lookups");
    JS_SetGlobalMissHandler(ctx,NULL,NULL);
    miss_form(&f,&m,"assert(typeof noSuchGlobal==='undefined');","","global miss: nobody asked, nothing is heard");
    dom_script(&f,GEOMETRY_ASSERT
        "function msg(f){try{f()}catch(e){return e.message}return 'none'}"
        "var o={ok:function(){return 1},n:5},plain=5,k='bogus';"
        "assert(msg(()=>o.bogus())===\"'bogus' is not a function\",msg(()=>o.bogus()));"
        "assert(msg(()=>document.bogusMethod(1))===\"'bogusMethod' is not a function\");"
        "assert(msg(()=>o.n())===\"'n' is not a function\");"
        "assert(msg(()=>o.bogus(o.ok()))==='not a function','a call in the arguments proves nothing');"
        "assert(msg(()=>o.bogus(o.n,'x',7))===\"'bogus' is not a function\",'straight-line arguments');"
        "assert(msg(()=>plain())==='not a function');"
        /* Quinn's three (#239): a skipped optional call, a failing argument,
         * an abandoned call; none may lend its name to another call. */
        "assert(msg(()=>{o.optional?.();plain()})==='not a function','skipped optional call');"
        "assert(msg(()=>o.bogus(plain()))==='not a function','the argument failed, not bogus');"
        "assert(msg(()=>{try{o.abandoned((function(){throw 1})())}catch(_){};plain()})==='not a function');"
        "assert(msg(()=>{try{o.abandoned((function(){throw 1})())}catch(_){};o[k]()})==='not a function',"
        "'a computed callee is not a fetched one');"
        "assert(msg(()=>{o.optional?.();o.second()})===\"'second' is not a function\");"
        /* Quinn's round two (#239): a skipped optional call's slot refilled
         * by another callee holding the same undefined. */
        "var base=null;assert(msg(()=>{o.optional?.();(base?.inner)()})==='not a function','optional chain');"
        "assert(msg(new Function('o',\"o.optional?.();with({inner:undefined}){inner()}\").bind(null,o))==='not a function','with');"
        "class C{get #inner(){return undefined}run(){o.optional?.();this.#inner()}}"
        "assert(msg(()=>new C().run())==='not a function','a private getter');"
        /* Quinn's round three (#239): an update's fetch, consumed, its slot
         * refilled by a straight-line super or private call. */
        "class Pa{} class Ch extends Pa{run(){o.counter++;super.missing()}}"
        "assert(msg(()=>new Ch().run())==='not a function','an increment then super');"
        "class D{#missing;run(){o.other++;this.#missing()}}"
        "assert(msg(()=>new D().run())==='not a function','an increment then a private field');"
        "assert(msg(()=>{o.k2+=1;o.named()})===\"'named' is not a function\",'an update then a real fetch');"
        "assert(o.ok()===1);",
        "not-a-function names the method of the call that failed, or nothing");
    fixture_free(&f);
}

/* THE WHOLE RUN IN PARTS. Every case family of the whole run sits in one
 * `if(dom_part("name")){...}` block, so the whole run can also be run a part
 * at a time, each in a process of its own (tools/test_dom_host_parallel.py),
 * and come to the same checks: --part NAME runs one part, --part A,B,... the
 * parts named, in the whole run's order, in one process, and --parts names
 * them all, running nothing. tools/test_dom_host_families.py fails a family
 * of the whole run that is in no part or in two. */
static const char *dom_part_only;
static bool dom_part_listing;
static unsigned dom_part_hits;
static bool dom_part_named(const char *name)
{
    size_t length=strlen(name);
    for(const char *at=dom_part_only;at;at=strchr(at,',')?strchr(at,',')+1:NULL)
        if(!strncmp(at,name,length)&&(at[length]==','||!at[length]))return true;
    return false;
}
static bool dom_part(const char *name)
{
    if(dom_part_listing){puts(name);return false;}
    if(dom_part_only&&!dom_part_named(name))return false;
    dom_part_hits++;
    return true;
}

int main(int argc, char **argv)
{
    if(argc==2&&!strcmp(argv[1],"--core")){dom_identity_cases();dom_control_cases();dom_clone_control_cases();dom_clone_character_data_cases();dom_refusal_cases();dom_budget_cases();printf("DOM core probe: %u checks, %u failed\n",checks,failures);return failures?1:0;}
    if(argc==2&&!strcmp(argv[1],"--canvas")){dom_image_data_cases();dom_canvas_cases();dom_canvas_image_cases();dom_turn_check_cases();dom_canvas_paint_cases();dom_canvas_refusals();printf("DOM canvas probe: %u checks, %u failed\n",checks,failures);return failures?1:0;}
    if(argc==2&&!strcmp(argv[1],"--shapes")){dom_shapes_cases();printf("DOM shapes probe: %u checks, %u failed\n",checks,failures);return failures?1:0;}
    if(argc==2&&!strcmp(argv[1],"--reclaim")){dom_reclaim_cases();printf("DOM reclaim probe: %u checks, %u failed\n",checks,failures);return failures?1:0;}
    if(argc==2&&!strcmp(argv[1],"--clone")){dom_clone_control_cases();dom_clone_native_cases();dom_clone_state_cap_cases();dom_clone_character_data_cases();dom_clone_allocation_cases();printf("DOM clone probe: %u checks, %u failed\n",checks,failures);return failures?1:0;}
    if(argc==2&&!strcmp(argv[1],"--implementation")){dom_implementation_cases();implementation_allocation_cases();printf("DOM implementation probe: %u checks, %u failed\n",checks,failures);return failures?1:0;}
    if(argc==2&&!strcmp(argv[1],"--attributes")){dom_attributes_cases();attributes_allocation_cases();implementation_jquery_cases();printf("DOM attributes probe: %u checks, %u failed\n",checks,failures);return failures?1:0;}
    if(argc==2&&!strcmp(argv[1],"--fetch")){dom_fetch_cases();printf("DOM fetch probe: %u checks, %u failed\n",checks,failures);return failures?1:0;}
    if(argc==2&&!strcmp(argv[1],"--window-reads")){dom_window_read_timing();return failures?1:0;}
    if(argc==2&&!strcmp(argv[1],"--classic")){dom_classic_cases();dom_classic_statics_sweep();printf("DOM classic probe: %u checks, %u failed\n",checks,failures);return failures?1:0;}
    if(argc==2&&!strcmp(argv[1],"--window")){dom_window_cases();printf("DOM window probe: %u checks, %u failed\n",checks,failures);return failures?1:0;}
    if(argc==2&&!strcmp(argv[1],"--report")){dom_report_cases();dom_report_sweep_cases();printf("DOM report probe: %u checks, %u failed\n",checks,failures);return failures?1:0;}
    if(argc==2&&!strcmp(argv[1],"--leaving")){dom_leaving_cases();printf("DOM leaving probe: %u checks, %u failed\n",checks,failures);return failures?1:0;}
    if(argc==2&&!strcmp(argv[1],"--document")){dom_document_cases();printf("DOM document probe: %u checks, %u failed\n",checks,failures);return failures?1:0;}
    if(argc==2&&!strcmp(argv[1],"--ranges")){dom_range_cases();printf("DOM ranges probe: %u checks, %u failed\n",checks,failures);return failures?1:0;}
    if(argc==2&&!strcmp(argv[1],"--window-open")){dom_window_open_cases();dom_window_open_sweep_cases();printf("DOM window.open probe: %u checks, %u failed\n",checks,failures);return failures?1:0;}
    if(argc==2&&!strcmp(argv[1],"--script-inside")){dom_script_inside_cases();printf("DOM script inside probe: %u checks, %u failed\n",checks,failures);return failures?1:0;}
    if(argc==2&&!strcmp(argv[1],"--sheet-rules")){dom_sheet_rules_cases();dom_sheet_rules_sweeps();printf("DOM sheet rules probe: %u checks, %u failed\n",checks,failures);return failures?1:0;}
    if(argc==2&&!strcmp(argv[1],"--shadow")){dom_shadow_cases();printf("DOM shadow probe: %u checks, %u failed\n",checks,failures);return failures?1:0;}
    if(argc==2&&!strcmp(argv[1],"--classic-methods")){dom_classic_method_cases();printf("DOM classic methods probe: %u checks, %u failed\n",checks,failures);return failures?1:0;}
    if(argc==2&&!strcmp(argv[1],"--animation")){dom_animation_cases();printf("DOM animation probe: %u checks, %u failed\n",checks,failures);return failures?1:0;}
    if(argc==2&&!strcmp(argv[1],"--web-animations")){dom_webanimation_cases();printf("DOM web animations probe: %u checks, %u failed\n",checks,failures);return failures?1:0;}
    if(argc==2&&!strcmp(argv[1],"--transition-names")){dom_transition_names_cases();printf("DOM transition names probe: %u checks, %u failed\n",checks,failures);return failures?1:0;}
    if(argc==2&&!strcmp(argv[1],"--scroll")){dom_geometry_cases();dom_element_scroll_cases();dom_view_cases();printf("DOM scroll probe: %u checks, %u failed\n",checks,failures);return failures?1:0;}
    if(argc==2&&!strcmp(argv[1],"--intersection")){dom_intersection_cases();printf("DOM intersection probe: %u checks, %u failed\n",checks,failures);return failures?1:0;}
    if(argc==2&&!strcmp(argv[1],"--resize")){dom_resize_cases();printf("DOM resize probe: %u checks, %u failed\n",checks,failures);return failures?1:0;}
    if(argc==2&&!strcmp(argv[1],"--inner-text")){dom_inner_text_cases();printf("DOM inner text probe: %u checks, %u failed\n",checks,failures);return failures?1:0;}
    if(argc==2&&!strcmp(argv[1],"--blob")){dom_blob_cases();printf("DOM blob probe: %u checks, %u failed\n",checks,failures);return failures?1:0;}
    if(argc==2&&!strcmp(argv[1],"--file-reader")){dom_file_reader_cases();printf("DOM file reader probe: %u checks, %u failed\n",checks,failures);return failures?1:0;}
    if(argc==2&&!strcmp(argv[1],"--worker")){dom_worker_cases();dom_worker_link_cases();dom_worker_port_cases();dom_worker_chrome_cases();dom_worker_secure_cases();dom_worker_fetch_cases();printf("DOM worker probe: %u checks, %u failed\n",checks,failures);return failures?1:0;}
    if (argc == 2 && !strcmp(argv[1], "--web-audio")) {
        dom_audio_buffer_cases();
        printf("DOM Web Audio probe: %u checks, %u failed\n", checks, failures);
        return failures ? 1 : 0;
    }
    if(argc==2&&!strcmp(argv[1],"--media")){dom_media_cases();printf("DOM media probe: %u checks, %u failed\n",checks,failures);return failures?1:0;}    if(argc==2&&!strcmp(argv[1],"--mse")){dom_mse_cases();dom_mse_frame_cases();printf("DOM MSE probe: %u checks, %u failed\n",checks,failures);return failures?1:0;}    if(argc==2&&!strcmp(argv[1],"--fullscreen")){dom_fullscreen_cases();dom_fullscreen_host_cases();dom_fullscreen_frame_cases();printf("DOM fullscreen probe: %u checks, %u failed\n",checks,failures);return failures?1:0;}    if(argc==2&&!strcmp(argv[1],"--own-realm")){dom_own_realm_cases();printf("DOM own-realm probe: %u checks, %u failed\n",checks,failures);return failures?1:0;}    if(argc==2&&!strcmp(argv[1],"--walker")){dom_walker_cases();printf("DOM walker probe: %u checks, %u failed\n",checks,failures);return failures?1:0;}
    if(argc==2&&!strcmp(argv[1],"--performance")){dom_performance_cases();dom_performance_observer_cases();printf("DOM performance probe: %u checks, %u failed\n",checks,failures);return failures?1:0;}
    if(argc==2&&!strcmp(argv[1],"--p2b")){dom_p2b_cases();dom_p2b_sweep_cases();printf("DOM P2b probe: %u checks, %u failed\n",checks,failures);return failures?1:0;}
    if(argc==2&&!strcmp(argv[1],"--key-clone")){dom_key_clone_cases();dom_key_clone_sweep_cases();printf("DOM key clone probe: %u checks, %u failed\n",checks,failures);return failures?1:0;}
    if(argc==2&&!strcmp(argv[1],"--clone-pack")){dom_clone_pack_cases();dom_clone_pack_sweep_cases();printf("DOM clone pack probe: %u checks, %u failed\n",checks,failures);return failures?1:0;}
    if(argc==2&&!strcmp(argv[1],"--name-only")){dom_name_only_cases();dom_member_miss_cases();dom_census_asks_cases();printf("DOM name-only probe: %u checks, %u failed\n",checks,failures);return failures?1:0;}
    if(argc==2&&!strcmp(argv[1],"--gpu")){dom_gpu_cases();printf("DOM gpu probe: %u checks, %u failed\n",checks,failures);return failures?1:0;}
    if(argc==2&&!strcmp(argv[1],"--document-all")){dom_all_cases(true);dom_all_cases(false);dom_all_cost(true);dom_all_cost(false);printf("DOM document.all probe: %u checks, %u failed\n",checks,failures);return failures?1:0;}
    if(argc==2&&!strcmp(argv[1],"--members")){dom_members_cases();printf("DOM members probe: %u checks, %u failed\n",checks,failures);return failures?1:0;}
    if(argc==2&&!strcmp(argv[1],"--observer")){dom_observer_cases();printf("DOM observer probe: %u checks, %u failed\n",checks,failures);return failures?1:0;}
    if(argc==2&&!strcmp(argv[1],"--script-elsewhere")){dom_script_elsewhere_cases();printf("DOM script elsewhere probe: %u checks, %u failed\n",checks,failures);return failures?1:0;}
    if(argc==2&&!strcmp(argv[1],"--custom")){dom_custom_cases();printf("DOM custom probe: %u checks, %u failed\n",checks,failures);return failures?1:0;}
    if(argc==2&&!strcmp(argv[1],"--events")){dom_event_cases();printf("DOM events probe: %u checks, %u failed\n",checks,failures);return failures?1:0;}
    if(argc==2&&!strcmp(argv[1],"--modern")){dom_modern_cases();dom_storage_cases();dom_base64_cases();dom_encoding_cases();dom_image_data_cases();dom_canvas_cases();dom_canvas_image_cases();dom_turn_check_cases();dom_canvas_paint_cases();dom_canvas_refusals();dom_screen_cases();dom_performance_cases();dom_performance_observer_cases();dom_url_cases();dom_storage_engine_cases();dom_fetch_cases();printf("DOM modern probe: %u checks, %u failed\n",checks,failures);return failures?1:0;}
    if(argc==2&&!strcmp(argv[1],"--storage-quota")){dom_storage_quota_cases();printf("DOM storage quota: %u checks, %u failed\n",checks,failures);return failures?1:0;}
    if(argc==2&&!strcmp(argv[1],"--hover")){dom_hover_cases();printf("DOM hover: %u checks, %u failed\n",checks,failures);return failures?1:0;}
    if(argc==2&&!strcmp(argv[1],"--pointer")){dom_pointer_cases();printf("DOM pointer: %u checks, %u failed\n",checks,failures);return failures?1:0;}
    if(argc==2&&!strcmp(argv[1],"--focus")){dom_focus_cases();printf("DOM focus: %u checks, %u failed\n",checks,failures);return failures?1:0;}
    if(argc==2&&!strcmp(argv[1],"--cluster-failures")){dom_cluster_failure_cases();printf("DOM cluster failures: %u checks, %u failed\n",checks,failures);return failures?1:0;}
    if(argc==2&&!strcmp(argv[1],"--realms")){dom_realm_cases();dom_cluster_cases();dom_cluster_cap_cases();printf("DOM realm routing: %u checks, %u failed\n",checks,failures);return failures?1:0;}
    if(argc==2&&!strcmp(argv[1],"--provider-retirement")){dom_provider_retirement_cases();printf("DOM provider retirement: %u checks, %u failed\n",checks,failures);return failures?1:0;}
    if(argc==2&&!strcmp(argv[1],"--realm-retirement")){dom_retirement_cases();dom_provider_retirement_cases();printf("DOM retirement queues: %u checks, %u failed\n",checks,failures);return failures?1:0;}
    if(argc==2&&!strcmp(argv[1],"--transport-retirement")){dom_transport_retirement_cases();printf("DOM transport retirement: %u checks, %u failed\n",checks,failures);return failures?1:0;}
    if(argc==2&&!strcmp(argv[1],"--visitor-retirement")){dom_visitor_retirement_cases();printf("DOM visitor retirement: %u checks, %u failed\n",checks,failures);return failures?1:0;}
    if(argc==2&&!strcmp(argv[1],"--importmap")){dom_import_map_cases();dom_import_map_sweep_cases();printf("DOM import maps: %u checks, %u failed\n",checks,failures);return failures?1:0;}
    if(argc==2&&!strcmp(argv[1],"--animation-routing")){dom_animation_routing_cases();printf("DOM animation routing: %u checks, %u failed\n",checks,failures);return failures?1:0;}
    if(argc==2&&!strcmp(argv[1],"--animation-retirement")){dom_animation_retirement_cases();printf("DOM animation retirement: %u checks, %u failed\n",checks,failures);return failures?1:0;}
    if(argc==2&&!strcmp(argv[1],"--retention")){dom_recovery_host_cases();dom_retention_cases();printf("DOM retention: %u checks, %u failed\n",checks,failures);return failures?1:0;}
    if(argc==2&&!strcmp(argv[1],"--recovery")){dom_recovery_cases();printf("DOM recovery: %u checks, %u failed\n",checks,failures);return failures?1:0;}
    if(argc==2&&!strcmp(argv[1],"--stream-continuations")){dom_stream_continuation_cases();dom_stream_conversion_observation_cases();dom_stream_retained_error_cases();printf("DOM stream continuations: %u checks, %u failed\n",checks,failures);return failures?1:0;}
    if(argc==2&&!strcmp(argv[1],"--stream-callback-settings")){dom_stream_callback_settings_cases();dom_stream_callback_failure_cases(-1,-1);printf("DOM stream callback settings: %u checks, %u failed\n",checks,failures);return failures?1:0;}
    if(argc==2&&!strcmp(argv[1],"--synchronous-settings")){dom_synchronous_settings_cases();dom_synchronous_failure_cases();printf("DOM synchronous settings: %u checks, %u failed\n",checks,failures);return failures?1:0;}
    if(argc==2&&!strcmp(argv[1],"--neutral-promise-settings")){dom_neutral_promise_cases();printf("DOM neutral Promise: %u checks, %u failed\n",checks,failures);return failures?1:0;}
    if(argc==2&&!strcmp(argv[1],"--import-settings")){dom_import_settings_cases();printf("DOM import settings: %u checks, %u failed\n",checks,failures);return failures?1:0;}
    if(argc==2&&!strcmp(argv[1],"--window-identity")){dom_window_identity_cases();printf("DOM Window identity: %u checks, %u failed\n",checks,failures);return failures?1:0;}
    if(argc==2&&!strcmp(argv[1],"--window-names")){dom_window_names_cases();printf("DOM Window names: %u checks, %u failed\n",checks,failures);return failures?1:0;}
    if(argc==2&&!strcmp(argv[1],"--window-name")){dom_window_name_cases();printf("DOM Window.name: %u checks, %u failed\n",checks,failures);return failures?1:0;}
    if(argc==2&&!strcmp(argv[1],"--made-write")){dom_made_write_cases();printf("DOM made write: %u checks, %u failed\n",checks,failures);return failures?1:0;}
    if(argc==2&&!strcmp(argv[1],"--frame-write")){dom_frame_write_cases();printf("DOM frame write: %u checks, %u failed\n",checks,failures);return failures?1:0;}
    if(argc==2&&!strcmp(argv[1],"--frame-message")){dom_frame_message_cases();dom_port_transfer_cases();printf("DOM frame messages: %u checks, %u failed\n",checks,failures);return failures?1:0;}
    if(argc==2&&!strcmp(argv[1],"--window-proxy")){dom_window_proxy_cases();window_proxy_allocation_cases();printf("DOM WindowProxy: %u checks, %u failed\n",checks,failures);return failures?1:0;}
    if(argc==2&&!strcmp(argv[1],"--location-exotic")){dom_location_exotic_cases();printf("DOM Location exotic: %u checks, %u failed\n",checks,failures);return failures?1:0;}
    if(argc==2&&!strcmp(argv[1],"--location-context")){dom_location_context_cases();printf("DOM Location context: %u checks, %u failed\n",checks,failures);return failures?1:0;}
    if(argc==2&&!strcmp(argv[1],"--navigation-authority")){dom_navigation_authority_cases();printf("DOM navigation authority: %u checks, %u failed\n",checks,failures);return failures?1:0;}
    if(argc==2&&!strcmp(argv[1],"--browsing-context")){dom_browsing_context_cases();printf("DOM browsing contexts: %u checks, %u failed\n",checks,failures);return failures?1:0;}
    if(argc==2&&!strcmp(argv[1],"--frames-door")){dom_frames_door_cases(check,dom_settled,dom_cut,dom_cut_end);dom_frames_refusal_cases();printf("DOM frames door: %u checks, %u failed\n",checks,failures);return failures?1:0;}
    if(argc==2&&(!strcmp(argv[1],"--c3-lifetimes")||!strcmp(argv[1],"--c3-lifetimes-controls"))){lifetime_controls=!strcmp(argv[1],"--c3-lifetimes-controls");dom_lifetime_cases();printf("DOM C3 lifetimes: %u checks, %u failed\n",checks,failures);return failures?1:0;}
    if(argc==2&&!strcmp(argv[1],"--window-authority")){dom_window_authority_cases();printf("DOM Window authority: %u checks, %u failed\n",checks,failures);return failures?1:0;}
    if(argc==2&&!strcmp(argv[1],"--binding-authority")){dom_binding_authority_cases();printf("DOM binding authority: %u checks, %u failed\n",checks,failures);return failures?1:0;}
    if(argc==2&&!strcmp(argv[1],"--browser-jobs")){dom_browser_jobs_cases();dom_browser_jobs_budget_case();dom_browser_jobs_clock_case();dom_style_work_case();dom_finalization_settings_cases();printf("DOM browser jobs: %u checks, %u failed\n",checks,failures);return failures?1:0;}
    if(argc==2&&!strcmp(argv[1],"--finalization-settings")){dom_finalization_settings_cases();printf("DOM finalization settings: %u checks, %u failed\n",checks,failures);return failures?1:0;}
    if(argc==2&&!strcmp(argv[1],"--promise-settings")){dom_promise_settings_cases();printf("DOM Promise settings: %u checks, %u failed\n",checks,failures);return failures?1:0;}
    if(argc==2&&!strcmp(argv[1],"--custom-settings")){dom_custom_settings_cases();printf("DOM custom settings: %u checks, %u failed\n",checks,failures);return failures?1:0;}
    if(argc==2&&!strcmp(argv[1],"--observer-settings")){dom_observer_settings_cases();printf("DOM observer settings: %u checks, %u failed\n",checks,failures);return failures?1:0;}
    if(argc==2&&!strcmp(argv[1],"--recovery-host")){dom_recovery_host_cases();printf("DOM recovery host: %u checks, %u failed\n",checks,failures);return failures?1:0;}
    if(argc==2&&!strcmp(argv[1],"--handler-settings")){dom_handler_settings_cases();printf("DOM handler settings: %u checks, %u failed\n",checks,failures);return failures?1:0;}
    if(argc==2&&!strcmp(argv[1],"--scheduled-settings")){dom_scheduled_settings_cases();printf("DOM scheduled settings: %u checks, %u failed\n",checks,failures);return failures?1:0;}
    if(argc==2&&!strcmp(argv[1],"--listener-settings")){dom_listener_settings_cases();printf("DOM listener settings: %u checks, %u failed\n",checks,failures);return failures?1:0;}
    if(argc==2&&!strcmp(argv[1],"--timer-settings")){dom_timer_settings_cases();printf("DOM timer settings: %u checks, %u failed\n",checks,failures);return failures?1:0;}
    if(argc==2&&!strcmp(argv[1],"--callback-reports")){dom_callback_report_cases();printf("DOM callback reports: %u checks, %u failed\n",checks,failures);return failures?1:0;}
    if(argc==2&&!strcmp(argv[1],"--report-retirement")){dom_report_retirement_cases();printf("DOM report retirement: %u checks, %u failed\n",checks,failures);return failures?1:0;}
    if(argc==2&&!strcmp(argv[1],"--departure")){dom_departure_cases();printf("DOM departure: %u checks, %u failed\n",checks,failures);return failures?1:0;}
    if(argc==2&&!strcmp(argv[1],"--stream-realms")){dom_stream_realm_cases();printf("DOM stream realms: %u checks, %u failed\n",checks,failures);return failures?1:0;}
    if(argc==2&&!strcmp(argv[1],"--child-install")){dom_child_install_cases();printf("DOM child installation: %u checks, %u failed\n",checks,failures);return failures?1:0;}
    if(argc==2&&!strcmp(argv[1],"--child-install-sweeps")){dom_child_install_sweeps(false,-1,-1);printf("DOM child installation sweeps: %u checks, %u failed\n",checks,failures);return failures?1:0;}
    if(argc==2&&!strcmp(argv[1],"--child-install-engine")){dom_child_install_engine_cases();dom_child_install_budget_cases();printf("DOM child installation engine: %u checks, %u failed\n",checks,failures);return failures?1:0;}
    if(argc==2&&!strcmp(argv[1],"--frame-birth")){dom_frame_birth_cases();dom_frame_birth_cost();dom_frame_birth_engine_sweep();printf("DOM frame birth: %u checks, %u failed\n",checks,failures);return failures?1:0;}
    /* The cases and the sweep without the cost: the birth mutants' probe. */
    if(argc==2&&!strcmp(argv[1],"--frame-birth-cases")){dom_frame_birth_cases();dom_frame_birth_engine_sweep();printf("DOM frame birth: %u checks, %u failed\n",checks,failures);return failures?1:0;}
    if(argc==2&&!strcmp(argv[1],"--child-install-nested-sweeps")){dom_child_install_sweeps(true,-1,-1);printf("DOM nested child installation sweeps: %u checks, %u failed\n",checks,failures);return failures?1:0;}
    /* The whole run's "retirement" part under a flag of its own, so a
     * mutant harness can name it as one whole command. */
    if(argc==2&&!strcmp(argv[1],"--retirement")){dom_retirement_cases();dom_provider_retirement_cases();printf("DOM retirement: %u checks, %u failed\n",checks,failures);return failures?1:0;}
    if(argc==3&&!strcmp(argv[1],"--part")){dom_part_only=argv[2];}
    if(argc==2&&!strcmp(argv[1],"--parts")){dom_part_listing=true;}
    bool mutation_mode=argc==2&&!strcmp(argv[1],"--mutants");
    if(dom_part("realms")){dom_realm_cases();dom_cluster_cases();dom_cluster_cap_cases();}
    if(dom_part("retirement")){dom_retirement_cases();dom_provider_retirement_cases();}
    if(dom_part("transport-retirement")){dom_transport_retirement_cases();}
    if(dom_part("visitor-retirement")){dom_visitor_retirement_cases();}
    if(dom_part("report-retirement")){dom_report_retirement_cases();}
    if(dom_part("callback-reports")){dom_callback_report_cases();}
    if(dom_part("timer-settings")){dom_timer_settings_cases();}
    if(dom_part("listener-settings")){dom_listener_settings_cases();}
    if(dom_part("scheduled-settings")){dom_scheduled_settings_cases();}
    if(dom_part("handler-settings")){dom_handler_settings_cases();}
    if(dom_part("observer-settings")){dom_observer_settings_cases();}
    if(dom_part("custom-settings")){dom_custom_settings_cases();}
    if(dom_part("promise-settings")){dom_promise_settings_cases();}
    if(dom_part("browser-jobs")){dom_finalization_settings_cases(); dom_browser_jobs_cases();dom_browser_jobs_budget_case();dom_browser_jobs_clock_case();dom_style_work_case();}
    if(dom_part("binding-authority")){dom_binding_authority_cases();}
    if(dom_part("window-authority")){dom_window_authority_cases();}
    if(dom_part("browsing-context")){dom_browsing_context_cases();}
    if(dom_part("navigation-authority")){dom_navigation_authority_cases();}
    if(dom_part("frames-door")){dom_frames_door_cases(check,dom_settled,dom_cut,dom_cut_end);dom_frames_refusal_cases();}
    if(dom_part("window-proxy")){dom_window_proxy_cases();window_proxy_allocation_cases();}
    if(dom_part("window-identity")){dom_window_identity_cases();}
    if(dom_part("window-names")){dom_window_names_cases();}
    if(dom_part("window-name")){dom_window_name_cases();}
    if(dom_part("frame-message")){dom_frame_message_cases();dom_port_transfer_cases();}
    if(dom_part("storage-events")){dom_storage_events_cases();}
    if(dom_part("made-document-write")){dom_made_write_cases();}
    if(dom_part("location-exotic")){dom_location_exotic_cases();}
    if(dom_part("location-context")){dom_location_context_cases();}
    if(dom_part("cluster-failures")){dom_cluster_failure_cases();}
    if(dom_part("storage-quota")){dom_storage_quota_cases();}
    if(dom_part("implementation-jquery")){implementation_jquery_cases();}
    if(dom_part("c3-lifetimes")){dom_lifetime_cases();}
    if(dom_part("import-settings")){dom_import_settings_cases();}
    if(dom_part("neutral-promise")){dom_neutral_promise_cases();}
    if(dom_part("stream-callback-settings")){dom_stream_callback_settings_cases();}
    if(dom_part("stream-callback-failures-fatal-construct")){dom_stream_callback_failure_cases(OS64_JS_TEARDOWN_FATAL,0);}
    if(dom_part("stream-callback-failures-fatal-write")){dom_stream_callback_failure_cases(OS64_JS_TEARDOWN_FATAL,1);}
    if(dom_part("stream-callback-failures-fatal-abort")){dom_stream_callback_failure_cases(OS64_JS_TEARDOWN_FATAL,2);}
    if(dom_part("stream-callback-failures-reclaim-construct")){dom_stream_callback_failure_cases(OS64_JS_TEARDOWN_RECLAIM,0);}
    if(dom_part("stream-callback-failures-reclaim-write")){dom_stream_callback_failure_cases(OS64_JS_TEARDOWN_RECLAIM,1);}
    if(dom_part("stream-callback-failures-reclaim-abort")){dom_stream_callback_failure_cases(OS64_JS_TEARDOWN_RECLAIM,2);}
    if(dom_part("stream-continuations")){dom_stream_continuation_cases();dom_stream_conversion_observation_cases();dom_stream_retained_error_cases();}
    if(dom_part("synchronous-settings")){dom_synchronous_settings_cases();dom_synchronous_failure_cases();}
    if(dom_part("animation-retirement")){dom_animation_retirement_cases();}
    if(dom_part("animation-routing")){dom_animation_routing_cases();}
    if(dom_part("departure")){dom_departure_cases();}
    if(dom_part("recovery")){dom_recovery_cases();}
    if(dom_part("recovery-host")){dom_recovery_host_cases();}
    if(dom_part("retention")){dom_retention_cases();}
    if(dom_part("stream-realms")){dom_stream_realm_cases();}
    if(dom_part("child-install")){dom_child_install_cases();}
    if(dom_part("child-install-sweeps-fatal-classic")){dom_child_install_sweeps(false,OS64_JS_TEARDOWN_FATAL,0);}
    if(dom_part("child-install-sweeps-fatal-modern")){dom_child_install_sweeps(false,OS64_JS_TEARDOWN_FATAL,1);}
    if(dom_part("child-install-sweeps-reclaim-classic")){dom_child_install_sweeps(false,OS64_JS_TEARDOWN_RECLAIM,0);}
    if(dom_part("child-install-sweeps-reclaim-modern")){dom_child_install_sweeps(false,OS64_JS_TEARDOWN_RECLAIM,1);}
    if(dom_part("child-install-nested-sweeps-fatal-classic")){dom_child_install_sweeps(true,OS64_JS_TEARDOWN_FATAL,0);}
    if(dom_part("child-install-nested-sweeps-fatal-modern")){dom_child_install_sweeps(true,OS64_JS_TEARDOWN_FATAL,1);}
    if(dom_part("child-install-nested-sweeps-reclaim-classic")){dom_child_install_sweeps(true,OS64_JS_TEARDOWN_RECLAIM,0);}
    if(dom_part("child-install-nested-sweeps-reclaim-modern")){dom_child_install_sweeps(true,OS64_JS_TEARDOWN_RECLAIM,1);}
    if(dom_part("child-install-engine")){dom_child_install_engine_cases();dom_child_install_budget_cases();}
    if(dom_part("frame-birth")){dom_frame_birth_cases();dom_frame_birth_cost();}
    if(dom_part("frame-birth-engine-sweep")){dom_frame_birth_engine_sweep();}
    if(dom_part("classic")){dom_classic_cases();dom_classic_statics_sweep();}
    if(dom_part("modern")){dom_modern_cases();dom_user_activation_cases();}
    if(dom_part("chrome")){dom_chrome_cases();dom_chrome_frame_cases();}
    if(dom_part("frame-write")){dom_frame_write_cases();}
    if(dom_part("members")){dom_members_cases();}
    if(dom_part("name-only")){dom_name_only_cases();}
    if(dom_part("gpu")){dom_gpu_cases();}
    if(dom_part("notification")){dom_notification_cases();}
    if(dom_part("bitmap")){dom_bitmap_cases();}
    if(dom_part("tt")){dom_tt_cases();}
    if(dom_part("names")){dom_names_cases();}
    if(dom_part("all")){dom_all_cases(true);dom_all_cases(false);dom_all_cost(true);dom_all_cost(false);}
    if(dom_part("pointer")){dom_pointer_cases();}
    if(dom_part("hover")){dom_hover_cases();}
    if(dom_part("custom")){dom_custom_cases();}
    if(dom_part("script-elsewhere")){dom_script_elsewhere_cases();}
    if(dom_part("observer")){dom_observer_cases();}
    if(dom_part("view")){dom_view_cases();}
    if(dom_part("inner-text")){dom_inner_text_cases();}
    if(dom_part("storage")){dom_storage_cases();}
    if(dom_part("base64")){dom_base64_cases();}
    if(dom_part("encoding")){dom_encoding_cases();}
    if(dom_part("image-data")){dom_image_data_cases();}
    if(dom_part("canvas")){dom_canvas_cases();}
    if(dom_part("canvas-image")){dom_canvas_image_cases();}
    if(dom_part("turn-check")){dom_turn_check_cases();}
    if(dom_part("canvas-paint")){dom_canvas_paint_cases();}
    if(dom_part("canvas-refusals")){dom_canvas_refusals();}
    if(dom_part("shapes")){dom_shapes_cases();}
    if(dom_part("screen")){dom_screen_cases();}
    if(dom_part("performance")){dom_performance_cases();}
    if(dom_part("performance-observer")){dom_performance_observer_cases();}
    if(dom_part("url")){dom_url_cases();}
    if(dom_part("storage-engine")){dom_storage_engine_cases();}
    if(dom_part("fetch")){dom_fetch_cases();}
    if(dom_part("window")){dom_window_cases();}
    if(dom_part("report")){dom_report_cases();}
    if(dom_part("document")){dom_document_cases();}
    if(dom_part("leaving")){dom_leaving_cases();}
    if(dom_part("p2b")){dom_p2b_cases();}
    if(dom_part("clone-pack")){dom_clone_pack_cases();}
    if(dom_part("animation")){dom_animation_cases();}
    if(dom_part("web-animations")){dom_webanimation_cases();}
    if(dom_part("transition-names")){dom_transition_names_cases();}
    if(dom_part("intersection")){dom_intersection_cases();}
    if(dom_part("resize")){dom_resize_cases();}
    if(dom_part("web-audio")){dom_audio_buffer_cases();}
    if(dom_part("media")){dom_media_cases();}
    if(dom_part("video-picture")){dom_video_picture_cases();}
    if(dom_part("mse")){dom_mse_cases();}
    if(dom_part("mse-frame")){dom_mse_frame_cases();}
    if(dom_part("fullscreen")){dom_fullscreen_cases();}
    if(dom_part("focus")){dom_focus_cases();}
    if(dom_part("fullscreen-host")){dom_fullscreen_host_cases();}
    if(dom_part("fullscreen-frame")){dom_fullscreen_frame_cases();}
    if(dom_part("own-realm")){dom_own_realm_cases();}
    if(dom_part("blob")){dom_blob_cases();}
    if(dom_part("file-reader")){dom_file_reader_cases();}
    if(dom_part("worker")){dom_worker_cases();dom_worker_link_cases();dom_worker_port_cases();dom_worker_chrome_cases();dom_worker_secure_cases();dom_worker_fetch_cases();}
    if(dom_part("walker")){dom_walker_cases();}
    if(dom_part("importmap")){dom_import_map_cases();}
    if(dom_part("geometry")){dom_geometry_cases();}
    if(dom_part("element-scroll")){dom_element_scroll_cases();}
    if(dom_part("global-miss")){dom_global_miss_cases();}
    if(dom_part("member-miss")){dom_member_miss_cases();dom_member_instance_cases();dom_census_asks_cases();}
    if(dom_part("surface")){dom_surface_cases();}
    if(dom_part("identity")){dom_identity_cases();}
    if(dom_part("collection")){dom_collection_cases();}
    if(dom_part("selector")){dom_selector_cases();}
    if(dom_part("classic-methods")){dom_classic_method_cases();}
    if(dom_part("cookie")){dom_cookie_cases();}
    if(dom_part("reclaim")){dom_reclaim_cases();}
    if(dom_part("unicode")){dom_unicode_cases();}
    if(dom_part("control")){dom_control_cases();}
    if(dom_part("clone-control")){dom_clone_control_cases();}
    if(dom_part("clone-native")){dom_clone_native_cases();}
    if(dom_part("clone-state-cap")){dom_clone_state_cap_cases();}
    if(dom_part("clone-character-data")){dom_clone_character_data_cases();}
    if(dom_part("refusal")){dom_refusal_cases();}
    if(dom_part("extra-surface")){dom_extra_surface_cases();}
    if(dom_part("review-property")){dom_review_property_cases();}
    if(dom_part("exception-ownership")){dom_exception_ownership_cases();}
    if(dom_part("fragment-mode")){dom_fragment_mode_cases();}
    if(dom_part("budget")){dom_budget_cases();}
    if(dom_part("events")){dom_event_cases();}
    if(dom_part("link-ask")){dom_link_ask_cases();}
    if(dom_part("implementation")){dom_implementation_cases();}
    if(dom_part("attributes")){dom_attributes_cases();}
    if(dom_part("shadow")){dom_shadow_cases();}
    if(dom_part("ranges")){dom_range_cases();}
    if(dom_part("sheet-rules")){dom_sheet_rules_cases();}
    if(dom_part("script-inside")){dom_script_inside_cases();}
    if(dom_part("window-open")){dom_window_open_cases();}
    if(dom_part("key-clone")){dom_key_clone_cases();}
    if(!mutation_mode){
        if(dom_part("key-clone-sweeps")){dom_key_clone_sweep_cases();}
        if(dom_part("window-open-sweeps")){dom_window_open_sweep_cases();}
        if(dom_part("sheet-rules-sweeps")){dom_sheet_rules_sweeps();}
        if(dom_part("report-sweeps")){dom_report_sweep_cases();}
        if(dom_part("p2b-sweeps")){dom_p2b_sweep_cases();}
        if(dom_part("clone-pack-sweeps")){dom_clone_pack_sweep_cases();}
        if(dom_part("importmap-sweeps")){dom_import_map_sweep_cases();}
        if(dom_part("allocation-sweeps")){dom_allocation_cases();}
        if(dom_part("allocation-full-sweeps-0")){dom_allocation_full_cases(0,4);}
        if(dom_part("allocation-full-sweeps-1")){dom_allocation_full_cases(1,4);}
        if(dom_part("allocation-full-sweeps-2")){dom_allocation_full_cases(2,4);}
        if(dom_part("allocation-full-sweeps-3")){dom_allocation_full_cases(3,4);}
        if(dom_part("allocation-operation-sweeps")){dom_allocation_operation_cases();}
        if(dom_part("clone-allocation-sweeps")){dom_clone_allocation_cases();}
        if(dom_part("view-allocation-sweeps")){dom_view_allocation_cases();}
        if(dom_part("view-host-allocation-sweeps")){dom_view_host_allocation_cases();}
        if(dom_part("implementation-allocation-sweeps")){implementation_allocation_cases();}
        if(dom_part("made-document-write-allocation-sweeps")){made_write_allocation_sweep_cases();}
        if(dom_part("attributes-allocation-sweeps")){attributes_allocation_cases();}
    }
    if(dom_part_listing)return 0;
    if(dom_part_only){
        unsigned named=1;
        for(const char *at=dom_part_only;(at=strchr(at,','));at++)named++;
        if(dom_part_hits!=named){fprintf(stderr,"DOM host: %s names %u parts and %u ran (--parts lists them)\n",dom_part_only,named,dom_part_hits);return 2;}
    }
    printf("DOM host: %u checks, %u failed; binding allocation sweeps=%zu\n", checks, failures, dom_sweeps);
    return failures ? 1 : 0;
}
