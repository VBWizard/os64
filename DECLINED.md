# DECLINED.md — true, understood, and not being fixed

DEBTS.md is the ledger of work that WILL be done: every row there names a gate,
and when the gate fires the debt is paid. This file is the other half. A row
here is a finding that is **correct** — the analysis held, the failure is real
and reachable in principle — and that os64 is choosing to live with anyway.

**The bar is a comparison, not a severity.** A finding is declined when the
FIX costs more than the BUG, counting the fix's own risk: new code in a path
nobody walks is new code that can be wrong, and a ledger entry is cheaper than
a mistake in a place nothing tests. So the question is never "how bad would
this be" alone — it is "how bad, times how often, against what the cure costs
and what the cure might break."

That comparison has a shape worth writing down, because it caught the authors
of this file out once already:

- **A cheap fix is not a candidate.** If the change is a handful of lines in a
  path that already exists, FIX IT. Writing the row costs more prose than the
  patch costs code, and the row then has to stay true forever. Most findings
  that *feel* like edge cases fail here — they are rare, and they are also
  four lines.
- **RARE IS NOT THE SAME AS ADVERSARIAL.** os64 has three users, so a bug in
  ordinary use is unlikely to be MET. But a program that dials strangers'
  machines — gopher, os64get, the resolver, telnet — takes input chosen by
  somebody else, and the odds that input is hostile do not fall because the
  user count is small. One careless server is enough, and it does not have to
  know you exist. A finding whose trigger is "what a remote peer sends" is
  judged on blast radius, not on population.
- **Say what would reverse it.** Every row names the thing that would make
  this worth paying. A declination with no reversing condition is a decision
  nobody can revisit, which is how a ledger becomes a graveyard.

Rows leave this file in both directions: a reversing condition that fires
moves the row to DEBTS.md (or straight to a patch), and a row that turns out
to be WRONG — the analysis did not hold — is deleted, not amended.

Not to be confused with DEBTS.md's "explicitly NOT debts" list, which is a
third thing again: those are ratified DESIGN CHOICES that were mistaken for
defects. A row there is not a bug anybody is living with; it is the system
working as ruled.

| Declined | Why it is not worth paying | What would reverse it | Source |
|---|---|---|---|
| **Kept bytes bound to their record by length.** The replay runner takes a kept page's `<name>.html` as the page when its length is the record's `bytes:`, its index when its lines are the record's `kept lines:`, and each product `.d/<n>.js` or `.css` by its index line alone (number, kind, address, job identity), with no size at all (docs/design/pending/REPLAY.md § 3). So page bytes of the same length swapped in under a record, or a stale product of ANY length under a number this page's index uses, are replayed as that page's. And a census record of version 2 (written with `keep_pages` off, so saying neither `kept:` nor `kept lines:`) that lacks `end` is read whole by tools/yonder_records.py, so one cut short by an interrupted copy tallies short. | The possibility, for the page's bytes, is a copy from the P5 interrupted between a record and its bytes, with the two from different sessions AND the stale bytes exactly the same length; for a product, a copy interrupted inside `.d/` with a stale file under a number this page's index uses. The corpus is the person's own, written by one yonder under the claim's exclusive open and copied whole, and on the P5 the claim's rule that `.d` must not exist yet keeps any other page's products out of a fresh folder. For a census record, the same interrupted copy, cut after its verdict. The severity is one page's verdict wrong, named by its address in the diff. The cure is a content digest written by yonder and checked by both readers, a new index version, the vectors and mutants for each check: a format change in every reader to guard against an accident the corpus's own handling does not produce. | A corpus merged from more than one machine, or shared beyond its author (someone else's kept pages replayed here). | Codex, PR #326 round 7 (`tools/test_yonder_replay_host.c`, the length check), and round 9, comment 4349257915 (a version 2 census record without `end`); declined by Fable on Chris's challenge, 2026-10-22 |
| **The reader bounds a record by its grammar and nothing else.** The replay's readers refuse what docs/design/pending/REPLAY.md § 2's grammar refuses, and take a value inside it as yonder's: a `script seconds` outside the setting's 1-60, a `zoom` outside 250-5000, a status reason, final address, content type or charset longer than the `way_head_t` buffer the replay copies it into (truncated there), and a kept `.txt` whose name is no claim's (`rp_seq` answers 0 and the page replays under sequence 0) are each replayed. A `tz:` is recorded as the environment gave it, so a malformed `TZ` (which yonder's local time passes over for the machine's offset) is replayed as that string, and the replay's local time falls back to the harness's offset instead. And the harness's defaults for a version 1 page (its cookies and clock) are the runner's own constants: its judged replay record carries the values its window was given as `cookies:` and `clock:` and names them on `REPLAY inputs defaulted:`, and the diff compares those names, not the values, so two replays by runner builds whose constants differ are compared. | Every value yonder writes is within yonder's own bounds: the script time is the validated setting, 1-60, before it is written; the zoom is 250-5000; the head strings are written from the same fixed buffers the replay copies them into; every name is a host and a sequence the claim made. A record outside them is one yonder did not write: a hand-edited or damaged file in a directory only yonder writes, on one person's machine. And a value a person states with `--window` is theirs to state, a malformed `TZ` is the person's not to set, and two runner builds whose constants differ are two harnesses, both built by the person running the diff. The severity is a wrong verdict on a page somebody edited by hand. The cure is a bound per value in both readers, with vectors on both sides of each and a mutant per bound per reader. | A corpus from any writer but yonder, or shared beyond its author. | Codex, PR #326 round 8, comments 4348535439 (script seconds), 4348535476 (head fields past their buffers), 4348535462 (a name no claim writes), and round 9, comments 4349257939 (a malformed `TZ` recorded as given) and 4349257953 (defaulted inputs compared by name); declined by Chris, 2026-10-22 ("a controlled environment") |
| **A `javascript:` link's string result does not replace the page.** HTML § 7.4.2.3.3 has two halves: the address's code runs in the page, and when it evaluates to a string, that string becomes a new document, the page navigated to. yonder runs the code (`yonder_scripts_address`) and drops its result. | No kept page wants it: the corpus's `javascript:` links are `void(0)`, a function call, or a statement, whose result is undefined. A page that relied on it (`javascript:'<p>hi'`) shows the old page where a browser shows the new string. The cure is a document replaced from a string: a navigation with no request, a stream fed from memory, history for a page with no address of its own. | A kept page whose link evaluates to a string, or a bookmarklet the person uses that does. | MODERN_WEB_BRIEFS.md § Slice 0c, declined by Fable in the brief, 2026-10-22 |
| **An animation's parts that together cover the view are not charged for a whole view something else forced.** yonder's cost rule (MOTION_COST_MS) charges no animation for a paint of the whole view that something other than an animation forced, a scroll or a layout (`whole_forced`, `whole_take`). An animation that marks several parts in that display frame, none as big as the view but together covering it, is exempt with the scroll's paint, though its own parts would have repainted the whole view anyway. Such an animation whose own whole paint is over the limit is not held to it in the display frames a scroll shares, so long as the person keeps scrolling. | What yonder keeps of the parts is one rectangle round all of them (`s_parts_reach`), and "the reach covers the view" is just as true of two small parts in opposite corners. Charging on it would hand a cheap animation the scroll's whole paint, and one frame over the limit stops an animation until the page is left (DEBTS, "A single over-limit animation frame from a cause outside the animation stops it until the page is left"): a false charge is permanent, a false exemption is not. Where a backdrop GREW the reach, its growth is evidence the parts reached across the view, and that error is accepted toward charging (`backdrop_damage`). And the escape ends by itself: at the first display frame nothing forced, the same parts' paint is charged, and the animation stops there (`tick_charged_cases`, the case of a tick's parts covering the view). The cure is a record of the parts' true coverage beside the reach. | A record of what the parts truly cover (not their bounding rectangle), kept cheaply enough for every mark; or an animation seen escaping the limit on a page whose scrolling never stops. | Codex, PR #875 round 2, comment 4851971518 (`backdrop_damage`); declined by the frames arc's coordinator, 2026-12-09 |
