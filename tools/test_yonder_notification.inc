/* A NOTIFICATION ASKS FOR NOTHING (NOTIFICATION.md): its `icon`, `badge` and
 * `image` are addresses a page can read back, and since nothing is ever
 * shown, no request leaves for them: no job to the pool, no picture in the
 * page's catalogue, and nothing on the wire. The page's error event arrives
 * by its message queue. The same address given to an Image shows that each
 * count would have moved. The rest of its rules are libdom's
 * (test_dom_notification.inc). */

static void notification_asks_nothing_case(void) {
    frames_load_page("<p id=out>-</p>","https://fixture.test/page",true);
    frames_scripts_settle();
    os64_work_id_t jobs=pool_ids;
    int sent=nfake_requests, pictures=g.page.npics;
    check(frames_js("var n=new Notification('t',{icon:'/i.png',badge:'/b.png',image:'/m.png'});"
                    "n.onshow=n.onerror=function(e){document.getElementById('out').textContent="
                    "[e.type,n.icon,n.badge,n.image].join(' ')};"),"notification: a page makes one with three pictures");
    frames_scripts_settle();
    check(os64_streq(frames_text_in(&g.page,"out"),
          "error https://fixture.test/i.png https://fixture.test/b.png https://fixture.test/m.png"),
          "notification: it hears the error, and its addresses read back");
    check(pool_ids==jobs && nfake_requests==sent && g.page.npics==pictures,
          "notification: no request leaves for its icon, its badge or its image");
    check(frames_js("window.kept=new Image();kept.src='/i.png'"),"notification: an Image of the icon's address");
    frames_scripts_settle();
    check(pool_ids!=jobs && g.page.npics==pictures+1,"notification: and that one is asked for");
    frames_load_drop();
}

static void notification_cases(void) {
    notification_asks_nothing_case();
}
