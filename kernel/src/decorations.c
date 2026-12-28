#include "decorations.h"
#include "os64/decoration.h"
#include "gui/gui_internal.h"
#include "gui/window.h"
#include "gui/switcher.h"
#include "memory/kmalloc.h"
#include "memory/memcpy.h"
#include "memory/memset.h"

struct decoration_pending {
    spinlock_t lock;
    bool busy, switcher;
    uint8_t *bytes;
    size_t length, used;
    uint64_t expected;
};
static uint64_t s_generation, s_fingerprint;
static uint32_t s_bytes;

static os64_switcher_status_t s_switcher = {
    .version = OS64_SWITCHER_VERSION, .flags = OS64_SWITCHER_ICONS
};

decoration_pending_t *decorations_begin(bool switcher)
{
    decoration_pending_t *p=kmalloc_try(sizeof(*p));
    if (p) { memset(p,0,sizeof(*p)); p->switcher=switcher; }
    return p;
}

void decorations_discard(decoration_pending_t *p)
{
    /* The file-object pin keeps this close behind its in-flight operations. */
    if (!p) return;
    kfree(p->bytes);
    kfree(p);
}

int decorations_status(char *out, size_t capacity, bool switcher)
{
    if (!out || capacity<OS64_DECOR_STATUS_MAX) return -1;
    uint64_t flags=gui_lock(GUI_LOCK_OTHER);
    if (switcher) {
        memcpy(out,&s_switcher,sizeof(s_switcher));
        gui_unlock(flags);
        return sizeof(s_switcher);
    }
    os64_decor_status_t status={s_generation,s_fingerprint,s_bytes};
    int length=(int)os64_decor_status_write(out,&status);
    gui_unlock(flags);
    return length;
}

// The count is untrusted until it fits both the protocol cap and the
// staged bytes. Validate names here so holds can do a bounded lookup.
static size_t icon_prefix(const os64_switcher_icons_t *icons, size_t length)
{
    if (length<sizeof(*icons) || icons->version!=OS64_SWITCHER_VERSION) return 0;
    size_t prefix=os64_switcher_icon_bytes(icons->count);
    if (!prefix || prefix>length) return 0;
    for (uint32_t i=0;i<icons->count;++i) {
        const char *name=icons->entries[i].name;
        if ((i==0)!=(name[0]==0)) return 0;
        size_t j=0;
        while (j<OS64_SWITCHER_NAME && name[j]) {
            if (name[j]=='/') return 0;
            ++j;
        }
        if (j==OS64_SWITCHER_NAME) return 0;
    }
    return prefix;
}

int decorations_write(decoration_pending_t *p, const void *bytes, size_t length)
{
    if (!p || !bytes || length<sizeof(os64_decor_command_t) ||
        length>sizeof(os64_decor_command_t)+OS64_DECOR_DATA_MAX) return -1;
    os64_decor_command_t cmd;
    memcpy(&cmd,bytes,sizeof(cmd));
    bool options=p->switcher && cmd.command==OS64_SWITCHER_VERSION &&
        length==sizeof(os64_switcher_status_t);
    if (!options && cmd.data_bytes!=length-sizeof(cmd)) return -1;
    uint64_t flags=spinlock_acquire_irqsave(&p->lock);
    if (p->busy) {spinlock_release_irqrestore(&p->lock,flags);return -1;}
    p->busy=true;
    spinlock_release_irqrestore(&p->lock,flags);
    /* busy serializes the complete operation without allocating under a
     * spinlock. A shared descriptor's racing command fails without changing
     * staging. Close waits for the file pin held by this syscall. */
    int result=-1;
    size_t min_prefix=p->switcher ? sizeof(os64_switcher_icons_t) : 0;
    size_t max_prefix=p->switcher ? os64_switcher_icon_bytes(OS64_SWITCHER_ICONS_MAX) : 0;
    if (options && !p->bytes) {
        os64_switcher_status_t next;
        memcpy(&next,bytes,sizeof(next));
        uint64_t saved=gui_lock(GUI_LOCK_OTHER);
        if (!(next.flags & ~OS64_SWITCHER_FLAGS) &&
            next.settings_generation==s_switcher.settings_generation &&
            next.settings_generation!=UINT64_MAX) {
            ++s_switcher.settings_generation;
            s_switcher.flags=next.flags;
            switcher_options_locked(next.flags);
            result=(int)length;
        }
        gui_unlock(saved);
    } else if (cmd.command==OS64_DECOR_BEGIN && !p->bytes && !cmd.offset && !cmd.data_bytes &&
        cmd.total_bytes>=min_prefix+OS64_DECOR_LEGACY_HEADER_BYTES &&
        cmd.total_bytes<=max_prefix+OS64_DECOR_BYTES_MAX) {
        uint8_t *data=kmalloc_try(cmd.total_bytes);
        if (data) {
            p->bytes=data;p->length=cmd.total_bytes;p->used=0;p->expected=cmd.expected_generation;
            result=(int)length;
        }
    } else if (p->bytes && cmd.total_bytes==p->length && cmd.expected_generation==p->expected &&
        cmd.offset==p->used) {
        if (cmd.command==OS64_DECOR_DATA && cmd.data_bytes && cmd.data_bytes<=p->length-p->used) {
            memcpy(p->bytes+p->used,(const uint8_t *)bytes+sizeof(cmd),cmd.data_bytes);
            p->used+=cmd.data_bytes;result=(int)length;
        } else if (cmd.command==OS64_DECOR_COMMIT && !cmd.data_bytes && p->used==p->length) {
            os64_decor_view_t view;
            os64_switcher_icons_t *icons=(void *)p->bytes;
            size_t prefix=p->switcher ? icon_prefix(icons,p->length) : 0;
            if ((!p->switcher || prefix) &&
                os64_decor_validate(p->bytes+prefix,p->length-prefix,&view)) {
                /* The frame status includes a fingerprint. Compute it outside
                 * the GUI lock before publishing the frame and status together. */
                uint64_t fingerprint=p->switcher ? 0 : os64_decor_fingerprint(p->bytes,p->length);
                void *retired=NULL;
                uint64_t gui_flags=gui_lock(GUI_LOCK_OTHER);
                if (p->switcher && p->expected==s_switcher.assets_generation && p->expected!=UINT64_MAX) {
                    retired=switcher_install_locked(icons,&view);
                    ++s_switcher.assets_generation;
                    result=(int)length;
                } else if (!p->switcher && s_generation==p->expected && s_generation!=UINT64_MAX && wm_set_decoration(&view,&retired)) {
                    ++s_generation;s_fingerprint=fingerprint;s_bytes=(uint32_t)p->length;
                    result=(int)length;
                }
                if (result>0) {p->bytes=NULL;p->length=p->used=0;}
                gui_unlock(gui_flags);
                kfree(retired);
            }
        }
    }
    flags=spinlock_acquire_irqsave(&p->lock);
    p->busy=false;
    spinlock_release_irqrestore(&p->lock,flags);
    return result;
}
