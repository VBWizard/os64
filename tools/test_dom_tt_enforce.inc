/* TRUSTED TYPES, ENFORCED (libdom/trusted_check.c, TRUSTED_TYPES.md §§ 5.3
 * and 5.10): what the replay of Chrome's enforcement captures
 * (tools/test_yonder_tt_enforce.sh) cannot read from a page. A script its
 * own check connects again, by its started bit and its slot's row; and a
 * window that asks its default policy under no policy
 * (os64_dom_options_t.policies_asked), beside one that does not. Run with
 * the tt part; the refusal sweeps are kTtSweep's. */

#define TT_REQUIRE "require-trusted-types-for 'script'"

/* A policy list of `texts`' headers, separated by newlines: the caller's
 * hold. */
static way_csp_list_t *tt_policies(const char *texts)
{
    static const char kName[] = "Content-Security-Policy";
    way_csp_list_t *list = NULL;
    while (*texts != 0) {
        size_t n = strcspn(texts, "\n");
        list = way_csp_hear(list, kName, sizeof(kName) - 1, texts, n);
        texts += n + (texts[n] != 0);
    }
    return list;
}

static os64_dom_script_answer_t tt_script_runs(void *opaque, const os64_html_node_t *script)
{
    (void)opaque; (void)script;
    return OS64_DOM_SCRIPT_RUN;
}

/* `depth` connects inside the check, by one inside the other; `outer` what
 * the outermost check answers; `runs` and `heard` Chrome's counts
 * (chrome_hand_during.txt); -1 for as many runs as there were calls. */
static void tt_nested_case(const char *name, int depth, const char *outer, int runs, int heard)
{
    char source[1024], label[160];
    os64_dom_options_t options = os64_dom_default_options();
    options.modern = true;
    options.policies = tt_policies(TT_REQUIRE);
    options.script_connected = tt_script_runs;
    DomFixture f = fixture_new(&options);
    way_csp_release(options.policies);
    if (fixture_ready(&f)) {
        snprintf(source, sizeof(source),
                 "%svar ran=0,calls=0,heard=0,most=%d,s=document.createElement('script');s.append('ran++');"
                 "document.addEventListener('securitypolicyviolation',function(){heard++;});"
                 "trustedTypes.createPolicy('default',{createScript:function(t){var first=!calls++;"
                 "if(most<0||calls<=most)document.body.appendChild(s);return first?%s:t;}});"
                 "document.body.appendChild(s);globalThis.nested=s;",
                 GPU_ASSERT, depth, outer);
        snprintf(label, sizeof(label), "tt nested connect: %s: the page's appendChild returns", name);
        dom_script(&f, source, label);
        snprintf(source, sizeof(source), "assert(%s,'ran '+ran+' of '+calls);", runs < 0 ? "ran===calls&&ran>1" : "ran===want");
        char counted[1200];
        snprintf(counted, sizeof(counted), "%svar want=%d;%s", GPU_ASSERT, runs, source);
        snprintf(label, sizeof(label), "tt nested connect: %s: each answered prepare ran once", name);
        dom_script(&f, counted, label);
        const os64_html_node_t *script = NULL;
        size_t scripts = 0;
        for (const os64_html_node_t *n = f.document->document; n != NULL; n = d_made_walk_next(f.document->document, n))
            if (n->tag == OS64_HTML_TAG_SCRIPT) script = n, scripts++;
        snprintf(label, sizeof(label), "tt nested connect: %s: one script, started, with no slot kept", name);
        check(scripts == 1 && (script->binding & D_BINDING_STARTED) && f.binding->kept_script_count == 0, label);
        snprintf(source, sizeof(source),
                 "%svar before=calls;document.body.appendChild(nested);nested.remove();document.body.appendChild(nested);"
                 "assert(calls===before,'asked again');assert(heard===%d,'heard '+heard);",
                 GPU_ASSERT, heard);
        snprintf(label, sizeof(label), "tt nested connect: %s: connected once more it asks nothing", name);
        dom_script(&f, source, label);
    }
    fixture_free(&f);
}

/* A window under no policy whose earlier document's required one: its sinks
 * ask, a null is let by in silence and a throw is the sink's. */
static void tt_asked_case(bool asked)
{
    char source[1400], label[120];
    os64_dom_options_t options = os64_dom_default_options();
    options.modern = true;
    options.policies_asked = asked;
    options.script_connected = tt_script_runs;
    DomFixture f = fixture_new(&options);
    if (fixture_ready(&f)) {
        snprintf(source, sizeof(source),
                 "%svar asked=%s,calls=0,heard=0,how='x',ran='',d=document.createElement('div');"
                 "function by(s){calls++;if(how==='throw')throw new RangeError('mine');return how===null?null:s+how;}"
                 "document.addEventListener('securitypolicyviolation',function(){heard++;});"
                 "trustedTypes.createPolicy('default',{createHTML:by,createScript:by});"
                 "d.innerHTML='a';assert(d.innerHTML===(asked?'ax':'a'),'a string it answers: '+d.innerHTML);"
                 "how=null;d.innerHTML='b';assert(d.innerHTML==='b','null leaves the input');"
                 "how='throw';var threw=null;try{d.innerHTML='c';}catch(e){threw=e;}"
                 "assert(asked?threw instanceof RangeError&&d.innerHTML==='b':threw===null&&d.innerHTML==='c','a throw');"
                 "how=\";ran+='!'\";var s=document.createElement('script');s.append(\"ran+='s'\");"
                 "document.body.appendChild(s);assert(ran===(asked?'s!':'s'),'a script at prepare: '+ran);"
                 "var n=calls;assert(eval('1')===1&&Function('return 2')()===2&&calls===n,'eval and Function ask nothing');"
                 "assert(calls===(asked?4:0),'calls '+calls);assert(heard===0,'heard '+heard);",
                 GPU_ASSERT, asked ? "true" : "false");
        snprintf(label, sizeof(label), "tt a window that %s", asked ? "asks though no policy requires it" : "asks nothing");
        dom_script(&f, source, label);
    }
    fixture_free(&f);
}

static void tt_enforce_cases(void)
{
    tt_nested_case("one deep", 1, "t", 2, 0);
    tt_nested_case("two deep", 2, "t", 3, 0);
    tt_nested_case("one deep, refused outside", 1, "null", 1, 1);
    tt_nested_case("without end", -1, "t", -1, 0);
    tt_asked_case(true);
    tt_asked_case(false);
}
