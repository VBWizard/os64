/* THE REFLECTIONS (MEMBERS.md § Slices, slice 2): each member of
 * tools/members/chrome159_reflections.tsv probed as the kit's members probe
 * probes it (its reflections(): what a new element reads, what a set of
 * x7, true, -1 and null reads back and leaves in the attributes, and what
 * the member reads for a run of attribute values), on a document at the
 * capture's own address so a URL reads back as Chrome's did, and the
 * answer compared with Chrome's line for line. An error is compared by its
 * name and kind. kReflectDiffer lists the lines yonder answers otherwise,
 * each with its reason; a listed line that agrees fails, so the list
 * cannot go stale. MEMBERS_PRINT=1 prints yonder's lines. */

#define MEMBERS_CAPTURE_URL "http://127.0.0.1:8783/members.html?who=chrome159"

static const struct { const char *interface, *member, *reason; } kReflectDiffer[] = {
    {"HTMLImageElement", "loading", "HTML's default, eager, where Chrome reads auto (MEMBERS.md difference 16)"},
};

static void dom_members_reflect_cases(void)
{
    char *capture = members_file("chrome159_reflections.tsv");
    if (capture == NULL) return;
    size_t cap = 65536, used = 0;
    char *source = malloc(cap);
    if (source == NULL) abort();
    used += (size_t)snprintf(source + used, cap - used, "var rows=[];");
    char *at = capture, *line, interface[64], member[64];
    while ((line = members_line(&at)) != NULL)
        if (members_field(line, 0, interface, sizeof(interface)) && members_field(line, 1, member, sizeof(member)) &&
            used + 256 < cap)
            used += (size_t)snprintf(source + used, cap - used, "rows.push(['%s','%s']);", interface, member);
    free(capture);
    snprintf(source + used, cap - used,
        "var S='http://www.w3.org/2000/svg',tags={Element:'div',HTMLElement:'div',HTMLImageElement:'img',"
        "HTMLIFrameElement:'iframe',HTMLInputElement:'input',HTMLLinkElement:'link',HTMLMediaElement:'video',"
        "HTMLScriptElement:'script',HTMLSourceElement:'source',HTMLTemplateElement:'template',HTMLVideoElement:'video',"
        "SVGAElement:'s:a',SVGElement:'s:g',SVGImageElement:'s:image'};"
        "function maker(n){var t=tags[n];return function(){return t.indexOf('s:')===0?"
        "document.createElementNS(S,t.slice(2)):document.createElement(t);};}"
        "function prim(v){if(v===null)return 'null';var t=typeof v;"
        "if(t==='string')return 's:'+(v.length<=80?JSON.stringify(v):'long'+v.length);"
        "if(t==='number')return 'n:'+(Object.is(v,-0)?'-0':String(v));"
        "if(t==='boolean'||t==='undefined')return t.charAt(0)+':'+String(v);"
        "if(t==='function')return 'f:'+v.name;return 'o:'+Object.prototype.toString.call(v).slice(8,-1);}"
        "function err(e){var real=e instanceof TypeError?'TypeError':e instanceof DOMException?'DOMException':'other';"
        "return 'throw:'+e.name+'('+real+')';}"
        "function attempt(f){try{return 'ok:'+prim(f());}catch(e){return err(e);}}"
        "function attrs(el){return el.getAttributeNames().map(function(a){return a+'='+JSON.stringify(el.getAttribute(a));}).join(' ');}"
        "var out=[];rows.forEach(function(row){var name=row[0],k=row[1],make=maker(name),"
        "q=window[name]&&window[name].prototype,d=null;"
        "while(q&&!d){d=Object.getOwnPropertyDescriptor(q,k);q=Object.getPrototypeOf(q);}"
        "if(!d){out.push([name,k,'absent'].join('\\t'));return;}"
        "var el=make(),init=attempt(function(){return el[k];});"
        "if(!d.set){out.push([name,k,'readonly',init].join('\\t'));return;}"
        "var a=make(),wrote=attempt(function(){a[k]='x7';return a[k];}),written=attrs(a),attr=null;"
        "var names=a.getAttributeNames();if(names.length===1)attr=names[0];"
        "var b=make(),asTrue=attempt(function(){b[k]=true;return b[k];}),afterTrue=attrs(b);"
        "var c=make(),asNeg=attempt(function(){c[k]=-1;return c[k];}),afterNeg=attrs(c);"
        "var e2=make(),asNull=attempt(function(){e2[k]=null;return e2[k];}),afterNull=attrs(e2);"
        "var reads=[];if(attr)['','  Ab7 ','GARBAGE','-3','7','2147483648','auto','true','false','on','off'].forEach(function(v){"
        "var r=make();r.setAttribute(attr,v);reads.push(JSON.stringify(v)+'>'+attempt(function(){return r[k];}).replace(/^ok:/,''));});"
        "out.push([name,k,'settable',init,'attr='+(attr||'-'),'set x7>'+wrote+' ['+written+']',"
        "'set true>'+asTrue+' ['+afterTrue+']','set -1>'+asNeg+' ['+afterNeg+']',"
        "'set null>'+asNull+' ['+afterNull+']',reads.join(' ')].join('\\t'));});"
        "var o=document.createElement('div');o.id='members-out';o.setAttribute('data-out',out.join('\\n'));"
        "document.body.appendChild(o);");
    os64_dom_options_t options = p2b_options(MEMBERS_CAPTURE_URL);
    /* yonder's own switches: shadowRootMode exists with shadow trees. */
    options.shadow_trees = true;
    DomFixture f = fixture_new(&options);
    char *ours = NULL;
    if (fixture_ready(&f)) {
        members_agent = MEMBERS_UA_CHROME;
        os64_dom_set_user_agent(f.binding, members_agent_of, NULL);
        if (dom_script(&f, source, "members: the reflections probed")) {
            os64_html_node_t *node = native_id(f.document->document, "members-out");
            const os64_html_attr_t *attr = node != NULL ? os64_html_attr(node, "data-out") : NULL;
            if (attr != NULL) ours = strdup(attr->value);
        }
        members_agent = NULL;
        fixture_free(&f);
    }
    free(source);
    check(ours != NULL, "members: the reflections probe reports");
    capture = members_file("chrome159_reflections.tsv");
    if (ours == NULL || capture == NULL) { free(ours); free(capture); return; }
    bool print = getenv("MEMBERS_PRINT") != NULL;
    char *mine = ours, *theirs = capture, *a, *b;
    unsigned differ = 0, stale = 0, rows = 0;
    while ((b = members_line(&theirs)) != NULL) {
        a = members_line(&mine);
        rows++;
        if (a == NULL) { differ++; fprintf(stderr, "members: no line for %s\n", b); continue; }
        if (print) printf("MEMBERS-R %s\n", a);
        bool listed = false;
        for (size_t i = 0; i < sizeof(kReflectDiffer) / sizeof(kReflectDiffer[0]); i++)
            if (members_field(b, 0, interface, sizeof(interface)) && members_field(b, 1, member, sizeof(member)) &&
                !strcmp(interface, kReflectDiffer[i].interface) && !strcmp(member, kReflectDiffer[i].member))
                listed = true;
        bool same = strcmp(a, b) == 0;
        if (!same && !listed) {
            differ++;
            fprintf(stderr, "members: a reflection differs from Chrome 159's\n  ours:   %s\n  Chrome: %s\n", a, b);
        }
        if (same && listed) {
            stale++;
            fprintf(stderr, "members: a listed reflection agrees with Chrome 159's: %s\n", b);
        }
    }
    check(rows == 124, "members: the capture holds slice 2's 124 probed reflections");
    check(members_line(&mine) == NULL, "members: one line a member");
    check(differ == 0, "members: every reflection reads as Chrome 159's, but those listed");
    check(stale == 0, "members: every listed reflection still differs");
    free(ours);
    free(capture);
}

/* HTMLLinkElement.as for each attribute value Chrome 159 was asked
 * (tools/members/chrome159_link_as.txt), one case a value. The attribute
 * keeps what was written, and a set of `as` writes it whatever it is. */
static void dom_members_link_as_cases(void)
{
    char *capture = members_file("chrome159_link_as.txt");
    if (capture == NULL) return;
    DomFixture f = event_fixture(event_html, "http://fixture.test/dir/page.html");
    if (fixture_ready(&f)) {
        char *at = capture, *line, value[64], answer[64];
        unsigned rows = 0;
        while ((line = members_line(&at)) != NULL) {
            char source[768], name[192];
            bool read = members_field(line, 0, value, sizeof(value)) && members_field(line, 1, answer, sizeof(answer));
            check(read, "members: a line of the link as capture reads");
            if (!read) continue;
            rows++;
            snprintf(source, sizeof(source), MEMBERS_ASSERT
                     "var l=document.createElement('link'),v='%s';l.setAttribute('as',v);"
                     "assert(l.as==='%s'&&l.getAttribute('as')===v,l.as);l=document.createElement('link');l.as=v;"
                     "assert(l.as==='%s'&&l.getAttribute('as')===v,'set: '+l.as);", value, answer, answer);
            snprintf(name, sizeof(name), "members: link.as reads '%s' for '%s'", answer, value);
            dom_script(&f, source, name);
        }
        check(rows == 24, "members: the link as capture holds 24 values");
        dom_script(&f, MEMBERS_ASSERT "assert(document.createElement('link').as==='');",
                   "members: link.as with no attribute is empty");
        fixture_free(&f);
    }
    free(capture);
}

/* The aria element reflections across shadow trees, detached subtrees and
 * a renamed id, by the kit's ariascope probe, against Chrome 159's lines
 * (tools/members/chrome159_aria_scope.txt), line for line. */
static void dom_members_aria_scope_cases(void)
{
    static const char kProbe[] =
        "var lines=[],put=function(){lines.push(Array.prototype.join.call(arguments,'\\t'));},"
        "who=function(x){return x===null?'null':x===undefined?'undefined':(x.id||x.localName);};"
        "var root=document.documentElement,light=root.appendChild(document.createElement('div'));light.id='light';"
        "var other=root.appendChild(document.createElement('span'));other.id='other';"
        "var host=root.appendChild(document.createElement('div'));host.id='host';var sr=host.attachShadow({mode:'open'});"
        "var inner=sr.appendChild(document.createElement('p'));inner.id='inner';"
        "var inner2=sr.appendChild(document.createElement('b'));inner2.id='inner2';"
        "var host2=inner.appendChild(document.createElement('div'));host2.id='host2';var sr2=host2.attachShadow({mode:'open'});"
        "var deep=sr2.appendChild(document.createElement('i'));deep.id='deep';"
        "[[light,other],[light,inner],[inner,other],[inner,inner2],[inner,host],[inner,deep],[deep,inner],[deep,other],"
        "[light,host]].forEach(function(p){var el=p[0],target=p[1];el.ariaActiveDescendantElement=target;"
        "put('one',who(el),'->',who(target),who(el.ariaActiveDescendantElement),"
        "'attr='+JSON.stringify(el.getAttribute('aria-activedescendant')));"
        "el.ariaLabelledByElements=[target,other];var l=el.ariaLabelledByElements;"
        "put('list',who(el),'->',who(target),l===null?'null':'['+Array.from(l).map(who).join(',')+']');"
        "el.ariaActiveDescendantElement=null;el.ariaLabelledByElements=null;});"
        "var d=document.createElement('div'),dc=d.appendChild(document.createElement('em'));dc.id='dc';"
        "d.ariaActiveDescendantElement=dc;put('detached','same subtree',who(d.ariaActiveDescendantElement));"
        "var d2=document.createElement('div');d.ariaLabelledByElements=[dc,d2];"
        "put('detached','list',d.ariaLabelledByElements===null?'null':'['+Array.from(d.ariaLabelledByElements).map(who).join(',')+']');"
        "inner.setAttribute('aria-activedescendant','inner2');put('attr','shadow id',who(inner.ariaActiveDescendantElement));"
        "inner.setAttribute('aria-activedescendant','other');put('attr','light id from shadow',who(inner.ariaActiveDescendantElement));"
        "light.setAttribute('aria-labelledby','other other');var a=light.ariaLabelledByElements,b=light.ariaLabelledByElements;"
        "put('identity',a===b,Object.isFrozen(a),a.length);other.id='renamed';"
        "put('identity after rename',light.ariaLabelledByElements===a,"
        "light.ariaLabelledByElements===null?'null':light.ariaLabelledByElements.length);"
        "var o=document.createElement('div');o.id='members-out';o.setAttribute('data-out',lines.join('\\n'));"
        "document.body.appendChild(o);";
    os64_dom_options_t options = os64_dom_default_options();
    options.shadow_trees = true;
    DomFixture f = fixture_new(&options);
    char *ours = NULL;
    if (fixture_ready(&f)) {
        if (dom_script(&f, kProbe, "members: the aria reflections across trees")) {
            os64_html_node_t *node = native_id(f.document->document, "members-out");
            const os64_html_attr_t *attr = node != NULL ? os64_html_attr(node, "data-out") : NULL;
            if (attr != NULL) ours = strdup(attr->value);
        }
        fixture_free(&f);
    }
    char *capture = members_file("chrome159_aria_scope.txt");
    check(ours != NULL, "members: the aria scope probe reports");
    if (ours == NULL || capture == NULL) { free(ours); free(capture); return; }
    char *mine = ours, *theirs = capture, *a, *b;
    unsigned differ = 0;
    while ((b = members_line(&theirs)) != NULL) {
        a = members_line(&mine);
        if (a == NULL || strcmp(a, b)) {
            differ++;
            fprintf(stderr, "members: an aria line differs from Chrome 159's\n  ours:   %s\n  Chrome: %s\n",
                    a != NULL ? a : "(none)", b);
        }
    }
    check(members_line(&mine) == NULL, "members: no aria line beyond Chrome's");
    check(differ == 0, "members: the aria reflections across trees answer as Chrome 159's");
    free(ours);
    free(capture);
}

/* What the aria element reflections keep for themselves is reachable by no
 * prototype a page can change: with a getter and a setter on
 * Array.prototype for every index the reflections use, every reading and
 * set answers as before and neither accessor is ever called. */
static void dom_members_aria_prototype_cases(void)
{
    DomFixture f = event_fixture(event_html, "http://fixture.test/dir/page.html");
    if (!fixture_ready(&f)) return;
    dom_script(&f, MEMBERS_ASSERT
        "var hits=0,taken=0,fake={length:Math.pow(2,32)+1};"
        "for(var i=0;i<16;i++)Object.defineProperty(Array.prototype,i,{configurable:true,"
        "get:function(){hits++;return fake;},set:function(){taken++;}});"
        "try{var b=document.body,t=b.appendChild(document.createElement('span'));t.id='pt';"
        "var e=b.appendChild(document.createElement('div'));e.setAttribute('aria-labelledby','pt');"
        "var l=e.ariaLabelledByElements;assert(l.length===1&&l[0]===t,'a list by ID');"
        "assert(e.ariaLabelledByElements===l,'read twice, the same list');"
        "assert(e.ariaDescribedByElements===null,'an untouched list reads null');"
        "e.ariaLabelledByElements=[t,t];var m=e.ariaLabelledByElements;assert(m.length===1&&m[0]===t,'a list set');"
        "assert(e.ariaLabelledByElements===m,'and read twice');"
        "e.ariaActiveDescendantElement=t;assert(e.ariaActiveDescendantElement===t,'an element set');"
        "e.ariaControlsElements=[];assert(e.ariaControlsElements.length===0,'an empty list set');"
        "assert(hits===0&&taken===0,'Array.prototype was asked: '+hits+' gets, '+taken+' sets');"
        "}finally{for(var j=0;j<16;j++)delete Array.prototype[j];}",
        "members: the aria reflections ask no prototype a page can change");
    fixture_free(&f);
}
