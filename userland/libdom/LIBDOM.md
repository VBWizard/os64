# libdom

libdom makes the script-visible document over libhtml's mutable tree and
libpage's persistent control state. It uses libjs's pinned QuickJS binding
surface; it neither parses JavaScript nor owns a browser loop.

D5a built the document surface; D5b seated it in Yonder. D7a adds the
EventTarget half of the DOM, HTML's event handlers and timers, and the asks a
script makes of the page around it (§ Events, § Timers, § Asks). The browser
loop that drives them is yonder's (DOM_D7.md); this library owns no loop. D9
adds `document.write`, which is the host's parser's (§ `document.write`).

## Ownership and calls

`include/dom/dom.h` is the public native contract. The legacy constructor
borrows a fresh idle runtime, a finished document and its page state. It
installs one binding in the primary realm. Explicit clusters admit up to 65
bindings in distinct libjs realms of one runtime and own their admitted
documents/states. The host grants console output separately; bindings grant
no filesystem or network access. Yonder uses the legacy constructor.

Callbacks capture a private anchor through function data. Runtime and context
opaque slots belong to libjs. Class definitions are registered per runtime;
prototypes, constructors and anchors are installed per realm. Callbacks check
context membership and retain their defining binding. Receiver operations
resolve the node's current document separately, including after conversions
that can run script. Nested calls share the enclosing runtime task budget.

Every function the binding installs is named as WebIDL names it: an
operation and an interface by their identifiers, an attribute's accessors
"get x" and "set x" (`d_method`, `d_accessor`, and `d_function_name` for a
function made another way). An operation's `length` is its count of
required arguments. That matched Chrome 159's for every function both
had when the two were compared, except `IntersectionObserverEntry`, whose
constructor keeps the spec's 1 where Chrome's is 0 (CHROME_LIKE.md CL.6).
The DOM host's `names` part sweeps every function a page can reach from
the global for its name, and checks the lengths of those it lists:
Chrome's for the Navigator's members and the functions the reference
prints, and Chrome 159's for the ones libdom had wrong
(`tools/test_dom_names.inc`). An operation `d_method` defines is
writable, enumerable and configurable, as WebIDL defines a regular, static
and namespace operation and as Chrome 159 has each kind, the window's and
a worker scope's own included, so a for-in over the window or an element
lists them; one standing in for a language built-in
(`Function.prototype.toString` under the Chrome agent) is
`d_language_method_held`'s, not enumerable, as ECMAScript's are.

The cluster wrapper cache maps a native node to one strongly retained JS
object. Native creation metadata selects its prototype realm even when its
first wrapper is made after adoption. Moving nodes preserves wrapper identity,
listeners, custom definitions and physical allocation charges. Control state
moves transactionally; geometry, document, image, style and damage services
use the current document. Mutation observers share one creation-order registry;
custom elements share one reaction stack and backup queue. Definitions remain
per realm. Aggregate HTML, page, DOM, kept-body and Canvas caps supplement the
existing local caps; counters include headers and retained backing.

For explicit admissions, `consumed == false` leaves document/state ownership
with the caller. `os64_dom_create_in_realm` installs into an existing realm;
its consumed installation failure poisons and drains the cluster and requires
root teardown. Public individual drain/free calls do nothing for cluster members.

`os64_dom_create_child` creates a fresh staged realm and installs its DOM
privately. The installation's `birth` is what the host gives every window's
realm (yonder: the console on the page's output and, with the Modern Web
surface, Intl); the setup installs it through libjs's realm installers before
the binding, since the engine takes those only in a realm that has evaluated
nothing. A birth the engine would refuse is `BAD_ARGUMENT`, unconsumed.
Admission checks cumulative slots, aggregate native ledgers and
caller-supplied engine headroom before taking document/state ownership.
`OS64_DOM_CHILD_ENGINE_HEADROOM` supplies an 8 MiB admission allowance for the
full interface bootstrap, a birth of console and Intl, and sibling work under
the 64 MiB engine limit;
[the validation record](../../docs/design/pending/IFRAME_F3_DOM_VALIDATION.md)
records measurements for both allocator profiles. Preflight does not reserve
bytes or make arbitrary later engine OOM recoverable.

The host supplies a copied creation-time clock/timing snapshot. Bootstrap
cannot call option providers, author code or siblings. The privileged engine
setup guard tags private jobs, drains only candidate work and activates the
realm only on success. Nested setup borrows the parent's deadline/job count
and requires a distinct outcome; it preserves queued parent work and its order.

`CHILD_REFUSED` is unconsumed. `CHILD_ACTIVE` is the publication boundary.
`CHILD_FAILED` retains a closed, charged shell and owned backing, removes its
wrappers from shared lookup, restores shared dispatcher ownership and retires
the candidate without draining siblings. Partial private observer/custom
storage stays attached to its shell until native teardown; a later child
cannot overwrite it. `CHILD_RUNTIME_FAILED` preserves sticky engine memory,
clock, cancellation and budget failure and requires root teardown after stacks
unwind. The result's `consumed` flag remains authoritative for backing ownership
in every state. Failed and departed realms retain their slots and bytes until
root teardown; no per-child reclamation or slot reuse is implied.

`os64_dom_depart` marks a document ineligible for new activity without freeing
records beneath a running callback. `os64_dom_depart_finish` returns BUSY while
the shared engine has active work or pending jobs, or any member has DOM walks
or provider loans. At a safe point it commits storage once, cancels this
binding's request tokens and obsolete task payloads, freezes timeline activity,
and detaches provider pointers and module/report hosts. It does not close the
binding, release exported objects, stop tree mutation tracking or acknowledge
layout generations. Provider setters cannot attach fresh pointers during or
after successful finish. The console's borrowed descriptor remains engine
state, protected by irreversible realm retirement and the engine barrier.

Only a successful finish permits releasing provider opaque storage. A sticky
runtime failure requires root teardown after its stacks unwind; FAILED_RUNTIME
from finish does not certify that unwind. Ordinary sibling exceptions do not
prevent finishing a marked child. Repeated mark and finish are harmless.

`os64_dom_cluster_create_with_recovery` creates a paired runtime and cluster
with an explicit native recovery policy. The caller owns the runtime and uses
the same cluster drain, runtime destroy, cluster free order. Ordinary clusters
and Yonder retain terminal failure handling. After a supported child-only
EXECUTION episode closes, `os64_dom_cluster_recover` fences engine execution,
marks affected realms failed, and pauses cluster activity before native cleanup.
Cluster-wide provider loans, DOM walks, reaction frames and borrowed animation
layout generations return BUSY; provider opaque storage remains owned until a
successful retry commits the same generation. Cleanup checks loans again after
provider reentry and before commit. It never runs author callbacks or resumes
the abandoned task.

Affected storage gets one final settlement attempt. A negative provider status
or serialization OOM refuses native certification. Requests cancel through
their original producer; timers and other obsolete delivery payloads stop.
Provider pointers and libjs module/script hosts detach before success. Retained
nodes, listeners, custom definitions, observer registrations, Canvas pixels and
animation data keep their backing and charges. Healthy callbacks on adopted
nodes and native owed custom/observer queues retain independent delivery;
failed callbacks cannot execute. Partial DOM/data mutations survive.

The supported subset requires empty engine job/rejection/module bookkeeping.
Native owed reactions between tasks are separate from queued engine jobs.
Raw/checked settings, native callback overruns and other unproved engine scopes
retain libjs's global fallback. Streams state needs a separate unwind proof:
creating a Readable/Writable/Transform stream record or using a private Streams
bridge marks the cluster permanently ineligible for local recovery. Installing
the interfaces alone does not. BUSY grants no storage-release permission;
failure requires root cleanup after loans unwind. Only a successful coordinator
commit permits affected provider release and independent healthy tasks.
[The native audit and proofs](../../docs/design/pending/IFRAME_F16_DOM_RECOVERY.md)
record this subset; no browser recovery adoption or slot reuse is implied.

The host decision adapter `os64_dom_cluster_resolve_failure` takes the failed
task outcome read-only and its observed generation. It returns ROOT_REQUIRED,
WAIT or READY by value, with native admission codes separate from the original
diagnostics. WAIT parks dispatch until native unwind/loan release; READY
certifies the matching commit and permits independent tasks through normal
admission. Stale requests cannot prepare another episode; observed global
health overrides an EXECUTION candidate. Ordinary exception/rejection handling
remains the host's existing path. [Host and guest acceptance](../../docs/design/pending/IFRAME_F16_HOST_ACCEPTANCE.md)
records the shared consumer, native wait/fallback cases and retained browser
policy. This does not certify checked settings or Streams recovery.

`dom/retention.h` adds a by-value scalar cluster snapshot. It reports existing
registry/ledger and provider/layout-loan state while explicitly marking
unclassified graph/export/borrower families unknown. It neither acknowledges
loans nor certifies reclamation; drained registry counts can be zero while
native backing remains charged. The query reads no realm/runtime handle and
remains valid after engine destruction, before cluster free. See
[F15 diagnostics](../../docs/design/pending/IFRAME_F15_RETENTION_DIAGNOSTICS.md).

For root teardown, stop host deliveries, drain the cluster, destroy its runtime once, release
layout borrowers, then free the cluster. Native records and allocation-owner
descriptors survive finalizers and all native sweeps. Document records remain
arena-owned while detached nodes may name them; this does not pin ordinary
fragment churn. Retired animation data uses a shared generation and the oldest
borrowing host. Providers not detached by successful departure finish must
survive through drain.

The legacy sequence remains drain, runtime destruction, native binding free,
then state/document release; layout borrowers must be gone before native free.
A failed legacy installation can leave engine registration, so destroy that
runtime without evaluating further source. Existing-realm installation runs
through a guarded realm task; fresh child installation uses staged setup. These ownership APIs do not implement an origin gate;
only the trusted native fixtures exchange raw realm references. See
[the F.2 contract](../../docs/design/pending/IFRAME_F2_OWNERSHIP.md) and
[validation](../../docs/design/pending/IFRAME_F2_BINDINGS_VALIDATION.md).

## Objects and collections

The D5 surface follows `docs/design/pending/DOM_BRIEFS.md`: document landmarks,
queries, creation, tree mutation/navigation, attributes, text and markup,
and control properties. `window` names the global object, and so do `self`, `frames`, `parent` and
`top`, as they do for a window with no frames: `self`, `frames`, `parent`
and `length` are [Replaceable] (a page may assign over them), `top` is
read-only and unconfigurable, and the window's `length`, its frame count,
is 0.
`top`, `parent` and `length` are accessors that ask the window's browsing
context (browsing.c, § P1-W's rows), which answers so for a root.
`window` and `document` are [LegacyUnforgeable] (core.c): own accessors of
the global with no setter, neither configurable, so an assignment is
ignored outside strict mode and a TypeError in it, and a page can neither
delete nor redefine them. `history` is a read-only accessor. Document landmarks
are read from the attached tree rather than trusted parser-time pointers.

Kind prototypes inherit Node. An HTML element's prototype is HTMLElement's,
which inherits Element's, or, for the elements with members of their own
(the form controls, option, optgroup, form, image, script, anchor, link,
iframe and template), a prototype that inherits HTMLElement's; an SVG element's is
its tag's interface's (§ The name-only interfaces), over SVGElement's, which
inherits Element's; an element of any other namespace
(MathML) has Element's. A text node's prototype is Text's and a comment's
Comment's, each inheriting CharacterData's. The supported properties and
methods are placed on those chains:

| Kind | Surface beyond Node |
| --- | --- |
| Document | documentElement/head/body (body settable, HTML's setter), doctype, implementation, child-element access, ID/tag/class/name/selector queries, creation; with the Modern Web switch on, the state reads of § P1-Da's rows |
| Element | tagName, id/className, innerHTML/outerHTML, the attribute methods and `attributes` (§ Attributes as nodes), tag/class/selector queries, child-element access and element siblings, § The classic methods |
| Text and Comment (CharacterData) | data and element siblings; a Text's wholeText and splitText with the Modern Web switch on (§ 0f P1a's rows) |
| DocumentType | name, publicId, systemId |
| DocumentFragment | child-element access, ID and selector queries |
| HTML input/textarea/select/button | value, type (an input's state keyword, else "text"; a button's "submit", "reset" or "button"; "select-one" or "select-multiple"; "textarea") |
| HTML input | checked (every input's checkedness, which only a checkbox and a radio show and send) |
| HTML select | selectedIndex; with the Modern Web switch on, options and the rest of § 0f P1a's rows |
| HTML option and optgroup | with the Modern Web switch on, § 0f P1a's rows |

Node supplies tree navigation, ownerDocument, childNodes, nodeType/nodeName,
nodeValue/textContent and tree methods. A property absent from a node's chain
reads undefined and is absent from `in`; assignment may create an ordinary
expando. Borrowed methods and accessors still validate native receivers.
With the Modern Web switch on, the prototypes are named on window by
interface objects (§ The Modern Web's surface): DocumentFragment's
constructs an empty fragment, Text's and Comment's a node holding their
argument, and the rest are Illegal constructors. The surface is the one
this file lists.

**The receiver's window** (internal.h § d_receiver_binding, core.c). A
member of an object each window has one of, taken from one window's
interface and called on another same-origin window's object (a frame's
`History.prototype.pushState` called on the page's `history`), acts on
the window of the object it is called on, as Chrome 159 does, and makes
what it hands back in that window's realm (the state object, a
selection's Range, a SubtleCrypto method's promise, Performance's entry
lists and a mark's or measure's detail, a Range's rects, a
`getComputedStyle` declaration, a `matchMedia` list, a
`structuredClone` copy). What it throws is made in its own realm, as
Chrome 159 makes it; Chrome's exceptions are kept where they are made: a
WebIDL default `toJSON` makes its object, and Trusted Types'
`getTypeMapping` its objects, in the member's realm, and
`structuredClone`'s DataCloneError is the receiver's. A promise a
member's steps make is the realm's of the object it was called on, and
so are its value and what a step rejects it with: a window's member's
that window's; a body's, a blob's, a style sheet's and `img.decode`'s
the wrapper's own creation realm; media `play`'s and
`requestFullscreen`'s the realm of the element's owner window. What the
member refuses before its steps make the promise (an argument that does
not convert, an algorithm that does not normalize, a body already read,
`exitFullscreen` with no fullscreen element) is a promise of the
member's own realm, as WebIDL's rejected promise and Chrome 159 have it,
and fetch's network error is the member's too, inside the receiver's
promise (internal.h `d_object_realm`). So a member kept from a removed
or navigated frame and called on a live object settles. The member's own window is the default
receiver of a Window member called with no `this`, and nothing else. The
member checks its receiver's brand, finds that object's window once (its
own object, one compare; another's, a walk of the cluster bounded by its
count) and acts on it. History, the Selection API's members,
`crypto.subtle` and its methods, Navigator, Screen and the two plugin
lists resolve this way. An object that keeps a record naming its window
(Performance and its timing objects, a Range, a TreeWalker or
NodeIterator, a MediaQueryList, a Storage, a Trusted Types factory or
policy) answers for that window, and
a document's makers (`createEvent`, `createRange`, `createTreeWalker`,
`createNodeIterator`) make in the realm the document was made in, as
`d_wrap` does. A receiver whose window is gone, its departure finished
or not, is answered by that window's own rules, and the answers match
Chrome 159's: a removed frame's `history` and its Storage refuse with a
SecurityError, and its Selection, a Range's clone, its Performance's
clock and its document's makers answer (made in the frame's realm).
What asks the document's host service (Navigator, Screen, a mark, a
Range's rects, a MediaQueryList's match) refuses with an
InvalidStateError there, where Chrome answers (DEBTS.md). WebIDL asks no
security question of these objects, since a script reaches another
window's only through a read of that window that was itself checked; a
tripwire of libdom's refuses, with the receiver TypeError, a call whose
caller's code is not of the receiver's window's origin, or names no
member of the cluster. It asks the origin question, so a retired
caller (a removed or navigated-away frame's code) of the receiver's
origin is answered, as Chrome answers it. Every member that finds its
window from its receiver, by identity or by its record, asks it when that window is
another's; a node's members keep the node rules instead. Window and
Location keep their own checks (`d_member_access`).

**A callback whose answer is needed at once** (`DSynchronousCallback`,
report.c). It is captured where it is handed over and called through
`d_synchronous_call` or `d_synchronous_invoke`. It runs only while both
its own window and the window whose code handed it over are there
(`d_capture_retired`, Blink's rule), and a call of one that can run no
more throws a plain Error, "The provided callback is no longer
runnable." (Chrome's words have the member's name before them, and its
Error is the callback's window's where yonder's is the member's:
DEBTS.md, "Under the Chrome agent many of the binding's refusals".) Code
of a window that has gone still runs, and a callback it hands over is
taken with the ordinary answer and refused at its call. By what takes
it, with Chrome 159's answer when a removed or navigated frame's code
hands over a live page's function:

| what takes it | Chrome 159 | yonder | captured |
|---|---|---|---|
| `createTreeWalker`, a function or an object | made, its `filter` the one given; `nextNode` throws the Error | the same | `tt_hand_handed.html`, the frame's code, `TreeWalker` |
| `createNodeIterator`, a function or an object | the same | the same | the same page, `NodeIterator` |
| `URLSearchParams`' `forEach` | throws the Error, nothing called | the same | the same page, `URLSearchParams` |
| `Headers`' `forEach` | the same | the same | the same page, `Headers` |
| `FormData`'s `forEach` | the same | the same | the same page, `FormData` |
| `WGSLLanguageFeatures`' `forEach` | the same | the same | `tools/gpu_captures/webgpu_detached.html` |
| `createPolicy`, a Trusted Types policy's callbacks | made; its `createHTML` throws the Error | the same | `tt_hand_callbacks.html`, the policies the frame's code made |
| a stream's callbacks and a strategy's `size` | not this rule: the callback runs (but a transformer's `cancel`, which Chrome does not run for a live frame's code either) | the Error: thrown by the constructor for a `start`, else what the operation rejects with | `tt_hand_handed.html`, the frame's code; DEBTS.md, "A stream's callbacks are refused once their window" |

The page's code handing over a removed frame's function is refused the
same way by all of them, but for two: Chrome runs a stream's callback
there too, and it asks the rule of a filter that is an object about the
object's window, so a page's object whose `acceptNode` is the frame's
function runs, where yonder refuses it (DEBTS.md, "A page's filter
object is refused"). The pages are in `tools/tt_captures`; their rows
are cases of the DOM host's `tt` part.

Child collections and tag queries are native live objects with `length`,
`item(index)` and indexed access. A query refreshes against the HTML version;
its node-vector replacement is staged before publication. A held collection
therefore changes after a mutation. Numeric properties are read-only, including
definitions of future indices, and the object refuses preventExtensions so
live growth can continue. Nonnumeric strings and Symbols remain expando keys.
Every collection iterates as an array does (`[Symbol.iterator]` is
Array.prototype.values, WebIDL's rule for an indexed list).

**`document.all`** (`all.c`) is HTML's HTMLAllCollection, in both profiles:
every element of its document in tree order, on the same query machinery
(kind `D_QUERY_DOCUMENT_ALL`), so `length` and the indices cost a version
compare on an unchanged tree and one walk after a change. It carries the
engine's [[IsHTMLDDA]] flag (`JS_SetIsHTMLDDA`, ECMAScript Annex B):
`typeof` answers "undefined", it is falsy, and it is loosely equal to
undefined and null but strictly equal to neither, which is what a page's
`v || v === document.all` test relies on. It is of its own class because it
is callable: `document.all(x)` is `item(x)`. An argument whose string is an
array index (a canonical decimal integer below 2^32 - 1) is an index and any
other is a name, so -1, 1.5 and 4294967295 are names; no argument, or
undefined, answers null. A name is an id of any element, or
a `name` of the HTML elements HTML lists (a, button, embed, form, frame,
frameset, iframe, img, input, map, meta, object, select, textarea); one
match answers the element, two or more a new live HTMLCollection (kind
`D_QUERY_ALL_NAMED`) made in the document's realm, and asking whether it
has a name makes nothing. Its own keys list the names, unenumerable, after
the indices, but for a name the prototype chain has or the object holds as
an ordinary property (an expando set before an element took the name, which
reads as the expando); a new property of a name an element supplies is
refused, as WebIDL refuses it with no named setter. Like every collection
with names (`collection.c`), it deletes neither an index in range nor a
visible name an element supplies, which a strict `delete` throws for, and
deletes an expando, an absent name and one the prototype has, as Chrome
159 does. A collection asks its prototype chain before it reads its
elements, and `d_all_names` takes the names into atoms of its own before
asking it: a Proxy there runs the page's code, which may change the tree. It is made at the first
read of a document's `all`, in the document's realm, and kept on the
document's entry, so every read from any realm answers the same object and a
page that never reads it pays nothing. `Document.prototype.all` is its getter; the
`HTMLAllCollection` interface object is the interfaces row's.

`querySelector` and `querySelectorAll` match with libgarb's selectors, the
style sheets' own, over the receiver's descendants in tree order, with the
receiver as `:scope` (a document's is its root). A list that does not parse
throws a SyntaxError naming it. `querySelectorAll` answers with a STATIC
NodeList: an ordinary engine object, its matches fixed own indices and its
`length` fixed, with `item`, `forEach`, `entries`, `keys` and `values` (the
last four Array.prototype's). It is not a registry query, so the engine frees
it like any other value: a page that asks in a loop holds only what it keeps.

Template contents are a separate fragment:
ordinary children/textContent follow actual children, while innerHTML uses
that contents fragment. outerHTML writes the element's own markup and, set,
puts what it parses in the element's place (MEMBERS.md § The HTML family, as built).

Strings cross the native boundary as UTF-8. NUL and lone UTF-16 surrogates
become U+FFFD, while valid surrogate pairs retain their character; web
storage is the exception, keeping both exactly (WTF-8, § Slice 1a's rows). HTML names
are ASCII-folded where the operation requires it. Native placement validity
belongs to libhtml; bindings turn its status into an exception.
Element and attribute names use the DOM Standard's separate name-validation
rules. Nullable nodeValue/textContent map null and undefined to empty text;
innerHTML and CharacterData data map null to empty but convert undefined to
the literal string.

## The classic methods

What pages assume a document has (`mixin.c`), each the DOM or HTML
standard's steps over the verbs appendChild already uses, so a script these
connect runs and a moved control keeps its form:

- **ParentNode** (document, element, fragment): `append`, `prepend`,
  `replaceChildren`. **ChildNode** (element, text, comment, doctype): `before`,
  `after`, `replaceWith`, `remove`. Arguments are nodes or strings (a string,
  or a TrustedScript's text, is a Text node), and several are gathered into
  a fragment first, as the standard does, so a refused insertion leaves them
  in that fragment. Every argument is converted before the tree is read (a string's conversion
  runs script), and a lone node replacing an element's children is judged
  (`os64_html_may_insert`) before it is moved anywhere.
  A document keeps its `<html>` element (libhtml's rule, which every reader
  of the tree relies on), so `document.replaceChildren(...)` is refused as
  `document.removeChild(document.documentElement)` always was, and a
  document of its own's is refused the same way (libpage's children verb
  takes an element or a fragment); on an element or a fragment, where pages
  call it, it is the standard's.
- `contains`, `isConnected`; `matches` and `closest` (the selectors
  `querySelector` uses); `getElementsByClassName` (live; a quirks document
  compares classes without regard to ASCII case) and `getElementsByName`.
- `insertAdjacentHTML`, `insertAdjacentElement`, `insertAdjacentText`. The
  HTML is parsed in the context of the element it lands in, and its scripts
  never run, as innerHTML's do not.
- `getAttributeNames`, `toggleAttribute`, `hasAttributes`.
- Reflected attributes: `hidden`, `lang`, `dir` (its keyword, or ""),
  `tabIndex` (0 for an element that takes focus without one, else -1), a
  script's `src` and a link's and an anchor's `href` (resolved against the
  document's base, and as written when it does not resolve), a script's
  `type`, `defer` and `noModule`, a link's `rel`, `media` and `type`, and
  an anchor's `rel`. A script's `text` is its child text, read and set as
  a title's is: code set there before the script is connected is the code
  the host is told to run (§ Script elements), and a page that streams a
  script reads its code there to run it in a script of its own
  (§ Documents of their own).
  Script, anchor and
  link elements have prototypes of their own for these. `hidden`, `lang`,
  `dir` and `title` are HTMLElement's, and `tabIndex` and `dataset`
  HTMLElement's and SVGElement's, as HTML places them, not Element's: a
  framework that sets a member as a property only when it finds the setter
  below Element.prototype (Svelte 5) otherwise writes an attribute.
- `document.cookie`, through a provider the host installs
  (`os64_dom_set_cookies`): a read is the whole cookie-string it writes,
  asked again with more room while more did not fit, an assignment is handed to it whole as a Set-Cookie value. Which cookies a
  script may see or set (never an HttpOnly one) is the provider's: yonder's
  is libway's jar (`way_script_cookies`). With none the document is
  cookie-averse: it reads "" and an assignment does nothing.
- `classList`, a live DOMTokenList over the class attribute (`add`,
  `remove`, `toggle`, `replace`, `contains`, `item`, indices, iteration;
  assigning the list sets the attribute), the `relList` of a link and an
  anchor (and of an area, with the Modern Web surface), the same list
  over `rel`, and `dataset`, a DOMStringMap over the `data-*` attributes
  (`data-foo-bar` is `fooBar`; setting and deleting a name sets and removes
  its attribute). Each element has one of each, made when first asked for
  and held, like its style, until the page goes. `supports(token)` is a
  TypeError on a classList, which has no supported tokens; a relList's are
  the link types yonder acts on, without ASCII case: a link's `stylesheet`,
  and `modulepreload` and `preload` with the Modern Web surface, which runs modules (a
  module loader asks before it preloads: Vite's first statement does); an
  anchor's, an area's and a form's `noopener`, `noreferrer` and `opener`.
- An anchor's address in parts (HTMLHyperlinkElementUtils, HTML § 4.6.3:
  `origin`, `protocol`, `username`, `password`, `host`, `hostname`,
  `port`, `pathname`, `search`, `hash`, `toString`), and an area's with
  the Modern Web surface, as its `href` is: the href resolved against the
  document's base and read and set as a URL's members are (url.c's
  `d_url_component` and `d_url_rebuilt`), a setter writing the address back
  to `href`, and converting its argument before it reads the href (the
  argument's `toString` is the page's, and may set it). An href that is
  absent or does not parse reads `:` for `protocol`, as written (or "")
  for `toString` and "" in every other part, and no setter changes it.
  The members are the two interfaces' alone: called on any other
  element, one is a TypeError. `a.href = url; a.hostname` is how pages
  written in the 2010s take an address apart, and a router reads every
  link's `pathname`.

## Mutation and control state

Property edits delegate to D3. Attribute writes, including id/className,
go through one door, `d_set_attr` (§ Attributes as nodes), to
`os64_page_node_set_attr`: it stages prospective attributes and
control effects, then commits the HTML attribute batch before publishing
state. This observes type/constraint/group transitions even when no property
getter runs between them. `os64_html_set_attrs` stages a complete final list,
preserves attribute namespace/order and pinned old bytes, and publishes one
HTML revision. Failure restores its accounting, including peak.

State-aware tree entrances reserve the affected control records before the
native insertion/removal, then publish radio/select effects without another
allocation. Moving controls changes their group/selection state at the move;
a later getter or model rebuild cannot recover unobserved intermediate moves.
Dirty flags retain their meaning as property edits rather than tree effects.
Planning walks moving subtrees, prepares the old and new affected option lists,
and resets clean textarea state only for direct child changes. Radio peer scans
run for moving radio names or IDs that can retarget explicit form owners;
ID planning is skipped when libhtml counts no owned inputs with a `form`
attribute. The count includes detached inputs and template contents.
Unrelated control records stay sparse. Stage lookup uses a temporary link from
reserved records, cleared on commit/refusal. An unrelated text/tree edit needs
no control-state allocation or model publication.

Content setters stage detached text or a contextual fragment. The shared
replace-children entrance reserves once, inserts before the original first
child, and removes the saved original range. Refusal preserves visible
children. Successful detached preparation remains document-owned on a later
refusal; D6 adds reclamation, so this is not an allocation-rollback claim.
Tree methods prepare their return wrappers before a visible mutation.

Cloning uses the shared state-aware clone entrance. INPUT copies its current
value, checkedness and dirty flags; TEXTAREA copies its current value and dirty
flag even for a shallow clone without text children. Other control state starts
from cloned markup. The clone owns its copied state bytes independently of the
source. A clean textarea's current value follows subsequent changes to its
direct children and their CharacterData; unrelated mutations leave it alone.
CharacterData
setters use the state-aware text entrance so changes restored between reads are
observed. Clone preparation reserves its return wrapper before publishing native
state, and cloning does not advance either document or state revision.

HTML and page-state revisions are independent. A host compares both to decide
whether to rebuild a model or update control presentation.

## Budgets and errors

The default binding-owned cap is 8 MiB. It includes registry records, query
vectors, converted strings and staged native storage. An explicit zero is a
literal cap; NULL options select defaults. Engine, document and page-state
storage have their own caps in their owning libraries. This composition does
not claim a single combined page allocator.

| Refusal | Script-visible name |
| --- | --- |
| Native allocation, arena, depth or work quota | `QuotaExceededError` |
| Invalid placement or required document root | `HierarchyRequestError` |
| Reference/old child not under the specified parent | `NotFoundError` |
| Invalid element/attribute name | `InvalidCharacterError` |
| A qualified name and namespace DOM does not pair | `NamespaceError` |
| An Attr another element holds, set on this one | `InUseAttributeError` |
| A node or an attribute the tree cannot hold as asked (an element in no namespace, an Attr whose namespace the tree would lose) | `NotSupportedError` |
| Wrong receiver or unsupported native argument | `TypeError` |
| Retired binding or nonempty file-input value assignment | `InvalidStateError` |

A refusal named `TypeError` or `RangeError` is the engine's own
TypeError or RangeError. Every other
named refusal is a DOMException (exception.c) with that name, its
message and its legacy `code`, made by `d_error` once the Modern Web's
DOMException row has installed the interface; with the modern switch
off there is no DOMException, and the refusal is an Error with own
name/message properties, as it was before Slice 2 built the interface.

During evaluation, engine memory exhaustion follows libjs's sticky `LIMIT/MEMORY` result. It
cannot be caught and resumed as a native DOM quota exception. Ordinary
JavaScript exceptions follow the existing runtime outcome contract.

Alert borrows normalized UTF-8 during a synchronous host callback. The host
copies it if needed and does not enter a nested loop or JavaScript. Confirm
returns false; prompt returns null. Cookies and the browser's script
scheduling belong to later work (geometry is § Synchronous geometry).

Listener records, handler text, timer records and their argument arrays, the
event path of a dispatch and the started-script table are charged to the
binding's budget like any other native record; a refusal is
`QuotaExceededError` before anything changes. Event state lives in engine
memory (§ Events).

## Events

`addEventListener`, `removeEventListener` and `dispatchEvent` are
EventTarget.prototype's, made once by `d_event_install`, and every target
inherits them: every node through Node.prototype, window through
Window.prototype (the global's own prototype, between it and
EventTarget.prototype), and each plain event target a Modern Web row makes
(`d_event_target`: an object that is neither, whose dispatch path is itself
alone, and whose prototype `d_event_target` makes inherit
EventTarget.prototype). The methods tell the target by `this`, and a bare
call is window's. Those levels are there with the Modern Web switch on or
off; the switch's last row names them `EventTarget` and `Window`, makes
`new EventTarget()` (and a subclass's `super()`) a plain target of its own
class with its entry in the object, and makes each interface whose
prototype inherits EventTarget.prototype inherit EventTarget, as WebIDL's
interface objects follow their prototypes. `new Window()` is a TypeError.
A listener is a function or an object with `handleEvent`;
the third argument is the old boolean `useCapture` or `{capture, once}`
(`passive` is accepted and changes nothing). `new Event(type, {bubbles,
cancelable})` and the old `document.createEvent(...)` with `initEvent` make
events; with the Modern Web switch on, `createEvent` reads DOM's table of
interface names (§ P1-Da's rows), and with it off makes a plain Event
whatever it is asked. An event reads `type`, `target`, `srcElement`, `currentTarget`,
`eventPhase`, `bubbles`, `cancelable`, `defaultPrevented`, `timeStamp` (the
occurrence's time on the page's timeline: docs/design/pending/CLOCKS.md), `isTrusted`, and the writable old spellings `returnValue` and
`cancelBubble`. `isTrusted` is [LegacyUnforgeable], so it is no member of
`Event.prototype`: each event holds it as an own accessor, enumerable and
not configurable, its getter one function per realm (`d_event_new_at`). With the switch off, host events also carry the mouse
fields (`clientX/Y`, `pageX/Y`, `screenX/Y`, `button`, `which`,
`relatedTarget`) or the key fields (`key`, `keyCode`, `charCode`, `which`)
and the modifier flags, as data; with it on, each is the UI event its kind
names, its fields its own record's (§ 0f P1a's rows, the UI events row).

**Where the values live.** A target's listener list hangs off its wrapper
record, in the order listeners were added; window's off a record of its own;
a plain target's off its entry, which is its object's opaque, or for a
MediaQueryList one its resolver makes when a listener is added, its
handler set or an event dispatched at it (a read of `onchange`, a removal
or a null handler makes none). That entry holds the list, and is let go,
unlinked and freed, at the next matchMedia or view step once no listener
or handler is left on it, so a list the page then drops is collected. A
class a page makes one of per request (an AbortSignal, an XMLHttpRequest
and its upload, a `new EventTarget()`) keeps the entry IN the object, the first member of its
state: it is on no registry, its listeners' callbacks are the object's to
trace (`gc_mark`) and free (finalizer), and the object goes with the
garbage whatever listens on it. Registration, the listener records, the
methods and the dispatch are the same for all three (internal.h, A PLAIN
EVENT TARGET); `d_event_handler_named` gives a plain target an `on<type>`
for any type, and a class may set `DValue.listeners_changed` to hear its
listeners come and go (the AbortSignal's GC clause is its one reader).
Each listener's callback is a C-held engine value, the registry's second
list, released by drain. An Event's own state is engine memory traced by the
collector (`gc_mark`), because a script may keep an event long after its
dispatch: its finalizer frees engine storage and nothing native, since the
one native thing it points at, its dispatch's path, is let go when the
dispatch ends.

**Dispatch** is the DOM Standard's: the path is the target and its ancestors,
then window past the document (except for `load`), and a plain target,
which is in no tree, alone; capture listeners top
down, then the target's capture listeners and its others, then bubbling up
when the event bubbles. With shadow trees (§ Shadow trees) the ancestors are
DOM's "get the parent": a slotted node's slot, and a shadow root's host when
the event is `composed` or the root is not the target's own. Each step shows
its target retargeted, so a listener outside a shadow tree sees the host; a
step whose target a host is runs at its target, capture and bubble, whether
or not the event bubbles; a relatedTarget is retargeted at each step, and an
event whose relatedTarget, being some other node, retargets to its own
target is not dispatched.
Afterwards the event keeps the last step's target, or none when that is
inside a shadow tree. A click's activation is found on this path, so a
button around a host is activated by a click inside it. A list is cut where it ended when its target was
reached, so a listener added during the dispatch waits for the next one; a
listener removed during it does not run (its record is swept when the last
dispatch leaves). `once` listeners are removed before they run. A listener
that throws is reported (with the switch on, as the window's error event,
§ P2a's rows) and the next one runs.

**`composedPath()`** (a Modern Web row) is that path as an array,
innermost first: the nodes as the dispatch found them, whatever a listener
moves meanwhile, so the dispatch holds each one while it runs (an ancestor
no script has a wrapper for would otherwise be reclaimed when a listener
takes it out of the tree) and wraps them only when asked. Outside a
dispatch it is empty. A closed shadow tree's nodes are left out for a
listener outside that tree, by § 2.9's hidden levels: a closed root between
a step and the current target is one level deeper, and a slot in a closed
tree that an assigned node on the path climbed to is one level back.

Two callers, two shapes. **The host** (`os64_dom_dispatch`) opens a libjs
task, runs each listener as one `os64_js_call` followed by a checkpoint, and
closes the task once what it left owed is settled (§ P2a's rows); its
outcome is the task's first exception or unhandled rejection, a sticky
status when the runtime died under it, or a nested error (below). It
counts each listener and handler it calls (`os64_dom_listener_calls`), so
a host can tell an event something heard from one that nothing on its
path listened for, which `os64_dom_listens` (the page listens for the
type somewhere) cannot: yonder drains its owed sheet events by it
(LOAD_EVENTS.md). The rule that folds two outcomes into one is exported
too (`os64_dom_outcome_fold`), for a host that dispatches inside a task of
its own, as yonder fires a script element's `load` inside its script's.
**A script** (`dispatchEvent`) runs the listeners as nested engine calls with
no checkpoint between them, which is what DOM.md asks: a checkpoint follows a
callback that returns with no script on the stack. A nested listener's error
is kept in the binding (`os64_dom_take_report`) rather than thrown into the
script that dispatched, as the standard reports it, and is the window's
error event at once; as the task closes (a task libdom opened, or a script
`os64_dom_script_ended` settles) it is the task's outcome under the task's
name when that is OK, else a line told to `options.failed`, and it is
cleared either way. Every engine
entry the binding makes is inside a task or a turn: the host's own calls are
`os64_js_call` on one invoking function, and everything else runs under a
call or an evaluation that is already armed.

`os64_dom_listens(type)` answers whether anything could hear a type: a
listener or a handler property is counted as it changes, and on<type>
content attributes are counted once per tree version by one walk of the
document. A host asks before it builds anything, so a `mousemove` over a
page with no handler costs no allocation and no engine entry. That walk is
public as `os64_dom_handler_attributes(doc)`, a mask `os64_dom_handler_bit
(type)` reads, and needs no runtime: a host whose page has not run a script
asks it before making one, so a page with one `onclick` gets its runtime at
the first click.

**Event handlers.** For `click`, `mousedown`, `mouseup`, `mouseover`,
`mouseout`, `mousemove`, `keydown`, `keypress`, `keyup`, `input`, `change`,
`submit`, `reset`, `focus`, `blur` and `load`, elements, the document and
window have an on<type> property, and an on<type> content attribute is a
handler. With the Modern Web switch on, so do `scroll` and `resize`; window
alone has `onpopstate` and `onhashchange`, and a MediaQueryList `onchange`
(§ The view, computed style and the session's history), window alone
has `ononline`, `onoffline` and `onlanguagechange`, whose events nothing
here fires (§ P1-W's rows); window, the document and every element have
`onerror`, window's and the document's hearing the events the binding fires
for a script's failures and an element's the `error` its host fires at it
(a picture, a script or a sheet that failed to load), and window has
`onunhandledrejection` and `onrejectionhandled` (§ P2a's rows);
window has `onmessage` and `onmessageerror`, whose events a posted
message's task fires (§ P2b's rows); window, every element and the
document have the media element's events' handlers (§ The media row);
and a document alone has `onreadystatechange`, `onvisibilitychange` and
`onprerenderingchange`, which HTML gives no content attribute, so no
element's attribute of that name is a handler (§ P1-Da's rows). With it
off none of these is a property, and
their content attributes are ordinary attributes that no event runs. A target's handler is one slot in its listener list, in the place
it was first set; a slot for an attribute the parser or innerHTML wrote goes
first (an element has its attributes before any script can reach it), and a
script's `setAttribute` makes its slot then. Window's slots come from the
body, which window predates: window takes in the body's attributes before
each listener added to it, and one found only at dispatch goes last, so
`<body onload>` runs after a `load` listener a head script added and before
one added once the body was parsed. The slot remembers the attribute
text it last saw, so a set, changed or removed attribute is noticed by
whichever route it changed. It compiles at the first dispatch or read that
needs it: `function on<type>(event){BODY}` inside `with(document)
with(form owner) with(element)`, HTML's three scopes. A body that does not
compile is reported once and stays absent until the attribute changes;
reading the property answers null. A handler that returns `false` cancels,
except window's `onerror` called for an ErrorEvent named `error`, which is
called with the event's message, filename, line, column and error rather
than the event, and cancels by returning `true` (HTML's special error event
handling); its attribute compiles as a function of `event`, `source`,
`lineno`, `colno` and `error`.
The body's window-reflecting handlers (`load`, `focus`, `blur`, and with the
switch on `scroll`, `resize`, `popstate`, `hashchange`, `online`, `offline`,
`languagechange`, `error`, `unhandledrejection`, `rejectionhandled`,
`message` and `messageerror`) are window's. For the ones every element has a
property for (`load`, `focus`, `blur`, `scroll`, `resize`, `error`) that is
so from `<body onerror>` and `document.body.onerror` alike, and a frameset's
the same, and for the others HTMLBodyElement has them too (0f's P6a's
WindowEventHandlers).

The body is first checked by the intrinsic Function constructor, taken
before any page script could replace it. QuickJS builds that function by
joining strings, so a body written to close the function early in both
shapes (`} + (f(), function(){`) still compiles, where a browser that parses
a FunctionBody refuses it. It is the page's own code in its own realm: it can
change when that code runs, not what it may do. A compiled value that is not
a function is a compile failure.

Native hosts can enable EventTarget callback settings with
`os64_dom_cluster_create_with_listener_settings`, which also enables timer
settings. Listener conversion captures the incumbent before options getters;
invocation prepares the listener object's associated realm before looking up
`handleEvent`. Captured settings, executable code and target activity have
separate eligibility checks, including after a getter adopts the target.
Once-removal and reentry retain the invocation's capture; plain target cycles
remain collectable. HTML on-event handler slots, Promise callbacks and origin
checks remain separate work. Ordinary cluster construction and Yonder retain
their existing mode. See the [listener settings contract](../../docs/design/pending/IFRAME_F4_LISTENER_SETTINGS.md).

## Timers

`setTimeout`, `setInterval`, `clearTimeout` and `clearInterval`, on window.
Ids count from 1 and are never reused within a page; 4096 may be live at
once, and one more throws `QuotaExceededError`. A string handler is a script
evaluated in global scope (the old web's `setTimeout("tick()", 1000)`); a
function is called with `this` as window and the extra arguments. A delay
wraps as a 32-bit integer and below zero is zero; a timer nested more than
five deep is clamped to 4 ms, as HTML clamps it. The table holds callbacks
and arguments, so it is the registry's third list. The binding's own
timers (AbortSignal.timeout, an XMLHttpRequest's timeout, an idle
callback's timeout) are in the same table and draw from the same ids, and
`clearTimeout` and `clearInterval` pass over them.

The host drives it in its own clock (`options.now_ms`):
`os64_dom_timer_next` says when one is next due, and
`os64_dom_timer_fire` runs at most one due timer as one task: the first
queued, a timer with no delay being queued as it is set and one with a
delay at the first look after it falls due, by due time and then in the
order set. `os64_dom_task_due` is that look, and says whether the page's
next task is a timer or a message (MODERN_WEB.md § The order of the queued
tasks). An interval is re-armed before its
callback runs, so a callback that clears its own interval wins; a callback
that clears the timer that is running finishes running.

For the host's record of what each timer costs, `os64_dom_timer_sites` asks
setTimeout and setInterval to remember the function that called them: its
name and where it is defined (a script's address, `the page` for an inline
one, or the engine's own name for code with neither, such as eval's; a
native caller is `[native]`), the first `OS64_DOM_TIMER_SITES` distinct ones
each by itself and any after them as one past the table.
`os64_dom_timer_site` says the site of the timer the last fire ran. Off,
the default, nothing is remembered; dropping the timers at departure lets
the table go too, and leaves the sites off. `os64_dom_timer_counts` says the
timers live and, while the sites are on, the timers armed (each set, and
each interval's re-arm) with the entries of the due-ordered list those arms
walked past: what keeping the list in order costs as it grows.

Native hosts can opt into checked timer settings by creating the cluster with
`os64_dom_cluster_create_with_timer_settings` before runtime execution. Callable
conversion captures its incumbent before delay conversion; delivery separately
uses the callable's associated entry, executable-target eligibility and script
report owner. Captures survive self-removal and are released on cancellation,
refusal and drain. Unprepared Promise jobs cannot register callable timers in
this mode. Other callback families and origin checks remain separate work;
ordinary cluster construction and Yonder do not enable this mode. See
[the timer settings contract](../../docs/design/pending/IFRAME_F4_TIMER_SETTINGS.md).

Native hosts can additionally enable frame, idle and microtask callback
settings with `os64_dom_cluster_create_with_scheduled_settings`. It extends
the listener/timer opt-in, capturing before idle options conversion and
preparing associated entry and incumbent for both idle routes, frame batches
and queued microtasks. Frame/idle callbacks in this mode use WebIDL's undefined
receiver; the legacy mode retains its window receiver. Native queues transfer
captures through removal; private engine job holders trace and release them
on execution or discard. Promise callbacks remain a separate integration gate.
See the [scheduled callback contract](../../docs/design/pending/IFRAME_F4_SCHEDULED_SETTINGS.md).

## Asks

A script's task must not reach widgets or the model, so what a script asks
of the page is recorded and performed by the host after the task.

**Navigation**, one slot, the last ask of a task winning
(`os64_dom_take_navigation`): `location.href =`, `location = `,
`location.assign`, `replace`, `reload`, `hash =` (the address with its
fragment replaced), `history.back/forward/go` (`go(0)` reloads), a link's
`click()`, and a form's submission. With the Modern Web switch on,
consecutive `back/forward/go` in one task add up to one traversal of their
sum. Addresses are resolved exactly as
a link's are, by libpage's own steps with the base as the tree stands
(`os64_dom_resolve`, which a host uses for a script's `src` too); `hash =`
stays in the page. With the Modern Web switch on and a history host
installed, an address that moves only the fragment is no ask: the host makes
it at once (§ The view, computed style and the session's history), and one
it refuses is asked for instead. A form's ask comes with its nodes held; a
link's comes with no node, but with what the link said when its click's
listeners had run (`os64_dom_navigation_t.link`), so a link taken out,
changed or moved in the same task is followed as it was clicked, as Chrome
159 follows it. `location`
reads the page's address and its parts; `history.length` reads the host's
count of entries, and 1 with no host or the switch off. `window.status`
reads back the last string a script set, as HTML keeps it, and
`defaultStatus`, which no standard has, accepts an assignment and reads
empty; the status line itself is the browser's and shows neither.

Inactive document services cannot enqueue navigation. Default Location requests
refuse with InvalidStateError; retained data names the binding's saved address.
The private origin-bearing context path instead resolves retained Locations
through the active document, checks the original relevant global against the
pre-WebIDL caller and the active document against entry settings, and routes
navigation through native policy. Discarded contexts supply the blank URL and
no navigation; inactive targets without committed discard refuse. See
[retained Location](../../docs/design/pending/IFRAME_F4_LOCATION_CONTEXT.md).
Origin-bearing bootstrap also installs the private
[Location property layer](../../docs/design/pending/IFRAME_F4_LOCATION_EXOTIC.md):
current-origin property checks, reflective defaults, immutable prototype and
bounded descriptor caches. Cached cross-origin operations retain their original
Location target while invocation rechecks navigation authority.
Taking an inactive document's legacy pending ask discards its node holds.
A host publishes contexts and their WindowProxies through `dom/frames.h`
(§ The frames row). History uses its specified SecurityError
inactive behavior, described below.

**Element actions.** `click()` is a synthetic click: the event, then the
element's activation unless a listener cancelled it; with the switch on the
event is a MouseEvent and its dispatch runs the activation, an element
with none passing it to its nearest ancestor that has one (§ The Modern
Web's surface, the UI events row). A checkbox or radio
changes before its click and is put back when the click is cancelled
(otherwise `input` and `change` follow); a link asks to be followed; a
submit button fires `submit` at its form and, uncancelled, asks for the
submission; a reset button fires `reset`. An element already being
clicked ignores another `click()` until its own finishes (HTML's
click-in-progress flag); another element can still be clicked from its
listener. `form.submit()` asks without a `submit` event, `requestSubmit()` with one, and `reset()` fires `reset`.
With the Modern Web switch on, a submit button's click and
`requestSubmit()` first validate the form's constraints, unless the
submitter's `formnovalidate` or the form's `novalidate` says not to, and
stop before `submit` when they fail (§ The Modern Web's surface, the
validity row); `form.submit()` validates nothing. A reset not cancelled,
`focus()`, `blur()` and a control's constraint problem reported
(OS64_DOM_ACTIVATE_REPORT, whose sentence `os64_dom_report_message`
keeps) reach the host through `options.activate`, which records them.

## Script elements

`os64_dom_script_kind` is HTML's type rule (type, else language, the sixteen
JavaScript MIME essences, `module`, `importmap`; a type is trimmed only to
be asked whether it is JavaScript's, so `type=" module "` is none of
them), and every caller asks it. ALREADY
STARTED is a held node in the binding's table: `os64_dom_script_start` marks
a script the host runs, and a script of another document of the lifetime
group that the host's parser stopped at after a script moved it there
(HTML's prepare ends at "the parser document is not the element's"), which
then never runs; a script innerHTML parses is born started, and a
clone of a started script is started. When a verb connects a classic,
module or import map script that has not started (an `appendChild` of a
`createElement('script')`), the binding marks it and tells the host through
`options.script_connected`, whose answer is TAKEN (the host has it) or RUN.
RUN, for a classic script with no `src`, runs it inside the verb, before
the verb returns, in the realm of the document it was connected to, and
tells the host how it ended through `options.script_ran`
(docs/design/pending/SCRIPT_INSIDE.md). A script with no `src` and no text
is neither marked nor told, nor is one whose text the document's Trusted
Types policies refuse;
moving a started script tells nobody, and one connected to a document of
its own (§ Documents of their own) is marked and tells nobody. A host that
sets no callback gets no notices and no marks.

A host that runs modules asks two more things of the binding (MODERN_WEB.md
§ Slice 3, as built): whether a response's `Content-Type` names JavaScript
(`os64_dom_javascript_mime`, the same sixteen essences, as a module's
response must be), and the address of the classic script a name of the
binding's stands for (`os64_dom_script_address`, the inverse of
`os64_dom_script_name`), which a dynamic `import()` in that script
resolves against. And it parses an import map's JSON
(`os64_dom_import_map`, MODERN_WEB.md § Import maps, as built): as one
task named as the script, throwing what HTML's "parse an import map string" throws
(the JSON's SyntaxError; a TypeError for a top-level value, an `imports`,
`scopes` or `integrity`, or a scope that is no object), which the window
hears as a task's exception, and otherwise handing the host each entry
of `imports` and of every scope in JSON.parse's order, a value that is
no string as none. The normalizing, the merge and the resolution are the
host's. With the switch on, `HTMLScriptElement.supports(type)` answers
true for `classic`, `module` and `importmap`, the types this window runs,
and false for anything else.

## `document.write`

The host's `options.write` is the whole of this library's knowledge of
parsing. `write` and `writeln` join their arguments, each converted as
`String()` would and normalized as every other string the binding hands
over (a NUL or a lone surrogate becomes U+FFFD), `writeln` adding a newline
even with no arguments; the joined text is one allocation charged to the
binding's budget, refused as `QuotaExceededError` before the host hears of
it, and borrowed by the host for the call. The host answers libhtml's
status. Only `OS64_HTML_BAD_ARGUMENT` — there is no insertion point: the
parse has ended, or the caller is not the script the parse is stopped at —
reaches the script, as `InvalidStateError` with one sentence: "document.write
after the parse has ended would replace the document, which this browser
does not do". Anything else, a refusal of the parse included, is the page's
and not the script's, and `write` returns `undefined`. A host with no
callback has no parser, and every write is that refusal.

With no `options.reopen`, `document.open()` asks the host with an empty
write and answers the document when there is an insertion point (an open
over the running parser changes nothing); otherwise it throws the same
`InvalidStateError`, since any other `open()` would make a new document,
and `document.close()` does nothing. Which writes have an insertion point
is the host's rule, not this library's (yonder's is DOM_D9.md's: the script
the parse is stopped at, or one a written parse runs, while it runs).

**A host with `options.reopen` reopens the window's document**
(`os64_dom_reopen_t`, dom.h § THE WINDOW'S DOCUMENT REOPENED; IFRAME.md
§ A frame's document reopened). The three verbs on a window's document
called from another binding of the cluster go to the binding whose window
document it is, and its host. The host first answers where a write goes:
at the running script's insertion point (`options.write`, and `open()`
answers the document unchanged); nowhere, while a script from a file or a
module of the document runs (the write is ignored and answers `undefined`;
`open()` takes it as no insertion point); or nowhere. With no insertion
point, a write goes to the written parse in hand, or, with none, runs the
document open steps first, as `open()` does: the entry document's origin
against the document's, each the one its binding stores
(`d_document_origin`; `SecurityError`); a table with no `prepare` (a
document the host never reopens, as yonder's root) throws
`InvalidStateError` before anything is readied; the host's `prepare`, which may
still refuse with nothing changed; the listeners and handlers of the
document and of its window erased (`d_handlers_erase`,
`d_window_handlers_erase`), the document emptied, its address the entry
document's without its fragment and its fallback base that address (a base
inherited from its creator, `options.base_url`, is let go), or, when the
entry document is this one, both as they were, its readiness `loading`;
then the host's `commit`, told that address (NULL when it is kept) and
whether the frame element is hearing a load this binding fired for the
document's end, so the host can keep HTML's mute iframe load flag on the
document. An emptying that failed is thrown after the
commit. A classic inline script the
written parse stops at runs inside the call that wrote it (the inner run,
`d_script_connected`), and the parse resumes. When a call reaches the end
(`close()`, or the write after a stopped script's), what fires there and
then is Chrome 159's order: readiness `interactive`, `DOMContentLoaded`
unless the host holds it, readiness `complete` whatever is held, then the
window's `load` and the frame element's, in the realm that owns each,
unless the host holds the load. What is held the host fires later, and its
dispatch finds the readiness already there. A listener that reopens the
document ends the sequence, and an open and close inside the element's own
`load` fires it no second load: the host's end names no element for a
document it keeps muted, inside the call or after.

## Documents of their own

`document.implementation` (`implementation.c`; DOM § 4.5.1) is on every
page, the switch off included: it is in every browser that ever ran
jQuery, whose `parseHTML` builds its nodes in a document of its own so
that the markup runs nothing and fetches nothing until it is put in the
page. One DOMImplementation per document, made when first asked for.
`createHTMLDocument(title)` makes `<!DOCTYPE html><html><head><title>
title</title></head><body></body></html>`, the title element and its text
only when a title is given; `createDocument(namespace, qualifiedName,
doctype)` an XML document holding the doctype and then the element
createElementNS would make, either absent when not asked for;
`createDocumentType` a doctype; `hasFeature()` answers true, as it is
specified to. The `DOMImplementation` interface object is a Modern Web
row.

**A new document lives in the page's arena** (libhtml's
`os64_html_create_document`): a second DOCUMENT node there, under the DOM
Standard's rules for a document's children and none of the window's own
(its element may be anything and may go). Its nodes are the page's nodes
to every verb, hold and wrapper, so one appended to the page is MOVED and
keeps its identity, wrapper, expandos and listeners: that is what
adoption does here. It is freed with the page and charged to its caps, as
a fragment is.

**Which document a node belongs to** comes from native node metadata,
including detached nodes that have never had wrappers. Adoption changes
this association and preserves the immutable creation realm. Additional
Document roots and their inert template Documents stay arena-owned until
teardown; this uses no snapshot pin and does not prevent detached children
from reclaiming. The wrapper table supplies stable JavaScript identity.

**`importNode(node, deep)` and `adoptNode(node)`** (Modern Web members of
Document) are the explicit doors to the same record. importNode is
cloneNode's copy (`d_node_clone`) with the receiver as the copy's
document, so a template's contents imported into the page come back with
their custom elements upgraded, which they never were inside the
template; `deep` is a boolean (DOM's newer `{selfOnly}` dictionary is not
read). adoptNode takes the node out of its parent and records the
receiver; when that is another document, each custom element in it is
owed an `adoptedCallback`, queued behind the removal's disconnections in
the [CEReactions] queue, and a later insertion there is no second
adoption. An Attr on an element is taken off it first, as other browsers
do, since an attached Attr's document here is its element's. A Document is
a NotSupportedError for either.

**It has no window.** Its `location` is null and assigning to it throws;
it is cookie-averse; it has a parser of its own for `open`, `write` and
`close` (below), never the page's; a link in it navigates
nowhere, a form in it submits nothing (not even the event), focus and
blur there reach no host, and a form's reset there fires its event and
resets no control, since the host carries resets out on the page's model
(DEBTS.md). A script connected to it is marked
started and runs nowhere, then or after it moves into the page, as a
script innerHTML parses is; a handler attribute in it is not compiled and
reads null until its element is the window's. Its body reflects no handler
onto window (HTML § 8.1.8.1): `onload` there reads null and an assignment
changes nothing. Scripting is off for its nodes (`d_scripting`), so
innerHTML and insertAdjacentHTML parse a `noscript`'s contents there as
markup. It is connected as DOM means it (`d_connected`: isConnected, a
`form` attribute's lookup), and not in the window's tree, which is what a
script must be in to run (`d_in_window_tree`).

**An XML document** keeps an element name's case at creation, and its
createElement makes HTML elements when it was made for the HTML namespace
and refuses otherwise. Past creation such an element reads as an HTML
document's would (`nodeName` uppercased, a tag query and attribute names
folded, selectors case-blind), since the binding asks an element's
namespace and not its document (DEBTS.md). libhtml's tree holds elements of the HTML, SVG and MathML
namespaces only, so an element in no namespace, or another, is a
NotSupportedError, from `createDocument`, from such a document's
`createElement` and from `createElementNS`. A new document is in
no-quirks mode, and its `compatMode` says so (and then what its writing
made it, below); a query or a style attribute in it reads with the
window's mode, which a quirks page's class selectors show. An XML document
throws InvalidStateError from `open`, `write`, `writeln` and `close`, as
the standard says.

**An HTML document of its own takes `open()`, `write()`, `writeln()` and
`close()`** (`implementation.c` § THE WRITER; HTML § 8.4): each drives a
parser libhtml makes for that document in the page's arena
(`os64_html_parser_for_document`), building the tree in place, so a
streamed panel can be written into an element a script has already moved
into the page, and later writes land there. A write with no open opens
it, a write after `close()` opens it again, and `open()` erases the
listeners and handlers of the document and everything in it (the Window's
are kept: it has none), removes its children and gives it a new parser;
`readyState` reads `loading` from the open to the close. `close()` parses
the end and fires `readystatechange` (interactive), `DOMContentLoaded` and
`readystatechange` (complete) at the document before it returns, and no
`load`: Firefox's order, and the binding follows Firefox where it and the
standard differ. The writer is the record of the binding whose arena holds
the document, whichever window's method was called. A retired binding (a
removed frame's) still serves it, opened, written and closed as while the
frame lived, as Chrome does, and what it opens after departure is freed
when the cluster drains or the binding is freed; a closed or recovering
binding throws. An XML document throws InvalidStateError from all four
before anything else is asked, whoever owns it. A write to ANOTHER
window's own document throws InvalidStateError (that window's methods
write it). A write's text is handed over as QuickJS holds it, so a stream
of small ASCII writes allocates nothing in the binding or the parser's
buffers once they have grown; what it allocates is the tree's own storage.
A refusal of the parse (the page parser's limits) throws from the write
that met it, keeps what was parsed, tells the host once
(`options.refused`) and ignores later writes until `open()` or `close()`.

How it differs, beyond the standard's own words:

| Behaviour | Here | The standard / other browsers |
|---|---|---|
| A write, open or close from a reaction the write caused (a custom element's constructor, `connectedCallback`, `attributeChangedCallback`) | InvalidStateError: the guard covers the parse and the reactions after it | Firefox throws; a MutationObserver's callback, after the write, may write, here and there |
| A custom element the write makes | upgraded when the write's reactions run, not constructed as the parser makes it (DEBTS.md) | constructed synchronously |
| `open()`'s removal of the children | one MutationObserver record a child | one record for the whole "replace all" |
| `readystatechange` for `loading` at `open()` | not fired: the erase has just removed every listener that could hear it | fired |
| A written `<script>` | never runs, then or after it moves into the page; its `text` reads its code, for a page that runs it in a script of its own | the standard's answer and Firefox 161's; not captured for other browsers |
| `<noscript>` written | markup, since scripting is off for a document with no window, as the standard says | Firefox 161 keeps its contents as raw text (DEBTS.md) |
| Text told to listeners | a character at a time, as the page's own parse tells it (DEBTS.md has the cost) | |
| Two parsers open at once (the page's and a made document's, or two made documents') | allowed: the guard is per document | allowed |

What a parser's link reaches, against what a script's insertion does:

| What | Reached by the made parser's link? |
|---|---|
| Scripts connected | no, by design: born started, so they never run |
| Pictures, sheets, `<base>`, `<title>`, collections, ids, the page model | yes: the tree's version and the change log, as for the page's parse |
| Frames | yes: an iframe placed is stamped as the page parser's are |
| Mutation observers, custom elements, live ranges, named access, iterators | yes: the listener every change reaches |
| A newly connected checked radio unchecking its group, a select's reset | partly: right when the written control lands after its peers, which a stream's append does; wrong when it lands before one (DEBTS.md) |

## Attributes as nodes

`Element.attributes` (DOM § 4.9.1, NamedNodeMap) and its items, each an
`Attr` (§ 4.9.2), with `document.createAttribute`/`createAttributeNS` and
Element's `getAttributeNode`/`NS`, `setAttributeNode`/`NS` and
`removeAttributeNode` (`attr.c`). Classic surface, on every page, the switch
off included: it is DOM Level 1's, and jQuery 1's support probes read it at
load. The `Attr` and `NamedNodeMap` interface objects are the interfaces
row's.

**An Attr is a view of its element, not a tree node.** libhtml keeps an
element's attributes as a list of names and values, so an Attr is what
`style`, `classList` and `dataset` are: a registry entry whose `target` is
its element, given a qualified name and a namespace. The binding keeps one
per element and name, made when first asked for, so the same object comes
back for as long as the attribute exists (`attributes[0] ===
getAttributeNode('id')`). Its value is read from the element by name at
every read and written through the element's attribute; nothing is held
across page code. It is a Node: `nodeType` 2, `instanceof Node`, and
`Attr.prototype` answers every member `Node.prototype` has for itself
(`nodeName` its name, `nodeValue` and `textContent` its value, no parent,
siblings or children, `childNodes` an empty list, not connected,
`ownerDocument` its element's document or the one it was made in or left,
the insertion verbs HierarchyRequestError, `removeChild` NotFoundError,
`cloneNode` a detached copy, `contains` itself), and is an EventTarget
whose dispatch path is itself. A tree verb handed an Attr refuses it as DOM
does (HierarchyRequestError to insert one, NotFoundError as a reference or
to remove one, `contains` false); a `Node.prototype` member called on an
Attr itself is the TypeError "an Attr is a Node with no place in the tree"
(DIVERGENCES.md), but for the comparisons (`compare.c`), whose one
function is Node's and Attr's both.

**The map holds no snapshot either.** `length`, `item(i)`, the indices
(live, read-only) and the names (each attribute's qualified name, an HTML
element's names with an uppercase letter left out, unenumerable, and
hidden behind a name the prototype chain has) walk the element's list at
each call. A walk that runs page code in its middle reads the list as it
stands at its next step; a name is looked for after the prototype chain is
asked, which may run page code. The map is iterable as an array. The last
element walked is kept as an array of its attributes, used only while the
element's list is the one copied (libhtml's version has not moved, the
list starts where it did and its last attribute is still last), so
`length` and the i-th attribute are a step each, and a walk over all of an
element's n attributes in one call, forwards or back (an iteration,
`Object.keys`, `for..in`, a countdown from `length`), takes a number of
steps linear in n; the DOM host holds each kind of walk to that
(`d_attr_steps`).

**An Attr leaves its element at one door.** Every attribute the binding
sets or removes goes through `d_set_attr`, and the parser and libpage
remove none, so a removal by any verb (`removeAttribute`,
`toggleAttribute`, a `dataset` delete, `removeAttributeNode`,
`removeNamedItem`, a replacement by `setAttributeNode`) copies the value
into the Attr before the attribute goes and detaches it: `ownerElement`
null, its last value kept, a value of its own taken from then on. A removal
with no room for that copy is refused whole (QuotaExceededError). A
detached Attr is charged to the binding's budget until the page goes, like
every entry. `tools/test_dom_host.sh` refuses a build that calls an
attribute verb anywhere else in libdom. **The backstop:** an attached Attr
whose attribute its element no longer has reads as detached and empty, and
the host is told the rule was broken (`options.broken`: yonder's record
says `FAILED page: an attribute left its element outside libdom`).

**Setting an Attr.** `setAttributeNode` takes a detached Attr onto the
element (its value set through the door; a new name goes last, a replaced
one keeps its place), answers the Attr it replaced, detached with its
value, or null; an Attr this element holds is answered as it is; one
another element holds is InUseAttributeError. libhtml's verbs set an
attribute by qualified name, keeping the namespace of one that is there and
giving a new one none, so an Attr is set only where the tree would keep its
name and namespace both: an Attr in a namespace where the element holds
that name in it, one in none where the element does not hold its name in a
namespace. Anything else is NotSupportedError (DEBTS.md). `createAttribute`
folds its name in an HTML document; `createAttributeNS` is DOM's "validate
and extract", split at the first colon as `createDocument` splits an
element's name.

## Proof boundary

`tools/test_dom_host.sh` tests the actual target engine core and a separately
ASan-instrumented target-profile engine, with sanitized bindings/tree/state.
`tools/test_dom_events.inc` holds a case per rule of § Events, § Timers,
§ Asks, § Script elements and § `document.write`, and
`tools/test_dom_mutants.py --events` a mutant per rule;
`tools/test_dom_implementation.inc` holds a case per rule of § Documents of
their own, and runs jQuery 3.5.1 and 1.12.4 whole;
`tools/test_dom_attributes.inc` a case per rule of § Attributes as nodes,
and `tools/test_dom_mutants.py --only attr-` a mutant per rule;
`tools/test_dom_window.inc` a case per rule of § P1-W's rows;
`tools/test_dom_document.inc` of § P1-Da's rows; and
`tools/test_dom_report.inc` a case per rule of § P2a's rows, and every
allocation a failure's events make refused in turn; and
`tools/test_dom_message.inc` a case per rule of § P2b's rows, the bounds
a page can size, and every binding and engine allocation of a clone, a
message and an idle callback refused in turn. `domtest` exercises
the shared-library boundary and heap in ring 3. These are library proofs; yonder's loop is proven with its own
harness. Result counts are recorded in DOM.md after the final source freeze.

D6 holds wrapper identity keys, query roots and cached query answers. A
successful refresh holds its complete successor before releasing the old
answer; refusal preserves the old holds. Native holds survive drain and
engine finalizers and are released by `os64_dom_free` after engine destruction.
Copied JavaScript strings retain no native snapshot bytes. Hosts select fatal
or D8's opt-in reporting/reclaiming destruction at runtime creation. Both use
the same drain/destroy/free ordering; the reporting host consumes the teardown
report and logs/counts leaks. Independent D8 acceptance is required before
scripting is enabled for ordinary browsing.

## Synchronous geometry

`os64_dom_set_geometry` installs an owner-thread native provider separately from
the binding options. The provider supplies fresh layout at the current view
size and zoom, copies CSS-pixel values into `os64_dom_geometry_t`, and retains
no engine values. Missing or refused HTML geometry throws InvalidStateError.
Element exposes offset and client dimensions/positions, offsetParent,
and getBoundingClientRect. A rectangle is a detached numeric snapshot: a new
`DOMRect` (`rect.c`) with the Modern Web's switch on, a plain object carrying
the same eight numbers with it off. With the switch on, getClientRects answers a
`DOMRectList` holding the border box when the provider says the element has a
layout box (`os64_dom_geometry_t.boxed`), and an empty list when it has none:
one rect for the whole element, where a browser answers one per fragment
(DEBTS.md).
Non-HTML elements return numeric zeros, a null offsetParent, a zero rect and an
empty list of rects without asking the HTML provider; SVG layout is outside
this slice. Layout counts and
elapsed microseconds are available through `os64_dom_geometry_stats`, including
failed attempts. A read that made a layout checks the callback budget at once;
one answered from a layout already made charges a small fixed weight to the
binding's work counter, which checks it when the count reaches its threshold
(internal.h § The work counter). A failed check preserves the turn's sticky
limit classification. See [D10](../../../docs/design/pending/DOM_D10.md)
for provider semantics, stack measurements and the browser integration boundary.

## Intersection observations

`IntersectionObserver` (`intersection.c`; INTERSECTION_OBSERVER.md) does not
ask the geometry provider element by element. The host installs a BATCH
provider (`os64_dom_set_intersections`), and at its rendering step, after
the animation frames and the layout they asked for, calls
`os64_dom_intersections_update`. That hands the provider every observed
(target, root) pair in one call; the host answers each from the layout it
is about to paint, never one made for it: the target's bounding box, the
clips of its containing-block chain up to the root, and the root's
rectangle. The binding does the standard's arithmetic over the answers and
queues entries as C records; nothing enters the engine there. The
delivery task (`os64_dom_intersections_fire`) makes them
`IntersectionObserverEntry` objects and calls each observer, in the order
the page made them, with a checkpoint after each. An observer is held
while it has targets or entries waiting, as a MutationObserver is while it
observes.

## Resize observations

`ResizeObserver` (`resize.c`; INTERSECTION_OBSERVER.md § 11) asks the same
way, through its own batch provider (`os64_dom_set_resizes`): each observed
target's box sizes in one call. Its step is different in kind. The
standard calls resize callbacks INSIDE the rendering step and measures
again after them, so `os64_dom_resizes_step` is one task that gathers,
calls each observer with entries in the order the page made them, asks the
provider again (which may lay the page out: a callback's change must be
measured), and repeats only for targets deeper than the shallowest it just
reported. One left over is the loop error, an `ErrorEvent` at `window`.
The host runs the step when its layout moved or a report is owed
(`os64_dom_resizes_owed`: a target's first, one the last step's loop
passed over, or what a step left undone: a refused gather, a callback
whose entries could not be made). An observer is held while it observes.

## Traversal

`document.createTreeWalker` and `createNodeIterator`, with `TreeWalker`,
`NodeIterator` and `NodeFilter` (`walker.c`; DOM § 6), are a Modern Web
row. The moves are the standard's steps over libhtml's links, and a walker
traverses one node tree: a template's contents are no element's children,
and a shadow root is no child of its host. A walker's record holds
its root and its current node (an iterator's reference) with libhtml's
hold, and a traversal holds the node it stands on, since the filter is
page code that may take that node out of the tree, whose subtree libhtml
would otherwise reclaim at once. Removals reach a live NodeIterator as a
mutation consumer, which runs DOM's pre-removing steps from the record of
the removal (the parent and the siblings the removed run lay between) on
its reference and, while a traversal is running, on the traversal's
position, which the reference becomes when a node is accepted; so a filter
that removes the node it is filtering returns that node and leaves the
iterator where the removal put it, as WPT's
`NodeIterator-removal-during-filtering.html` asks. libhtml tells a move's
removal once the node is placed, so the steps' walks step around the nodes
the change moved, which is the only way the tree then differs from the one
the steps read; and a removal that takes the root out of its tree leaves
the iterator as it is, as WPT and other browsers have it. An iterator
walked from its own filter never touches the running traversal: it
answers null when there is nowhere to go, and InvalidStateError when its
filter would be asked. A current node set
outside the root makes `nextNode` end with null where DOM's steps would
filter the same node for ever. Lifetime is the observers': a finalizer
marks its record dead, and the dead are swept when the next walker is made
and at teardown, which releases the holds. An Attr root is a TypeError
(DEBTS.md).

## Shadow trees

`shadow.c` (docs/design/pending/SHADOW_DOM.md § 7) is what a page reaches
of libhtml's shadow trees, all behind `options.shadow_trees` and the Modern
Web switch, as one switch: Element's `attachShadow`, `shadowRoot` (an open
root's only), `slot` and `assignedSlot` (a slot in a closed tree is not
handed out), Text's `assignedSlot`, `Event.composed`, the `ShadowRoot`
and `HTMLSlotElement` interfaces with their members, and `onslotchange` on
window, elements, the document and a root, with its content attribute (an
event kind of its own, a handler only with the switch on). A root and a slot keep
their kinds' prototypes refined (`d_node_prototype`), so every member and
receiver check of DocumentFragment and HTMLElement applies to them.
`slotAssignment: "manual"` and `assign()` are NotSupportedError, and so is
attaching to a custom element whose definition disables `shadow`.

A root's `activeElement`, and the document's, is the focused element
retargeted against it, so the document sees the outermost host. `slotchange`
fires at the mutation observers' notify (observer.c), after their
callbacks: the slots whose assigned nodes changed since they last reported
(`os64_html_slot_changes`) are taken first, so a change a callback makes
waits for the next notify. A clone queues the notify too, since its slots'
first assignment comes from no change the dispatcher saw. The event path is
§ Events'.

Constructed sheets and adoption (`adopted.c`, SHADOW_DOM.md § 12, D4b) come
with the same switch: `new CSSStyleSheet()`, `replace` (a Promise of the
sheet) and `replaceSync`, which keep the text and a generation for the host
and refuse a sheet a node owns; and `adoptedStyleSheets` on the document and
a shadow root — one array per root, a Proxy over a plain array from an
embedded factory, whose traps check each value going in (a constructed sheet,
else TypeError or NotAllowedError) and report each change. A change moves the
document's version (`os64_html_touch` at the root, and at every root adopting
a replaced sheet, each only when a host reads it: never a made document's,
`d_sheet_root_touch`), since an adoption moves no node and the host restyles on
the version; the host reads a root's sheets with `os64_dom_adopted`, each
one's replaced text, or its rules' joined once a script changed them, NULL
when they cannot be joined (the rules row; a replace starts again from the
text).

## The CSS namespace

`CSS` (`css.c`) is a WebIDL namespace object with `escape` and `supports`.
`escape` is CSSOM's "serialize an identifier", done over the string's
UTF-8 form (a lone surrogate passes through as QuickJS writes and reads
it). `supports` is libgarb's own `@supports` judgment
(`garb_supports`, `garb_supports_property`), so a page's feature test and
a sheet's `@supports` rule answer alike, except that `supports` reads as a
no-quirks document does in any page, as other browsers' does.

## The global-miss census

`os64_dom_set_global_miss` tells an owner-thread hook each name a lookup on
`window` did not find: a bare name, `typeof`, `window.x`, `window['x']`,
`globalThis.x`. It does not hear `in`, `hasOwnProperty` or a descriptor
ask; those are the question census's (below). In a cluster, where `window`
and `self` are the window's proxy, the proxy tells the window's hook what
a lookup through it missed, whichever same-origin window's script looked
(`frames[0].x`, `parent.x`), while the census is on in the window read,
the reading script's and the one the read runs in (dom.h,
`os64_dom_set_global_miss`, says which; `d_census_script_listens`); a
window of another origin refuses the lookup. The hook hears the name
before the lookup answers, and the answer (undefined, or the
ReferenceError) is unchanged, so feature detection sees
what it always saw. It must not enter JS. The engine side is libjs patch
0008. Yonder's page file is the consumer
([YONDER_DIAGNOSTICS.md](../../../docs/design/pending/YONDER_DIAGNOSTICS.md)).

## The member census

`os64_dom_set_member_miss` tells an owner-thread hook each name a lookup
did not find on one of the platform's own objects: `navigator`, `screen`,
`performance`, `history`, `location` and the document, and every
constructor on `window` and its `prototype`, the objects there when the
hook is installed (before a page runs, so the platform's and the
language's, and none of the page's); and on a module's `import.meta`,
heard as `import.meta`, whenever its module was compiled. The hook hears the interface's name
(`Navigator`, the constructor's name on window), the member's, and
whether the object was the constructor itself. An instance of a platform
interface (an object whose immediate prototype is a watched prototype, a
2D context, a `DOMPoint`) is heard as that interface, a page's
`Object.create` over the prototype included, unless it is a node or an
event, a style declaration, an instance of an interface with named
properties, or the language's (classic.c § THE INSTANCES; libdom marks
the prototype for its instances, libjs patch 0064). A lookup on any other
object is not heard, an element's, an event's, a page's subclass's, or
one whose chain passes through a watched object further up, nor is a
lookup that starts at a watched object for another receiver (a proxy's or
an exotic object's forward, `super`), save one that begins at an exotic
prototype for a receiver whose plain chain reaches it without the name,
which the engine hears as that receiver's (libjs CONTRACT.md, the resumed
walk), and neither are `in`, `hasOwnProperty` and a descriptor ask (the
question census's). A lookup by another same-origin window's script is heard by
the hook of the window that made the object (libjs patch 0064), while the
census is on in the three windows dom.h names (`os64_dom_set_global_miss`).
The answer is unchanged, the hook must
not enter JS, and it is heard only while the global-miss hook is set.
libdom marks each watched object for the engine (libjs patch 0052) and
keeps a table, sorted by address, of what each is heard as (`DCensus`,
classic.c), holding only objects its own realm made. An `import.meta` is
in no table: libjs marks each, and libdom knows it as the one marked
object of its realm with no entry and no prototype (`census_named`).
Installing the hook
again makes a new table, a departure's finish clears every hook and the
table (`d_member_census_detach`), and the binding's end frees it. A framed
window's `location` forwards its lookups to the object behind it, where
the engine hears nothing for it, so its forward tells the miss itself to
the location's window (`location_get`, `d_member_miss_heard`).

## The question census

A page finds out what the platform has by ASKING as often as by reading,
and a question is a different act from a lookup: a record that heard both
on one hook could not say afterwards which names a page only asked about.
So questions have hooks of their own, and the miss hooks hear lookups
alone. `os64_dom_set_global_asked` tells an owner-thread hook each name a
page's question about `window` found missing, and
`os64_dom_set_member_asked` each name one about a watched object found
missing, with the interface and whether it is the constructor itself,
named from the member census's table (so only while the member hook is
installed). A question is `in` or `Reflect.has` answering no, or an
own-property question (`hasOwnProperty`, `Object.hasOwn`, a descriptor
query, `propertyIsEnumerable`) answering no for a name nothing on the
object's chain has: `navigator.hasOwnProperty('userAgent')` is no in every
browser, the name being the prototype's, and is not heard. The engine
hears it where the page asks (libjs patch 0063), after the answer, which
is unchanged. A window's proxy is heard as that window's `window`,
whichever same-origin window's script asks: every proxy carries the
engine's member mark from birth (`d_window_proxy`), and libdom answers a
question about one for the window it names now, through that window's
hooks (classic.c `census_proxy_window`), once that window's global-miss
hook is set, whichever window made the proxy: a context's proxy keeps the
realm of its first window for life, and when that realm has no hooks the
engine hands the question or listing to the asking script's realm (libjs
patch 0064, `js_census_hearer`), whose hooks answer it the same way. A
question about an instance of a watched interface is heard as that
interface, as its miss is (§ The member census). A question about
another window's watched object is heard by that window's hooks, and a
question about a window or a watched object only for a script of that
window's origin (classic.c `census_asker_may`). Not heard: a page's own
object (a `Proxy` over a watched one among them), a chain a page's `Proxy`
answers for, an object whose chain passes through a watched one further
up than its immediate prototype, and any question from a script of
another origin, which is refused or, for an object it may reach (a frame's
guarded `location`), heard by neither window. libdom's own forwards (the
window proxy's and a framed `location`'s reads) are lookups and stay on
the miss hooks. Both hooks are heard only while the global-miss hook is
set, must not enter JS, and are cleared when the binding ends.

## The listing census

`os64_dom_set_member_listed` tells an owner-thread hook each time a page's
script lists the own names of `window` (heard as `Window`) or of an object
the member census watches (named as that census names it, and whether it
is the constructor itself): `Object.keys` and its kin, `for-in`, a spread,
`Object.assign`, `JSON.stringify`, and a serialization libdom makes with
the language's JSON for a page's call (`Response.json(navigator)`), which
lists as `JSON.stringify` does. A script libdom runs in the page's window
for its own implementation counts as the page's, as its reads do. Not
heard: a listing of symbols alone, libdom's own enumerations with
`JS_GetOwnPropertyNames` (making the census is one), a script of another
origin (whose listing of a window or its `location` is only the names any
origin may reach), and a
builtin called with no script on the stack, which is how
a builtin a page gave a promise or a timer as its callback runs
(`Promise.resolve(navigator).then(Object.keys)`) and looks to the engine
like libdom's own call. The same holds for the questions the two ask
hooks hear. A listing of another same-origin window, through its proxy,
is heard as that window's `Window` by its hook, and one of another
window's watched object by that window's hook. The engine hears a listing
(libjs patch 0063) and gives libdom the object, while the global-miss
hook is set; the
watched objects are named only while the member hook is installed, since
the table is that hook's. The hook must not enter JS.

## D11 classic consumers

The bounded widget surface is specified in
[DOM_D11.md](../../../docs/design/pending/DOM_D11.md). Live image/form/control
collections and named properties use the same native tree and state as D3.
Stable inline style objects hold their elements and edit typed style attributes
through libgarb validation. Browser identity is a borrowed owner-thread provider;
active event values live in nested dispatch frames. Readonly scroll snapshots
extend the geometry result at its tail. Providers and consumers are rebuilt
from the matching public header.

The browser explicitly installs the engine's legacy function-arguments helper;
standalone contexts retain the upstream property. No finalizer owns native tree
storage. Detached image prefetch is deferred with Chris; displayed images use
the native picture-loading path. Source-preserving CSS text and attribute image
dimensions are bounded consumer implementations, not complete CSSOM/image
interfaces. Host acceptance and remaining J5/P5 work are in the design record.

## The view, computed style and the session's history

Three owner-thread providers, each installed outside callbacks; dom.h
holds their contracts, `view.c` and `window.c` the binding's half. All of
it is the Modern Web arc's surface, in rows of `modern.c`'s table (the
view's members with `onscroll`, `onresize` and window's `focus` and `blur`,
which do nothing, the window being the person's to raise; `matchMedia`,
`MediaQueryList` and `MediaQueryListEvent`; `getComputedStyle` and the
`CSSStyleDeclaration` interface, which names the style object's prototype
and which the computed declaration's inherits; and
`onpopstate`, `onhashchange`, `PopStateEvent` and `HashChangeEvent`, with
`pushState`, `replaceState`, `state` and `scrollRestoration` on history;
and `Location`, `History` and `Navigator`, the window's own objects as
their interfaces' (0f's P7, `window.c`'s `d_window_objects_install`):
History's and Navigator's members moved to their prototypes, named and
an operation enumerable as WebIDL makes them; Location's left on the
location, [LegacyUnforgeable], with its own `valueOf` and
`Symbol.toPrimitive`, its prototype holding no member. Each object is made
over a prototype level of its own, empty without the switch, so its chain
has the same levels either way, and each member checks that it is called
on its object, with the switch or without; a History or Navigator member
called on another window's object answers for that window, as other
browsers' do (§ The receiver's window)). With the switch the
navigator has the rest of HTML's Navigator, beside the classic
`userAgent`, `appName`, `appVersion` and `platform`: NavigatorID's
constants (`appCodeName`, `product`, `vendorSub`, and `productSub` and
`vendor` as the navigator compatibility mode of the agent's browser has
them: Chrome's (libway's `way_chrome_major`), WebKit's for Safari, else
Gecko's), `language` and
`languages` (libjs's `OS64_JS_LOCALE`, the locale Intl is to format in;
`languages` one frozen array of it and its language alone, the tags every
agent's Accept-Language sends), `onLine` true, since nothing tells a page
the network went away, `cookieEnabled` (false with no cookie provider,
else the provider's `enabled`, true when it has none), `hardwareConcurrency` 4,
`maxTouchPoints` 0, `webdriver` false (WebDriver's
NavigatorAutomationInformation: nothing can drive yonder remotely, and a
page reads the attribute's absence as one somebody removed),
`javaEnabled()` false, and `plugins` and `mimeTypes`, a `PluginArray` and
a `MimeTypeArray`, each the same object every read, with `Plugin` and
`MimeType` the interfaces of what they can hold; a member of either list
called on another window's list answers for that window, as the
navigator's do. yonder has no PDF viewer,
so for every agent but Chrome's `pdfViewerEnabled` is false and both lists
are empty.
Under the Chrome agent the page is shown what Chrome shows it
(`chrome.c`, docs/design/pending/CHROME_LIKE.md): Navigator.prototype has
`deviceMemory` in a secure context, the host's `options.memory` approximated
as Chrome does (the nearer power of two in GiB, the lower when halfway,
held between 2 and 32; 2 when the host says nothing), and `doNotTrack`
null; and
`pdfViewerEnabled` is true and the lists hold HTML's PDF viewer plugins
as Chrome lists them (five `Plugin`s of one description and file name,
each with its own `application/pdf` and `text/pdf` `MimeType`s, and
`mimeTypes` the first plugin's two), entries at their indices and,
unenumerable, by their names, as data properties of the lists; and
`window.chrome` holds Chrome's `loadTimes()` and `csi()`, which read the
navigation's timing as `performance` does, and the `app` object Chrome
gives a page that is no installed app; and `NavigatorUAData` is an
interface, with `navigator.userAgentData` in a secure context, its brands the
ones `sec-ch-ua` sends (`way_chrome_brands`) and the rest what Chrome 158
on Windows reports; and `Function.prototype.toString` prints a native
function on one line as V8 does (`function push() { [native code] }`, a
bound function and a proxy with no name), over the engine's own, which
prints a script's function and every other one. The host
sets its agent after the binding is made (`os64_dom_set_user_agent`) and
again whenever it changes. The binding copies the agent each time
(`d_agent_changed`), every member that says the agent reads that copy, and
in the same call these are put in place, taken away, or taken away and put
back for another Chrome major (CHROME_LIKE.md § 4 is the table). Without
the switch there is no Navigator interface and none of them.
An element's own scroll is a row of its own (CSSOM View § 7, `view.c`'s
`d_element_scroll_install`): setters beside the classic `scrollLeft` and
`scrollTop` getters, `scrollWidth` and `scrollHeight`, and `scroll`,
`scrollTo` and `scrollBy`. The root in no-quirks mode, and the body in
quirks mode when it is not potentially scrollable, scroll the view; the
root in quirks mode scrolls nothing; any other element asks the view
provider's `scroll_element`, which moves the scroll container it makes to
a place or, for `scrollBy`, by a delta the host adds to where it holds the
box (the getters' whole pixels are never added to).
With the switch off none of those names exists, nor
`document.scrollingElement`, `document.defaultView` or an element's
`onscroll`, and `scrollLeft` and `scrollTop` are getters alone; the arc's handler types' content attributes are not handlers
(§ Events); `history.length` reads 1, a fragment navigation is an ask, the
hash setter asks whatever it is given, and history deltas do not add up
(§ Asks): what the binding did before the arc.

**The view** (`os64_dom_set_view`) is read, never cached: `scrollX`/
`pageXOffset`, `scrollY`/`pageYOffset`, `innerWidth`/`innerHeight` and
`outerWidth`/`outerHeight` ask it at every read, `screenX`/`screenLeft` and
`screenY`/`screenTop` ask its `position` door at every read (0 with none),
and `scroll`, `scrollTo`
and `scrollBy` ask it to scroll (smoothly asked is done at once), adding
what its layout cost to the geometry counts. With no view they read zeros
and move nothing. `document.scrollingElement` is CSSOM View's: the root
element, or in quirks mode the body, and null when that body is
potentially scrollable (which the computed style says). `os64_dom_view_step` is
the host's rendering step: one event a call, `resize` at window, else
`scroll` at the document bubbling to window, else `change` at the first
MediaQueryList whose answer moved, until it answers false.

**matchMedia** keeps the query as written and serialises it once, in one
pass by libgarb (`garb_media_text_serialized`, into the binding's own
storage), for `media`; `matches` is judged at every read, against the
view (its size, the person's scheme and motion), the screen (the device-*
features and `resolution`, from `options.screen` and the zoom, as `screen`
and devicePixelRatio report them) and the document's scripting
(`options.scripting`, off too when the document's sandbox refuses it
scripts). A list libgarb could not read whole (nested past
its depth, or no memory) is `not all`. A list nothing holds is freed by
the next matchMedia or view step; one listened to (`addEventListener`,
`addListener`, `onchange`) is held while a listener or a handler is left
on it, and let go at the next matchMedia or view step after the last one
goes (§ Events, Where the values live).

**getComputedStyle** (`os64_dom_set_computed`) answers a read-only
declaration whose properties are libgarb's table, which is therefore the
list a page enumerates, in CSSOM's order (lexicographic, prefixed names
last). Every read asks the provider for the whole element into one snapshot
buffer, so a held declaration is live and keeps no copy of its own; a
snapshot past the binding's budget is refused whole (QuotaExceededError).
An element outside the document and a pseudo-element answer an empty
declaration without asking. Every other name an element's style answers to
(a shorthand, an alias, a flow-relative name) is a read-only member too,
read from the longhands libgarb says it stands for (learned once, by reading
`<name>:initial`): a position a layer at a time, grid lines `auto` when all
are, one value when every longhand agrees, a box's one-to-four value form, a
pair's two values; `""` for the rest (DEBTS.md names them), never the inline
style's member. `document.defaultView` is window.

**History** (`os64_dom_set_history`) is the host's session: `pushState`
and `replaceState` give it the entry's address (one the document may
rewrite its own to, or SecurityError) and its state as JSON (dom.h § HISTORY says what JSON may
carry; DataCloneError otherwise, QuotaExceededError past 2 MiB or when the
host refuses), and fire nothing. `history.state` is that JSON read once,
the same object until the entry changes. A fragment navigation a script
makes goes to the host at once, and its `popstate` fires inside that
script, with the new entry's null state; the host queues the `hashchange`.
`location.hash` set to the fragment the address already has (as the URL
parser's fragment state writes it) navigates nowhere. A traversal is the
host's: it tells the binding (`os64_dom_history_moved`) before it moves its
own entries, then owes `popstate` and, when the fragment changed,
`hashchange`. An owed event carries what it was owed with
(`os64_dom_history_event_t`): a hashchange its two addresses, a popstate
the entry's state and name (`os64_dom_history_entry`), its state being
history.state itself only while that entry is still the current one.
`history.scrollRestoration` is the host's to read
(`os64_dom_history_manual`).

History methods and properties (including `state` and `scrollRestoration`)
throw SecurityError for an inactive associated document, following
[HTML's History interface](https://html.spec.whatwg.org/multipage/nav-history-apis.html#the-history-interface).
Previously returned state objects remain ordinary retained data. Host
length/update/fragment callbacks hold provider loans; conversion and callback
retirement prevent later native calls or local completion. A host-accepted
entry is not rolled back if the callback retires the document, but the departed
binding neither commits that result nor falls back to another navigation.
Late native moves refuse and owed events are discarded. The finish protocol
must still detach the provider before its opaque storage can be freed.

A document that is being left has a state of its own between delivering and
departed: the host says so (`os64_dom_leaving`), dispatches `pagehide`,
`visibilitychange` and `unload` as the events they are
(`OS64_DOM_EVENT_PAGE` makes a PageTransitionEvent), and retires the binding.
In between, navigations, dialogs, windows and synchronous requests are
refused as dom.h lists, and a request that starts outlives its page.
`onpageshow`, `onpagehide`, `onunload` and `PageTransitionEvent` are a row
of the table below. docs/design/pending/LEAVING.md is the design.

## The Modern Web's surface

`os64_dom_options_t.modern` is the Modern Web arc's kill switch
(MODERN_WEB.md, rule 4), set in `os64_dom_default_options`. Everything the
arc adds to window is installed by one table, `modern.c`'s, walked once at
creation after the classic window is whole: with the option clear the walk
does not run and none of those names exists, which is what a page's feature
detection needs to see. What goes is the table's names and what its rows
put on them (each prototype's `constructor` and Symbol.toStringTag, Node's
constants); the prototype chain's levels are the same either way. A row is
the names it puts on window and the
installer that puts them there; a slice adds its file and its row and
installs no global anywhere else.

The DOM host holds every row to its names (`tools/test_dom_modern.inc`):
window's own names with the option set, less those with it clear, must be
exactly the table's names. A name installed outside the table is on window
both ways, and a name a row installs without listing it is on window only
one way; either fails the suite, so a new row needs no case of its own for
the switch. A row that leaves an engine exception pending has failed
whatever it answered, and so does the creation: QuickJS's function
constructors define `length` and `name` without saying when that ran out
of memory.

Every property name libgarb reads is a member of the style object three
ways (CSSOM § 6.6.1): camel-cased (`marginInlineStart`, `WebkitTransform`),
webkit-cased for a `-webkit-` name (`webkitTransform`), and dashed as
written (`margin-inline-start`), for shorthands and aliases as well as
longhands and the flow-relative names (`garb_prop_name_at` lists them
all). The style object follows the same switch for the CSS the arc adds: a
name libgarb does not read with the switch off (`garb_prop_known`: a
marked property, or a shorthand whose longhands are all marked) has none
of those members while the option is clear,
and a declaration of it is read as one libgarb does not know
(`garb_reading_t.modern_off`), so `'aspectRatio' in el.style` and
`setProperty` answer as they did before the arc. A value reads back as it
was written, not in CSSOM's canonical form, and a shorthand's longhands do
not read back (DEBTS.md § Classic browser scripting).

The first row is the interface objects (`classic.c`'s
`d_interfaces_install`): `Node`, `CharacterData`, `Text`, `Comment`,
`DocumentFragment`, `Document`, `DocumentType`, `Element`, `SVGElement`,
`HTMLElement` and the HTML element interfaces that have a prototype of
their own, each named for exactly one of the binding's
prototypes (WebIDL § 3.7), so `instanceof` answers truly and a page may
patch `Element.prototype`. Each interface object inherits its parent's
(`Object.getPrototypeOf(HTMLElement) === Element`), as each prototype
inherits its parent prototype; `Node`'s is `Function.prototype`. `Node`
carries the node-type and document-position constants, on itself and its
prototype, as WebIDL puts a constant. Each prototype's own
`Symbol.toStringTag` is its interface's name, so
`Object.prototype.toString.call(document.body)` is `[object HTMLElement]`
(WebIDL § 3.7.3).
`new DocumentFragment()` makes an
empty fragment of the window's document, and `new Text(data)` and
`new Comment(data)` a node of it holding `data` ("" when it is undefined),
each with new.target's `prototype` (so a subclass makes its own kind; the
interface's own when that is not an object); any call of them without `new`
is refused by the engine itself, the functions being made as constructors
only (they find their binding through the anchor, which is its own class's
prototype in the binding's context); every other interface is an "Illegal
constructor", `Document` among them, since `new Document()` makes an XML
document. An interface
whose nodes share a broader prototype (`HTMLDialogElement`)
is not installed: naming the broader prototype for it would make
`instanceof` lie. Each prototype's `constructor` is its interface object; with the
switch off it is what it was before the arc (`Image` for the image
prototype, inherited from `Object.prototype` for the rest).

### The families

`families.c` names interfaces on the global from the install and makes
them on a page's first touch of one of them: a FAMILY is the interfaces
made together, its names host autoinits (libjs CONTRACT.md § Host
autoinits) that cost a property slot each until then. The families:
WebGL's (the WebGLObject tree and WebGLContextEvent);
Trusted Types' (its values, policy, factory, parser options and
SecurityPolicyViolationEvent; TRUSTED_TYPES.md), which the
`trustedTypes` getter also makes (`trusted_types.c`); WebGPU's
(interfaces and objects of constants; § WebGPU with no
adapter), named in a secure context alone, which `navigator.gpu` and a
canvas's `webgpu` context also make (`webgpu.c`); and `Notification`, one
interface, in every realm (§ Notifications, refused).

- **The table is Chrome's.** `family_tables.inc` is generated by
  `tools/gen_family_tables.py` from Chrome 159's captures, WebGL's and
  WebGPU's in `tools/gpu_captures/`, Trusted Types' in `tools/tt_captures/`
  and Notification's in `tools/notification_captures/`: each
  interface's parent, constructor length and prototype and static members,
  each after its parent. `tools/test_family_tables.py` fails when the
  committed table and the captures part, or when a frame of a capture has
  an interface other than the table's realm has it. Whether an interface
  constructs is the generator's list, since the capture's `new` row cannot
  tell an illegal constructor from a required argument.
- **A worker's column.** A row the worker capture lacks
  (TrustedHTMLParserOptions, `createParserOptions`,
  `Notification.requestPermission`) has `workers` false:
  a worker's global neither names nor makes it.
- **The state.** Per binding and family: UNMADE from the install; MADE by
  a first touch, which makes every interface of it, parents first, and
  holds them in one registry value; a refused touch leaves it UNMADE and
  the name to ask again. A retired realm's or a drained binding's
  untouched name reads undefined, Chrome's answer for a window removed or
  navigated away from (`tools/gpu_captures/detached_chrome159.txt`), and a
  touched one keeps its interface. families.c's head has the table.
- **What makes one.** A get, a descriptor read
  (`Object.getOwnPropertyDescriptors(window)` makes them all), and a
  script naming one of its names, at that script's start. Listings of
  the global's names do not (`Object.keys`, `for`-`in`,
  `Object.getOwnPropertyNames`); listings that read the global's values
  (a spread, `Object.assign`, `JSON.stringify`) call the enumerable
  `trustedTypes` getter, which makes Trusted Types', as in Chrome, where
  that getter makes the factory. Listings of a window PROXY make every
  family, every family at once, since the proxy
  answers each name with the raw global's descriptor (DEBTS.md, "A window
  proxy's listings make every family"). libdom's own sweeps
  over window do: the targets row reads every global's value, so the
  families' row comes after it and a family's parents come from its own
  table, never from that row's adoption; and the member census under
  diagnostics reads every constructor (YONDER_DIAGNOSTICS.md).
- **Adding a family or an interface.** Name it in the generator's
  `FAMILIES` (a parent outside every family in `OUTSIDE` and in
  families.c's `outside_parent`), a constructor in `CONSTRUCTS` and
  families.c's `constructor_of`, an interface whose objects a page can hold
  in the generator's `HANDLERS` (its `on<type>` attributes are then event
  handlers), a member with a body in `kBodies` (any other member refuses its
  receiver, as Chrome refuses a member on what is not its object; one that
  answers a promise is named in `kPromised`, which rejects instead), and the
  names in the family's row in `modern.c`; regenerate and run the DOM host's
  `gpu`, `tt` and `notification` parts. A member the generator cannot say
  stops it by name.

### WebGPU with no adapter

`webgpu.c` is what a browser has on a machine that offers a page no GPU
(docs/design/pending/WEBGPU.md): the names, `navigator.gpu`, a
`requestAdapter()` that answers null, a canvas context that can never be
configured, and the constructors of its errors. **Nothing draws through
it.** The canvas a `webgpu` context is bound to stays blank, gains no pixel
store by it, and answers null to `getContext('2d')`; its context is the record's
`canvas_gpu`, apart from a 2D one's `canvas_object`, so a reader of the 2D
context's state meets none. `navigator.gpu` and the names are a secure
context's; the canvas context is every page's, as in Chrome 159. A real
adapter behind this surface would replace `requestAdapter`'s null and give
the family's refusing members bodies.

### Notifications, refused

`notification.c` is what a page finds where the person has blocked
notifications (docs/design/pending/NOTIFICATION.md): `Notification` in every
realm, its permission `denied`, `requestPermission()` resolving with that,
and `new Notification` an object that hears one `error` event. **Nothing is
shown, nobody is asked, and its `icon`, `badge` and `image` are addresses
nothing fetches.** The error and the permission's answer are tasks of the
page's message queue, which hold what they need (the object; the promise and
the callback) and are dropped with the page.

### Image bitmaps

`image_bitmap.c` is `createImageBitmap` and `ImageBitmap`
(docs/design/pending/IMAGE_BITMAP.md). A bitmap's pixels are one block among
the bytes a page keeps (`kept.c`), written before the object exists and only
read after, so `drawImage` borrows it. An img's picture is the image
provider's, borrowed for the call (`d_image_borrow`), an SVG's at the size
asked (`acquire_sized`), and a video's the one it shows, kept between asks by
`media.c` (`d_media_still`, `dom/media.h`'s `still`); a Blob's is the bitmap decoder's
(`os64_dom_set_bitmap_decode`, `dom/canvas.h`), polled in the media turn and
answered in a task by `os64_dom_media_fire`, in the order asked. In a worker,
which has no media queue, each Blob asked is one of the binding's messages.

### Trusted Types

`trusted_types.c` is the API (TRUSTED_TYPES.md § 3): the factory a
binding's `trustedTypes` getter makes on its first read, its policies, the
values they make, and the type table `tt_types.inc`, which
`tools/gen_tt_types.py` writes from Chrome 159's
`chrome_type_mapping.json`. A sink reads a value through
`d_trusted_text` or `d_trusted_string`, which give a trusted value of
the sink's kind its own text, read from its slot (so a replaced
`toString` is never called), and any other value converted as the sink
always did; setAttribute and setAttributeNS read through
`d_trusted_attribute_text`, which gives a trusted value of any kind its
text, as their `(TrustedType or DOMString)` value does in Chrome. Each
converts first and reads the deciding document after, since the conversion
is the page's code; a member that converts another argument after the value
takes `d_trusted_input` for the one and `d_trusted_check` once all have
converted (TRUSTED_TYPES.md § 5.6).
The engine's eval and Function and its kin ask
`d_trusted_types_install`'s callback for an object's text (libjs patch
0071).

`trusted_check.c` is the enforcement (TRUSTED_TYPES.md § 5). A binding has
a list of policies (`way_csp_list_t`, libway): its host's
`os64_dom_options_t.policies`, a hold of the binding's own, and what the
`<meta>` elements that come under its head add. Where one requires
trusted types, `d_trusted_asks`, a sink given anything else asks the
document's default policy, then the list as it stands after that call, and
each policy that requires them raises a `securitypolicyviolation` event as a
task of its own. A script's text is known by a bit of its node and, once
its children have changed, an entry of its binding's table; where neither
says a policy gave it, it is judged at prepare, and `os64_dom_script_text`
gives the host what runs. `os64_dom_source_judged` is asked by the host
before a `javascript:` address's code runs, and before a script its parser
handed over does when `os64_dom_script_asks` says so. That script is not
started until it is answered, and the policy being the page's code, true
means it is still one to run there: the host reads what kind it is by then.
`os64_dom_head_policies` is a document's list where it has no binding.

- **Held to Chrome's capture.** The DOM host's `tt` part replays the probe
  of `tools/tt_captures/` in a window, a worker, a frame and a sandboxed
  frame under Chrome's agent, and every row is Chrome's answer or one of
  the differences it names with a reason (`kTtDifferences`); then the
  hand page, the one-off pages line for line, and a refusal sweep of the
  first read, `createPolicy`, a value's making and `emptyHTML`.
  `tools/test_tt_types.py` holds `tt_types.inc` to the capture and the
  srcdoc realm's rows to the frame's.

### The document's referrer policy

`meta_policies.c` keeps it (ORIGIN.md § 11a): the word the document was
born with (`os64_dom_options_t.referrer_policy`), then the last a
`<meta name=referrer>` anywhere in it said, read before the verb that put
it there returns. It hears every meta for this and for the list above, one
at a time in document order, so an iframe is under the metas before it and
not the ones after, however many nodes came at once. `os64_dom_referrer_policy` answers it. `fetch` and XHR go
under it unless the call says a word, and an iframe or a navigation asked
for before it changed keeps the word it was asked under, beside the other
policies (`os64_dom_frame_policies_take`, `os64_dom_frame_nav_request_t`).
`os64_dom_tree_referrer_policy` is the same answer for a document with no
binding.

### The name-only interfaces

`name_only.c` is libdom's table of interfaces that are a name and no more:
a row is an interface's name, its parent's name and its constants, and
the table's one loop makes whatever a row names. SVG's are its
first rows (CHROME_LIKE.md CL.35): every SVG interface a browser's window
has but `SVGElement`, which `classic.c` makes and which is the rows' root.

- **What a row gets.** At each binding's creation (`d_node_install`, the
  switch on or off, so the prototype chains have the same levels either
  way), a prototype for every row, whose parent is its parent row's
  prototype, or a classic prototype the table's roots name, or, with no
  parent, a plain object. With the switch on, the table's Modern Web row
  (`d_name_only_install`) makes each interface object: its parent's
  interface (a row's, or the root's from window; `Function.prototype`
  with no parent), length 0, `new` and a call refused as
  `Illegal constructor` by `d_interface_tagged` (the classic interfaces'
  one way, naming the interface under Chrome's error dialect), its
  `prototype` and the prototype's `constructor` and `Symbol.toStringTag`;
  each constant on the interface and the prototype, enumerable and
  neither writable nor configurable; and the window property, writable
  and configurable, not enumerable.
- **Adding a row.** Put it in `kRows` in strcmp order (the table is
  bisected, and a binding whose table is out of order fails to be made,
  saying which row), raise `D_NAME_ONLY_ROWS` (internal.h) to match, add
  its name to the table's row in `modern.c`, whose names the DOM host
  holds window to, and test it against a browser's capture. A parent
  outside the table must be a root (`kRoots`: its name and its classic
  prototype kind). A row may come before its parent; a parent is made
  first whatever the order.
- **The rule a row must meet.** The table makes a name cheap; it does not
  make it true. A row has no member: no attribute, method or iterator. A
  name with nothing behind it is honest only when a page can reach an
  instance of it through no member that is there, so the page can learn
  nothing false from an instance. A family whose instances a page can
  already reach (an object some existing member returns) must make the
  members it reaches work before its rows go in. And a row changes what
  a page's detection by name concludes (`typeof X`, `'X' in window`, an
  element's `Object.prototype.toString`): the page takes the path it
  takes in a browser, whatever the feature does here. Weigh that for the
  family first, and book the feature in DEBTS.md where it is owed
  (CHROME_LIKE.md CL.35 says what it means for SVG).
- **How an SVG element gets its interface.** `svg_geometry.c`'s `kTags` is
  a constant table, in strcmp order, of the tag names with an interface
  of their own, each with that interface's name; `d_svg_prototypes`
  checks its order and resolves each tag to its row once per binding.
  When a wrapper is made, `d_svg_prototype` (shadow.c's prototype pick)
  bisects the table by the element's local name, exact in case, and an
  element of the SVG namespace that is found takes its row's prototype;
  every other one takes SVGElement's. So the parser, `createElementNS`, a
  clone, an import and `innerHTML` give one answer, and `d_node_kind`
  still answers `D_PROTO_SVG` for every SVG element, so every brand check
  that takes an SVG element takes each of them. HTML's parser adjusts SVG
  tag names in HTML text (`clippath` is `clipPath`); `createElementNS`
  takes the name as given.
- **What else hangs on a row.** A row's prototype is reachable by name
  (`d_name_only_prototype`), which is how `svg_geometry.c` puts SVG's
  geometry members on their rows (`isPointInFill` on SVGGeometryElement's,
  for one): such a member lives in the file of the feature that makes it
  work, on a row of the table. A value interface given
  members makes its objects as a class whose prototype is its row's
  (`JS_SetClassProto`), so `instanceof`, the tag and the census stay the
  row's.
- **The census** names a row as it names every constructor on window
  (§ The member census): its prototype as `SVGCircleElement.x`, its
  interface as `SVGCircleElement::x`. A read on an element interface's
  prototype goes unheard in a binding with an origin, as HTMLElement's
  does: its chain passes `EventTarget.prototype`, an exotic object there
  (DEBTS.md).

### Slice 1a's rows: storage and the small globals

Six rows, a file each (MODERN_WEB.md § Slice 1a, as built).

**`localStorage`, `sessionStorage`, `Storage`, `StorageEvent`**
(`storage.c`, `event.c`; HTML § 12.2). Each area is a map of strings for
one origin and kind, which the cluster holds one of for every same-origin
document of the page, each window's Storage a view of it (§ One area for
the page, below). The origin is the document's (`d_document_origin`; the
provider is given libway's `way_origin_serialize` of it: scheme, host and
a port that is not the scheme's own); an opaque one is refused both areas,
save a file document's, whose areas work and are kept nowhere. Strings keep
every code unit, a lone surrogate and U+0000 included, as WTF-8: browsers
keep them, WPT's webstorage holds a binding to it, and pages that pack
binary into UTF-16 strings break otherwise. An area holds at most 5 MiB,
counted as the standard counts (two bytes a UTF-16 code unit of every key
and value), and 65,536 keys; a `setItem` past either throws
`QuotaExceededError` and changes nothing. Its memory is not the binding's
budget's. The object is WebIDL's legacy platform object with named
properties: a key is an own property unless the prototype chain has one by
that name, `[[Set]]` and a data `[[DefineOwnProperty]]` are `setItem`,
`delete` is `removeItem`, a Symbol is an ordinary property, and a lookup
that runs page code (a Proxy prototype's `has`) looks the key up again
after it. `key(n)`'s order is the map's: a new key goes last, and a removal
moves the last key into its place (the standard asks only that the order
hold while the keys do), so every change is a few steps.

**Where an area is kept is the host's** (`dom.h` § Web storage): a provider
per area (`os64_dom_set_storage`) answers `identity` (a value that moves
with the store), `load` (the store's image) and `commit` (this page's
change list, merged by the host onto the store as it stands;
`os64_dom_storage_merge` does the merge and `os64_dom_storage_walk` reads
the records). An area reads the store at the first touch in a task when
its identity moved, replays its own change list over it, and hands only
the change list back: a `clear()` is a removal of each key the page could
see. A commit answers OK; FULL (past the quota: nothing kept, the page sees
the store again); or FAILED (the area keeps its map in memory from then
on). Commits are coalesced (`os64_dom_storage_settle` between tasks,
`os64_dom_storage_due` for the host's clock, `OS64_DOM_STORAGE_COMMIT_MS`),
sooner when the change list would pass the quota or the keys' cap, and once
more at drain, the last. What a page writes never takes the change list
past its bound: a change it cannot make room for (no memory to write the
list down for the early commit) is refused with `QuotaExceededError` as a
full store's is. A `clear()` of a map another window grew past the keys'
cap can pass it, until the next commit. A host that unloads a page
(yonder's departure) drains it, which is that page's last commit.
`os64_dom_storage_forget` drops both maps for "Clear page storage", for
every view of the area. The
image format is `os64 storage 1\n`, then `+<key bytes> <value bytes>\n` and
the key, the value and `\n` for a set, `-<key bytes>\n`, the key and `\n`
for a removal.

**One area for the page** (storage.c § ONE AREA FOR THE PAGE, IFRAME.md
§ The `storage` event, As built). The cluster holds one area per origin
value and kind, and each member window's Storage is a view of it, so the
page's same-origin documents read each other's writes in the same task and
the quota is counted once. A binding in no cluster holds its own. The
provider stays the binding's: the area calls the provider of the member
making the call (a first touch through the touching view's binding, a
commit through the settling or draining one), so a host gives a cluster's
members providers that reach one store (`dom.h`), and a member with none
is skipped. A first touch while its provider is out on a loan reads the
map and asks at the next task. A view whose window has gone
(`d_window_gone`, what `closed` answers from) refuses with SecurityError
from that moment; its owed changes are committed by another member's
settle or its own binding's drain.

**The `storage` event**: a write that changes an area while another
window of the page could hear it keeps a record (key, old and new values,
the writer's address) on the cluster, and at the close of the writer's
task (`d_task_close`) each window that hears it and listens for `storage`
gets a task on its own queue (`d_message_native`) that fires a trusted
StorageEvent at it, its `storageArea` that window's own Storage. A window
hears a write when it is another window of the page, not gone, and its
document's origin is the area's. A write with no such window allocates
nothing for events, a write whose record cannot be made throws
QuotaExceededError and changes nothing, and one task's records hold at
most twice the quota per area (past it, a write has no event; DEBTS.md).
`StorageEvent` is an interface with its constructor, `initStorageEvent`
and `createEvent('StorageEvent')`, installed with Storage's row.

Storage access refuses inactive document services with InvalidStateError,
including retained Storage objects and areas that keep only a memory map.
Borrowed methods use the receiver's document, so a method created in a retired
realm can still serve an active area's receiver. Argument conversions and
named-property visibility checks recheck retirement before service work.
Identity/load/commit calls hold provider loans; load retries and ordinary
settlement stop if a callback or clock retires the document. Owed writes remain
available for native cleanup, including after retirement interrupts a failed
load. Cleanup attempts each area's remaining commit once, including during
closed root drain, then drops pending changes and detaches the providers.
A failed final serialization cannot be retried after detachment. Reentrant
settle/forget/provider replacement cannot disturb borrowed maps. The pure
byte-format walk/merge utilities have no binding or document lifetime; a walk
inside a commit remains covered by that commit's provider loan. Public
departure finish and its complete safe-point barrier remain F.3b work.

**`performance`** (`performance.c`): `now()` and `timeOrigin`, coarsened to
100 µs, on the host's microsecond clock (`options.now_us`) against the
navigation's origin (`options.timing`, read as the binding is made); User
Timing's `mark`, `measure` (the L3 dictionary too), the entry lists and
`clearMarks`/`clearMeasures`, `detail` a structured clone (§ P2b's rows;
DataCloneError for what one refuses); the legacy `timing` and `navigation` objects
and a `navigation` entry, which read the host's milestones whenever asked.
A window's `memory` is a new MemoryInfo at each read (its prototype the
realm's, with no interface object) holding the runtime's
`os64_js_heap_used`, `os64_js_heap_bytes` and `os64_js_heap_limit`,
a sample kept by the cluster and repeated for 50 ms on the host's clock,
so every member reads one sample; a retired member's read is timed by a
live member's clock, and with none live each read takes its own. The entry buffer is an engine object with no prototype that no page is
handed, counted in C. Nothing else is recorded. `performance` and
`screen.orientation` are plain event targets (§ Events).

**`PerformanceObserver`, `PerformanceObserverEntryList`** (`performance.c`,
a row of its own after performance's): Performance Timeline § 5, told of
what the file records and nothing else. `supportedEntryTypes` is one frozen
array, `["mark", "measure", "navigation"]`, and an `observe()` for any other
type is ignored, as the standard has a browser ignore a type it does not
support; `observe()` keeps the standard's refusals (neither member, or
`entryTypes` beside `type`: TypeError; mixing the two forms on one
observer: InvalidModificationError), except that `entryTypes` beside
`buffered` ignores `buffered`, as other browsers do, where the standard
throws. A mark or measure that
`mark()`/`measure()` makes is queued to each registered observer of its
type, room made in all of them before the entry joins the buffer, so one
that cannot be queued is refused whole (a `new PerformanceMark` is queued
nowhere, as the standard has it). The navigation entry is queued once the
window's load event has run (HTML's "the end"; `os64_dom_dispatch` tells
`d_performance_loaded`, and a binding made for a page already complete
counts it queued), to every observer of `navigation`; a buffered observe()
is handed it from then on and not before. Delivery is ONE task, a binding timer due at once, queued when an
observer is handed an entry and not already queued; it calls each
registered observer with entries waiting, in registration order, with the
list (sorted by startTime, as `performance`'s queries), itself as argument
and `this`, and `{droppedEntriesCount: 0}` on the first call after an
`observe()` (this browser drops no entry) and `{}` after. A callback's
throw is reported as its script's and the next is called. The registered
observers are held from C, which keeps each alive while registered; an
observer's waiting entries and callback are traced by the collector, so an
unregistered one is collected with whatever cycle it is in. The callbacks
share the task's microtask checkpoint, and a delivery task the host drops
unrun stops delivery for good (both DEBTS.md).

**`URL`, `URLSearchParams`** (`url.c`): parsed by the page's own link rule
(`os64_page_resolve_in` with no document), so a script and a link agree on
an address; every component and setter, `canParse`, `parse`, `toJSON`;
URLSearchParams whole, live both ways with its URL, sorted (stably, by
merge) in UTF-16 code units. Where libos64's grammar is not the URL
Standard's parser, the gap is the grammar's (url.c's header names them).

**`TextEncoder`, `TextDecoder`** (`encoding.c`): UTF-8 out (`encode`,
`encodeInto`); in, the encodings libhtml's label table names (UTF-8,
windows-1252 and its aliases, UTF-16 of either order), with `fatal`,
`ignoreBOM` and streaming. Another label is a RangeError.

**`screen`, `devicePixelRatio`** (`screen.c`): the display the host gives
(`options.screen`, device pixels) in CSS pixels at the page's zoom
(`options.zoom`), which is also `devicePixelRatio`, the area a window may
take placed by `availLeft` and `availTop`, Chrome's, which may be negative;
`screen.orientation` never changes, and its `lock()` rejects. Under the
Chrome agent, in a secure context, Screen has Window Management's
`isExtended` too, false (`chrome.c`). A Screen member called on another
window's screen answers for that window, with its zoom and its
orientation object (`d_receiver_binding`).

**`btoa`, `atob`** (`base64.c`): HTML § 8.3, forgiving-base64, a string of
bytes either way, `InvalidCharacterError` before any work.

Every Array these rows answer DEFINES its elements, so a setter a page put
on `Array.prototype` neither runs nor swallows one.

### Slice 2's rows: a script's requests

Five rows (MODERN_WEB.md § Slice 2, as built; docs/design/pending/ORIGIN.md
is the record of the origin and CORS rules, which are the host's).

**`DOMException`** (`exception.c`): WebIDL's, `name`, `message` and the
legacy `code` and its constants, its prototype inheriting
`Error.prototype`. It is the binding's one: every refusal by a standard
name, the older rows' included, is one (§ Budgets and errors).

**`AbortController`, `AbortSignal`** (`abort.c`): `abort`, `timeout` (a
page timer), `any`, `reason`, `throwIfAborted`, `onabort`. A signal's
"source signals" and "dependent signals" are DOM's WEAK SETS: a link
between two signals is a C record on both lists holding neither object,
and each signal's finalizer unlinks itself from the other side, so a
collection may take them in either order and no engine internals are
read. Dependents are flattened (a dependent's dependents link to its
sources) and kept in link order, the order an abort runs them: the
source's steps and event first, then each dependent's. DOM's GC clause
keeps a dependent someone could still observe: while it has a live
`abort` listener or a pending algorithm and is not aborted, its links hold
it, and the hold is released at exactly three points, the dependent
aborted, its last abort listener gone (the listener-change hook), and its
source's abort. A signal's algorithms are C's: a fetch's abort by its
request's token and, once answered, the Response it errors, the two
knowing each other by C pointer both ways; the Response holds the signal
until its body settles.

**`Blob`, `File`, `FormData`** (`blob.c`): bytes and a type in engine
memory; `slice`, `text`, `arrayBuffer`, `bytes`; `File`'s name and
`lastModified`. `FormData(form)` reads the form's entries through libpage
(`os64_page_form_entries`, its model of the window's document: a form in
a document of its own answers none); a submitter is a NotSupportedError.
multipart/form-data is written here (an empty FormData is the close
delimiter alone, as browsers send it) and
read back by `formData()`, as is urlencoded.

The self-hosted Streams interfaces keep unforgeable private-field brands.
On a local miss, a private native bridge asks the other cluster members' raw
probes, bounded by the cluster's realm limit. It does not inspect the public
object's properties or prototype, and retired retained realms still answer.
Borrowed stream/reader/writer/controller/iterator/strategy/encoding methods and
native Response body conversion can therefore use authentic foreign objects;
proxies and forged prototype chains do not acquire their target's brand.

Internal promise-returning algorithms use a private neutral thenable for
adoption, retaining its asynchronous step and captured Promise intrinsic.
Piping, repeated async iteration and transform backpressure can finish after
creator departure without looking up the retained promise's public `then`.
Author-returned values keep their normal conversion and callback eligibility.

**`fetch`, `Headers`, `Request`, `Response`** (`fetch.c`): the Fetch
standard's § 5. A header list is a C array, its sort-and-combine kept
until it changes, so a walk is n log n; the guards (request, no-cors,
response, immutable) ask libway's lists, and every header the binding
writes itself (a body's Content-Type, a redirect's Location) goes through
the guarded append, so a no-cors request never carries a Content-Type
that is not safelisted. RequestInit and ResponseInit are read in WebIDL's
order; a record init converts each key before its value. Bodies are
engine memory. A body's stream is the Streams standard's
(streams.js, self-hosted, through streams.c's door; STREAMS.md): made when
first needed (the first ask of `body`, or a clone an abort can still
reach), or given to `new Response(stream)`, and from then on the only
answer to whether the body is usable. It is a byte stream, so a page may
read it with a BYOB reader; a body that arrived whole is handed over as
one chunk at the first read. `integrity` fails closed.
`fetch()` hands the request to the host (`os64_dom_set_network`) and its
answer comes back whole, as one task (`os64_dom_fetched`), or streamed: a
task for the head, which settles the promise with a Response whose body
is a stream, one for each piece of the body, which the stream asks the
host for (`more`) as it is read, and one for the end
(`os64_dom_fetch_head`, `_body`, `_end`). Every byte is copied into the
runtime's memory: a body or a piece past the runtime's limit is the sticky
LIMIT, as any allocation a script makes. A network error is `ok` false and
nothing else, and the page sees one fixed TypeError, "Failed to fetch",
at the head or, part way, from the body's stream.

**`XMLHttpRequest`, `XMLHttpRequestEventTarget`, `XMLHttpRequestUpload`,
`ProgressEvent`** (`xhr.c`, `event.c`): the XHR standard over the same
host request; the request out holds its object, as the standard keeps one
with pending activity. A whole answer's body is one chunk:
readystatechange to LOADING fires for it, and the one progress event at
the end of the body (the order WPT's event-order tests hold). A streamed
answer's body runs XHR's "process response body" for each piece: the
bytes kept, and at most once in 50 ms LOADING, readystatechange and
progress, then the end as a whole answer's. The body's bytes are not the
engine's (`kept.c`, XHR_BYTES.md): the process's memory under the
page's `max_body_bytes`, one block when the length was declared, joined at
the end otherwise; a `blob` response refers to them, an `arraybuffer` one
owns them, and a response past the bound fails as a network error while
the page runs on. A Blob the page makes keeps its bytes there too, under
the same bound (a QuotaExceededError past it), and `send(blob)` refers to
them instead of copying (XHR_BYTES.md § 7). A synchronous request
is the host's `run`, handed a `stop` that is the script task's own budget
(`os64_js_check_budget`): it ends when the task would, and a task it
outlives ends LIMIT, as any script out of time does. `responseType`
`document` and `responseXML` answer null.

The requests out are the registry's fourth list (`DRequest.held`), counted
by `os64_dom_registry_count` and cancelled with the host at drain. The
work a page or a server can size (a header list's sort, a server's block,
a signal's links: `AbortSignal.any` of distinct sources or of copies of
one dependent, a Request following a dependent) is linear or n log n, and
the DOM host holds it there by counting its STEPS (`d_request_steps`,
`d_signal_steps`) at sizes far apart, so a quadratic walk fails by count,
not by a clock. A dependent's links are made by the call that makes it,
with no page code between them, which is what makes a duplicate link one
comparison and a dependent source one walk (abort.c, `d_signal_follow`).
`d_signal_dependents` is the weak-set cases' count of what a collection
left linked.

### P1-W's rows: window's low-hanging fruit

Four rows (MODERN_WEB.md § P1-W, as built; WINDOW_DOCUMENT.md § P1-W is the
plan). Every yonder page is the one document of a top-level window the
person opened, never a frame and never a window a script opened, and each
member answers what HTML gives such a window (browsing.c's header has the
reason for each).

**The window as a browsing context** (`browsing.c`). `frameElement`,
`length`, `top`, `parent`, `origin`, `isSecureContext` and
`originAgentCluster` are each asked of one function of the window's
browsing context (`context_answer`) and none is installed as a constant,
as IFRAME.md § What the open slices do now rules, so a frame's context is
taught there. A window with no context, or a root's, answers as below; a
child's `top`, `parent`, `length` and `frameElement` are its context's
(`frameElement` the iframe that holds it, for a caller of the same origin,
else null).
`[SecureContext]` members ask the same context (`d_secure_context`).
`opener` null (an
assignment of anything but null makes it window's own data property),
`closed` false and `close()` a no-op (no page closes the person's window),
`moveTo`, `moveBy`, `resizeTo` and `resizeBy` no-ops that still convert
their arguments, `captureEvents` and `releaseEvents` no-ops,
`clientInformation` the navigator, `frameElement` null,
`crossOriginIsolated` false, `originAgentCluster` true, `origin` the page's
origin serialized (`d_origin`), and `isSecureContext` whether the page is a
secure context (`d_secure_context`): its address potentially trustworthy as
libway judges it (`way_url_trustworthy`, the browser's one copy of that
judgement: about:blank and about:srcdoc are, as Secure Contexts says, so a
binding with no address is; the name `localhost` is not), or a `file:` page,
which Chrome and Firefox both count secure, though Secure Contexts would not
(a file URL's origin is opaque). A document whose address says nothing of
who made it is judged otherwise: an about: one by the origin it inherited,
or, when that is opaque (a sandboxed frame's, a data: document's frame's),
by the document that holds its frame, whose answer the host gives before
the binding is made (`options.holder`), and by its address when no frame
holds it; a data: or blob: one by its origin; and a worker by its owner
(WORKERS.md § Secure contexts). The mixed-content rules ask libway's
judgement alone, so a file page's secure context changes nothing there.
`ononline`, `onoffline` and `onlanguagechange` are window's handler slots, whose events
nothing fires. `queueMicrotask(callback)` queues a job on the engine's one
job queue, in order with promise reactions; the checkpoint that drains the
queue calls it with `this` undefined, and a throw is that job's failure,
reported as the task's (the first one a task meets is its outcome) while
the jobs after it run, never thrown into the script that queued it.
**The BarProps** (`locationbar`, `menubar`, `personalbar`, `scrollbars`,
`statusbar`, `toolbar`, and `BarProp`): six objects, `visible` true.
**`external`** and `External`: `AddSearchProvider()` and
`IsSearchProviderInstalled()` do nothing.

**`crypto`** (`crypto.c`; Web Cryptography's Crypto interface) and `Crypto`:
`getRandomValues` fills an integer typed array of at most 65,536 bytes and
answers it (anything that is no view, or a view of a resizable buffer, is a
TypeError, as WebIDL makes one without `[AllowResizable]`; then a float
array or a DataView is TypeMismatchError, and more bytes
QuotaExceededError), and
`randomUUID`, [SecureContext], answers a version 4 UUID. `subtle` is
[SecureContext] too, and § crypto.subtle below. The bytes are the host's
(`options.entropy`; yonder's is libtls's door, `os64_tls_entropy`, over
`/dev/random`), written into the binding's scratch and copied into the
array only when the host says every one is there: a host that refuses, or
has no hook, is an OperationError, and the page never gets zeros or a
short fill as randomness. A retired window's bytes are a live member of
its cluster's host's, as Chrome fills for a removed frame
(`d_crypto_entropy`). A view is told by its class, and its buffer and
the buffer's resizability are read through the engine's own getters, taken
before any page ran (a resizable buffer's view keeps the length it was made
with in the engine's books, so it could not be filled whole), so nothing
here runs page code.

**`crypto.subtle`** (`subtle.c`, over the pure `subtle_core.c`;
WEB_CRYPTO.md): `SubtleCrypto` and `CryptoKey`, [SecureContext], so a
window or a worker that is not a secure context has neither interface nor
`crypto.subtle`; a worker is one when its owner is (WORKERS.md § Secure
contexts).
All twelve methods are here; what they can do is `subtle_core.c`'s
registry, and an algorithm it does not hold is NotSupportedError, a
browser's answer for one it does not know. The registry holds `digest`'s
SHA-1, SHA-256, SHA-384 and SHA-512, and AES-CTR, AES-CBC, AES-GCM and
HMAC: their keys generated, imported and exported raw and as JWK,
`encrypt`, `decrypt`, `sign` and `verify`, and `wrapKey`/`unwrapKey`
through the cipher's `encrypt` and `decrypt`, as § 14.3.11 allows an
algorithm with no wrap operation of its own; AES-KW, whose own wrap and
unwrap they are (RFC 3394, a wrapped JWK padded with spaces to its 8
bytes); and HKDF and PBKDF2, whose keys are imported raw and never
exported, for `deriveBits` and `deriveKey` (the derived key type
normalized for importKey and for get key length, then the derivation's
bits imported raw); and ECDSA and ECDH on P-256, P-384 and P-521, key
pairs (`generateKey` answers a CryptoKeyPair) imported and exported as
spki, pkcs8, raw and JWK, a private key holding its public point beside
`d` so either half exports, ECDSA's `sign` and `verify`, and ECDH's
`deriveBits` and `deriveKey`. A dictionary's own buffers (an `iv`, a `salt`) are
copied as § 18.4.4 step 10 copies them, after its hash is normalized; a
later normalization's getters cannot reach them. A CryptoKey's material is
engine heap, zeroed by its finalizer; its `algorithm` and `usages` are
made once, at the key's birth, so every read is the same object. DEBTS.md
books the rest, by WEB_CRYPTO.md § 2's tiers. Each method converts its arguments as WebIDL
does (a CryptoKey argument is told by its class, a BufferSource by
`d_buffer_source` and refused when resizable, a KeyFormat and each KeyUsage
against the editor's draft's enumerations whole, a usage sequence item by item as it is
iterated, and a JsonWebKey every member in order), normalizes its
algorithm (§ 18.4.4: a string is the name; an object's `name` is read as
the Algorithm dictionary and again as the algorithm's own, so a getter
there runs twice), and only then reads the bytes it was given. **Every failure is a
rejection, never a throw**, as WebIDL makes one for a promise-returning
operation: the work is done on the call and the answer queued, in call
order, for one binding timer of no delay that settles every answer
waiting (`settle_later`, `settle_drain`), which is DIVERGENCES.md's row,
and why an argument's buffer is read where it lies rather than copied. The BearSSL objects it
calls are linked into libdom.so privately (`library.mk`'s `LIBDOM_BEARSSL`,
the same files `tools/subtle_bearssl.sh` lists for the host harnesses), so
libtls.so exports nothing new. Its interfaces' members, and Crypto's, have
WebIDL's shape (operations enumerable, as `d_method` makes them;
accessors named "get x" by `d_idl_members`). `tools/test_subtle_core_host.sh` holds the core to FIPS 180-2's,
NIST SP 800-38A's, the GCM paper's, RFC 4231's, RFC 3394's, RFC 5869's,
RFC 6070's, RFC 6979's and RFC 5903's vectors and WPT's EC key fixtures; WPT's WebCryptoAPI holds the binding (`tools/wpt/expected/WebCryptoAPI.txt`).

The classic fixes beside them are every page's, the switch on or off:
`window` and `document` [LegacyUnforgeable] (§ Objects and collections),
`history` a read-only accessor, `status` kept (§ Asks).

### The frames row

`frames.c`: the `HTMLIFrameElement` interface over the binding's iframe
prototype, `D_PROTO_IFRAME` (IFRAME.md § The cluster and the window proxy),
a modern row of its own, so the modern switch takes it away whole. Its
members check their receiver is an iframe (TypeError otherwise). `src` is
reflected as `script.src` is (read resolved against the document's base,
set as written); `srcdoc`, `name`, `allow`, `width` and `height` as
strings, `allowFullscreen` as a boolean, `referrerPolicy` and `loading` as
enumerations (`""` and `"eager"` for a missing or invalid value), and
`sandbox` is a DOMTokenList whose `supports()` knows the fourteen keywords
Chrome 159 knows (libway's `way_sandbox_token`; the word a frame's document
is made with is the host's, IFRAME.md § Sandbox). libdom gives none of
the attributes a meaning: setting `src` sets the attribute, which
libpage lists as the frame's link, and loads nothing (loading is the
host's, IFRAME.md). `getSVGDocument()` is null.
`contentWindow` is the WindowProxy of the context a host made for the
element, and `contentDocument` its active document when the caller is of
that document's origin; both are null for an iframe that holds no context.
With the modern switch off the prototype is there, as every kind's is, with
HTMLElement's members alone; `setAttribute` and `innerHTML` name the frame
either way.

**The front door** (`include/dom/frames.h`, `browsing_context.inc`): the
host's exported calls for publishing contexts. A binding is built with an
origin (`os64_dom_create_in_realm_with_origin`,
`os64_dom_create_child_with_origin`, opaque tokens from
`os64_dom_cluster_opaque_origin`), then `os64_dom_context_create` makes a
root, or a child for one connected iframe of its parent's active document
(held with a libhtml node hold until the context is discarded, its holder's
departure finishes, or the cluster is torn down), and makes the binding's globalThis the
context's WindowProxy. A child is placed among its siblings at creation, in
its element's shadow-including tree order, which is `frames[i]`'s, and is
not moved after: a moved or removed frame keeps its record and its index
until the host discards it (by HTML a moved iframe is a removed one), so
`frames.length` counts it meanwhile though its `contentWindow` reads null,
and an element put back before the discard finds its old context.
`os64_dom_context_replace` puts a new binding in a context (same proxy, the
generation moves) and `os64_dom_context_discard` retires one; both, a
root's creation, navigation dispatch, the navigation policy and the hook
need the engine idle. A CHILD may be made with script on
the stack, which is what `os64_dom_frames_wanted`'s hook is for: an
iframe's `contentWindow` or `contentDocument` read with no context asks the
host, which may make one then, so a script that appends a frame reads its
window in the same task. `tools/test_dom_frames_door.c` drives it through
the public headers alone, and `tools/test_dom_frames_exports.sh` checks the
built `libdom.so` exports the header's names and none of the hidden ones.

**A retired realm** (IFRAME.md § A retired realm). A discard the host
says is a removal (`os64_dom_context_discard`'s `removed`: the frame's
element, or an ancestor frame's, left its document) retires the frame's
realm and its descendants' as REMOVED (`os64_js_realm_retire_removed`); a
navigation, and a discard for any other reason (a refused navigation, the
holder's document replaced, the page going), retire the old documents as
navigated; the page's drain closes their jobs. Two lookups answer whose
code runs: `d_settings_binding` for an act (a retired realm may not act)
and `d_origin_binding` for a question of origin, which a retired realm
still answers until its page goes. `member_access` asks the second, so a
retired caller is judged by its origin alone; each act it then reaches asks
its own gate (`location_member`, `d_window_post_message`, the opened
window's handle, the owner's door each member asks, `d_owner_live`, or
`d_owner_look` for a member that goes on as a live window's).

### The media row

`media.c` (AUDIO_YONDER.md § The element in libdom): `HTMLMediaElement`
and `HTMLAudioElement` over the binding's media prototypes (`D_PROTO_MEDIA`,
and `D_PROTO_AUDIO` under it), `MediaError`, `TimeRanges`, the `Audio`
factory, and the media events' handlers on window, Element and Document
(`onerror`, which a media element hears too, is every element's, § P2a's
rows). `video.c` adds `HTMLVideoElement`
(`D_PROTO_VIDEO`, under the media kind): a video element is a media element
through all of this, and has its own `width`, `height`, `poster` and
`playsInline`, and `videoWidth` and `videoHeight`, the picture's size as shown
(0 until its metadata is known, and for a sound). HTML's half of the element is kept here and
the sound and the picture are the host's (`dom/media.h`'s provider: open a resource, play,
pause, seek, the gain and loop, and its facts). Each element the document
holds, and each a script reaches through a media member or gives a src,
has a record that holds its node: networkState, readyState and the
standard's flags, and the play() promises pending. A `src` attribute set or
changed by any route runs the load algorithm at once (a mutation consumer,
`src_changed`), as do `load()`, `play()`, `pause()` and `currentTime`
their own steps. `os64_dom_media_turn`, which runs no script, walks the
tree once per version (a removed element pauses; a parsed element's first
load is started there), runs resource selection over `src` or the first
`<source>` whose type plays, and folds the host's facts into the states,
queuing each event the standard's steps fire; `os64_dom_media_fire` runs
one as a task, settling the promises that step took. `play()` with sound needs the person (the provider's `activated`);
muted, it does not. An element that has ended or failed, is paused and is
in no document closes its session, and `play()` or a seek opens another
(`session_wake`), so a page playing `new Audio(x)` per sound keeps no
decoder for each. `tools/test_dom_media.inc` plays every step against a
fake host.

### P2a's rows: a script's failures

One row (MODERN_WEB.md § P2a, as built; WINDOW_DOCUMENT.md § P2a is the
plan): window's `onerror`, `onunhandledrejection`, `onrejectionhandled` and
`reportError`, the document's and every element's `onerror`, and `ErrorEvent` and
`PromiseRejectionEvent` (`report.c`, and the two interfaces in `event.c`).

**The binding is the runtime's script host** (libjs CONTRACT.md § A script
host), on every page and from the end of `os64_dom_create` to drain: libjs
hands it every exception it catches and leaves it the rejections a
checkpoint left unhandled. With the switch on it fires the window's events
for them; on or off, a rejection nothing handled is a failure the host
records (below). A host that runs a script with `os64_js_run` compiles it
under the name `os64_dom_script_name` gives it (`os64-script:<n>`, or
`os64-script:<window>.<n>` in a cluster's later windows, the
binding's own, standing for the script's address: where its response came
from, after any redirects, as HTML mutes by the response) and follows it with
`os64_dom_script_ended`, which settles what the script left in a task of
the host's name for it; a task the binding opens (a dispatch, a timer, a
fetch's answer) settles its own before it closes.

**When each event fires.** An exception the binding caught while a script
ran (a nested dispatch's listener, a handler's compile, `reportError`) is an
`error` event at once, as HTML's "report an exception" is; one libjs caught
is the event at the task's next turn between calls: after the listener or
timer callback that threw and before its checkpoint, or after the
checkpoint whose job threw. A script the host ran is the exception: libjs
opens no task while jobs wait, so the jobs a script that threw had queued
run before its `error` event, where HTML fires the event first (DEBTS.md;
a string timer the same). A rejection is unhandled when a checkpoint ends with it unhandled; its
`unhandledrejection` (cancelable) is fired after that checkpoint, oldest
first, each followed by a checkpoint, until a checkpoint leaves nothing. A
reported promise a handler reaches later has its `rejectionhandled` after
the checkpoint after the handler; one a handler reached during its own
`unhandledrejection` has none. All of it runs in the task the failure
happened in, under its deadline, so a listener that rejects for ever ends
as any loop does. While an `error` event is being fired, a second error is
reported to no page (HTML's error reporting mode).

**What an event says.** An ErrorEvent's message is `Uncaught ` and the
value as the binding reads it without running the page's code: a
DOMException's or an Error's name and message (read only through data
properties of ordinary objects and errors, so no getter and no proxy trap
runs), another object's message read the same way, a primitive as it is,
else a fixed phrase.
Its filename is the address of the script whose failure it is (the one
the host gave `os64_dom_script_name`), else the page's; its line and
column are the first placed frame of the frames the engine captured when
the Error was made, read from the frames themselves (`JS_GetErrorFrames`;
a `stack` the page wrote, or a name it gave a function, moves nothing),
counted from the start of the script the engine
compiled (an inline script's from the script, not the document), else
where the running script is when the binding is the one reporting, else
0. The place is read from those frames; whose failure it is never is.

**Muted errors.** What a script from another origin than the page's
(HTML's muted errors; the host fetches every script without CORS) throws
or reports is told as `Script error.` with no filename, place or error,
and its rejections fire no event, not even a `rejectionhandled` when a
handler reaches one later, whoever's handler it is. One rule decides
whose failure it is: the script that was running when the value was
thrown, rejected or reported, as the binding knows each script, by the
name it compiled it under. A rejection and `reportError` are asked of the
engine's stack as they happen (QuickJS's `JS_GetScriptOrModuleName`, the
nearest frame of a script the binding named). An exception has left its
frames when it is caught, so it is the script the host was running, or
the one whose callback the binding called (a listener, a handler
property, a timer, a `queueMicrotask` job), each callback's script asked
as it was handed over: the name it was compiled under when that is one of
the binding's, else the script handing it over (a bound function, one
`eval` made). A handler compiled from an attribute, and a string timer,
are the page's, as HTML makes them. So a function of another site's that
the page's own code calls, and that throws through it, is the page's
failure, as HTML's "run a classic script" reports it, while a rejection
it makes is the other site's. The record keeps them all whole. A page's
`error.stack`, and a SyntaxError's `fileName`, name each script by its
address as other browsers do: the engine asks the binding
(`JS_SetScriptAddressHandler`) for the address of each compiled name, and
the binding answers from its records, the document's address for the
page's own scripts (CHROME_LIKE.md § 5 CL.30). A function's `fileName`
still says `os64-script:<n>` (DEBTS.md). A PromiseRejectionEvent carries
the promise and its reason.

**The record.** A rejection no `unhandledrejection` listener cancelled is
the task's failure: UNHANDLED_REJECTION, `unhandled rejection: <reason>`,
the reason read as an event's message is. The first a task meets is its
outcome, unless the task already failed; those after it are told to the
host through `options.failed`, the first sixteen one by one and the rest
as one counted line as the task closes (`and <n> more unhandled
rejections`), so what a page's flood costs the host is not the page's to
size, and none goes unrecorded. An
exception's outcome is libjs's diagnostic as before, whatever an error
listener did with its event. A failure carries the stack its value has:
libjs's diagnostic takes an exception's, and the binding takes a
rejection's reason's and an error's it reported itself (the frames the
engine captured, under the scripts' compiled names, so no page code runs
and nothing the page wrote is read, `d_error_stack`) into the outcome's
`stack_trace`, and gives it to `options.failed`
beside the message. A DOMException carries none here, nor does a thrown
primitive (DEBTS.md). A host finds where a failure happened with
`os64_dom_stack_frame` (a stack's first frame that names a place in a
script, read from the line's end, which `os64_js_error_stack`'s form keeps
the frame's own whatever a page named its functions) and
`os64_dom_frame_script` (the address of the script that
frame's file names, or the page's own), rather than reading the engine's
text itself; yonder's record is the first such host
(YONDER_DIAGNOSTICS.md).

**The interfaces.** `new ErrorEvent(type, {message, filename, lineno, colno,
error})` and `new PromiseRejectionEvent(type, {promise, reason})` read
EventInit's members, then their own in name order (a PromiseRejectionEvent's
`promise` a required object); their attributes are the event's own record,
traced by the collector. `reportError(e)` reports `e` as above and returns.

### P1-Da's rows: the document's state reads

Two rows (MODERN_WEB.md § P1-Da, as built; WINDOW_DOCUMENT.md § P1-Da is
the plan). The document row puts its members on Document's prototype and
nothing on window, so it lists no name; the DOM host's chain shape holds
it instead (`tools/test_dom_modern.inc`). Each member answers for the
document it is asked of: the window's, or a document of its own, which
answers what HTML gives a document with no browsing context (document.c's
header has every answer).

**The document's state** (`document.c`). `readyState` is the readiness the
host moves: `os64_dom_interactive` at the parse's end, before the deferred
scripts run (docs/design/pending/LOAD_ORDER.md), and load at window makes
it `complete` (`os64_dom_readiness_after`), `os64_dom_dispatch` moving it
before anything else, heard or not. Each move fires `readystatechange` at
the document as a task of its own, load's just before the event. A binding made late is told where the
document stands (`options.readiness`). `visibilityState` "visible",
`hidden`, `prerendering` and `wasDiscarded` false. `referrer` is
`options.referrer`, the binding's own copy. `activeElement` and
`hasFocus()` ask `options.focus`, the host's answer at every read; an
element it names that is not in the window's document is no focus, and no
focus is the body, else the document element, else null.
`currentScript` is the element the host names with
`os64_dom_set_current_script`, held while it is named. `URL` and
`documentURI` are the address location reads; `domain` its origin's host,
its setter HTML's checks (a SecurityError) and then nothing, the agent
cluster being origin-keyed. `compatMode`, `characterSet` (and `charset`,
`inputEncoding`) and `contentType` are libhtml's mode and encoding and
`text/html`; a document of its own is `CSS1Compat`, `UTF-8` and the type
its making gave it (`application/xhtml+xml`, `image/svg+xml`,
`application/xml`). `lastModified` is `options.last_modified` in the local
time zone, else the time it is asked. `title` is the first `title` element's
text, ASCII whitespace collapsed, an SVG document's own; its setter
converts the value, then replaces that element's text, making one in the
head (or, for SVG, first in the root) when there is none. `dir` reflects
the html element's, `rootElement` is an SVG root, `clear()` does nothing.
`links` is the live collection of the document's `a` and `area` elements
that have an href, and `scripts` of its HTML `script` elements, each made
once as `images` and `forms` are; their siblings `anchors`, `embeds` and
`plugins` are not built, since no page in the corpus reads one (11/04
count, 191 hosts: `scripts` 36, `links` 7, the three 0).
`onreadystatechange`, `onvisibilitychange` and `onprerenderingchange` are
the document's handler slots (§ Events).

**`CustomEvent`** (`event.c`) and its `detail` and `initCustomEvent`, the
detail held in the Event's own record and traced with it. With the switch
on, `document.createEvent` reads DOM's table without regard to ASCII case:
`Event` (and `Events`, `HTMLEvents`, `SVGEvents`), `CustomEvent`,
`HashChangeEvent`, `MessageEvent` (§ P2b's rows), `StorageEvent` (§ Slice
1a's rows) and the UI events (§ 0f P1a's rows, the UI events row) are made
as themselves, a name off the table is a
NotSupportedError, `TouchEvent` too (a desktop does not expose the legacy
touch APIs), and the table's names whose interfaces are not built
(BeforeUnloadEvent, DragEvent, TextEvent and the device events) make a
plain Event, as every name did before (MODERN_WEB.md § P1-Da, as built,
says why).

The classic fix beside them is every page's, the switch on or off:
`document.body`'s setter (HTML § 3.1.4), which replaces the body or appends
one to the root, through the verbs appendChild uses.

### P2b's rows: clone, message, idle

Three rows (MODERN_WEB.md § P2b, as built; WINDOW_DOCUMENT.md § P2b is the
plan): `structuredClone` (`clone.c`); `postMessage`, `onmessage`,
`onmessageerror` and `MessageEvent` (`message.c`, and the interface in
`event.c`); `requestIdleCallback`, `cancelIdleCallback` and `IdleDeadline`
(`idle.c`). Each file's header has its contract whole.

**The structured clone** is HTML's StructuredSerializeWithTransfer and
StructuredDeserializeWithTransfer, the binding's one copy of them:
`structuredClone`, `postMessage` and a performance mark's `detail` all go
through `d_clone_write` and `d_clone_read`. The record is no realm's: what
it holds (primitives, property keys as atoms, bytes) is the runtime's,
which every realm of a page shares, so the writer reads through the
serializing realm's binding (a window's postMessage gives it the method's,
the current realm, and its error is of the realm of the function that
was called)
and the reader
builds in the target's, each through the intrinsics its own binding took
before any page ran (`d_clone_setup`), as IFRAME.md's postMessage across
realms needs. The writer knows an object by its engine class, which every
realm shares, so another realm's Map or Blob is written as what it is. Cloned: the primitives (a lone surrogate
kept), the Boolean, Number, BigInt and String objects, Date, RegExp (source
and flags; `lastIndex` 0 again), ArrayBuffer (a resizable one keeps its
maximum), every typed array and DataView (sharing their buffer as they
shared it), Map and Set (their entries in order, never their own
properties, empty or not), Error and its six native kinds (name,
message, and an own `cause` and `stack`), arrays (length, holes and
non-index properties) and ordinary objects (each own enumerable
string-keyed property read with [[Get]], so getters run, in
[[OwnPropertyKeys]] order, a key a getter deleted first skipped), Blob,
File, DOMException, ImageData, and CryptoKey with its material, whether or
not it can be exported (WEB_CRYPTO.md § A key in a message; a reader whose
context is not secure has no CryptoKey and refuses it, a `messageerror`
for a message), and an ImageBitmap, whose copy shares its pixels
(IMAGE_BITMAP.md § Copied and sent). A value met twice is one value in the
copy. Anything
else is a DataCloneError: a Symbol, a function, a Proxy, a
SharedArrayBuffer (no page here is cross-origin isolated), a detached
buffer, a view out of bounds, a closed ImageBitmap or one of a picture the
page may not read, a Promise and the other objects with
internal state, and every other platform object (`location`, `history` and
`navigator`, ordinary objects in this binding, among them). The transfer
list's ArrayBuffers and ImageBitmaps (any other value but a MessagePort, a
duplicate, or a detached or closed one is a
DataCloneError, a primitive a TypeError) have their bytes copied, or their
pixels held, as the value is written and are detached or closed only once
the clone has succeeded whole
(structuredClone's copy made, postMessage's message queued), so a refusal
anywhere leaves them all. A view a getter's resize left past its buffer is
cloned as it was, out of bounds over the buffer as it was. A
length-tracking view's copy tracks no length (DEBTS.md). The record is
engine memory, charged as the page's values are; both walks are
iterative, with an address-keyed memory that holds what it has met, so a
graph's depth costs no C stack and a page sizes linear work.

**Posted messages.** `postMessage(message, targetOrigin, transfer)` and
`postMessage(message, {transfer, targetOrigin})` post to the window whose
member it is: the caller's own, or in a cluster another window through its
WindowProxy (IFRAME.md § postMessage, as built in F.5). The poster is the
incumbent settings object's window, which a binding without origin
settings always is. `targetOrigin` is `*`, `/` (the default, the poster's
origin) or a URL whose origin it is (anything else a SyntaxError, before
the message is read); then the message is cloned by the current realm's
binding and queued at the target window, one task each, oldest first. A
target whose document is no longer active is posted nothing and the call
returns quietly, which is asked first; a current realm whose own
document is no longer active, at the call or during it, refuses with
InvalidStateError (a retired window's kept method refuses on a live
target and is quiet on its own window), as do a poster whose page has
gone and a poster with origin settings and no browsing context, which
has no WindowProxy to be the source. The poster is asked by origin alone
(`d_origin_binding`), so a removed or navigated-away frame's code posts
through a live window's method: its WindowProxy is the source while its
context still shows its document, and null after (IFRAME.md § A retired
realm). The host runs
them (`os64_dom_task_due` says when one is the page's next task,
`os64_dom_message_next` when the oldest was posted, and
`os64_dom_message_fire` runs one). A message whose targetOrigin the document's origin does not match
as the task runs (binding origins compared as tuples, an opaque one by
its token), or that nothing could hear, is dropped without a word
and without entering the engine, at its own turn: a message behind it
queued behind a timer waits for that timer, which may add its
listener; else the clone is read in the target's
realm and a MessageEvent `message` fired at window, with its data, the
poster's origin, the poster's WindowProxy as `source`, `lastEventId` ""
and a frozen `ports`: the MessagePorts its transfer list carried, in list
order, empty when it carried none (A port moves, below, and IFRAME.md
§ As built (F.18)); a copy the reader refuses with a catchable
exception fires `messageerror` instead (a CryptoKey read where the context
is not secure; memory refused and the deadline end the task instead). A
message a message's task posts is a later task. The queue's
nodes are the binding's memory; the poster's window each message holds is
the registry's sixth list. **MessageEvent**'s constructor reads its init's
members in name order (`data`, `lastEventId`, `origin`, `ports`, `source`);
`ports` is a sequence of MessagePorts, frozen as the event's, and `source`
a window, a MessagePort or null; `initMessageEvent` too, and
`createEvent('MessageEvent')` makes one.

**A port moves.** A MessagePort in a transfer list, of either door or of
`structuredClone`, moves (`message.c` § A PORT MOVES): the clone is
written whole first, a port closed or already sent a DataCloneError, a
port in its own `postMessage` list a DataCloneError and its partner in
the list a message delivered nowhere; then the sent port is shipped (its
queued messages leave the window's queue for its own list, and the sent
object is inert from then on), and the reader makes the receiver's realm a new
port that takes the partner, the list and the place in it. A message
freed unread gives its ports up: the partners are disentangled and what
waited for the ports dropped, at once and at a constant depth, so a
chain of ports inside ports frees without recursion. A port in flight is
held by its record and by nothing else, so a cycle of ports nothing else
reaches is the engine's to collect.

**Idle callbacks.** `requestIdleCallback(callback, {timeout})` answers a
handle and puts the callback on the window's list; `cancelIdleCallback`
takes it off. The host says when its loop is idle (`os64_dom_idle_run`),
and the binding runs one callback a call, as a task: when the page has no
timer due and no message queued, it opens an idle period if none is open
and one may start, every callback asked for until then becoming runnable,
and runs the oldest while the period's deadline has not passed. The
deadline is HTML's computeDeadline, read again at every
`IdleDeadline.timeRemaining()`: 50 ms after the period began, or the
window's next timer if that is sooner. A callback asked for during a
period's callback waits for the next period, which starts no sooner than
50 ms after the one it was asked in (Chromium's rule, so one that asks for
itself again runs once a period, never once a turn of the host's loop);
any other lets the next period start at once (`os64_dom_idle_next` says
when one may run). A timeout is a timer of the window's (§ Timers), so it
counts among the 4096 and wakes the host as a timer does, though no
`clearTimeout` reaches it (a timer the binding sets for itself is the
binding's to cancel); it calls the
callback, `didTimeout` true and `timeRemaining()` 0, unless a period ran it
first, which cancels the timer. A callback is called with `this` the
window; what it throws is its script's failure (§ P2a's rows). The entries
are one array in request order, so in handle order: a cancel or a timeout
finds its entry by binary search, and the holes run and cancelled entries
leave are closed up once they outnumber the entries. The entries are the
binding's memory (a page's flood of requests ends in QuotaExceededError);
their callbacks are the registry's seventh list.

### 0f P1a's rows: the node row and the select row

INTERFACES_FORMS.md is the plan (its § P1a); MODERN_WEB.md § Slice 0f, as
built, the record. The interface objects it added (`Text`, `Comment`,
`SVGElement`, `HTMLOptionElement`, `HTMLOptGroupElement`) are the
interfaces row's, above; two rows of their own carry the members.

**The node row** (`mixin.c` `d_nodes_install`, naming nothing on window):
`getRootNode(options)` on Node's prototype, the root of the node's tree
(with shadow trees on and `composed` true, the shadow-including root;
otherwise `composed` changes nothing, though the options are converted as
WebIDL converts a dictionary), and on Attr's, whose shadow
answers it with the Attr itself; Text's `wholeText` (the data of the run
of text siblings it is in) and `splitText(offset)` (the offset in UTF-16
code units; the tail a new text node, the next sibling when there is a
parent; the node shortened first and given its data back if the insertion
fails); Element's `localName`, `namespaceURI` and `prefix` (libhtml's name,
`os64_html_namespace_uri`, libhtml's prefix, each null for none); and
Node's `baseURI`, its node document's base URL, its fragment kept
(`d_base_uri`, over libpage's `os64_page_base_url_in`; a document with no
window has about:blank for a fallback, and its own `<base>` counts), which
Attr's prototype shadows with the same answer; and Node's `normalize()`,
which removes the empty text nodes among a node's descendants and makes
each run of adjacent ones its first, given the run's data (that node's
data set before the rest of the run is removed, so a failure part way
loses no text). An Attr's has no children to join.

**The select row** (`options.c`, which names `Option` on window): an
option's `value` (its attribute, else its text), `text` (its descendant
text with scripts left out, ASCII whitespace stripped and collapsed;
setting it is textContent's), `label`, `selected`, `defaultSelected` (the
`selected` attribute), `disabled`, `index` and `form`; an optgroup's
`disabled` and `label`; a select's `options`, `length` (settable),
`selectedOptions`, `multiple`, `size`, `item`, `namedItem`, `add` and
`remove(index)`, whose no-argument form is ChildNode's `remove()`. An
option's selectedness is libpage's control state
(`os64_page_node_option_selected`): in a select without `multiple` it is
whether the option is the one selectedIndex names (a one-line select's
first enabled option when none is selected), and setting it is HTML's
setter, selectedIndex set to it when on, and when off the option
deselected and the select left to fall back. A select's list of options
is libpage's walk (`os64_page_option_next`), which skips what HTML's list
of options skips. `options` and `selectedOptions` are live collections
(the collection kinds OPTIONS and SELECTED_OPTIONS, made once per select),
the second refreshed when control state changes as well as the tree;
`options` has HTMLOptionsCollection's prototype, over a collection's, with
`length` (settable: options taken off the end, or empty options appended,
at most 100,000 at once), `selectedIndex`, `add` and `remove`, and an
indexed setter (`options[i] = option`: null removes the option at `i`, an
index past the end appends after empty options fill the gap, one within
replaces), so its indices read as writable. Its interface object waits
for HTMLCollection's, which it inherits (INTERFACES_FORMS.md § P1b).
`new Option(text, value, defaultSelected, selected)` is the legacy
factory function: its `prototype` is HTMLOptionElement's, and every
argument is converted before the option is made. A select's own indices
(`select[0]`) are a DEBTS.md row (§ Classic browser scripting).

**The controls row** (`controls.c`, naming nothing on window): input's,
textarea's, select's and button's reflections, and the form's, label's,
fieldset's, legend's and output's, as one table of rows, each
a member, its content attribute, which of HTML's reflection rules reads
it (string, URL, boolean, enumerated with its missing and invalid
defaults, and the integer kinds with their defaults and range errors) and
the interfaces it is on; one accessor reads every row, and a row's member
called on another interface is a TypeError. Beside them textarea's
`defaultValue` and `textLength`, `autocomplete` through HTML's autofill
grammar, input's `width`, `height` and `indeterminate` (libpage's
`os64_page_node_set_indeterminate`), input's `valueAsNumber`,
`valueAsDate`, `stepUp` and `stepDown` (libpage's
`os64_page_node_value_as`, `os64_page_node_set_value_as` and
`os64_page_node_step`; a Date read by the `getTime` taken before any page
ran, which refuses anything that is no Date), and the `form` (`d_form_owner`) of
every control, fieldset and output and the `labels` of every control and
output: a live NodeList made once (the collection kind LABELS), of the
labels whose labeled control (`d_label_control`) the element is, walked
from its tree's root.

**The elements row** (`elements.c`, naming nothing on window;
MODERN_WEB.md § 0f's P6a). The element kinds HTML gives an interface
whose members are reflections: a prototype kind each (the interfaces row
names them), chosen by HTML's element-interface rule from a table by tag
(`node.c`'s `d_node_kind`: h1-h6 one kind, td and th one, listing and xmp
a pre, the obsolete names HTMLUnknownElement, and a name libhtml does not
know HTMLUnknownElement unless it is a valid custom element name). Its
members are rows read by the controls row's rules (`d_reflection_get` and
`d_reflection_set`: strings, LegacyNullToEmptyString, URLs and base's
href against the document's own URL, booleans, enumerations, longs, the
unsigned kinds and a span's and a row span's clamps), one row per member
and interface, so each accessor's brand is its own interface. Beside
them a title's `text` (its child text), an anchor's `text` (its
descendants') and a body's WindowEventHandlers, which are window's. A set of kinds is a `d_kinds_t`, GCC's 128-bit integer
(`D_KIND`); a static assertion holds the kinds to 128.

**The tables row** (`tables.c`, naming nothing on window; MODERN_WEB.md
§ 0f's P6b). A table's `caption`, `tHead` and `tFoot`, read and replaced,
and their create and delete verbs; its `tBodies` and `createTBody`; its
`rows`, a section's and a row's `cells`, each with its insert and delete
verbs; a row's `rowIndex` and `sectionRowIndex` and a cell's `cellIndex`;
and a map's `areas`. The collections are `collection.c`'s table kinds
(`d_table_query`), live and made once on the owner's entry; a table's
rows are in HTML's order, a thead's first and a tfoot's last. A verb
reads the collection a page reads (`d_query_items`), so the two agree on
every index, and changes the tree through `d_tree_change`, the door
appendChild takes; an element it makes joins the owner's tree at once,
and with it the owner's node document.

**The comparisons row** (`compare.c`, naming nothing on window; MODERN_WEB.md
§ Node's members, as built). Node's `isSameNode`, `isEqualNode` and
`compareDocumentPosition`, one function on Node's prototype and on Attr's,
since either side of each may be an Attr: an operand is a tree node or an
Attr's view (`attr.c`'s `d_attr_view`: its element, names and value), the
element standing in the tree for the Attr. Equality is DOM's, walked side
by side in tree order rather than by recursion; a template's contents are
not its children, so they are not compared. Two Attrs of one element are
in the order of its attribute list, as DOM's steps walk it; two nodes in
different trees are ordered by the addresses of their roots (a detached
Attr's own entry standing for a root), the one order DOM leaves open,
asking only that it be consistent.

**The UI events row** (`event.c`; MODERN_WEB.md § 0f's P8, as built).
UIEvent, and MouseEvent, KeyboardEvent, FocusEvent, InputEvent and
CompositionEvent over it, PointerEvent over MouseEvent, and SubmitEvent
over Event. Each constructor reads its dictionary in WebIDL order; the UI
Events interfaces retain their legacy initialization methods.
An event's attributes are its Event record's (`DEvent.ui` says which
interface it is; its view, relatedTarget or submitter and two strings in
`detail[]`, traced with it), and each getter checks its interface. A host
event's kind (`os64_dom_event_t`) names its interface: MOUSE, KEY, FOCUS,
INPUT, SUBMIT and POINTER, each trusted, its view the window (a SubmitEvent, no UIEvent,
has none), its other node its relatedTarget or submitter; a plain one is an
Event. `element.click()` is a PointerEvent with no native pointer identity;
a script's submission is a SubmitEvent. **A click's activation** (DOM § 2.9)
is the dispatch's: MouseEvent and PointerEvent clicks activate the node or,
for a bubbling click, its nearest ancestor with activation behavior
(`window.c`'s `d_activation_has`). Preactivation runs before listeners and
activation or cancellation rollback after dispatch. Native pointer packets
opt into this same path; legacy host clicks retain browser-owned defaults.
A plain Event named click activates nothing. WheelEvent, DragEvent and
TextEvent remain absent.

**Pointer input** (`pointer.c`, `dom/pointer.h`; POINTER_EVENTS.md).
Modern Web exposes the constructor, handlers, capture methods and native
route together. A document-owned controller holds physical/effective targets,
pending/current capture, per-button down targets and compatibility suppression.
One normalized sample expands inside one script task; synthetic events cannot
change that native state. Capture removal is observed through the shared
mutation consumer. The browser supplies physical hits and native control
defaults, and retains abandoned-gesture tail draining across document changes.
Constructor orientation conversion is supported; coalesced/predicted methods
and touch/pen hardware are outside the mouse profile.


**The forms rows** (naming HTMLFormControlsCollection and RadioNodeList on
window, and nothing else). `collection.c`'s: a form's `elements` is an
HTMLFormControlsCollection, over a collection's, of its listed elements
but an image button (`d_listed`); its `namedItem`, and named access on it and on the form,
answer a RadioNodeList for a name two or more controls share (HTMLCollection's
own `namedItem`, called on it, the first), a live NodeList made once a
form and a name (`d_radio_list`), whose `value` reads
its first checked radio button's and sets the first of that value; a
NodeList answers no names (`node_list`). `forms.c`'s: a form's `length`,
`rel` and `relList`; a label's `control` and `form`; a fieldset's `type`
and `elements` (the collection kind FIELDSET, its listed descendants, an
image button among them); a legend's `form`; an
output's `value`, `defaultValue` (its override kept on its wrapper's
record), `type` and `htmlFor`. With the switch on the form is a legacy
platform object (classic.c's exotic): `form[i]`, names over its
prototype's members, its indices and names its own, and none of them
redefined or deleted; nor is an index it has no control for defined, as it
has no indexed setter.

**The style sheets row** (`sheets.c`, naming StyleSheetList, StyleSheet
and CSSStyleSheet on window; MODERN_WEB.md § The page's style sheets).
`document.styleSheets` is a live collection of the query kind SHEETS,
made once a document (`d_style_sheets`), over StyleSheetList's own
prototype (`length`, `item()`, iterable, no names): the nodes libpage's
rule says name a sheet (`os64_page_names_sheet`, the cascade's rule),
each answered as its CSSStyleSheet (`d_sheet`), not the node. A sheet is
made in the binding and realm of the node's record and kept on it until
the element's sheet is made again (the rules row); it answers `type`,
`href`, `ownerNode`, `title`, `disabled`, `parentStyleSheet` and
`ownerRule`. A link's and a style's `sheet` is that sheet while the node
names one in a document, else null, and the sheet then has no
`ownerNode`; the style element is a kind of its own for it
(HTMLStyleElement).

**The rules row** (`rules.c`, naming CSSRule, CSSRuleList and one
interface for each rule kind the cascade reads; SHEET_RULES.md § 5). A
sheet's `cssRules` (and `rules`), `insertRule` and `deleteRule`. Its rules
are made from its text the first time a script asks, each kept as the
canonical text libgarb's writer gives it (`garb_rule_write`); no parse is
kept. A style rule has `selectorText` and a `style`, a
CSSStyleDeclaration whose store is the rule's declarations (style.c's
`Store`), read with the mode the sheet was made in. Once a script inserts,
deletes or edits a rule, the sheet is changed: the host reads its rules'
texts joined (`os64_dom_sheet_text` for an element's,
`os64_dom_adopted` for a constructed one's), or no text when the join
cannot be made, never the text it had before, and each change touches
the sheet's tree when a host reads it (a made document's is not
touched). A `style`'s sheet is made again (the old object Detached:
no `ownerNode`, its rules and disabled flag kept) when its text or `type`
changes or it leaves its tree; a link's when its `disabled` is put on, its
`href` or `type` takes another value, or it stops naming a sheet. The
document's mutation listener does it, registered at the binding's first
sheet object, so a page that never reads `sheet` pays nothing; it moves
pointers alone. A linked sheet's rules throw SecurityError (libdom has
none of its text). A sheet's `disabled` is a flag beside its rules, which
a `style`'s `disabled` reads and writes and the host asks for at each
layout (`os64_dom_sheet_disabled`; SHEET_RULES.md § 8);
`os64_dom_link_enabled` tells the host when to fetch a link's sheet again.

**The validity row** (`validity.c`, naming ValidityState and oninvalid on
window; MODERN_WEB.md § 0f's P4a). libpage judges a control
(`os64_page_node_validity`) from the node and the live state, the judge a
submission's validation asks too, so a control no page holds is judged.
The binding matches its `pattern` with the engine: compiled alone with
the `v` flag first, then `^(?:pattern)$`, by the RegExp constructor and
`exec` taken before any page ran, a pattern that does not compile being
no constraint, with RegExp's legacy statics held so that the match leaves
the page's last match where it was. A ValidityState is made once an element and read live;
`willValidate`, `validity`, `validationMessage`, `checkValidity`,
`reportValidity` and `setCustomValidity` are on input, select, textarea,
button, fieldset and output, and a form's `checkValidity` and
`reportValidity` (`d_form_validate`) collect its invalid submittable
controls in tree order before firing `invalid` (cancelable, not bubbling)
at each. A report is the host's: `os64_dom_form_validate` runs a person's
submission's validation as a task, before the host fires `submit`, as one
call through the wrapper (`os64_js_call` of the binding's own function), so
its pattern and its invalid listeners run under the task's budget.

### Opt-in HTML handler settings

`os64_dom_cluster_create_with_handler_settings` extends scheduled settings to
HTML handler properties, named handlers and inline attributes. Property
callbacks capture the assigning caller; compiled attributes capture their
document and clear ScriptOrModule presence. Existing DListener ownership
handles replacement, invocation and drain without larger records. The
ordinary constructors and Yonder do not enable this mode. See the
[handler settings contract](../../docs/design/pending/IFRAME_F4_HANDLER_SETTINGS.md)
for scope, engine identity requirements and qualified validation.


### Opt-in synchronous callback settings

`os64_dom_cluster_create_with_synchronous_settings` extends neutral-Promise
settings to TreeWalker/NodeIterator NodeFilter and Headers/FormData/
URLSearchParams `forEach`. Conversion captures the incumbent; invocation uses
the associated object's realm for entry. NodeFilter lookup and unsigned-short
return coercion stay inside that scope and the traversal's active flag.
Getter reentry rechecks settings, candidate activity and executable eligibility.
Pair iteration retains its live-list behavior and releases the callback record
on each exit. See the [synchronous settings contract](../../docs/design/pending/IFRAME_F4_SYNCHRONOUS_SETTINGS.md)
for lifecycle boundaries and validation. Ordinary constructors and Yonder keep
their existing behavior.

The private [WindowProxy property boundary](../../docs/design/pending/IFRAME_F4_WINDOW_PROXY.md)
adds stable native proxy identity, current-Window forwarding, restricted child
lookup and cross-origin descriptor caching. A host reaches it only through
`dom/frames.h`'s front door (§ The frames row), which makes the proxy a
realm's globalThis when it publishes the context.
Its postMessage takes the window post message steps (`d_window_post_message`,
message.c). Called through a same-origin proxy it posts to the current Window,
the forwarded receiver. A cross-origin proxy hands out a function made for the
Window it held then, as HTML's CrossOriginGetOwnPropertyHelper makes it, so a
retained one posts to that Window, and once a navigation has replaced it the
call answers nothing.
