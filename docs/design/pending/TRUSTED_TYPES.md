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
- **(c) A page a person can try.** `tools/pages/trusted-types.html` and
  `trusted-types-enforced.html` (in `/tests/pages` on the image) show their
  steps on the page, in a person's words: make a policy and use its value;
  assign a plain string where a policy the page carries forbids it and see
  it refused; see the violation the refusal raised.

**What finished excludes.** Each is something yonder does not have, or
does not do, with or without Trusted Types, and each is booked in DEBTS.md:

| not there | what a page sees | DEBTS.md |
|---|---|---|
| a Sanitizer | parser options naming `sanitizer`, a page's or its policy's, throw NotSupportedError | "`setHTMLUnsafe` and its family take no Sanitizer" |
| `Sanitizer`, `setHTML`, `appendHTML`, `prependHTML`, `beforeHTML`, `afterHTML`, `replaceWithHTML`, `Document.parseHTML`, and the streaming form of each and of each `Unsafe` one (`streamHTMLUnsafe` and its kin) | absent. The `Unsafe` streams are sinks in Chrome 159; finished Trusted Types claims nothing of them, because yonder does not offer them | "The members that parse markup through a Sanitizer or a stream are absent" |
| reports to a server (`report-uri`, `report-to`) | nothing: the event fires, and no request is sent | "Content Security Policy violations are not reported to a server" |
| `script-src`, `'unsafe-eval'`, `'trusted-types-eval'` | they limit nothing | "`script-src`, `default-src`, `style-src` and most of a `Content-Security-Policy`'s other directives are not enforced" |
| SVG scripts | they do not run, so nothing asks about their text | "An SVG `script` never runs" |
| `document.execCommand` | absent | "`document.execCommand` is absent" |
| SharedWorker, ServiceWorker | absent | "There is no SharedWorker and no service worker" |

`fromLiteral`, which some WPT pages ask for, is a proposal that Chrome 159
does not have; yonder has no row for it.

**The slices are stacked** (§ 4). TT-1 is the API with nothing enforced;
TT-2 is enforcement and what it stands on, in several pull requests built on
TT-1's branch. Each is based on the one below it, so each shows only its
own diff, and each gets its own Codex rounds.
None merges into the integration branch until all are clean, and then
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
  answers it for every directory; TT-2's run, which loads frames, answers
  `pipe=header(...)` itself. A test that needs a `.py` fails, and the
  expectation file names that reason.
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
| D2 | `Function(...)` whose every argument is a TrustedScript is refused under `require-trusted-types-for` (EvalError): Chrome checks the source it assembled. Firefox 161 accepts it | it is accepted: CSP § 4.4.1 counts the source trusted when the body and every parameter are TrustedScript, and asks no policy then | `req` rows, sink `Function`; `firefox_secure.txt` |
| D3 | A default policy that CHANGES its input is refused for eval and Function (EvalError), even under Report-Only | the same, so not a difference: CSP § 4.4.1 throws an EvalError when the policy's string is not the source, and it asks the default policy for a report-only policy too | `chrome_extra_secure.txt` |
| D4 | A `javascript:` URL in a frame does not run under enforcement, even with the parent's default policy: it runs in the child document, whose factory has none. Firefox ran it through the parent's default policy | the default policy asked is the request's client's, which is the document that navigated, and it is given the address still percent-encoded (Trusted Types § 4.2.1.1). Firefox does that; Chrome asks the target document's and gives it the decoded source | `req` rows, sink `iframe.src javascript:` |
| D5 | The 364 event-handler attributes Chrome knows are the attributes `getAttributeType` answers TrustedScript for | the specification asks the element's event-handler content attributes | `chrome_type_mapping.json` |
| D6 | A SecurityPolicyViolationEvent a script constructs has `bubbles` true, `cancelable` false and `composed` true, whatever its init says. A plain `new Event` in the same run obeys its init | EventInit's members, false unless given | `chrome_hand_realms.txt`, section `spve` |
| D6a | Its `lineNumber` and `columnNumber` are signed 32-bit numbers: -1 reads back as -1, 2147483648 as -2147483648 | `unsigned long` both (CSP3) | `chrome_hand_realms.txt`, section `spve` |
| D7 | `Function`, and the generator, async and async-generator constructors, read each TrustedScript argument's text from its slot: a replaced `TrustedScript.prototype.toString` is never called. Other arguments go through ToString, left to right | the same, so not a difference: CreateDynamicFunction asks HostGetCodeForEval for each object argument before ToString | `chrome_hand_realms.txt`, sections `tostring` and `order` |
| D8 | The source `Function` gives the default policy, and its violation's sample, have the whole function in parentheses: `(function anonymous(a\n) {\nbody\n})` | no parentheses (ECMA-262 CreateDynamicFunction). Firefox has none | `chrome_hand_enforce.txt`, section `compile` |
| D9 | `object.codeBase` and the `codebase` attribute are TrustedScriptURL sinks | in neither of the specification's tables; not a sink in Firefox | the same, section `attr` |
| D10 | `trusted-types *` admits only names in the directive's own grammar (or the empty name): `a!b` and a name outside ASCII are refused | the wildcard admits every name. Firefox does that | `chrome_hand_policies.txt` |
| D11 | A `<meta>` policy counts anywhere inside `head`, not only as its child, and is read again whenever its `content` or `http-equiv` is set | only as a child of `head`, and only when it is inserted | the same, `meta` rows |
| D12 | A violation's sample is the value's first 40 UTF-16 units with leading whitespace taken off, and a surrogate cut in half becomes U+FFFD | the first 40, with nothing taken off | `chrome_hand_enforce.txt`, section `sample` |

The specification has TrustedHTMLParserOptions and `createParserOptions`
(Window only), as Chrome does; Firefox 161 does not. They are not a
difference.

TT-2 matches Chrome in every row. D3 and D7 stay in the table, read and
found to be no difference, so that nobody reads them again.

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
helper, `d_trusted_text`, by the value, its kind and the sink:

- a trusted value of the sink's own kind gives its kept text, read from the
  value's slot, never through its toString;
- anything else goes through the conversion that runs there today.

In TT-1 that is all the helper does. In TT-2 the enforcement check goes
inside the same helper, so no sink is touched twice.

libdom's two conversion helpers, `d_string` and `d_string_text`, do not
know which sink called them, so the check cannot live inside them. It lives
at each binding entry, after its conversions, or at one shared entry where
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
| 7 | DOMParser.parseFromString | H, `DOMParser parseFromString` | `implementation.c` `parse_from_string`, `d_string` | `d_trusted_text` H | the entry, once the type is judged (§ 5.1) |
| 8 | Range.createContextualFragment | H, `Range createContextualFragment` | `range.c` `range_member`, `d_string` | `d_trusted_text` H | the entry |
| 9 | document.write, writeln | H, `Document write` | `window.c` `window_member`, then one of three writers (a live document's, a made document's, a retired window's) | `d_trusted_text` H, per argument, in each writer: `window.c` `document_write` (a live document's), `implementation.c` `d_made_write` (a made document's), and `window_member`'s retired path | once, on the joined text, where the writers share it |
| 10 | execCommand('insertHTML') | H, `Document execCommand` | absent: libdom has no execCommand | nothing | its entry, the day it is built |
| 11 | iframe.srcdoc | H, `HTMLIFrameElement srcdoc` | `frames.c` `frame_member`, then `d_reflection_set` (`d_string`), which serves every string reflection | `d_trusted_text` H, at `frame_member`'s srcdoc row | the same row; never in `d_reflection_set` |
| 12 | setAttribute, setAttributeNS, toggleAttribute, setAttributeNode, Attr.value, for an attribute the type table names | the type table's kind; `Element onclick`, `HTMLIFrameElement srcdoc`, `HTMLScriptElement src`, and so on | `node.c` attribute; `attr.c` `set_attribute_ns`; `set_attribute_node`, which also serves NamedNodeMap's setNamedItem and setNamedItemNS; `attr_member`, then `attr_value_set`, for Attr.value, nodeValue and textContent; all store through `attr.c` `door` | `d_trusted_attribute_text`: a trusted value of any kind gives its kept text, whatever the attribute, since the value is `(TrustedType or DOMString)` (Chrome 159: `chrome_hand_pages.txt`, `strings|`); anything else today's conversion | one function every entry calls before its conversion. setAttributeNode and an attached Attr.value pass the Attr's string, which is why Chrome refuses a TrustedScript there |
| 13 | script.text | S, `HTMLScriptElement text` | `elements.c` `element_member` (`JS_ToString`), then `d_content_set` | `d_trusted_text` S, at the entry | the entry |
| 14 | script.textContent | S, `HTMLScriptElement textContent` | `node.c` property, then `d_content_set`; an Attr's, `attr.c` | `d_trusted_text` S in `node.c`'s setter and `attr.c`'s: the member takes a TrustedScript on any node, and is a sink on a script alone (`chrome_hand_pages.txt`, `members`) | a member of HTMLScriptElement's own, `elements.c` `element_member`. Node's, called on a script, checks nothing and leaves a text row 16 asks about (`chrome_hand_slots.txt`, `member`) |
| 15 | script.innerText | S, `HTMLScriptElement innerText` | `mixin.c` `rendered_text_accessor`, then `content.c` `rendered_set` | `d_trusted_text` S, on any HTML element; outerText takes a string and is no sink (`members`) | HTMLScriptElement's own, as row 14's; HTMLElement's checks nothing |
| 15a | append, prepend, replaceChildren, before, after, replaceWith | none; the member's type is `(Node or DOMString or TrustedScript)` | `mixin.c` `args_of`, `d_string` | `d_trusted_string` S, with no sink named: a TrustedScript is its kept text whatever the node (`members`) | TT-2's capture; the text it leaves in a script is row 16's |
| 16 | a script's text at prepare | S, `HTMLScriptElement text` | libdom-inserted: `window.c` `d_script_connected`; yonder's: `scripts.c` `inline_source` and `yonder_scripts_connected` | nothing: the text slot is TT-2's | each script element keeps a text slot that the Script sinks above write; at prepare, child text that differs from the slot asks the default policy, and with no answer the script does not run. A parser-inserted script is trusted |
| 17 | script.src | U, `HTMLScriptElement src` | `mixin.c` `reflect`, the script-src row (shared with a and link href); the attribute through row 12 | `d_trusted_text` U, at that row | the same row |
| 18 | SVG script href | U, `SVGScriptElement href` | SVGScriptElement exists as a name with no members, and libdom runs only HTML scripts | the attribute through row 12 | the attribute through row 12; the member when it is built |
| 19 | embed.src, object.data | U, `HTMLEmbedElement src`, `HTMLObjectElement data` | `frames.c` `embedded_member`, then `d_reflection_set` | `d_trusted_text` U, at those rows | the same rows |
| 20 | object.codeBase | U | absent | the attribute through row 12 | the attribute through row 12 |
| 21 | an event handler attribute's compile | S | `event.c` `d_handler_attribute_set`, compiled at first use by `slot_compile_body` through the Function constructor | nothing: the value was converted at its set (row 12) | at the set, as Chrome does: a refused set stores nothing. The compile is not checked again, so it passes TT-2's engine check exempt |
| 22 | eval, indirect eval | S, `eval` | **the engine's**: `js_eval_value` (0071 and 0072), whose `JS_EvalObject` returns a non-string unevaluated | the 0071 callback reads the slot (§ 3.4) | TT-2's engine check, before compiling |
| 23 | Function, and the generator, async and async-generator constructors | S, `Function` | **the engine's**: `js_function_constructor`, which converts each argument with ToString into one source | the 0071 callback reads each trusted argument's slot, left to right (§ 3.4, D7) | TT-2's engine check, on the assembled source |
| 24 | setTimeout, setInterval with a string | S, `Window setTimeout`, `Window setInterval`, `WorkerGlobalScope setTimeout`, `WorkerGlobalScope setInterval` | **libdom's**: `timer.c` `timer_set`, `d_string`; the kept text is compiled when it fires | `d_trusted_input` at the entry, `d_trusted_check` S once the delay has converted (Chrome's timer reads the slot: the hand capture's `tostring` section) | the entry; the default policy's result is what is kept |
| 25 | new Worker | U, `Worker constructor` | `worker.c` `worker_constructor`, `d_string_text` | `d_trusted_input`, `d_trusted_check` U once the options have converted | the entry |
| 26 | importScripts | U, `WorkerGlobalScope importScripts` | `worker.c` `import_scripts`, then `d_url_parse` (shared with fetch and XHR) | `d_trusted_input` per argument, then `d_trusted_check` U per argument | the entry, per argument |
| 27 | SharedWorker, ServiceWorker | U | absent | nothing | their entries, the day they are built |
| 28 | a `javascript:` URL | S | `scripts.c` `yonder_scripts_address`, for an anchor or area followed on the top page and, since F.12.5, for a frame's `javascript:` address (its src set by the page, its location set by anyone) a link or form of a frame's own, and one of any document's aimed at a frame by its name (one aimed at a new window: WINDOW_OPEN.md § 9) | nothing: an address is a string | the queued address's own turn, on the decoded source, by the document that would run it (§ 5.6) |
| 29 | Element.setHTML, the stream*HTMLUnsafe methods, XSLT | — | absent | nothing | their entries, the day they are built |

- A sink libdom does not have needs no check. Each gets its check the day it
  is built, and that is a line in its design.
- Rows 1 and 12 depend on the type table (§ 3.2).
- Row 12's entries that reach the attribute store include NamedNodeMap's
  setNamedItem and setNamedItemNS and an attached Attr's nodeValue and
  textContent. Each is a sink in Chrome while the Attr has an element
  (§ 5.1).
- Row 28's two callers and its one check are § 5.6's.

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
these members. These rows are taken with no policy enforced; under one,
append and its kin check nothing and leave a script's text untrusted (§ 5.10).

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

Each call of a policy is a settings scope, and scopes nest to the stack's end
(libjs patch 0073), as Chrome's calls do: a policy whose callback calls the
policy again without end is thrown out by the engine's stack check.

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
- **eval** (`js_eval_value`: direct eval, indirect eval, another window's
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

TT-2 adds a second patch, 0072, a host check before compiling a string
(§ 5.9). It also moves this patch's question for eval out of
`JS_EvalObject` into `js_eval_value`, which asks both.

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
bounded by the script heap, as in Chrome. The set of names taken (§ 5.4)
holds one entry a distinct name, on the same heap. No new cap is proposed.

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

### TT-2a: what HTML lacks, no policy involved

Each captured in Chrome 159 before its code.

- `outerHTML`'s setter, a sink of the type table (its DEBTS row).
- `runScripts` at every member of the HTMLUnsafe family, both ways.
- A connected script that has not started is prepared again when its
  children change and when it gains `src` (its DEBTS row).

### TT-2b: two parts nothing uses yet

- The policy reader in libway, pure, with its host test (§ 5.2).
- libjs patch 0072 with its runtime cases (§ 5.9). With no callback
  installed the engine is upstream's, byte for byte.

### TT-2c: enforcement

- `trusted-types` at createPolicy, and `require-trusted-types-for` at every
  sink, with the default policy called by Chrome's sink names.
- Policies reach a document or worker by § 5.3; Report-Only beside enforce.
- The script element's text slot.
- SecurityPolicyViolationEvent fired, with the capture's fields.
- The WPT runner's policy headers and its frames.
- The DEBTS row of § 1.2 deleted; the page of § 1.2 (c) gains its half.

## 5. TT-2's design state

Every rule here is Chrome 159's, from the captures of § 5.1, unless the row
says otherwise. "Enforce" and "report-only" are a policy's two dispositions.

### 5.1 The captures, and what each owed question got

`tools/tt_captures/README`, § The enforcement pages, says how each was
taken. Firefox 161 ran the enforcement and policy pages beside them; where it
differs and the specification has a say, § 1.3 has the row.

| owed | answer | rows |
|---|---|---|
| writeln's sink name | `Document writeln`; the sample is the arguments joined, without the newline | `enforce`, `write` |
| a `javascript:` URL's sink and realm | `Location href`, asked in a later task by the document that will run it, of the decoded source | `enforce`, `jsurl` |
| a default policy that throws or answers null | § 5.8 | `enforce`, `answer` |
| a name refused in a worker | as in a window; the event's target is the worker's global, its `documentURI` the worker's script and its `statusCode` 0 | the probe's `list` mode, worker rows |
| setNamedItem, setNamedItemNS, setAttributeNode, setAttributeNodeNS | sinks, by the Attr's name: the element's own Attr set again is checked too. The Attr's value is a string, so a TrustedScript put in it earlier does not help | `enforce`, `attr` |
| Attr.value, nodeValue, textContent | sinks while the Attr has an element, for a trusted value as for a string; not while it has none | the same |
| an attribute's name | HTML's setAttribute folds it; setAttributeNS and a non-HTML element's setAttribute do not, so `ONCLICK` there is no sink. A handler's name in a namespace is no sink, nor any attribute of an element in no namespace | the same |
| toggleAttribute, removeAttribute, `el.onclick = "x"` | not sinks | the same |
| document.write with several arguments | every argument converts, then one check of the joined text, unless every argument is TrustedHTML. No arguments, no check | `enforce`, `write` |
| parseFromString of another type | the type is judged first, then the check, for every valid type | `enforce`, `method` |

`tt_hand_during.html` asked two more: what a default policy may do inside a
sink (§ 5.6), and what a window kept across its frame's first navigation
keeps (§ 5.3).

Two things the captures found that nothing had asked:

- **The default policy's `createParserOptions` is part of enforcement**
  (§ 5.7). Chrome runs it at every HTML fragment sink, for trusted markup
  too.
- **A name is taken by the first createPolicy, policy or none.** A name used
  before a `<meta>` policy arrives is a duplicate after it, so the set of
  names is kept always (§ 5.4), not only under a directive.

### 5.2 The policy reader (`userland/libway/csp.c`, `way/csp.h`)

Pure, like `sandbox.c`: spans in, a value out, no document.

**What it keeps.** A list of the policies that name `trusted-types` or
`require-trusted-types-for`. A policy naming neither is not kept: nothing
reads it. The `sandbox` directive has its own reader (`sandbox.c`), and
`frame-ancestors` its own (`frame_policy.c`); every other directive,
`script-src` with them, is still read past and limits nothing (DEBTS.md,
"`script-src`, `default-src`, `style-src`"). Each entry is:

- its text, trimmed, exactly as sent (`originalPolicy`);
- its disposition;
- `requires`: its first `require-trusted-types-for` holds `'script'`;
- `limits`, and the span of its first `trusted-types` value in the text.

**Their order** is the order a refusal's events are told in: a response's
enforced policies, then its report-only ones, whichever line was sent first,
then each `<meta>`'s (`chrome_hand_policies.txt`, the last three `header`
cases).

Names are not copied out: createPolicy scans the span, which happens as
often as policies are made. So a list has no cap on names.

**The grammar.**

| step | rule |
|---|---|
| a header line | split at `,` into policies; an empty one is no policy |
| a policy | split at `;` into directives, each trimmed of ASCII whitespace; an empty one is skipped |
| a directive holding a byte over 0x7F | skipped whole |
| a directive's name | up to the first whitespace, ASCII-folded; the first of a name counts and a later one is ignored |
| `require-trusted-types-for` | tokens split at whitespace. `'script'` exactly, case included, sets `requires`; any other token is ignored |
| `trusted-types` | tokens split at whitespace. `'none'` and `'allow-duplicates'` fold; `*`; a name, compared verbatim; anything else is ignored |

**May this name be made?** (`way_csp_name(policy, name, taken)`), asked of
each policy that `limits`:

| the value | the name | answer |
|---|---|---|
| holds the name | any | yes |
| holds `*` | the empty name, or one wholly in the grammar's characters | yes |
| anything else, `'none'` or no value included | any | no |
| no `'allow-duplicates'`, and the name is `taken` | any | no, whatever the rows above said |

`'none'` beside a name or `*` therefore says nothing.

**Bounds, and what is past each.**

| bound | past it |
|---|---|
| a response's head: 64 KiB (`HTTP_HEAD_MAX`), its fields 128 | the load fails, as today |
| one header line: `HTTP_LINE_MAX`. A longer one is heard by name with no value | enforce line: the list becomes `closed`. A document: `way_csp_sandbox_hear` already answers it with every sandbox flag, so the document runs no script and there is nothing left to enforce. Enforce line, a worker's response: the worker does not start and its `error` fires. Report-only line: ignored, and said in the page's diagnostics |
| `<meta>` policies: 64 KiB of text a document (`WAY_CSP_META_MAX`), counting the text of KEPT policies alone. A meta naming neither directive adds nothing, however often it is set | the list becomes `closed` |
| memory, making a list | the list becomes `closed` |
| memory, copying one for a worker | the copy is refused, and § 5.3 says what the worker does |

A **closed** list answers as one more enforce policy that requires
`'script'` and admits no name, with an empty `originalPolicy`. It is a flag on the list, so the policies heard
before still answer; for want of memory it is one list the reader holds
ready, closed and empty. It is the cautious direction: a page that asked for
a policy yonder could not keep gets refusals, never silence. Closed is for
the document's life: no later policy and no removal opens it, and a child
that takes the list takes it closed.

**Its host test**, `tools/test_way_csp_host.sh`, in `test_way_sandbox_host`'s
shape: the header cases of `chrome_hand_policies.txt` replayed against
Chrome's rows; each grammar row above; every prefix of a set of headers under
ASan with the bytes past the span unreadable; every allocation refused in
turn, each giving `closed`; and a mutant list for after the review.

`frame_policy.c` and `sandbox.c` keep their own readers. Sharing one would
rewrite two shipped, tested files for no change of behaviour; the three
share the grammar's words in `way/csp.h`'s comment.

### 5.3 A document's policy list

The list is immutable and counted (`way_csp_list_t`, one page thread, no
atomics). Adding a policy makes a new list and moves the document to it, so
a list handed to a child stays what it was.

| event | the document's list |
|---|---|
| a response's commit | the final head's lines, both header names, in order. A redirect's are dropped as its sandbox is (`leg_header`, `hop_ask`), and a load that stops shows the pair set aside |
| a `<meta http-equiv>` becomes connected inside `head`, or has `content` or `http-equiv` set there | its `content` is read as an enforce header line and added. `sandbox`, `frame-ancestors` and `report-uri` in it do nothing. Connected again, or set again, it is added again, and each copy raises its own event |
| a `<meta>` outside `head`, in a made document, or `Content-Security-Policy-Report-Only` | nothing |
| that `<meta>` changed or removed | the policies it added stay |
| the document a `javascript:` address's string makes | a reference to the list of the document it replaces, whoever gave the address, beside the sandbox word it takes from it. The window is a new one, with a new factory: no default policy, and no name taken (`chrome_hand_jsstring.txt`) |
| about:blank, data:, blob: commits | a reference to the asking document's list as it stood when it asked (A queued navigation, below). A frame's `src` is asked by the document holding it, and a reload by the document reloaded. Not the blob's maker |
| about:srcdoc commits, and a frame's first about:blank | a reference to the list of the document holding the iframe: for the about:blank as it stood when the iframe was inserted, by a script or by the parser, and for the srcdoc as it stood when it was asked for. A `<meta>` the parent gains after that does not reach the child, touched or not (`chrome_hand_births.txt`). The host meets the frame later, so libdom keeps what each iframe there had when the list changes (`os64_dom_frame_policies_take`) |
| a data: or blob: page opened in a new window | none: the request to the other window's process carries no policies (DEBTS.md) |
| a frame's response from the network | its own alone |
| `document.open()` | unchanged, whoever calls it |
| a made document (createHTMLDocument, DOMParser, a template's) | has none; its sinks ask the document that made it (§ 5.6) |
| the window kept across a first navigation (`frame_commit_kept`) | the new document's own list judges. The factory, its default policy and its names stay with the window, as Chrome's do: `chrome_hand_during.txt`, section `kept` (after about:blank then `list`, the old default policy still answers, and a name taken before is "already exists"). The frame's second navigation makes a new window and a new factory |
| that kept window, when a list it had before named `require-trusted-types-for 'script'` and the new document's does not | nothing is enforced and nothing is reported, but every libdom sink, a script's prepare, a string timer and a `javascript:` address still ask its default policy, and a string it answers is used; null leaves the input as it was; a throw is the sink's own, and the script or the address does not run. eval and Function do not ask. So the window keeps a bit, "asks", set by the first such list and never cleared (`chrome_hand_reuse.txt`; a window made new has it clear). yonder makes a frame's window at its first touch, so for a first document whose frame nobody touched the host carries the bit (yonder `frame_window_asked`) |
| a worker's response | its own head's lines. An enforce line past `HTTP_LINE_MAX` closes the list, and the worker does not start (§ 5.2). A kept reply answers a worker's request only when its entry says it was heard and named no policy (`way_entry_t.no_policy`); any other is asked for again |
| a data: or blob: worker | a COPY of the text of its creator's list: it crosses to the worker's thread. No memory for it: the worker does not start |
| importScripts, module and classic script responses | nothing |
| the document's teardown | its reference dropped |

**A queued navigation keeps the policies it was asked under.** In yonder a
navigation is asked for in a script's task and performed at a later frames'
turn, and its document commits later still. By either time the document that
asked may have gained a policy or be gone, so no commit reads another
document's list: the ask takes a hold of it, and the hold travels to the
commit. One row a commit that inherits, each with its case (`queued`,
`births` and `inherit` are `chrome_hand_<page>.txt`; every `queued` row is a
frame that had navigated already, with the `<meta>` added after the ask and,
in a second case, before it):

| the commit | whose list, and when | what holds it until the commit | cases |
|---|---|---|---|
| the about:blank a frame is born with | the holding document's, at the insertion | libdom's row for the iframe (`born`), once the list has changed since | `births` |
| about:blank from the iframe's attributes: `src` about:blank, empty or one that does not parse, or a `srcdoc` removed | the holding document's, when the attribute was set or removed | the same row (`asked`), then `frame_navigate_to`'s `policies` | `queued` src; `births` |
| a srcdoc document, set | the same | the same, then the load's head (`FrameLoad.head.csp`) | `queued` src; `births` |
| a data: or blob: document, by `src` | the same | the same | `queued` src; `births` |
| about:blank, a data: or a blob: document, by the frame's `location` | the asking script's document's, at the ask, the page or the frame itself | the request (`os64_dom_frame_nav_request_t.policies`), then as above | `queued` location, own; `inherit` |
| about:blank, a data: or a blob: document, by a link followed or a form sent inside a frame (into the frame itself, its parent, the page or a frame it names), or by the page's own aimed at a frame by its name | the document's the link or form is in, at the click or the submission; not that of the document it is aimed at | the ask on the Page it is aimed at (`Followed.policies`), then as above | `queued` followed, aimed, named |
| about:srcdoc, by such a link | the document's that holds the iframe, at the ask | the same | `queued` followed |
| a reload of about:blank or a blob: document | the frame's own document's, at the ask: a policy the page gained does not reach it | the request | `queued` reload |
| a reload of a srcdoc document, or about:srcdoc asked for by address | the document's that holds the iframe, at the ask, whoever asked | the request | `queued` reload |
| the document a `javascript:` address's string makes, a frame's own link's among them | the document's it replaces, when the script has run: a `<meta>` it gains between the ask and the run counts | the load's head | `queued` string, followed; `jsstring` |
| the about:blank of a frame the bounds refuse (too deep, too many) | the asking document's, at the ask | `frame_navigate_to`'s `policies` | `frames_local_cases` of the scripted host |
| the empty document of a load that failed, or of a body yonder does not show | none: it is of another origin, or of its own | | |

**When a `<meta>` is heard.** Every change to a document's tree is told to
its binding, a parser's as well as a verb's, so one rule serves both: a
`<meta>` that comes under `head`, or whose `content` or `http-equiv` is set
there, is read at that change. A binding made for a tree that already stands
(a page whose first script comes late, a window kept for its frame's next
document) reads the head as it finds it, once. A document with no binding
has no script to ask a sink; what its frames take from it is its born list
with its head's metas read then (`os64_dom_head_policies`).

Both hosts already carry the sandbox word along this exact route (Page,
FrameLoad, `yonder_frame_document_t`, `os64_dom_options_t`), so the list
travels beside it as one more field. A page's document is fetched each time
and never comes from the disk cache, so no policy is kept there.

**With no list, a sink costs one pointer test.**

### 5.4 The names taken

| | |
|---|---|
| what | an object with no prototype in the factory, a property a name; the factory's marker holds it |
| made | at the realm's first createPolicy |
| a name goes in | after its policy is made, so a refused or thrown createPolicy takes none. A name only a report-only policy refused is made, and goes in |
| read | by § 5.2's `taken`. `'allow-duplicates'` does not admit a second "default": the factory's own rule comes after |
| freed | with the factory |

createPolicy's order: the options convert (script runs), every policy is
asked and every refusal queues its event, then the "default" rule, then the
policy, then the name. The TypeErrors are `Policy "two" disallowed.` and,
for a taken name, `Policy with name "one" already exists.`

### 5.5 The check

`d_trusted_string` and its attribute sibling gain the check. Its contract,
in order:

1. A value of the sink's kind: its kept text. No list is looked at.
2. Anything else converts, and so does every other argument of the member. A
   throw there is the sink's, and no event is raised.
3. **The deciding document is fixed** (§ 5.6), now that nothing is left to
   convert, and held to the end. No policy
   of its list `requires`, now: the string.
4. The default policy's callback is called with (string, type name, sink
   name). It throws: that error, and no event. It answers a value: that
   value converted to a string is what the sink gets, "" included.
5. It answered null or undefined, or there is no such callback or no default
   policy. **The list is read again, now, after the callback**, from the
   document fixed in step 3: each policy in it that `requires` queues one
   event there. If any is enforce, TypeError; else the string as it was.

Two cases pin step 5. A `<meta>` policy added inside the callback counts for
this same sink: two events under enforce, and a document whose own policy is
report-only refuses. An element adopted inside the callback by a document
with no policy is still judged by the first document's list, and the event
is heard there (`chrome_hand_during.txt`, the `meta` and `adopted` rows).

The TypeError's text is Chrome's: "This document requires 'T' assignment.";
with a default policy lacking the callback, "This document requires 'T'
assignment and no 'default' policy for 'T' has been defined."; with one that
answered null, "... and the 'default' policy failed to execute."; each
behind the usual prefix naming the interface the member is on. The error is
made in the called member's realm.

**Enforce and report-only** differ only in step 5's last sentence. The
default policy is called under report-only, its answer is used, and its
throw is thrown.

| | no list, or none requires | report-only | enforce |
|---|---|---|---|
| a string, no default policy | taken | taken, one event | refused, one event |
| a string, the policy answers another | not asked | the answer | the answer |
| the policy answers null | not asked | the string, one event | refused, one event |
| the policy throws | not asked | thrown | thrown |
| eval or Function, the policy answers another | not asked | EvalError | EvalError |
| a name § 5.2 refuses | made | made, one event | TypeError, one event |
| two policies | | each raises its own | each raises its own, whatever its disposition |

**The Modern Web switch** (`modern` in yonder.conf, `os64_dom_options_t.modern`)
turns the feature on and off whole. A page with no `trustedTypes` could make
no value a sink would take, so it is never held to one:

| Modern Web | `trustedTypes` and its interfaces | a page sent `require-trusted-types-for 'script'` or `trusted-types` |
|---|---|---|
| on | there | enforced, as above |
| off | absent | every sink takes a string, and no violation is reported, as in a browser without Trusted Types (`d_trusted_asks`) |

### 5.6 Who decides, and where each sink asks

| sink | the deciding document |
|---|---|
| a node's member or method | the node's document, or for a made document the one that made it. An adopted element follows its new document |
| parseFromString, parseHTMLUnsafe | the method's own realm's |
| createContextualFragment | the document of the node the range starts in |
| a timer | the window or worker it was called on |
| eval, Function | the function's own realm's (§ 5.9) |
| new Worker, importScripts | the constructor's or global's realm's |
| a script's text at prepare | the script's document |
| a `javascript:` URL | the document that would run it |

§ 3.1's rows stand, with these settled. Row 9: one check on the joined text.
Row 12: each entry calls `d_trusted_attribute_text` with the element, the
namespace and the stored name. Row 20: Chrome names both forms (D9);
libdom has only the attribute. Row 26: every argument is converted, then
every one checked, before any URL is parsed.

**Row 28, with F.12.5** (a frame's `javascript:` address runs; its rules are
named R1 to R6 in IFRAME.md's record of it). `scripts.c`'s `address_queue`
is where every such address is decoded and queued on the document that would
run it, and the check is the first thing in that queued task (R2), after the
decoding and before the run. It is the first policy asked at that place:
no Content-Security-Policy check stands there for it to join, `script-src`
limiting nothing. In Chrome the document that runs it judges it,
whoever gave the address (`chrome_hand_jsurl.txt`, ten ways to give one, the
page and the frame each with and without the policy); here:

| the address is given by | it is run, and judged, in |
|---|---|
| a link or an area of the page, followed (`yonder_scripts_address`) | the page's document |
| a frame's `src`, set by the page, or its `location`, set by anyone (`yonder_scripts_address_string`) | the frame's document |
| a link or a form inside a frame, or the page's own aimed at a frame by its name (`frame_followed`), whether or not a script has touched that frame | the document it is aimed at |
| the page's own `location` | nothing runs (DEBTS.md); Chrome runs it in the page |

- The document that would run it decides, the frame's own for a frame, with
  that window's own factory and default policy. Its parent's default policy
  is not asked, so a frame that has none runs nothing under enforcement
  (D4), and its violation is heard in the frame's document.
- Who may ask at all (R1), a sandbox, scripts off and a later navigation
  that cancels the script (R3b) are all judged first: none of those asks.
- Refused, or a default policy that throws: the script does not run, so
  there is no string result. That is F.12.5's "no result": nothing
  navigates, and a load held at the frame's birth is owed (R6).
- A changed string is what runs, and its string result is the document.
- The task holds the frame by its id, as F.12.5's run does, so a default
  policy that removes its own frame leaves nothing to run in.

**Nothing is decided until every argument has converted.** WebIDL converts a
member's arguments, in order, before its steps begin, and a conversion runs
the page's code as a default policy does: a toString or a getter that adds
the document's first policy, moves the element into another document, or
moves the range. So which document decides, whether it asks, and whether the
attribute named is a sink are read after the last conversion, and Chrome 159
answers so at every sink (`chrome_hand_converted.txt`: each row the first
policy added by the conversion, with a default policy and without). An
argument that is a string already runs nothing.

| the place | converted first | then read | cases (`converted`) |
|---|---|---|---|
| `innerHTML`, a shadow root's, `outerHTML`, `insertAdjacentHTML` | the position, the markup | the node's document, whether it is an HTML one, whether it asks | markup; moved |
| the HTMLUnsafe family, `parseHTMLUnsafe` | the markup, then the options' members | the node's document, or the method's | markup; moved |
| `parseFromString` | the string, the type | whether the window asks | markup |
| `createContextualFragment` | the markup | where the range starts now, that node's document | markup; moved |
| `document.write`, `writeln`, a made document's too | every argument, in order, joined | whether the document asks | write |
| a script's `text`, `textContent`, `innerText`, `src`; `srcdoc`; an object's `data`, an embed's `src` | the value | the element's document, whether it asks | text; write; moved |
| `setAttribute`, `setAttributeNS` | the namespace, the name, the value | the element's document, whether it asks, whether the attribute is a sink there | attribute; moved |
| an attached Attr's `value`, `nodeValue`, `textContent` | the value | whose Attr it is, that element's document | attribute; moved |
| `setAttributeNode` and the map's | nothing: an Attr has a string | | |
| `setTimeout`, `setInterval` | the handler, then the delay | whether the window or worker asks | code |
| `new Worker` | the address, then the options' members | whether the window asks | code |
| `importScripts` | every address, in order | whether the worker asks | code |
| `eval` | nothing: an object is answered back, not converted | whether the function's realm asks | code |
| `Function` and its kin | every argument, into one source | the same | code |
| `append` and its kin on a script | the values | nothing here; the script's prepare asks its document | text |

A `javascript:` address and a script at prepare have nothing to convert.

**After a callback, nothing learned before it holds.** The default policy is
page script. Most sinks ask where they convert today, which already lets a
toString run, and read the tree after. Three do not, and each reads again
after the check:

- setAttributeNode and an attached Attr's value: DOM's order is check, then
  "the Attr belongs to another element" (InUseAttributeError), then the old
  Attr looked up.
- a script at prepare: which document it is in now, and whether it is
  connected there. It is prepared where it is, by a window that is not asked
  again. It is not asked again whether it has started (§ 5.10).
- `document.write`: the parser and its insertion point.

**What a default policy may do during the call.** Each row is a case, run in
the sanitized build, and its answer is Chrome's (`chrome_hand_during.txt`,
section `during`).

| the callback | the sink then | held across the call, by |
|---|---|---|
| removes the element | innerHTML writes the detached element; outerHTML does nothing; insertAdjacentHTML beside it throws NoModificationAllowedError; a script at prepare does not run | the node, by the wrapper the engine's frame holds (`this`, or the Attr's); at prepare by `d_tree_change`'s holds |
| moves the element to another parent | outerHTML replaces it where it now is | the same |
| removes its own iframe | innerHTML, write, eval and Function finish in the old window; null answered still throws; no event is heard; a timer gives a number and never fires; a script at prepare does not run | the binding: a removed frame's window is torn down at the frames' turn, never under a running script. The value and its realm by the engine's frame |
| calls document.open() | innerHTML writes the element, now detached; a write goes into the new document | the node as above. The parser is read after the check |
| calls document.write() inside a write | the inner text goes first | the outer text is a string of its own, not the parser's |
| adopts the element elsewhere | the write happens; the first document judged and hears the event | the deciding document, by its binding, which outlives the script |
| sets the same sink again, a few deep | each inner sink finishes first; the outermost writes last | nothing shared: the check keeps no state on the element or the binding |
| the same without end | innerHTML throws RangeError "Maximum call stack size exceeded." (yonder's words are its error dialect's, with no full stop), eval throws EvalError (the RangeError is a policy that threw). Never a native overflow: each round passes the engine's own stack check, and a case runs it on a worker's thread too, whose stack is the smaller | |
| changes the script's text at prepare | the text the policy answered runs | the answer, a string of its own |
| gives the Attr to another element | setAttributeNode throws InUseAttributeError | the Attr, by its wrapper |
| self.close() in a worker | importScripts loads, eval answers, a timer gives a number and never fires; no later task runs | the worker's runtime: closing is a flag the loop reads after the task |
| makes a policy | it is made; "default" is refused as already existing | the factory, by the window |
| adds a `<meta>` policy | it counts for this sink (§ 5.5) | the list is immutable, so the one being read stays whole; step 5 reads the document's again |

**What each place reads again.** A place that asks may be answered after the
page has moved, changed or removed anything, so what it knew before the check
is only what it was called with. A row a place; the answer when something did
change is Chrome's, and the case is a row of the page named (`moves`,
`during`, `slots`, `documents` and `parsed` are `chrome_hand_<page>.txt`).

| the place | kept across the check | read again after it | when it changed | cases |
|---|---|---|---|---|
| `innerHTML`, `outerHTML`, `insertAdjacentHTML`, `setHTMLUnsafe`, on an element, a shadow root or a template | the node; what to write | the node's document, its parent, the context the markup parses in | written where the node now is, for that document; `outerHTML` of a node with no parent does nothing, `insertAdjacentHTML` beside one throws | `moves` sinks; `during` |
| a script's `text`, `textContent`, `innerText`, `src` | the element; the answer | its document, and whether the set prepares it | the answer is set, and the script is prepared by its document now, or not at all | `moves` sinks |
| `setAttribute` and `setAttributeNS` of a handler, `srcdoc`, `data`, an embed's `src` | the element, the name; the answer | the element's document, which compiles the handler or loads the address | a handler belongs to its new window; a load starts in the new page, or not at all with no window | `moves` attributes |
| `setAttributeNode`, an attached Attr's `value` | the element, the Attr; the answer | whose Attr it is, the Attr it replaces, the element's document | InUseAttributeError for one another element has by now; the text goes with the Attr wherever its element is | `moves` attributes; `during` |
| `createContextualFragment` | the range; the answer | where the range starts, the context there, that node's document | parsed in the context the range has now; the fragment is the document's the node is in | `moves` attributes |
| `parseFromString`, `parseHTMLUnsafe` | the answer | nothing of the page's tree | parsed all the same | `moves` attributes |
| `document.write`, `writeln` | the document; the text | its window, whether it takes writes, its parser and insertion point | written into the parser there is, a new one after `close()` | `moves` addresses; `during` |
| a string timer | the window; the answer | whether the window still runs timers | a number is answered and nothing fires | `moves` attributes; `during` |
| `new Worker`, `importScripts` | the constructor's realm; the address answered | whether the window may start one | a Worker that never starts | `moves` attributes; `during` |
| `eval`, `Function` | the engine's frame; whether the string was answered unchanged | nothing | the code runs in the function's own realm | `during` |
| a script at prepare, connected, filled or given a `src`, by any verb, a `document.write`'s parser included | the element | its type, `src` and text, whether it is connected, its document, that document's sandbox | not started when it is no longer connected or of no type that runs; prepared by the document it is in, and marked and never run where that has no window; its file runs when it has a `src` by now, the text refused or not; run again when the policy's own connect ran it | `moves` scripts; `during`; `documents` |
| the scripts after it in the same verb | nothing | each when its turn comes | one an earlier check took out or moved is judged where it is | `moves` scripts |
| a script its page's parser handed over | the item, by its index; the text asked about | the page's life; as a script at prepare, and that its document is still the parser's | as above, but one in another document by now is left to that one | `parsed`, held by `loop_script_changed` of the scripted host |
| a `javascript:` address | the item; the decoded source | the page's life | runs nothing in a window that is gone, in a document opened since, or in a frame moved; a navigation the policy began does not stop it | `moves` addresses |

A worker's start asks nothing beyond its constructor's check, and `createPolicy`
calls none of the page's code: neither has anything to read again.

### 5.7 Parser options

At an HTML fragment sink (innerHTML, outerHTML, insertAdjacentHTML,
createContextualFragment, the HTMLUnsafe family, parseHTMLUnsafe) in a
document some policy of which `requires`, before step 1 of § 5.5:

| the options given | the default policy | what happens |
|---|---|---|
| a TrustedHTMLParserOptions | not asked | the markup is taken as it is, string or trusted |
| anything else | has createParserOptions | called with ({runScripts, and `sanitizer` if given}, "TrustedHTMLParserOptions", the sink), for trusted markup too. Its answer is the options used, and the markup is taken with no createHTML call. A throw is thrown. Null or undefined: one event a policy, sample `sink\|`, and under enforce the TypeError "The TrustedHTMLParserOptions parser options transform failed and the 'default' policy failed to execute." Under report-only the given options stand and § 5.5 follows |
| a dictionary with `runScripts: true` or a non-empty `sanitizer` | has none | refused the same way, trusted markup too: "This document requires 'TrustedHTMLParserOptions' assignment.", or with a default policy "... parser options transform failed and no 'default' policy for 'TrustedHTMLParserOptions' has been defined." |
| any other | has none | § 5.5 |

parseFromString, srcdoc and write never ask it, and neither do innerHTML,
outerHTML, insertAdjacentHTML and createContextualFragment in a document
that is no HTML document: there the default policy is asked about the markup
and nothing else. The HTMLUnsafe family asks in both
(`chrome_hand_documents.txt`).

What yonder does with the answer: `sanitizer` present and not undefined is
the NotSupportedError the family throws today (DEBTS.md), since parsing
unfiltered markup a policy asked to filter is the one wrong answer.
`runScripts` in the answer means what it means in a page's own options
(TT-2a), and it also overrules createContextualFragment, whose scripts run
with no policy: absent or false in the answer, they are born started.

### 5.8 Refusals: what has changed when a sink is refused

**Rule: nothing.** The check is the conversion, so it is over before the
sink touches its target. Old children, attribute, `srcdoc` or script text
stay; no timer number is used; no worker starts; no mutation record is made.

| the default policy | a sink | eval, Function | a script at prepare | a `javascript:` URL |
|---|---|---|---|---|
| throws | its error; no event | EvalError; no event | does not run; no event | does not run; no event |
| null, undefined | TypeError; event | EvalError; event | does not run; event | does not run; event |
| a number or an object | its string is used; an object's toString is called once, and its throw is as "throws", with "Failed to execute 'invoke' on 'CreateHTMLCallback': " (or CreateScript, CreateURL) before a native error's message | EvalError unless the string is the source; no event | the string runs | the string runs |
| "" | taken | EvalError unless the source is "" | runs nothing | runs nothing |

**Make then commit.** An event record is allocated before the refusal is
thrown or the value taken. No memory for it under enforce: the refusal
stands and the event is lost, counted in the page's diagnostics. Under
report-only: the same count, and the value is taken. An engine refusal is
sticky, as everywhere.

### 5.9 The engine's check before a string is compiled (libjs patch 0072)

`JS_SetHostCanCompile(rt, cb, opaque)`, one per runtime, in 0071's words:

- **The callback.** `int cb(JSContext *ctx, JSValueConst source, int kind,
  JS_BOOL trusted, void *opaque)`: 0 compiles the source, -1 with an
  exception pending is what eval or the constructor throws. It cannot change
  the source.
- **Whose realm.** `ctx` is the realm of the eval function or constructor
  called, as 0071's.
- **When.** After 0071 has said what an object stands for, and before the
  parse, so a refused source with a syntax error gets the EvalError and not
  the SyntaxError. `source` is eval's string, or the whole function the
  constructor assembled.
- **`trusted`** is true for eval of an object 0071 gave a string for. For
  the constructors it is always false (D2).
- **It may run script**, which 0071's may not: the default policy is the
  page's. At both places the engine holds only values it owns, and a direct
  eval's frame is as it is across any call. Nothing is read before the
  callback and used after but those values.
- **No callback:** byte for byte upstream. `tools/test_js_prepare.py` pins
  the text and a runtime case runs each place without one.

Upstream's constructor compiles through `JS_EvalObject`, the function eval
uses. The check therefore sits in the two callers (`js_eval_value`, which
the direct and indirect evals share, and `js_function_constructor`), never in
`JS_EvalObject`, or Function would be asked twice.

| what compiles | asked |
|---|---|
| eval, direct or indirect, of a string or a TrustedScript; "" too | yes, `eval` |
| eval of anything else | no: it is returned unevaluated |
| Function, GeneratorFunction, AsyncFunction, AsyncGeneratorFunction, with or without arguments | yes, `Function` |
| a string timer | not here: § 5.5 checked and kept the text when it was set (sink `Window setTimeout`), and it runs by `JS_Eval` |
| a script element, a `javascript:` URL | not here: §§ 5.5 and 5.10, and `JS_Eval` |
| an event handler attribute's body | exempt, by the rule below |
| import(), a module, importScripts' text | no |

**The rule for row 21:** a handler's body was checked when its attribute was
set, and is never checked again. `slot_compile_body` first gives the body to
the intrinsic Function constructor, to refuse one that is not a function
body, and that call would reach the check. So the binding holds a flag across
that one call, and libdom's callback answers 0 while it is up. Page code
cannot run under it: both arguments are strings and the constructor is the
realm's own, so the call parses and returns. The flag comes down on every
way out. Its cases: a handler attribute set through a policy fires; one set
before a `<meta>` policy fires after it; `eval` and `Function` inside a
handler's body are refused; and a body that is not a function body leaves
the flag down (the next `Function` is refused).

**Its runtime cases** (`tools/test_js_runtime_host.c`, sanitized), beside a case a row of
the table above:

- the callback throws: its error is what eval and each constructor throw,
  and nothing was compiled;
- it calls eval and Function itself, once and without end;
- it forces a collection, with the only reference to the source being the
  engine's own;
- it changes the variable that was eval's argument: the first value is what
  compiles;
- a direct eval in a function: the source sees the function's locals and
  the callback does not;
- a syntax error with the callback refusing: the callback's error;
- no callback set, and one set and then cleared: upstream's answers.

Row 21's flag has two more: down after a constructor that threw, and down
after one refused memory while it parsed (an engine-refusal sweep over
`slot_compile_body`, asking a refused `Function` after each cut).

libdom's callback throws the EvalError "Evaluating a string as JavaScript
violates this document's Trusted Type assignment requirements."

### 5.10 The script element's text slot

The slot is "the text a compliant sink or the parser gave this script". Only
an unstarted script's slot is ever read. Keeping a second copy of every
inline script would cost each page its scripts' size again, so it is kept as
a state: one bit of the node's binding byte, and an entry in the binding's
table only once the two differ:

| state | means |
|---|---|
| SAME: the bit clear | the slot is the child text as it stands |
| EMPTY: the bit set, no entry | the slot is ""; a script a page creates, and any clone |
| KEPT: the bit set, an entry | the slot is some other text: a copy of it is in the binding's table, keyed by the node. The table holds 64 scripts not yet started; the oldest goes to EMPTY to make room, so it is asked about |

| event | the slot becomes |
|---|---|
| the parser ends a script (a page's, write's, a fragment's, DOMParser's) | SAME, unless a script changed its children while the parser read it: then EMPTY from that change, or KEPT, the text one of the three members below gave it, and what the parser adds after changes neither (`chrome_hand_slots.txt`, `during`) |
| HTMLScriptElement's own `text`, `textContent`, `innerText` set through § 5.5, policy or none | SAME. `innerText` given a line break makes `<br>` elements, which are no child text, so there it is KEPT: the text given |
| a clone or an import of it | EMPTY; "already started" is copied, so a run script's clone neither runs nor asks |
| its child text about to change by anything else, `innerHTML = TrustedHTML` and the `textContent` and `innerText` a script inherits included | an unstarted script's SAME becomes KEPT, the text copied before the change; EMPTY and KEPT stay, so a script is copied once however often it changes |
| `append`, `prepend`, `replaceChildren` on it, or `before`, `after`, `replaceWith` inside it, given a string or a TrustedScript | as the row above: Chrome checks nothing at these members, and a TrustedScript given to one does not make the script's text trusted (`chrome_hand_nodes.txt`) |
| a comment added, `split`, `normalize` | as the row above; the texts compare equal at prepare |
| adoption | the state goes with the node. Into another window's document a KEPT slot becomes EMPTY, the entry being the first binding's |
| the script starts, or its node is freed | the table's entry goes |

No memory for the KEPT entry: EMPTY, so the script is asked about. An SVG
script keeps none of this: yonder runs no SVG script.

**At prepare** (`d_script_connected`), after "already started" and before
the script is marked started or its type and `src` are judged, where some
policy `requires`:

1. EMPTY and the child text is "", SAME, or KEPT with the same text: go on.
2. Otherwise § 5.5 on the child text, sink `HTMLScriptElement text`, with
   its TypeError or the policy's error dropped rather than thrown.
3. Refused: return. The script is **not** marked started, so connecting it
   again asks again.
   But one with a `src` by now goes on, and runs its file.
4. No longer connected, or of no script type by now: return, unmarked, as if
   it had not been prepared. In another document by now: prepared there,
   which does not ask again (§ 5.6).
5. Mark it started. The answer is the text that runs. The child text does
   not change. The host is handed the text with the script
   (`os64_dom_script_text`), so `inline_source` and `run_inside` never read
   the children themselves.

A script with `src` and text, or of a type that does not run, is asked too. So where a policy `requires`,
`d_connect_collect` collects every script element, not only those of a type
that runs. A parser-inserted script is SAME and is not asked, but for one
changed while it was read: the host asks `os64_dom_script_asks` as the parser
hands it over and, when its turn comes, `os64_dom_source_judged`, a task of its
own, which asks before the script is started, as any prepare does, and says
whether it is still one to run there (`chrome_hand_parsed.txt`); inside a `document.write` it is prepared as any script a verb connects.

**A script with no text** is asked about by the same rule: one whose text was
taken out has a slot that is not "", so the policy is asked with "" and what it
answers runs; one that never had any is EMPTY with "" and is not asked. After
the answer, no `src` and no text to run leaves it unstarted
(`chrome_hand_slots.txt`, `empty`).

**Prepare has three doors, HTML's:** the script is connected, its children
change while it is connected, or it gains `src` while it is connected. TT-2a
builds the last two, so an empty connected script given a text node asks
then, and one given `text` through a policy runs then.

**A script connected again inside its own check runs once for each.** It is
marked only after the check, so the inner connect finds it unstarted, asks,
marks it and runs it; the outer prepare then goes on and runs its own
answer. Chrome does the same: a callback that connects it once gives two
runs, twice nested gives three, and an outer check that is refused leaves
one. Every run is a prepare that asked the policy and was answered, so none
is half done. Each prepare hands the host its own text, so the host's queue
takes the same element twice.

What bounds the depth is the engine's stack guard, and nothing else. A
callback that connects the script without end reaches it: the innermost call
throws, which that prepare drops as it drops any policy's throw,
and every prepare outside it that was answered runs. Nothing reaches the
page's `appendChild`. libdom's own frames are on the same stack the guard
measures, so a round costs the guard their size too.

After the outermost prepare returns, the script is started, once: marking is
setting a bit, and a second mark finds it set. Its slot's entry went at the
first mark, and a later one finds none. Cases: the three depths (1, 2, and 1
with the outer refused, that one with its count of violations), the endless
one in the sanitized build, and after each the bit and the entry read back
and the script connected once more, which asks nothing.

### 5.11 The violation event

| | |
|---|---|
| made | at the refusal, one a policy: a native record with every field copied |
| queued | on the binding's own task queue (`d_message_native`), so it is always heard in a later task, in the order raised |
| target, a window | the deciding document, never the element; it bubbles to the window |
| target, a worker | the worker's global. `onsecuritypolicyviolation` is not a name there |
| the document goes first | the queue is cleared with it and the record freed unheard, and where the window is kept for the next document, one raised in the document before is not heard in it (the DOM host's `frames door keep violation`). Chrome's too: `chrome_hand_enforce.txt`, section `event`, "a frame removed after its sink" (refused, and nothing heard) and "a sink in a frame already removed" (allowed: the markup goes in, nothing heard). So the check asks first whether the deciding document still has its browsing context |
| nobody listens | it is still queued: a listener added in the same task hears it |
| bounded by | the record's bytes are charged to the binding. Over it, the event is counted and lost (§ 5.8) |

Its fields: `documentURI` and `referrer` the document's; `violatedDirective`
and `effectiveDirective` the directive's name; `blockedURI`
`trusted-types-sink` or `trusted-types-policy`; `originalPolicy` and
`disposition` the policy's; `statusCode` the table's below, and 0 in a
worker; `sample` D12's, `sink|text` for a sink
and the name for a policy; `sourceFile` the running script's address as the
engine's stack names it, looked up in the window whose code is running, not the
deciding one, without its query (`chrome_hand_where.txt`), and "" for code
compiled by `eval` or `Function`; `lineNumber` and `columnNumber` from the same
frame. For `Function` the sample drops `(function anonymous` and its kin and
keeps the rest.

**The status.** What a violation says its document came with, by how the
document came, as Chrome 159 has it (`chrome_hand_status.txt`,
`chrome_hand_status_file.txt`, `chrome_hand_status_top.txt`). Those are
rows of a frame, and of some kinds for the page itself and for a frame in
a frame, where none answered otherwise:

| the document came from | `statusCode` |
|---|---|
| a server | its response's: 200, 404 |
| a `file:`, a `data:` or a `blob:` address | 200 |
| about:blank, a srcdoc, or no address | 0 (and the empty document a failed load leaves, not captured) |
| a `javascript:` address's string | the status of the document it replaces |
| `document.open()` | what it was before |
| a reload | as its address says above |

The Page holds it (`response_status`, frame_commit_facts), and the window
takes it with the document's policies. A sound in a frame, which yonder does
not show there, leaves an empty document that says 0. `PerformanceNavigationTiming`'s
`responseStatus` is the same number in Chrome; yonder does not have that
member.

### 5.12 `report-uri` and `report-to`

Chrome sends them. For each violation of a policy with `report-uri`, either
disposition, it POSTs `application/csp-report`, the event's fields in
`{"csp-report": {...}}`; with `report-to` naming an endpoint it reports there
instead. In a `<meta>` policy `report-uri` does nothing.

TT-2 parses past both and sends nothing. The reader keeps no field for them,
since nothing would read it. `originalPolicy` still shows them. A new DEBTS
row says so: "Content Security Policy violations are not reported to a
server". Its cost to a page is that its owner is not told; nothing in the
page can see the difference.

`script-src`, `'unsafe-eval'` and `'trusted-types-eval'` are not enforced:
yonder enforces no `script-src`, and TT-2 does not start.

### 5.13 WPT

`tools/test_yonder_wpt_host.c` delivers the two header names from a page's
sidecar with its document, and a worker script's with the worker. The
policy pages' lines are deleted from `[passing]` and taken again.

**Frames.** The runner leaves yonder's frames switch off, though the P5 has
it on. Turning it on takes a flag and some twenty lines: a frame's trip is
answered from the checkout by the fake libfetch, which already sends a
`.headers` sidecar, so a frame's policy arrives through libway as a real
one does. Tried on TT-1 it runs the whole directory, loses no pass and wins
eight. TT-2c takes it, for this directory; the frames then count, and the
other directories' lists keep the switch they were taken with.

With enforcement on, of 3,503 tests, **3,066 pass**: 794 of 951 on pages
with no policy, 2,272 of 2,552 on pages with one (1,445 of 3,478 passed
before it). The runner answers the policy pages' `pipe=header(...)` frames
itself. Every test that does not pass has its reason in the expectation
file's header, by group with its count; the largest is a WebSocket the
reporting pages end their wait with (201, which pass once that one line of
the page's support script is an event instead), and 75 are tests Chrome 159
does not pass either.

### 5.14 What TT-2 is held to

- every row of the enforcement captures replayed in yonder
  (`tools/test_yonder_tt_enforce.sh`). A row matches, or is equal but for
  the words Blink puts before a message, or is the answer of a member § 1.2
  leaves out, or is named in `tools/tt_captures/yonder_enforce.txt` with
  yonder's value under the DEBTS.md row that books it; the run counts each
  and fails on anything else;
- § 5.2's host test; 0072's runtime cases; the slot's tables, a case a row;
- a refusal sweep over: a list's making and copying, a refused sink's event,
  the names set, the KEPT entry;
- a page with no policy measured before and after, the table below on the
  host; the P5's number, `js-bench.js`'s part `sinks`, is the one that
  counts;
- § 1.2 (c)'s page gains its enforcing half, `trusted-types-enforced.html`,
  whose policy is a `<meta>`, so it needs no server.

**What it costs, on the development host** (`tools/frames_cost.sh`, one CPU,
the median of three runs of eleven rounds; ratios, not the P5's times). Before
is the slice below, whose sinks take a trusted value and check nothing.

| one call of | before | no policy | a policy that requires nothing | required, given a trusted value |
|---|---|---|---|---|
| `innerHTML = 'item'` | 3.84 us | 3.90 us | 3.92 us | 3.93 us |
| `setAttribute('title', ...)` | 457 ns | 488 ns | 480 ns | 537 ns |
| `setAttribute('onclick', ...)` | 501 ns | 521 ns | 520 ns | 659 ns |
| `eval('1')` | 1.18 us | 1.25 us | 1.25 us | 1.25 us |

A page with no policy pays 20 to 70 ns a call, and a list that requires
nothing costs it no more. A window holds 4,344 bytes more (2,341,477 from
2,337,133); making one takes the same 4.7 to 4.8 ms.
