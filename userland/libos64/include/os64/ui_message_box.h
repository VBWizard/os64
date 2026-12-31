#ifndef OS64_UI_MESSAGE_BOX_H
#define OS64_UI_MESSAGE_BOX_H

#include "os64/ui_dispatcher.h"

typedef struct os64_ui_message_box os64_ui_message_box_t;
typedef enum {
    OS64_UI_MESSAGE_PLAIN, OS64_UI_MESSAGE_INFO, OS64_UI_MESSAGE_QUESTION,
    OS64_UI_MESSAGE_WARNING, OS64_UI_MESSAGE_ERROR
} os64_ui_message_icon_t;
typedef enum {
    OS64_UI_MESSAGE_OK, OS64_UI_MESSAGE_OK_CANCEL, OS64_UI_MESSAGE_YES_NO,
    OS64_UI_MESSAGE_YES_NO_CANCEL, OS64_UI_MESSAGE_RETRY_CANCEL, OS64_UI_MESSAGE_CUSTOM
} os64_ui_message_buttons_t;
typedef enum {
    OS64_UI_REPLY_PENDING, OS64_UI_REPLY_OK, OS64_UI_REPLY_CANCEL,
    OS64_UI_REPLY_YES, OS64_UI_REPLY_NO, OS64_UI_REPLY_RETRY,
    OS64_UI_REPLY_FIRST, OS64_UI_REPLY_SECOND, OS64_UI_REPLY_THIRD
} os64_ui_reply_t;

typedef struct {
    // Copied during open. Use single-line Western UTF-8. The message and
    // optional detail wrap independently. Byte limits exclude the terminator.
    const char *title;             // 31 bytes
    const char *message;           // 512 bytes
    const char *detail;            // 512 bytes
    os64_ui_message_icon_t icon;
    os64_ui_message_buttons_t buttons;
    const char *labels[3];         // CUSTOM, contiguous from the left, 63 bytes each
    // Use replies present in the button set. CUSTOM maps left to right to
    // FIRST, SECOND and THIRD and requires an explicit cancel choice.
    // A zero cancel on a standard set means Cancel, then No, then OK in
    // order of availability. A zero initial focuses the cancel choice.
    os64_ui_reply_t initial, cancel;
} os64_ui_message_options_t;

// UI thread, between dispatcher turns. Start with *box = NULL, a registered
// parent and no active parent menu. Opening blocks the parent's input and
// close commands through this dispatcher. Its lifecycle events and sibling
// windows continue. This is application modality, not a WM ownership lock.
// Read the result after each turn. Escape and window close use cancel.
// Close before acting on a result or destroying the parent. If an open
// into an empty slot fails and leaves a box, it needs cleanup. Retain the
// box and dispatcher on close failure. BUSY can mean parent input remains
// queued. Run another nonblocking turn before retrying close. An open
// failure gives no consent. Closing an empty slot is harmless.
os64_ui_status_code_t os64_ui_message_box_open(os64_ui_message_box_t **box,
    os64_ui_dispatcher_t *, int64_t parent, const os64_ui_message_options_t *);
os64_ui_reply_t os64_ui_message_box_result(const os64_ui_message_box_t *);
os64_ui_status_code_t os64_ui_message_box_close(os64_ui_message_box_t **box);

#endif
