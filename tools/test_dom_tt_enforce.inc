/* TRUSTED TYPES, ENFORCED (libdom/trusted_check.c, TRUSTED_TYPES.md §§ 5.3
 * and 5.10): what the replay of Chrome's enforcement captures
 * (tools/test_yonder_tt_enforce.sh) cannot read from a page. A script its
 * own check connects again, by its started bit and its slot's row; what a
 * window with Modern Web off is spared; the oldest of the kept texts; and a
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
 * (chrome_hand_during.txt); -1 for as many runs as there were calls, or
 * one fewer: the innermost call may be the one the stack ends. */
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
        snprintf(source, sizeof(source), "assert(%s,'ran '+ran+' of '+calls);", runs < 0 ? "ran>1&&(ran===calls||ran===calls-1)" : "ran===want");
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
        os64_js_outcome_t fired;
        while (os64_dom_message_fire(f.binding, &fired)) { }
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

/* A handler attribute's body is judged at its set and not at its compile
 * (TRUSTED_TYPES.md § 5.9, the rule for row 21), and the compile exempts
 * nothing else. */
static void tt_handler_case(void)
{
    static const char source[] = GPU_ASSERT
        "function evil(f){try{f();return false;}catch(e){return e instanceof EvalError;}}"
        "var ran=[],d=document.createElement('div');d.setAttribute('onclick',\"ran.push('before')\");"
        "var m=document.createElement('meta');m.httpEquiv='Content-Security-Policy';"
        "m.content=\"require-trusted-types-for 'script'\";document.head.appendChild(m);"
        "d.click();assert(ran.join()==='before','one set before the policy: '+ran);"
        "var no=false;try{d.setAttribute('onclick','ran.push(1)')}catch(e){no=e instanceof TypeError}"
        "assert(no,'a string set after it');"
        "var P=trustedTypes.createPolicy('p',{createScript:function(s){return s}});ran=[];"
        "d.setAttribute('onclick',P.createScript(\"ran.push(evil(function(){eval('1')}),evil(function(){Function('1')}))\"));"
        "d.click();assert(ran.join()==='true,true','eval and Function in a handler: '+ran);"
        "assert(evil(function(){Function('1')}),'Function after a compile');"
        "d.setAttribute('onclick',P.createScript('}{'));window.onerror=function(){return true};"
        "assert(d.onclick===null,'a body that is no function body');"
        "assert(evil(function(){Function('1')}),'Function after a compile that threw');";
    os64_dom_options_t options = os64_dom_default_options();
    options.modern = true;
    DomFixture f = fixture_new(&options);
    if (fixture_ready(&f)) dom_script(&f, source, "tt a handler's body is judged once, at its set");
    fixture_free(&f);
}

/* What the parse of a page is given by document.write, kept as text. */
typedef struct {
    char text[256];
    size_t length;
} TtWritten;

static int64_t tt_write(void *opaque, const char *text, size_t length)
{
    TtWritten *w = opaque;
    if (length >= sizeof(w->text) - w->length) return OS64_HTML_NO_MEMORY;
    memcpy(w->text + w->length, text, length);
    w->length += length;
    w->text[w->length] = 0;
    return OS64_HTML_OK;
}

/* Modern Web off (os64_dom_options_t.modern): the interfaces are absent and
 * so is every check, whatever the response's header and a <meta> ask for,
 * since a page with no trustedTypes could make no value to satisfy one.
 * A step a sink family; `ran` is what its string did. */
static void tt_modern_off_case(void)
{
    TtWritten written = {{0}, 0};
    static const char source[] = GPU_ASSERT
        "var ran=[],heard=0,d=document.createElement('div');"
        "document.addEventListener('securitypolicyviolation',function(){heard++;});"
        "var m=document.createElement('meta');m.setAttribute('http-equiv','Content-Security-Policy');"
        "m.setAttribute('content',\"require-trusted-types-for 'script'\");document.head.appendChild(m);"
        "['trustedTypes','TrustedHTML','TrustedScript','TrustedScriptURL','TrustedTypePolicy','TrustedTypePolicyFactory']"
        ".forEach(function(n){assert(!(n in window),n+' is there');});"
        "d.innerHTML='<b>x</b>';assert(d.innerHTML==='<b>x</b>','innerHTML');"
        "d.insertAdjacentHTML('beforeend','<i>y</i>');assert(d.lastChild.nodeName==='I','insertAdjacentHTML');"
        "d.lastChild.outerHTML='<u>z</u>';assert(d.lastChild.nodeName==='U','outerHTML');"
        "var s=document.createElement('script');s.textContent=\"ran.push('script')\";document.body.appendChild(s);"
        "s=document.createElement('script');s.setAttribute('src','a.js');assert(s.getAttribute('src')==='a.js','src');"
        "var i=document.createElement('iframe');i.setAttribute('srcdoc','<p>');assert(i.getAttribute('srcdoc')==='<p>','srcdoc');"
        "document.write('<b>','w');document.writeln('</b>');"
        "d.setAttribute('onclick',\"ran.push('handler')\");d.click();"
        "eval(\"ran.push('eval')\");Function(\"ran.push('Function')\")();"
        "setTimeout(\"ran.push('timer')\",0);"
        "assert(ran.join()==='script,handler,eval,Function','ran '+ran);";
    static const char address[] = "1";
    os64_dom_options_t options = os64_dom_default_options();
    options.modern = false;
    options.policies = tt_policies(TT_REQUIRE "; trusted-types 'none'");
    options.script_connected = tt_script_runs;
    options.write = tt_write;
    options.host_opaque = &written;
    DomFixture f = fixture_new(&options);
    way_csp_release(options.policies);
    if (fixture_ready(&f)) {
        dom_script(&f, source, "tt Modern Web off: no interface, and every sink takes a string");
        check(strcmp(written.text, "<b>w</b>\n") == 0, "tt Modern Web off: document.write and writeln write their strings");
        os64_js_outcome_t out;
        os64_dom_timer_fire(f.binding, UINT64_MAX, &out);
        char *text = NULL;
        size_t length = 0;
        check(os64_dom_source_judged(f.binding, NULL, address, sizeof(address) - 1, &text, &length, &out) && text == NULL,
              "tt Modern Web off: a javascript: address is not judged");
        os64_free(text);
        while (os64_dom_message_fire(f.binding, &out)) { }
        dom_script(&f, GPU_ASSERT "assert(ran.pop()==='timer','a string timer');assert(heard===0,'heard '+heard);",
                   "tt Modern Web off: a string timer runs, and no violation is reported");
    }
    fixture_free(&f);
}

/* Two windows of one runtime, Modern Web on in the first and off in the
 * second, whose response asks for trusted types all the same. The engine's
 * compile hook is the runtime's, installed by the first: the second's eval
 * and Function take their strings, and nothing is reported there. */
static void tt_mixed_runtime_case(void)
{
    static const char source[] =
        "var ran=[];eval(\"ran.push('eval')\");Function(\"ran.push('Function')\")();"
        "if(ran.join()!=='eval,Function'||typeof trustedTypes!=='undefined')throw new Error('ran '+ran);";
    ChildInstallFixture f;
    int policy = OS64_JS_TEARDOWN_FATAL;
    if (child_install_open(&f, policy, true)) {
        os64_js_outcome_t out;
        f.options.modern = false;
        f.options.policies = tt_policies(TT_REQUIRE "; trusted-types 'none'");
        f.pending = child_install_document();
        os64_dom_child_t child = child_install_attempt(&f, &out);
        child_install_unconsumed(&f.pending, child);
        way_csp_release(f.options.policies);
        check(child.state == OS64_DOM_CHILD_ACTIVE, "tt mixed runtime: a window with Modern Web off beside one with it on");
        if (child.state == OS64_DOM_CHILD_ACTIVE) {
            check(os64_js_realm_run(child.realm, source, sizeof(source) - 1, "mixed.js", &out) == OS64_JS_OK,
                  "tt mixed runtime: its eval and Function take their strings");
            check(!os64_dom_message_fire(child.binding, &out), "tt mixed runtime: no violation is queued");
        }
    }
    child_install_close(&f, policy);
}

/* A script whose text changed and changed back is judged by what its slot
 * kept, and a binding keeps so many: past them the script that changed
 * first is asked about, and refused, and each of the others runs. */
static void tt_kept_oldest_case(void)
{
    os64_dom_options_t options = os64_dom_default_options();
    options.modern = true;
    options.policies = tt_policies(TT_REQUIRE);
    options.script_connected = tt_script_runs;
    DomFixture f = fixture_new(&options);
    way_csp_release(options.policies);
    if (fixture_ready(&f)) {
        dom_script(&f, GPU_ASSERT
            "var ran=[],all=[],own=trustedTypes.createPolicy('own',{createScript:function(t){return t;}});"
            "for(var i=0;i<65;i++){var s=document.createElement('script');s.text=own.createScript('ran.push('+i+')');"
            "s.append('//');all.push(s);}"
            "all.forEach(function(s){s.lastChild.remove();});"
            "all.forEach(function(s){document.body.appendChild(s);});"
            "assert(ran.length===64&&ran[0]===1&&ran[63]===64,'ran '+ran);",
            "tt kept texts: with one more than are kept, the one that changed first is refused");
    }
    fixture_free(&f);
}

static void tt_enforce_cases(void)
{
    tt_mixed_runtime_case();
    tt_kept_oldest_case();
    tt_modern_off_case();
    tt_nested_case("one deep", 1, "t", 2, 0);
    tt_nested_case("two deep", 2, "t", 3, 0);
    tt_nested_case("one deep, refused outside", 1, "null", 1, 1);
    tt_nested_case("without end", -1, "t", -1, 0);
    tt_asked_case(true);
    tt_asked_case(false);
    tt_handler_case();
}
