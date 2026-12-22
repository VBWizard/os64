/* THE AGENT CHANGES UNDER A PAGE WITH FRAMES (CHROME_LIKE.md § 4): the
 * host tells the top window and every live frame, as yonder's Settings do
 * (yonder_scripts_agent_changed), and a frame bound later is given the
 * agent then in force, as yonder binds one (binding_services); the top
 * window, a frame made before the change and one made after say the same.
 * And a member borrowed between the top window and its frame answers for
 * the object it is called on: under Chrome's agent Chrome's members and
 * the navigator's, the screen's and the two plugin lists' own, and, back
 * under the other agent, a departed frame's kept navigator and screen.
 * Run with the chrome part, after the child-install fixture is known. */

static os64_dom_child_t chrome_frame_made(ChildInstallFixture *f)
{
    os64_js_outcome_t out;
    f->pending = child_install_document();
    os64_dom_child_t child = child_install_attempt(f, &out);
    check(child.state == OS64_DOM_CHILD_ACTIVE && child.consumed, "chrome frame: a frame's document installed");
    child_install_unconsumed(&f->pending, child);
    if (child.state == OS64_DOM_CHILD_ACTIVE) os64_dom_set_user_agent(child.binding, chrome_agent_of, NULL);
    return child;
}

static void chrome_frame_says(os64_js_realm_t *realm, const char *expected, const char *name)
{
    char source[2048];
    snprintf(source, sizeof(source), CHROME_ASSERT CHROME_SIG "assert(sig()===%s,sig());", expected);
    realm_script(realm, source, name);
    /* Each realm's error dialect follows its own binding's agent. */
    os64_js_outcome_t outcome;
    JSContext *ctx = os64_js_realm_context(realm, OS64_JS_ABI_ID, &outcome);
    JSErrorDialect dialect = strstr(expected, "Chrome/") != NULL ? JS_ERROR_DIALECT_V8 : JS_ERROR_DIALECT_DEFAULT;
    check(ctx != NULL && JS_GetErrorDialect(ctx) == dialect, name);
}

static void dom_chrome_frame_cases(void)
{
    ChildInstallFixture f;
    int policy = OS64_JS_TEARDOWN_FATAL;
    if (!child_install_open(&f, policy, true)) {
        child_install_close(&f, policy);
        return;
    }
    static const char kFirefox[] = "'" FIREFOX_UA "||20100101|undefined|0|'+" CHROME_ENGINE_PUSH "+'|false'";
    static const char kChrome[] = "'" CHROME_120_UA "|Google Inc.|20030107|object|5|'+" CHROME_V8_PUSH "+'|true'";
    chrome_agent = FIREFOX_UA;
    os64_dom_set_user_agent(f.binding, chrome_agent_of, NULL);
    os64_dom_child_t before = chrome_frame_made(&f);
    if (before.state == OS64_DOM_CHILD_ACTIVE) {
        chrome_frame_says(f.parent, kFirefox, "chrome frame: the top window under Firefox's agent");
        chrome_frame_says(before.realm, kFirefox, "chrome frame: its frame under Firefox's agent");
        /* The change reaches every live binding. */
        chrome_agent = CHROME_120_UA;
        os64_dom_set_user_agent(f.binding, chrome_agent_of, NULL);
        os64_dom_set_user_agent(before.binding, chrome_agent_of, NULL);
        os64_dom_child_t after = chrome_frame_made(&f);
        chrome_frame_says(f.parent, kChrome, "chrome frame: the top window under Chrome's agent");
        chrome_frame_says(before.realm, kChrome, "chrome frame: the frame made before the change");
        if (after.state == OS64_DOM_CHILD_ACTIVE)
            chrome_frame_says(after.realm, kChrome, "chrome frame: the frame made after the change");
        /* A plugin's, a MIME type's or userAgentData's member taken from
         * the other window's interface answers for the object it is
         * called on, with that object's own window's plugin, MIME types
         * and brands: the top window is handed its frame's, as a
         * same-origin page reaches it. */
        os64_js_outcome_t out;
        JSContext *top = os64_js_realm_context(f.parent, OS64_JS_ABI_ID, &out);
        JSContext *framed = os64_js_realm_context(before.realm, OS64_JS_ABI_ID, &out);
        JSValue global = JS_GetGlobalObject(top);
        check(JS_SetPropertyStr(top, global, "kid", JS_GetGlobalObject(framed)) >= 0,
              "chrome frame: the frame's window handed to the top one");
        JS_FreeValue(top, global);
        realm_script(f.parent, CHROME_ASSERT
            "var d=Object.getOwnPropertyDescriptor,mine=navigator,theirs=kid.navigator;"
            "assert(mine.plugins[0]!==theirs.plugins[0]&&mine.mimeTypes[0]!==theirs.mimeTypes[0],'each window its own');"
            "[[kid,mine,'the frame\\'s member on the top window\\'s'],[window,theirs,'the top window\\'s on the frame\\'s']]"
            ".forEach(function(c){var from=c[0],on=c[1],why=c[2];"
            "var enabled=d(from.MimeType.prototype,'enabledPlugin').get,type=d(from.MimeType.prototype,'type').get;"
            "for(var p=0;p<5;p++)for(var t=0;t<2;t++){"
            "assert(enabled.call(on.plugins[p][t])===on.plugins[p],why+': enabledPlugin '+p+' '+t);"
            "assert(type.call(on.plugins[p][t])===(t?'text/pdf':'application/pdf'),why+': type');"
            "assert(from.Plugin.prototype.item.call(on.plugins[p],t)===on.plugins[p][t],why+': item');"
            "assert(from.Plugin.prototype.namedItem.call(on.plugins[p],t?'text/pdf':'application/pdf')===on.plugins[p][t],"
            "why+': namedItem');}"
            "assert(d(from.Plugin.prototype,'name').get.call(on.plugins[3])==='Microsoft Edge PDF Viewer',why+': name');"
            "assert(enabled.call(on.mimeTypes[1])===on.plugins[0],why+': the list\\'s own');"
            "var data=from.NavigatorUAData.prototype;"
            "assert(d(data,'brands').get.call(on.userAgentData)===on.userAgentData.brands,why+': brands');"
            "assert(d(data,'platform').get.call(on.userAgentData)==='Windows',why+': platform');"
            "assert(data.toJSON.call(on.userAgentData).brands.length===3,why+': toJSON');});"
            "assert(mine.userAgentData.brands!==theirs.userAgentData.brands,'each window its own brands');",
            "chrome frame: a borrowed member answers for its receiver's window");
        /* So does a member of Navigator, Screen, PluginArray or
         * MimeTypeArray itself, Chrome's and every agent's: one that
         * answers with an object answers with the receiver's window's, and
         * the rest as the receiver's own member does. What is no object of
         * the member's kind is still refused. */
        realm_script(f.parent, CHROME_ASSERT
            "var d=Object.getOwnPropertyDescriptor;"
            "function got(f){try{return f()}catch(e){return 'throws '+e.name}}"
            "[[kid,window,'the frame\\'s member on the top window\\'s'],[window,kid,'the top window\\'s on the frame\\'s']]"
            ".forEach(function(c){var from=c[0],on=c[1],why=c[2],nav=from.Navigator.prototype,scr=from.Screen.prototype;"
            "['languages','plugins','mimeTypes','userAgentData','mediaSession'].forEach(function(n){"
            "assert(d(nav,n).get.call(on.navigator)===on.navigator[n],why+': '+n);"
            "assert(on.navigator[n]!==from.navigator[n],why+': each window its own '+n);});"
            "['userAgent','appName','appVersion','platform','appCodeName','product','productSub','vendor','vendorSub',"
            "'language','onLine','cookieEnabled','hardwareConcurrency','maxTouchPoints','pdfViewerEnabled','webdriver',"
            "'deviceMemory','doNotTrack'].forEach(function(n){"
            "var borrowed=got(function(){return d(nav,n).get.call(on.navigator)});"
            "assert(borrowed===got(function(){return on.navigator[n]}),why+': '+n+' '+borrowed);});"
            "assert(d(nav,'userAgent').get.call(on.navigator)===on.navigator.userAgent,why+': userAgent answers');"
            "assert(d(nav,'deviceMemory').get.call(on.navigator)===on.navigator.deviceMemory,why+': deviceMemory answers');"
            "assert(nav.javaEnabled.call(on.navigator)===false,why+': javaEnabled');"
            "var plugins=from.PluginArray.prototype,types=from.MimeTypeArray.prototype;"
            "assert(d(plugins,'length').get.call(on.navigator.plugins)===5,why+': plugins.length');"
            "assert(d(types,'length').get.call(on.navigator.mimeTypes)===2,why+': mimeTypes.length');"
            "assert(plugins.item.call(on.navigator.plugins,1)===on.navigator.plugins[1],why+': plugins.item');"
            "assert(plugins.namedItem.call(on.navigator.plugins,'PDF Viewer')===on.navigator.plugins[0],why+': plugins.namedItem');"
            "assert(types.item.call(on.navigator.mimeTypes,1)===on.navigator.mimeTypes[1],why+': mimeTypes.item');"
            "assert(types.namedItem.call(on.navigator.mimeTypes,'text/pdf')===on.navigator.mimeTypes[1],why+': mimeTypes.namedItem');"
            "assert(plugins.refresh.call(on.navigator.plugins)===undefined,why+': refresh');"
            "[{},on.navigator.mimeTypes,on.navigator,undefined].forEach(function(o,i){"
            "assert(got(function(){return d(plugins,'length').get.call(o)})==='throws TypeError',why+': no plugin list '+i);});"
            "[{},on.navigator.plugins,on.navigator,undefined].forEach(function(o,i){"
            "assert(got(function(){return types.item.call(o,0)})==='throws TypeError',why+': no MIME type list '+i);});"
            "['width','height','availWidth','availHeight','availLeft','availTop','colorDepth','pixelDepth','isExtended']"
            ".forEach(function(n){var borrowed=got(function(){return d(scr,n).get.call(on.screen)});"
            "assert(borrowed===got(function(){return on.screen[n]}),why+': screen.'+n+' '+borrowed);});"
            "assert(d(scr,'isExtended').get.call(on.screen)===false,why+': isExtended answers');"
            "assert(d(scr,'orientation').get.call(on.screen)===on.screen.orientation,why+': orientation');"
            "assert(on.screen.orientation!==from.screen.orientation,why+': each window its own orientation');"
            "[{},on.Navigator.prototype,on.screen,undefined].forEach(function(o,i){"
            "assert(got(function(){return d(nav,'userAgent').get.call(o)})==='throws TypeError',why+': no navigator '+i);"
            "assert(got(function(){return d(nav,'deviceMemory').get.call(o)})==='throws TypeError',why+': no navigator, Chrome\\'s '+i);"
            "assert(got(function(){return d(nav,'mediaSession').get.call(o)})==='throws TypeError',why+': no navigator, session '+i);});"
            "[{},on.Screen.prototype,on.navigator,undefined].forEach(function(o,i){"
            "assert(got(function(){return d(scr,'width').get.call(o)})==='throws TypeError',why+': no screen '+i);"
            "assert(got(function(){return d(scr,'isExtended').get.call(o)})==='throws TypeError',why+': no screen, Chrome\\'s '+i);});});"
            "delete window.kid;",
            "chrome frame: a borrowed navigator, screen or plugin list member answers for its receiver's window");
        /* And back, the later frame told too. */
        chrome_agent = FIREFOX_UA;
        os64_dom_set_user_agent(f.binding, chrome_agent_of, NULL);
        os64_dom_set_user_agent(before.binding, chrome_agent_of, NULL);
        if (after.state == OS64_DOM_CHILD_ACTIVE) {
            os64_dom_set_user_agent(after.binding, chrome_agent_of, NULL);
            chrome_frame_says(after.realm, kFirefox, "chrome frame: the later frame, back");
        }
        chrome_frame_says(f.parent, kFirefox, "chrome frame: the top window, back");
        chrome_frame_says(before.realm, kFirefox, "chrome frame: the earlier frame, back");
        /* A frame that has departed, its navigator and screen kept by the
         * top window: the top window's member answers as their own does,
         * which is a refusal where the member asks the departed document's
         * host and the answer where it does not. */
        if (after.state == OS64_DOM_CHILD_ACTIVE) {
            JSContext *later = os64_js_realm_context(after.realm, OS64_JS_ABI_ID, &out);
            global = JS_GetGlobalObject(top);
            check(JS_SetPropertyStr(top, global, "kid", JS_GetGlobalObject(later)) >= 0,
                  "chrome frame: the later frame's window handed to the top one");
            JS_FreeValue(top, global);
            realm_script(f.parent, "var keptNavigator=kid.navigator,keptScreen=kid.screen;delete window.kid;",
                         "chrome frame: the top window keeps the later frame's navigator and screen");
            check(os64_dom_depart(after.binding, &out) == OS64_JS_OK &&
                  os64_dom_depart_finish(after.binding, &out) == OS64_JS_OK, "chrome frame: the later frame departs");
            realm_script(f.parent, CHROME_ASSERT
                "var d=Object.getOwnPropertyDescriptor;"
                "function got(f){try{return f()}catch(e){return 'throws '+e.name}}"
                "var seen={};"
                "[[keptNavigator,Navigator.prototype,['userAgent','appName','onLine','languages','plugins','mediaSession']],"
                "[keptScreen,Screen.prototype,['width','colorDepth','orientation']]].forEach(function(c){"
                "c[2].forEach(function(n){var own=got(function(){return c[0][n]}),"
                "borrowed=got(function(){return d(c[1],n).get.call(c[0])});"
                "assert(borrowed===own,n+': '+own+' / '+borrowed);seen[n]=own;});});"
                "assert(seen.userAgent==='throws InvalidStateError'&&seen.width==='throws InvalidStateError',"
                "'the host\\'s: '+seen.userAgent+' / '+seen.width);"
                "assert(seen.appName==='Netscape'&&seen.onLine===true&&seen.languages!==navigator.languages&&"
                "seen.plugins!==navigator.plugins&&seen.mediaSession!==navigator.mediaSession&&"
                "seen.orientation!==screen.orientation,'its own: '+seen.appName);",
                "chrome frame: a departed frame's navigator and screen answer a borrowed member as their own");
        }
    }
    child_install_close(&f, policy);
}

#undef CHROME_SIG
#undef CHROME_V8_PUSH
#undef CHROME_ENGINE_PUSH
#undef CHROME_120_UA
#undef CHROME_ASSERT
#undef FIREFOX_UA
