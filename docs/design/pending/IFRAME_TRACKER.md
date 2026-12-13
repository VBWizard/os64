# Iframe tracker

[IFRAME_TRACKER.csv](IFRAME_TRACKER.csv) records the implementation of
[IFRAME.md](IFRAME.md), initially as **14 proposed mergeable slices**.
F1/F2/F3 remain dependency stages; `F.1` through `F.14`, `F.17` and
`F.18` identify individual implementation slices, and `F.15` and `F.16`
two follow-ups. Child tasks use `F.n.m` (for example `F.4.1`) and
appear beneath their parent. The design refresh merged as PR #528; design
approval does not complete implementation.

| Stage | Slices | Scope |
|---|---|---|
| F1 | F.1–F.5, F.17, F.18 | Realms and service routing; ownership/adoption; retirement; proxy security; publication; messaging; a port through postMessage |
| F2 | F.6–F.11 | The Page tree; a frame's birth and load; fairness and budgets; rendering; input; the record, acceptance and enabling |
| F3 | F.12–F.14 | Memory-fed documents; sandbox enforcement; coherent storage/events |

## The 2026-12-04 recut

The arc stopped on 2026-11-19 with F.1 to F.3 and F.16 done, F.4 and F.15
deep in child tasks, and no frame on screen. It resumes on the road
below, ruled by Chris (Q1): Fable runs it, Opus builds, Codex reviews,
and the work gathers on the `frames-integration` branch.

**The road to a frame a person can use**, three builders at a time at
most:

| Step | Slices | What exists at its end |
|---|---|---|
| 1 | F.17, F.6 and F.5 side by side | A host can publish a child's window; windows post to each other; yonder holds a tree of one Page. Nothing a person sees changes |
| 2 | F.7 | A frame has a document and runs its script, still drawn as the grey box |
| 3 | F.9 | The frame is drawn in its box |
| 4 | F.10 beside F.8 | The frame takes the pointer, the wheel and the keys; a busy frame starves nobody |
| 5 | F.11 | Recorded, replayed, measured, accepted on the P5 |

F.12 to F.14 follow, and F.15 after them: departed frames keep their
memory until then (Q2), and give it back when F.15 is built.

**The rules that keep a slice its size:**

- **A slice ends at something done in the browser or a host**, written in
  its row as "Ends when". A proof is evidence for that end, never the end.
- **A slice's child rows are set by its brief and number eight at most.**
  What a builder or a reviewer finds that the slice's end does not need
  becomes a DEBTS.md row or a line in F.11's list, in the same PR. It
  does not become another child of the slice in hand. Fable rules which
  it is.
- **One brief a slice, from Fable, before code**: the design sections it
  builds, its lifecycle table, its oracle by name, and what is out of it.
  A slice writes no validation or record document of its own; its
  evidence is its PR, and IFRAME.md gains one as-built paragraph.
- **Review**: the builder's own pass, one cold reader, Fable's read of
  the design and the lifetimes, then Codex until one clean round. By
  Codex's second round the fix is weighed against the problem, and a
  finding that needs a hand-made input or an unlikely chain is a
  DEBTS.md row.
- **Mutants run once, at the end of a slice** that has a pure core, never
  per task.

**The branch.** A slice's PR targets `frames-integration`. Fable merges
it after Codex's clean round, the slice's oracle, and a QEMU page load
(from F.7 on, one with `frames = on` and one with it off). `userland` is
merged into the
branch before each step is offered to Chris, so what he tests is what
would land. Nothing here reaches `userland` except through his review of
the whole branch. The tracker on this branch is the arc's state while
the branch lives.

This is a working cut, not a claim that the ownership or budget decisions
are settled. A slice's brief defines those decisions and its required tests
before code starts. Split or revise a cut when that proof needs it, keeping
the dependency graph and acceptance notes current. Each slice includes its
tests, review and documentation; there is no separate testing slice that
licenses earlier work to go unverified. F.11 additionally proves the
integrated host and enables the supported frame path.

Preparatory host changes remain inert in normal browsing until the combined
security, lifetime, framing-policy, resource-budget and scheduling contracts
are satisfied. Harnesses exercise them as they land. Unsupported sandbox
and srcdoc loads are refused, as IFRAME.md requires; visible frame support
must not expose an intermediate path that ignores restrictions.

## Upkeep

- Keep one parent row per slice, with a short scope/acceptance summary.
  At the start of a slice, record its initial child task list immediately
  beneath it using stable `F.n.m` IDs. Record
  both completed work and known remaining work; do not hide new obligations
  in a growing parent note. Familiar brief labels such as F4a–d may appear
  in task names without changing the numeric IDs supported by the renderer.
- Give each child a concrete result, status, dependencies where needed,
  implementing PR references and a concise evidence/qualification note.
  Child statuses are `todo`, `doing`, `done` and `dropped`; use `doing` for
  active design/code/review and state the phase in notes when useful. Mark
  design tasks as design work; completing them does not complete the
  corresponding implementation. Detailed proofs remain in the slice briefs.
- Mark tasks discovered after the initial list with an `ADDED YYYY-MM-DD`
  note giving the reason and the introducing PR when known. Preserve that
  marker after completion. The F.4/F.15 lists reconstructed in #669 are a
  retrospective baseline, not a claim that those tasks were all known when
  the slices began. New discoveries after that baseline use the ADDED marker.
- Keep completed tasks visible. Append newly discovered tasks without
  renumbering existing IDs. In a slice begun before the recut, split a
  broad remaining task when concrete work emerges, preserving its
  acceptance obligations and dependency references; a slice begun after
  it keeps to its brief's child rows (§ The 2026-12-04 recut).
  Tasks may span multiple coherent PRs; this breakdown does not prescribe
  smaller PRs. Task counts measure listed results, not effort percentages,
  fixed PR counts or estimates of remaining time.
- The builder updates its slice through `todo`, `design`, `design-review`,
  `code`, `review`, `p5` where hardware acceptance applies, and `done`.
  `todo` means a proposed cut without a completed implementation brief.
  Record a blocked state in notes while retaining the current lifecycle
  status. Retired plans become `dropped` with a reason rather than vanishing.
- A branch changes its own slice and child rows. A planned split or dependency change
  may update the affected plan rows together, with the reason documented.
  Carry forward predecessor updates when stacking or rebasing; do not reset
  another slice's status to an older snapshot.
- Prepare each implementing task's `done` flip and `done_in` PR number in
  its final commit after its required checks and acceptance. The parent
  retains its lifecycle status until the full slice contract is satisfied;
  completed foundations do not close remaining acceptance tasks.
  On `frames-integration`, `done` therefore means merged there. A board
  rendered from a slice's worktree describes that branch, including its
  prepared completion flips; use `frames-integration` for the arc's
  status, and `userland` for what Chris has accepted.
- Keep the short acceptance boundary in notes when adding results or links.
  Test details may live in the PR or brief. Security/lifetime review and
  leak-enabled host checks follow IFRAME.md; P5 evidence belongs to slices
  that change observable frame behavior.
- Run the checker before committing or pushing tracker changes:

  ```sh
  python3 -I tools/tracker.py --csv docs/design/pending/IFRAME_TRACKER.csv --prefix F --quiet
  ```

Render/open the board with `tools/tracker.sh iframe [worktree]`.
[Shared tool documentation](../../../tools/TRACKERS.md) covers the format
and launcher. The iframe rows do not modify HTTP/2's tracker or its upkeep
rules. Workers and the remaining browser roadmap are separate arcs.

F.2's accepted implementation comprises F.2a native ownership and F.2b
bindings. F.3's [retirement brief](IFRAME_F3_RETIREMENT.md) separates F.3a
libjs lifecycle/job ownership and F.3b DOM departure/failed-child isolation.
Their completed parent rows retain the implementing PRs and acceptance
receipts. The F.3 contract retains bounded slots and the runtime-wide overrun
fallback; it does not enable frame loading or independent reclamation.

F.4 and F.15 have task-level histories and remaining-work rows. Their parents
retain the slice lifecycle until full acceptance is met. Cross-slice dependencies
refer to the specific required task where possible; a task must not depend
on its own parent's completion.

F.15 and F.16 track the retained-realm reclamation and child-local overrun
recovery follow-ups. They are not prerequisites for F.3. F.11 has explicit
alternative evidence gates: reclamation proof or accepted Tier 1 session
realm-consumption/refusal measurements; recovery proof or accepted Tier 1
frame-budget measurements on the P5. Record the chosen evidence and retained
limitations in F.11 acceptance. Measurements satisfy the shipping gate but
do not mark an unimplemented reclamation/recovery row done. These alternatives
are in notes rather than unconditional dependency edges.
