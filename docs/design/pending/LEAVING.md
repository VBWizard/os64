# A page being left

A page is told that it is being left, and can still send, store and save:
`pagehide`, `visibilitychange` and `unload`, and `pageshow`, the pair of the
first, when it has loaded. This is the design and, for what is built, the
record. Standards: HTML § 7.4.6 (unloading documents), Page Visibility,
Permissions Policy for `unload`.

Every answer in § 1 was captured on pages of ours in Chrome 159 and Firefox
161; where they differ the text says so.

## 1. What browsers do

**Order.** `beforeunload` when a navigation is asked for, before any
request. The page then runs on until the answer's head arrives (Chrome) or
its first byte of body (Firefox, and yonder: the arriving page's parse is
where the page on screen departs). Then, with nothing between: `pagehide`,
`visibilitychange` (`visibilityState` now `hidden`), `unload`. When the
window or tab closes, `visibilitychange` comes first.

| what happens | beforeunload | pagehide, visibilitychange, unload |
|---|---|---|
| link, `location`, `replace`, reload, form, back, refresh to another document | yes | yes, when the answer is a page |
| a fragment, `pushState`, `document.open()` | no | no |
| the answer is a 204, or a download | yes | no: the page stays |
| the address cannot be reached | yes | yes: an error page replaces it |
| `stop()` before the answer | yes | no |
| the page is left while still parsing | yes | yes, `readyState` `loading` |

**The events.** `pagehide` and `pageshow`: PageTransitionEvent, at the
window with the document as target, bubbles, cancelable. `visibilitychange`:
Event at the document, bubbles. `unload`: Event at the window, does not
bubble. `persisted` is true when the browser keeps the page for Back.

**In a handler** (Chrome 159):

| a script asks for | it gets |
|---|---|
| `alert`, `confirm`, `prompt` | undefined, false, null, at once; nothing shown |
| `window.open` | null |
| a synchronous XMLHttpRequest | NetworkError, not sent (Firefox sends it) |
| `fetch`, `sendBeacon`, `new Image().src` | the request reaches the server |
| `location=`, `reload()`, `document.write`, `document.open` | nothing happens |
| storage, cookies | kept; the next page reads them |
| `window.name` | the next page reads what it was before `pagehide` |
| a microtask | runs; a timer or a frame callback never does |

**`unload` in Chrome 159** is fired only where the response's
`Permissions-Policy` gives the feature `unload` to the page's origin
(`unload=*`, `unload=(self)`, or the origin in quotes), and a listener added
without it prints a line on the console, as a body's `onunload` attribute
does, which is no handler then. The older `Feature-Policy: unload *` still
gives it, and where that header names the feature twice the first list
counts. Firefox fires it always.

**Through a frame.** A handler that asks its own frame's window, and not its
own, gets the second table's answers there too.

**`unloadEventStart`/`End`** on the next page are real only where the page
before was of the same origin, had an `unload` listener that ran, and no
redirect came through another origin; 0 otherwise.

## 2. The slices

| | what |
|---|---|
| LV.1, built | a top document's `pagehide`, `visibilitychange` and `unload` at every departure and at the window's close; its `pageshow`; the shut doors inside a handler; the timing pair |
| LV.2 | frames: with their page, on their own navigation, and taken out by a script |
| LV.3 | `beforeunload`, its place inside the call that navigates, and the question on the bar |
| LV.4 | `visibilitychange` when the window is minimised or covered |

What the later slices owe is in DEBTS.md.

## 3. LV.1, as built

A top document goes through three states:

| state | reached by | tasks run? | what a script may start |
|---|---|---|---|
| live | its binding's making | yes | everything |
| leaving | `page_told_left` (yonder.c), on the window's thread, outside any task | its events and their microtasks, nothing else | § 1's second table |
| gone | the retire, next | no | nothing |

- **Where.** `page_departs`, before the runtime's retire; the drop of a page
  whose scripts ran and which is still arriving, is given up as its parse
  ends, or waits to be shown; and the window's close, before the workers and
  the pool go, since a handler may send. A page that has been told is not
  told again, and one dropped because memory ran out is told nothing.
- **Not raised**: with scripts off, for a runtime that has failed, and for a
  page nothing of which listens. A page whose only listener is a handler
  attribute gets its runtime then.
- **The shut doors** are shut in every frame of the page as well, one made by
  a handler included.
- **What a handler asks of the window's widgets** (a focus, a blur, a
  form's reset, a problem to report) is dropped after each event: the page it
  is asked for is going.
- **`unload`'s permission** is an agent's to ask for (`unload_asks`,
  way/origin.h): the Chrome identity's asks, and every other hears the event
  always. The header is parsed as the structured field it is, for that one
  feature (way/permissions_policy.h).
- **The time** they have is 2 s together (`LEAVING_MS`, DIVERGENCES.md), or
  the person's own limit on a script where that is less. Past it the engine
  ends the task, no later event is raised, and the page goes. At the close
  the time they took is taken off the 2 s its outliving requests are given.
- **Requests.** Each asked for while leaving goes on the outliving lane
  (ORIGIN.md § 13a) with nobody to answer: a beacon, a `fetch` whether or
  not it said `keepalive`, an asynchronous XMLHttpRequest, and a picture,
  whether or not its element is in the page. The lane's budget holds for
  them all. It is so for a page on screen and for one never shown, whatever
  ends it, and for what is asked through the window of a frame of the page
  or of one the handler makes.
- **A picture's request** is made when its element's address is chosen, not
  when a script names it, so after each event every image the page's scripts
  hold is read (`os64_dom_images_read`) and the choices made since the page
  began to leave go on the lane (`pictures_outlive`), its frames' among
  them. A page never shown has chosen none of the pictures its scripts asked
  for before; those are chosen first and go with the page (DEBTS.md).
- **Storage** is committed at the retire, so what they stored is in it. The
  window's name is taken before the first of them.
- **The record** has one `leaving` line: how many listeners ran, and for how
  long.

Cases: the DOM host's `--leaving` (`tools/test_dom_leaving.inc`), yonder's
`YONDER_FRAMES_ONLY=leaving` (`tools/test_yonder_leaving.inc`), the header's
`tools/test_permissions_policy_host.sh`, and the page read by eye,
`tools/pages/leaving.html`.
