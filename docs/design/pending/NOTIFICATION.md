# Notifications, where the answer is no

What yonder has of the Notifications API: the interface, a permission that is
`denied` from the start and for good, and objects that fire `error` instead
of being shown. It is what Chrome 159 has where the person has blocked
notifications, and it is true here. **Nothing is ever shown, no question is
asked, and nothing is fetched.** A page that asks is told no, the answer the
standard gives such a page to go on from.

- **Spec:** Notifications API (WHATWG), §§ 2 and 3.
- **WPT directory:** `notifications/`.
- **Code:** `userland/libdom/notification.c`; the interface is a family
  (`families.c`, LIBDOM.md § The families).
- **Captures:** `tools/notification_captures/` and its README.

## The facts

| Fact | Chrome 159, blocked | Here |
|---|---|---|
| the name | in every realm, secure or not, a dedicated worker's too | the same |
| statics | `permission` and `maxActions` (2); `requestPermission` in a window and not in a worker | the same |
| `requestPermission()` | a promise of `denied`, in a later task | the same |
| `requestPermission(callback)` | the callback hears `denied` before the promise's reactions; what it throws goes to `window.onerror` and the promise resolves all the same; null and undefined are no callback; anything else that cannot be called rejects at once | the same |
| `new Notification(title, options)` | an object, whatever the permission. The title is converted first, then each member in the order of its name | the same |
| refused, in this order | no title; options that are no object; a member that does not convert; any `actions`; `silent` with `vibrate`; `renotify` with no `tag`; `data` that cannot be cloned | the same |
| then | one `error` event at the object, plain and trusted, neither bubbling nor cancelable, in a task before a `setTimeout(0)` made in the same turn; several objects' in order. Never `show`, `close` or `click`; `close()` first changes nothing | the same; the event itself has the two gaps every event here has (DEBTS.md, "An event says `[object Object]`") |
| `icon`, `badge`, `image` | parsed against the page's base; "" for one that does not parse | the same, and "" for one longer than an address here may be (8 KiB, DEBTS.md "An address is at most 8 KiB"). A query is written in UTF-8 whatever the page's encoding, as the standard has it; Chrome writes it in the page's |
| `vibrate` | a number is a list of one; an entry over 10000 is 10000; 99 entries are kept; an even count loses its last | the same |
| `data`, `vibrate`, `actions` | the same object at each read, the lists frozen, `data` a clone | the same |
| a window whose frame has gone | `new` throws once the title and the options are converted and nothing else has refused them, whether the frame went before the call or the page's own code removes it on the way; `permission` is `denied`, `requestPermission()` is undefined | the same |

Firefox 161, asked the same questions (its answers are not kept in the
tree), agrees on the object, the callback before the promise and the one
`error` event. It has no `badge`, `image`, `vibrate`, `timestamp` or
`renotify`. Yonder has Chrome's set under every agent, as its other families
do.

Every row that differs is listed by name in `tools/test_dom_notification.inc`
with its reason, and one outside that list fails: rows that differ in a word
(the engine's message for a constructor called without `new`,
structuredClone's messages), the two where the standard and Chrome part (a
negative `timestamp`; `new.target` with no prototype), and yonder's own gaps,
each a DEBTS row (the event's two; an `on<type>` accessor that takes another
interface's object).

## What waits, and when it goes

| Thing | Made | Held by | Ends |
|---|---|---|---|
| a Notification | `new` | the page; and its own error's task, so one the page keeps no hold of still hears it | collected, with its listeners, its strings and its clone |
| its error | `new`, last of all: a constructor that throws has queued nothing | the page's message queue | runs once; or is dropped with the page |
| a permission's answer | `requestPermission()` | the same queue, with the promise and the callback | the same |

**A page that is left.** Yonder keeps no page a person has left: going back
loads it anew. So the queue drops these tasks with the page's binding,
unheard, and releases what they hold; there is no page kept back in which one
could wait or run. A window that is covered or minimised is not left, and its
tasks run on.

**A frame that is removed** takes its tasks with it in the same way. A
callback that belongs to a window that has gone is as none.

## Not built

Showing anything, on the desktop or as a sound; a question to the person, so
`permission` is never `default`; `showNotification` and `getNotifications`,
which are a service worker's; and `actions`, which a page's own constructor
refuses in every browser. Whoever builds the showing finds the refused half
here: `permission` then starts at `default`, and this table is what follows a
no.
