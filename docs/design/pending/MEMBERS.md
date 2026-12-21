# The members other browsers have and yonder lacks

The design state for building, for real, the DOM members and style names
that the experiment's hollow stand-ins proved pages look for. It settles
what the brief (the kit's `chrome-like/MEMBERS_BRIEF.md`) asks to settle
before code. No code is written until the architect has reviewed it.

Chris's rulings (2026-12-20) are the frame, and every section answers to
them:

1. A reflected content attribute and an event-handler property are built
   for real.
2. A simple method is built for real.
3. A style name yonder does not draw exists only as a member of the style
   object: it reads `""`, a set leaves it empty, nothing is stored or drawn,
   a sheet's declaration of it is dropped, and `CSS.supports` and
   `@supports` keep answering no. Groups A, B and C.
4. Group D (another spelling of a property yonder draws) becomes a real
   alias and answers yes.
5. Group E exists as a name only, checked against a capture.
6. The transition names are the transitions builders' and are left out
   here.
7. A member goes in only if it is in the HTML, DOM, CSSOM or another
   standard's IDL, or two engines ship it.

Two files beside this one carry the data, one row per member or name:

- `MEMBERS_SORT.tsv`: every accessor, constant and method of the
  experiment's lists (394 accessors and constants and 178 methods, the
  experiment's duplicates removed) with its kind, its content attribute
  and reflection rule, whether Firefox 161 has it, and the IDL file that
  defines it.
- `MEMBERS_STYLE.tsv`: the experiment's 441 style names with their group,
  their treatment here, the twin of an alias, and what Chrome 159 does with
  `initial` and `CSS.supports`.

## Where every claim comes from

Every statement below about another browser comes from a capture, never
from memory. The captures are in the kit's `members/` folder and were made
on 2026-12-20:

| Capture | What it is |
|---|---|
| `reports/chrome159.txt` | The kit's headless Chrome 159 on a 127.0.0.1 page (`pages/members.html` with `pages/probe.js`): 894 interfaces, each prototype's and constructor's members with their descriptors, a sweep of every getter, setter and function (what it does on the prototype and on a plain object, its source text, its own names), instances' own names and chains, window's handlers, every experiment member's presence, and what each experiment accessor reflects across a run of attribute values |
| `reports/chrome159-style.txt` | The same Chrome on the style object: for each of the 441 names, where it lives, its descriptor, what it reads, what setting `initial` and then the computed value does, `cssText` after, and `CSS.supports` |
| `reports/chrome159-calls.txt`, `reports/firefox161-calls.txt` | Both browsers on `pages/calls.html`: what each unavailable feature's member does when called on a page nobody has touched, and which spellings of a style name are own properties |
| `reports/firefox161.txt` | Firefox 161 headless on the same probe: 673 interfaces |
| `reports/yonder.txt` | yonder on the same probe, run in its headless WPT runner (an ASan build of this branch's base), split into pages small enough for the runner |
| `captures/table.tsv`, `captures/sort.tsv` | The join of those with the IDL index made from the pinned WPT checkout's `interfaces/*.idl` (`idl_index.py`) and the sort's judgments (`sort.py`) |

The tools that made and read them (`serve.py`, `probe.js`, `compare.py`,
`sort_table.py`, `sort.py`, `mk_tsv.py`) are beside the captures.

## The sort

Every member of the experiment's lists has exactly one kind.
`MEMBERS_SORT.tsv` names it for each row. The counts:

| Kind | Accessors | Methods | Total |
|---|---:|---:|---:|
| R: reflects a content attribute | 120 | | 120 |
| H: event-handler property | 108 | | 108 |
| T: transition handler, left to the transitions builders | 24 | | 24 |
| A: simple attribute (state the object already holds) | 43 | | 43 |
| K: constant | 4 | | 4 |
| M: simple method | | 53 | 53 |
| F: a member of a feature yonder lacks | 28 | 86 | 114 |
| N: not in a standard's IDL and not in two engines | 67 | 39 | 106 |
| **All** | **394** | **178** | **572** |

The brief's kinds are R, H, M, F and N. A and K are added because 47
accessors are neither a reflection nor a handler: an event's field, a
canvas text setting, a constant. They are as simple as M's methods and are
built with them. T is rule 6.

F splits by the architect's lean: **F:U** (17), a member that exists and
fails as its specification says an unavailable feature fails, and **F:O**
(97), a member left out until its feature is built, because its
specification gives no way to fail or because answering at all would
pretend.

The interfaces with the most members (the rest are in the TSV):

| Interface | Rows | R | H | T | A | K | M | F | N |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| Element | 95 | 46 | | | 1 | | 16 | 12 | 20 |
| Document | 88 | 6 | 33 | 8 | | | 3 | 17 | 21 |
| HTMLElement | 69 | 12 | 31 | 8 | | | 3 | 9 | 6 |
| SVGElement | 51 | 2 | 31 | 8 | 2 | | 2 | | 6 |
| SVGSVGElement | 25 | | | | 2 | | 6 | 17 | |
| HTMLImageElement | 16 | 13 | | | 2 | | 1 | | |
| ShadowRoot | 15 | | | | | | 7 | 1 | 7 |
| HTMLMediaElement | 13 | 2 | 2 | | 1 | | | 6 | 2 |
| HTMLCanvasElement | 12 | | | | | | 1 | 2 | 9 |
| CharacterData | 12 | | | | | | 6 | | 6 |
| HTMLIFrameElement | 10 | 6 | | | | | | 1 | 3 |
| HTMLBodyElement | 9 | | 9 | | | | | | |
| SVGTextContentElement | 9 | | | | | | | 9 | |
| CanvasRenderingContext2D | 8 | | | | 7 | | | 1 | |
| HTMLLinkElement, HTMLScriptElement | 8 each | 8 | | | | | | | |

### R: the reflections, by rule

Every R row's content attribute and rule is in the TSV's fifth column.
They fall under these rules; HTML § 2.6.1 is the reference for each, and
Chrome's R lines in the capture confirmed each on its rows:

| Rule | Rows | Members |
|---|---:|---|
| Nullable string (`DOMString?`: null when the attribute is absent) | 44 | `role` and the 43 ARIA string members (`ariaLabel`, `ariaLevel`, ... `ariaRowIndexText`) on Element |
| String | 28 | `accessKey`, `alt`, `useMap`, `align`, `border`, iframe's `scrolling`, `frameBorder`, `marginHeight`, `marginWidth`, link's `hreflang`, `imageSrcset`, `imageSizes`, `charset`, `rev`, `target`, script's `charset`, `event`, `htmlFor`, `integrity`, template's `shadowRootCustomElementRegistry` and `htmlFor`, `elementTiming`, SVG a's `download`, `ping`, `rel`, `hreflang`, `type` |
| Enumerated | 17 | `enterKeyHint`, `inputMode`, `virtualKeyboardPolicy`, `referrerPolicy` (img, script, SVG a), `decoding` (img, SVG image), `fetchPriority` (img, link, script), `loading` (img, media), `crossOrigin` (script, SVG image; nullable), template's `shadowRootMode` and `shadowRootSlotAssignment` |
| Boolean | 10 | `autofocus` (HTML and SVG), `isMap`, `webkitdirectory`, link's `disabled`, `disableRemotePlayback`, `disablePictureInPicture`, template's `shadowRootDelegatesFocus`, `shadowRootClonable`, `shadowRootSerializable` |
| Unsigned long | 4 | img's `hspace`, `vspace`; source's `width`, `height` |
| URL | 3 | `longDesc` (img, iframe), `lowsrc` |
| HTML's own steps over an attribute | 14 | `translate`, `draggable`, `spellcheck`, `autocapitalize`, `writingSuggestions`, `autocorrect`, `nonce` (HTML and SVG), script's `async`, and Document's `fgColor`, `linkColor`, `vlinkColor`, `alinkColor`, `bgColor` |

The last row is not a plain reflection. Each member has a short algorithm
of its own in HTML, which reads its attribute and sometimes an ancestor's,
and Chrome's R lines show those algorithms working: `translate` reads
`yes` and `no`; `draggable` reads true only for `"true"` on a div;
`spellcheck` reads false only for `"false"`; `autocapitalize` reads `""`
when absent, `"sentences"` for an invalid value and `"none"` for `off`;
`nonce` is an internal slot, so a set writes no attribute; a script made by
a script reads `async` true with no attribute (the force-async flag);
Document's colours are the body element's attributes. Each gets a function
of its own, called from its row.

Every enumerated and integer rule above already exists in libdom
(`DReflection`'s `K_ENUM`, `K_UNSIGNED` and the rest, internal.h). The one
missing is the nullable string: a new kind, `K_STRING_NULLABLE`, read as
null when absent and set to null by removing the attribute.

### H: the handler properties

108 rows, 46 names. 31 names are GlobalEventHandlers members HTML or
another standard names (`ondblclick`, `onwheel`, `oncontextmenu`,
`ondrag...`, `ondrop`, `oncopy`, `oncut`, `onpaste`, `onselect`,
`onselectstart`, `onselectionchange`, `ontoggle`, `onbeforetoggle`,
`onbeforeinput`, `onbeforematch`, `oncancel`, `onclose`, `oncommand`,
`oncuechange`, `onformdata`, `onscrollend`, `onsecuritypolicyviolation`,
`oncontextlost`, `oncontextrestored`, `oncontentvisibilityautostatechange`,
`onpointerrawupdate`), on HTMLElement, SVGElement and Document; two are
Pointer Lock's on Document; nine are WindowEventHandlers on the body
(`onafterprint`, `onbeforeprint`, `onbeforeunload`, `onpagehide`,
`onpageshow`, `onstorage`, `onunload`, `ongamepadconnected`,
`ongamepaddisconnected`); four are media's (`onencrypted`,
`onwaitingforkey`, `onenterpictureinpicture`, `onleavepictureinpicture`).

Window is an includer of the same mixins, so the same rows put these names
on window. Chrome's window has 118 `on...` properties that yonder's lacks;
110 of them are names in the sort (these handlers, the transition names
and the rule 7 names). Of the other eight, `onslotchange` is the
shadow-tree switch's and seven are window's alone: `onpagereveal` and `onpageswap` (HTML) go in; `ondevicemotion` and
`ondeviceorientation` (DeviceOrientation, a W3C specification) go in as
handlers no event ever reaches; `ondeviceorientationabsolute`,
`onappinstalled` and `onbeforeinstallprompt` are rule 7 candidates (N
below).

A handler property is built for real (rule 1): it holds a function, its
content attribute compiles into one, a script's `dispatchEvent` of that
type runs it, and the body's WindowEventHandlers reflect window's. Whether
yonder ever fires the event is another matter: most of these are events
yonder does not raise (it has no drag and drop, no printing, no clipboard
events). A handler for an event that never comes is the truth, not a
pretence: the page asked to hear an event and will hear it if it comes.

### A and K

The 43 simple attributes read state the object holds or can compute in one
step: AnimationEvent's and AnimationPlaybackEvent's fields, HashChangeEvent's,
PopStateEvent's and MediaQueryListEvent's (yonder holds these as own data
properties on each event, where the standards put prototype accessors; this
work moves them), MouseEvent's `offsetX`/`offsetY`/`movementX`/`movementY`/
`layerX`/`layerY`, WheelEvent's `wheelDelta`/`wheelDeltaX`/`wheelDeltaY`/
`momentum`, PointerEvent's `persistentDeviceId`, the seven canvas text
settings (`lang`, `fontKerning`, `fontStretch`, `fontVariantCaps`,
`letterSpacing`, `textRendering`, `wordSpacing`), img's `x` and `y`,
input's `list`, style's `disabled`, media's `sinkId` (`""`, the default
device), `currentCSSZoom` (1), SVG's `ownerSVGElement`, `viewportElement`,
`currentScale` and `zoomAndPan`, `Performance.interactionCount`,
`Navigator.globalPrivacyControl` (false: no preference expressed, which is
also what yonder sends), and `Screen.isExtended` (false: one screen).

The four constants are `CSSRule.MARGIN_RULE`, `COUNTER_STYLE_RULE`,
`FONT_FEATURE_VALUES_RULE` and `PerformanceNavigation.TYPE_RESERVED`, each
on the prototype and the constructor as yonder's other constants are.

A canvas text setting that yonder does not draw is the one place an A row
could pretend. Each of the seven stores and reads back its value as the
standard says, and the drawing of each is a DEBTS row the slice writes.

### M: the simple methods

A method is simple when it needs no new subsystem: it is answered from the
tree, the parser, or state yonder already keeps, in one function. The 53:

- `lookupNamespaceURI`, `lookupPrefix`, `isDefaultNamespace` (DOM's
  namespace walk over the tree).
- `webkitMatchesSelector` (DOM names it as `matches`' other name).
- `getHTML`, `setHTMLUnsafe` (Element and ShadowRoot), and the partial
  updates `beforeHTML`, `afterHTML`, `replaceWithHTML`, `appendHTML`,
  `prependHTML` and their `Unsafe` twins on Element, CharacterData and
  ShadowRoot: the fragment parser and the insertion steps
  `insertAdjacentHTML` already uses. The safe forms run the default
  sanitizer configuration; see the questions, since yonder has no
  sanitizer.
- `moveBefore` (Element, Document, DocumentFragment): DOM's move steps,
  with their refusals (Chrome and Firefox both throw HierarchyRequestError
  for a node of another root, `calls.html`).
- `HTMLElement`'s `blur`, `click`, `focus` and SVGElement's `blur` and
  `focus` exist on Element.prototype today. They stay there and nothing is
  built for them: they are counted as M because the experiment listed them,
  and their place is listed with the chain differences below.
- `checkVisibility`, `scrollIntoView` (layout state yonder has).
- `HTMLCanvasElement.toBlob` (libpng encodes, as `toDataURL` does).
- `decode` (HTMLImageElement, SVGImageElement): resolves when the image is
  decoded, rejects EncodingError when it cannot be (both browsers do so for
  an image with no source, `calls.html`).
- `getCoalescedEvents`, `getPredictedEvents` (an empty list, which both
  browsers answer for a constructed event).
- `Selection.getComposedRanges` (yonder's ranges).
- `ShadowRoot.getAnimations` (Web Animations' walk, scoped).
- `hasStorageAccess` and `requestStorageAccess`: yonder has no storage
  partitioning, so a top-level page has its storage and both answer as
  both browsers do for one (`calls.html`: resolved true, resolved).
- SVGSVGElement's `suspendRedraw` (returns 1), `unsuspendRedraw`,
  `unsuspendRedrawAll`, `forceRedraw`, `deselectAll` (SVG 2 makes them do
  nothing, and both browsers do exactly that), and `getElementById`.

### F:U: a feature yonder lacks, failing as its specification says

Each exists and fails the way its own specification says an unavailable
feature fails. What both browsers did on an untouched page is beside it.

| Member | yonder answers | Chrome 159 / Firefox 161 on an untouched page |
|---|---|---|
| `Document.execCommand` | false for every command (the editing specification's execCommand: false when the command is not supported) | false / false |
| `queryCommandSupported` | false for every command: yonder supports none | true for `bold` / true for `bold` |
| `queryCommandEnabled`, `queryCommandState`, `queryCommandIndeterm` | false | false / false |
| `queryCommandValue` | `""` | `"false"` / `""` |
| `Document.pointerLockElement` | null | null / null |
| `Element.requestPointerLock` | a promise rejected with NotAllowedError without user activation, as Chrome; with it, rejected NotSupportedError. Pointer Lock gives no step for a browser that cannot lock at all: NotSupportedError is the error it uses for a lock it cannot give as asked, and this is one place the specification gives no exact way | rejected NotAllowedError (no gesture) / rejected WrongDocumentError (the document had no focus) |
| `Document.exitPointerLock` | does nothing (nothing is locked) | nothing / nothing |
| `Document.pictureInPictureElement` | null | null / null |
| `HTMLVideoElement.requestPictureInPicture` | rejected NotSupportedError (the specification's first step when Picture-in-Picture is not enabled) | rejected InvalidStateError (no metadata yet) / the same |
| `Document.exitPictureInPicture` | rejected InvalidStateError (no element is in it) | rejected InvalidStateError / the same |
| `HTMLMediaElement.mediaKeys` | null | null / null |
| `HTMLMediaElement.setMediaKeys` | resolved for null; rejected NotSupportedError for a MediaKeys, which yonder cannot make | resolved for null / the same |
| `HTMLMediaElement.setSinkId` | resolved for `""` (the default device); rejected NotFoundError for any other id | `""` resolved, other rejected SecurityError / `""` resolved, other rejected NotFoundError |
| `HTMLInputElement.showPicker`, `HTMLSelectElement.showPicker` | throws NotAllowedError without user activation; with it, opens yonder's picker where the control has one and otherwise does nothing (HTML: "show the picker, if applicable"), so this row is F:U only in its refusal | NotAllowedError / NotAllowedError |

`queryCommandSupported` is the one row where yonder's honest answer
differs from both browsers: they edit, yonder does not. A page that asks
first and is told no keeps its own fallback, which is the point.

### F:O: left out until the feature is built

None of these is added. Each family's reason:

| Members | Why not now |
|---|---|
| `inert`, `popover`, `showPopover`, `hidePopover`, `togglePopover`, `popoverTargetElement`, `popoverTargetAction`, `command`, `commandForElement` | A page that finds these trusts the browser to lock, hide and light-dismiss content. A member with no behaviour would leave the locked page live and the hidden content showing. Chris's concern about protective features applies directly. They are a feature to build (the top layer, inertness), not a member to add |
| `contentEditable`, `isContentEditable`, `designMode`, `editContext`, `Selection.modify` | Editing. A page that finds them edits through them. `isContentEditable` and `designMode` could read honest values (false, `"off"`), but setting `contentEditable` must make the element editable, so the family waits for editing |
| The seven `aria...Element(s)` element reflections | Element reflection keeps references to elements in other trees; yonder has no accessibility tree to give them meaning, and the specification has no unavailable path. Their string twins (`aria-labelledby`'s ids) are reflected through the attributes |
| `evaluate`, `createExpression`, `createNSResolver` | XPath. Nothing in the specification fails: a page calls `evaluate` and uses its result. An XPath engine is its own arc |
| `caretPositionFromPoint`, `caretRangeFromPoint` | Hit testing to a text position, which yonder's layout does not answer |
| `getBBox`, `getCTM`, `getScreenCTM`, `getTotalLength`, `getPointAtLength`, `isPointInStroke`, `setStdDeviation`, `setOrientToAngle`, `setOrientToAuto`, the nine SVGTextContentElement methods, the seven SVGAnimationElement methods, SVGSVGElement's `createSVG...` factories, `checkEnclosure`, `checkIntersection`, `getEnclosureList`, `getIntersectionList`, `pauseAnimations`, `unpauseAnimations`, `animationsPaused`, `getCurrentTime`, `setCurrentTime` | SVG geometry, SVG text metrics, SMIL and the SVG value types (SVGMatrix, SVGPoint and the rest are name-only interfaces in yonder). Each returns numbers a page draws with; there is no failure to give. libsvg computes much of the geometry, so an "SVG geometry" arc could build the first group for real |
| `attachInternals` | Form-associated custom elements: ElementInternals does not exist |
| `computedStyleMap` | CSS Typed OM |
| `setHTML` (Element, ShadowRoot) | The safe form needs a sanitizer; see the questions |
| `captureStream` (canvas, media), `srcObject`, `transferControlToOffscreen`, `requestVideoFrameCallback`, `cancelVideoFrameCallback`, `addTextTrack` | Media capture, OffscreenCanvas, the video frame callback and text tracks: each returns an object of a feature that does not exist |
| `CanvasRenderingContext2D.filter` | It stores a filter the canvas would then not draw. Unlike the text settings, a filter can be how a page blurs something on purpose |
| `HTMLIFrameElement.csp` | Reflecting it tells the page the frame's policy is enforced. It is not, and a security policy must not be pretended |
| `activeViewTransition` (Document, Element), `Element.pseudo` | View transitions; CSSPseudoElement |
| ProcessingInstruction's seven attribute methods | A new DOM proposal yonder's tree cannot hold (attributes on a processing instruction) |
| `Document.ariaNotify`, `Element.ariaNotify` | No accessibility layer to notify |
| `Screen.onchange` | Screen is not an EventTarget in yonder (a chain difference below) |

### N: not in a standard and not in two engines (rule 7)

A member counts as in a standard when the pinned WPT checkout's IDL for
it comes from a WHATWG standard, a W3C working group's draft or a CSS
working group's draft (the IDL file's `Source:` line names which). An
incubation (WICG, Privacy CG, Immersive Web) or a `.tentative` IDL does
not count by itself; such a member goes in only if Firefox 161 also has
it. The 106 rows proposed to leave out:

| Members | Reason |
|---|---|
| The stream partial updates: `streamHTML`, `streamHTMLUnsafe`, `streamAppendHTML`, `streamPrependHTML`, `streamBeforeHTML`, `streamAfterHTML`, `streamReplaceWithHTML` and their `Unsafe` twins (Element, CharacterData, ShadowRoot; 26 rows) | In no IDL of the checkout, absent from Firefox |
| `onbeforecopy`, `onbeforecut`, `onbeforepaste`, `onsearch`, `onwebkitfullscreenchange`, `onwebkitfullscreenerror` (Document, Element), `onmousewheel` (Document, HTMLElement, SVGElement) | Chrome's own names; in no IDL; absent from Firefox |
| `onscrollsnapchange`, `onscrollsnapchanging` | Chrome's names; the CSS draft names these events `snapchanged` and `snapchanging` |
| `onfreeze`, `onresume` (Page Lifecycle), `oninstallresult` (Web Install), `onbeforexrselect` (WebXR DOM Overlays) | Incubations; absent from Firefox |
| `xmlEncoding`, `xmlVersion`, `xmlStandalone` | Removed from DOM; absent from Firefox |
| `webkitHidden`, `webkitVisibilityState` | Prefixed twins of `hidden` and `visibilityState` (which yonder has); absent from Firefox |
| `Window.TEMPORARY`, `Window.PERSISTENT` | The old file-system API's constants; in no IDL |
| `Selection.baseNode`, `baseOffset`, `extentNode`, `extentOffset` | In no IDL (Selection API names `anchorNode` and the rest, which yonder has) |
| `MouseEvent.fromElement`, `toElement` | In no IDL; absent from Firefox. WebKit has them; see the questions |
| `Element.scrollIntoViewIfNeeded` | In no IDL; absent from Firefox. WebKit has it; see the questions |
| `SVGGraphicsElement.nearestViewportElement`, `farthestViewportElement` | Removed in SVG 2 |
| `HTMLCanvasElement.content`, `onpaint`, `onelementgeometryupdate`, `requestPaint`, `captureElementImage`, `clearElementGeometry`, `getElementImageDefaultSize`, `getElementTransform`, `updateElementGeometry` | An experiment of Chrome's (HTML in canvas); in no IDL |
| `interestForElement` (a, area, button, SVG a) | Interest invokers: a `.tentative` IDL, absent from Firefox |
| `focusGroupStart` (HTMLElement, SVGElement) | In no IDL; absent from Firefox |
| `HTMLIFrameElement.allowPaymentRequest` | Removed from HTML |
| `HTMLIFrameElement.credentialless`, `privateToken`, `Document.hasPrivateToken`, `hasRedemptionRecord`, `hasUnpartitionedCookieAccess` | Incubations; absent from Firefox |
| `HTMLInputElement.incremental` | In no IDL |
| `createValueRange` (input, textarea), `Range.expand` | In no IDL |
| `webkitAudioDecodedByteCount`, `webkitVideoDecodedByteCount`, `webkitDecodedFrameCount`, `webkitDroppedFrameCount` | In no IDL (Media Playback Quality's `getVideoPlaybackQuality` is the standard's) |
| `HTMLTemplateElement.shadowRootReferenceTarget` | In no IDL of the checkout |
| `MessageEvent.userActivation`, `UIEvent.sourceCapabilities`, `AnimationEvent.pseudoTarget`, `UIEvent.pseudoTarget` | In no IDL, or an incubation; absent from Firefox |
| `ShadowRoot.getSelection` | In no IDL; absent from Firefox |
| `Element.ariaActionsElements` | In no IDL of the checkout |
| `EventTarget.when` | Observable, an incubation; absent from Firefox |
| (window only) `ondeviceorientationabsolute`, `onappinstalled`, `onbeforeinstallprompt` | Chrome's own or an incubation's; absent from Firefox |

## The shape, proved against Chrome 159

Every row here was read off `reports/chrome159.txt`; yonder's existing
members already have the same shape where nothing else is said.

| Question | Chrome 159 | This design |
|---|---|---|
| Which prototype | The interface's: a GlobalEventHandlers member on HTMLElement, SVGElement and Document (and window itself); an HTMLOrSVGElement member on HTMLElement and SVGElement; ARIAMixin's on Element | The interface's, except where yonder already places the whole family elsewhere (the list below): the new GlobalEventHandlers rows go where yonder's existing handlers are, on Element.prototype |
| Accessor descriptor | `{get, set, enumerable: true, configurable: true}`; no setter for a readonly attribute | `d_accessor`'s, the same |
| Getter and setter names and lengths | `get alt`/0 and `set alt`/1 | the same (`d_accessor`) |
| Method descriptor | `{value, writable, enumerable, configurable}`, all true; `name` and `length` as the IDL | `d_method`'s: name and length the same, **not enumerable** (an existing difference, listed below) |
| A wrong receiver (a plain object) | TypeError "Illegal invocation" from the getter, the setter and a method | TypeError, with libdom's message |
| The prototype as receiver | TypeError, as a plain object | the same |
| A receiver of another element kind | TypeError | TypeError: a row is brand-checked against its interface (below) |
| An instance's own properties | none (an element has no own property; a document has `location`, an event `isTrusted`) | none: every row is on a prototype |
| `Function.prototype.toString` of a getter | `function get alt() { [native code] }`, one line | `function get alt() {` newline `    [native code]` newline `}` (QuickJS's form; an existing difference) |
| A constant | `{value, enumerable: true}`, not writable or configurable, on the prototype and the constructor | the same |
| The constructor's `length` and a member's own names | `length`, `name` in that order, no `prototype` | the same |

### Where yonder's existing shape differs from Chrome's for all members

These are not fixed here (the brief's rule). Each is a later slice or a
DEBTS row; the capture test's expectation file names each one, so none
can change unnoticed:

1. **Methods are not enumerable.** `d_method` defines a method writable
   and configurable only; WebIDL and both browsers make it enumerable.
   485 methods of interfaces both have differ only in this.
2. **`Function.prototype.toString` is QuickJS's three-line form.** Chrome
   prints one line; Firefox prints three lines and omits `get `.
3. **The wrong-receiver message** is libdom's ("Expected a node from this
   binding cluster"), not "Illegal invocation". Both are TypeErrors.
4. **The Event constants are not enumerable** (`NONE`, `CAPTURING_PHASE`,
   `AT_TARGET`, `BUBBLING_PHASE`, on the prototype and the constructor),
   and **Event.prototype has no `Symbol.toStringTag`**.
5. **GlobalEventHandlers and some HTMLElement members live on
   Element.prototype**: 163 members of shared interfaces are on another
   level of the chain. The handlers, `offsetParent`/`offsetTop`/
   `offsetLeft`/`offsetWidth`/`offsetHeight`, `blur`, `focus` and `click`
   are on Element (Chrome: HTMLElement and SVGElement), Attr carries Node's
   members itself (26), and **the body's window-reflecting handlers**
   (`onblur`, `onerror`, `onfocus`, `onload`, `onresize`, `onscroll`) are
   Element's ordinary ones, so `document.body.onload = f` does not set
   window's.
6. **`Document.location` is on the prototype, not an unforgeable own
   property of each document, and its setter takes no receiver**:
   `Object.getOwnPropertyDescriptor(Document.prototype, 'location').set.call({}, x)`
   navigates the page. Found while probing (the probe had to skip that
   call). This one is a brand-check hole and is the one I would fix
   first, in its own slice.
7. **[LegacyLenientThis] is not honoured**: Document's
   `onreadystatechange`, `onmouseenter` and `onmouseleave` answer undefined
   to a wrong receiver in Chrome and throw in yonder.
8. **A promise attribute throws instead of rejecting** on a wrong receiver
   (Animation's `finished` and `ready`).
9. **Setters that Chrome has and yonder lacks**: `Element.outerHTML`
   (a real setter in DOM Parsing), `Animation.timeline`, Document's
   `fullscreen`, `fullscreenEnabled` and `fullscreenElement`
   ([LegacyLenientSetter]), `StyleSheet.disabled`. **Setters yonder has
   and Chrome lacks**: `HTMLSelectElement.type`, `HTMLTextAreaElement.type`
   (readonly in HTML).
10. **The mixin reflections' brand check is "an element"**, not the
    interface (mixin.c's `hidden`, `lang`, `dir`, `tabIndex` and the rest
    accept any element), where elements.c's rows check the kind exactly.
11. **Event fields are own data properties of each event** (AnimationEvent,
    HashChangeEvent, PopStateEvent, MediaQueryListEvent, ...), where the
    standards put prototype accessors. The A rows move the experiment's
    ones; the rest are the same difference.
12. **Chains**: Screen is not an EventTarget; Chrome 159 has NodeRange
    between AbstractRange and Range and puts CSSConditionRule and
    CSSGroupingRule above the rules that inherit them;
    `IntersectionObserverEntry.length` is 1 in yonder and 0 in Chrome.
13. **The style object's names**: yonder puts its drawn names on
    CSSStyleDeclaration.prototype as accessors in three spellings
    (Firefox's shape, on its CSSStyleProperties). Chrome makes every name
    an own data property of the declaration, `{value: "", writable,
    enumerable, configurable}`, in all three spellings, listing only the
    camel-case one (`calls.html`'s SP lines).

## One table, not four hundred functions

libdom already reflects through tables (`DReflection` rows in elements.c,
controls.c, frames.c, media.c, video.c, shadow.c, read by
`d_reflection_get` and `d_reflection_set`). This work adds rows, one new
reflection kind and two small tables, in one new file,
`userland/libdom/members.c`, so the new members are in one place and the
existing tables are not reshuffled.

### What a row holds

```c
typedef struct {
    const char *name;   /* the property */
    uint8_t where;      /* the D_PROTO_* whose prototype holds it, and the
                         * interface a receiver must implement */
    uint8_t svg;        /* an SVG element interface's tag row
                         * (svg_geometry.c), or D_MEMBER_ANY */
    uint8_t form;       /* M_REFLECT, M_HANDLER, M_STATE, M_CONST, M_METHOD */
    uint8_t length;     /* a method's length */
    uint16_t detail;    /* the form's own index: a DReflection row, a
                         * handler type, a state member, a constant, a
                         * method's magic */
    uint8_t gate;       /* the switch it waits on: none, Modern Web,
                         * shadow trees */
} DMember;
```

- **M_REFLECT** points at a `DReflection` row (the existing struct and
  kinds, plus `K_STRING_NULLABLE`). The 14 rows with HTML's own steps use
  a `K_STEPS` kind whose `number` names the step function.
- **M_HANDLER** points at a handler type (below).
- **M_STATE** and **M_METHOD** point at a magic number in a switch, one
  per family file (the event fields in event.c and webanimation.c, the
  canvas settings in the canvas file, the namespace walk in node.c, and so
  on), so each member's behaviour lives beside what it reads.
- **M_CONST** points at a value.

The brand check is the interface's: the receiver must be a node of this
binding cluster whose kind is `where` or inherits it (a walk up
`d_proto_parent`, at most four steps), and, for `svg`, an SVG element with
that tag. That is WebIDL's "implements", and it is what makes a getter
taken off HTMLImageElement.prototype throw on a div, as Chrome's does.

### How the installer walks it

`d_members_install(dom, ctx)` runs once per binding, from
`install_binding` beside `d_elements_install`, so every realm gets every
row: the page's, a frame's (`os64_dom_create_in_realm`,
`os64_dom_create_child`) and a second window's (`window.open`). For each
row whose gate is open it defines one accessor (`d_accessor`, with a
setter unless the form or the reflection is readonly) or one method
(`d_method`) on `dom->prototypes[where]`, or on the SVG interface's
prototype; a constant goes on the prototype and the constructor. The
handler rows for window go on the global, and the body's WindowEventHandlers
rows read and write window's slots, as the existing nine do. Nothing else
runs at start-up: no per-node state, no per-document state.

### Handler types beyond the mask

A handler today is an event kind in `kinds[]` (event.c), counted in
`listen_counts` and given a bit in the public `os64_dom_handler_mask_t`
(128 bits), which `os64_dom_listens` and yonder's scripts read to know
which events a page listens for. 74 kinds are used; the transition-names
builder appends eight. The 46 new names here, and window's four, would
pass 128.

Most of them need no bit: the host never asks whether a page listens for
`onstorage` or `onbeforeprint`, because it never raises them. So the new
names are a second range, **uncounted handler types**: a table of type
names with the content attribute each answers to, a handler slot per
target keyed by type string (as `slot_find` already keys slots), activated
from a content attribute through `handler_kind`'s lookup extended to this
table, and invoked by dispatch as any listener is. They have no
`D_EVENT_*` number and no mask bit. The day the host needs to know whether
a page listens for one (yonder starts raising `dblclick`, say), that type
moves to the counted range, which is a row moved and a bit spent. Neither
range renumbers the other, so this work and the transition names can land
in either order.

### What it costs

Measured with `tools/frames_cost.sh` (`--start` on a page of one
paragraph, `START_NEED=1`, 100 or 200 pages, `taskset -c 10`), on the host,
on a machine shared with two other builders (load average 27 throughout,
every fenced CPU busy). Bytes held are exact and repeatable; times are not
(each mode varied by 40% between runs), so the time below is the minimum
of six runs and is a direction, not a number.

| Build and mode | Held after start | Binding, min of 6 |
|---|---:|---:|
| This branch's base (`opus/frame-window-kept`) | 2,749,659 B | 9.9 ms |
| The experiment, every stand-in | 3,488,371 B | 12.3 ms |
| The experiment without its member, method and style stand-ins | 2,918,195 B | 9.2 ms |
| The experiment with nothing of its own | 2,749,667 B | |

The experiment's stand-ins are hollow, but each is the same object a real
member is (an accessor pair or a method made per realm), so they price the
install: **its 400 accessor rows held 194,392 B (486 B a row), its 178
methods 56,976 B (320 B a method), and its 441 style names in three
spellings 333,072 B.**

This design installs about 290 accessor pairs (120 reflections, 43 simple
attributes, 4 constants, and about 120 handler pairs once each handler
name is placed on Element.prototype, Document.prototype, window and the
body) and 53 methods: **about 157 KB a realm, 5.7% of the base's held
bytes**, a little over the 5% line the SVG-names slice used. The style
names cost nothing per realm (next section), which is where the
experiment's largest cost was.

After start-up, a member nobody reads costs nothing: it is a property on a
prototype, it adds no field to a node, a wrapper or a document, and a
reflection reads its attribute only when called. A handler slot exists
only once a handler is set.

If the architect wants the 5% line held, the lever is a libjs patch that
makes a native accessor's functions on first touch (QuickJS already makes
some built-in properties lazily, `JS_PROP_AUTOINIT`, but only for values).
Each slice measures held bytes and binding time before and after, on a
quiet machine, and reports both; I lean to building without the patch and
deciding on the measured number.

## The style object

### How undrawn names are held

The 390 undrawn names (groups A, B, C and E, and the eight group D names
that are no alias; `MEMBERS_STYLE.tsv`'s `undrawn` rows) are **not
accessors**. They are answered by the style object's exotic methods
(`d_style_exotic`, style.c), which already answer its indices:

- `get_own_property` for a name in the list, in any of its three
  spellings (camel case, `Webkit...` for a `-webkit-` name, dashed),
  answers a data property `{value: "", writable, enumerable, configurable}`.
  That is Chrome's own shape for these names (`calls.html`: own data,
  `ecw`, all three spellings).
- `define_own_property` (a set, or `defineProperty` with a value) converts
  the value to a string as a set would and keeps nothing, answering true:
  rule 3's "a set leaves it empty".
- `get_own_property_names` lists the camel-case spelling of each, after
  the indices, as Chrome lists its camel names and not the others.
- `delete_property` answers true and changes nothing.

The list is one static table, sorted by dashed name: `{name, group}`. A
spelling is turned into the dashed name (the same conversion style.c makes
for its accessors) in a stack buffer, then found by binary search; an
index, or a name whose length is outside the table's, is answered before
any search. There are no atoms and no allocation: the cost is per realm
zero, and per lookup a conversion and about nine comparisons on a style
object's own-property question, which the exotic methods are asked today
on every property read of a style object. Slice 1 measures a script that
reads and writes drawn style names in a loop before and after; the
fast rejections keep a drawn name's path to a length check.

Everything else about these names already holds, because libgarb does not
know them: `setProperty` and `cssText` drop them, `getPropertyValue`
answers `""`, a sheet's declaration of one is dropped by the parser, and
`CSS.supports` and `@supports` answer no. A computed declaration is a
class of its own (view.c) whose prototype inherits the style prototype and
which has no exotic methods today; it gains the same `get_own_property`
lookup, so an undrawn name reads `""` there too, and a set is refused as
its other names' sets are, since the computed declaration is read-only.

Each name's group names its debt in DEBTS.md, one row per group, written
in slice 1:

| Group | Names | The debt |
|---|---:|---|
| A: protects or hides | 18 | Each is a protective feature to build before a page can rely on it. `-webkit-text-security`, `content-visibility`, `contain`, `interactivity` and `backface-visibility` were the five to build first in the group's note to Chris |
| B: changes what the person can do | 89 | Anchor positioning, scroll snap, scroll-driven animations, overscroll, containers and the rest |
| C: changes how a page looks | 240 | Each drawn property the page asked for and did not get |
| E: names that are not element properties | 35 | None for the 25 that Chrome also keeps empty (descriptors of `@font-face`, `@counter-style`, `@property` and the like). Chrome stores a value for ten (`app-region`, `-webkit-app-region`, `overlay`, `page-margin-safety`, `page-orientation`, `size`, `speak`, `-webkit-font-smoothing`, `-webkit-text-decorations-in-effect`, `window-drag`) and answers yes; here they read `""` and answer no like group C |
| D without an alias | 8 | `grid` and `grid-template` (shorthands libgarb does not read), `-webkit-background-size` (libgarb refuses it as an alias: one length means both sizes), `-webkit-border-horizontal-spacing`, `-webkit-border-vertical-spacing`, `-webkit-transform-origin-x`, `-y`, `-z` (halves of properties, which Chrome keeps as longhands of their own) |

The eleven transition names (`transition`, its five longhands and the
five `-webkit-transition` spellings) are not in the list: the transitions
builders make them real (rule 6). The four `view-transition-...` names are
group C and are in it.

### Group D: aliases

Of group D's 48 names, 34 are aliases of a property libgarb reads
(Chrome's `cssText` after setting one names the twin; `MEMBERS_STYLE.tsv`
names each twin): `grid-column-gap` and `grid-row-gap` (`column-gap`,
`row-gap`), `-webkit-column-gap`, `-webkit-opacity`, and the `-webkit-`
logical names (`-webkit-margin-start` is `margin-inline-start`,
`-webkit-border-after-color` is `border-block-end-color`,
`-webkit-logical-width` is `inline-size`, and so on). They become rows of
libgarb's `kAliases` and answer yes (rule 4). Thirty of them name a
flow-relative property, which is itself a `kLogical` row; `unalias` follows
the alias and then the logical row, once each, so `-webkit-margin-start`
reaches `margin-left` in yonder's one writing mode.

Six more are flow-relative longhands Chrome keeps as properties of their
own, not aliases: `border-start-start-radius`, `border-start-end-radius`,
`border-end-start-radius`, `border-end-end-radius`, `overflow-block` and
`overflow-inline`. They map to a physical property in yonder's one writing
mode exactly as `kLogical`'s rows do (`border-top-left-radius` and the
rest, `overflow-y`, `overflow-x`), so I propose them as `kLogical` rows,
which answer yes. If the architect would rather keep rule 4 to aliases
only, they join the undrawn list instead.

The remaining eight are in the undrawn list above.

### How a name leaves the list, and the test that it does

When libgarb learns a name (a `kProps`, `kAliases`, `kLogical` or
shorthand row), the name must leave the undrawn list in the same change.
A host test enforces it, in the DOM host suite's style part:

- For every name in the undrawn list, `garb_prop_known(name, len, false)`
  is false. A name that is in both fails the test, naming the name.
- For every alias and flow-relative row of group D, `garb_prop_known` is
  true, `CSS.supports(name, value)` answers yes for a value its twin takes,
  and a value set through the alias reads back through the twin and the
  alias.
- For every undrawn name, in all three spellings, on an inline style and a
  rule's style: the descriptor is own data `""`, a set leaves `""`,
  `cssText` does not change, `getPropertyValue` is `""`, `CSS.supports` is
  false, and a sheet declaring it leaves no trace in the rule's `cssText`.
- The transition names are in neither the undrawn list nor the alias rows
  (so the transitions builders' change and this one cannot both claim
  one).

## Frames and windows

Every member is installed by `install_binding`, which every realm goes
through. The proof is two cases added to existing host fixtures:

- `tools/test_dom_own_realm.inc`: for every row of the table (the test
  walks the table itself, so a row added later is covered), the member
  exists on the frame's prototype, is the frame's own function (not the
  parent's), and, called by the parent through the frame's window on a
  frame element, returns and throws in the frame's realm. A reflection set
  through the frame's prototype writes the frame's element's attribute.
- `tools/test_dom_window_open.inc`: the same presence check on a second
  window, and one call per form.
- The style list is checked in a frame's realm in the same case: an
  undrawn name on a frame element's style reads `""`.

## Proof

- **A capture test.** `tools/members/chrome159.tsv` holds, for every row
  of the sort that goes in, the shape Chrome 159 had (interface, form,
  descriptor, getter and setter names and lengths, and for a reflection
  the attribute a set writes). The DOM host suite runs the probe's checks
  in yonder's binding and compares. `tools/members/differences.txt` lists
  every known difference with its reason: the thirteen above, the F:O and
  N rows, the T rows until the transitions builders land. A difference not
  listed fails; a listed difference that no longer differs also fails, so
  the list cannot go stale.
- **Reflection rules tested per kind, not per member.** One host case per
  `DReflection` kind and per step function, run over every row of that
  kind, using WPT's `reflection.js` values (the same run of strings,
  numbers, null and objects the WPT pages use). The nullable string kind
  gets its own case.
- **WPT.** The runner's `html/dom/reflection-*.html` pages already run,
  with thousands of passing lines; each slice adds the lines that newly
  pass (`accessKey`, `autofocus`, img's, link's, script's, iframe's and
  source's members) to `tools/wpt/expected/html/dom.txt`'s `[passing]`
  section. `aria-attribute-reflection.html` and
  `aria-attribute-reflection.tentative.html` (which tests
  `ariaColIndexText`, `ariaDescription` and `ariaRowIndexText`, all in the
  sort) move from `[excluded]` to running, with their lines under
  `[required]`; `aria-attribute-reflection-enumerated.tentative.html` is
  read in slice 2 and moves only if what it tests is in the sort; the
  element-reflection pages stay excluded (F:O).
- **The handlers.** One host case per handler range: a property holds a
  function and coerces a non-object to null, a content attribute compiles,
  `dispatchEvent` of the type runs it, the body's WindowEventHandlers
  members are window's, and the counted range's mask is unchanged by the
  uncounted names.
- **The unavailable features.** One case per F:U row, asserting exactly
  the answer in the table above.
- **Mutants** are written with each slice's code (the brand check, the
  nullable kind, each step function, the exotic's set and list, the
  in-both test) and not run until the architect says.

## Slices

Each slice is buildable, testable and reviewable alone, in the brief's
order.

1. **Style names.** The undrawn list on the style object's exotic methods,
   the 34 aliases and 6 flow-relative rows in libgarb, the in-both test,
   the style part of the capture test, the DEBTS rows by group.
   Proof: the style host cases, `garb_prop_known` checks, a frame's style,
   WPT's CSSOM pages unchanged or better.
2. **Reflections.** `members.c` with the table and its installer, the
   brand check, `K_STRING_NULLABLE`, the 106 plain reflections and the 14
   step functions. Proof: the capture test's R rows, the per-kind cases,
   new WPT reflection lines and the ARIA page under `[required]`, the
   frame and second-window cases, the cost measured.
3. **Handlers.** The uncounted handler-type range, the 46 names on their
   includers and window's four, content attributes, the body's
   WindowEventHandlers reflecting window. Proof: the handler cases, the
   capture test's H rows, window's handler list against Chrome's.
4. **Simple attributes, constants and methods.** The 43 A rows (the event
   fields moved to prototype accessors), the 4 constants, the 53 methods.
   Proof: the capture test's A, K and M rows, one host case per method
   family, WPT's DOM and HTML pages for them.
5. **Unavailable features.** The 17 F:U rows, each failing as its table
   row says. Proof: one case each, both browsers' captured answers beside
   them in the test's comments.

The F:O and N lists are not slices: they go to the architect now, and
anything moved out of them becomes a row in a slice.

## Questions for the architect, each with my lean

1. **Rule 7's line.** Is a W3C working group's draft a
   "standard's IDL" for rule 7, and an incubation (WICG and the like) not?
   *Lean: yes, as the N table applies it.*
2. **WebKit's members.** `scrollIntoViewIfNeeded` and `MouseEvent`'s
   `fromElement`/`toElement` are in Chrome and, I believe, Safari, which
   would make two engines; no Safari runs here to capture. *Lean: leave
   them out until a capture shows it.*
3. **The protective F:O members** (`inert`, the popover family,
   `contentEditable`, `CanvasRenderingContext2D.filter`, `iframe.csp`).
   *Lean: out until built, for the reason Chris gave about blurring;
   `inert` and the popover family as the first feature arc after this
   one.*
4. **The safe HTML methods** (`appendHTML` and the rest without
   `Unsafe`, and `setHTML`). They run the HTML Sanitizer's default
   configuration, which yonder lacks. *Lean: the `Unsafe` forms are M; the
   safe partial updates are F:O with `setHTML` until a sanitizer exists,
   since a "safe" method that does not sanitize is the worst kind of
   pretence. The sort currently files them as M; this question moves 10
   rows if the lean is taken.*
5. **The style names' listing.** Own-names lists the 390 camel spellings
   (Chrome's behaviour), so `for...in` and `Object.keys` over a style
   object gain them. *Lean: list them; a script that copies a style by
   enumeration copies `""` for each, which is harmless.*
6. **The six flow-relative D names** as `kLogical` rows answering yes, or
   in the undrawn list. *Lean: `kLogical`; it is the same mapping libgarb
   already makes for 34 names.*
7. **Group A under rule 3.** The protective names (`-webkit-text-security`
   above all) now exist as members, so a page testing
   `'webkitTextSecurity' in style` is told yes while `CSS.supports` says
   no. Chris ruled that this puts the onus on the page; his earlier ask was
   to see these names before agreeing, and the group A table is the list
   to show him. *Lean: as ruled, and the five build-first names become the
   first style features to draw.*
8. **The cost.** About 5.7% held bytes a realm against the 5% line.
   *Lean: build, measure each slice on a quiet machine, and write the lazy
   accessor patch only if the measured number asks for it.*
9. **`Document.location`'s unchecked setter** (difference 6). *Lean: fix
   it first, alone, before slice 1; it is a brand-check hole, not a missing
   member.*
10. **`HTMLImageElement.loading`.** HTML's default is `eager`; Chrome 159
    reads `auto` with no attribute. The pinned WPT checkout's reflection
    data lists `loading` for audio and video (default `eager`) and not for
    img. *Lean: HTML's (`eager`), the media elements' default in WPT's
    data too.*
11. **The canvas text settings** (A) store values yonder does not draw.
    *Lean: build them as the standard says, with a DEBTS row for each
    setting's drawing; none of them hides
    anything.*
