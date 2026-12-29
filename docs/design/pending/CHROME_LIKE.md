# CHROME_LIKE.md — what a script sees, under the Chrome agent

*Modern Web arc. The brief is Fable's (batch 1); this note is the design
and, per item, the record of what was built. The state of every row,
inside the batch and past it, is `CHROME_LIKE_TRACKER.csv` beside this
file (`tools/TRACKERS.md` is its format).*

## 1. Why

A sign-in page that had taken yonder began refusing it, with yonder's
code unchanged, from any network and under any of its agents. Chris ruled
on 2026-12-15: **under the Chrome agent, yonder behaves like Chrome in
whatever a script can see.** A page told "Chrome" by the User-Agent
line, and by the client hints beside it, that then finds a navigator, a
set of functions and a window no Chrome has is right not to believe it;
this arc removes the differences, one at a time, in the order a script is
likely to meet them.

## 2. The two lines

1. **A site's check runs untouched.** Nothing here recognises a site's
   script, feeds it answers, changes what it computes, or takes its token
   apart, and no site's script is read to find out what it asks.
2. **Nothing site-specific.** Everything added is what Chrome itself does,
   keyed on yonder's agent, for every site. No host name appears in code,
   comments, commits, documents or test pages.

## 3. The method

The kit's `probe.html` is one page that asks a browser everything a
script can see of it and reports it as JSON. The reference is a capture of
Chrome 158 on Windows; yonder under its Chrome agent is captured the same
way, in QEMU, and `compare.py` lists where the two differ. That list is the
worklist; each row of the tracker is one of its sections.

Values come from the reference capture, never from memory, and only the
browser's own constants are taken from it: plugin names, brand lists, the
shapes of objects, the text a function prints. What the capture says about
the machine it ran on (its screen, GPU, fonts, core count, memory) is that
machine's, and none of it is copied here. Where the capture cannot say
(what a function returns, an exact algorithm), Chromium's own source is
read, and each item below names the file it was checked against.

A batch runs one item at a time: one commit, with its own host test whose
expected values come from the reference. The sign-in bench (a made-up
address that belongs to nobody, a clean cookie jar) is run after an item
or after a group of them, so that a change in the page's verdict is
traced to the few commits since the run before.

## 4. The Chrome agent: one state

Whether an agent is Chrome's is libway's `way_chrome_major` (`way/origin.h`):
an agent is Chrome's when it names `Chrome/` and a major version, and the
answer is that version, 0 for any other agent. libdom asks it of a
binding's agent, for Chrome's own members and for the members that were
Chrome's before this arc (navigator's `productSub` and `vendor`). yonder's
Chrome preset does not ask: it holds its major as a number (CL.1).

**A binding's agent is one state, and it can change under a live page.**
The host gives a binding its agent with `os64_dom_set_user_agent`, after
the binding is made (so nothing at install time knows the agent), and
again each time its agent changes. Each call reads the host's provider
once and keeps a copy of the text (`d_agent_changed`, `classic.c`).
`userAgent` and every member derived from it (`appVersion`, `platform`,
`productSub`, `vendor`) read that copy. In the same call `chrome.c` puts
Chrome's own members in place, or takes them away, to match it.
`d_agent_changed` is the one place an agent change lands, and whatever
else follows the agent joins it there.

yonder's Settings tell every live binding: the page's, the arriving
page's, and each of their frames' (`yonder_scripts_agent_changed`). A
frame made later is given the agent then in force when it is bound, so a
top window and its frames agree whichever came first. After the change no
read answers for the agent before, unless the binding's realm could not be
entered (the table's row for it).

What only Chrome has lives on the interfaces the Modern Web's switch
makes, so without the switch there are none of them. The binding keeps
`chrome_major`: the Chrome major whose members are INSTALLED, set once
all of them are in place and cleared once they are gone. A change compares
the agent's major with it, so Chrome 158 to Chrome 120 is a change. Chrome's
`toString` needs `Function.prototype`, its `toString` and `bind`, and
`Proxy`. The binding takes them at its install (`d_chrome_install`), before
any page runs, so a page that replaces them beforehand changes nothing.

| The binding's agent | `userAgent`, `vendor`, `productSub` | Chrome's members | `userAgentData.brands`, the high-entropy lists | How a native function prints | The error dialect | `chrome_major` |
|---|---|---|---|---|---|---|
| Made, none set yet | yonder's own, `""`, `20100101` | none | none | the engine's three lines | default | 0 |
| Set to an agent X that is not Chrome's | X's | none | none | the engine's | default | 0 |
| Not Chrome's to Chrome N | Chrome N's, `"Google Inc."`, `20030107` | put in place | N's | V8's one line | v8, once all are in place | N, once all are in place |
| Chrome N to Chrome M | Chrome M's | taken away and put back: a new `window.chrome`; the same plugins, MIME types and `NavigatorUAData` | M's: `brands` is a new frozen list, the others are made from M at each call | V8's | default between, then v8 | 0 between, then M |
| Chrome N to X | X's | taken away | none | the engine's | default, before they go | 0 once they are gone |
| Installing them fails part way (the binding's memory spent) | the agent's | taken away: none rather than some | none | the engine's | default | 0, so setting the agent again tries again |
| Installing them fails part way (the page holds one of their names with a property that cannot be replaced, or has frozen an object they go on; among them are `Error.stackTraceLimit` and `Error.captureStackTrace`, which the error dialect puts on `Error`) | the agent's | taken away: none rather than some, and the page's property stays | none | the engine's | default | 0; setting the agent again fails the same way while the property stands |
| The agent cannot be read (the document's services inactive) or its copy is refused (the binding's memory spent) | yonder's own, `""`, `20100101` | taken away | none | the engine's | default | 0, until the host sets the agent again |
| The realm cannot be entered | the agent's | as they were | as they were | as it was | as it was | unchanged: what is installed |
| The Modern Web's switch off | the agent's | none (no Navigator interface) | none | the engine's | default | 0 |

The error dialect is the engine's, one per realm (`JS_SetErrorDialect`,
libjs patch 0053, CL.30): how the engine words an error and lays out a
stack. `v8` is set as the last of Chrome's members goes in, and `default`
as the first thing taken away, so the dialect is V8's exactly while the
rest of Chrome's members are in place. A frame's realm is told the agent
as its window is, so it follows its own row of this table. The dialect's
own members, `Error.captureStackTrace` and `Error.stackTraceLimit`, come
and go with it (CL.12), and a `captureStackTrace` a page kept refuses with
`TypeError: Illegal invocation` while the dialect is the default. They
come over what the page made of them (a `stackTraceLimit` it set is 10
again) and go whoever wrote them last, a `captureStackTrace` the page
wrote for itself included: booked in DEBTS.md § The Chrome agent, since
Chrome never changes its agent under a page.

The rows a spent budget brings about (an install that fails part way, a
copy that is refused) are held by `tools/test_dom_chrome.inc`
(`dom_chrome_agent_refused_cases`): each of the binding's allocations is
refused in turn, the page must see all of Chrome's members or none, and
setting the agent again must put them all in place. The row for a page's
own property is held there too (`dom_chrome_agent_page_property_cases`):
a page under another agent defines one of their names for itself with a
property that cannot be reconfigured, on the window, on `Navigator`'s or
`Screen`'s prototype or in a plugin list, or freezes `Function.prototype`,
and the agent then becomes Chrome's. The engine refuses a definition over
such a property without throwing, so each definition's answer is read for
the refusal as for a throw (`defined`, `chrome.c`). That a page can keep
Chrome's members out this way until it is read again is booked in
DEBTS.md § The Chrome agent.

Putting them in place changes nothing else on the prototypes they go on.
Each member is made named and placed as WebIDL has an attribute by the
call that defines it, so a property a page keeps on `Navigator.prototype`
or `Screen.prototype` keeps its descriptor and its function's name through
a change of agent.

A page that is no secure context gets what Chrome gives one. Chrome 159
on an http page (read in headless Chrome) has `window.chrome`, the
plugins, `doNotTrack`, the `NavigatorUAData` interface and V8's printing,
and lacks `deviceMemory`, `userAgentData` and `screen.isExtended`, which
their specifications mark `[SecureContext]`. libdom places the same, by
`d_secure_context`'s answer for the page, or for the worker, which is its
owner's (WORKERS.md § Secure contexts).

A member of Chrome's that a page kept hold of follows the same state.
`window.chrome`'s functions, the Navigator getters, `screen.isExtended`'s
getter and a kept `NavigatorUAData` refuse with a TypeError while Chrome's
members are not installed (a promise rejects). Chrome's `toString`, if a
page kept it, prints as the engine's. A `toString` a page put on
`Function.prototype` itself is kept whichever way the agent changes.

A member answers for the window of the object it is called on. A page
can take a member from one window's interface and call it on another
window's object, a same-origin frame's, and that is one way to a getter
nothing on the page has replaced. In Chrome 159 (read in headless Chrome)
every member of `Navigator`, `Screen`, `PluginArray` and `MimeTypeArray`
then answers as the receiver's own member does. libdom does the same
under every agent: `d_receiver_binding` finds the binding whose object
the receiver is, the function's own or another of its cluster, and the
member answers from it, with that window's lists, session, zoom and
orientation, and by that window's state where the member is Chrome's. A
plugin's, a MIME type's and `NavigatorUAData`'s members reach their
window through the object itself. What is no such object is refused with
a TypeError. `history`, a selection, `crypto.subtle` and `performance`
answer otherwise, which DEBTS books (The Chrome agent).

The major version is also all Chrome needs to name itself to a script and
on the wire. Chromium derives the brand list (`sec-ch-ua`'s value,
`navigator.userAgentData.brands`) from it: a made-up brand beside
Chromium and Google Chrome, its name and version and the list's order
picked by the version (§ 5, CL.1). So yonder's preset holds one number
and the header is written from it.

## 5. As built

### CL.0 `navigator.webdriver` (every agent)

WebDriver's NavigatorAutomationInformation: `webdriver` is true while a
remote end drives the browser. Nothing can drive yonder remotely, so it is
false, for every agent, as every other browser says when no one drives it.
Before this the attribute did not exist, which a page reads as one
somebody removed. A getter on Navigator.prototype, named `get webdriver`,
enumerable and configurable, with the brand check every navigator member
has (`classic.c`, `C_WEBDRIVER`); the reference's `navigatorShape` gives
the same descriptor. No WPT directory in the ledger tests it (the html
idlharness does not read WebDriver's IDL).

### CL.1 The Chrome preset says 158

yonder's Chrome preset (`apps/yonder/agent.c`) holds Chrome's major
version once, `YONDER_CHROME_MAJOR`: its User-Agent is
`Chrome/<major>.0.0.0` as Chrome 158 on Windows reports itself (the
reference's `userAgent`), and its client hints are capture C1's three
lines with `sec-ch-ua`'s brand list written by `way_chrome_brand_list`
the first time a preset is asked for. The 157 string joins 154 and 156 as
an alias: a default saved as an earlier yonder's Chrome is today's.

The brand list is Chromium's (checked against
`components/embedder_support/user_agent_utils.cc`,
`GenerateBrandVersionList`, `GetGreasedUserAgentBrandVersion` and
`ShuffleBrandList`), seeded by the major version `m`:

- the made-up brand is `Not`, `c[m % 11]`, `A`, `c[(m + 1) % 11]`,
  `Brand`, over the GREASE characters `c` = `` (:-./);=?_`` (a space
  first), at version `[8, 99, 24][m % 3]`;
- the list `[made-up, Chromium, Google Chrome]` is placed by the
  `m % 6`-th of the six orders of three (`{0,1,2}`, `{0,2,1}`, `{1,0,2}`,
  `{1,2,0}`, `{2,0,1}`, `{2,1,0}`), entry `i` going to place `order[i]`.

Three Chromes hold it to what they sent: 156 (`"Not:A-Brand";v="8",
"Chromium";v="156", "Google Chrome";v="156"`, WIRE.md's captures), 157
(`"Not-A.Brand";v="99", "Google Chrome";v="157", "Chromium";v="157"`,
HTTP2.md's capture C1) and 158 (`"Chromium";v="158", "Not.A/Brand";v="24",
"Google Chrome";v="158"`, the reference's `userAgentData.brands`), in
`tools/test_way_origin_host.c`'s `chrome_agent`. yonder's host suite holds
the preset's lines byte for byte.

### CL.2 `navigator.deviceMemory` and `navigator.doNotTrack` (Chrome agent)

Two getters on Navigator.prototype under the Chrome agent, with the
reference's descriptors (enumerable, configurable, `get deviceMemory` and
`get doNotTrack`, length 0, no setter), absent under any other agent.
`deviceMemory` is there in a secure context only, as Device Memory has it;
`doNotTrack` is there on every page.

`deviceMemory` approximates the machine's memory as Chrome does (checked
against `third_party/blink/common/device_memory/approximated_device_memory.cc`,
`CalculateAndSetApproximatedDeviceMemory`): the installed memory in whole
MiB goes to the nearer power of two, the lower when it is exactly
halfway, is given in GiB, and is held between 2 and 32, Chrome's bounds
off Android (the Device Memory spec leaves the bounds to the browser). The
memory is the host's: yonder passes the kernel's `total`
(`os64_memory`) as `os64_dom_options_t`'s `memory`, and a host that says
nothing gets the floor. `doNotTrack` is null, Chrome's answer while the
person has not asked sites not to track them.

`tools/test_dom_chrome.inc` (the DOM host suite's `chrome` part) holds the
descriptors, the rounding at and around each halfway point and both
bounds, and the members' coming and going as the agent is set to Chrome,
to Firefox, Safari and yonder's own, and unset. No WPT directory in the
ledger covers Device Memory, and its suites run under yonder's own agent.

### CL.3 The PDF viewer's plugins (Chrome agent)

HTML's "PDF viewer supported" (§ 8.9.1.6) is true under the Chrome agent
and false under every other: `pdfViewerEnabled` says it, and
`navigator.plugins` and `navigator.mimeTypes` hold the PDF viewer plugins
as Chrome lists them (checked against
`third_party/blink/renderer/modules/plugins/dom_plugin_array.cc`,
`dom_plugin.cc`, `dom_mime_type.cc` and `dom_mime_type_array.cc`): five
plugins, "PDF Viewer", "Chrome PDF Viewer", "Chromium PDF Viewer",
"Microsoft Edge PDF Viewer" and "WebKit built-in PDF" (the reference's
`pluginNames`), each described "Portable Document Format" with file name
"internal-pdf-viewer" and two MIME types of its own, `application/pdf` and
`text/pdf`, suffixes "pdf"; `mimeTypes` is the first plugin's two, and a
MIME type's `enabledPlugin` is the plugin it belongs to. `Plugin` and
`MimeType` are interfaces for every agent with the Modern Web's switch,
their prototypes holding the reference's members (`interfaces.Plugin`,
`interfaces.MimeType`), Plugin's iterable. A member answers for the
object it is called on and from that object's own window: a getter taken
from a frame's `MimeType.prototype` and called on the top window's MIME
type gives the top window's plugin.

The lists keep their entries as data properties defined while the agent
is Chrome's and deleted when it stops being: at their indices enumerable,
by their names not ([LegacyUnenumerableNamedProperties]), neither
writable. Two differences from Chrome are left, booked in DEBTS.md
§ The Chrome agent: a page can delete an entry, which a change of agent
puts back, where Chrome's lists answer every lookup
themselves; and a plugin's MIME types are made once, so two reads of one
are the same object, where Chrome makes a new one at each read. The
claim itself is booked there too: yonder has no PDF viewer, and offers a
PDF it is sent to save.

`tools/test_dom_chrome.inc` holds the names, counts and fields, the
objects' identities across the lists, the descriptors, iteration, the
prototypes' members, the lists empty again under any other agent, and a
plugin's MIME type a page deleted hung on it again when the agent
changes; `tools/test_dom_chrome_frame.inc` holds a member borrowed
between a window and its frame, each way: a plugin's, a MIME type's,
`NavigatorUAData`'s, and every member of the navigator, the screen and
the two lists, with a departed frame's kept navigator and screen. The `html/dom` idlharness lines of the WPT ledger that name `Plugin` and
`MimeType` move with this change (the interfaces now exist), under
yonder's own agent, whose lists stay empty.

### CL.4 `window.chrome` (Chrome agent)

`window.chrome` is a plain object on the global, a writable, enumerable,
configurable data property as `content::GetOrCreateChromeObject` makes it
(`content/public/renderer/chrome_object_extensions_utils.cc`), with
`loadTimes`, `csi` and `app` in the reference's order.

`loadTimes()` and `csi()` are what `chrome/renderer/loadtimes_bindings.cc`
installs: functions made by `v8::Function::New`, so unnamed, of length 0,
with a `prototype` whose `constructor` is the function (the reference's
`prototype.constructor`), each call a new object. Their numbers come from
`blink::WebPerformanceTimings`
(`third_party/blink/public/web/web_performance_timings.h`): the time origin
and the navigation entry's `responseStart`, `domContentLoadedEventEnd` and
`loadEventEnd`, each cut to a whole millisecond since the epoch, 0 when not
reached (one reached within `performance`'s grain of the time origin is
reached, and reads the origin's time); `loadTimes()` gives them in
seconds, `csi()` in milliseconds with
`pageT` as `performance.now()`. yonder reads them from what `performance`
reads (`d_performance_milestones`). Two values are yonder's nearest:

- `firstPaintTime` is 0, as Chrome's is before a first paint: yonder records
  no paint entries.
- `navigationType` and `tran` say `Reload` (16) and `BackForward` (6) as
  Chrome does, and `Other` (15) for every other navigation. yonder's timing
  does not tell a link from a typed address, and Chrome's `Other` is what a
  typed address gets.

The connection fields follow `nextHopProtocol`'s answer, which both ask
of one function (`d_next_hop_protocol`, `performance.c`): `connectionInfo`
is that protocol, `http/1.1` for an http or https page, and `unknown` where
there is none. `npnNegotiatedProtocol` is the protocol with
`wasNpnNegotiated` true over TLS,
where yonder always offers ALPN, and `unknown` and false otherwise (the
names `net::HttpConnectionInfoToString` and the response head's default
give). `wasFetchedViaSpdy` and `wasAlternateProtocolAvailable` are false.
Chrome makes each field a native data property with an empty setter, so a
write is ignored; yonder's are plain data properties, and a write sticks.
That difference is booked in DEBTS.md § The Chrome agent.

`app` is the extension system's `app` API for a page that is no installed
app, read from `chrome/renderer/extensions/api/app_hooks_delegate.cc`,
`chrome/common/extensions/api/app.json` and
`extensions/renderer/bindings/api_binding.cc`. It has these members:

- `isInstalled`: false.
- `getDetails()`: null.
- `getIsInstalled()`: false.
- `installState(callback)`: the callback gets `"not_installed"` in a task
  of its own, where Chrome's answer comes back from the browser process.
  Chrome 159 calls it with that one argument and the window as `this`,
  after a timeout of no delay set before the call (read in headless
  Chrome). libdom queues it as such a timeout by `setTimeout`'s own steps
  (`d_timer_page`), so the function is captured and called as a handler
  the page set is, and one whose window has gone is not called; the page
  has no id to clear it by.
- `runningState()`: `"cannot_run"`.
- The `InstallState` and `RunningState` enumerations. Their keys are
  `GetJSEnumEntryName`'s and in its set's order.

The methods are made from a `FunctionTemplate` of length 0 with
`ConstructorBehavior::kThrow`, so they are named, have no prototype and
cannot be constructed. A call with arguments its signature does not take
throws a TypeError in `api_invocation_errors.cc`'s words, for example
`Error in invocation of app.getIsInstalled(): No matching signature.`.
The members sit in the reference's order.

`tools/test_dom_chrome.inc` holds the shape, the descriptors, both
functions' numbers on three pages (an https navigation, an http reload, a
traversal to about:blank), a milestone reached at the origin, the app's
answers and its refusals, and the installState task: its order, its
argument and its `this`. `tools/test_dom_timer_settings.inc` holds that
the callback is not called once the window that asked, the window asked
or the function's own has gone.

### CL.5 `navigator.userAgentData` (Chrome agent)

`NavigatorUAData` and `navigator.userAgentData` as Blink has them
(`third_party/blink/renderer/core/frame/navigator_ua_data.idl`,
`navigator_ua.idl` and `navigator_ua_data.cc`). The interface is there
under the Chrome agent on every page. The member is `[SecureContext]`, so
it is there only in a secure context. The prototype holds the reference's
members (`uaData.protoOwn`) and its tag.

- `brands`: Chromium's list for the agent's major version
  (`way_chrome_brands`, CL.1), the list the Chrome preset's `sec-ch-ua`
  sends, so under the preset the header and the script agree. An agent
  typed in Settings that names a Chrome major sends no client-hint lines
  while its pages have `userAgentData`; that is booked in DEBTS.md § The
  Chrome agent. It is one frozen list of
  `NavigatorUABrandVersion` dictionaries, the same object at every read,
  as WebIDL's FrozenArray is. Chrome 159 makes a new list at every read,
  and a new `NavigatorUAData` at every read of `navigator.userAgentData`
  (read in headless Chrome); that difference is booked there too.
- `mobile` and `platform`: false and `"Windows"`.
- `toJSON()`: a new `{brands, mobile, platform}` each call, its brands
  new objects.
- `getHighEntropyValues(hints)`: brands, mobile and platform, plus each
  hint asked for and known, keyed by name as a WebIDL dictionary is
  converted. It resolves in a task of its own, as Blink posts the
  resolution. A `hints` that is no sequence of strings, or a `this` that
  is no NavigatorUAData, rejects the promise; it does not throw.
  ch-ua-high-entropy-values' permissions policy allows every frame by
  default, and yonder has no policy that refuses it.

The high-entropy values are the reference's: architecture `"x86"`,
bitness `"64"`, formFactors `["Desktop"]`, model `""`, platformVersion
`"10.0.0"`, wow64 false, and the browser's own full version,
`158.0.8127.108`. That version is uaFullVersion and the two Chrome brands'
fullVersionList entries; the made-up brand's entry is `"24.0.0.0"`.
Another major version reads `<major>.0.0.0`, since only 158's build is
known (`kChromeBuilds`). Every value but the version describes a desktop
x64 Windows system as the agent string claims one. platformVersion is a
release of Windows, not a part of the machine; it is the one value here
that goes past what the agent string says.

All of it says Windows whatever the Chrome agent names. That is booked in
DEBTS.md § The Chrome agent: yonder presents one Chrome, on Windows.

`tools/test_dom_chrome.inc` holds the reference's values for every hint,
the descriptors, the frozen list, the task, the rejections, and a page
that is no secure context.

### CL.6 Every function's name and length (every agent)

WebIDL § 3.7 names an operation's function by its identifier, an
attribute's getter and setter "get x" and "set x", and an interface object
by its interface. It makes an operation's `length` the number of required
arguments of its shortest overload. Chrome does both. libdom's makers
left most functions with the engine's empty name.

The fix is at the makers. `d_method` and `d_accessor` name every function
they make, and `d_method_named`, which differed from `d_method` only by
naming, is gone. A function made another way is named by
`d_function_name`: `top`'s getter, the getters `d_held_getter` makes,
`window`'s getter in a binding with an origin, the event handler
attributes (`onload` and the rest), `MessagePort`'s `onmessage` setter,
the scroll setters, an iterator's `next`, and the `Event` and `Image`
constructors. HTML's cross-origin functions keep the names HTML gives
them, which the cross-origin descriptors already did. Chrome leaves
`chrome.loadTimes` and `chrome.csi` unnamed (CL.4), and so does libdom.

Lengths were checked two ways. The reference capture gives the
Navigator's members and the functions in `fnPrint`. Chrome for Testing
159's lengths for every function reachable from the global (about 10,000)
were then compared with libdom's under the same sweep. Fifteen differed,
and fourteen now match: `setTimeout` and `setInterval` 1, `clearTimeout`,
`clearInterval`, `alert`, `confirm`, `prompt`, `Image`,
`document.write`, `writeln`, `captureEvents` and `releaseEvents` 0,
`initEvent` and `createImageData` 1. The fifteenth is
`IntersectionObserverEntry`: its constructor's length is 1 in the spec and
libdom, 0 in Chrome, which does not let a page construct one. libdom keeps
the spec's.

The engine pads a call's arguments with undefined up to the function's
length and hands the body the caller's count. So lowering a length is safe
only where the body checks the count before it reads an argument past the
new length. Every body whose length dropped was read for that, and each
checks.

`tools/test_dom_names.inc` (the DOM host's `names` part) is the proof.
It walks every function a page reaches from the global on a secure page:
the global's own members, each interface object's statics and prototype,
the window's prototype chain, the objects the global holds, and the
document. It does this under no agent and under Chrome's. It fails on a
misnamed function, and on a length that differs from the reference's or
from Chrome 159's for the members above. ECMAScript's own globals are the
engine's and are passed over.

WPT's idlharness pages check the same names, so 481 of their subtests in
fifteen directories pass now and are in the ledger, nearly all of them an
attribute's or an operation's checks.

### CL.7 How a native function prints (Chrome agent)

V8 prints a function with no source of its own as
`function <name>() { [native code] }`, on one line
(`NativeCodeFunctionSourceString` in `src/objects/js-function.cc`).
`FunctionPrototypeToString` (`src/builtins/builtins-function.cc`) prints a
bound function the same way with no name, and any other callable object,
a proxy among them, as `function () { [native code] }`. On a receiver that
is not callable it throws `kNotGeneric` (`src/common/message-template.h`):
"Function.prototype.toString requires that 'this' be a Function". QuickJS
prints a native function on three lines, as Firefox and Safari do.

QuickJS is pinned and not patched for this. Under the Chrome agent the
facet puts a `toString` of its own over the realm's
`Function.prototype.toString`. It is made by `d_language_method_held`, so
it is native: named `toString`, of length 0, writable and configurable, and
not enumerable, as the language's own methods are. It throws
V8's TypeError for a receiver that is no function. It prints a bound
function or a proxy as V8 does. It tells those two by their engine classes,
learned at its first call from one of each made of a function no page can
reach, with the `bind` and `Proxy` taken when the binding's window objects
are installed, before any page runs (§ 4). Not at the install itself: an
engine call there whose allocation the engine refused would fail the
runtime, where a refused binding must leave it usable (`clone.c` learns
its classes at the first clone for the same reason). Learning them runs
none of a page's code: the bound function and the proxy are made from a
function no page can reach, so a `name` getter a page puts on Chrome's
`toString` that itself prints a function ends, at the first print as at a
later one. For everything else it asks the engine's `toString`, which
reads the printed function's `name` as the page left it (the difference
from V8 below), and changes only the native form's ending, from
`() {\n    [native code]\n}` to `() { [native code] }`. No source the engine
accepts ends that way, so a script's function, a class, an arrow and an
async function print exactly as the engine gives them. That holds even for
a function whose body is a comment saying `[native code]`.

Under another agent the engine's own is put back, unless the page has put
one of its own over Chrome's, which is kept; and one a page put over the
engine's under another agent is kept when the Chrome agent comes. A
Chrome `toString` the page kept hold of prints as the engine's while
Chrome's members are not installed, and once the binding is closed: it is
a built-in of the language, which answers whatever the binding's state.
One difference is left, a DEBTS.md row: V8
names a native function by the name it was made with, and QuickJS by its
`name` property as it stands, read through a getter if the page put one
there, so a page that redefines a native function's `name` sees the new
name printed.

`tools/test_dom_chrome.inc` (`dom_chrome_to_string_cases`) holds the
reference's `fnPrint` text for text. That covers `push`, `toString`
itself, `eval` (33 characters), `setTimeout`, `fetch`, `createElement`,
the `userAgent` and `webdriver` getters, `HTMLElement`, `Navigator`,
`defineProperty`, a bound function, a proxy, a class, an arrow and an
async function. The test also covers the TypeError, the descriptor, the
three lines under another agent, the same function when Chrome's agent
returns, and a page's own `toString` kept;
`dom_chrome_to_string_held_cases` a `name` getter that prints a function
and the engine's answer once the binding is closed.

### CL.11 Errors in V8's words, and the binding's in Blink's (Chrome agent)

Under the `v8` error dialect (CL.30, the Chrome agent's) the engine words
the errors a page meets most as V8 does (libjs patch 0055), and libdom
words its two commonest refusals as Blink does. The `default` dialect's
words are unchanged byte for byte.

**V8's source is the reference** (V8 main): `src/common/message-template.h`
for every message's words, `src/objects/objects.cc`
(`NoSideEffectsToString`: how a value is written inside a message),
`src/json/json-parser.cc` (the JSON errors and their places) and
`src/regexp/regexp-error.h` (a pattern's refusals). Blink's are
`third_party/blink/renderer/platform/bindings/exception_messages.cc`
(`FailedToConstruct`) and the generated bindings, which refuse a
receiver with `Illegal invocation`. The reference report's
`engine.errors` and `fnPrint` hold what Chrome answered, and
`chrome-like/d5/chrome_ctor.txt` in the kit what it answers for the
constructions and calls the report does not try.

**One table.** Each message is one of V8's templates, defined once beside
the engine's own words (`JS_V8_*`), and each site tests the dialect
(`js_v8`) and chooses. The families:

| What a page did | V8's words |
|---|---|
| Read or write a property of null or undefined | `Cannot read properties of null (reading 'x')`, `Cannot set properties of undefined (setting 'x')` |
| Call what is no function | `x is not a function` (the value, written as V8 writes one) |
| `new` what is no constructor | `x is not a constructor` |
| Read a name no scope has | `x is not defined` |
| Read a `let`, `const` or class before its declaration ran | `Cannot access 'x' before initialization` |
| Use `this` before `super()` in a derived constructor | `Must call super constructor in derived class before accessing 'this' or returning from derived constructor` |
| Return a primitive from a derived constructor | `Derived constructors may only return object or undefined` |
| Assign a `const` | `Assignment to constant variable.` |
| Write a read-only property in strict code | `Cannot assign to read only property 'a' of object '#<Object>'` |
| Write a property that has only a getter | `Cannot set property a of #<Object> which has only a getter` |
| Iterate what is not iterable | `5 is not iterable` |
| `in` on a primitive | `Cannot use 'in' operator to search for 'a' in 1` |
| Mix a BigInt with another type; `>>>` on BigInts; a BigInt as a number | V8's three |
| A Symbol as a string or a number | V8's two |
| Anything on a revoked proxy | `Cannot perform 'get' on a proxy that has been revoked` |
| A length or a digits argument out of range | `Invalid array length`, `toFixed() digits argument must be between 0 and 100` and its siblings |
| The stack runs out | `RangeError: Maximum call stack size exceeded` (a `RangeError` in the default dialect too, in QuickJS's words, `stack overflow`) |
| JSON that does not parse | V8's words, with V8's position, line and column; a word that begins `true`, `false` or `null` is that literal and what follows it the next token (`truex`: `Unexpected non-whitespace character after JSON at position 4`), as V8's `ScanLiteral` reads it |
| A pattern that does not compile | `Invalid regular expression: /(/: Unterminated group` |

`InternalError` is no global under `v8`, as V8 has none: setting the
dialect takes it away while it is still the realm's own, and setting the
default gives it back, not enumerable, where the global has none.

**The binding's words.** A member of `Navigator`, `Screen`,
`PluginArray` or `MimeTypeArray` asked of an object that is no window's
navigator, screen or list is refused with `TypeError: Illegal
invocation` (`d_receiver_binding`, whose own words under another agent
are `Expected a Navigator` and the like), and `new` of an interface with no constructor with
`TypeError: Failed to construct 'Navigator': Illegal constructor`. The
name is the interface's own, held as the function's data, whatever the
new target or the page's `name` is now; a call without `new` is plain
`Illegal constructor` (`d_throw_receiver` and
`d_throw_illegal_constructor`, chrome.c), as Chrome's is for an
interface that has no constructor there. One that has a constructor,
which in Chrome an HTML element's interface does, Chrome refuses, called,
in other words, and yonder does not say them (DEBTS.md § The Chrome
agent; the kit's `chrome-like/d5/chrome_r2_call.txt`). An interface object with no
constructor is a function with data for this, made in its own realm
(`JS_NewCFunctionDataOwnRealm`), so another window that constructs or
calls it gets its window's `TypeError` in its window's words, as from
Chrome (the kit's `chrome-like/d5/chrome_r2_realm.txt`); the engine passes a
construction's new target as `this`, so a call whose receiver is itself
a constructor is read as a construction.

**What it costs.** A test of the dialect where an error is made; nothing
where none is. Measured on the DOM host, a window's install grows by
about 12 KiB with it (12,256 bytes in the target engine, 13,072 in the
sanitized one), which is what its change to an install comes to: every
interface object with no constructor is a function holding its name as
its data.

**Out of reach, booked in DEBTS.md:** naming the call expression where V8
names it (`o.nope is not a function`, where yonder says `nope is not a
function`, and `Object.getOwnPropertyDescriptor(...).get is not a
constructor`); a SyntaxError's words from the script parser, which are
QuickJS's; Blink's `Failed to execute 'appendChild' on 'Node': ...`
prefixes and its other receiver checks; and the messages no reference row
shows.

### CL.12 V8's `stack`, `Error.captureStackTrace` and `Error.stackTraceLimit` (Chrome agent)

Under the `v8` error dialect (CL.30, the Chrome agent's) the engine lays
out `stack` as V8 does, and the realm's `Error` carries V8's two members
(libjs patch 0054). Everything here is the dialect's; the `default`
dialect is unchanged byte for byte.

**V8's source is the reference** (V8 main, the files read for this):
`src/objects/call-site-info.cc` (`SerializeJSStackFrame`,
`AppendFileLocation`, `AppendMethodCall`: a frame's forms),
`src/execution/messages.cc` (`ErrorUtils::FormatStackTrace`: the first
line is `ErrorUtils::ToString` of the error, then `\n    at ` and a frame
for each; `ErrorUtils::Construct`: an error's own properties;
`ErrorUtils::CaptureStackTrace`), `src/builtins/builtins-error.cc`
(`ErrorCaptureStackTrace`), `src/execution/isolate.cc`
(`GetStackTraceLimit`, the frame skipping), `src/init/bootstrapper.cc`
(`InstallError`, `InstallSpecialObjects`: what `Error` and
`Error.prototype` hold and in which order) and
`src/common/message-template.h` (the two refusals' words). The reference
report's `engine` section holds what Chrome answered.

**The first line** is `Name: message`, the name alone when the message is
empty, the message alone when the name is, and `Error` when there is no
name. Both are read without running anything (own or inherited data
properties; an accessor, a proxy, a symbol or an object counts as none),
so where V8 runs a getter or an object's `toString` yonder writes `Error`
(DEBTS.md). A number, a boolean, `null` or a BigInt is written as V8's
`ToString` writes it (`5: m`, `null: m`), which runs nothing either. The
name and the message are written whole, every unit of them, a NUL too, as
Chrome 159 keeps them (the kit's `chrome-like/d5/chrome_r2_nul.txt`), and
so is a frame's function name: the frames' text waits as a C string in
which the byte `C0` is an escape (`C0 80` a NUL, `C0 81` a `C0`; the
engine's UTF-8 never holds a `C0`, a host's script address may), and the
first read reads every escape back, so the name, the message, the
frames' names and a host's address are what was written. The words of an engine error
naming such a value still end it at the NUL (DEBTS.md).

**It is laid out at the first read, as V8 does.** The frames are taken
and written out when the error is made. V8 keeps its call sites and
writes them at the first read, so a function renamed in between is named
differently (DEBTS.md). The first line is written at the first read of
`stack`, so a constructor that sets `this.name` after `super()` names its
class, as in Chrome. The property is an engine-internal lazy one
(`JS_PROP_AUTOINIT`): every read, a descriptor query and a write make it
an ordinary data property first, and a delete takes it away.

**A frame** is one of V8's forms:

| The frame | V8's form | yonder under `v8` |
|---|---|---|
| A named function | `    at name (address:line:column)` | the same |
| A function with no name, or a script's own top level | `    at address:line:column` | the same |
| A native function (a built-in, or the binding's own implementation) | `    at name (<anonymous>)` | the same |
| Code `eval` compiled | `    at name (eval at caller (address:line:column), <anonymous>:line:column)` | the file is `<anonymous>`, with no `eval at` (DEBTS.md) |
| A method call | `    at Type.name [as key] (...)` | no `Type.` and no `[as key]` (DEBTS.md: the engine's frame keeps no receiver) |
| A constructor | `    at new Name (...)` | no `new ` (DEBTS.md: the same) |
| An async function resumed | `    at async name (...)` | as a plain frame (DEBTS.md) |
| The place a compile failed | none: V8 shows only the frames that asked for the compile | none in the text; the block keeps it for libdom (CL.30) |

**`Error.stackTraceLimit`** is 10, an ordinary data property of the
realm's own `Error` (writable, enumerable, configurable, as in V8). It is
read as V8 reads it: as a data property of that `Error`, never through a
getter. A number limits the frames laid out (a negative one to none). If
it is not a number, or it is gone, nothing is laid out and `stack` is
`undefined`, as V8's `GetStackTraceLimit` captures nothing then. The
block holds the frames the limit takes, as V8 keeps only those, and on
past them to the first frame of a script with a place that is no host
implementation's, which is where libdom reads an error was made; under
the default dialect it holds every frame.

**`Error.captureStackTrace(target[, constructorOpt])`** (length 2, a
native function, on `Error` only) gives `target` a `stack` laid out from
its caller's frame. When `constructorOpt` is a function, the frames start
below its nearest call, and if it is not on the stack there are none: a
`stack` of the first line alone. A target that is not an object, or is
a proxy (V8 takes a `JSObject` alone, which a proxy is not), is refused
with `TypeError: invalid_argument`. A non-extensible one is
refused with `TypeError: Cannot define property stack, object is not
extensible` (even when it holds a configurable `stack`), and a
non-configurable `stack` with `Cannot redefine property: stack`. The
refusals come in that order, before anything is captured, and are the
same whatever `Error.stackTraceLimit` holds and with or without
`constructorOpt`, as V8 decides them before it captures (the kit's
`chrome-like/d5/chrome_batch2b_r1.txt`). A configurable `stack` already
there is replaced where it stands, and reads `undefined` when the limit
is not a number. V8 makes `stack` an accessor pair; yonder's is the lazy data
property above (DEBTS.md). An `Error` target keeps the new frames as its
block. A `captureStackTrace` a page kept after the dialect went back to
the default refuses with `TypeError: Illegal invocation`.

**Own properties in V8's order.** An error made under `v8` has `stack`
first, then `message`, then `cause`, as V8's map puts them. `Error`'s own
keys are `length`, `name`, `prototype`, `captureStackTrace`, `isError`,
`stackTraceLimit`, and `Error.prototype`'s are `constructor`, `name`,
`message`, `toString` (the report's `errorCtorOwn` and `errorProtoOwn`).
An Error the engine makes, by a constructor or by a throw of its own, is
born with `stack` before `message` is made, holding no frames until its
stack is laid out where it stands, so every Error made the same way
shares one shape (`js_error_stack_first`). Where `stack` comes later (an
Error a host made, or one that property could not be added to), the
engine reorders the object's own properties in place
(`js_object_order_props`: the shape's entries are moved and its hash
chains rebuilt, so nothing is allocated once the shape is the object's
own), which gives that object a shape of its own. Going back to the
default takes the two members away and puts QuickJS's order back.

**What it costs.** Counted with a host build of the engine whose
allocator counts the allocations, the bytes asked for and the bytes still
held when the error is made (the kit's `chrome-like/cost/zcost.c`, the
whole engine with every patch, under ASan so each block is the host's;
each case counted after one made the same way, so its shapes and atoms
already exist):

| Made | Default: allocations, bytes, held | `v8`: allocations, bytes, held |
|---|---|---|
| `new Error('x')`, 3 deep | 6, 945, 553 | 6, 919, 527 |
| `new Error('x')`, 60 deep | 6, 7,956, 3,916 | 6, 1,541, 829 |
| An engine TypeError, 3 deep | 7, 998, 606 | 7, 984, 592 |
| 1,000 unread errors, 3 deep, each | 474 | 448 |
| 1,000 unread errors, 60 deep, each | 3,837 | 750 |
| Shapes those 1,000 add | 1 | 1 |

Under `v8` the frames' text is written at the making for the frames the
limit takes, in a buffer claimed for those frames and shrunk to what was
written before it is kept, and the string is not made: the first read of
`stack` makes 2 more allocations, a buffer claimed once at its full
length and the string, and an error whose `stack` is never read pays
neither. What an unread error holds therefore grows with the limit and
not with the stack's depth. The default dialect makes QuickJS's whole
text at once, as it always has.

**A console prints a v8 `stack` alone.** libjs's console writes an Error
that holds its own `stack` as a data string as its text and then that
`stack`; a v8 `stack` already begins with the head, so under `v8` it is
printed alone, as Chrome's console prints it (`console_error`,
runtime/console.inc; CL.37).

**Out of reach, booked in DEBTS.md:** `Error.prepareStackTrace` (V8 calls
a page's function to lay out every stack; yonder never calls one), the
method, constructor, async and eval-origin forms above, a getter's or an
object's `name` or `message` in the first line, `Error.stackTraceLimit`
read through `Error`'s prototype chain, a Storage's or a `dataset`'s
refusal of a captured `stack`, `stack` as an accessor pair, a frame's
column (QuickJS marks its own character of the call, so a column can
differ from V8's where the line agrees), and an inline script's line
numbers counted from the document's start (libhtml keeps no source line
on a node, so a line is counted from the start of the script).

### CL.13 Math's last digits (every agent)

**Why they differ.** V8 takes nearly every `Math` function from LLVM's
libc (`src/base/ieee754.cc` calls `LIBC_NAMESPACE::shared::`), whose
`expm1` and `log1p`, among others, are correctly rounded; `atanh` is
fdlibm's formula over that `log1p`, and `Math.hypot` is V8's own
(`MathHypot` in `src/builtins/math.tq`). libjs takes them from libmath,
which is musl's and not always the nearest; and QuickJS's
`Math.hypot` folds the arguments through `hypot()`, two at a time.

The kit's `chrome-like/d5/math.html` asks Chrome 159 for 141 values of
the four (`chrome_math.txt`). Before this item libjs differed in the
last digit in 12 of them; with V8's `Math.hypot` (libjs patch 0060) it
differs in 8:

| Function | Rows | Differ before | Differ after | Why |
|---|---|---|---|---|
| `Math.hypot` | 15 | 4 | 0 | V8's algorithm, below |
| `Math.expm1` | 42 | 3 | 3 | musl's is not correctly rounded |
| `Math.log1p` | 42 | 1 | 1 | the same |
| `Math.atanh` | 42 | 4 | 4 | fdlibm's formula, the same as V8's, over musl's `log1p` |

**`Math.hypot` as V8 computes it**, for every agent: every argument is
converted first, in order; an infinity wins over a NaN; with two or
three each is divided by the largest and squared, the third less the
first two's rounding error, and the square root of the sum is multiplied
back; with more, the squares are summed with Kahan's compensation. One
or none is the argument's magnitude or zero.
The code is translated from V8's, so V8's notice ships with it
(THIRD_PARTY.md, `license/v8-LICENSE`).

The other eight need correctly rounded `expm1` and `log1p`, which is a
third-party import (LLVM's libc is one) and a decision of its own
(DEBTS.md).

### CL.14 The zone's name in a Date's text (every agent)

`Date.prototype.toString`, `toTimeString` and `Date()` end with the local
zone's name in parentheses, as V8 writes them (`ToDateString` in V8's
`src/date/date.cc`): `Mon Jul 10 2023 16:40:00 GMT+0200 (Central European
Summer Time)`. V8 keeps two names, the zone's standard and daylight ones,
each filled at its first use and dropped when the zone changes, and
chooses between them only by whether daylight time is in force at the
instant (`ICUTimezoneCache::LocalTimezone` in
`src/objects/intl-objects.cc`; the cache is the isolate's `DateCache`).
ICU answers that question with the zone's names of TODAY
(`TimeZone::getDisplayName` asks for the metazone at `Calendar::getNow()`),
so a date from a year the zone was named otherwise still carries today's
name: Chrome 159 writes Lisbon's January 1993, when Lisbon kept Central
European time, as `GMT+0100 (Western European Standard Time)`, where
`Intl.DateTimeFormat` names the same instant `Central European Standard
Time` (the kit's `chrome-like/d5/chrome_datezone_history.txt`).

libjs does the same (libjs patch 0059, `JS_SetDateZoneNamer`, set by
intl.c when Intl is installed). The names are CLDR's en long names, the
zone's own else its current metazone's, which are what Intl's
`timeZoneName: 'long'` gives today; they come from a C table generated
from the same CLDR input as Intl's data (`tools/intl_cldr.py
--zone-names`, `intl/zone_names.inc`), so a Date's text calls no script
and loads none of Intl's data. The process keeps the machine's zone's two
names, keyed by what decides the zone (TZ's text, or with no TZ the
offset), and finds them again when that changes. A zone CLDR has no name
for, and an offset zone, are named by their offset (`GMT+05:30`), ICU's
fallback; for a TZ rule no zone keeps that is the offset in force at the
instant, so a rule with daylight time reads `GMT-0400 (GMT-04:00)` in its
summer. Before Intl is installed, or in a realm without it, the text
ends at the offset, as QuickJS's does.

libos64's time has the zone's rules and its POSIX abbreviations (`EST`),
not CLDR's names, which is why the table exists. The kit's
`chrome-like/d5/chrome_datezone.txt` holds what Chrome 159 wrote in
seven zones, and `chrome_datezone_posix.txt` the form it gives a zone it
cannot name; the runtime host's zone cases hold five of the first, two
offset zones in the second's form, and the Lisbon names above.

**What it costs.** Nothing a realm: a text copies one name out of the
process's two into its own buffer, and allocates only its string, as
QuickJS's text did. Measured on the host with a counting allocator (the
engine built so every allocation reaches it), `toString` of a Date in
New York's zone, when the name came from Intl's script: a realm's first
text 197,024 allocations and 11.5 MB requested (the process's first
realm, which also compiled Intl's data) or 9,482 and 939 KB (a later
realm's), and every later text 63 and 5,267 bytes. With the table: one
allocation of 78 bytes, the text's string, for the first text and every
later one. The two give the same text for each of the zone table's 93
rules, six TZ strings outside it (one of them not a rule at all) and no TZ at
all, at eleven instants each.

The machine's zone itself is the environment's: a page reading
`getTimezoneOffset()` sees the zone the machine runs in, so the
reference report's `engine.date` rows that depend on the zone differ
wherever the two machines' zones do, and are not this item's.

### CL.26 `isTrusted` on every event (every agent)

DOM declares `isTrusted` `[LegacyUnforgeable]` (Chromium's
`third_party/blink/renderer/core/dom/events/event.idl` says the same), and
Web IDL defines an unforgeable attribute on the instance, not the
prototype: an own accessor property, enumerable, not configurable, with a
getter and no setter. So `Object.getOwnPropertyDescriptor(event,
'isTrusted')` is a descriptor in every other browser, and a page that asks
for it is asking whether a person made the event. libdom had it on
`Event.prototype`, where that answer was `undefined`.

Every event libdom makes, the host's input and a script's `new Event`,
`document.createEvent` and every subclass alike, is made by
`d_event_new_at`, which now defines `isTrusted` on it. The getter is one
function per realm, `get isTrusted`, made at `d_event_install` by
`d_accessor` and kept on the binding; `Event.prototype` no longer has the
member. Web IDL takes the property from the declaring interface's
unforgeables object, so every event of a realm shares Event's getter.
Chrome 159, measured headless, makes one getter per interface per realm: a
`MouseEvent`'s and a `KeyboardEvent`'s differ, and `createEvent('MouseEvent')`
shares `MouseEvent`'s. libdom follows Web IDL here; a page would have to
compare two events' getters to see it.

What an event costs: one property defined on a new object, whose shape the
engine shares across events, and an atom looked up. Measured on the host
(a million events in a script, cycles counted around it, one CPU,
optimized build): `new Event` went from about 1,840 to 2,310 cycles, and
`document.createEvent` from about 6,000 to 6,600. Nothing is allocated for
the property beyond its slot.

`tools/test_dom_events.inc` (`dom_event_trusted_cases`) holds the
reference capture's `dom.eventCtors` rows for each interface libdom has
(`isTrusted=false own=isTrusted`), Chrome's descriptor, the getter's name
and length, its absence from `Event.prototype`, that it cannot be deleted,
set or redefined, that `for-in` reaches it first, and a host key event
that is trusted with the same getter and stops being trusted after
`initEvent`.

### CL.27 `document.hasFocus()` while a page arrives (every agent)

HTML's "has focus steps" ask whether the document is the top-level
traversable's, and on the chain to its focused area. A navigation makes
the new document the navigable's active document when it commits, before
the parser has run a line, and the document it replaces is unloaded then.
So in other browsers every script an arriving page runs, inline, at
`DOMContentLoaded` and at `load`, is told the document has the focus, and
the page being replaced is gone.

yonder brings a page in differently: the page on screen stays on screen,
and live, while the next one is parsed (`g.stream`), runs its
`DOMContentLoaded` (`g.finishing`), and waits for its style sheets
(`g.coming`), and only then is it swapped in. The focus chain answered for
the page on screen alone, so an arriving page heard `false`.

The rule: the window's current root is the newest of these that has a
document: the stream's, then the one finishing, then the one waiting for
its sheets, then the page on screen. That root's chain has the focus.

| page | state | `hasFocus()` | `activeElement` |
|---|---|---|---|
| top-level | arriving (parsed, finishing, waiting for sheets) | true | the body |
| top-level | on screen, nothing arriving | true | the focused control, the frame holding the focus, else the body |
| top-level | on screen while another arrives (leaving) | false | the body |
| frame | of an arriving page | false | the body |
| frame | of the page on screen, on the focus chain | true | the focused control, a frame below, else the body |
| frame | of the page on screen, off the chain | false | the body |
| frame | of a leaving page | false | the body |

`activeElement` is the body (else the document element) whenever nothing
in the document is focused, focus or not, which libdom already did; an
inline script in the head, before the body is parsed, reads the document
element, as HTML has it. Chrome answers `null` there (it gives the body or
nothing), which is not followed. A script's `focus()` in an arriving page
is carried out once the page is shown, which is the DEBTS row on `focus()`
taking effect after the task that asked. A page whose arrival is abandoned
(a download, a failure, another navigation) leaves the page on screen the
current root again. The leaving page's own scripts depart as the next
page's parse begins, so of a leaving page it is its frames that ask.

`tools/pages/focus-arriving.html` writes what an inline script, a
`DOMContentLoaded` listener and a `load` listener hear; headless Chrome
159 answers true at all three (once in three runs false at
`DOMContentLoaded`, headless giving its window the focus late).
`tools/test_yonder_document.inc` (`document_focus_arriving_case`) holds
each state: the page being parsed, its script after a fetch, its
`DOMContentLoaded`, a timer while it waits for its sheet, and `load`, with
the page on screen answering false while another is parsed or waits.


### CL.28 Where the window is (every agent; `isExtended` Chrome's)

CSSOM View gives a window its place on the screen, `screenX` and
`screenY` with their old names `screenLeft` and `screenTop`, and Chrome's
Screen adds where the area a window may take begins, `availLeft` and
`availTop`, beside `availWidth` and `availHeight`. yonder had none of
them, so a page read `undefined` where every desktop browser has a
number.

`screenX` and `screenY` are the yonder window's frame origin on os64's
desktop, the corner its chrome starts at, which
`os64_gui_window_get_state` reports: the place `outerWidth` and
`outerHeight` measure from, in the same device pixels (Chromium's
`LocalDOMWindow::screenX` reads the root window's rectangle as
`outerWidth` does). That is not the unit `screen`'s members are in here:
`screen.width` and `availLeft` are CSS pixels at the page's zoom, where
Chrome gives the window's rectangle and the screen's in one unit. So at a
zoom other than 1 the four, like `outerWidth` and `outerHeight` before
them, do not add up with `screen`'s: a DEBTS.md row for all six. The host
reads them each time a script asks, through
the view's `position` door, a call into the kernel of its own, so a
window a person dragged answers where it is now. A drag comes to the
window as a placement event, but a maximize, a restore or a fit to the
screen comes as none, so a kept value could be wrong; the question is one
system call, and a page asks it rarely. A frame
answers its top-level window's place, as it answers its `outerWidth`.
The four are `[Replaceable]`, as Chrome's `window.idl` has them.

yonder tells a page its window may take the whole display (`screen`'s
`availWidth` is its `width`), so the area begins at the display's corner
and `availLeft` and `availTop` are 0, in CSS pixels at the page's zoom as
`availWidth` is.

`screen.isExtended` is Window Management's, `[SecureContext]` in
Chromium's `screen.idl`: Chrome has it, Firefox does not, so it is there
under the Chrome agent alone and only in a secure context, and answers
false: os64 shows its desktop on one display. Chrome's `screen.onchange`,
which goes with it, is not made (the Screen here is no event target).

Tests: `tools/test_dom_view.inc` (`dom_view_position_cases`: no door
reads 0, each read asks the door, a move between reads, the accessor's
shape and order, `[Replaceable]`), `tools/test_dom_platform.inc` (an area
away from the corner, above the origin and then left of it, at a zoom of
1.25),
`tools/test_dom_chrome.inc` (`isExtended` under the Chrome agent, gone
under Firefox's and in an insecure page), and
`tools/test_yonder_document.inc` (`document_window_place_case`: yonder's
door, the window moved between two reads, a refused read).

### CL.29 A census of the members a page asks for (diagnostics, every agent)

A diagnostic, off unless yonder's diagnostics are on. yonder's page record
listed every global a page reached for and the window lacked (`MISSING
global <name>`), and nothing for the members of the platform's own
objects, so no record could say that a page read `navigator.webdriver`
before yonder had it. It now lists those too: `MISSING member
Navigator.connection` for a member of an instance or a prototype, and
`MISSING member Notification::permission` for one of a constructor itself.

The engine hears it (libjs patch 0052, after 0008's global census): libdom
marks the objects it watches, and a lookup on a marked object itself (its
receiver, not a forward from another object; patch 0064 counts the
engine's field read resuming the lookup at an exotic prototype as the
receiver's own) that runs off the end of its chain is handed to libdom
with the object, behind the
global census's one test on the lookup path, so with diagnostics off a
lookup costs what it did, and libdom installs nothing. libdom's table says
what each marked object is heard as: every constructor on `window` and its
`prototype` when the census is installed, before the page runs (the
platform's interfaces and the language's constructors), and `navigator`,
`screen`, `performance`, `history`, `location` and the document. An
instance of a platform interface is heard as its interface (libjs patch
0064, YONDER_DIAGNOSTICS.md's member census), save elements and every
other node, events, style declarations, instances of interfaces with
named properties, and the language's; every other object, and the page's
own constructors, are not watched. A framed page's `location` forwards
its lookups to the object behind it, which the engine hears nothing for,
so the forward tells its own miss. The engine's own reads are lookups
like a page's (`JSON.stringify` asking for `toJSON`), so a line says a
name was asked for and not found; whether Chrome has it is the
comparison's to say. yonder leaves `then` out of member lines, read or
asked, since the language asks it of every value a promise is resolved
with, and leaves out a name a page plainly made up (one with `_` or `$`
outside an UPPER_CASE constant, or past 64 characters); it puts the line
together on the stack, so a name heard before allocates nothing.
YONDER_DIAGNOSTICS.md's paragraph on the member census says what is
counted and what is not.

It changes no answer: the page gets what the engine always gave, `in`,
`hasOwnProperty` and a descriptor query are not lookups and are not heard
on its lines, and nothing of a page's script is read. A page's questions
and its listings are heard apart, on lines of a kind of their own and on
a fact line, as CL.34 says. Tests: the DOM host's
`member-miss` part (each watched object, a prototype, a constructor, the
language's, an instance of each kind heard and left out, every
constructor on window driven against the engine's own list of the
language's prototypes, and what is not heard, a forwarded lookup among
them),
yonder's diag case (the record's lines and counts, made-up names left out,
and a framed page's `location`), and `tools/test_js_prepare.py` (0052's
placement).

### CL.30 The error dialect, and where an error was made (every agent; the dialect Chrome's)

An error's `stack` is the page's to read and to write. libdom read it too,
to say where an error was made (the error event's `lineno` and `colno`)
and to keep the frames in the person's record, so the text had to name
each script by the binding's own name for it, `os64-script:<n>` (report.c
§ THE SCRIPTS' NAMES), and a stack the page wrote was believed. Chrome's
`stack` names each script by its address. The two needs are now kept
apart (libjs patch 0053).

**The engine keeps what it captured where no page can reach it.** When it
makes an error's `stack` it first takes the frames into one block hung on
the error: for each, the script's name as compiled, the line, the column
and the function's name (a host implementation's frame marked as one), or
that the frame is native, or that it is the place a compile failed. The
block lives and dies with the error, and a
page can neither see it nor change it. The host reads it with
`JS_GetErrorFrames`, and libdom's error event takes its place from the
frames themselves (`error_location`: the first frame of a script with a
place, passing over a host implementation's, which `stack` shows as
native). libjs's `os64_js_error_stack` writes those frames as the engine
always wrote a stack, under the compiled names, and that text is an
outcome's `stack_trace` (the runtime's diagnostic, `d_error_stack`),
which a host parses with `os64_dom_stack_frame`. A function's name is the
page's to write, so the text keeps a form no name can break: one frame a
line, a control character in a name written as `?`, and a name never the
end of a line, where the place is read from. A `stack` the page wrote is
the page's own text and moves nothing, and neither does a name; a value
holding no frames gives the outcome no `stack_trace` at all.

**The text the page sees is laid out from the block**, under the
context's dialect, naming each script by its address. The engine asks one
host callback per realm (`JS_SetScriptAddressHandler`), the realm the
frame's function belongs to, for the address of a compiled name. libdom
answers from its script records: a classic script's address, the
document's address for the page's own inline scripts, and nothing for any
other name, which is then printed as compiled. A script of another site
is named by its full address, as Chrome names it; muting (report.c
§ MUTED ERRORS) is about what the error event tells, and is unchanged. A
frame of the binding's own implementation (the Streams standard, prepared
with `JS_PrepareHostImplementation`) is laid out as a native frame: the
page sees no script of the browser's. Nothing the page wrote runs while
the block is taken or the text laid out: names are read as data
properties, and a frame whose name is no string has none.

| The error | What the block holds | `stack`, dialect `default` | libdom's readers |
|---|---|---|---|
| Made by `new Error()` in a page's script | Every frame from the caller of the constructor out to the task's first | As QuickJS writes it, each script named by its address | The first frame that names a place in a script; the frames under their compiled names |
| One the engine throws (`null.x`) | The frames where it was thrown, the throwing function first | The same | The same |
| Made with a `stack` of its own and no frames (a structured clone, which `postMessage` makes too), then thrown | Nothing until its first throw from script, then that throw's frames (libjs patch 0061); a later throw changes nothing, and one rejected and never thrown holds none | The original's text, untouched, as Chrome keeps it (the kit's `chrome-like/d5/chrome_r3_throw.txt`) | The first throw's place: the error event's `lineno` and `colno`, Chrome's for a clone thrown once; the record's frames from it |
| A SyntaxError at compile | A compile frame first (the file as compiled, the line and column of the fault), then the frames that asked for the compile (`eval`, `Function`) | `    at <address>:<line>:<col>` first; `fileName` is the address too | The compile frame's place, unless its file is one the engine or the binding names in angle brackets (JSON, `eval`'s source): that frame is passed over, as before |
| Made in `eval`'d code | Frames in the engine's `<input>`, then the caller's | `<input>` is no script's, so it stays as compiled | As before |
| Made in a script libdom runs itself | Its frames under its compiled name (`os64-streams`); a frame of a host implementation (the Streams script, prepared in a binding with the composed callback settings) is a kind of its own, `JS_ERROR_FRAME_HOST` (libjs patch 0062) | A Streams frame as a native one; another such script's name as compiled | The place passes over a host implementation's frames to the page's call, where Chrome places an error the browser's own code throws (the kit's `chrome-like/d5/chrome_r4_own_code.txt`); the frames of libdom's other scripts, and of the Streams script where it is not prepared, are still taken (DEBTS.md). The record keeps every frame, and yonder marks a throw in the Streams script by that name |
| From a script whose record could not be made (the binding's memory spent) | The name the binding fell back to: the page's, or the cross-site placeholder | The page's is the document's address; the placeholder has no address and stays as compiled | As before |
| Crossing a realm | Each frame's compiled name | Each frame's script named by its own realm's records; laid out in the dialect of the realm that made the error | Read against the reporting binding's records, as before (DEBTS.md) |

Under the `v8` dialect the same block is laid out in V8's form (CL.12): a
first line naming the error, V8's frame forms, at most
`Error.stackTraceLimit` frames, and a SyntaxError gains no `fileName`,
`lineNumber` or `columnNumber`, which V8's never has. The block holds
the frames the limit takes and on to the first frame of a script with a
place that is no host implementation's (CL.12), so the place the readers
take is the same under both dialects.

**What one error costs.** Under the default dialect, laying out a stack
takes three engine allocations: the block, sized by a first walk of the
frames; the buffer, claimed once with room for a typical line a frame; and
the string. Before the block it took 12 for a `new Error('x')` three
frames deep and 10 for a thrown error two frames deep, measured with a
host build of the engine that counts them, most of them the stack's
buffer grown a piece at a time. The address is a borrowed string, and a
function's name is written into the buffer straight from the engine's
string. CL.12's table has what a whole error costs in each dialect, and
what the `v8` dialect's layout does instead.

### CL.31 `Symbol.dispose` and `Symbol.asyncDispose` (every agent)

`Symbol` gains the two well-known symbols of explicit resource
management, as Chrome has them (the reference report's
`interfaces.Symbol.own` and `engine.wellKnown`): non-writable,
non-enumerable and non-configurable, described as `Symbol.dispose` and
`Symbol.asyncDispose`, and not in the registry (libjs patch 0056). The
rest of the proposal, which Chrome 159 also has (`DisposableStack`,
`AsyncDisposableStack` and `SuppressedError` in the reference report,
`using` and `await using` declarations and the iterators'
`[Symbol.dispose]` in the kit's `chrome-like/d5/using.html`), does not
come with them (DEBTS.md). A page that tests for the symbols and then
uses the rest meets a ReferenceError or a SyntaxError, as it would in a
browser without it.

**What it costs.** Two atoms and two properties a realm.

### CL.32 A function's `caller`, and its `arguments` as an accessor pair (every agent)

A sloppy function's `caller` is the function that called its innermost
active frame, as in V8 (libjs patch 0057; `Accessors::FunctionCaller`
and `FindCaller` in V8's `src/builtins/accessors.cc` are the reference,
and the kit's `chrome-like/d5/chrome_caller*.txt` hold what Chrome 159
answered):

| The function | Its `caller` |
|---|---|
| Not running | `null` |
| Called from a script's top level, or from `eval`'s | `null`; an `eval` between it and a function is passed over |
| Called by a sloppy function, a sloppy generator or a sloppy getter | that function |
| Called by a strict function or a class's method | `null` |
| Called by a built-in: an Array method (`[1].map(f)`, and `NodeList`'s and `DOMTokenList`'s `forEach`, which are Array's), `String.prototype.replace`, `String()`, a `Promise` executor, `Map.prototype.forEach`, a proxy's `ownKeys` trap under `Object.keys` | `null`, as in Chrome (the kit's `chrome-like/d5/chrome_caller_native.txt`). yonder also answers `null` under `Function.prototype.call` and `apply`, `Reflect.apply` and `construct`, and JSON's reviver, replacer and `toJSON`, which Chrome passes over (DEBTS.md) |
| Called by a method or an accessor of the platform's: a listener or `handleEvent` that `dispatchEvent` or `click()` runs, an event handler, an argument's `toString`, a tree walker's filter, `URLSearchParams`' `forEach`, a getter `structuredClone` reads | the function that called the native, as Chrome passes over Blink's natives: libdom makes a method and an accessor with `JS_NewCFunctionDataOwnRealm` (`d_method`, `d_accessor`), which links no frame of its own. A bound function between them is passed over too |
| Called by one of the platform's constructors: a dictionary's getter that `new CustomEvent('x', d)` reads, an argument's `toString` in `new URL(o)`, a stream's `start` | `null`, where Chrome passes the constructor over (DEBTS.md; the kit's `chrome-like/d5/chrome_caller_ctor.txt` beside `yonder_caller_ctor.txt`): an interface's constructor is an ordinary C function, whose frame ends the search, or the binding's own script. `Event`'s and `Image`'s are made as the methods are, and are passed over as in Chrome |
| Called by a function of another realm, or the binding's own implementation | `null` |
| Strict, an arrow, a method, a class, a generator, an async function, bound or built-in | a `TypeError` |

`Function.prototype` keeps both `caller` and `arguments` as accessor
pairs (libdom `classic.c`): the getters `get caller` and `get arguments`,
length 0, and setters `set caller` and `set arguments`, length 1, which
refuse what the getter refuses and change nothing for a sloppy function,
as Chrome's do. No function has `caller` or `arguments` as an own
property, as in Chrome. Under the `v8` error dialect a refusal is V8's
`TypeError: 'caller', 'callee', and 'arguments' properties may not be
accessed on strict mode functions or the arguments objects for calls to
them`; under the default it is libjs's own.

**What it costs.** A read walks the engine's frames from the newest to
the function's, then back to its caller; nothing is allocated.


### CL.33 RegExp's legacy statics (every agent)

`RegExp.$1` to `$9`, `input` (`$_`), `lastMatch` (`$&`), `lastParen`
(`$+`), `leftContext` (``$` ``) and `rightContext` (`$'`) read the last
successful match of the realm's regular expressions, as every browser
keeps them (libjs patch 0058, installed in every window's realm by
libdom). The kit's `chrome-like/d5/regexp.html` asks Chrome 159 22
questions about them (`chrome_regexp.txt` holds the answers), and yonder
answers each in the same words.

- **Per realm.** Each realm keeps its own last match, as V8 keeps one
  per native context. A match is recorded in the realm of the `exec`
  that ran it, whoever called it: another window's regular expression
  records in that window whichever window's `replace`, `match`, `test`
  or `split` asks it, since each of those calls the regular expression's
  own `exec`, and another window's `exec` called on this window's
  regular expression records there. A method that finds no callable
  `exec` matches by itself and records in its own realm, and so does a
  `String` method given a pattern as a string, which makes the regular
  expression in its own realm (the kit's
  `chrome-like/d5/chrome_regexp_realm.txt` and `chrome_r2_regexp.txt`,
  from an iframe, 44 cases). A realm that never installs them keeps
  nothing.
- **A failed match changes nothing**; `exec`, `test`, `replace`,
  `match`, `matchAll`, `split` and `search` each record their last
  success, a `u` pattern's places counted in UTF-16 code units.
- **A match the browser makes for itself records nothing**: a form
  control's `pattern`, tested by `checkValidity()`, `validity` or a
  submit, leaves the page's statics as the page's last match left them,
  as Chrome's does. libdom holds the statics around that match
  (`JS_HoldRegExpLegacy`) and gives the hold back whatever the match
  did. Intl's own matches record nothing either (a decimal string's
  grammar in `NumberFormat`'s `format`, an offset time zone, a
  currency's text): intl.js makes each through one helper, which its C
  half runs under the same hold, around that match alone, so a match
  the page makes during an Intl operation, in an argument's `toString`,
  is recorded (the kit's `chrome-like/d5/chrome_r3_intl.txt`, 21
  operations).
- **What Chrome does, where the proposal differs.** The TC39 proposal
  (legacy RegExp features) would have a subclass's match leave the
  statics empty and a getter refuse any receiver but `RegExp` itself.
  Neither Chrome 159 nor Firefox 161 does either, and yonder follows
  Chrome: a subclass records, and a getter answers whatever `this` it is
  called on.
- **The descriptors are V8's**: each an accessor pair, configurable and
  not enumerable, its getter named `get lastMatch` and the like. Only
  the setters of `input` and `$_` store (the value made a string); the
  others take an assignment and keep nothing, so a strict assignment
  does not throw.
  `RegExp`'s own keys are `length`, `name`, `prototype`, then the
  statics in V8's order, then `escape`.

**What it costs.** A successful match keeps the subject and the
capture's offsets (ten pairs and the last group's) in the realm; nothing
is allocated, and the strings are made when a static is read. Measured
on the DOM host, a window's install grows by about 9 KiB with it (9,472
bytes in the target engine, 7,840 in the sanitized one), the nineteen
statics' 38 accessor functions. That figure is inferred: it is the tip's
install less the one measured before this item, CL.13 and CL.14 adding
nothing measurable to it.

### CL.34 The census hears a page ask and list (diagnostics, every agent)

A diagnostic, off unless yonder's diagnostics are on. CL.29's census
heard what a page READ and did not find; pages find out what the platform
has by asking (`'x' in navigator`, `hasOwnProperty`) and by listing
(`Object.keys(window)`) at least as often, and the record heard neither.
It now hears both, and no answer a page gets changes.

- **A question that finds a name missing is a line of its own kind**:
  `MISSING asked-global x` or `MISSING asked-member Navigator.x`
  (`Navigator::x` for the constructor itself), beside the `global` and
  `member` lines, which stay a read's alone; so a name
  read twice and asked once is two lines, counting two and one. A record
  that merged the two could not say afterwards which names a page only
  asked about, and a comparison across the change would see its own new
  counts as the platform's (YONDER_DIAGNOSTICS.md). Heard:
  `in` and `Reflect.has` answering no, and an own-property question
  (`hasOwnProperty`, `Object.hasOwn`, `Object.getOwnPropertyDescriptor`,
  `Reflect.getOwnPropertyDescriptor`, `propertyIsEnumerable`) answering no
  for a name nothing on the chain has (`navigator.hasOwnProperty(
  'userAgent')` is no in Chrome too, and is no gap).
- **A listing is a fact, not a miss**: one plain line, `listed: Window 3,
  Navigator 1`, the objects listed for a page's script in the order first
  listed, each counted (YONDER_DIAGNOSTICS.md defines it). `Object.keys`,
  `values`, `entries`, `getOwnPropertyNames`, `getOwnPropertyDescriptors`,
  `Reflect.ownKeys`, `for-in`, a spread, `Object.assign` and
  `JSON.stringify` list; `getOwnPropertySymbols` does not.
- **A question is heard as a read is**, by the object asked or, for an
  instance of a watched interface, by that interface, in the census of the
  window that made it and only for a script of that window's origin
  (YONDER_DIAGNOSTICS.md says which objects). A page's `Proxy` over a
  watched object is the page's object, a chain a page's `Proxy` is on is
  not heard, and none of its traps runs for the census.
- **A script is asking.** A builtin runs in the window its method came
  from, so a frame's `parent.hasOwnProperty('x')` runs in the parent, and
  the parent's census hears it (libjs patch 0064: a window's objects are
  its own census's whoever asks); a builtin called with no script on the
  stack is not heard.

The engine hears both (libjs patch 0063, after 0052) where the page asks,
at the operator and the builtins, once the answer is in hand, behind the
global census's one test, so with diagnostics off each of those paths
costs one pointer test. It hears no question inside `JS_HasProperty`,
which also resolves the global variables a page makes, and no listing
libdom makes with `JS_GetOwnPropertyNames`. The asker's two edges (the
browser's own scripts in the page's window count as the page's; a builtin
a page hands a promise or a timer as its callback is not heard) are in
YONDER_DIAGNOSTICS.md. The engine tells a question to ask handlers of
its own (`JS_SetGlobalAskHandler`, `JS_SetMemberAskHandler`), never to
the miss handlers, and libdom passes it on through
`os64_dom_set_global_asked` and `os64_dom_set_member_asked`, naming a
watched object from the member census's table as it does a listed one
(`os64_dom_set_member_listed`). yonder keeps the listings' tally in a
fixed table in the record, so a listing of an object listed before
allocates nothing. Tests: the DOM host's `member-miss` part (every form
on window by each of its names, on an instance, a prototype and a
constructor, each answer asserted, each hearing marked a read, a question
or a listing, a question heard by nobody without an ask hook, and each
case that is not heard), its `frames-door` part (another window's
script reading, asking and listing a window and its objects, heard by
that window's hooks both ways; nothing of another origin; a navigated
frame's kept proxy and a removed frame), yonder's
diag case (the lines of both kinds, the counts, a made-up member left out
of either, the fact line as it grows), and `tools/test_js_prepare.py`
(0063's placement, and that a question never reaches the miss
handlers). The page to
look at is `/tests/pages/census-asks.html`.

### CL.35 SVG's interfaces, as names (every agent)

A browser's window has 97 interfaces whose names begin `SVG`: one for
each SVG element with an interface of its own (`SVGCircleElement`,
`SVGClipPathElement`, `SVGFEBlendElement`...), the abstract ones between
them and `SVGElement` (`SVGGraphicsElement`, `SVGGeometryElement`,
`SVGGradientElement`...), and the values their attributes hold
(`SVGLength`, `SVGAnimatedLength`, the lists, `SVGMatrix`, `SVGPoint`,
`SVGRect`, `SVGTransform`...). A page asks `typeof SVGSVGElement`, or
`el instanceof SVGCircleElement`, or reads a constant such as
`SVGLength.SVG_LENGTHTYPE_PX`. Each of the 97 is on window, behind the
Modern Web's switch as the other standard interfaces are, for every
agent, and an SVG element is made as its tag's interface however it came
to be (the parser, `createElementNS`, a clone, an import, `innerHTML`,
`DOMParser`'s document): `instanceof`, `constructor.name` and
`Object.prototype.toString` follow.

They are rows of libdom's general table of interfaces that are a name
and no more (`name_only.c`; LIBDOM.md § The name-only interfaces): a row
is a name, a parent and constants, and one loop makes, for each, the
interface (its parent, length 0, `new` refused as `Illegal constructor`
in the tree's one way, with the interface named under Chrome's error
dialect as CL.30 has it), the prototype (its parent's prototype, its
`constructor` and its `Symbol.toStringTag`), the constants on both, and
the window property, writable and configurable, not enumerable. The
value interfaces are their own roots, not `DOMPoint`, `DOMRect` or
`DOMMatrix` renamed, as in a browser. Which interface an element is made
as is a constant table of the 63 tag names with one, exact in case and
searched by bisection when the element's wrapper is made; every other
name in the SVG namespace, a wrong case included (`clippath` from
`createElementNS`), is `SVGElement`, as in a browser. HTML's parser
adjusts SVG tag names in HTML text, so `<clippath>` in a page is a
`clipPath` and an `SVGClipPathElement`.

**The table makes a name cheap; it does not make it true.** No member
is added: no attribute (`circle.cx` is still undefined), no method, not
the lists' `Symbol.iterator`. A name with nothing behind it is honest
because a page reaches an instance of a value interface only through
members that are not there, so it can learn nothing false from an
instance; and an element lacks the same members with its interface's
name as without it. A later family's rows must be able to say the same
before they are added. The members are DEBTS.md's SVG rows (Classic
browser scripting); the census below names them as pages ask for them.

What the names do change is a page's detection by name. A page that
picks its path by `'SVGFEColorMatrixElement' in window`, or by whether
an `animate` element prints as `[object SVGAnimateElement]`, is answered
as a browser answers it and takes the path it takes in a browser.
yonder's SVG renderer draws no filter, mask, marker or pattern and runs
no animation element (DEBTS.md's inline SVG rows say what it draws), so
on those paths such a page gets less than a browser draws, where the
name's absence sent it to its fallback. That is this arc's choice (§ 1:
what a script can see is a browser's); the features are DEBTS.md's.

The census (CL.29, CL.34) holds the new interfaces as it holds every
constructor on window: a read or a question on `SVGCircleElement.prototype`
is heard as `SVGCircleElement.cx`, and on the constructor as
`SVGCircleElement::cx`. An element's own read (`circle.cx`) is not heard,
as no element's is (CL.29): elements are not watched. With the frames'
switch on, a binding with an origin makes `EventTarget.prototype` an
exotic object, and the engine's field read hands a lookup whose chain
passes it over to it with the first object as the receiver; libjs patch
0064 takes that for the receiver's own miss, not a forward, so a read on
an element interface's prototype is heard with the switch on as with it
off, and so is a question (`'r' in SVGCircleElement.prototype`).

What it costs: every binding, a frame's too, makes 96 more interfaces
and prototypes. Measured with `tools/frames_cost.sh`'s bench (a page of
one paragraph, 300 bindings a run, the runs of both builds taking turns
on one CPU), a binding's creation took 2.9% longer and held 86 KB more,
4.2% of what the binding itself holds.

Not built with it: the members, of which the geometry ones came later
(MEMBERS.md, SVG_STROKES.md) and the rest are DEBTS.md rows: the SVG values
the element attributes hold (each one object for its element's life) and
SVG's animation elements' methods. Tests: the DOM host's `name-only` part,
which reads the capture `tools/svg_captures/svg_interfaces_headless159.txt`
(made by `svg_interfaces.html` beside it in Chrome for Testing 159) and
holds every SVG name on window to it both ways, with each one's parents,
length, flags, tag, `new` under the default dialect and under Chrome's,
and its constants on both objects, and every tag of the capture to the
interface it is made as; then the parser, `createElementNS`, a clone,
`innerHTML`, `DOMParser`, an import and an adoption, `isPointInFill`, an
HTML element and MathML unchanged, the switch off, and a frame's binding
with interfaces of its own. The `member-miss` part and yonder's diag case
hold the census's names, the `modern` part the table's names against
window, and `tools/test_dom_mutants.py --names` breaks each rule. The
page to look at is `/tests/pages/svg-interfaces.html`.

### CL.36 The census across a page's windows, and on instances (diagnostics, every agent)

A diagnostic, off unless yonder's diagnostics are on. CL.29 and CL.34's
census heard a window's own script on that window's objects. It heard
nothing when a script reached into another window of its page
(`frame.contentWindow`, `frames[0]`, `parent`, `top`), and nothing when a
name missed on an instance of a platform interface (a 2D context, a `URL`,
a `DOMPoint`), which pages feature-test as often as `navigator`. It now
hears both, and no answer a page gets changes.

- **A window's objects are its own census's.** The engine hands each
  hearing to the realm that made the object, whichever window's script
  reached it (libjs patch 0064), so `parent.navigator.x` is a line of the
  parent's census, and a read or a question through a window proxy is the
  window it shows now. Heard while the census is on in the script's
  window, the object's, and the one a builtin of another window runs in
  when it does the act (dom.h, `os64_dom_set_global_miss`), and only for a
  script of the window's own
  origin: a window of another origin refuses a read and a question, and
  its listing, or its `location`'s, gives only the names any origin may
  reach, so none of them is a line. A removed or navigated frame's
  objects are heard while libdom may still enter that window's provider,
  and its gate alone decides; a
  removal discards the frame's document and retires its realm, so what a
  page kept of it is heard for nothing.
- **An instance of a platform interface is heard as that interface**:
  `MISSING member CanvasRenderingContext2D.x`, named for the instance's
  immediate prototype, for a read or a question; its listing is not
  heard. Left out, each for a reason of its own: nodes and events (a page
  hangs its own names on them), style declarations (a missing CSS
  property is the style engine's gap, not a member's), instances of
  interfaces with named properties (a missing name there is a missing
  datum), and the language's own. A page's `Object.create` over a
  platform prototype is heard as an instance, since the engine sees only
  the immediate prototype; a page's subclass's instance is not.
- **`then` is no member line**, read or asked: the language asks it of
  every value a promise is resolved with, and an animation's `ready`
  resolves with the animation itself.

The engine's part is one bit in a JSObject's existing flags (its size is
asserted unchanged), set on a prototype by `JS_SetMemberInstancesHeard`;
`JS_IsLanguagePrototype` names the language's own prototypes; and
`JS_CensusChainLacks` is the chain test a window proxy's read and a
framed `location`'s forward ask before they tell a miss, which runs no
page code. With the frames' switch on, a binding with an origin makes
`EventTarget.prototype` and the window's prototypes exotic, and the field
read's walk resumed there is heard as the receiver's own miss (CL.35).
libdom keeps in each window's table only what its own realm made
(classic.c § THE MEMBER CENSUS, § THE INSTANCES); YONDER_DIAGNOSTICS.md
says what is counted and what is not.

The browser's own scripts make no instance line: a stream piped to its
end, a `Response` and a `Blob` read to their ends, and a live
`AudioContext` with a source run to its end leave the census empty.
`OfflineAudioContext` is not in this tree, so an offline render is not
among them.

What it costs, measured on the host (one script reading a missing name a
million times, `-O2`, no sanitizers, the census on): a plain object's
miss costs what it did, about 9 ns more than a hit; an instance's miss,
which was 10 to 16 ns more than a hit while the census did not watch it,
is about 140 ns more, as a watched object's has been (about 135 ns),
since each heard miss puts its line together and looks it up in the
record's table. A repeated miss allocates nothing (a page's first miss
of a name adds its line) and reads no clock.

Tests: `tools/test_js_prepare.py` (0064's placement and pins); the DOM
host's `member-miss` part (each kind of instance heard and left out, the
language's prototypes driven from every constructor on window with some
of each side pinned by name, `JSON.stringify`'s `toJSON` on an instance,
and the
browser's own scripts run to their ends), its `frames-door` part (each
form both ways between windows, instances in windows with an origin,
nothing of another origin, a cross-origin frame's `location` listed and
asked about, the census off in either window, a frame's script with its
census off and on calling the parent's builtins on the parent's objects
(and with none on the stack, as a promise's reaction) and reading a third
window through them, a navigated frame's kept
proxy, with the window's global-miss hook set and cleared, and a removed
frame), its `web-audio` part (a live
context and source with the census on); and yonder's diag cases (an
instance's lines, `then` read and asked, and with the frames' switch on a
page's timer reading its frame's window). The page to look at is
`/tests/pages/census-frames.html`, served by `tools/pages_serve.py` with
frames on.

### CL.37 The console runs what Chrome runs, and nothing else (every agent)

A console call is a place a page can count: every `toString`, getter
and trap it reaches is the page's own function. Chrome 159 with nothing
attached runs a fixed set of them, in a fixed order (V8's console and
its V8ValueStringBuilder; frames-f3 kit `chrome_f317_none.txt`, the probe
of 1,382 calls, and `chrome_f317r.txt`, the arguments, classes and
directives), and libjs's console runs that set and no other
(`runtime/console.inc`):

- **The Formatter** runs for `log`, `info`, `warn`, `error`, `debug`,
  `trace`, `group`, `groupCollapsed` and `assert`'s data, when the first
  argument is a string, and not for `dir`, `dirxml`, `table` or
  `timeLog`'s data. `%s` is `String(x)`, `%d` and `%i` `parseInt(x, 10)`,
  `%f` `parseFloat(x)`, a Symbol `NaN` for those three; every conversion
  runs before any text is made, and a throw leaves the call. `%o`, `%O`,
  `%c` and `%_` convert nothing; `%c`'s and `%_`'s argument runs its
  hooks and prints nothing. Every other letter is text.
- **Each argument's text**: a primitive as itself (a Symbol by
  `String()`, a BigInt with its `n`); a Proxy `[object Proxy]`, asking it
  nothing; a String, Number, Boolean, Symbol or BigInt object its
  primitive, running nothing; an Array its elements by [[Get]], joined
  with commas, null, undefined and a cycle back to an array being walked
  empty; an Error, function, RegExp or Date by ToString; a module
  namespace `[object Module]` and a cross-origin Window or Location
  `[object Object]`, asking them nothing; anything else by the
  language's `Object.prototype.toString`, whose one read is
  `@@toStringTag`.
- **Each argument is described by itself.** An argument that fails
  leaves no text, its separator stays, and the next argument is
  described. Inside one, a description that throws stops the walk (a
  ToString, or a tag read, after which the value's ToString still runs,
  as in Chrome); an element read that throws is skipped and the walk goes
  on, the argument failed, until the next text it would add (a string, a
  number, a Symbol or BigInt, a tag's or ToString's text), whose hooks
  run first; null, undefined, a Proxy and a cycle add none. An argument
  that would walk more than 10,000 array elements (each array charged its
  length as it is entered), or more than 33 arrays deep, fails the same
  way. A throw here is not seen.
- **What a script cannot catch leaves the call**: the engine's interrupt
  at the script limit, an exhausted memory limit, and a throw a native
  marked uncatchable, inside any hook. A stack overflow is an exception
  like any other: a hook that logs itself overflows, the innermost
  argument fails and each call returns, and under `%s` or a label the
  overflow leaves the call (kit `chrome_f317_overflow.txt`).
- **The line is written once**, whole, after every step has run, so a
  hook's own line comes out before it; a line holding nothing past its
  indent is not written, as Chrome writes none for empty text, and a
  group whose label is empty or failed still opens. What the line says
  is yonder's (DIVERGENCES.md § The console's text).

A worker's console is the same code in line mode. The engine's part is
libjs patch 0066: `JS_GetValueKind` tells the kinds apart by class,
running nothing, and the conversions are the engine's own builtins
(`String`, `parseInt`, `parseFloat`, the intrinsic
`Object.prototype.toString`), so a page that replaces the globals
changes nothing.

### CL.38 A count's or a timer's label is a DOMString (every agent)

`count`, `countReset`, `time`, `timeLog`, `timeEnd`, `profile`,
`profileEnd` and `timeStamp` take their label as WebIDL does: undefined
or absent is `default`, a Symbol is a TypeError, anything else is
ToString'd (an object's `@@toPrimitive` with the hint `string`), and a
throw leaves the call. Their other arguments are not read, except
`timeLog`'s data, which is text without the Formatter.

### CL.39 The console namespace, shaped as Chrome's (every agent)

`console` is an object whose prototype is an empty object over
`Object.prototype`, with an own `@@toStringTag` of `console`
(configurable, not writable or enumerable), so
`Object.prototype.toString.call(console)` is `[object console]`. Its
methods are in Chrome's order (`debug error info log warn dir dirxml
table trace group groupCollapsed groupEnd clear count countReset assert
profile profileEnd time timeLog timeEnd timeStamp`), `profile`,
`profileEnd` and `timeStamp` among them, which convert their label and
write nothing. `window.console` is writable and configurable and not
enumerable. `context`, `createTask` and `memory` are not there (DEBTS.md).

### CL.40 The uncaught report runs what Chrome's runs (every agent)

What libjs reports for a value thrown and not caught runs page code only
where Chrome's report does. An Error's head is `name: message`, each the
first property of that name on its prototype chain, taken only when it
is a data string: an accessor or another value there gives no text,
running nothing and asking nothing further up, and a Proxy on the chain
ends the walk, asking it nothing. No name found is no name: the head is
the message alone, the name alone when the message is empty, and nothing
past `Uncaught` when both are (kit `chrome_f317r.txt`).
`os64_js_error_head` is that walk, and libdom's report of an Error calls
it, as `print` does. A Proxy is `[object Proxy]` (Chrome writes
`#<Object>`), asking it nothing; a Symbol is its description; any other
value is ToString'd, and a throw there leaves the fixed text. The frames
are the engine's capture, as CL.30 says.

Tests: `tools/test_js_runtime_host.sh` (`console_quiet_cases`, each
kind's hooks counted against Chrome's row and its text; the limits; the
drops; the Formatter; the labels; the namespace; the Error's stack held
as data, as an accessor, deleted and not a string; one write a line; the
cap; the interrupt, the memory limit and the overflow;
`console_quiet_lines_cases`, a worker's line; `console_argument_cases`,
each argument by itself, the elements after a failed read, the wrappers
and the cap's UTF-8; `diagnostic_cases`, the uncaught report and its
heads; `tools/test_js_console_host.sh` runs these alone),
`tools/test_console_mutants.py` (each rule broken),
`tools/test_js_prepare.py` (0066), the DOM host's `surface` part (an
element, a NodeList and a collection by their tags) and its `report`
part (an Error's head through the shared walk). The page to look
at is `tools/pages/console-quiet.html`, in Chrome and in yonder: it says
how many calls it made (Chrome's 1,512), how many it lost and how many
ended otherwise than in Chrome, and two lines, "hooks run
that Chrome does not run: 0" and "hooks Chrome runs that did not run:
0". A label's text is the engine's ToString, so a DEBTS.md row shows
there, and the page lists those calls apart: a callable Proxy's text
reads one more trap than V8's.

### CL.41 A join meets an array it is joining as the empty string (every agent)

Each realm keeps the objects its joins are joining, as V8 does, and a
join that meets one of them again answers the empty string and reads
none of its elements, so a cyclic array's text ends (`[1, a]` holding
itself is `1,`) where it used to overflow the stack (frames-f3 kit
`chrome_f318_join.txt`, Chrome 159):

- **The set** is the realm of the join function called: an array joined
  by another frame's `Array.prototype.join` is in that frame's set, not
  its own realm's. `join`, `toLocaleString` and the typed arrays' two
  share it; `Array.prototype.toString` is in it through the `join` it
  calls.
- **Identity is the receiver object**: an array-like counts, and a Proxy
  is itself, not its target.
- **It is asked** after the receiver's length and the separator's
  conversion, before any element, so a separator or a length getter
  that joins the same object meets it unjoined.
- **Every way out of the join takes the receiver out**: a return, a
  throw, the interrupt, the memory limit and a native's uncatchable
  throw, so the next join of the same array reads it whole.
- **One implementation, in every realm**: `Array.prototype.toLocaleString`
  and the typed arrays' are the engine's whether Intl is installed or
  not. They hand each element's `toLocaleString` the locales and the
  options, two arguments whatever the caller passed, as ECMA-402 has it
  (`[1234.5].toLocaleString('en', {style: 'currency', currency: 'EUR'})`
  is `€1,234.50`, from an Array or a `Float64Array`), and under the `v8`
  dialect an element whose `toLocaleString` is no function throws in
  V8's words for a builtin's callee: its typeof, then a primitive's value (`number 5 is not
  a function`, `string "s" is not a function`, `object is not a
  function`) (the kit's `chrome_f318_tls.txt`).

How deep a nest of arrays without a cycle can join is the stack's, not
this rule's: Chrome 159 joins one 4,274 deep and throws V8's RangeError
at 4,275, words the `v8` dialect already matches (CL.11, "The stack runs
out"); yonder joins 718 deep on the page's 2 MiB engine budget, about
2.9 KB of C stack a level (the kit's `chrome_f318_depth.txt` and
`yonder_f318_depth.txt`). DEBTS.md books the difference, with what a
level costs and SCRIPT_STACK.md's options.

The engine's part is libjs patch 0067: each join in progress is a frame
on the join's own C stack, linked from its realm (`JSContext`), so
nothing is allocated, and `JS_FreeContext` asserts that a realm freed has
no join in progress. The join's function object holds a reference to its
realm for the whole call (`JS_NewCFunction3`), which is what makes that
an invariant: a frame removed or navigated in the middle of its own join
leaves its realm alive until the join has returned.

Tests: `tools/test_js_runtime_host.sh` (`join_cycle_cases`, once in
realms without Intl and once with it installed: the kit's probe in a
realm and a second realm beside Chrome's rows, what the elements are
handed and Intl's formatting of it, a join that returns or throws
followed by a join of the same object, and a join ended by the interrupt,
the memory limit and an uncatchable throw; the console cases' cyclic
label; `tools/test_js_join_host.sh` runs the join's cases alone), `tools/test_js_join_mutants.py`
(each rule broken), `tools/test_js_prepare.py` (0067), test262's
`Array/prototype/toLocaleString` directories (`tools/test262_host.sh`), the DOM host's
`frames-door` part (a frame's own join of its own array, the frame
removed, navigated or its realm retired by the host while the join runs,
the kit's `chrome_f318_ret.txt`) and its `worker` part (a cyclic join in
a worker). The page to look at is `tools/pages/console-quiet.html`, whose
cyclic labels now count as Chrome's.
