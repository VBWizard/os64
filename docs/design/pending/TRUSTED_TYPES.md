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
- **(c) A page a person can try.** `tests/pages/trusted-types.html` shows
  its steps on the page, in a person's words: make a policy and use its
  value; assign a plain string under an enforcing response and see it
  refused; see the violation the refusal raised.

**Two slices, stacked** (§ 4). TT-1 is the API with nothing enforced; TT-2
is enforcement, built on TT-1's branch. Each gets its own Codex rounds.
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

A later run without `--update` holds the branch to that file.

### 1.3 Where Chrome 159 and the specification differ

| # | What Chrome does | What the specification says | Capture |
|---|---|---|---|
| D1 | `trustedTypes.getTypeMapping(ns?)` exists: a new object on every call with no argument or "", null for any other namespace | not defined | `chrome_type_mapping.json`; `shape` and `api` rows |
| D2 | `Function(...)` whose every argument is a TrustedScript is refused under `require-trusted-types-for` (EvalError): Chrome checks the source it assembled. Firefox 161 accepts it | to be read against the specification's string-compilation check in TT-2's design; TT-2 matches Chrome either way | `req` rows, sink `Function`; `firefox_secure.txt` |
| D3 | A default policy that CHANGES its input is refused for eval and Function (EvalError), even under Report-Only | to be read in TT-2's design | `chrome_extra_secure.txt` |
| D4 | A `javascript:` URL in a frame does not run under enforcement, even with the parent's default policy: it runs in the child document, whose factory has none. Firefox ran it through the parent's default policy | to be read in TT-2's design | `req` rows, sink `iframe.src javascript:` |
| D5 | The 364 event-handler attributes Chrome knows are the attributes `getAttributeType` answers TrustedScript for | the specification asks the element's event-handler content attributes | `chrome_type_mapping.json` |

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
  the type table is generated.

TT-1 brings the `none` rows (1,782; the capture has no policy there) and
the rows every mode shares for the API. TT-2 brings every other mode's rows.
That way each branch commits the rows it is held to.

What the capture says is in the kit's design state. The parts that decide
the design follow.

- **The names.** A window has TrustedHTML, TrustedScript, TrustedScriptURL,
  TrustedTypePolicy, TrustedTypePolicyFactory, TrustedHTMLParserOptions,
  SecurityPolicyViolationEvent and `trustedTypes`. `trustedTypes` is an
  accessor with no setter that answers the same object on every read. A
  worker has the same set without TrustedHTMLParserOptions, its policies
  have no `createParserOptions`, and its `trustedTypes` is on
  WorkerGlobalScope.prototype. No interface can be constructed.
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
  - The one thing that is not plain stringification: **eval(TrustedScript)
    evaluates its text** (HostGetCodeForEval), while eval of any other
    object returns it unevaluated.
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
inside the same helper, so no sink is touched twice. The kit's design state
§ 2 lists the sinks, each with its entry, its current conversion and where
TT-2's check goes. The table moves into this document with TT-2, beside the
code it describes.

### 3.2 One type table

`getAttributeType`, `getPropertyType` and `getTypeMapping` answer from one
table generated from `chrome_type_mapping.json`, and TT-2's attribute check
reads the same table. So the answer a script reads and the check yonder
makes cannot disagree. A test fails if the table and the capture disagree,
as `tools/test_gpu_tables.py` does for the WebGL family.

### 3.3 Lazy from birth

The window's eight names and the worker's seven are host autoinits (libjs
patch 0070, LIBDOM.md § The families). The first touch of any one of them
makes the family: every interface, and the realm's factory. A page that
never asks pays only for the property slots. The family is one row of
`families.c`'s table.

The window-proxy listing debt applies to this family as it does to WebGL's:
with `frames = on`, the first listing of `window` makes it (DEBTS). The
proxy-listing slice's cure covers both.

### 3.4 The engine's hook for eval

`eval(TrustedScript)` must evaluate the value's text. That is Chrome's
behaviour even with no policy, so TT-1 is wrong without it. The hook is a
libjs patch, the smallest that does the job:

- In `JS_EvalObject`, a non-string object is offered to a host callback,
  which may answer the text the object stands for.
- With no callback installed, the engine behaves byte for byte as upstream
  does.
- It has a test case each way, and a line in UPSTREAM_REVIEW.md.

TT-2 adds a second patch, a host check before compiling a string, which is
reviewed then.

### 3.5 Lifecycle

| thing | made | holds | lives until | freed by |
|---|---|---|---|---|
| factory, one per realm | the family's first touch | the default policy (none or one), and the two empty values once read | the realm's teardown | the binding's drain, as `crypto`'s instance is |
| policy | createPolicy, after every option is read and every check has passed | its name and its callbacks (JS values, marked) | garbage; the default policy is also held by its factory | its class finalizer |
| trusted value | a policy's createX, or the factory's empty values | its kind and its text (a JS string, marked) | garbage | its class finalizer |
| TrustedHTMLParserOptions | createParserOptions | the converted dictionary (marked) | garbage | its finalizer |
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
- The eval hook (§ 3.4).
- SecurityPolicyViolationEvent waits for TT-2, where something fires it.
- The DEBTS row of § 1.2.
- The WPT directory added to `tools/wpt_fetch.sh`, its expectation file,
  and the two numbers of § 1.2.
- **Cases:**
  - the capture's `none` rows, replayed in yonder's five realms;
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
- SecurityPolicyViolationEvent, fired with the capture's fields.
- The DEBTS row deleted.
- The page of § 1.2 (c).
- **Captures owed before TT-2's code:**
  - writeln's sink name, and the javascript: URL's sink name and realm;
  - whether append, prepend, before, after and replaceWithHTMLUnsafe are
    sinks;
  - a default policy that throws, or answers null, at a sink;
  - a name refused in a worker;
  - document.write with several arguments;
  - parseFromString with a type other than text/html.
