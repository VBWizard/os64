/* A SCRIPT A PARSER HANDS OVER FROM ANOTHER DOCUMENT (os64_dom_script_start,
 * dom.h § SCRIPT ELEMENTS): a page's parser stops at a script a page script
 * had moved into a frame's document, and the page's binding marks it and
 * answers 0. The mark is the node's, so the frame's binding then finds it
 * started (Chrome 159, the kit's takeback/tb5: such a script moved back
 * never runs). Every other answer is what it was: a node that is no script
 * of another document is -1, a started script of another document is 0,
 * and a script of no document of the group is -1. */
static void dom_script_elsewhere_cases(void)
{
    ChildInstallFixture f;
    int policy = OS64_JS_TEARDOWN_FATAL;
    if (!child_install_open(&f, policy, true)) {
        child_install_close(&f, policy);
        return;
    }
    os64_js_outcome_t out;
    f.pending = child_install_document();
    os64_html_document_t *frame = f.pending.document;
    os64_dom_child_t child = child_install_attempt(&f, &out);
    check(child.state == OS64_DOM_CHILD_ACTIVE && child.consumed, "script elsewhere: a frame's document installed");
    child_install_unconsumed(&f.pending, child);
    if (child.state == OS64_DOM_CHILD_ACTIVE) {
        int64_t status = 0;
        os64_html_node_t *box = native_id(frame->document, "box");
        os64_html_node_t *moved = os64_html_create_element(frame, OS64_HTML_NS_HTML, "script", &status);
        os64_html_node_t *started = os64_html_create_element(frame, OS64_HTML_NS_HTML, "script", &status);
        check(box && moved && started && !os64_html_insert(frame, box, moved, NULL) &&
              !os64_html_insert(frame, box, started, NULL), "script elsewhere: two scripts in the frame's document");
        check(os64_dom_script_start(f.binding, moved) == 0, "script elsewhere: the page's binding marks it and answers 0");
        check(os64_dom_script_start(child.binding, moved) == 0,
              "script elsewhere: the mark is the node's, so the frame's binding finds it started");
        check(os64_dom_script_start(child.binding, started) == 1 && os64_dom_script_start(f.binding, started) == 0,
              "script elsewhere: a script already started answers 0");
        check(os64_dom_script_start(f.binding, box) == -1, "script elsewhere: a node that is no script is -1");
        DomFixture outside = child_install_document();
        os64_html_node_t *stranger = outside.document != NULL
            ? os64_html_create_element(outside.document, OS64_HTML_NS_HTML, "script", &status) : NULL;
        check(stranger && !os64_html_insert(outside.document, native_id(outside.document->document, "box"), stranger, NULL) &&
              os64_dom_script_start(f.binding, stranger) == -1 && os64_dom_script_start(f.binding, NULL) == -1 &&
              os64_dom_script_start(NULL, moved) == -1,
              "script elsewhere: a script of no document of the group is -1, and so is no node or no binding");
        os64_page_state_free(outside.state);
        os64_html_document_free(outside.document);
    }
    child_install_close(&f, policy);
}
