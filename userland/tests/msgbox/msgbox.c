// Interactive fixture. Choices report a reply without touching files or databases.
#include "os64/ui_message_box.h"
#include "os64/ui_window.h"
#include "os64/args.h"
#include "os64/proc.h"
#include "os64/fmt.h"

static const os64_ui_message_options_t examples[]={
    {.title="Open transaction",.message="There is an open transaction in fruit.db.",
     .detail="Commit your changes or roll them back before closing the database.",
     .icon=OS64_UI_MESSAGE_WARNING,.buttons=OS64_UI_MESSAGE_CUSTOM,
     .labels={"Commit","Roll Back","Cancel"},.cancel=OS64_UI_REPLY_THIRD},
    {.title="Save SQL script",.message="Save changes to harvest.sql?",
     .detail="If you don't save, your edits to this script will be lost.",
     .icon=OS64_UI_MESSAGE_QUESTION,.buttons=OS64_UI_MESSAGE_CUSTOM,
     .labels={"Save","Don't Save","Cancel"},.initial=OS64_UI_REPLY_FIRST,.cancel=OS64_UI_REPLY_THIRD},
    {.title="Open database",.message="Could not open orchard.db.",
     .detail="Another application is using the database. Close it and try again.",
     .icon=OS64_UI_MESSAGE_ERROR,.buttons=OS64_UI_MESSAGE_RETRY_CANCEL},
    {.title="Export complete",.message="Two rows were exported to fruit.csv.",
     .icon=OS64_UI_MESSAGE_INFO,.buttons=OS64_UI_MESSAGE_OK}
};
static const char *const names[]={"Transaction","Save script","Retry","Information","Exit"};
static os64_ui_t ui;
static os64_ui_dispatcher_t dispatcher;
static os64_draw_ctx_t draw;
static os64_ui_widget_t root,buttons[5],heading,status;
static char report[112]="Select an example. No files will be changed.";
static int pending=-1;

static void clicked(os64_ui_widget_t *w,void *user)
{
    (void)user;
    if(w==buttons+4) ui.quit=true;
    else if(pending<0) pending=(int)(w-buttons);
}

static void layout(os64_ui_t *owner)
{
    int w=(int)draw.surf.width;
    root.bounds=(os64_gui_rect_t){0,0,w,(int)draw.surf.height};
    heading.bounds=(os64_gui_rect_t){20,14,w-40,38};
    for(int i=0;i<4;i++)
        buttons[i].bounds=(os64_gui_rect_t){20+(i%2)*(w/2-6),62+(i/2)*56,w/2-34,44};
    status.bounds=(os64_gui_rect_t){20,182,w-40,44};
    buttons[4].bounds=(os64_gui_rect_t){w-150,238,130,44};
    os64_ui_mark_dirty(owner,&root);
}

int main(int argc,char **argv)
{
    bool stall=false;
    const os64_optspec_t specs[]={
        {'s',"stall",false,"pause for 30 seconds with an open prompt to test Alt+F4",.flag=&stall}
    };
    os64_args_t args={0};
    os64_args_init(&args,argc,argv,specs,1);
    int32_t parsed=os64_args_parse(&args,"msgbox [--stall]",NULL,0);
    if(parsed==OS64_ARG_HELP) return 0;
    if(parsed<0) return 2;
    if(stall) pending=0;
    os64_ui_window_options_t opts={.title=stall?"Paused dialog test":"Message box examples",.x=120,.y=132,
        .content_width=740,.content_height=310};
    int64_t parent=0;
    if(os64_ui_window_open(&ui,&draw,&parent,&opts)) return 1;
    os64_ui_dispatcher_init(&dispatcher,NULL);
    if(os64_ui_dispatcher_add(&dispatcher,parent,&ui,NULL,NULL,NULL)) return 1;
    os64_gui_window_set_min_size(parent,600,300);
    os64_ui_panel(&root);
    os64_ui_label(&heading,"Os64 message boxes");
    os64_ui_label(&status,report);
    os64_ui_add_child(&root,&heading);
    for(int i=0;i<5;i++) {
        os64_ui_button(buttons+i,names[i],clicked,NULL);
        os64_ui_add_child(&root,buttons+i);
    }
    os64_ui_add_child(&root,&status);
    os64_ui_set_root(&ui,&root);
    ui.on_resize=layout;
    layout(&ui);
    os64_ui_set_focus(&ui,buttons);
    (void)os64_ui_font_follow(&ui);
    os64_ui_paint(&ui);

    os64_ui_message_box_t *box=NULL;
    bool draining=false;
    while(!ui.quit) {
        if(os64_ui_dispatcher_turn(&dispatcher,!draining)<0) return 1;
        if(pending<0) continue;
        if(!box) {
            if(!os64_ui_dispatcher_can_create(&dispatcher)) continue;
            os64_ui_status_code_t rc=os64_ui_message_box_open(&box,&dispatcher,parent,examples+pending);
            if(!rc) {
                // Leave the first keyboard close unread. Resume normally
                // after the timeout if the user chooses not to escalate.
                if(stall) { stall=false; os64_sleep(30000); }
                continue;
            }
            if(os64_ui_message_box_close(&box)) return 1;
            os64_snprintf(report,sizeof(report),"Open failed (%d)",(int)rc);
        } else {
            os64_ui_reply_t reply=os64_ui_message_box_result(box);
            if(!reply) continue;
            os64_ui_status_code_t rc=os64_ui_message_box_close(&box);
            draining=rc==OS64_UI_BUSY;
            if(draining) continue;
            if(rc) return 1;
            const char *answer=reply==OS64_UI_REPLY_OK ? "OK" :
                reply==OS64_UI_REPLY_CANCEL ? "Cancel" :
                reply==OS64_UI_REPLY_RETRY ? "Retry" :
                examples[pending].labels[reply-OS64_UI_REPLY_FIRST];
            os64_snprintf(report,sizeof(report),"%s   /   %s",names[pending],answer);
        }
        pending=-1;
        os64_ui_mark_dirty(&ui,&status);
        os64_ui_paint(&ui);
    }
    if(os64_ui_message_box_close(&box)) return 1;
    os64_ui_font_release(&ui);
    return os64_ui_dispatcher_destroy(&dispatcher,parent)<0;
}
