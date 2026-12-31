#include "gui/gui_client.h"
#include "gui/gui_internal.h"
#include "gui/window.h"
#include "printd.h"
#include "CONFIG.h"

static const uint64_t modal = OS64_GUI_CREATE_MODAL | OS64_GUI_CREATE_CONTENT_SIZE |
    OS64_GUI_WINDOW_NO_MAXIMIZE | OS64_GUI_WINDOW_NO_RESIZE;

static int64_t question(int64_t handle)
{
    return gui_window_create("question", -4000,-4000,320,160,
        modal | ((uint64_t)handle << OS64_GUI_CREATE_OWNER_SHIFT));
}

static bool refused(int64_t result, int64_t expected)
{
    if (result > 0) gui_window_destroy(result);
    return result == expected;
}

// Exercise the real handle boundary and the switcher's ID snapshot.
// Keep test windows off screen and release the lock across client calls.
bool test_window_modal(void)
{
    int64_t doc = gui_window_create("document",-4000,-4000,420,250,0);
    if (doc == GUI_ERR_NOT_RUNNING) return true;
    if (doc <= 0) return false;
    int64_t other = gui_window_create("other",-4000,-4000,320,180,0);
    int64_t child = question(doc);
    bool ok = other > 0 && child > 0;
    if (!ok) goto cleanup;
    ok &= refused(question(0), GUI_ERR_BAD_ARGS);
    ok &= refused(question(doc), GUI_ERR_BUSY);
    ok &= refused(question(child), GUI_ERR_BUSY);
    ok &= gui_window_destroy(doc) == GUI_ERR_BUSY;
    int64_t err;
    uint64_t irq = gui_lock(GUI_LOCK_OTHER);
    window_t *p = gui_handle_owned_locked(doc,&err);
    window_t *c = gui_handle_owned_locked(child,&err);
    window_t *o = gui_handle_owned_locked(other,&err);
    ok &= p && c && o && wm_focused()==o && c->below==p && c->above==o &&
          wm_modal_child(p)==c && wm_focus_root(c)==p;
    gui_unlock(irq);
    if (!ok) goto cleanup;

    ok &= gui_window_focus(doc)==0 && gui_window_set_pinned(child,1)==0;
    os64_gui_window_state_t state;
    ok &= gui_window_get_state(doc,&state)==0 && (state.flags & GUI_WINDOW_PINNED);
    ok &= gui_window_get_state(child,&state)==0 && (state.flags & GUI_WINDOW_PINNED) &&
          (state.flags & GUI_WINDOW_NO_RESIZE) && (state.flags & GUI_WINDOW_NO_MAXIMIZE);
    ok &= gui_window_set_content_size(child,340,180)==0;
    ok &= gui_window_set_full_screen(doc,1)==GUI_ERR_BAD_ARGS;
    ok &= gui_window_set_full_screen(child,1)==GUI_ERR_BAD_ARGS;
    irq = gui_lock(GUI_LOCK_OTHER);
    p = gui_handle_owned_locked(doc,&err);
    c = gui_handle_owned_locked(child,&err);
    o = gui_handle_owned_locked(other,&err);
    if (p && c && o) {
        uint32_t ids[ALTTAB_RING_MAX];
        size_t count = wm_recency_ids(ids,ALTTAB_RING_MAX);
        ok &= count>=2 && ids[0]==p->id && ids[1]==o->id;
        for (size_t i=0;i<count;i++) ok &= ids[i]!=c->id;
        wm_set_maximized(c,true);
        wm_set_maximized(p,true);
        ok &= !(c->flags & GUI_WINDOW_MAXIMIZED) && !(p->flags & GUI_WINDOW_MAXIMIZED);
        ok &= wm_focused()==c && c->below==p;
        wm_set_minimized(c,true);
        ok &= wm_is_hidden(c) && wm_is_hidden(p) && wm_focused()==o;
    } else ok=false;
    gui_unlock(irq);
    ok &= gui_window_destroy(child)==0;
    child=question(doc);
    if (child<=0) { ok=false; goto cleanup; }
    ok &= gui_window_get_state(child,&state)==0 && (state.flags & GUI_WINDOW_MINIMIZED);
    ok &= gui_window_focus(doc)==0;
    ok &= gui_window_get_state(child,&state)==0 && !(state.flags & GUI_WINDOW_MINIMIZED);
    ok &= gui_window_set_pinned(doc,0)==0 && gui_window_get_state(child,&state)==0 &&
          !(state.flags & GUI_WINDOW_PINNED);
    ok &= gui_window_destroy(child)==0;
    child=0;
    irq=gui_lock(GUI_LOCK_OTHER);
    ok &= wm_focused()==gui_handle_owned_locked(doc,&err);
    gui_unlock(irq);
cleanup:
    if (child>0) ok &= gui_window_destroy(child)==0;
    if (other>0) ok &= gui_window_destroy(other)==0;
    ok &= gui_window_destroy(doc)==0;
    printd(DEBUG_TESTS,"\t%s: test_window_modal\n",ok?"PASS":"FAIL");
    return ok;
}
