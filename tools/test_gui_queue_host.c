/* Loss must not replay queued downs after resetting an armed consumer. */
#include <assert.h>
#include <stdio.h>
#include "gui/event_queue.h"
static void modal_close(unsigned offset)
{
    gui_event_queue_t q={.head=offset,.tail=offset};
    input_event_t out, key={.type=INPUT_EVENT_KEY_DOWN}, pin={.type=INPUT_EVENT_WINDOW_PIN_CHANGED};
    assert(gui_event_queue_push(&q,&key));
    assert(!gui_event_queue_modal_close(&q,100,50));
    assert(gui_event_queue_pending(&q) && q.close_armed);
    assert(gui_event_queue_push(&q,&pin));
    assert(gui_event_queue_pop(&q,&out) && out.type==key.type);
    assert(gui_event_queue_pop(&q,&out) && out.type==INPUT_EVENT_WINDOW_CLOSE && out.tick==100);
    assert(!q.close_armed && !q.close_pending);
    assert(gui_event_queue_pop(&q,&out) && out.type==pin.type);
    assert(!gui_event_queue_modal_close(&q,110,50));
    assert(!gui_event_queue_modal_close(&q,161,50));
    assert(gui_event_queue_modal_close(&q,211,50));
    assert(gui_event_queue_pop(&q,&out) && out.type==INPUT_EVENT_WINDOW_CLOSE);
    assert(!gui_event_queue_pending(&q));

    // A focus eviction and then loss compaction delete records on both
    // sides of the pending close. The retained pins still bracket it.
    assert(gui_event_queue_push(&q,&key));
    assert(gui_event_queue_push(&q,&pin));
    assert(gui_event_queue_push(&q,&key));
    assert(!gui_event_queue_modal_close(&q,300,50));
    assert(gui_event_queue_push(&q,&pin));
    for(unsigned i=4;i<GUI_WINDOW_EVENTS_MAX-1;++i) assert(gui_event_queue_push(&q,&key));
    assert(gui_event_queue_push(&q,&(input_event_t){.type=INPUT_EVENT_WINDOW_FOCUS})==2);
    assert(!q.close_armed && q.close_pending);
    assert(gui_event_queue_pop(&q,&out) && out.type==INPUT_EVENT_INPUT_LOST);
    assert(gui_event_queue_pop(&q,&out) && out.type==pin.type);
    assert(gui_event_queue_pop(&q,&out) && out.type==INPUT_EVENT_WINDOW_CLOSE);
    assert(gui_event_queue_pop(&q,&out) && out.type==pin.type);
    assert(gui_event_queue_pop(&q,&out) && out.type==INPUT_EVENT_WINDOW_FOCUS);
    assert(!gui_event_queue_pending(&q));
    for(unsigned i=0;i<GUI_WINDOW_EVENTS_MAX-1;++i) assert(gui_event_queue_push(&q,&key));
    assert(!gui_event_queue_modal_close(&q,500,50));
    assert(gui_event_queue_modal_close(&q,501,50));
}

int main(void)
{
    for(unsigned offset=0;offset<GUI_WINDOW_EVENTS_MAX;++offset){
        modal_close(offset);
        gui_event_queue_t q={.head=offset,.tail=offset};input_event_t out;
        input_event_t pin={.type=INPUT_EVENT_WINDOW_PIN_CHANGED};
        // Dropped pin hints report input loss; retained hints survive gesture
        // purging so clients can reconcile the authoritative native state.
        for(unsigned i=0;i<GUI_WINDOW_EVENTS_MAX-1;++i){
            input_event_t motion={.type=INPUT_EVENT_MOUSE_MOVE};
            assert(gui_event_queue_push(&q,&motion)==1);
        }
        assert(gui_event_queue_push(&q,&pin)==0);
        assert(gui_event_queue_pop(&q,&out) && out.type==INPUT_EVENT_INPUT_LOST);
        assert(!gui_event_queue_pending(&q));
        assert(gui_event_queue_push(&q,&pin)==1);
        q.lost_pending=true;
        assert(gui_event_queue_pop(&q,&out) && out.type==INPUT_EVENT_INPUT_LOST);
        assert(gui_event_queue_pop(&q,&out) && out.type==INPUT_EVENT_WINDOW_PIN_CHANGED);
        q=(gui_event_queue_t){.head=offset,.tail=offset};
        input_event_t down={.type=INPUT_EVENT_MOUSE_BUTTON_DOWN};
        input_event_t up={.type=INPUT_EVENT_MOUSE_BUTTON_UP};
        input_event_t move={.type=INPUT_EVENT_MOUSE_MOVE};
        // The first down has not reached the consumer when its release drops.
        assert(gui_event_queue_push(&q,&down)==1);
        for(unsigned i=1;i<GUI_WINDOW_EVENTS_MAX-1;++i)assert(gui_event_queue_push(&q,&move)==1);
        assert(gui_event_queue_push(&q,&up)==0);
        assert(gui_event_queue_push(&q,&down)==0);
        assert(gui_event_queue_pending(&q));
        assert(gui_event_queue_pop(&q,&out) && out.type==INPUT_EVENT_INPUT_LOST);
        assert(!gui_event_queue_pop(&q,&out));
        assert(gui_event_queue_push(&q,&up)==1);
        assert(gui_event_queue_pop(&q,&out) && out.type==INPUT_EVENT_MOUSE_BUTTON_UP);
        // Focus eviction also latches loss, while remaining control records
        // retain their order through wrapped ring compaction.
        input_event_t focus={.type=INPUT_EVENT_WINDOW_FOCUS};
        for(unsigned i=0;i<GUI_WINDOW_EVENTS_MAX-1;++i){
            input_event_t e=(i%2)?move:focus;e.focus.other_handle=(uint16_t)i;
            assert(gui_event_queue_push(&q,&e)==1);
        }
        focus.focus.other_handle=100;
        assert(gui_event_queue_push(&q,&focus)==2);
        assert(gui_event_queue_pop(&q,&out) && out.type==INPUT_EVENT_INPUT_LOST);
        for(unsigned i=2;i<GUI_WINDOW_EVENTS_MAX-1;i+=2)
            assert(gui_event_queue_pop(&q,&out) && out.type==INPUT_EVENT_WINDOW_FOCUS && out.focus.other_handle==i);
        assert(gui_event_queue_pop(&q,&out) && out.focus.other_handle==100);
        assert(!gui_event_queue_pending(&q));
        // A full control ring must make progress even when each poll is
        // preceded by another dropped motion. Exercise both wrapped indices
        // and doorbells competing with the loss notification.
        input_event_t close={.type=INPUT_EVENT_WINDOW_CLOSE};
        input_event_t bell={.type=INPUT_EVENT_DOORBELL,.doorbell={.mask=1}};
        for(unsigned i=0;i<GUI_WINDOW_EVENTS_MAX-1;++i)
            assert(gui_event_queue_push(&q,&close)==1);
        assert(gui_event_queue_push(&q,&move)==0);
        assert(gui_event_queue_pop(&q,&out) && out.type==INPUT_EVENT_INPUT_LOST);
        // Service rotates between doorbells and ring/loss; either can lead.
        // Keep both busy and require bounded progress for retained controls.
        unsigned controls=0, bells=0, polls=0;
        while(controls<GUI_WINDOW_EVENTS_MAX-1 && polls++<4*GUI_WINDOW_EVENTS_MAX){
            (void)gui_event_queue_push(&q,&move);
            (void)gui_event_queue_push(&q,&move);
            assert(gui_event_queue_push(&q,&bell)==1);
            assert(gui_event_queue_pop(&q,&out));
            if(out.type==INPUT_EVENT_WINDOW_CLOSE)++controls;
            else if(out.type==INPUT_EVENT_DOORBELL)++bells;
            else assert(out.type==INPUT_EVENT_INPUT_LOST);
        }
        assert(controls==GUI_WINDOW_EVENTS_MAX-1 && bells>0);

        // Frame answers coalesce outside the ring: a full ring cannot drop
        // one, a program that never reads holds at most one (the newest),
        // and it comes before the ring once read.
        q=(gui_event_queue_t){.head=offset,.tail=offset};
        for(unsigned i=0;i<GUI_WINDOW_EVENTS_MAX-1;++i)
            assert(gui_event_queue_push(&q,&move)==1);
        for(uint32_t n=1;n<=1000;++n){
            input_event_t fr={.type=INPUT_EVENT_FRAME,.frame={.number_lo=n,.period_ns=16666667}};
            assert(gui_event_queue_push(&q,&fr)==1);
        }
        assert(!q.lost_pending);
        assert(gui_event_queue_pop(&q,&out) && out.type==INPUT_EVENT_FRAME && out.frame.number_lo==1000);
        assert(gui_event_queue_pop(&q,&out) && out.type==INPUT_EVENT_MOUSE_MOVE);
        input_event_t fr2={.type=INPUT_EVENT_FRAME,.frame={.number_lo=7}};
        assert(gui_event_queue_push(&q,&fr2)==1);
        assert(gui_event_queue_pending(&q));
        assert(gui_event_queue_pop(&q,&out) && out.type==INPUT_EVENT_FRAME && out.frame.number_lo==7);
        input_event_t look=(input_event_t){0};
        assert(gui_event_queue_pop(&q,&look) && look.type==INPUT_EVENT_MOUSE_MOVE);

        // A full-screen change coalesces the same way: a full ring cannot
        // drop it, two unread are one, it follows a frame answer and comes
        // before the ring, and it leaves nothing pending behind it.
        q=(gui_event_queue_t){.head=offset,.tail=offset};
        for(unsigned i=0;i<GUI_WINDOW_EVENTS_MAX-1;++i)
            assert(gui_event_queue_push(&q,&move)==1);
        input_event_t fs={.type=INPUT_EVENT_WINDOW_FULL_SCREEN,.tick=5};
        assert(gui_event_queue_push(&q,&fs)==1);
        fs.tick=9;
        assert(gui_event_queue_push(&q,&fs)==1);
        input_event_t activate={.type=INPUT_EVENT_ACTIVATE};
        assert(gui_event_queue_push(&q,&activate)==1);
        assert(gui_event_queue_push(&q,&activate)==1);
        assert(gui_event_queue_push(&q,&fr2)==1);
        assert(!q.lost_pending);
        assert(gui_event_queue_pop(&q,&out) && out.type==INPUT_EVENT_FRAME);
        assert(gui_event_queue_pop(&q,&out) && out.type==INPUT_EVENT_WINDOW_FULL_SCREEN && out.tick==9);
        assert(gui_event_queue_pop(&q,&out) && out.type==INPUT_EVENT_ACTIVATE);
        assert(gui_event_queue_pop(&q,&out) && out.type==INPUT_EVENT_MOUSE_MOVE);
        q=(gui_event_queue_t){.head=offset,.tail=offset};
        assert(gui_event_queue_push(&q,&activate)==1 && gui_event_queue_pending(&q));
        assert(gui_event_queue_pop(&q,&out) && out.type==INPUT_EVENT_ACTIVATE);
        assert(!gui_event_queue_pending(&q));
        assert(gui_event_queue_push(&q,&fs)==1 && gui_event_queue_pending(&q));
        assert(gui_event_queue_pop(&q,&out) && out.type==INPUT_EVENT_WINDOW_FULL_SCREEN);
        assert(!gui_event_queue_pending(&q) && !gui_event_queue_pop(&q,&out));
    }
    puts("gui queue: 64 wrap positions; drop/eviction reset, control order, overflow fairness, frame answers and "
         "full-screen changes and activation passed");
    return 0;
}
