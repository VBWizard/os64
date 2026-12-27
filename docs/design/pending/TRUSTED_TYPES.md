# Trusted Types in yonder

Trusted Types lets a page say that its dangerous sinks (innerHTML, eval, a
script's src and the rest) accept only values a policy of its own has made,
and lets its server require that with a Content-Security-Policy. This
document is the design. It is built as the web's feature, to Chrome 159's
behaviour, and names no site.

## 1. The documentation, and what finished means

### 1.1 What the feature is held to

1. **The W3C Trusted Types specification**, the Editor's Draft
   (https://w3c.github.io/trusted-types/dist/spec/), read at its draft of
   18 November 2026. It defines:
   - the values: TrustedHTML, TrustedScript and TrustedScriptURL (§ 2.2),
     and TrustedHTMLParserOptions (§ 2.2.4);
   - the factory and policies: TrustedTypePolicyFactory, TrustedTypePolicy
     and TrustedTypePolicyOptions (§ 2.3), with `createParserOptions` exposed
     on Window only;
   - the algorithms a sink runs, "Get Trusted Type compliant string" and the
     default policy (§ 3, § 4.1);
   - the integrations with HTML, DOM and ECMAScript: the sinks, the
     attribute set, and HostGetCodeForEval with the string-compilation check.
2. **Content Security Policy's two directives**, defined by that
   specification over CSP Level 3 (https://w3c.github.io/webappsec-csp/):
   - **`require-trusted-types-for`** (§ 4.2.1): `'script'` makes every
     script sink take only trusted values;
   - **`trusted-types`** (§ 4.2.2): which policy names may be made, with
     `*`, `'allow-duplicates'` and `'none'`, and the name grammar
     `1*(ALPHA / DIGIT / "-" / "#" / "=" / "_" / "/" / "@" / "." / "%")`.

   CSP Level 3 supplies what the two directives stand on: how a header is
   split into policies and directives, enforce against report-only, a policy
   delivered by `<meta http-equiv>`, inheritance by local documents, and
   SecurityPolicyViolationEvent.
3. **WPT's `trusted-types` directory**, at the commit `tools/wpt_fetch.sh`
   pins, a699fb16767be39ba3e61a8e8b6bef60383f08ee. Counted from that
   commit's tree (GitHub's tree listing of `trusted-types/`, recursive), it
   holds 345 files, of which 234 are tests by WPT's file naming (20 of them
   `.https.`, 9 `.tentative.`), with 46 `.headers` files that send the
   policies the tests need. That is a count of files; the count TT-1
   reports is the harness's (§ 1.2).

**Where Chrome 159 and the specification differ, yonder matches Chrome.**
Each difference is a row of § 1.3, and each row names the capture that shows
it.

### 1.2 What finished means

The feature is finished when all of these hold, and not before:

- **(a) WPT.** The `trusted-types` directory runs in yonder's harness
  (`tools/test_yonder_wpt_host.sh trusted-types`). Its passes are listed in
  `tools/wpt/expected/trusted-types.txt`, and every test that does not pass
  is named there with its reason.
- **(b) Chrome's capture.** Every row of the Chrome 159 capture
  (`tools/tt_captures/`, § 2) is a case that yonder's answer is held to.
- **(c) A page a person can try.** `tools/pages/trusted-types.html`
  (`/tests/pages/trusted-types.html` on the image) shows its steps on the
  page, in a person's words: make a policy and use its value; assign a
  plain string under an enforcing response and see it refused; see the
  violation the refusal raised.

**Two slices, stacked** (§ 4). TT-1 is the API with nothing enforced; TT-2
is enforcement, built on TT-1's branch. TT-1's pull request is based on
the integration branch and TT-2's on TT-1's branch, so each shows only its
own diff. Each gets its own Codex rounds.
Neither merges into the integration branch until both are clean, and then
they merge together, so the feature never ships half-made.

**The debt between them.** TT-1 adds the DEBTS row "Trusted Types: the API
is present and nothing is enforced". TT-2 deletes it. The row exists only on
TT-1's branch.

**What TT-1 reports.** TT-1 brings the WPT directory into the fetch list and
reports two numbers: the directory's test count as the harness counts it,
and how many pass on TT-1's first day. The tests that pass then are the ones
that need no enforcement. Both are taken the same way, so anyone can take
them again:

1. `tools/wpt_fetch.sh`, which checks out the pin above into `.vendor/wpt`.
2. `tools/test_yonder_wpt_host.sh trusted-types --update`, which runs the
   pages the checkout's `MANIFEST.json` lists for the directory and rewrites
   the `[passing]` section of `tools/wpt/expected/trusted-types.txt`.
3. The pages are the ones the manifest lists, which is more than 234 files:
   one `.any.js` file is one page per global it names. The tests are the
   subtests the run printed. The day-one passes are the lines of `[passing]`.
4. `python3 -I tools/wpt/tt_policy_split.py .vendor/wpt <the run's
   output>` splits the tests and the passes into the pages that send a
   policy and the rest (below).

A later run without `--update` holds the branch to that file.

**What the harness can and cannot serve.** So that day one's number is
neither flattered nor starved, every page of the directory is run and none
is left out of the count:

- A `.https.` page is loaded from `https://wpt.test/`, as WPT's runner
  loads one, so it runs as a secure context. Trusted Types is not a
  secure-context feature, so these pages run like the others.
- A `.headers` sidecar answers a script's requests with its headers. A
  page's own document reads only `Last-Modified` from it. On TT-1 a page
  whose sidecar sends a policy therefore runs without it, which is what
  TT-1 is: nothing enforced. TT-2 delivers the page's
  `Content-Security-Policy` and `Content-Security-Policy-Report-Only`
  sidecar headers with the document, where its policy reader finds them.
- A request that only a WPT handler could answer (a `.py` file, a
  `pipe=header(...)` query) is answered as a network error, as the harness
  answers it for every directory. A test that needs one fails, and its
  line in the expectation file names that reason.
- Day one's report gives two numbers for the passes: those on pages whose
  sidecar or `<meta>` sends a policy, and the rest. A pass on a page with
  a policy, while nothing is enforced, is a pass TT-2 must keep for the
  right reason, so it is counted where it can be seen. The expectation
  file's header says so: only the passes on pages with no policy are
  TT-1's claim, and TT-2 takes the pages with a policy again from nothing.

### 1.3 Where Chrome 159 and the specification differ

| # | What Chrome does | What the specification says | Capture |
|---|---|---|---|
| D1 | `trustedTypes.getTypeMapping(ns?)` exists: a new object on every call with no argument or "", null for any other namespace | not defined | `chrome_type_mapping.json`; `shape` and `api` rows |
| D2 | `Function(...)` whose every argument is a TrustedScript is refused under `require-trusted-types-for` (EvalError): Chrome checks the source it assembled. Firefox 161 accepts it | to be read against the specification's string-compilation check in TT-2's design; TT-2 matches Chrome either way | `req` rows, sink `Function`; `firefox_secure.txt` |
| D3 | A default policy that CHANGES its input is refused for eval and Function (EvalError), even under Report-Only | to be read in TT-2's design | `chrome_extra_secure.txt` |
| D4 | A `javascript:` URL in a frame does not run under enforcement, even with the parent's default policy: it runs in the child document, whose factory has none. Firefox ran it through the parent's default policy | to be read in TT-2's design | `req` rows, sink `iframe.src javascript:` |
| D5 | The 364 event-handler attributes Chrome knows are the attributes `getAttributeType` answers TrustedScript for | the specification asks the element's event-handler content attributes | `chrome_type_mapping.json` |
| D6 | A SecurityPolicyViolationEvent a script constructs has `bubbles` true, `cancelable` false and `composed` true, whatever its init says. A plain `new Event` in the same run obeys its init | EventInit's members, false unless given | `chrome_hand_realms.txt`, section `spve` |
| D6a | Its `lineNumber` and `columnNumber` are signed 32-bit numbers: -1 reads back as -1, 2147483648 as -2147483648 | `unsigned long` both (CSP3) | `chrome_hand_realms.txt`, section `spve` |
| D7 | `Function`, and the generator, async and async-generator constructors, read each TrustedScript argument's text from its slot: a replaced `TrustedScript.prototype.toString` is never called. Other arguments go through ToString, left to right | ECMA-262's CreateDynamicFunction converts each argument with ToString, as this document reads it; to be confirmed against the text in TT-2's design | `chrome_hand_realms.txt`, sections `tostring` and `order` |

The specification has TrustedHTMLParserOptions and `createParserOptions`
(Window only), as Chrome does; Firefox 161 does not. They are not a
difference.

TT-2's design reads D2, D3 and D4 against the specification's text and
fills in the middle column.

## 2. The capture

Chrome 159 headless, through the DevTools protocol, with Firefox 161 beside
it, ran our own probe in five realms: a window, a same-origin frame, a
sandboxed frame (an opaque origin), a srcdoc frame and a dedicated worker.
The probe runs in 14 modes, each one a policy a server of ours sends. The
server is on 127.0.0.1, and its not-secure twin uses `a.test`. The files go
into `tools/tt_captures/` beside a README:

- `tt_serve.py`: the server. `GET /<mode>/<file>` sends the policy that its
  `MODES` table names, on every answer, or writes it into a meta element for
  the `meta_*` modes;
- `tt_page.html` and `tt_probe.js`: the page and its five realms; the probe
  writes the sections `shape`, `api`, `types`, `sink` and `violation`;
- `tt_cap.sh`: Chrome's run;
- `tt_table.py`: condenses a capture to one line per sink;
- `chrome159_tt.txt`: the capture itself, one row a line,
  `mode|realm|section|key|detail|value`. The secure and not-secure runs are
  the same row for row (apart from how often a timer fired, and the source
  lines in events), so only the secure run is kept. Trusted Types is not a
  secure-context feature;
- `chrome_type_mapping.json`: Chrome's whole `getTypeMapping()`, from which
  the type table is generated, written by the one-off page
  `tt_hand_mapping.html`; `tt_hand_parseroptions.html` and
  `tt_hand_clone.html` are the one-off pages for createParserOptions with
  its option given and for cloning; `tt_hand_strings.html`,
  `tt_hand_lookups.html`, `tt_hand_arguments.html` and
  `tt_hand_options.html` for strings taken whole, the type lookups' names,
  what a policy hands its callback, and parser options at the methods that
  take them. `chrome_hand_pages.txt` holds what they answered;
- `tt_hand_realms.html` (with the frame it loads, `tt_hand_empty.html`,
  and the worker it starts, `tt_hand_w.js`) and `chrome_hand_realms.txt`: a
  hand page and its capture in modes `none` and `req`, for what the probe
  does not reach:
  values and eval across realms, the `trustedTypes` descriptor and its
  listing, a replaced `toString` at each kind of sink, the order in which
  `Function` converts its arguments, and SecurityPolicyViolationEvent's
  constructor beside a plain Event as the control.

TT-1 brings the `none` rows (1,782; the capture has no policy there), the
rows every mode shares for the API, and the hand capture. TT-2 brings every
other mode's rows. That way each branch commits the rows it is held to.

`tools/tt_captures/README` says how each file was taken and what it shows,
section by section. The parts that decide the design follow.

- **The names.** A window has TrustedHTML, TrustedScript, TrustedScriptURL,
  TrustedTypePolicy, TrustedTypePolicyFactory, TrustedHTMLParserOptions,
  SecurityPolicyViolationEvent and `trustedTypes`. A worker has the same
  set without TrustedHTMLParserOptions, and its policies have no
  `createParserOptions`.
  - `trustedTypes` is an accessor `get trustedTypes` with no setter,
    enumerable and configurable. In a window it is the global's own
    property, absent from Window.prototype; `Object.keys(window)` and
    for-in both list it. In a worker it is WorkerGlobalScope.prototype's,
    absent from the global and from DedicatedWorkerGlobalScope.prototype,
    so for-in lists it and `Object.keys(self)` does not.
  - It answers the same object on every read. Its getter called on another
    window answers that window's factory.
  - No interface can be constructed but SecurityPolicyViolationEvent.
    `new SecurityPolicyViolationEvent(type)` makes one with every member
    "" or 0 and `disposition` "enforce"; a `disposition` outside its enum
    throws TypeError; `bubbles`, `cancelable` and `composed` are true,
    false and true whatever the init says (D6).
- **Realms.** A trusted value is accepted across the realms of one agent:
  `isScript` in window B is true for a value made in frame A (though
  `instanceof B.TrustedScript` is false), and B's sinks take A's values.
  eval evaluates in the eval function's own realm: `A.eval(v)` called from
  B runs in A, whoever made v.
- **The API with no policy.**
  - Policies, values, `isX`, the empty values, `getAttributeType` and
    `getPropertyType` answer as the specification says.
  - A second policy named "default" throws.
  - A createPolicy that throws while reading its options does not take the
    name.
  - Values do not clone: postMessage and structuredClone throw
    DataCloneError.
- **Sinks with no policy.**
  - Every sink accepts a string and every trusted value, used as its text.
  - No default policy is ever called (0 calls in mode `none`, against 32 in
    the window in `req`).
  - No violation fires.
  - What is not plain stringification: **eval(TrustedScript) evaluates its
    text** (HostGetCodeForEval), while eval of any other object returns it
    unevaluated.
  - **Every sink reads a trusted value's text from the value itself.**
    With `TrustedScript.prototype.toString` and
    `TrustedHTML.prototype.toString` replaced, eval, Function, a string
    timer, script.text and innerHTML all use the value's own text; only
    `String(v)` sees the replacement.
  - `Function` and its generator, async and async-generator kin convert
    their arguments left to right: a trusted value gives its text with no
    call, any other object's toString runs in argument order, and a
    toString that throws ends the conversion there (D7).
- **Under `require-trusted-types-for 'script'`.**
  - Each sink takes one kind of value. A string or a value of the wrong
    kind goes to the default policy, and with no default policy it is
    refused. The refusal is a TypeError, or an EvalError for eval and
    Function.
  - The default policy is called as `(input, typeName, sinkName)`.
  - A script given its text by a text node does not run.
  - Report-Only refuses nothing, but it calls the default policy and uses
    its result.
  - A meta policy enforces the document and its local frames, but not a
    worker, which takes its policy from its own response.
- **`trusted-types`.**
  - A name not listed throws `Policy "x" disallowed.`.
  - A repeat throws unless the list has `'allow-duplicates'`.
  - `*` allows any name of the grammar.
  - `'none'` and an empty list allow nothing.
  - Under two enforced policies, a name must pass each of them.
- **The violation event** fires at the document, or at a worker's global,
  with these fields:
  - `violatedDirective` and `effectiveDirective`;
  - `blockedURI`: `trusted-types-sink` or `trusted-types-policy`;
  - `sample`: the sink name, `|`, then the first 40 characters of the value,
    or the policy name for a refused name;
  - `disposition`, `statusCode`, the script position, `documentURI` and
    `originalPolicy`.

## 3. The design

### 3.1 One helper at every sink

At every sink in libdom, the binding entry converts its value through one
helper, `d_trusted_text(ctx, value, kind, sink)`:

- a trusted value of the sink's own kind gives its kept text, read from the
  value's slot, never through its toString;
- anything else goes through the conversion that runs there today.

In TT-1 that is all the helper does. In TT-2 the enforcement check goes
inside the same helper, so no sink is touched twice.

libdom's two conversion helpers, `d_string` and `d_string_text`, do not
know which sink called them, so the check cannot live inside them. It lives
at each binding entry, before its conversion, or at one shared entry where
one exists.

The sinks, against libdom. Kind is H (TrustedHTML), S (TrustedScript) or U
(TrustedScriptURL); the sink name is the one Chrome gives the default
policy, from the capture. An entry written `a`, then `b` is a binding entry
that hands its value to a shared function.

| # | sink | kind, Chrome's sink name | libdom entry, today's conversion | TT-1 | TT-2 check site |
|---|---|---|---|---|---|
| 1 | Element.innerHTML | H, `Element innerHTML` | `node.c` property, then `d_content_set` (`d_string`, then parse) | `d_trusted_text` H, in `d_content_set` for innerHTML only: it also serves textContent, nodeValue, data and script.text | the same place, by member |
| 2 | Element.outerHTML set | H, `Element outerHTML` | `node.c` property, then `content.c` `outer_html_set` | `d_trusted_text` H, null being "" before it is asked | the same place |
| 3 | insertAdjacentHTML | H, `Element insertAdjacentHTML` | `mixin.c` `insert_adjacent`, `d_string` | `d_trusted_text` H | the entry |
| 4 | ShadowRoot.innerHTML | H, `ShadowRoot innerHTML` | `shadow.c` `shadow_member`, then `d_content_set` | as row 1 | as row 1 |
| 5 | the HTMLUnsafe methods libdom has: set, append and prepend on Element and ShadowRoot; before, after and replaceWith on Element and CharacterData | H, `Element setHTMLUnsafe`, `ShadowRoot appendHTMLUnsafe` and so on; `Node beforeHTMLUnsafe`, `Node afterHTMLUnsafe` and `Node replaceWithHTMLUnsafe`, an Element's too | `members.c` `member`, then `d_html_member` | `d_trusted_string` H, by the verb | the same place |
| 6 | Document.parseHTMLUnsafe | H, `Document parseHTMLUnsafe` | `implementation.c` `parse_html_unsafe`, `d_string` | `d_trusted_text` H | the entry |
| 7 | DOMParser.parseFromString | H, `DOMParser parseFromString` | `implementation.c` `parse_from_string`, `d_string` | `d_trusted_text` H | the entry (whether Chrome checks before judging the type is a capture owed) |
| 8 | Range.createContextualFragment | H, `Range createContextualFragment` | `range.c` `range_member`, `d_string` | `d_trusted_text` H | the entry |
| 9 | document.write, writeln | H, `Document write` | `window.c` `window_member`, then one of three writers (a live document's, a made document's, a retired window's) | `d_trusted_text` H, per argument, in each writer: `window.c` `document_write` (a live document's), `implementation.c` `d_made_write` (a made document's), and `window_member`'s retired path | once, on the joined text, where the writers share it |
| 10 | execCommand('insertHTML') | H, `Document execCommand` | absent: libdom has no execCommand | nothing | its entry, the day it is built |
| 11 | iframe.srcdoc | H, `HTMLIFrameElement srcdoc` | `frames.c` `frame_member`, then `d_reflection_set` (`d_string`), which serves every string reflection | `d_trusted_text` H, at `frame_member`'s srcdoc row | the same row; never in `d_reflection_set` |
| 12 | setAttribute, setAttributeNS, toggleAttribute, setAttributeNode, Attr.value, for an attribute the type table names | the type table's kind; `Element onclick`, `HTMLIFrameElement srcdoc`, `HTMLScriptElement src`, and so on | `node.c` attribute; `attr.c` `set_attribute_ns`; `set_attribute_node`, which also serves NamedNodeMap's setNamedItem and setNamedItemNS; `attr_member`, then `attr_value_set`, for Attr.value, nodeValue and textContent; all store through `attr.c` `door` | `d_trusted_attribute_text`: a trusted value of any kind gives its kept text, whatever the attribute, since the value is `(TrustedType or DOMString)` (Chrome 159: `chrome_hand_pages.txt`, `strings|`); anything else today's conversion | one function every entry calls before its conversion. setAttributeNode and an attached Attr.value pass the Attr's string, which is why Chrome refuses a TrustedScript there |
| 13 | script.text | S, `HTMLScriptElement text` | `elements.c` `element_member` (`JS_ToString`), then `d_content_set` | `d_trusted_text` S, at the entry | the entry |
| 14 | script.textContent | S, `HTMLScriptElement textContent` | `node.c` property, then `d_content_set`; an Attr's, `attr.c` | `d_trusted_text` S in `node.c`'s setter and `attr.c`'s: the member takes a TrustedScript on any node, and is a sink on a script alone (`chrome_hand_pages.txt`, `members`) | the same place, for a script |
| 15 | script.innerText | S, `HTMLScriptElement innerText` | `mixin.c` `rendered_text_accessor`, then `content.c` `rendered_set` | `d_trusted_text` S, on any HTML element; outerText takes a string and is no sink (`members`) | the entry, for a script |
| 15a | append, prepend, replaceChildren, before, after, replaceWith | none; the member's type is `(Node or DOMString or TrustedScript)` | `mixin.c` `args_of`, `d_string` | `d_trusted_string` S, with no sink named: a TrustedScript is its kept text whatever the node (`members`) | TT-2's capture; the text it leaves in a script is row 16's |
| 16 | a script's text at prepare | S, `HTMLScriptElement text` | libdom-inserted: `window.c` `d_script_connected`; yonder's: `scripts.c` `inline_source` and `yonder_scripts_connected` | nothing: the text slot is TT-2's | each script element keeps a text slot that the Script sinks above write; at prepare, child text that differs from the slot asks the default policy, and with no answer the script does not run. A parser-inserted script is trusted |
| 17 | script.src | U, `HTMLScriptElement src` | `mixin.c` `reflect`, the script-src row (shared with a and link href); the attribute through row 12 | `d_trusted_text` U, at that row | the same row |
| 18 | SVG script href | U, `SVGScriptElement href` | SVGScriptElement exists as a name with no members, and libdom runs only HTML scripts | the attribute through row 12 | the attribute through row 12; the member when it is built |
| 19 | embed.src, object.data | U, `HTMLEmbedElement src`, `HTMLObjectElement data` | `frames.c` `embedded_member`, then `d_reflection_set` | `d_trusted_text` U, at those rows | the same rows |
| 20 | object.codeBase | U | absent | the attribute through row 12 | the attribute through row 12 |
| 21 | an event handler attribute's compile | S | `event.c` `d_handler_attribute_set`, compiled at first use by `slot_compile_body` through the Function constructor | nothing: the value was converted at its set (row 12) | at the set, as Chrome does: a refused set stores nothing. The compile is not checked again, so it passes TT-2's engine check exempt |
| 22 | eval, indirect eval | S, `eval` | **the engine's**: `JS_EvalObject`, which returns a non-string unevaluated | the 0071 callback reads the slot (§ 3.4) | TT-2's engine check, before compiling |
| 23 | Function, and the generator, async and async-generator constructors | S, `Function` | **the engine's**: `js_function_constructor`, which converts each argument with ToString into one source | the 0071 callback reads each trusted argument's slot, left to right (§ 3.4, D7) | TT-2's engine check, on the assembled source |
| 24 | setTimeout, setInterval with a string | S, `Window setTimeout`, `Window setInterval`, `WorkerGlobalScope setTimeout`, `WorkerGlobalScope setInterval` | **libdom's**: `timer.c` `timer_set`, `d_string`; the kept text is compiled when it fires | `d_trusted_text` S, at the entry (Chrome's timer reads the slot: the hand capture's `tostring` section) | the entry; the default policy's result is what is kept |
| 25 | new Worker | U, `Worker constructor` | `worker.c` `worker_constructor`, `d_string_text` | `d_trusted_text` U | the entry |
| 26 | importScripts | U, `WorkerGlobalScope importScripts` | `worker.c` `import_scripts`, then `d_url_parse` (shared with fetch and XHR) | `d_trusted_text` U, per argument | the entry, per argument |
| 27 | SharedWorker, ServiceWorker | U | absent | nothing | their entries, the day they are built |
| 28 | a `javascript:` URL | S | `scripts.c` `yonder_scripts_address`, for an anchor or area followed on the top page; a frame's `javascript:` src and `window.open` run nothing | nothing: an address is a string | `yonder_scripts_address`, before decoding, with the target document's own factory and default policy (D4) |
| 29 | Element.setHTML, the stream*HTMLUnsafe methods, XSLT | — | absent | nothing | their entries, the day they are built |

- A sink libdom does not have needs no check. Each gets its check the day it
  is built, and that is a line in its design.
- Rows 1 and 12 depend on the type table (§ 3.2).
- Row 12's entries that reach the attribute store include NamedNodeMap's
  setNamedItem and setNamedItemNS and an attached Attr's nodeValue and
  textContent. Whether Chrome treats each as a sink is a capture owed
  (§ 4); TT-2's design gives each its answer.
- Row 28 changes with a frame's `javascript:` src: once a `javascript:`
  URL's string result counts in a frame, a frame is a second place one
  runs. Whichever of that change and TT-2 lands second updates row 28 and
  D4's case.

### 3.2 One type table

`getAttributeType`, `getPropertyType` and `getTypeMapping` answer from one
table generated from `chrome_type_mapping.json`, and TT-2's attribute check
reads the same table. So the answer a script reads and the check yonder
makes cannot disagree. A test fails if the table and the capture disagree,
as `tools/test_family_tables.py` does for the families: `tools/test_tt_types.py`
holds `tt_types.inc`, which `tools/gen_tt_types.py` writes.

The table is Chrome's constant, taken whole: it holds all 364 event-handler
attributes Chrome knows (D5), including handlers for events yonder never
fires. Nobody trims it to what yonder supports. A page reads the same answer
from `getAttributeType` as it does in Chrome, and under enforcement the
same attribute sets are refused, whether or not the event can ever fire.

**The names a lookup takes** (`tt_hand_lookups.html`). Each is compared
whole, as a span of any length and any bytes: no name is refused for its
length. A row for one element or one name cannot equal a longer name, and
the rows for every element never look at the element's name.

| argument | folded | a name in no row, of any length | with a NUL in it |
|---|---|---|---|
| the element's name | ASCII | the `*` rows (innerHTML, outerHTML) and the handler attributes still answer; an element's own rows do not | as any name in no row |
| getAttributeType's attribute | ASCII, in any element namespace | null, `on` in front or not | null |
| getPropertyType's property | no | null | null |
| the element's namespace (null, undefined and "" are HTML's) | no | an element's own rows and the handler attributes: null; the `*` rows still answer | the same |
| the attribute's namespace (null, undefined and "" are none) | no | null; XLink's answers for SVG script's href | null |
| getTypeMapping's namespace | no | null | null |

**What a policy hands its callback** (`tt_hand_arguments.html`).

| method | the callback's first argument | the rest | `this` | the callback's answer |
|---|---|---|---|---|
| createHTML, createScript, createScriptURL | the first argument by ToString; none given is a TypeError | every other argument as it was given, in order, unconverted, an undefined one counted | undefined | null and undefined give "", anything else by ToString |
| createParserOptions | a new dictionary holding `runScripts`, true or false, whatever was given; none given is one argument | the same | undefined | as SetHTMLUnsafeOptions: null, undefined or an object; a string or a number is a TypeError |

One difference is named in the replay: Chrome's error for a Symbol answer
names the callback and the method both. The answer's `runScripts`, read
once, is what the options object made of it holds, and all that a member of
the HTMLUnsafe family reads of it (`tt_html_runscripts.html`, section
policy): the input's, or a property put on the object later, is not.

**Who takes parser options** (`tt_hand_options.html`; for another realm's
object, `tt_hand_realms.html`). Each takes (SetHTMLUnsafeOptions or
TrustedHTMLParserOptions). An object a policy made is known by its brand,
whatever its prototype and whichever realm made it, and none of its
properties is read; a Proxy of one, an object made from the prototype and
any other object are dictionaries, whose `runScripts` and `sanitizer` are
read, in that order (parseHTMLUnsafe reads `sanitizer` alone).

| method | in libdom |
|---|---|
| setHTMLUnsafe, appendHTMLUnsafe, prependHTMLUnsafe: Element, ShadowRoot | `d_html_member`, by `d_html_options` |
| beforeHTMLUnsafe, afterHTMLUnsafe, replaceWithHTMLUnsafe: Element, CharacterData | the same |
| Document.parseHTMLUnsafe | `parse_html_unsafe`, by `d_html_options` |
| streamHTMLUnsafe and the stream form of each partial | absent |
| a policy's createParserOptions, given and answered | not the union: a trusted options object is a dictionary there, its members read, as in Chrome |

### 3.3 Lazy from birth

The seven interface names, in a window, and the worker's six are host
autoinits (libjs patch 0070, LIBDOM.md § The families). The first touch of
any one of them makes the family: every interface of it. The family is one
row of `families.c`'s table.

`trustedTypes` keeps Chrome's descriptor, which an autoinit cannot give: it
is an accessor, and an autoinit is a data property until it is touched. So:

- The getter, `get trustedTypes`, is a plain accessor made with the global:
  the window's own property, enumerable and configurable, with no setter;
  in a worker, WorkerGlobalScope.prototype's. Making it costs one function
  and makes nothing else.
- Its first call makes the realm's factory, and making the factory makes
  the family (the factory's prototype is one of its interfaces). Every
  later call answers the same factory.
- Called with `this` another window of the same agent, it answers that
  window's factory, making it there if it is the first call. In a worker,
  `this` is the global, undefined or null, and anything else is a TypeError.
- A window that has gone, its iframe removed (`tt_hand_gone.html`,
  `tt_hand_unread.html`): a factory read before still answers, its policies
  still make values, and createPolicy throws InvalidStateError once its
  arguments are converted. Never read before, Chrome answers a factory,
  which could make no policy; yonder makes no family there and answers
  undefined, as its interface names do in both.
- The capture's rows hold it to Chrome's: the descriptor, the listings
  (`Object.keys(window)` lists it, `Object.keys(self)` in a worker does
  not, for-in lists it in both), and the same object on every read.

A page that never asks pays for the property slots and the getter, nothing
more.

The window-proxy listing debt applies to this family as it does to WebGL's:
with `frames = on`, the first listing of `window` makes it (DEBTS). The
proxy-listing slice's cure covers both.

### 3.3a Which members read a TrustedScript's kept text

Chrome 159, each member given a TrustedScript whose toString the page
replaced (`tools/tt_captures/tt_hand_members.html`; its rows are
`chrome_hand_pages.txt`'s `members` lines, each a case of the `tt` part). A
plain string is set as it is by every one of them. "kept" is the value's own
text; "toString" is what the replaced toString answered.

| member | a script | another HTML element | an SVG or MathML element | a fragment or shadow root | Text, Comment, instruction | an Attr |
|---|---|---|---|---|---|---|
| textContent | kept, a sink | kept | kept | kept | kept | kept |
| innerText | kept, a sink | kept | no member | no member | no member | no member |
| outerText | toString | toString | no member | no member | no member | no member |
| text | kept, a sink | toString (title, a, option) | no member | no member | no member | no member |
| append, prepend, replaceChildren | kept | kept | kept | kept | no member | no member |
| before, after, replaceWith | kept | kept | kept | no member | kept | no member |
| nodeValue | sets nothing | sets nothing | sets nothing | sets nothing | toString | toString |
| data, appendData, insertData, replaceData | no member | no member | no member | no member | toString | no member |
| value | no member | toString (option, textarea, output) | no member | no member | no member | toString |
| defaultValue | no member | toString (textarea, output) | no member | no member | no member | no member |
| insertAdjacentText | toString | toString | toString | no member | no member | no member |

createTextNode, createComment, the Text and Comment constructors and
document.title call toString. A TrustedHTML is its toString at every one of
these members. These rows are taken with no policy enforced; what append and
its kin do on a script under one is a capture TT-2 owes.

### 3.3b Whose window a member answers for

A member can be taken from one window's interface and called on another
window's factory or policy. LIBDOM.md § The receiver's window is the rule:
what a member reads and makes is the window's of the object it was called
on, and what it throws is made in the member's own. Chrome 159 follows it,
whichever of the two windows is the frame's and whether the frame is there
or has been removed (`tools/tt_captures/tt_hand_borrowed.html`;
`chrome_hand_pages.txt`'s `borrowed` lines, each a case of the `tt` part),
but for the objects getTypeMapping makes, which are the member's window's.

The factory's record and a policy's each name the binding they were made in
(trusted_types.c), as a Range's and a Performance's do.

| member | what it reads of a window | what it makes, and whose |
|---|---|---|
| createPolicy | the factory's: whether its window has gone, whether it has a default policy (TT-2: the names taken, the `trusted-types` lists) | the policy, the factory's |
| defaultPolicy | the factory's own record | nothing |
| emptyHTML, emptyScript | the factory's own record | the value at the first read, the factory's; the same object for every member after |
| isHTML, isScript, isScriptURL | nothing: a value of any window is one | nothing |
| getAttributeType, getPropertyType | nothing | nothing |
| getTypeMapping | nothing | its objects, the member's |
| a policy's createHTML, createScript, createScriptURL | the policy's own record | the value, the policy's |
| a policy's createParserOptions | the policy's own record | the options, the policy's |
| a policy's name | the policy's own record | nothing |
| a value's toString, toJSON | the value's own record | nothing |

So createPolicy taken from the page and called on a removed frame's factory
throws the page's InvalidStateError, and the removed frame's own, called on
the page's factory, makes a policy of the page's. Firefox 161 agrees on
every realm it has the member for (it has no getTypeMapping and no
createParserOptions); it still makes a policy in a removed frame, where
yonder takes Chrome's answer.

**A policy's callback whose window has gone.** A policy may be given another
window's functions. Its callbacks are captured at createPolicy and called as
every callback whose answer is needed at once is (internal.h
`DSynchronousCallback`, a NodeFilter's way). Chrome 159's rows
(`tools/tt_captures/tt_hand_callbacks.html`, the `callbacks` lines):

| the frame | what createHTML and its kin do | taken with |
|---|---|---|
| there | the callback runs; the dictionary createParserOptions hands it is made in the callback's window | each of the four callbacks, the page's policy and the frame's |
| removed by the callback as it runs | its answer is taken, and the value is made | createHTML, the page's policy |
| removed or navigated before the call | a plain Error, "The provided callback is no longer runnable."; the callback does not run | each of the four, the page's policy and the frame's |
| gone before createPolicy is given its function | the policy is made, and its createHTML throws that Error | the page's policy |
| gone, its code having made the policy of the page's functions, before it went or after | the policy is made, and its createHTML throws that Error | the page's policy |

The last row is Blink's rule for a callback function: it runs only while both
its own window and the one whose code handed it over are there
(`d_capture_retired`). The record of a callback handed over by code whose
window has gone names that window (report.c `d_synchronous_capture`),
whoever keeps it. Two places differ from Chrome, each a DEBTS row: Chrome
runs a stream's callbacks whichever window has gone, and judges a filter
object by the object's own window, not its `acceptNode`'s.

Each call of a policy is a settings scope, and the engine nests 64 of them:
a policy whose callback calls the policy again throws InternalError past
that depth, where Chrome goes on to the stack's end (DEBTS.md).

yonder's Error lacks Blink's prefix and is made in the member's window where
Chrome makes it in the callback's: the DEBTS row "Under the Chrome agent many
of the binding's refusals keep libdom's words" and the comment at report.c's
`not_runnable` have both, for every such callback.

### 3.4 The engine's hook for eval

`eval(TrustedScript)` must evaluate the value's text, and
`Function(TrustedScript)` must compile it, read from the value's slot (D7).
That is Chrome's behaviour even with no policy, so TT-1 is wrong without
it. The hook is libjs patch 0071, `JS_SetHostCodeForEval`, and its
contract is written once, here and in libjs's CONTRACT.md, for both places
the engine asks it:

- **The callback.** One per runtime:
  `JSValue cb(JSContext *ctx, JSValueConst obj, void *opaque)`. It is
  asked about an object and answers what source text the object stands
  for: a string; any other value for "not mine"; or `JS_EXCEPTION`, which
  throws.
- **Whose realm.** `ctx` is the realm of the eval function or the
  constructor being called (QuickJS calls a C function with its own
  realm), never the caller's. `A.eval(v)` called from B asks with A's
  realm and evaluates in A, as Chrome does.
- **It reads, and runs nothing.** The callback reads a slot. It calls no
  script, so it cannot throw a page's exception or change what the
  conversion does to the other arguments.
- **eval** (`JS_EvalObject`: direct eval, indirect eval, another window's
  eval). A non-string argument is offered to the callback. A string answer
  is evaluated; "not mine" returns the object unevaluated, as upstream does.
- **Function and its kin** (`js_function_constructor`, which serves
  Function and the generator, async and async-generator constructors).
  Left to right, each object argument is offered to the callback before
  its ToString. An answer is that argument's text; "not mine" falls through
  to ToString, which may call the page's toString.
- **No callback installed:** both places behave byte for byte as upstream
  does. `tools/test_js_prepare.py` pins the patched text, and a runtime
  case runs each place with no callback.

The order of effects, from the hand capture's `order` section, which the
runtime cases replay with plain toString recorders:

| call | toString calls Chrome makes | result |
|---|---|---|
| `Function(plain1, trusted2, plain3, trustedBody)` | plain 1, plain 3 | compiles; the trusted arguments give their slots |
| `Function(trusted1, plainBody)` | plain body | compiles |
| `Function(trustedBody)`, the body made by frame A's policy | none | compiles, from A's value's slot |
| the same three for the generator, async and async-generator constructors | the same | the same |
| `Function(throwingPlain1, trustedBody)` | the thrower | the thrower's RangeError; nothing after it is converted |

TT-2 adds a second patch, a host check before compiling a string, which is
reviewed then.

### 3.5 Lifecycle

| thing | made | holds | lives until | freed by |
|---|---|---|---|---|
| factory, one per realm | the `trustedTypes` getter's first call in that realm, which makes the family if no other name has | its binding (not counted), the default policy (none or one), and the two empty values once read | the realm's teardown | the binding's drain, as `crypto`'s instance is |
| policy | createPolicy, after every option is read and every check has passed | its binding (not counted, § 3.3b), its name and its captured callbacks (marked) | garbage; the default policy is also held by its factory | its class finalizer |
| trusted value | a policy's createX, or the factory's empty values | its kind and its text (a JS string, marked) | garbage | its class finalizer |
| TrustedHTMLParserOptions | createParserOptions, once its input and the callback's answer have converted | `runScripts`, true or false, as one of two marks: yonder refuses `sanitizer` (DEBTS.md), so one that converts holds nothing else | garbage | the garbage collector (no finalizer) |
| the eval hook's registration | `d_trusted_types_install`, at each binding's install (`JS_SetHostCodeForEval`); every binding of a runtime sets the same callback, so a second setting changes nothing | the callback; no state of its own | the runtime | the runtime's teardown |
| TT-2: a document's policy list | the response's commit, and each meta the parser meets | the parsed directives and the original text | the document | the document's teardown |

A value holds a string, never a node or a document, so a value kept across
a navigation keeps nothing else alive.

**Refusals, make then commit.**
- createPolicy reads its options (script runs, and may throw), makes the
  policy, and only then takes the name and sets the default.
- createX calls the callback, converts its result to a string (null and
  undefined give ""), and then makes the value. Nothing changes before the
  value exists.
- A binding allocation refusal throws QuotaExceededError and is not sticky.
  An engine refusal is sticky, as everywhere.

**Bounds.** Policies and values are ordinary garbage-collected objects,
bounded by the script heap, as in Chrome. TT-2's set of names taken grows
only under a `trusted-types` directive without `'allow-duplicates'`, at
most one entry per policy made. No new cap is proposed.

## 4. The slices

### TT-1: the API whole, nothing enforced

- The names of § 2, in windows and workers, made lazily (§ 3.3).
- The factory, policies and values as the capture's `api` rows show,
  including the "default"-twice refusal and the type table (§ 3.2).
- Every sink as in mode `none`, through `d_trusted_text` (§ 3.1).
- The eval hook, for eval and for Function and its kin (§ 3.4).
- SecurityPolicyViolationEvent as an interface: constructible, its members
  and defaults, and D6's event flags. Nothing fires one until TT-2.
- The DEBTS row of § 1.2.
- The WPT directory added to `tools/wpt_fetch.sh`, its expectation file,
  and the two numbers of § 1.2.
- **Cases:**
  - the capture's `none` rows, replayed in yonder's five realms;
  - the hand capture's rows: realms, the descriptor and listings, a replaced
    toString at each sink, `Function`'s order, and the violation event's
    constructor beside its control;
  - the API rows;
  - a refusal sweep over every make-then-commit step;
  - the family's cost, measured with diagnostics off, as the WebGL
    family's is.

### TT-2: enforcement

- CSP's tokenizer in libway, pure and host-tested as `sandbox.c` is.
  - It reads enforce and report-only header lines, and meta policies as
    the parser meets them.
  - Local documents inherit a copy; a worker takes its own response's.
- `trusted-types` at createPolicy, and `require-trusted-types-for` at every
  sink, with the default policy called by Chrome's sink names.
- Report-Only, and the script element's text slot (a text-node script does
  not run).
- The engine's compile check.
- SecurityPolicyViolationEvent fired, with the capture's fields.
- The DEBTS row deleted.
- The page of § 1.2 (c).
- **Captures owed before TT-2's code:**
  - writeln's sink name, and the javascript: URL's sink name and realm;
  - a default policy that throws, or answers null, at a sink;
  - a name refused in a worker;
  - whether NamedNodeMap.setNamedItem and setNamedItemNS, and an attached
    Attr's nodeValue and textContent, are sinks, and with which names;
  - document.write with several arguments;
  - parseFromString with a type other than text/html.
