# A script a script connects runs inside the verb

A classic inline script that a verb connects to a window's document
(`appendChild`, `insertBefore`, `replaceWith`, `append`, a range's
`insertNode`, and every other verb that inserts) runs before the verb
returns, as HTML's "prepare the script element" runs it "immediately". So
`s.text = 'var x = 1'; document.head.appendChild(s); use(x)` works here as
it does in other browsers. The page that asked for it: a sign-in page
injects a helper this way, `await`s a promise already settled, and reads a
global the helper defines.

## How it runs

libdom runs it (`window.c`, `run_inside`), inside the task already open,
with a raw `JS_Eval`: the libjs contract's rule for a binding that must run
script under a call (CONTRACT.md § Host tasks). libjs is unchanged.

- **The host decides, libdom runs.** `d_script_connected` marks each
  script started and asks the host through `options.script_connected`,
  which answers `OS64_DOM_SCRIPT_TAKEN` (the host has it: `src`, a module,
  an import map, a script refused) or `OS64_DOM_SCRIPT_RUN` (a classic
  script with no `src`: run it now). The provider borrow ends before the
  run, since the inner script is the page's own code. libdom then tells the
  host how it ended, `options.script_ran` with an `os64_dom_script_ran_t`.
  Every RUN gets one `script_ran` while the binding still delivers, in the
  order of a stack; RUN for any other kind runs nothing and is told
  `OS64_JS_BAD_ARGUMENT`.
- **The realm is the document's.** The script runs in the binding that owns
  the document it is connected to (`d_owner`): a script the page puts into
  its frame's document runs in the frame, and one the frame makes and the
  page connects runs in the page. With the cluster's settings it goes
  through `os64_js_realm_with_settings`, so the entry realm is that one.
- **No task of its own.** No deadline, no microtask checkpoint, no turn:
  the outer script's budget bounds it, and the jobs it queues wait for the
  outer's checkpoint, after the jobs queued before the verb.
- **The page's name.** It is compiled as an inline script of the page's
  (`d_script_inline`), under a name of its own when its element says how its
  imports are asked for, so its errors carry the page's address and line 1
  counts from the script, and `import()` resolves as an inline script's.
- **currentScript** is the script while it runs and what it was before
  afterwards, put back on every way out; a previous script that left the
  document is put back as null.
- **What it throws** is the window's `error` event at once, while
  `currentScript` is still the script (`d_report_named`, named
  `inline script`); the verb does not throw, and the next script of the
  verb runs.
- **A sticky failure** (the deadline, a cancel, a failed runtime) is left
  pending and uncatchable: `d_script_connected` answers -1 without marking
  or running the scripts after it, and `d_tree_change` releases its holds,
  frees its list and returns -1, so the verb throws it and the outer
  script ends with it.
- **The binding's own state is set back unconditionally.** The binding is
  not freed while a call is open (`os64_dom_depart_finish` asks for
  quiescence), so restoring `currentScript` and the attribution touches no
  freed memory; only `script_ran`, a call into the host, asks whether the
  binding still delivers. A binding departed inside the run is asked
  nothing more: the next script's borrow fails, so it is not marked.
- **No turn, no run.** A verb is reached only from script, so a turn is
  open; the guard (`os64_js_turn_open`) answers the impossible case with
  `options.broken` and `OS64_JS_BUSY`, and runs nothing.
- **Depth.** A script that connects a copy of itself ends where the engine's
  stack check throws, an ordinary exception at that level; the levels above
  run to their ends.

An empty script with no `src` is neither marked nor told (HTML's step 5
comes before the mark), so it runs when it is connected again with text.
Whitespace is not empty.

## yonder

`connected` (scripts.c) answers RUN for a classic script with no `src` the
page may run, after checking its length against `SCRIPT_SOURCE_MAX`, and
opens an item of `MODE_INSIDE` on the member's stack of open ones
(`inside_top`, `inside_below`). `script_ran` closes the top one, which must
be the script it names (else `broken`), and writes its record line under
`yonder_scripts_record_key`'s key: `ran in N us inside the script that
connected it`, `failed in N us inside ...: what it threw`, or `did not run
inside ...: why`. The record's FAILED line for a throw names the task that
connected the script, as it does for a listener's throw, so the script's own
line is where the two are told apart.
The item is no task: its time is inside the outer task's, which keeps its
own line and its own count, so the totals count it once. `retire` and
`member_end` close whatever is still open.

`MODE_INLINE` stays for what still goes through the queue: an import map a
script connects (registered after the verb, MODERN_WEB.md decision 1) and a
classic script too long to run, failed in its turn.

## The capture

`~/os64-opus-kit/script-inside/capture/` holds the page, run from
127.0.0.1 in Chrome 159 and Firefox 161. The tests assert where the two
agree, and Chrome's answer where they differ, which is HTML's and the WPT's:

- **c5a**, a script that removes a later script of the same verb: Chrome
  does not run it; Firefox 161 runs it in the outer loop.
- **c5d**, a script that moves a later script of the same verb: Chrome runs
  it inside the moving verb; Firefox 161 runs it afterwards, at its turn in
  the outer loop.

A `document.open()` from a script run inside, after load, throws here,
where other browsers empty the document: yonder does not replace a
document after its parse (`WRITE_ENDED`). The outer script goes on.

## Not built

Each is a DEBTS.md row:

- A connected script given text or `src` later (HTML's "children changed"
  and attribute steps) runs nothing.
- A range's `insertNode` computes its new offset before the insert, as the
  standard does, so an inner script that changes the parent's children can
  make it throw IndexSizeError after the node is in.

## Proof

- `tools/test_dom_script_inside.inc` (`--script-inside`, part
  `script-inside`): every verb, the order, `currentScript`, errors, the
  removed and moved cases, nesting, the kinds that never run, empty scripts,
  every task kind, a misanswered RUN, no turn, the sticky path, a departure
  inside the run, and the realms, with and without the cluster's settings.
- `tools/test_yonder_scripts_host.c` (`loop_inside`,
  `frames_inside_cases`; `YONDER_INSIDE_ONLY=1` runs them alone): the
  sign-in pattern, a write from the inner script at the parser's insertion
  point, the record and its time, a timer that connects a script counted
  as one task, an inner throw, `open` after load, and the realms and a
  frame removed by its own script with frames on.
- `tools/pages/script-inside.html`, from `file:`.
- `tools/test_script_inside_mutants.py`.
