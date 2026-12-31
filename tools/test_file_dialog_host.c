/* Real dialog, directory, browser, data-view and font code. Filesystem and
 * worker completion are controlled so races can be exercised deterministically. */
#define main file_unused_text_suite
#include "test_ui_text_host.c"
#undef main
#include "../userland/libos64/ui_file_dialog.c"
#include "os64/ui_message_box.h"
#include "os64/work.h"
#include "os64/date.h"
#include "os64/conf.h"
#include "os64/slurp.h"
#include <malloc.h>
#include <time.h>

static os64_gui_surface_t native_surface;
static bool native_owned, destroy_refused;
static uint64_t created_flags, focus_target;
static unsigned focus_calls;
static unsigned minimum_calls, size_writes;
static char saved_size[64];
static bool fail_size_write, fail_screen_info;
static uint32_t native_flags, screen_width = 1600, screen_height = 1000;
static os64_gui_rect_t parent_area={12,32,780,600};
static int32_t frame_x,frame_y;

/* Model a fixed title bar and border. Creation and exact sizing fit the
 * frame. Raising a minimum leaves its origin alone. */
static bool fit_frame(uint32_t w,uint32_t h)
{
    uint32_t fw,fh;
    os64_gui_frame_for_content(w,h,0,&fw,&fh);
    if(fw>screen_width || fh>screen_height) return false;
    if(frame_x<0) frame_x=0;
    if(frame_y<0) frame_y=0;
    if((uint32_t)frame_x>screen_width-fw) frame_x=(int32_t)(screen_width-fw);
    if((uint32_t)frame_y>screen_height-fh) frame_y=(int32_t)(screen_height-fh);
    return true;
}

static const char *startup_fonts;
static uint32_t startup_font_size=32;
static void native_resize(uint32_t width, uint32_t height)
{
    free(native_surface.pixels);
    native_surface=(os64_gui_surface_t){calloc((size_t)width*height,4),width,height,width};
    CHECK(native_surface.pixels != NULL);
}
int64_t __wrap_os64_conf_find(const char *name,char *out,size_t cap)
{
    CHECK(!strcmp(name,"file-dialog.conf"));
    if (!*saved_size) return OS64_CONF_NO_FILE;
    snprintf(out,cap,"/config/file-dialog.conf"); return 0;
}
int64_t __wrap_os64_conf_target(const char *name,char *out,size_t cap)
{
    CHECK(!strcmp(name,"file-dialog.conf"));
    snprintf(out,cap,"/config/file-dialog.conf"); return 0;
}
os64_slurp_status_t os64_slurp(const char *path,size_t cap,uint8_t **out,size_t *length)
{
    (void)cap; CHECK(!strcmp(path,"/config/file-dialog.conf"));
    *out=NULL;*length=0;
    char text[96];int n=snprintf(text,sizeof(text),"size = %s\n",saved_size);
    *out=os64_malloc((size_t)n+1);
    if (!*out) return OS64_SLURP_NO_MEMORY;
    memcpy(*out,text,(size_t)n+1);*length=(size_t)n;return OS64_SLURP_OK;
}
int64_t __wrap_os64_conf_create_checked(const char *path,const os64_conf_pair_t *pairs,size_t count,
    bool (*validate)(const char *,size_t,void *),void *user)
{
    CHECK(!strcmp(path,"/config/file-dialog.conf") && count==1 && !strcmp(pairs[0].key,"size"));
    char text[96];int n=snprintf(text,sizeof(text),"size = %s\n",pairs[0].value);
    CHECK(validate(text,(size_t)n,user));
    ++size_writes;
    if(fail_size_write)return OS64_CONF_IO_ERROR;
    snprintf(saved_size,sizeof(saved_size),"%s",pairs[0].value);return 0;
}
int64_t __wrap_os64_conf_merge_checked(const char *source,const char *path,const os64_conf_pair_t *pairs,size_t count,
    bool (*validate)(const char *,size_t,void *),void *user)
{
    CHECK(!strcmp(source,path));
    return __wrap_os64_conf_create_checked(path,pairs,count,validate,user);
}
uint64_t file_test_syscall(uint64_t nr,uint64_t a,uint64_t b,uint64_t c,
    uint64_t e,uint64_t f,uint64_t g)
{
    (void)a;(void)c;(void)g;
    switch(nr){
    case SYSCALL_GUI_SCREEN_INFO:
        if(fail_screen_info)return (uint64_t)OS64_GUI_ERR_NOT_RUNNING;
        *(uint32_t *)(uintptr_t)a=screen_width;
        *(uint32_t *)(uintptr_t)b=screen_height;return 0;
    case SYSCALL_GUI_WINDOW_CREATE: {
        /* Match the native guard: it rejects before applying FIT_SCREEN. */
        uint32_t limit=OS64_GUI_WINDOW_DIM_MAX;
        if(screen_width>limit)limit=screen_width;
        if(screen_height>limit)limit=screen_height;
        if(e>limit || f>limit)return (uint64_t)OS64_GUI_ERR_BAD_ARGS;
        CHECK(!native_owned);
        created_flags=g;
        CHECK(g & OS64_GUI_CREATE_FIT_SCREEN);
        if(e>screen_width)e=screen_width;
        if(f>screen_height)f=screen_height;
        frame_x=(int32_t)b;frame_y=(int32_t)c;
        (void)fit_frame(e,f);
        native_resize(e,f);native_flags=0;
        native_owned=true;return 91;
    }
    case SYSCALL_GUI_WINDOW_GET_SURFACE:
        if(!native_surface.pixels)return (uint64_t)-1;
        *(os64_gui_surface_t *)(uintptr_t)b=native_surface;return 0;
    case SYSCALL_GUI_WINDOW_DESTROY:
        if(destroy_refused)return (uint64_t)OS64_GUI_ERR_BUSY;
        if(native_owned)free(native_surface.pixels);
        native_surface=(os64_gui_surface_t){0};native_owned=false;return 0;
    case SYSCALL_GUI_WINDOW_GET_CONTENT_RECT:
        *(os64_gui_rect_t *)(uintptr_t)b=parent_area;return 0;
    case SYSCALL_GUI_WINDOW_GET_STATE:
        *(os64_gui_window_state_t *)(uintptr_t)b=(os64_gui_window_state_t){.flags=native_flags};return 0;
    case SYSCALL_GUI_WINDOW_SET_CONTENT_SIZE:
        if(!fit_frame(b,c))return (uint64_t)OS64_GUI_ERR_SCREEN_FIT;
        native_resize(b,c);
        return 0;
    case SYSCALL_GUI_WINDOW_SET_MIN_SIZE:
        ++minimum_calls;
        if(b>screen_width || c>screen_height)return (uint64_t)OS64_GUI_ERR_BAD_ARGS;
        if(b>native_surface.width || c>native_surface.height)
            native_resize(b>native_surface.width?b:native_surface.width,
                c>native_surface.height?c:native_surface.height);
        return 0;
    case SYSCALL_GUI_WINDOW_FOCUS:
        ++focus_calls;focus_target=a;return 0;
    case SYSCALL_GUI_WINDOW_PUBLISH:
    case SYSCALL_GUI_EVENT_POLL: return 0;
    default: return (uint64_t)-1;
    }
}

int os64_ui_font_follow(os64_ui_t *ui)
{ return startup_fonts ? ui_test_adopt(ui,startup_fonts,startup_font_size) : OS64_FONT_OK; }

void *os64_calloc(size_t n, size_t size)
{ void *p=os64_malloc(n*size); if(p)memset(p,0,n*size); return p; }
size_t os64_malloc_size(const void *p) { return p?malloc_usable_size((void *)p):0; }
int64_t os64_micros(void)
{ struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return t.tv_sec*INT64_C(1000000)+t.tv_nsec/1000; }
void os64_ui_theme_current(os64_ui_theme_t *t, uint64_t *generation)
{
    *t=(os64_ui_theme_t){.pad=6,.gap=6,.button_h=28,.font_w=8,.font_h=16,.checkbox_size=16,
        .panel_bg=0xff202020,.panel_border=0xff888888,.label_fg=0xffeeeeee,
        .button_face=0xff454545,.button_fg=0xffeeeeee,.button_face_hover=0xff606060,
        .field_bg=0xff303030,.field_fg=0xffeeeeee,.field_border=0xff777777,
        .field_border_focus=0xff5599ee,.focus_ring=0xff5599ee,.text_fg=0xffeeeeee,
        .text_bg=0xff303030,.text_sel_bg=0xff3264c8,.text_sel_fg=0xffffffff,
        .menu_bg=0xff202020,.menu_fg=0xffeeeeee,.menu_hi_bg=0xff3264c8,
        .menu_hi_fg=0xffffffff,.menu_sep=0xff888888,.disabled_fg=0xff888888};
    *generation=0;
}
bool os64_ui_theme_session(os64_ui_theme_t *t,uint64_t *g,uint64_t hint)
{ (void)t;(void)g;(void)hint;return false; }
const char *os64_getenv(const char *key) { return !strcmp(key,"HOME")?"/home":NULL; }
int64_t os64_open(const char *path,const char *mode)
{ (void)path;CHECK(!mode || !strcmp(mode,"r"));return -1; }
int64_t os64_read(int32_t h,void *p,size_t n) { (void)h;(void)p;(void)n;return -1; }
int64_t os64_write(int32_t h,const void *p,size_t n) { (void)h;(void)p;return n; }
int64_t os64_close(int32_t h) { (void)h;return 0; }
int64_t os64_localtime(int64_t epoch,os64_date_t *out)
{ (void)epoch;memset(out,0,sizeof(*out));out->year=2026;out->month=10;out->day=19;return 0; }
size_t os64_strftime(char *out,size_t cap,const char *format,const os64_date_t *date)
{ (void)format;(void)date;return snprintf(out,cap,"2026-10-19 12:00"); }

typedef struct { char path[256]; bool dir; } fs_entry;
static fs_entry files[32];
static size_t file_count, dir_cursor;
static char open_dir[256];
static bool fail_stat, fail_mkdir;
static unsigned mkdir_calls;
static void add_file(const char *path,bool dir)
{ snprintf(files[file_count].path,256,"%s",path);files[file_count++].dir=dir; }
int64_t os64_stat(const char *path,os64_dirent_t *out)
{
    if(fail_stat)return -1;
    for(size_t i=0;i<file_count;++i)if(!strcmp(files[i].path,path)){
        memset(out,0,sizeof(*out));out->flags=files[i].dir?OS64_DE_DIR:0;
        const char *leaf=strrchr(path,'/');snprintf(out->name,sizeof(out->name),"%s",leaf?leaf+1:path);
        return 0;
    }
    return -1;
}
int64_t os64_opendir(const char *path)
{
    os64_dirent_t e;
    if(os64_stat(path,&e) || !(e.flags&OS64_DE_DIR))return -1;
    snprintf(open_dir,sizeof(open_dir),"%s",path);dir_cursor=0;return 10;
}
int64_t os64_readdir(int32_t h,os64_dirent_t *out)
{
    CHECK(h==10);
    size_t n=strlen(open_dir);
    while(dir_cursor<file_count){
        fs_entry *e=&files[dir_cursor++];
        if(strncmp(e->path,open_dir,n))continue;
        const char *leaf=e->path+n;
        if(n>1){if(*leaf!='/')continue;++leaf;}
        if(!*leaf || strchr(leaf,'/'))continue;
        memset(out,0,sizeof(*out));out->flags=e->dir?OS64_DE_DIR:0;
        snprintf(out->name,sizeof(out->name),"%s",leaf);return 1;
    }
    return 0;
}
int64_t os64_mkdir(const char *path)
{
    ++mkdir_calls;
    os64_dirent_t e;
    if(fail_mkdir || !os64_stat(path,&e))return -1;
    add_file(path,true);return 0;
}

struct os64_work_pool {
    uint64_t next;
    struct { os64_work_id_t id; os64_work_t work; int64_t rc; void *product; } slots[8];
};
static bool not_cancelled(void *ctx) { (void)ctx;return false; }
os64_work_pool_t *os64_work_pool_create_named(int32_t n,size_t cap,int64_t win,uint32_t bit,const char *prefix)
{ (void)prefix;(void)n;(void)cap;(void)win;(void)bit;return os64_calloc(1,sizeof(os64_work_pool_t)); }
os64_work_id_t os64_work_submit(os64_work_pool_t *p,const os64_work_t *work)
{
    for(size_t i=0;i<8;++i)if(!p->slots[i].id){
        p->slots[i].work=*work;p->slots[i].id=++p->next;
        p->slots[i].rc=work->run(work->job,not_cancelled,NULL,&p->slots[i].product);
        return p->slots[i].id;
    }
    return 0;
}
void os64_work_cancel(os64_work_pool_t *p,os64_work_id_t id)
{
    for(size_t i=0;i<8;++i)if(p->slots[i].id==id){
        p->slots[i].work.release(p->slots[i].work.job,p->slots[i].product);
        memset(&p->slots[i],0,sizeof(p->slots[i]));
    }
}
bool os64_work_reap(os64_work_pool_t *p,os64_work_id_t *id,int64_t *rc,void **job,void **product)
{
    for(size_t i=0;i<8;++i)if(p->slots[i].id){
        *id=p->slots[i].id;*rc=p->slots[i].rc;*job=p->slots[i].work.job;
        *product=p->slots[i].product;memset(&p->slots[i],0,sizeof(p->slots[i]));return true;
    }
    return false;
}
int64_t os64_work_pool_error(os64_work_pool_t *p) { return p?0:-1; }
void os64_work_pool_destroy(os64_work_pool_t *p)
{ if(!p)return;for(size_t i=0;i<8;++i)if(p->slots[i].id)os64_work_cancel(p,p->slots[i].id);os64_free(p); }

static os64_ui_file_dialog_t *dialog_new(os64_ui_file_mode_t mode)
{
    os64_ui_file_dialog_t *d=calloc(1,sizeof(*d));CHECK(d!=NULL);
    d->mode=mode;d->window=1;
    d->draw.surf=(os64_gui_surface_t){calloc(880u*700u,4),880,700,880};
    native_surface=d->draw.surf;
    os64_ui_file_options_t options={.mode=mode,.offer_association=true,.filename=mode==OS64_UI_FILE_SAVE?"download.html":NULL};
    os64_ui_init(&d->ui,&d->draw);
    CHECK(file_compose(d,&options)==OS64_UI_OK);
    CHECK(os64_browser_navigate(d->browser,"/home")==OS64_UI_OK);
    os64_ui_file_dialog_update(d);
    CHECK(!strcmp(os64_browser_location(d->browser),"/home"));
    return d;
}
static void dialog_free(os64_ui_file_dialog_t *d)
{
    os64_browser_destroy(d->browser);
    CHECK(os64_ui_font_release(&d->ui)==OS64_FONT_OK);
    free(d->draw.surf.pixels);free(d);native_surface=(os64_gui_surface_t){0};
}
static void input(os64_ui_file_dialog_t *d,const char *name)
{ os64_ui_textfield_set(&d->ui,&d->name,name);file_submit(d); }
static void key(os64_ui_file_dialog_t *d,char ascii,uint8_t scan,uint8_t mods)
{
    os64_gui_event_t e={.type=OS64_GUI_EVENT_KEY_DOWN};
    e.key.ascii=ascii;e.key.scancode=scan;e.key.modifiers=mods;
    os64_ui_file_dialog_event(d,&e);
    e.type=OS64_GUI_EVENT_KEY_UP;os64_ui_file_dialog_event(d,&e);
}
static uint64_t id_named(os64_ui_file_dialog_t *d,const char *name)
{
    const os64_directory_t *dir=os64_browser_directory(d->browser);
    for(size_t i=0;i<os64_directory_count(dir);++i){
        const os64_directory_entry_t *e=os64_directory_at(dir,i);
        if(!strcmp(e->entry.name,name))return e->id;
    }
    CHECK(false);return 0;
}
static void save_tests(void)
{
    current="Save";
    os64_ui_file_dialog_t *d=dialog_new(OS64_UI_FILE_SAVE);
    input(d,"");CHECK(d->result==OS64_UI_FILE_PENDING);
    input(d,"/missing/new.txt");CHECK(d->result==OS64_UI_FILE_PENDING);
    input(d,"bad\nname");CHECK(d->result==OS64_UI_FILE_PENDING);
    input(d,"existing.txt/");CHECK(d->result==OS64_UI_FILE_PENDING);
    input(d,"existing.txt");CHECK(d->confirm && !strcmp(d->pending_path,"/home/existing.txt"));
    CHECK(d->ui.focus==&d->keep && !os64_ui_widget_enabled(&d->name.w));
    key(d,'\n',0x1c,0);CHECK(!d->confirm && d->result==OS64_UI_FILE_PENDING);
    input(d,"existing.txt");key(d,27,0x01,0);CHECK(!d->confirm && d->result==OS64_UI_FILE_PENDING);
    input(d,"existing.txt");
    files[2].dir=true;
    file_clicked(&d->replace,d);CHECK(!d->confirm && d->result==OS64_UI_FILE_PENDING);
    files[2].dir=false;
    input(d,"existing.txt");file_clicked(&d->replace,d);
    CHECK(d->result==OS64_UI_FILE_ACCEPTED && d->replace_existing);
    CHECK(!strcmp(d->path,"/home/existing.txt"));
    key(d,27,0x01,0);CHECK(d->result==OS64_UI_FILE_ACCEPTED);
    dialog_free(d);
    d=dialog_new(OS64_UI_FILE_SAVE);
    fail_stat=true;input(d,"new.txt");CHECK(d->result==OS64_UI_FILE_PENDING);fail_stat=false;
    input(d,"folder");CHECK(os64_browser_loading(d->browser));
    input(d,"too-soon.txt");CHECK(d->result==OS64_UI_FILE_PENDING);
    os64_ui_file_dialog_update(d);
    CHECK(!strcmp(os64_browser_location(d->browser),"/home/folder"));
    input(d,"../fresh.txt");CHECK(d->result==OS64_UI_FILE_ACCEPTED && !d->replace_existing);
    CHECK(!strcmp(d->path,"/home/fresh.txt"));dialog_free(d);
}
static void open_tests(void)
{
    current="Open";
    os64_ui_file_dialog_t *d=dialog_new(OS64_UI_FILE_OPEN);
    input(d,"missing.txt");CHECK(d->result==OS64_UI_FILE_PENDING);
    input(d,"existing.txt/");CHECK(d->result==OS64_UI_FILE_PENDING);
    input(d,"folder");os64_ui_file_dialog_update(d);
    CHECK(!strcmp(os64_browser_location(d->browser),"/home/folder") && !*d->name.buf);
    input(d,"/home/existing.txt");CHECK(d->result==OS64_UI_FILE_ACCEPTED && !d->replace_existing);
    dialog_free(d);
    d=dialog_new(OS64_UI_FILE_OPEN);
    os64_ui_set_focus(&d->ui,&d->browser_ui.details.w);
    key(d,0,0x4f,0);
    CHECK(!strcmp(d->name.buf,"existing.txt"));
    key(d,'\n',0x1c,0);
    CHECK(d->result==OS64_UI_FILE_ACCEPTED && !strcmp(d->path,"/home/existing.txt"));
    dialog_free(d);
    d=dialog_new(OS64_UI_FILE_OPEN);
    key(d,27,0x01,0);CHECK(d->result==OS64_UI_FILE_CANCELLED && !*d->path);dialog_free(d);
}
static void folder_tests(void)
{
    current="New folder";
    os64_ui_file_dialog_t *d=dialog_new(OS64_UI_FILE_SAVE);
    file_clicked(&d->new_folder,d);CHECK(d->making_folder && d->ui.focus==&d->folder.w);
    os64_ui_textfield_set(&d->ui,&d->folder,"../escape");file_create_folder(d);
    CHECK(d->making_folder && mkdir_calls==0);
    os64_ui_textfield_set(&d->ui,&d->folder,"created");
    fail_mkdir=true;file_create_folder(d);CHECK(d->making_folder);fail_mkdir=false;
    file_create_folder(d);CHECK(!d->making_folder);
    os64_ui_file_dialog_update(d);
    CHECK(!strcmp(os64_browser_location(d->browser),"/home/created"));
    CHECK(!strcmp(d->name.buf,"download.html"));dialog_free(d);
}
static void navigation_tests(void)
{
    current="navigation and selection";
    os64_ui_file_dialog_t *d=dialog_new(OS64_UI_FILE_OPEN);
    key(d,12,0x26,OS64_GUI_MOD_CTRL);CHECK(d->ui.focus==&d->browser_ui.address.w);
    key(d,6,0x21,OS64_GUI_MOD_CTRL);CHECK(d->ui.focus==&d->browser_ui.filter.w);
    key(d,8,0x23,OS64_GUI_MOD_CTRL);CHECK(os64_browser_hidden(d->browser));
    uint64_t id=id_named(d,"existing.txt");
    CHECK(os64_ui_dataview_command(&d->browser_ui.details,OS64_UI_SELECTION_CHOOSE,id,true)==OS64_UI_OK);
    CHECK(os64_ui_dataview_command(&d->browser_ui.details,OS64_UI_SELECTION_ALL,0,false)==OS64_UI_OK);
    file_activate_pending(d);
    CHECK(os64_ui_selection_count(os64_ui_dataview_selection(&d->browser_ui.details))==1);
    uint64_t domain=os64_directory_domain(os64_browser_directory(d->browser));
    d->pending_domain=domain+1;d->pending_id=id;
    os64_ui_file_dialog_update(d);CHECK(d->result==OS64_UI_FILE_PENDING);
    CHECK(os64_browser_navigate(d->browser,"/missing")==OS64_UI_OK);
    os64_ui_file_dialog_update(d);CHECK(!strcmp(os64_browser_location(d->browser),"/home"));
    CHECK(d->result==OS64_UI_FILE_PENDING);
    dialog_free(d);
    d=dialog_new(OS64_UI_FILE_SAVE);
    id=id_named(d,"folder");
    CHECK(os64_ui_dataview_command(&d->browser_ui.details,OS64_UI_SELECTION_CHOOSE,id,true)==OS64_UI_OK);
    os64_ui_dataview_change_t change={.flags=OS64_UI_DATAVIEW_SELECTION,
        .domain=os64_directory_domain(os64_browser_directory(d->browser))};
    file_changed(&d->browser_ui.details,&change,d);
    CHECK(d->selected_folder==id);
    CHECK(os64_browser_filter(d->browser,"existing",false)==OS64_UI_OK);
    file_submit(d);
    CHECK(d->result==OS64_UI_FILE_ACCEPTED && !strcmp(d->path,"/home/download.html"));
    dialog_free(d);
}
static void screenshot(os64_ui_file_dialog_t *d,const char *filename)
{
    if(!filename)return;
    os64_ui_mark_dirty(&d->ui,&d->root);os64_ui_paint(&d->ui);
    FILE *f=fopen(filename,"wb");CHECK(f!=NULL);if(!f)return;
    fprintf(f,"P6\n%u %u\n255\n",d->draw.surf.width,d->draw.surf.height);
    for(size_t y=0;y<d->draw.surf.height;++y)for(size_t x=0;x<d->draw.surf.width;++x){
        uint32_t p=d->draw.surf.pixels[y*d->draw.surf.pitch_px+x];
        unsigned char rgb[]={(unsigned char)(p>>16),(unsigned char)(p>>8),(unsigned char)p};
        fwrite(rgb,1,3,f);
    }
    fclose(f);
}
static void layout_tests(const char *font_dir,const char *shot)
{
    current="fonts and failure recovery";
    os64_ui_file_dialog_t *d=dialog_new(OS64_UI_FILE_SAVE);
    CHECK(ui_test_adopt(&d->ui,font_dir,24)==OS64_FONT_OK);
    CHECK(d->name.w.bounds.w>0 && d->browser_ui.details.w.bounds.h>0);
    screenshot(d,shot);
    size_t refused=0;bool succeeded=false;
    for(long nth=0;nth<1024;++nth){
        os64_gui_rect_t before=d->name.w.bounds;
        d->root.bounds.w=d->root.bounds.w==880?900:880;
        deny_countdown=nth;file_resize(&d->ui);deny_countdown=-1;
        if(d->layout_pending){
            ++refused;CHECK(!memcmp(&before,&d->name.w.bounds,sizeof(before)));
            os64_ui_file_dialog_update(d);CHECK(!d->layout_pending);
        }else succeeded=true;
        if(succeeded)break;
    }
    CHECK(succeeded && refused>0);
    os64_gui_rect_t before=d->name.w.bounds;
    os64_font_set_t *candidate=outline_set(os64_ui_font_context(&d->ui),font_dir,"DejaVuSans.ttf",72);
    CHECK(candidate!=NULL);
    os64_font_consumer_t consumer;os64_ui_font_consumer(&d->ui,&consumer);
    CHECK(os64_font_adopt(candidate,&consumer,1,NULL)!=OS64_FONT_OK);
    CHECK(!memcmp(&before,&d->name.w.bounds,sizeof(before)));
    os64_font_set_release(candidate);dialog_free(d);
}
static void lifecycle_tests(void)
{
    current="window lifetime and allocation failure";
    os64_ui_file_dialog_t *d=calloc(1,sizeof(*d));
    os64_ui_dispatcher_t dispatcher;os64_ui_dispatcher_init(&dispatcher,NULL);
    os64_ui_file_options_t options={.mode=OS64_UI_FILE_SAVE,.directory="/home",.filename="new.txt"};
    CHECK(os64_ui_file_dialog_open(d,&dispatcher,0,&options)==OS64_UI_OK);
    CHECK(d->registered && os64_ui_dispatcher_live(&dispatcher,d->window));
    CHECK(os64_ui_file_dialog_open(d,&dispatcher,0,&options)==OS64_UI_BUSY);
    destroy_refused=true;
    CHECK(os64_ui_file_dialog_close(d)==OS64_UI_ERROR && d->window>0);
    CHECK(os64_ui_dispatcher_turn(&dispatcher,false)>=0);
    destroy_refused=false;
    CHECK(os64_ui_file_dialog_close(d)==OS64_UI_OK && !d->window);
    CHECK(!os64_ui_dispatcher_can_create(&dispatcher));
    CHECK(os64_ui_dispatcher_turn(&dispatcher,false)>=0);
    CHECK(os64_ui_dispatcher_can_create(&dispatcher));
    size_t refused=0;bool success=false;
    for(long nth=0;nth<1024;++nth){
        deny_countdown=nth;
        os64_ui_status_code_t rc=os64_ui_file_dialog_open(d,NULL,0,&options);
        deny_countdown=-1;
        if(rc!=OS64_UI_OK)++refused;else success=true;
        CHECK(os64_ui_file_dialog_close(d)==OS64_UI_OK);
        if(rc==OS64_UI_OK && refused>0)break;
    }
    CHECK(success && refused>0 && !native_owned);
    options.filename="../bad";
    CHECK(os64_ui_file_dialog_open(d,NULL,0,&options)==OS64_UI_INVALID && !d->window);
    free(d);
}
static void resize_event(os64_ui_file_dialog_t *d,uint32_t w,uint32_t h,uint32_t flags,bool user_resize)
{
    uint32_t changed=(w!=native_surface.width?OS64_GUI_PLACEMENT_WIDTH:0) |
        (h!=native_surface.height?OS64_GUI_PLACEMENT_HEIGHT:0);
    native_flags=flags;native_resize(w,h);
    os64_gui_event_t event={.type=OS64_GUI_EVENT_WINDOW_RESIZE};
    os64_ui_file_dialog_event(d,&event);
    if (user_resize && changed) {
        event=(os64_gui_event_t){.type=OS64_GUI_EVENT_WINDOW_PLACEMENT,
            .placement={.width=w,.height=h,.changed=changed}};
        os64_ui_file_dialog_event(d,&event);
    }
    os64_ui_file_dialog_update(d);
}
static void size_tests(const char *font_dir)
{
    current="shared size preference";
    os64_ui_file_dialog_t *d=calloc(1,sizeof(*d));
    os64_ui_file_options_t options={.mode=OS64_UI_FILE_OPEN,.directory="/home"};
    size_writes=0;
    CHECK(os64_ui_file_dialog_open(d,NULL,0,&options)==OS64_UI_OK);
    CHECK(d->draw.surf.width==880 && d->draw.surf.height==700 && size_writes==0);
    resize_event(d,960,760,0,true);
    CHECK(size_writes==1 && !strcmp(saved_size,"960,760"));
    key(d,27,0x01,0);CHECK(d->result==OS64_UI_FILE_CANCELLED);
    CHECK(os64_ui_file_dialog_close(d)==OS64_UI_OK && size_writes==1);
    options.mode=OS64_UI_FILE_SAVE;
    CHECK(os64_ui_file_dialog_open(d,NULL,0,&options)==OS64_UI_OK);
    CHECK(d->draw.surf.width==960 && d->draw.surf.height==760);
    /* Another process publishes a new size while this dialog stays open. */
    strcpy(saved_size,"1100,800");
    resize_event(d,960,760,0,false);
    CHECK(size_writes==1 && !strcmp(saved_size,"1100,800"));
    resize_event(d,1600,1000,OS64_GUI_WINDOW_MAXIMIZED,false);
    resize_event(d,960,760,0,false);
    CHECK(size_writes==1 && !strcmp(saved_size,"1100,800"));
    fail_size_write=true;resize_event(d,1000,780,0,true);fail_size_write=false;
    CHECK(size_writes==2 && !strcmp(saved_size,"1100,800") && d->result==OS64_UI_FILE_PENDING);
    CHECK(os64_ui_file_dialog_close(d)==OS64_UI_OK && size_writes==2);
    CHECK(os64_ui_file_dialog_open(d,NULL,0,&options)==OS64_UI_OK);
    CHECK(d->draw.surf.width==1100 && d->draw.surf.height==800);
    CHECK(os64_ui_file_dialog_close(d)==OS64_UI_OK);
    const char *bad[]={"-1,700","900,0","1000,garbage","1,2,3","99999999999999999999,700","900x700"};
    for(size_t i=0;i<sizeof(bad)/sizeof(*bad);++i){
        strcpy(saved_size,bad[i]);
        CHECK(os64_ui_file_dialog_open(d,NULL,0,&options)==OS64_UI_OK);
        CHECK(d->draw.surf.width==880 && d->draw.surf.height==700);
        CHECK(os64_ui_file_dialog_close(d)==OS64_UI_OK);
    }
    strcpy(saved_size,"32767,32767");
    CHECK(os64_ui_file_dialog_open(d,NULL,0,&options)==OS64_UI_OK);
    CHECK(d->draw.surf.width==screen_width && d->draw.surf.height==screen_height);
    CHECK(os64_ui_file_dialog_close(d)==OS64_UI_OK && size_writes==2);
    strcpy(saved_size,"1,1");startup_fonts=font_dir;
    CHECK(os64_ui_file_dialog_open(d,NULL,0,&options)==OS64_UI_OK);
    CHECK(d->draw.surf.width>400 && d->draw.surf.height>300 && !d->layout_pending);
    CHECK(d->hidden.w.bounds.y<d->accept.bounds.y);
    CHECK(d->name.w.bounds.h>32);
    /* A queued native resize caused by setting the minimum is not a user choice. */
    os64_gui_event_t event={.type=OS64_GUI_EVENT_WINDOW_RESIZE};
    os64_ui_file_dialog_event(d,&event);
    CHECK(size_writes==2 && !strcmp(saved_size,"1,1"));
    CHECK(os64_ui_file_dialog_close(d)==OS64_UI_OK);
    startup_fonts=NULL;saved_size[0]=0;free(d);
}
static void display_size_tests(void)
{
    current="saved size after display change";
    os64_ui_file_dialog_t *d=calloc(1,sizeof(*d));CHECK(d!=NULL);
    const uint32_t displays[][2]={{2560,1440},{1920,1080},{1024,768},{5120,2880}};
    const uint32_t preferences[][2]={{2500,1360},{5000,2700},{800,5000}};
    const os64_ui_file_mode_t modes[]={OS64_UI_FILE_OPEN,OS64_UI_FILE_SAVE};
    unsigned before=size_writes;
    for(size_t p=0;p<sizeof(preferences)/sizeof(*preferences);++p){
        char original[64];
        snprintf(original,sizeof(original),"%u,%u",preferences[p][0],preferences[p][1]);
        strcpy(saved_size,original);
        for(size_t i=0;i<sizeof(displays)/sizeof(*displays);++i){
            screen_width=displays[i][0];screen_height=displays[i][1];
            for(size_t m=0;m<sizeof(modes)/sizeof(*modes);++m){
                os64_ui_file_options_t options={.mode=modes[m],.directory="/home"};
                os64_ui_status_code_t rc=os64_ui_file_dialog_open(d,NULL,0,&options);
                CHECK(rc==OS64_UI_OK);
                if(rc==OS64_UI_OK){
                    CHECK(d->draw.surf.width==(preferences[p][0]<screen_width?preferences[p][0]:screen_width));
                    CHECK(d->draw.surf.height==(preferences[p][1]<screen_height?preferences[p][1]:screen_height));
                    CHECK(!d->layout_pending && d->result==OS64_UI_FILE_PENDING);
                    key(d,27,0x01,0);
                }
                CHECK(os64_ui_file_dialog_close(d)==OS64_UI_OK && !d->window);
                CHECK(size_writes==before && !strcmp(saved_size,original));
            }
        }
    }
    screen_width=1024;screen_height=768;fail_screen_info=true;
    strcpy(saved_size,"5000,2700");
    os64_ui_file_options_t options={.mode=OS64_UI_FILE_OPEN,.directory="/home"};
    CHECK(os64_ui_file_dialog_open(d,NULL,0,&options)==OS64_UI_OK);
    CHECK(d->draw.surf.width==1024 && d->draw.surf.height==768);
    CHECK(os64_ui_file_dialog_close(d)==OS64_UI_OK);
    CHECK(size_writes==before && !strcmp(saved_size,"5000,2700"));
    fail_screen_info=false;screen_width=1600;screen_height=1000;saved_size[0]=0;
    free(d);
}
static void review_resize_tests(const char *font_dir)
{
    current="review: oversized startup font and manual resize from maximized";
    os64_ui_file_dialog_t *d=calloc(1,sizeof(*d));CHECK(d!=NULL);
    unsigned before=size_writes;
    screen_width=640;screen_height=480;
    strcpy(saved_size,"2500,1360");startup_fonts=font_dir;startup_font_size=96;
    for(int mode=0;mode<2;++mode) {
        os64_ui_file_options_t options={.mode=mode?OS64_UI_FILE_OPEN:OS64_UI_FILE_SAVE,.directory="/home"};
        os64_ui_status_code_t rc=os64_ui_file_dialog_open(d,NULL,0,&options);
        CHECK(rc==OS64_UI_OK);
        if(rc==OS64_UI_OK) {
            CHECK(!d->layout_pending && d->name.w.bounds.h<96);
            CHECK(d->accept.bounds.y+d->accept.bounds.h<=(int32_t)d->draw.surf.height);
            CHECK(d->min_width<=640 && d->min_height<=480);
            key(d,27,0x01,0);CHECK(d->result==OS64_UI_FILE_CANCELLED);
        }
        CHECK(os64_ui_file_dialog_close(d)==OS64_UI_OK);
        CHECK(size_writes==before && !strcmp(saved_size,"2500,1360"));
    }
    startup_fonts=NULL;startup_font_size=32;screen_width=1600;screen_height=1000;
    strcpy(saved_size,"960,760");
    os64_ui_file_options_t options={.mode=OS64_UI_FILE_OPEN,.directory="/home"};
    CHECK(os64_ui_file_dialog_open(d,NULL,0,&options)==OS64_UI_OK);
    resize_event(d,1600,1000,OS64_GUI_WINDOW_MAXIMIZED,false);
    resize_event(d,1200,850,0,true); /* WM clears MAXIMIZED before the drag's event. */
    CHECK(size_writes==before+1 && !strcmp(saved_size,"1200,850"));
    key(d,27,0x01,0);
    CHECK(os64_ui_file_dialog_close(d)==OS64_UI_OK);
    options.mode=OS64_UI_FILE_SAVE;
    CHECK(os64_ui_file_dialog_open(d,NULL,0,&options)==OS64_UI_OK);
    CHECK(d->draw.surf.width==1200 && d->draw.surf.height==850);
    resize_event(d,1600,1000,OS64_GUI_WINDOW_MAXIMIZED,false);
    resize_event(d,1200,850,0,false); /* A true restore must not republish stale settings. */
    CHECK(size_writes==before+1);
    CHECK(os64_ui_file_dialog_close(d)==OS64_UI_OK);
    saved_size[0]=0;free(d);
}
static void compact_tests(void)
{
    current="compact and wrapped footer";
    os64_ui_file_dialog_t *d=dialog_new(OS64_UI_FILE_SAVE);
    int32_t top=d->browser_area.bounds.h;
    CHECK(d->new_folder.bounds.y==d->accept.bounds.y);
    CHECK(d->new_folder.bounds.x+d->new_folder.bounds.w<d->cancel.bounds.x);
    CHECK(d->cancel.bounds.x<d->accept.bounds.x);
    CHECK(d->message.bounds.h==0);
    input(d,"existing.txt");os64_ui_file_dialog_update(d);
    CHECK(d->confirm && d->message.bounds.h>0 && d->browser_area.bounds.h<top);
    file_cancel_prompt(d);os64_ui_file_dialog_update(d);
    CHECK(d->browser_area.bounds.h==top && d->message.bounds.h==0);
    d->root.bounds.w=d->min_width;
    file_resize(&d->ui);
    CHECK(!d->layout_pending && d->new_folder.bounds.y<d->accept.bounds.y);
    CHECK(d->new_folder.bounds.x+d->new_folder.bounds.w<=d->root.bounds.w);
    CHECK(d->name.w.bounds.w>0 && d->accept.bounds.y+d->accept.bounds.h<=d->root.bounds.h);
    dialog_free(d);
}
static void dialog_click(os64_ui_file_dialog_t *d,os64_ui_widget_t *w)
{
    os64_gui_event_t event={.type=OS64_GUI_EVENT_MOUSE_BUTTON_DOWN};
    event.mouse.x=w->bounds.x+w->bounds.w/2;
    event.mouse.y=w->bounds.y+w->bounds.h/2;
    event.mouse.button=OS64_GUI_MOUSE_LEFT;
    os64_ui_file_dialog_event(d,&event);
    os64_ui_file_dialog_update(d);
    event.type=OS64_GUI_EVENT_MOUSE_BUTTON_UP;
    os64_ui_file_dialog_event(d,&event);
    os64_ui_file_dialog_update(d);
}
static void application_tests(const char *font_dir)
{
    current="compact application picker";
    os64_ui_file_dialog_t *d=dialog_new(OS64_UI_FILE_APPLICATION);
    CHECK(d->name.w.hidden && d->name_label.hidden && d->hidden.w.hidden && d->new_folder.hidden);
    CHECK(!d->remember.w.hidden && !d->remember.checked && d->ui.focus==&d->browser_ui.details.w);
    for(int i=0;i<OS64_UI_BROWSER_PARTS;++i)
        CHECK(d->browser_ui.visible[i]==(i<=OS64_UI_BROWSER_ADDRESS));
    key(d,6,0x21,OS64_GUI_MOD_CTRL);CHECK(d->ui.focus!=&d->browser_ui.filter.w);
    key(d,8,0x23,OS64_GUI_MOD_CTRL);CHECK(!os64_browser_hidden(d->browser));
    key(d,12,0x26,OS64_GUI_MOD_CTRL);CHECK(d->ui.focus==&d->browser_ui.address.w);
    CHECK(ui_test_adopt(&d->ui,font_dir,24)==OS64_FONT_OK);
    CHECK(d->remember.w.bounds.x+d->remember.w.bounds.w<d->cancel.bounds.x);
    d->root.bounds.w=d->min_width;file_resize(&d->ui);
    CHECK(!d->layout_pending && d->remember.w.bounds.y<d->cancel.bounds.y);
    CHECK(d->cancel.bounds.y+d->cancel.bounds.h<=d->root.bounds.h);
    uint64_t id=id_named(d,"existing.txt");
    CHECK(os64_ui_dataview_command(&d->browser_ui.details,OS64_UI_SELECTION_CHOOSE,id,true)==OS64_UI_OK);
    os64_ui_file_dialog_update(d);CHECK(!d->accept.disabled);
    CHECK(os64_ui_dataview_command(&d->browser_ui.details,OS64_UI_SELECTION_CLEAR,0,false)==OS64_UI_OK);
    os64_ui_file_dialog_update(d);CHECK(d->accept.disabled && !*d->name.buf);
    id=id_named(d,"folder");
    CHECK(os64_ui_dataview_command(&d->browser_ui.details,OS64_UI_SELECTION_CHOOSE,id,true)==OS64_UI_OK);
    file_submit(d);os64_ui_file_dialog_update(d);
    CHECK(!strcmp(os64_browser_location(d->browser),"/home/folder"));
    key(d,0,0x48,OS64_GUI_MOD_ALT);os64_ui_file_dialog_update(d);
    CHECK(!strcmp(os64_browser_location(d->browser),"/home"));
    CHECK(os64_browser_navigate(d->browser,"/missing")==OS64_UI_OK);
    os64_ui_file_dialog_update(d);CHECK(d->browser_ui.visible[OS64_UI_BROWSER_STATUS]);
    CHECK(os64_browser_refresh(d->browser)==OS64_UI_OK);
    os64_ui_file_dialog_update(d);CHECK(!d->browser_ui.visible[OS64_UI_BROWSER_STATUS]);
    id=id_named(d,"existing.txt");
    CHECK(os64_ui_dataview_command(&d->browser_ui.details,OS64_UI_SELECTION_CHOOSE,id,true)==OS64_UI_OK);
    os64_ui_file_dialog_update(d);
    dialog_click(d,&d->remember.w);CHECK(d->remember.checked);
    dialog_click(d,&d->accept);
    CHECK(d->result==OS64_UI_FILE_ACCEPTED && d->remember_association && !strcmp(d->path,"/home/existing.txt"));
    dialog_free(d);
    d=dialog_new(OS64_UI_FILE_APPLICATION);d->offer_association=false;file_controls(d);file_resize(&d->ui);
    CHECK(d->remember.w.hidden && !d->layout_pending);dialog_free(d);
}
static bool placement_pending;
static unsigned placement_filtered;
static int64_t placement_poll(void *user,int64_t win,os64_gui_event_t *event)
{
    (void)user;(void)win;
    if (!placement_pending) return 0;
    placement_pending=false;
    *event=(os64_gui_event_t){.type=OS64_GUI_EVENT_WINDOW_PLACEMENT,
        .placement={.width=950,.changed=OS64_GUI_PLACEMENT_WIDTH}};
    return 1;
}
static bool placement_menu(os64_ui_t *ui,const os64_gui_event_t *event)
{ (void)ui;(void)event;++placement_filtered;return true; }
static void placement_command(void *user,const os64_gui_event_t *event)
{ (void)user;(void)event;++placement_filtered; }
static void placement_dispatch_tests(void)
{
    current="placement precedes root/modal filters";
    os64_ui_file_dialog_t *d=calloc(1,sizeof(*d));CHECK(d!=NULL);
    os64_ui_file_options_t options={.mode=OS64_UI_FILE_OPEN,.directory="/home"};
    saved_size[0]=0;
    CHECK(os64_ui_file_dialog_open(d,NULL,0,&options)==OS64_UI_OK);
    unsigned before=size_writes;
    os64_ui_widget_t *root=d->ui.root;d->ui.root=NULL;
    os64_gui_event_t event={.type=OS64_GUI_EVENT_WINDOW_PLACEMENT,
        .placement={.height=710,.changed=OS64_GUI_PLACEMENT_HEIGHT}};
    CHECK(os64_ui_dispatch(&d->ui,&event));
    CHECK(size_writes==before+1 && !strcmp(saved_size,"880,710"));
    os64_ui_dispatcher_t dispatcher;
    os64_ui_window_backend_t backend={.poll=placement_poll};
    os64_ui_dispatcher_init(&dispatcher,&backend);
    CHECK(os64_ui_dispatcher_add(&dispatcher,d->window,&d->ui,placement_command,NULL,NULL)==OS64_UI_OK);
    d->ui.menu_event=placement_menu;placement_pending=true;placement_filtered=0;
    CHECK(os64_ui_dispatcher_turn(&dispatcher,false)==1);
    CHECK(size_writes==before+2 && !strcmp(saved_size,"950,710") && !placement_filtered);
    d->ui.menu_event=NULL;d->ui.root=root;
    CHECK(os64_ui_file_dialog_close(d)==OS64_UI_OK);
    saved_size[0]=0;free(d);
}
static int64_t message_target;
static unsigned parent_backlog;
static os64_gui_event_t message_event;
static int64_t message_poll(void *user,int64_t handle,os64_gui_event_t *e)
{
    (void)user;
    if(handle==1 && parent_backlog) {
        parent_backlog--;
        *e=(os64_gui_event_t){.type=OS64_GUI_EVENT_MOUSE_BUTTON_DOWN};
        return 1;
    }
    if(handle!=message_target) return 0;
    *e=message_event;
    message_target=0;
    return 1;
}
static void deliver(os64_ui_dispatcher_t *d,int64_t handle,os64_gui_event_t e)
{
    message_target=handle;
    message_event=e;
    CHECK(os64_ui_dispatcher_turn(d,false)==1 && !message_target);
}
static void message_tests(const char *fonts)
{
    current="message box validation and modal dispatch";
    os64_ui_dispatcher_t d;
    os64_ui_dispatcher_init(&d,NULL);
    d.native.poll=message_poll;
    os64_ui_t parent={.menu_event=placement_menu};
    CHECK(!os64_ui_dispatcher_add(&d,1,&parent,placement_command,NULL,NULL));
    CHECK(!os64_ui_dispatcher_add(&d,2,NULL,placement_command,NULL,NULL));
    os64_ui_message_box_t *box=NULL,*second=NULL;
    char label[]="Commit";
    os64_ui_message_options_t opts={
        .title="Transaction", .message="An open transaction needs a decision.",
        .detail="Commit the changes to fruit.db or roll them back before closing.",
        .buttons=OS64_UI_MESSAGE_CUSTOM,.labels={label,"Roll Back","Cancel"},
        .icon=OS64_UI_MESSAGE_WARNING
    };
    CHECK(os64_ui_message_box_open(&box,&d,1,&opts)==OS64_UI_INVALID && !box);
    opts.cancel=OS64_UI_REPLY_THIRD;
    opts.initial=OS64_UI_REPLY_YES;
    CHECK(os64_ui_message_box_open(&box,&d,1,&opts)==OS64_UI_INVALID && !box);
    opts.initial=OS64_UI_REPLY_PENDING;
    opts.labels[1]=NULL;
    CHECK(os64_ui_message_box_open(&box,&d,1,&opts)==OS64_UI_INVALID && !box);
    opts.labels[1]="Roll Back";
    CHECK(os64_ui_message_box_open(&box,&d,99,&opts)==OS64_UI_INVALID && !box);
    d.dispatching=true;
    CHECK(os64_ui_message_box_open(&box,&d,1,&opts)==OS64_UI_BUSY && !box);
    d.dispatching=false;
    ui_test_deny_all=true;
    CHECK(os64_ui_message_box_open(&box,&d,1,&opts)==OS64_UI_NO_MEMORY && !box);
    ui_test_deny_all=false;
    startup_fonts=fonts;
    CHECK(!os64_ui_message_box_open(&box,&d,1,&opts) && box);
    CHECK((created_flags & OS64_GUI_CREATE_OWNER_MASK)==(UINT64_C(1)<<OS64_GUI_CREATE_OWNER_SHIFT));
    uint64_t policy=OS64_GUI_CREATE_MODAL|OS64_GUI_WINDOW_NO_RESIZE|OS64_GUI_WINDOW_NO_MAXIMIZE;
    CHECK((created_flags&policy)==policy && !(created_flags&OS64_GUI_WINDOW_PINNED));
    CHECK(os64_gui_modal_create("bad",65537,0,0,300,160,0)==OS64_GUI_ERR_BAD_ARGS);
    CHECK(!os64_ui_message_box_result(box));
    CHECK(os64_ui_message_box_open(&second,&d,1,&opts)==OS64_UI_BUSY && !second);
    CHECK(os64_ui_message_box_open(&second,&d,91,&opts)==OS64_UI_BUSY && !second);
    CHECK(os64_ui_dispatcher_destroy(&d,1)==OS64_GUI_ERR_BUSY);
    os64_ui_t *ui=d.entries[2].ui;
    CHECK(ui && ui->focus && !strcmp(ui->focus->text,"Cancel"));
    CHECK(ui->font!=NULL && ui->focus->bounds.y+ui->focus->bounds.h<=(int)native_surface.height);
    CHECK(os64_ui_font_row_height(ui,OS64_FONT_ROLE_UI)>16);
    CHECK(!ui_test_adopt(ui,fonts,18));
    os64_gui_rect_t good=ui->focus->bounds;
    CHECK(ui_test_adopt(ui,fonts,96)!=OS64_FONT_OK);
    CHECK(!memcmp(&good,&ui->focus->bounds,sizeof(good)));
    label[0]='X';
    placement_filtered=0;
    const unsigned blocked[]={OS64_GUI_EVENT_KEY_DOWN,OS64_GUI_EVENT_KEY_UP,
        OS64_GUI_EVENT_MOUSE_BUTTON_DOWN,OS64_GUI_EVENT_MOUSE_BUTTON_UP,
        OS64_GUI_EVENT_MOUSE_MOVE,OS64_GUI_EVENT_MOUSE_WHEEL,OS64_GUI_EVENT_POINTER_STATE,
        OS64_GUI_EVENT_WINDOW_CLOSE,OS64_GUI_EVENT_SETTINGS};
    unsigned old_focus_calls=focus_calls;
    os64_ui_widget_t hovered={.hovered=true};
    parent.hover=&hovered;
    for(size_t i=0;i<sizeof(blocked)/sizeof(*blocked);i++)
        deliver(&d,1,(os64_gui_event_t){.type=blocked[i]});
    CHECK(!parent.hover && !hovered.hovered && focus_calls==old_focus_calls);
    deliver(&d,1,(os64_gui_event_t){.type=OS64_GUI_EVENT_ACTIVATE});
    CHECK(focus_calls==old_focus_calls+1 && focus_target==1);
    CHECK(!placement_filtered);
    deliver(&d,1,(os64_gui_event_t){.type=OS64_GUI_EVENT_DOORBELL});
    deliver(&d,1,(os64_gui_event_t){.type=OS64_GUI_EVENT_WINDOW_RESIZE});
    deliver(&d,2,(os64_gui_event_t){.type=OS64_GUI_EVENT_KEY_DOWN});
    CHECK(placement_filtered==3);
    os64_gui_event_t tab={.type=OS64_GUI_EVENT_KEY_DOWN,.key={.ascii='\t',.scancode=15}};
    deliver(&d,91,tab);
    CHECK(!strcmp(ui->focus->text,"Commit"));
    tab.key.modifiers=OS64_GUI_MOD_SHIFT;
    deliver(&d,91,tab);
    CHECK(!strcmp(ui->focus->text,"Cancel"));
    os64_gui_event_t enter={.type=OS64_GUI_EVENT_KEY_DOWN,.key={.ascii='\r',.scancode=28}};
    deliver(&d,91,enter);
    CHECK(!os64_ui_message_box_result(box));
    enter.type=OS64_GUI_EVENT_KEY_UP;
    deliver(&d,91,enter);
    CHECK(os64_ui_message_box_result(box)==OS64_UI_REPLY_THIRD);
    destroy_refused=true;
    CHECK(os64_ui_message_box_close(&box)==OS64_UI_ERROR && box);
    deliver(&d,1,(os64_gui_event_t){.type=OS64_GUI_EVENT_WINDOW_CLOSE});
    CHECK(placement_filtered==3 && os64_ui_message_box_result(box)==OS64_UI_REPLY_THIRD);
    destroy_refused=false;
    CHECK(!os64_ui_message_box_close(&box) && !box && !native_owned);
    CHECK(!os64_ui_message_box_close(&box));
    CHECK(os64_ui_message_box_open(&box,&d,1,&opts)==OS64_UI_BUSY);
    deliver(&d,1,(os64_gui_event_t){.type=OS64_GUI_EVENT_WINDOW_CLOSE});
    CHECK(placement_filtered==4);
    startup_fonts=NULL;
    current="message box standard choices, close and escape";
    opts=(os64_ui_message_options_t){.title="Question",.message="Save changes?"};
    const os64_ui_reply_t expected[]={OS64_UI_REPLY_OK,OS64_UI_REPLY_CANCEL,OS64_UI_REPLY_NO,
                                     OS64_UI_REPLY_CANCEL,OS64_UI_REPLY_CANCEL};
    for(unsigned i=0;i<5;i++) {
        opts.buttons=i;
        opts.icon=i;
        CHECK(!os64_ui_message_box_open(&box,&d,1,&opts));
        os64_gui_event_t esc={.type=OS64_GUI_EVENT_KEY_DOWN,.key={.ascii=27,.scancode=1}};
        if(i%2) esc.type=OS64_GUI_EVENT_WINDOW_CLOSE;
        deliver(&d,91,esc);
        CHECK(os64_ui_message_box_result(box)==expected[i]);
        CHECK(!os64_ui_message_box_close(&box) && !box);
        CHECK(os64_ui_dispatcher_turn(&d,false)==0);
    }
    opts.initial=OS64_UI_REPLY_RETRY;
    CHECK(!os64_ui_message_box_open(&box,&d,1,&opts));
    ui=d.entries[2].ui;
    CHECK(!strcmp(ui->focus->text,"Retry"));
    os64_gui_rect_t r=ui->focus->bounds;
    os64_gui_event_t mouse={.type=OS64_GUI_EVENT_MOUSE_BUTTON_DOWN,
        .mouse={.x=r.x+4,.y=r.y+4,.button=OS64_GUI_MOUSE_LEFT}};
    deliver(&d,91,mouse);
    mouse.type=OS64_GUI_EVENT_MOUSE_BUTTON_UP;
    deliver(&d,91,mouse);
    deliver(&d,91,(os64_gui_event_t){.type=OS64_GUI_EVENT_WINDOW_CLOSE});
    CHECK(os64_ui_message_box_result(box)==OS64_UI_REPLY_RETRY);
    CHECK(!os64_ui_message_box_close(&box));
    CHECK(!os64_ui_dispatcher_turn(&d,false));
    current="a reply must not release queued parent commands";
    CHECK(!os64_ui_message_box_open(&box,&d,1,&opts));
    parent_backlog=OS64_UI_DISPATCH_BUDGET+5;
    message_target=91;
    message_event=(os64_gui_event_t){.type=OS64_GUI_EVENT_WINDOW_CLOSE};
    CHECK(os64_ui_dispatcher_turn(&d,false)==OS64_UI_DISPATCH_BUDGET);
    CHECK(parent_backlog && os64_ui_message_box_result(box)==OS64_UI_REPLY_CANCEL);
    CHECK(os64_ui_message_box_close(&box)==OS64_UI_BUSY && box);
    CHECK(os64_ui_dispatcher_turn(&d,false)==6 && placement_filtered==4);
    CHECK(!os64_ui_message_box_close(&box) && !box);
    CHECK(!os64_ui_dispatcher_turn(&d,false));
    current="wrap unbroken text and reject invalid inputs";
    char long_text[514];
    memset(long_text,'a',513); long_text[513]=0;
    opts.message=long_text;
    CHECK(os64_ui_message_box_open(&box,&d,1,&opts)==OS64_UI_LIMIT && !box);
    long_text[512]=0;
    CHECK(!os64_ui_message_box_open(&box,&d,1,&opts));
    size_t shown=0;
    for(os64_ui_widget_t *w=d.entries[2].ui->root->first_child;w;w=w->next_sibling)
        if(w->text && !w->focusable) shown+=strlen(w->text);
    CHECK(shown==512);
    CHECK(!os64_ui_message_box_close(&box) && !box);
    CHECK(!os64_ui_dispatcher_turn(&d,false));
    current="fit wrapped text and reply buttons above the bottom edge";
    screen_width=1024;screen_height=768;
    parent_area=(os64_gui_rect_t){700,500,300,250};
    opts.detail=long_text;
    CHECK(!os64_ui_message_box_open(&box,&d,1,&opts));
    r=d.entries[2].ui->focus->bounds;
    CHECK(native_surface.height>188);
    CHECK(frame_y+OS64_GUI_TITLEBAR_HEIGHT+r.y+r.h<=(int32_t)screen_height);
    CHECK(frame_y+OS64_GUI_TITLEBAR_HEIGHT+native_surface.height+OS64_GUI_BORDER_WIDTH<=screen_height);
    CHECK(!os64_ui_message_box_close(&box) && !box);
    CHECK(!os64_ui_dispatcher_turn(&d,false));
    current="refuse an oversized prompt without gating the parent";
    screen_height=240;
    CHECK(os64_ui_message_box_open(&box,&d,1,&opts)==OS64_UI_LIMIT && !box && !native_owned);
    CHECK(!os64_ui_dispatcher_turn(&d,false));
    screen_height=768;
    current="fit wide captions at the right edge without shrinking the height";
    os64_ui_message_options_t wide={.title="Question",.message="Continue?",
        .buttons=OS64_UI_MESSAGE_CUSTOM,.cancel=OS64_UI_REPLY_THIRD,
        .labels={"Save a copy of this script","Discard","Cancel"}};
    CHECK(!os64_ui_message_box_open(&box,&d,1,&wide));
    CHECK(native_surface.width>520 && native_surface.height==156);
    CHECK(frame_x+native_surface.width+2*OS64_GUI_BORDER_WIDTH<=screen_width);
    CHECK(!os64_ui_message_box_close(&box) && !box);
    CHECK(!os64_ui_dispatcher_turn(&d,false));
    screen_width=1600;screen_height=1000;
    parent_area=(os64_gui_rect_t){12,32,780,600};
    opts.detail=NULL;
    current="reject invalid input";
    opts.message="Invalid\ninput";
    CHECK(os64_ui_message_box_open(&box,&d,1,&opts)==OS64_UI_INVALID && !box);
    opts.message="Try again?";
    current="no choice on a failed open";
    screen_width=160;
    destroy_refused=true;
    CHECK(os64_ui_message_box_open(&box,&d,1,&opts)==OS64_UI_LIMIT && box);
    CHECK(!os64_ui_message_box_result(box) && !os64_ui_dispatcher_live(&d,91));
    destroy_refused=false;
    CHECK(!os64_ui_message_box_close(&box) && !box && !native_owned);
    screen_width=1600;
}

int main(int argc,char **argv)
{
    add_file("/",true);add_file("/home",true);add_file("/home/existing.txt",false);
    add_file("/home/folder",true);add_file("/home/.hidden",false);
    save_tests();open_tests();folder_tests();navigation_tests();lifecycle_tests();
    compact_tests();size_tests(argc>1?argv[1]:"userland/libfreetype/fixtures");
    display_size_tests();
    placement_dispatch_tests();
    application_tests(argc>1?argv[1]:"userland/libfreetype/fixtures");
    review_resize_tests(argc>1?argv[1]:"userland/libfreetype/fixtures");
    layout_tests(argc>1?argv[1]:"userland/libfreetype/fixtures",argc>2?argv[2]:NULL);
    message_tests(argc>1?argv[1]:"userland/libfreetype/fixtures");
    printf("file dialogs and message boxes: %lu checks, %d failures\n",checks,failures);
    return failures?1:0;
}
