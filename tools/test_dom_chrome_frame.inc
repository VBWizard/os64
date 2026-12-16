/* THE AGENT CHANGES UNDER A PAGE WITH FRAMES (CHROME_LIKE.md § 4): the
 * host tells the top window and every live frame, as yonder's Settings do
 * (yonder_scripts_agent_changed), and a frame bound later is given the
 * agent then in force, as yonder binds one (binding_services); the top
 * window, a frame made before the change and one made after say the same.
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
    }
    child_install_close(&f, policy);
}

#undef CHROME_SIG
#undef CHROME_V8_PUSH
#undef CHROME_ENGINE_PUSH
#undef CHROME_120_UA
#undef CHROME_ASSERT
#undef FIREFOX_UA
