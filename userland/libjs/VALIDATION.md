# JavaScript foundation validation

Worktree: `.worktrees/js-runtime-foundation`, branch
`codex/js-runtime-foundation`, base `b55c3770`. This foundation has no libjs.so
or runner; runtime headers and examples are interface proposals for review.

- `tools/test_js_contract_headers.sh`: manifest hashes verified; runner/job
  examples syntax-check with the cross compiler; custom binding syntax-checks
  with host compatibility headers and upstream system-include warning scope.
- `tools/test_js_engine_host.sh`: PASS. The five pinned engine files, patched
  in a disposable directory to omit Atomics while retaining stack checks,
  execute arithmetic, BigInt, regex, JSON, one Promise job, host-capability
  absence checks, and recursive stack failure. Follow-up cases verify engine
  reuse and retained jobs after script/job exceptions, rejected-promise handling,
  and class-ID slot reuse. A run with a PATH containing the required tools but
  no ripgrep passes; a deliberately ineffective patch is rejected by the
  Atomics profile guard. This uses host libc and libm, not the os64 wrapper.
- `tools/test_js_support_host.sh`: PASS. ASan/UBSan string boundary fixtures
  pass; the existing heap host battery plus size-query cases passes 215 checks,
  including operation-specific diagnostics for free/realloc/size-query misuse.
  LeakSanitizer needs permission to inspect/suspend threads through ptrace;
  the recorded leak verdict comes from normal-exit runs with that permission.
  It remains enabled for the string fixture. The existing heap death harness
  uses longjmp and deliberately leaves corrupt allocator state, so its battery
  is separate from that sanitizer executable.
- Authored source and documentation pass `git diff --check`; the byte-identical
  upstream import retains its original whitespace, and the unified patch retains
  space-prefixed blank context lines. These two paths are excluded from the
  authored-file whitespace check. `tools/stale_refs.sh` was read in full:
  follow-up hits are the existing public-header link and live status shorthands
  for prefixed enums in js.h, not retired APIs. It reports no new superlative
  claims. Removed class-ID/accessor signatures have no remaining live callers.
- Strict `make -C userland -j8` and root `make -j8`: PASS. The unchanged kernel
  is built to package the guest image; existing ignored build dependencies
  were copied from the main checkout into this isolated worktree.

Guest evidence: a fresh QEMU boot of the rebuilt image ran
`/tests/testrun jssupporttest`: 1 passed, 0 failed, 0 skipped. The dispatcher
accepted the fixture's `0x4A535550` (JSUP) badge. `/tests/testrun malloctest`:
4 passed, 0 failed, 0 skipped, including the four-thread and death fixtures.
Both dispatcher runs returned status 0.
The guest's `/lib/libos64.so` was copied through `/home` and compared with
`userland/bin/libos64.so`: byte-identical, 789272 bytes. The VM used disposable
copies of both worktree disks, with FIFO/QMP monitor helpers copied into `/tmp`
from the main checkout. Boot and all commands ran in one foreground tool
process because the validation executor terminates background processes when
the foreground command completes.
The VM was stopped after capture. `make` builds the boot/root image; the separate
`disk/os64_data.img` target created a fresh home disk for this validation.

The library prerequisite code is isolated in commits `f7f3c8c1` and `d15828f1` on
`codex/js-support`; the interface and source-preparation work is stacked above
it on `codex/js-runtime-foundation`. The main checkout's concurrent work is
preserved separately.
R0 behaviour, target QuickJS C adaptation, maths conformance, runtime limits,
unhandled rejections, cancellation, leaked-value fatal handling, and browser
integration are not validated by these foundation checks.

## R1 target adaptation evidence, 2026-10-01

Worktree `.worktrees/js-target-port`, branch `codex/js-target-port`, base
`a426386d` (merged PRs #188 and #189). This slice implements the private target
adapter and engine build; it does not implement the os64 runtime API or runner.

- `make -C userland -j8 js-core`: PASS, strict cross compilation of all five
  engine files and the four adapter files, then a partial link with the required
  cross-libgcc helpers. No upstream original was modified.
- `tools/test_js_port_target.sh`: PASS. The remaining imports are exactly 32
  maths functions and 18 libos64 services (plus the linker GOT marker); no host
  libc, pthread or unresolved compiler-helper names remain. The target binding
  example compiles. A symbol-only shared link with trap-only dependency libraries
  has 186 engine exports, including `__JS_FreeValue` and `__JS_FreeValueRT`,
  matching the compiled example's engine imports. Adapter/compiler helpers stay
  hidden; the ELF has SysV hashes, named dependencies, no text relocations and
  no writable/executable LOAD segment. These traps provide no maths or OS
  behavior and are not production binaries or guest evidence.
- `tools/test_js_port_host.sh`: PASS. The sanitized source/adapter build passes
  675 checks; the actual cross-built core and its integer helpers, linked into
  a host fixture executable, pass 437 checks. Both use host libm and controlled
  heap/clock/syscall inputs. Cases cover rounded-capacity accounting, failure
  rollback, integer/truncation/stream formatting, diagnostic ties-even versus
  JavaScript ties-away rounding, epoch/subsecond conversion, negative dates,
  expanded years, timezone signs and DST transition boundaries, BigInt, regex,
  JSON, stack checks, Promise jobs, repeated lifecycle and constructor allocation
  failure cleanup, including a caller-owned constructor ceiling and distinct
  budget/OS-allocation failure flags. ASan makes upstream use large allocations
  instead of small-object arenas, so the builds have different constructor
  allocation inventories; the sweep measures each rather than hard-coding it.
  ASan covers the host-built engine; ASan/UBSan cover the adapter and fixture
  support. The prebuilt cross core is not sanitizer-instrumented. LeakSanitizer
  stays enabled for normal exits; its thread inspection requires ptrace
  permission, which was available for the recorded normal-exit leak checks.
  The separate fatal processes exit immediately through
  the host exit hook, which verifies the full os64 JSFA badge and maps it to
  host status 99; this is not a guest exit-status observation.
- `tools/test_js_contract_headers.sh` and `tools/test_js_engine_host.sh`: PASS,
  including hashes for the expanded patch series. The baseline engine probe
  intentionally remains an engine-only host check with patch 0001.
- Strict `make -C userland -j8`: PASS. R1's explicit core target is separate
  from the default image population. Adding libjs/libmath to the placement map
  leaves the existing libraries' assigned addresses unchanged.

This initial R1 handoff did not include a QEMU engine run, libmath numerical
evidence, production `libjs.so` link or runner. Production linkage is added in
the review follow-up below. R2 must add its embedding operations and capability
policy before default image registration.
The allocator's generic fallback realloc references remain visible in the audit;
wholesale teardown reclamation and its allocation-ledger proof remain later work.

## R1 review follow-up evidence, 2026-10-02

The branch merges `userland` at `d5eecf1b`, including the accepted M1 library
(PR #191, merge `3b509e8b`) and the shared-library dependency corrections
(PR #193). The placement conflict retains both libmath and libjs in the map.

- The zero-byte allocation fatal fixture failed against the previous adapter:
  both normal suites passed, but `js_malloc(0)` returned rather than taking
  the invariant-failure path. The corrected adapter diagnoses
  `zero-byte allocation`; `js_realloc(NULL, 0)` remains allocation-free and
  an existing block resized to zero is released.
- `tools/test_js_port_target.sh`: PASS. The maintained test builds the real
  production `libjs.so` with `--no-undefined`, checks its two named dependencies,
  verifies all 32 maths and 18 libos64 imports against their real exports, and
  retains the 186-symbol engine surface and ELF protections. Generated core
  and formatter dependencies identify libmath's public `math.h`; the duplicate
  private header is removed. Dry runs freeze binary inputs to verify that
  changing either `libjs/shared.mk` or `tools/app_bases.py` schedules a relink
  through its direct prerequisite.
- `tools/test_js_port_host.sh`: PASS, 675 sanitized source/adapter checks and
  437 cross-core host checks, zero failures. Host libm remains the numerical
  substitute for these execution fixtures. Leak detection remains enabled on
  normal exits with ptrace permission. Separate processes for leaked values,
  clock failure and zero-byte allocation pass for both builds, checking the
  named invariant diagnostic and full JSFA badge through the host exit hook.
- `tools/test_js_contract_headers.sh`, `tools/test_js_engine_host.sh`, and
  strict `make -C userland -j8`: PASS.

The real dependency link is build evidence, not guest engine execution or a
new numerical conformance measurement. R2, the runner, and combined QEMU
acceptance remain open.

## R2 runtime core evidence, 2026-10-02

Worktree `.worktrees/js-runtime-core`, branch `codex/js-runtime-core`, base
`ef43d227` (merged R1). This implements eight runtime operations alongside the
186-symbol engine API. File/output/argument helpers, the runner and normal
image/licence registration remain separate work.

- Strict `make -C userland -j8 js-runtime-test` and root `make -j8`: PASS.
  Runtime and guest-consumer code retain `-Wall -Wextra -Werror`; root builds
  the unchanged kernel and normal image. Existing ignored dependency sources
  were copied from the main checkout. The optional consumer's `jsembedtest`
  slot is `0x14800000`; its addition preserves all 161 existing application
  addresses. The normal image does not include libjs or this consumer.
- `tools/test_js_port_target.sh`: PASS. The core retains 32 maths and 18 os64
  imports. The real shared library adds `os64_micros`, exports eight wrapper
  operations, and retains its two named real dependencies, SysV hash and ELF
  protections. Adapter/compiler helpers remain hidden. Binary inputs, including
  the runtime object, are frozen in dry runs to verify direct relink edges.
- `tools/test_js_contract_headers.sh`: PASS, including the four-patch manifest
  and unchanged upstream-original hashes.
- `tools/test_js_runtime_host.sh`: PASS, 475 checks with the actual target core
  and libmath objects; 2,539 with the engine source instrumented by ASan. Both
  use the actual cross-built M1 maths, controlled host heap/syscall fixtures,
  ASan/UBSan wrapper/support code, normal-exit LeakSanitizer and zero live
  fixture allocations. The target engine/math objects themselves are not
  sanitizer-instrumented. ASan bypasses engine arenas, so the constructor sweep
  measures 1,086 native allocations versus the target profile's 54. Cases cover
  repeated lifecycle, ABI mismatches, native callbacks/classes/finalizers,
  teardown/re-entry guards (including aliased outcomes), absence of host/shared
  capabilities, exceptions/reuse, cumulative jobs and deadlines, rejection
  checkpoints and safe diagnostics, source/memory limits, clock/heap failure,
  truncation, serialized class slots and real cross-thread cancellation.
  LeakSanitizer remains enabled with its required thread-inspection permission.
- Separate fatal fixture processes for leaked values and active destruction
  pass with both profiles. The host exit hook checks the full JSFA badge and
  maps it to host status 99; the guest observations below independently verify
  the os64 status.

Constructor refusal initially reproduced four defects in the pinned source.
The actual target profile exposed GC-list retention of a freed raw context
and an unchecked global-variable object allocation. The finer sanitized sweep
also exposed a leaked lazy-global value and a second release after Proxy's
consuming property installation failed. Patch 0004 fixes those four sites;
upstream originals remain byte-identical. The target raw-context regression
and both complete constructor-failure sweeps pass after the corrections.

The first guest run overlapped the kernel's late memory measurement with our
consumer commands. The JavaScript fixture passed, but the background teardown
measurement reported losses. A second boot waited for the kernel test before
running commands: two independently measured quiet windows passed with zero
loss. This distinguishes the consumer fixture's result from the first boot's
background measurement; it is not a kernel fix or proof of concurrent-test
isolation. Final guest results and returned-library hashes are recorded below.

The final QEMU run (VM 56204, eight cores) used this worktree's normal ISO and
disposable copies of its root/home images. The root copy received the explicit
`js-runtime-test` ELF at `/tests/jsembedtest`, `libjs.so` at `/lib/libjs.so` and
the retained QuickJS licence. After a 45-second quiet boot, the kernel teardown
test had passed before any consumer commands ran. `/tests/jsembedtest` then
reported **280 checks, zero failures, 37 native calls**, including the real
monotonic deadline and finalizer re-entry checks. Husk's captured full exit
status was `0x4A535254` (JSRT). Separate `--leak` and `--active-destroy` runs
diagnosed their intended invariants and returned `0x4A534641` (JSFA).

Guest `cp` copied the three loaded library files to `/home`; after `sync`,
`vmget` returned them for byte-for-byte comparison with the build outputs.
All three matched:

| File | Bytes | SHA-256 |
| --- | ---: | --- |
| libjs.so | 4,486,952 | `492f6da78cd8995ff2b8dbaf597692aff119f37efe5b94e8337d5cff667977ef` |
| libmath.so | 150,400 | `3e9cfc3b62a863895bec2291975bd97c568ea713c5744150b0a83d97bfa0c6ae` |
| libos64.so | 789,248 | `514270439f291eb2f1a738010f703934c6e2224fe4086acdd88bd3f03fd2315c` |

The screenshot showed both intended fatal diagnostics and a returned Husk
prompt; the VM was stopped after extraction. These were scratch-image
insertions, not additions to the normal image's installation rules.

This core fixture is not a C1 runner, full ECMAScript/numerical conformance
suite, complete interrupt-coverage audit, browser integration test or J1/J2
acceptance. Production limits remain unselected. Structured line/column data
remains unavailable, and stack overflow remains an ordinary engine exception
because no reliable wrapper-owned stack-failure signal is exposed.

## R2 helper slice evidence, 2026-10-02

Worktree `.worktrees/js-runtime-helpers`, branch `codex/js-runtime-helpers`,
stacked on core commit `45cae4fc` in PR #194. This adds `run_file`,
`install_output` and `install_args`; the shared library now exports eleven
embedding operations plus the 186 engine symbols. There is no C1 runner change.

- Strict explicit guest-consumer build and root `make -j8`: PASS. Normal image
  installation and application placements are unchanged by the helper slice.
- Target/ELF/dependency/relink audit: PASS, 32 maths and 22 os64 imports with
  real libmath/libos64 dependencies. The core's own inventory remains 32 maths
  and 18 os64 imports. Header/manifest checks and shell syntax: PASS.
- Maintained host suite: PASS, **642 checks** with the actual target engine and
  M1 maths; **2,784 checks** with ASan on the engine. Both retain ASan/UBSan on
  the wrapper/support fixtures, enabled normal-exit LeakSanitizer and zero live
  fixture allocations. Both intentional fatal modes retain their expected JSFA
  badge. The original core cases run along with the helper cases.
- Added cases cover copied UTF-8 arguments, empty arguments, invalid masks and
  pointers/counts, installer repetition and post-evaluation refusal, native
  helper re-entry, selected names and existing console-member preservation,
  embedded-NUL conversion, partial/zero/error writes, conversion exceptions and
  deadlines, fixed-property installation errors, avoiding a console getter,
  constructor-independent installer allocation-failure sweeps, argument memory
  ceilings, short/empty/exact/oversized file reads, file-buffer allocation and
  memory-ceiling failures, cancellation during loading, owned close on failure,
  first read/close error precedence, loading before the deadline, BUSY without
  opening input, file exceptions/reuse, and late deadline-overflow refusal
  preserving the previous completed turn's state. The named os64 close errors
  exercised here are NOT_COMMITTED (`-3`) and DEFERRED (`-5`).

QEMU VM 56205 used this worktree's normal ISO and disposable root/home copies,
with the explicit consumer, libjs and QuickJS licence inserted into the root
copy as in the core run. The existing kernel teardown test passed after a
45-second quiet boot, before consumer commands. The consumer passed **319
checks, zero failures, 38 native calls**, including real os64 file creation,
12,000-byte file loading/growth, Promise draining, empty/missing input, copied
arguments, selected output names, borrowed output lifetime and byte comparison
of output containing an embedded NUL. The captured full status was JSRT
(`0x4A535254`); both intentional fatal modes returned JSFA (`0x4A534641`).

After guest `cp` and `sync`, returned library copies matched the build files
byte for byte:

| File | Bytes | SHA-256 |
| --- | ---: | --- |
| libjs.so | 4,510,744 | `022cf37e1d0bc5a7e2a11379df6221a967c327902ae6835a906a8536601c7c49` |
| libmath.so | 150,408 | `d1a505d69987c9c22f1348cabae50a6db7703133e704ee6e8e58dbb90b99dfc8` |
| libos64.so | 789,264 | `8004c9774c27eb6ad51c24fa4fa1ab09f8bbc245d64322a88b02912492951bd8` |

The screenshot showed the expected invariant diagnostics and returned shell
prompt; VM 56205 was stopped after extraction. These fixtures validate the R2
library handoff; Opus's C1 integration, independent V1 validation, normal
image/licence registration and J1/J2 acceptance remain separate gates.

## PR #195 output transaction correction, 2026-10-02

The P2 finding was reproduced at `9af1f2a9`: a failing combined install replaced
or leaked `print`, and console-only retry retained that unselected capability.
The initial target-core negative control reported seven failed assertions,
including the resulting unwanted output bytes. Those shared regressions now
pass on both host profiles and inside os64.

The correction stages selected functions/atoms and retains complete property
descriptors before publishing. Failed attempts restore prior data/accessor
values and attributes or remove newly published names. The borrowed handle and
installation flag commit after publication succeeds; a function seen by a
property trap before commit cannot write. A trap or allocation refusal that
prevents restoration retires the runtime rather than leaving it reusable.

- Final maintained host suites: **698 target-engine checks** and **2,890
  sanitized-engine checks**, zero failures and zero live fixture allocations,
  with normal-exit LeakSanitizer enabled. The allocation sweep also checks
  absence of staged capabilities on failure. The sanitized accessor-publication
  sweep checks restoration of getter identity and property attributes; the
  target arena profile has no native allocations for that replacement fixture.
  A separate native exotic-property case proves that staged callbacks cannot
  write and that rollback refusal retires the runtime.
- Strict explicit consumer and root builds, target import/export/ELF/dependency
  and relink checks, and contract/manifest checks: PASS. The published symbol
  inventory and required libraries are unchanged by this correction.
- QEMU VM 56206: **365 checks, zero failures, 41 native calls**, with JSRT
  (`0x4A535254`) and both intended JSFA (`0x4A534641`) fatal statuses. Shared
  transaction cases cover non-object/accessor console rejection, fixed `log`
  and `print` targets, original print identity/attributes, getter non-execution,
  preserved console log and console-only retries. The kernel teardown test
  passed before consumer commands after a quiet boot; the VM was stopped after
  screenshot and file extraction.

All three returned guest library files matched the current build byte for byte.
The corrected libjs is 4,520,760 bytes with SHA-256
`00e6b3eb776b2cd0bff140ff7788ed3bbb2ccdad3b4a22ef0763d81312844b98`.
libmath and libos64 retain the sizes and hashes in the helper-slice table above.
These are scratch-image runtime observations; C1, independent validation and
normal image integration remain separate work.

## PR #195 EOF-before-growth correction, 2026-10-02

The second P2 finding was reproduced at `2fd6007d` with two failed assertions:
4,095- and 8,191-byte sources evaluated successfully through the buffer API
under measured memory budgets, but file evaluation exhausted those budgets.
The old reader grew at the buffer boundary before checking for EOF.

The reader now probes one byte at an intermediate buffer boundary. EOF keeps
the existing terminated-source capacity; extra input is retained after growth.
Probe read errors preserve their service code, cancellation is observed before
growth, and these outcomes still close the owned input. The wrapper's direct
file-to-evaluation handoff is distinct from the engine's compiler allocations.

- Maintained host suites: **822 target-engine checks** and **3,014
  sanitized-engine checks**, zero failures and zero live fixture allocations,
  with normal-exit LeakSanitizer enabled and expected fatal badges. Cases cover
  both boundary sizes, equivalent buffer evaluation, one byte beyond each
  boundary, probe read/close error precedence, cancellation on a positive/EOF
  probe, short reads preserving the probed byte, and growth-allocation refusal
  after the extra byte is confirmed. Construction accounting is measured for
  each engine profile. Extra-byte sources can fit the sanitized profile's
  budget; the actual guest profile reaches its memory limit after growth.
- Strict explicit consumer and root builds, header/manifest checks, target
  import/export/ELF/dependency and relink audits: PASS. Symbol inventories and
  dependencies are unchanged.
- QEMU VM 56207: **395 checks, zero failures, 41 native calls**. Both boundary
  sizes pass file and buffer evaluation under the same measured budget; the
  additional-byte fixtures return LIMIT/MEMORY. The full JSRT success status
  and both intentional JSFA fatal statuses match expectations. The kernel
  teardown test passed after a quiet boot before consumer commands. The
  screenshot showed the returned shell and expected invariant diagnostics;
  the VM was stopped after extraction.

Guest copies of all three libraries matched the current build byte for byte.
libjs is 4,521,008 bytes with SHA-256
`5e5be11499c7bf5f12bacb20c94ea0002595f4b31142823f561f38bf1160e5ba`.
libmath and libos64 retain the sizes and hashes in the helper-slice table above.
C1, independent validation and normal image integration remain separate gates.

## V1 consumer acceptance, 2026-10-02

Worktree `.worktrees/js-validation`, branch `codex/js-validation`, based on
merged M1/R1/R2/C1 at `a2e409a7` plus task-status documentation `2b3ee4cb`.
The maintained consumer and provenance/inventory are in `tools/js_acceptance`;
the host runner is `tools/test_js_acceptance_host.sh`. This suite does not include
R2's `cases.h` or private runtime state. Quinn authored both R2 and this suite;
independent review accepted the V1 packet in
[PR #197](https://github.com/VBWizard/os64/pull/197), merged as `99df2636`.
The observations below record its execution evidence.

The initial persistent OS-allocation-refusal fixture crashed in
`find_own_property`, reached from `build_backtrace` while converting a thrown
object. The builder borrowed `current_exception`; backtrace allocation could
replace that exception and free the object still being used. Manifest patch
0005 retains the error through assembly and frees the temporary buffer on early
failures. The reproducing fixture is unchanged in its refusal/conversion
behavior and now returns HOST_FAILURE, refuses reuse and destroys with zero
live allocations. The isolated `--diagnostic-oom` process also passes with two
refused OS allocations and zero live allocations in both host engine profiles.
The patch covers the shared builder used by its native, bytecode and parser
callers. Public ABI/layout, symbol inventories and capabilities are unchanged.

- `tools/test_js_acceptance_host.sh`: **383 checks, zero failures** for each
  of the actual target-core/M1-maths and ASan-instrumented engine profiles.
  Host-only diagnostic refusal verifies complete allocation reclamation;
  ASan/UBSan cover the wrapper and consumer/service/support code. The second
  engine is instrumented with ASan, with individual allocations instead of
  the target's small-object arenas. Maths remains the target objects; neither
  executable depends on host libm. Normal-exit LeakSanitizer stays enabled;
  the recorded run had permission for its thread inspection. The leaked-value
  fatal processes verify the full `0x4A534641` badge through a host hook mapping
  it to host status 99; their immediate exits are separate from leak checks.
- Upstream selection: **55 functions passed, zero failed, four skipped** in
  each host profile and the guest. The skip reasons explicitly name the absent
  `std.gc`/`os.setTimeout` host capabilities. Assertions and fixed expected
  values come from the original pinned files, including the 2,000-digit pi
  expectation. A negative control rejects a deliberately incorrect expected
  value. The manifest covers the complete selected-file driver inventory of
  59 functions, not test262 or the other upstream test files. Retained files
  and licence match the pinned archive hashes; generated drivers are separate.
- Regression checks: runtime **822 target-core / 3,014 sanitized-engine
  checks**, zero failures and zero live allocations; runner **196 fake-runtime
  / 38 real-library checks**, zero failures. The existing fatal runtime modes
  pass. Header/manifest checks, target import/export/dependency/relink audits,
  and strict root/explicit-consumer builds pass.
- Fresh QEMU VM 56209: **375 checks, zero failures**, normal process status
  **0**, and a separate leaked-value process with actual guest status
  **`0x4A534641`**. Guest coverage includes native/absent capabilities, copied
  arguments and selected output, source/job callback re-entry, recoverable
  exceptions and retained jobs, rejection/reuse, jobs and diagnostic memory
  ceilings, real invalid-handle output failure, GC marking/cyclic finalization,
  and cancellation teardown. Persistent OS allocation refusal is host-only;
  guest diagnostic exhaustion uses the runtime's memory ceiling. The quiet
  boot passed the kernel teardown test before commands; pre/post boot totals
  were 31/34 passed and zero failed. The screenshot showed the returned shell
  and intentional invariant diagnostic. Disposable images and named-pipe VM
  helpers were used, and the owned VM was stopped after extraction.

The guest consumer and three libraries returned through `/home` match the
checkout's build byte for byte:

| File | Bytes | SHA-256 |
| --- | ---: | --- |
| jsaccepttest | 121144 | `b10589a743b139340b5f8c3d278c1f0c0b9f321a09d52173c571f39ef390635b` |
| libjs.so | 4521208 | `2a19576a70357459099e2b3f87e1de30aee82cbc00f9c3783fee13afb439499f` |
| libmath.so | 150400 | `9e488810d9e45876bbb3095029e75f4c6188025ea2a17c552ce5a718299e1434` |
| libos64.so | 789240 | `fbfbf8b3978faf89507643c35acaf48b47700c29e671d304ad8c0c75c27430b1` |

This V1 validation image received the optional consumer and matching libraries
through scratch-image installation; normal image/licence delivery belongs to I1.
J2's measured stack headroom, production defaults and floating-point scheduling
acceptance remain separate. No new P5 execution was performed in this packet.

## I1 standard-image integration, 2026-10-02

Worktree `.worktrees/js-integration`, branch `codex/js-integration`, based on
reviewed and merged V1 `userland` `99df2636`. The root GNUmakefile installs
`/bin/js`, `/lib/libjs.so` and the pinned QuickJS notice on both the ext2 root
and FAT rescue volume. Existing libmath/libos64 and libos64's FreeType dependency
remain in both library inventories. Both image targets depend on the pinned
notice source and install it at `/etc/licenses/quickjs.txt`. The engine, runtime,
runner, ABI and kernel are unchanged by this packet.

- `make -j8`: **PASS**, a strict fresh kernel/userland/image build. Ignored
  toolchain dependency sources and Limine build files were copied from the
  existing checkout. `make -C userland -j8 js-acceptance-test` and the separate
  normal home-image target pass. Logs: `/tmp/js-i1-strict.log`,
  `/tmp/js-i1-consumer-build.log` and `/tmp/js-i1-home-build.log`.
- Contract/header/source-manifest and target import/export/ELF/shared-dependency/
  relink audits: **PASS**, recorded in `/tmp/js-i1-headers.log` and
  `/tmp/js-i1-target.log`. The target core retains 32 maths/18 os64 imports;
  the production library retains eleven runtime/186 engine exports and
  32 maths/22 os64 imports, with direct libmath/libos64 dependencies.
- `python3 tools/test_js_image.py`: **18 byte comparisons passed**. The runner,
  four-library recursive dependency chain and pinned notice match the build
  on the standalone ext2 image, combined-disk ext2 root and FAT rescue volume.
  Direct `js` and `libjs.so` DT_NEEDED sets match their contracts; recursive
  traversal includes libos64's FreeType dependency. The notice matches its
  manifest SHA-256. Independent scratch copies with FreeType or the QuickJS
  notice removed from FAT each cause the audit to fail with the missing path.
- Fresh BIOS/QEMU boots: **ext2 root VM 56210 and FAT root VM 56211 pass**.
  Scratch copies preserve the normal root disk's payload. Only the optional
  consumer and test inputs are added to the home image. The ext2 run uses the
  normal ISO/default entry; the FAT run uses the same kernel and disk with a
  temporary ISO configuration selecting the FAT partition GUID. Captured
  command lines and screens confirm the intended root selections. Each boot
  passes 31 pre-boot, 34 post-boot and three late checks, including the quiet
  task-teardown test before JavaScript commands.
- After both VMs stop, read-only `e2fsck -fn` on each scratch disk's ext2
  partition and home partition returns **0**, with no filesystem errors.
  Logs: `/tmp/js-i1-fsck-{root,home}.log` and
  `/tmp/js-i1-fat-fsck-{ext2,home}.log`. `git diff --check` and
  `tools/stale_refs.sh` pass.

Both boots run `husk /home/i1-checks.sh`, staged in the disposable home image:

| Input | Observed result on both roots |
| --- | --- |
| `js -e 'print(6*7)'` | stdout `42`, status 0 |
| `js /home/i1-script.js alpha -v` | copied arguments `/home/i1-script.js\|alpha\|-v`, then Promise output `42`, status 0 |
| `echo 'print(21*2)' \| js -` | stdout `42`, pipeline status 0 |
| `js -e 'throw new Error("i1-marker")'` | diagnostic contains `i1-marker`, status 1 |
| `js /home/i1-primes.js \| wc -l` | `1229` lines, pipeline status 0 |
| `/home/jsaccepttest` | 375 checks, zero failures; 55 upstream functions passed, zero failed, four explicit host-feature skips; status 0 |
| `/home/jsaccepttest --fatal-leak` | intentional engine invariant diagnostic, actual guest status `0x4A534641` (`1246971457`), shell returns |

The argument file prints `scriptArgs.join("|")` and queues
`Promise.resolve(42).then(print)`. The primes file prints each prime from 2
through 10,000 using trial division through the square root. The consumer and
selected upstream fixtures are the unchanged merged V1 suite. The run uses the
libraries already installed at `/lib` on the selected normal volume.

The runner, four libraries, notice and optional consumer copied through `/home`
match the checkout's artifacts byte for byte on both roots:

| File | Bytes | SHA-256 |
| --- | ---: | --- |
| js | 32120 | `e0db9c65f41209a5fa7ed0e5dfe5b468e9883abd2e83893f46d4178741dde7f3` |
| libjs.so | 4521216 | `ee6ee651455fb61529808c2acec4516142fb278a418c52b6d24a1cbdaefbf72d` |
| libmath.so | 150400 | `58dd1965c1c5847a2bc4fc627c72e170bc3e0693c1d813a01de5a2f44162a8c1` |
| libos64.so | 789248 | `6b5bf5858aa4518fe70130bb9b99454b08bf8a33581e6522b71268fe2d776a02` |
| libfreetype.so | 1817032 | `62031b9d2224e27735003f11b8a2625286a6d761f0c2418ac51e23ca5c20f31a` |
| quickjs.txt | 1130 | `598fd7fc928e4350abce36e337ba5a1346923c5c692f5be92c3d8e29ddd7c18d` |
| jsaccepttest | 121152 | `6d6ae0f1ddd26439c9fe1deb9f03bc837474268b189f2461834c55a4ccea6452` |

Harness inputs and scripts are at `/tmp/os64-js-i1-harness/fixtures`,
`/tmp/js-i1-guest-run.sh` and `/tmp/js-i1-fat-guest-run.sh`. Captured outputs and
statuses use `/tmp/js-i1-guest-*` and `/tmp/js-i1-fat-guest-*`; the acceptance
files are `acceptance.txt`. Quiet-boot and full kernel logs use
`/tmp/js-i1-{quiet-kernel,kernel}.log` and
`/tmp/js-i1-fat-{quiet-kernel,kernel}.log`. Screenshots
`/tmp/js-i1-guest.png` and `/tmp/js-i1-fat-guest.png` show the returned shell and
intentional invariant diagnostic. Both owned VMs were stopped after extraction.
These temporary files supplement the maintained audit and documented commands;
they are not installed in the product image.

I1's implementation and acceptance are published in
[PR #198](https://github.com/VBWizard/os64/pull/198) for independent review. No new
P5 run or full ECMAScript conformance is claimed. J2's stack measurements,
production limit defaults and floating-point scheduling acceptance remain
separate at this I1 handoff, when the runner defaults were provisional. J2's
profile and acceptance are recorded below.

## J2 standalone profile and scheduling, 2026-10-02

Worktree `.worktrees/js-acceptance-limits`, branch `codex/js-acceptance-limits`,
based on reviewed and merged I1 `userland` `1b874edd`. The maintained guest
consumer is `tools/js_measure/consumer.c`, with a register-state helper in
`fp_pause.S`, built by the optional `js-measure-test` target. It uses public
runtime/binding APIs and `/proc/self/maps`, without private runtime fields or
kernel changes. Its README specifies sampling boundaries and the run procedure.

The standalone profile is published by the header helper
`os64_js_default_limits()`: **64 MiB engine memory, 256 KiB engine stack,
4 MiB source, 60,000 ms execution and `UINT64_MAX` jobs**. The runner and
standalone API example share it; command-line overrides are retained. The
values retain C1's defaults after measurement. There is no struct/layout,
export or ABI-identifier change. Creation still requires explicit positive
limits. The default deadline bounds ordinary Promise work; `--jobs` supplies
an explicit practical count cap. Native operations remain responsible for
bounded behavior and their own stack/heap use.

Fresh final QEMU boots use **eight CPUs (VM 56213)** and **one CPU (VM 56214)**,
each passing **105 J2 checks, zero failures**, status **0**. Both use the normal
root image; only the optional consumers and test inputs are added to scratch
home images. Earlier single-CPU measurement VM 56212 passed 99 checks before
the disturbance negative control and source-ceiling workload were added; final
acceptance uses the 105-check consumer on both configurations.

The consumer identifies its usable mapped 1 MiB native stack, then samples RSP
inside callbacks while recursion reaches an engine stack exception. Four
shapes at three budgets retain at least 128 KiB sampled headroom and permit
runtime reuse. The final one-/eight-CPU stack rows agree:

| Shape | Engine budget (KiB) | Reached depth | Sampled stack use (bytes) | Sampled headroom (bytes) |
| --- | ---: | ---: | ---: | ---: |
| Simple recursion | 128 | 207 | 133296 | 915280 |
| Eight live locals | 128 | 171 | 132720 | 915856 |
| Accessor recursion | 128 | 161 | 132928 | 915648 |
| Simple plus 64 KiB native frame | 128 | 207 | 198848 | 849728 |
| Simple recursion | 256 | 417 | 264336 | 784240 |
| Eight live locals | 256 | 346 | 264320 | 784256 |
| Accessor recursion | 256 | 325 | 264128 | 784448 |
| Simple plus 64 KiB native frame | 256 | 417 | 329888 | 718688 |
| Simple recursion | 768 | 1257 | 788496 | 260080 |
| Eight live locals | 768 | 1043 | 788464 | 260112 |
| Accessor recursion | 768 | 980 | 788128 | 260448 |
| Simple plus 64 KiB native frame | 768 | 1257 | 854048 | 194528 |

This supports retaining the 256 KiB standalone profile and 768 KiB runner cap
for the measured cases. RSP sampling is not a watermark of every instruction,
and frame costs depend on source/compiler/host calls. No safety guarantee for
arbitrary native callbacks or future script-to-layout calls follows from this
table. The native-stack configurability debt remains a browser-measurement gate.

Six checked workloads use the default profile. `JS_ComputeMemoryUsage` records
engine allocation charges at explicit callbacks; these are samples, not a
global peak or process RSS, and exclude wrapper/host input allocations. The
4 MiB comment-heavy input is fixture-owned host memory, copied through the
ordinary bounded library execution path. Durations are single observations
in QEMU under the session's host load, not a comparative CPU benchmark:

| Workload | One CPU (microseconds) | Eight CPUs (microseconds) | Sampled engine charge (bytes) | Jobs |
| --- | ---: | ---: | ---: | ---: |
| Primes through 10000, count 1229 | 53315 | 52405 | 151232 | 0 |
| JSON, 10000 records retained through stringify/parse | 443116 | 560587 | 4524192 | 0 |
| 8 MiB Float64Array, filled and checked | 1314427 | 1293601 | 8547952 | 0 |
| BigInt Fibonacci, 10000 steps / 2090 decimal digits | 64558 | 63673 | 157040 | 0 |
| Promise continuation chain | 2732645 | 2724171 | 163424 | 100000 |
| Source at 4 MiB ceiling, comment plus native probe | 228573 | 577007 | 4353664 | 0 |

Retaining 64 MiB memory and a 60 s deadline leaves room around these workloads;
the 4 MiB input case establishes the chosen source ceiling. They define a
configurable standalone starting profile, not the needs of every program or
P5 hardware. Existing runtime/runner suites cover the enforcement of overridden
limits and failure classification.

The scheduling phase creates two independently owned runtimes. Their callbacks
set distinct sentinels in **all sixteen XMM registers and two occupied x87
registers**, with different x87/MXCSR rounding controls. Assembly keeps that
state live around existing yield/sleep syscalls, compares the occupied x87
values, x87 control/status/tag fields, MXCSR and XMM values, then restores the
caller's saved state. It compares neither empty x87 values nor reserved FXSAVE
bytes. An intentional XMM/x87/MXCSR disturbance is rejected with all three
error bits for controls, x87 and XMM, proving the negative control.

Both workers complete **129 pauses each, zero state mismatches**, including
Promise callbacks. Script checks retain arithmetic, signed zero/NaN, maths,
number formatting and JSON behavior under normal rounding. Atomic peer counters
observe progress while paused: one CPU records 96/95 observations, eight CPUs
113/114. Proc reports record **259/141 intervening process switches** respectively.
The single CPU forces competition for the same register hardware; eight CPUs
exercise the normal SMP configuration. This establishes the tested FXSAVE/
SSE2 scheduling profile, not AVX/XSAVE, signal-frame coverage or forced CPU
migration.

Other final acceptance:

- Strict root and explicit consumer builds pass; logs are
  `/tmp/js-j2-final-strict.log` and `/tmp/js-j2-final-consumer-build.log`.
  Contract/header checks and target import/export/ELF/shared-dependency/relink
  audits pass in `/tmp/js-j2-headers.log` and `/tmp/js-j2-target.log`. The
  library retains eleven runtime and 186 engine exports.
- Runner host suites pass **196 stand-in / 38 real-library checks**, with
  ASan/UBSan wrapper/runner code, target core/M1 maths and normal-exit leak
  inspection. `/tmp/js-j2-cli-host.log` records the run; caller sanitizer
  options were preserved and leak detection was not disabled.
- Normal-image audit passes **18 byte comparisons**, including the recursive
  library chain and pinned notice, on standalone ext2, disk ext2 and FAT.
- Each final guest also passes V1's **375 checks**, **55 upstream functions
  passed / four explicit host-feature skips**, status 0. CLI expression,
  arguments/Promise, stdin, exception/status and prime-pipeline cases pass;
  each pipeline produces **1229**. The rebuilt runner at `--stack 768K` reports
  stack overflow with status **1**. The separate invariant fixture returns
  the full guest JSFA badge **`0x4A534641`**, decimal **`1246971457`**.
- Both quiet boots pass 31 pre-boot, 34 post-boot and three late checks,
  including task teardown before the JavaScript commands. After stopping the
  owned VMs, read-only `e2fsck -fn` on each ext2 root and home partition returns
  **0**. Logs use `/tmp/js-j2-{1,8}core-fsck-{root,home}.log`.
- `git diff --check` passes. The stale-reference report is reviewed: its two
  path hits, `docs/design/pending/JAVASCRIPT.md` and `kernel/include/thread.h`,
  come from rewriting the debt row. Both files remain present and their
  retained references are valid; neither path is retired. No added superlative
  comment claims are reported.

The copied measurement/acceptance consumers, runner, four libraries and notice
match their corresponding build/source bytes on both final guests. Relevant
artifact identities:

| File | Bytes | SHA-256 |
| --- | ---: | --- |
| jsmeasure | 50064 | `064a3a61baa4483c8b55b2f6a4f95a8b38177618a43b230227a96207a12ff2a2` |
| jsaccepttest | 121184 | `4e6bb2e83b50942c583670b097ea538ec45199659d056fe561c5d08e33557188` |
| js | 32336 | `f477bfd7f8c0d80c688486e3396fdb40ea83992031eaf6a232d202294e8f30c1` |
| libjs.so | 4521296 | `de0dcd6df091a9d8d3c608c399a3c2f1e172161ff912763e81767f96952462c1` |
| libmath.so | 150408 | `1a017343bf18c539c4f4935b51407db60af676c22f4748b63dccd7d76e905094` |
| libos64.so | 789272 | `29e3447278237735c714a7050ed3dce3d51fb7fa3f1f64ef78d748323215d36a` |

Harness preparation and foreground run scripts are
`/tmp/js-j2-prepare-harness.py` and `/tmp/js-j2-final-guest-run.sh`. Raw final
measurements, statuses, V1 output, CLI output and copied binaries use
`/tmp/js-j2-final-{1,8}core-*`. Kernel logs have `quiet-kernel.log` and
`kernel.log` suffixes; screenshots `/tmp/js-j2-final-{1,8}core.png` show the
returned shell and expected invariant diagnostic. Temporary artifacts
supplement the maintained sources and documented procedure.

J2's implementation and acceptance are ready for independent review. The
accepted R2/V1 suites provide lifecycle, failure, ownership, cancellation,
Promise, date/numeric and separate fatal evidence; this packet closes the
named stack/defaults/scheduling measurement gaps. It does not claim full
ECMAScript conformance, a complete interrupt-coverage audit, arbitrary native
stack safety, browser scheduling/layout acceptance or a new P5 run.

## Combined D7/D10 callback interfaces

The additive callback-safe budget check preserves existing ABI layouts and the
standalone profile. The pre-D8 D10 target audit reports twelve runtime exports
and the unchanged 186 engine exports. Runtime suites pass 906 target-core host
checks and 3098 sanitized-core host checks, with 53 native calls and no live
allocations. D10's browser/DOM/guest geometry evidence is recorded in
[DOM_D10.md](../../docs/design/pending/DOM_D10.md).

## D8 opt-in teardown validation, 2026-10-05

Implementation on `codex/dom-d8` is validated and approved by Fable.
The additive creation/reporting APIs preserve the existing fatal default and
public ABI layouts. [TEARDOWN.md](TEARDOWN.md) records the allocator/global and
native-ownership audit; [DOM_D8.md](../../docs/design/pending/DOM_D8.md) records
commands, counts, guest hashes, limitations and the D7 integration handoff.

Maintained runtime suites pass **939 target-engine host checks** and **4,163
sanitized-engine host checks**, zero failures/live allocations, including 10,000
reclaimed leaks per profile, tracked constructor refusal sweeps and a live
peer runtime. Five separate fatal controls pass per profile. Independent V1
consumer suites retain **383 checks each**, 55 upstream functions passing and
four explicit skips. Runner suites retain **196/38 checks**. Manifest/header,
production symbol/dependency/relink and teardown object audits pass.

Final QEMU VM 56309 passes **437 checks**, zero failures, 41 native calls and
JSRT status. Across 10,000 leaked runtimes its live heap bytes and block count
are unchanged, and heap verification passes. The delivered library and fixture
match the build byte for byte. The default leak still returns the full JSFA
badge. Yonder's host fixture passes **2,080 checks**, including counted/logged
lost-wrapper reclamation and a subsequent clean page. Joined D7 validation and
new P5 acceptance remain separate gates.

## D8/D10 joined userland validation

Joining D10 with `userland` `7c5431e3` retains callback-safe budgeting and
creation-selected teardown reclamation together. The target audit verifies
fourteen runtime exports and 186 engine exports. Runtime host suites pass
1,023 target-core and 4,247 sanitized-core checks, with zero failures/live
allocations. The browser suite passes 2,128 checks with geometry, native
overrun retirement and logged lost-wrapper recovery; the DOM suite passes
4,592 checks. Header, production link and teardown allocation/global audits
and the strict image build pass. These joined results are host/target-build
evidence; the guest measurements in the preceding sections retain their
original scope.

## D11 legacy arguments validation

D11 adds a hash-checked browser legacy arguments helper (patch 0007, after
D8's 0006) without changing the standalone inherited property. On `userland`
the target audit reports 187 engine exports and nineteen runtime exports. Browser binding tests cover explicit installation,
snapshots retained beyond return, recursive innermost-frame selection and
strict/arrow refusals. Source and header audits pass. Its primary-widget
consumer proof is recorded in
[DOM_D11.md](../../../docs/design/pending/DOM_D11.md); it does not claim a new
P5 run or full legacy-engine conformance.

PR #229's patch-placement regression is covered by `tools/test_js_prepare.py`.
Its four checks cover the pinned series, a seventeen-line
shift in both engine files, and refusal of changed C/header context. The
preparer requires exact context (`-F0`) and identifies a refused patch by name.
Controls restoring the context-free patch or default fuzz fail the respective
regressions. Regenerating patch 0007 with context leaves the prepared engine
sources byte-for-byte unchanged; its manifest hash is updated.
The DOM host profiles pass 3,087 target-core and 17,739 sanitized-core checks,
with zero failures and leak detection enabled. The manifest/header and target
symbol/dependency audits pass (187 engine exports, nineteen runtime exports).

## Global-miss handler validation

Yonder's diagnostics slice adds a hash-checked browser global-miss handler
(patch 0008, after D11's 0007), `JS_SetGlobalMissHandler`. The target audit
reports 188 engine exports and nineteen runtime exports. libdom's host
covers eleven lookup forms through `os64_dom_set_global_miss`: a bare name,
`typeof` at top level and inside a function, a closure's reference that
still throws, `window.x`, `window['x']`, `globalThis.x` and an optional
call are each heard once; a symbol, an index, a found name, `in`,
`hasOwnProperty` and a descriptor query are not; with no handler, nothing
is. `'fetch' in window` reads false throughout. The DOM host profiles pass
3,120 target-core and 17,766 sanitized-core checks with zero failures.
`tools/test_js_prepare.py` pins both hunks and refuses drifted context in
the inline-field hunk. The consumer is yonder's page file
([YONDER_DIAGNOSTICS.md](../../../docs/design/pending/YONDER_DIAGNOSTICS.md)).

## Member-miss handler validation

Patch 0052 adds the member census beside 0008's:
`JS_SetMemberMissHandler` and `JS_SetMemberMissHeard`, the engine's two
new exports (230 `JS_` symbols in `libjs.so`'s dynamic table after it).
libdom's host part `member-miss` passes 39 checks on both the target-core
and sanitized-core profiles: with no global handler nothing is heard; a
miss on `navigator` (by name and computed), `screen`, `performance`,
`history`, `location` and the document is heard as its interface; a
prototype's miss as the interface and a constructor's own as a static,
the language's constructors as theirs; an element, an event, a plain
object and an object made from a watched prototype are not heard; a
lookup on a prototype for another receiver (`Reflect.get` with one,
`super`) is not heard, while `Reflect.get` with none is; a found
name, a symbol, an index, `in`, `hasOwnProperty` and a descriptor query
are not; a page's own constructor is not watched; a NULL handler stops it;
and on a classic window, which has no `screen` and no `performance`,
making the table is no global miss. yonder's scripted-page host proves a
framed binding's table, frames on, and its `location`, an object that
forwards its lookups and tells its own misses.
The full DOM host passes. `tools/test_js_prepare.py` pins the lookup test
and the cleared bit.

## Error dialect and captured frames validation

Patch 0053 keeps an error's frames in one block on the error and adds
four exports: `JS_GetErrorFrames`, `JS_SetScriptAddressHandler`,
`JS_SetErrorDialect` and `JS_GetErrorDialect`. The runtime host's
`error_stack_cases` lay out `os64_js_error_stack` for a new error three
deep, an error thrown through a native `map`, a compile error and a
rejection, from the frames and not from `stack`. They pass in both of its
profiles (43,407 and 143,871 checks, 0 failures, 0 live allocations).
With no address handler, the text of `stack` is byte for byte the base's
for twelve probe cases: named, anonymous, eval, compile, JSON, a native
frame, deleted and rethrown, deep recursion, written by the page, `new
Function`, a non-ASCII name, and a callback in `map`. Laying out a new
error three deep makes 3 allocations, where it made 12; a thrown error
two deep makes 3, where it made 10. The probes run clean under ASan and
UBSan. libdom's `report` part covers addresses in `stack` (the page's
own script, another script and a compile error), an error's place taken
from the frames after the page has written `stack`, and the place of an
error a handler throws. The `chrome` part checks that the dialect follows
the agent in every realm, and that an install cut short leaves it V8's
exactly when Chrome's members went in. The full DOM host passes in both
profiles (its `chrome` part run again after its sweep's check was
corrected), as does yonder's scripted-page host with frames on and off.
The realms, port-host, contract-header, engine and support suites pass;
the port-target gate stops on `os64_malloc_from`, which the port's
allocator calls and the gate's list of services does not name, with or
without this patch. `tools/test_js_prepare.py` pins the class definition, where a
capture is attached, the native branch for a host implementation, and
the realm whose handler names a frame's file.

## V8's stack layout validation

Patch 0054 lays out `stack` in V8's form under the `v8` dialect. The
runtime host's `error_dialect_cases` check, in both dialects: `Error`'s,
`Error.prototype`'s and a new error's own keys against the reference
report's (and QuickJS's under the default); `captureStackTrace` and
`stackTraceLimit` as V8 defines them; a stack three deep with a nameless
frame, a native `map` frame, an engine error's frame, the first line taken
at the first read (a class that names itself after `super()`), the limit
at 2, 0, negative and not a number, `captureStackTrace` with and without
`constructorOpt` and its refusals, and the console printing a v8 `stack`
alone. They pass in both of its profiles (43,454 and 143,922 checks, 0 failures, 0
live allocations). A frame's column is the engine's own (DEBTS.md). Under
the default the text of `stack` is byte for byte 0053's on the probe
cases, and test262 at the pinned commit runs the same in the default
dialect as on 0053, test for test, in `built-ins/Error`, `NativeErrors`,
`JSON`, `RegExp`, `Proxy`, `BigInt`, `Symbol` and `Function/prototype`
and `language/expressions/in`, `addition` and `unsigned-right-shift` and
`language/statements/for-of` (7,712 runs, 7,450 pass with both; the
runner linked against a stand-in `os64_malloc_from`, the gap the
port-target gate also stops on). What an error costs is counted in
CHROME_LIKE.md's CL.12, and its tests are the second cold read's fixes
below. libdom's
`chrome` part checks that `Error` holds the two members exactly while the
dialect is V8's, also when the install is cut short at each allocation,
and that a page under the Chrome agent sees V8's `stack`, own-key order,
members and a SyntaxError with no `fileName`, and after it a kept
`captureStackTrace` refused (632 target-core and 3,386 sanitized-core
checks, 0 failed). The yonder scripted-page host
passes with frames on (57,842 checks) and off (29,088), 0 failed. The realms,
port-host, contract-header, engine and support suites pass.
`tools/test_js_prepare.py` pins the lazy property's kind and its free, the
v8 frame, the throw that lays out nothing again, and the realm's `Error`.

## V8's error words validation

Patch 0055 words errors in V8's words under the `v8` dialect. The runtime
host's `error_wording_cases` run every probe of the reference report's
`engine.errors` and three more (a name read before its initialization, a
primitive returned from a derived constructor, `new` of a number) in both
dialects, each against V8's text under `v8` and QuickJS's under the
default, and check that the global `InternalError` is absent under `v8` and
given back, not enumerable, when the default returns. They pass in both of
its profiles (43,554 and 144,022 checks, 0 failures, 0 live allocations).
Nineteen of the twenty probes are V8's byte for byte; a call of an
undefined name gives the value's text where V8 names the expression
(DEBTS.md). Under the default every probe's text is 0054's. test262 at the
pinned commit runs the same in the default dialect as on 0054, test for
test and message for message, in `built-ins/Error`, `NativeErrors`, `JSON`,
`RegExp`, `Proxy`, `BigInt`, `Symbol`, `Function`, `Math` and `Date`, and
`language/statements/let`, `const`, `class/subclass` and `for-of` and
`language/expressions/new`, `call`, `super`, `in`, `addition` and
`unsigned-right-shift` (11,697 runs, 11,371 pass with both; the runner
linked against a stand-in `os64_malloc_from`, as for 0054). libdom's
`chrome` part checks the binding's words under the Chrome agent, `Illegal
constructor`, `Failed to construct` and `Illegal invocation`, and libdom's
own words without it; with the parts that refuse a receiver or a
constructor (`classic`, `modern`, `custom`, `shadow`, `names`, `report`,
`member-miss`, `screen`, `location-exotic`, `child-install`, `frame-birth`)
it passes 5,738 target-core and 10,242 sanitized-core checks, 0 failed. The
yonder scripted-page host passes with frames on (57,935 checks) and off
(29,116), 0 failed. The realms, port-host, contract-header, engine and
support suites pass. `tools/test_js_prepare.py` pins the stack overflow's
RangeError, a derived constructor's return and the `InternalError` global's
removal.

## Explicit resource management's symbols validation

Patch 0056 adds `Symbol.dispose` and `Symbol.asyncDispose`. The runtime
host's `symbol_dispose_cases` check, in both dialects, that each is a
symbol, non-writable, non-enumerable and non-configurable, described by
its name and not the registry's. The suite passes in both of its profiles
(43,515 and 144,054 checks, 0 failures, 0 live allocations).
`tools/test_js_prepare.py` pins the two definitions.

## Legacy caller validation

Patch 0057 exports `JS_GetLegacyFunctionCaller`. The runtime host's
`legacy_caller_cases` check, in both dialects, the callers Chrome 159
gave (the kit's `chrome-like/d5/chrome_caller*.txt`): a sloppy caller, one
through `map`, through `eval`, a generator, a getter, a strict caller and
a class method (null), a native caller (null), and a function not running
(null); and the refusals of a strict function, an arrow, a built-in, a
generator, a method, a class and a bound function, in libjs's words under
the default and V8's under `v8`. The suite passes in both of its profiles
(43,524 and 144,063 checks, 0 failures, 0 live allocations). libdom's
`classic` part checks `Function.prototype`'s `caller` and `arguments`
accessor pairs, their names and lengths, a setter that changes nothing,
and the refusals; with `chrome` and `modern` it passes 917 target-core and
3,356 sanitized-core checks, 0 failed. `tools/test_js_prepare.py` pins the
caller walk and the helpers' placement.

## RegExp legacy statics validation

Patch 0058 keeps a realm's last match and exports
`JS_InstallLegacyRegExpStatics`. The runtime host's
`regexp_legacy_cases` check that a context that did not install them has
none, that a second install changes nothing, that the kit's
`chrome-like/d5/regexp.html` (22 questions: the descriptors, a match, a
failed match, `input` assigned, a subclass, another receiver, `replace`,
`test`, `match`, `split`, a `u` pattern, eleven groups and `RegExp`'s own
keys) answers byte for byte as Chrome 159 answered it, and, with a second
realm, that each realm keeps the matches its own built-ins make (the
kit's `chrome_regexp_realm.txt`). The suite passes in both of its
profiles (43,534 and 144,074 checks, 0 failures, 0 live allocations).
libdom's `classic` part checks the statics in a window; with `chrome`,
`modern`, `realms`, `frames-door`, `child-install`, `child-install-engine`
and `frame-birth`, whose allocation sweeps reach the install in every
window, it passes 5,194 target-core and 7,573 sanitized-core checks, 0
failed. `tools/test_js_prepare.py` pins the record and its gate.

## Date zone name validation

Patch 0059 exports `JS_SetDateZoneNamer`, and libjs's Intl install sets
it. The runtime host's Intl zone cases check, for each zone they run under,
a Date's `toString` in January 1970 and July 2023 and its
`toTimeString`: five of the zones as Chrome 159 wrote them (the kit's
`chrome-like/d5/chrome_datezone.txt`: New York, Paris, Los Angeles, Tokyo
and UTC, standard and daylight names both) and two offset zones in the
form Chrome gives a zone it cannot name (`chrome_datezone_posix.txt`).
A case of its own checks that a realm's first Date text in New York's
zone charges the runtime under 64 KiB (it loads none of Intl's data), and
that a change of TZ to Lisbon's rule is followed, with today's names in
1993 as Chrome wrote them (`chrome_datezone_history.txt`); breaking the
cache's key or its choice of the daylight name fails it. The suite
passes in both of its profiles (43,578 and 144,118 checks, 0 failures, 0
live allocations). `tools/test_js_prepare.py` pins the text's call of the
namer.

## V8's Math.hypot validation

Patch 0060 computes `Math.hypot` as V8 does. The runtime host's
`math_hypot_cases` check, in both dialects, the fifteen `Math.hypot`
values Chrome 159 gave for the kit's `chrome-like/d5/math.html`
(`chrome_math.txt`), bit for bit, and the special cases: none, one
negative, an infinity over a NaN, a NaN, negative zeros, twenty
arguments (the allocated path), and a conversion that throws after one
that ran and before one that does not. The suite passes in both of its
profiles (43,350 and 144,161 checks, 0 failures, 0 live allocations). test262's
`built-ins/Math` runs the same in the default dialect as before the
patch (654 of 654). `tools/test_js_prepare.py` pins the three-argument
compensation.

## The outside review's fourth round validation

Chrome 159 was asked first, from pages in the kit's `chrome-like/d5/`
served on 127.0.0.1 (`r4_own_code.html` and `r4_own_code_b.html`, the
answers in `chrome_r4_own_code.txt` and `chrome_r4_own_code_b.txt`,
yonder's beside them in `yonder_r4_own_code.txt`). An error the
platform's own code throws is placed on the page statement's line: two
bad stream strategies, a bad stream type, a second `getReader`, two Intl
constructors, `OfflineAudioContext(0, 0, 0)`, `adoptedStyleSheets = [1]`,
`createElement('')`, three Web Audio members, and a Streams throw under
`Error.stackTraceLimit` 0 and 1; a page function the platform calls (a
`start` that throws) is placed in the page function.

- An error a host implementation throws is placed at the page's call
  (patch 0062). Before, the capture labelled a frame of the Streams
  script, prepared with `JS_PrepareHostImplementation`, a script frame,
  and the error event took it: a bad `highWaterMark` on the page's line
  3 was placed at 292:54 and a second `getReader` at 970:61. Now such a
  frame is `JS_ERROR_FRAME_HOST`, with its name and place kept, which
  `error_location` passes over as it passes a native frame, so the two
  are placed at 3:21 and 3:15; the record still starts in
  `os64-streams`. Under `v8` the frames taken past the limit run on to
  the first frame that is no host implementation's. The runtime host
  prepares a script and throws from it in both dialects (its frame is
  `HOST` with its name, file and line, the record's text is a script
  frame's, and a limit of 0 still reaches the page's frame); the DOM
  host's report part places both Streams cases on the page's line in a
  binding with the composed callback settings. Three hand mutants: the
  place-finder taking `HOST` fails two DOM checks a profile; the capture
  labelling the frame a script's again fails three runtime checks and
  two DOM checks a profile; the walk past the limit stopping at a host
  implementation's frame fails the limit-0 check.
- The class, measured and booked, not prepared here (DEBTS.md): the
  Streams script is a host implementation only in a binding with the
  composed callback settings, and `<intl>`, `[Web Audio]` and the
  `adoptedStyleSheets` factory are none, so an error each throws is
  still placed inside it (the Streams script unprepared at the same
  places as before, Intl at 2761:83 and 1413:59, Web Audio at 60:61 and
  125:77, the factory at 1:1549), where Chrome places it on the page's
  line. The Streams generator is never called, so no frame of it is
  taken.

The gates, once, on the final tree: `tools/test_js_prepare.py` passes;
the runtime host 43,895 and 144,667 checks, 0 failures, 0 live
allocations (the third round's counts and the host frame cases); the
contract-header, port, realms (21,305), engine and support (43,862)
gates pass; test262 under the default dialect 11,379 of 11,697, failure
for failure as in the third round; the DOM host's 155 parts 707,496 and
1,249,259 checks, 0 failed; yonder's scripted-page host 57,996 with
frames and 29,092 without, 0 failed; the root make and
`tools/test_js_image.py` pass; `tools/stale_refs.sh`, the tracker check
and `git diff --check` are clean.

## The outside review's third round validation

Each group asked Chrome 159 first, from pages in the kit's
`chrome-like/d5/` served on 127.0.0.1.

- Intl's own matches leave the page's RegExp statics alone
  (`r3_intl.html`, `chrome_r3_intl.txt`): after a match of the page's,
  21 operations (`NumberFormat`'s `format` and `formatToParts` of a
  decimal string, an exponent and `0x10`, an offset time zone, currency,
  code and compact formats, `PluralRules`, `Collator`, `ListFormat`,
  `RelativeTimeFormat`, `Segmenter`, `DisplayNames`, `toLocaleString` of
  a number, a BigInt and a date, `localeCompare`) leave `RegExp.$1`,
  `lastMatch` and `input` as they were, and a match the page makes in an
  argument's `toString` during `format` or a time zone's conversion is
  recorded. yonder's `format('123.45')` overwrote them. The runtime host
  holds 20 of them with Intl and the statics both installed
  (`DisplayNames` is not built, INTL.md); with the hold taken out of the
  C half's `exec`, nine fail: the seven whose own match succeeds and the
  two whose page match Intl's later one overwrote. intl.js and
  intl_data.js make no other match, libdom's own scripts make none, and
  libdom's `pattern` check already held the statics.
- A thrown Error that holds no frames takes its first throw's
  (`r3_throw.html`, `chrome_r3_throw.txt`, yonder's answers beside it in
  `yonder_r3_throw.txt`): Chrome places `window.onerror` at the throw for
  `throw structuredClone(new Error('x'))` and keeps the original's
  `stack`; yonder said line 0, column 0, and its record held no frames.
  Now patch 0061 gives the clone the throw's frames: the DOM host's
  `throw` of a clone is placed at 2:3, its record's first frame is
  there, and its `stack` still names the original's place; one rejected
  and never thrown holds none, its `stack` the original's. The runtime
  host makes such an Error (`JS_NewError` and a `stack`) and throws it in
  both dialects: the throw's frames, the first throw's kept when it is
  thrown again, `stack` unchanged, an uncaught throw's outcome, none for
  one only rejected. With the branch disabled, six runtime checks and
  three DOM checks a profile fail. The other ways an Error-class object is
  made without frames keep their paths: an Error with no `stack` at all
  (`JS_NewError` in libdom's `core.c`, `Promise.any`'s `AggregateError`,
  the engine's out-of-memory Error, which is made with none) is laid out
  and captured where script throws it, as before; a `DOMException` is a
  class of libdom's, no Error to the engine. Chrome places every uncaught error at its throw,
  and yonder places one where it got its frames (DEBTS.md).

The gates, once, on the final tree (both groups): `tools/test_js_prepare.py`
passes; the runtime host 43,879 and 144,651 checks, 0 failures, 0 live
allocations (the first is under the second round's though 38 checks were
added: intl.js changed, so what each first construction allocates moved,
and a refusal sweep of 400 allocations or more takes every other one
past the 64th, which a first `NumberFormat`'s 411 now is); the
contract-header, port, realms (21,305), engine and
support (43,862) gates pass; test262 under the default dialect 11,379 of
11,697, failure for failure as in the second round; the DOM host's 155
parts 707,478 and 1,249,241 checks, 0 failed; yonder's scripted-page
host 57,996 with frames and 29,092 without, 0 failed; the root make and
`tools/test_js_image.py` pass; `tools/stale_refs.sh` from the round's
base, the tracker check and `git diff --check` are clean.

## The outside review's second round validation

Each group asked Chrome 159 first, from pages in the kit's
`chrome-like/d5/` served on 127.0.0.1.

- A v8 `stack` keeps a NUL (`r2_nul.html`, `chrome_r2_nul.txt`): in the
  message, the name, both, alone, through `captureStackTrace` on a plain
  object and on an Error, and in a frame's function name, every unit is
  kept and the frames follow. yonder cut each at the NUL. The runtime
  host holds 11 of them under `v8`; with the first line written with its
  NULs ending it, the nine of the first line fail. Chrome's words for an
  engine error naming such a value keep the NUL too; yonder's still end
  it (DEBTS.md): Chrome's `Reflect.construct(new Error('a\0b'), [])` is
  `Error: a\u0000b is not a constructor`, yonder's under `v8` is
  `Error: a is not a constructor`.
- The frames' text that waits for the first read is read back as
  written, a host's script address included: the runtime host answers
  three addresses holding `C0 80`, a lone `C0`, and `C0 C0 81 C0`, and
  under `v8` a frame's place is the text the default dialect shows for
  it. With the host's `C0` written unescaped, all three fail: the first
  read made `C0 80` a NUL, took the byte after a lone `C0` with it, and
  broke the third's frame line.
- A match is recorded in the realm of the `exec` that ran it
  (`r2_regexp.html`, `chrome_r2_regexp.txt`, an iframe and 40 cases:
  each matching method of one realm called on the other's regular
  expression, an `exec` borrowed across, an `exec` that is no function
  and a `String` method given a string). Before the fix, the six whose
  `Symbol.replace` takes the fast path with a string replacement differed
  (`js_is_standard_regexp` found `js_regexp_exec` of either realm); now
  all 40 agree. The runtime host holds each of the 40; with the realm
  test taken out of `js_is_standard_regexp`, six fail.
- An interface with no constructor refuses in its own realm
  (`r2_realm.html`, `chrome_r2_realm.txt`): for each of 14 interfaces,
  `new`, `Reflect.construct`, a call and a call through `call` of the
  frame's from the parent throw the frame's `TypeError`, and the parent's
  own `new Node` the parent's. libdom's `illegal_interface` is made with
  `JS_NewCFunctionDataOwnRealm`; of libdom's other plain data functions,
  none can be held by a page (timers, callbacks given to captured
  intrinsics, and functions called through `os64_js_realm_call`). The DOM
  host's own-realm part holds both refusals with the two windows under
  `v8` and the frame alone on the default; with the plain form put back,
  six checks fail. Chrome's words for an interface with a constructor
  called without `new`, which an HTML element's interface is there, are
  not yonder's (`r2_call.html`, `chrome_r2_call.txt` and
  `yonder_r2_call.txt`: 33 interfaces, the five with no constructor in
  either agree; DEBTS.md).

The gates, once, on the final tree (the three groups and the follow-up
on the host's address): `tools/test_js_prepare.py` passes; the runtime
host 44,017 and 144,557 checks, 0 failures, 0 live allocations; the
contract-header, port, realms (21,269), engine and support (43,862)
gates pass; test262 under
the default dialect 11,379 of 11,697, the 0054 baseline and the eight
`Symbol` tests, failure for failure; the DOM host's 155 parts 707,414 and
1,249,223 checks, 0 failed; yonder's scripted-page host 58,091 with
frames and 29,096 without, 0 failed; the root make and
`tools/test_js_image.py` pass; `tools/stale_refs.sh`, the tracker check
and `git diff --check` are clean.

## The outside review's first round validation

An outside review of patches 0053 to 0060 found three things; each fix is
held by a case that fails without it.

- A rope is a string: the runtime host's `rope_cases` give an Error's
  message and name, a name and message given to `captureStackTrace`, an
  Error's message, a constructor's name and a `Symbol.toStringTag` in an
  engine TypeError, a function's name in its frame and in "is not a
  constructor", each as a rope of 601 units and as a rope made deep by 200
  joins, in each dialect the path runs in, and compare every answer with
  the same text made flat. With one site put back to reading a rope as a
  `JSString` (the constructor's name in `js_v8_value_text`), the sanitized
  probe stops on a heap overflow in `string_get`.
- `captureStackTrace`'s refusals do not depend on the limit: the runtime
  host's `capture_refusal_cases` give nine targets (frozen, not
  extensible with and without a `stack`, three kinds of non-configurable
  `stack`, a proxy, a plain object, an Error) to it under a limit of 10,
  a deleted limit and a string, with `constructorOpt` absent, on the
  stack and not, and hold each refusal and what `stack` reads after to
  Chrome 159's answers (the kit's `chrome-like/d5/chrome_batch2b_r1.txt`).
  With the non-configurable test taken out, the 18 cases of a deleted or
  string limit and a non-configurable `stack` answer the engine's own
  `property is not configurable`.
- A function's `caller` past the platform's natives: the kit's
  `chrome-like/d5/caller_native.html` was run in yonder's scripted-page
  host (a probe page in `tools/test_yonder_scripts_host.c`, taken out
  after) and its 45 answers kept as `yonder_caller_native.txt` beside
  Chrome 159's. They differ at eight, booked in DEBTS.md § The Chrome
  agent: under `call`, `apply` (and `call` through `call`),
  `Reflect.apply`, `Reflect.construct` and JSON's three callbacks yonder
  answers `null` where Chrome passes the built-in over. The DOM host's
  `classic-legacy-caller-past-natives` holds ten that agree: eight
  natives of the platform's passed over, and `NodeList`'s and
  `DOMTokenList`'s `forEach` answering `null`. With the walk passing over
  a frame of a native's (`continue` for the `return JS_NULL` at a function
  with no bytecode), that test fails, the ten answering `below`. The
  platform's constructors were asked after, with the kit's
  `chrome-like/d5/caller_ctor.html` (25 cases; in yonder as a case of the
  DOM host's classic part, taken out after): Chrome 159 passes every one
  over, and yonder answers `null` under 20 of them, every constructor
  tried but `Event`'s and `Image`'s, booked in the same DEBTS.md row.

The gates, once after the three: the runtime host 43,884 checks (probe)
and 144,424 (sanitized-probe), 0 failures; the contract headers, port,
realms (21,269), engine and support (43,862) hosts pass; test262 under
the default dialect 11,379 of 11,697, the same failures as the 0054
baseline but the eight `Symbol.dispose` and `asyncDispose` tests, which
pass; the
whole DOM host 707,404 and 1,249,213 checks, 0 failed; yonder's
scripted-page host 29,096 checks with frames off and 58,091 with frames
on, 0 failed; the root make and `tools/test_js_image.py` pass;
`tools/stale_refs.sh`, the tracker and `git diff --check` are clean.

## The second cold read's fixes validation

A cold read of patches 0053 to 0060 and their binding found seven
things; the fixes are each held by a case that fails without them.

- A script compiled under a number (`123`, `0`) names its frames without
  reading past the engine's atoms: the runtime host's `numeric_name_cases`,
  both dialects (the sanitized probe stopped on a SEGV in
  `js_backtrace_put_file` before).
- A place is read from the engine's frames, never from text a page wrote:
  the runtime host's forged names (a function named with a line break and
  an imitated place), libdom's `report` part (the error event's `lineno`
  and `colno` for that name, and for a native frame whose name fills the
  text past its cap), and the yonder host's record of the same page.
- A control's `pattern` leaves the page's RegExp statics alone: libdom's
  `classic` part (`checkValidity`, `validity.valid` and a form's
  `checkValidity` between two page matches, and at the stack's edge), and
  a sweep refusing each engine allocation of `checkValidity`, after which
  the hold is given back.
- What an unread Error costs under `v8`: the runtime host's
  `error_cost_cases` check that 1,000 errors of each kind made the same
  way add fewer than eight shapes in either dialect, and that an unread
  error at a limit of 3 holds the same 60 deep as 3 deep, and at a limit
  of 60 no more than the frames' own text and records. CL.12's table is
  the counted numbers.
- V8's edges: the runtime host's `v8_edge_cases` (twelve JSON texts that
  begin with a literal and go on, eleven names and two messages that are
  not strings, two proxies given to `captureStackTrace`), each in Chrome
  159's words (the kit's `chrome-like/d5/chrome_batch2b_g5.txt`), and two
  Intl zone cases for a TZ rule no zone keeps, which names the offset in
  force at the instant.

The runtime host passes in both of its profiles (43,673 and 144,213 checks, 0
failures, 0 live allocations); libdom's host passes every part (707,403
target-core and 1,249,212 sanitized-core checks, 0 failed); the yonder
scripted-page host passes with frames on (58,091 checks) and off (29,096), 0
failed. test262 at the pinned commit runs the same in the default dialect
as on 0054 apart from the eight `Symbol.dispose` and `Symbol.asyncDispose`
tests 0056 makes pass (11,697 runs, 11,379 pass; 11,371 on 0054). The realms, port-host, contract-header,
engine and support suites pass. `tools/test_js_prepare.py` pins the
statics' hold.

## Named "not a function" validation

Patch 0009, after 0008, names the method in a call's "not a function". The
libdom host covers a missing method on a plain object and on `document`, a
non-callable property, straight-line arguments (named), an update then a
real fetch (named), a call in the arguments (plain), a bare non-function
call (plain), and Quinn's eight (#239, three rounds), each plain: calls
after a skipped optional call (bare, through a parenthesized optional
chain, a `with` lookup and a private getter), a missing method whose
argument fails first, calls after an abandoned one, bare and computed,
and an increment followed by a `super` call and by a private-field call. The DOM host
profiles pass 3,121 target-core and 17,767 sanitized-core checks with zero
failures, the sanitizer watching the held atom. The export count is
unchanged.

## Module entry validation

Slice 3 of the Modern Web arc adds patch 0012 (after 0011a): modules
compiled unresolved, their requests named, a module body's rejected
promise made handled where the engine takes it as the module's error, and
no module a failed resolve marked left resolved, a cycle's members
included. WPT's module directory reached the SEGV a later graph sharing
a failed module made, and the runtime suite's shared-module case makes it
again with the reset taken out; its failing-cycle case makes the SEGV
again under the first reset, which unmarked only the failing chain.
`tools/test_js_prepare.py` passes with the series. The target audit
reports 190 engine exports (the two request getters) and 27 runtime
exports: the six module entries, and `set_script_host` and
`take_rejection`, which the audit had not listed since P2a, beside an
`os64_snprintf` import the console's counters added
(`tools/test_js_port_target.py` brought current). The runtime suite's
module cases (CONTRACT.md § Modules) pass on both probes with zero
failures and zero live allocations: 1,267 target-core and 6,096
instrumented checks. The module sweep fails each allocation of a graph's
run in turn under RECLAIM, 5 at the target core's arena grain and 243 at
the instrumented engine's, each destroy leaving nothing live; it compiles
uncut, a compile under memory pressure being DEBTS.md's 0011b row, which
the first draft of the sweep reached (a SEGV in `resolve_labels`).

## Refused prototype set validation

Patch 0013 (after 0012) gives back the reference a prototype set takes on
the new prototype when the object's shape copy is refused. The runtime
suite's prototype case sets the prototype of one of two fresh objects
sharing a shape, counts the set's allocations, refuses each in turn, and
asks the runtime's teardown for anything left: the instrumented engine
makes the copy's own allocation and, without the patch, its teardown
finds the prototype (one failure); the target core's arenas make none to
count, and it holds only the unrefused half. Both probes pass with the
series: 1,270 target-core and 6,100 instrumented checks, zero failures,
zero live allocations. `tools/test_js_prepare.py` passes. The export
count is unchanged.

Patch 0014 (after 0013) confines the `v` flag's ClassSetCharacter rules
to a class's atoms and a class string's. The runtime suite's case
compiles and matches, with `v`, a pattern holding a slash, hyphens and
doubled punctuators outside any class, and a class string with an
escaped hyphen; five classes and class strings that break the rules
still throw. Without the patch the first and last checks fail (two
failures in the target-core probe, which ends the run); with it both
probes pass: 1,285 target-core
and 6,115 instrumented checks, zero failures, zero live allocations.
`tools/test_js_prepare.py` passes. The export count is unchanged.

## Refused bytecode buffer validation

Patch 0017 (after 0016) makes a compile safe to free when its bytecode
buffer is refused memory (LIBJS_0017_REVIEW.md is Fable's review). The
cuts that found it were yonder's scripted-page host's: an allocation
sweep over an event handler's compile. Without the patch it crashed
twice in `resolve_labels`. First a buffer marked errored accepted a
smaller later put, and `free_bytecode_atoms` read an operand as an atom
(a SEGV). Then a relocation recorded after the error was patched over the
last instruction's atom, which was freed one time too many and found at
the runtime's teardown. Fable's hand-run sweeps
(`--compile-failure-pending`) on the first draft found the rest: the
`add_reloc` fail path leaked a `RelocEntry` per label not yet reached
(`eval_arg`, `eval_with`, `loop_arrow_class` on the instrumented engine).
With the patch, `with`, `eval_var`, `eval_arg` and `eval_with` are suite
cases (`--compile-failure`), clean on both probes:

| sweep | target-core cuts | instrumented cuts |
|---|---|---|
| `with` | 14 (14 out of memory) | 166 (121) |
| `eval_var` | 27 (24) | 220 (173) |
| `eval_arg` | 23 (19) | 230 (170) |
| `eval_with` | 13 (12) | 209 (161) |

Every cut answers the script's value or `InternalError: out of memory`,
and frees everything it made. `loop_arrow_class` stays pending for
0011b's items 1 and 4, and no longer crashes. The runtime suite passes
on both probes: 1,893 target-core and 15,137 instrumented checks, zero
failures, zero live allocations. The compile sweeps' 40 checks pass on
each. `tools/test_js_prepare.py` passes. The export count is unchanged.

## Intl (ECMA-402, slice A1) validation, 2026-11-04

`os64_js_install_intl` (INTL.md) installs `Intl` with `Intl.Locale` and
`Intl.DateTimeFormat`. The runtime suite's Intl cases install it once,
idle and before evaluation, refuse a second install and an empty locale,
check the global's attributes, format in the host's zone, and resolve the
host's zone from `TZ` as `Date` does, each held by its name and by the
offset it formats: a rule's own text, the same times under other names
(`PST8PDT`, `JST-9`), an offset zone for a rule no zone keeps (`+04:15`),
and the kernel's offset with no `TZ` (`+05:30`). A default locale the
data does not hold (`de-DE`) is refused with nothing defined. Two sweeps
refuse each allocation in turn, at a stride past the first 64: the
install on the path every later realm takes (96 allocations on the target
core, every one refused), and a realm's first construction, which
evaluates the CLDR data. Each refusal is the runtime's sticky failure,
defines nothing, and frees everything. Both sweeps run once the process
has kept the compiled script and data, as every realm but its first
does: the first compile's own refusals (a bytecode write refused, the
cache left EMPTY for the next realm) are not swept, since the cache is
the process's and the suite's first case fills it. `--intl` runs the Intl
cases alone.

The first construction is compiled before its sweep and called as a host
task: the same sweep through `os64_js_eval` met DEBTS' row "An Error made
by code compiled under memory pressure can read past a heap block" at the
cut that refuses the script's name atom, which is that row's cause.

`tools/test262_host.sh` runs test262 (pinned by `tools/test262_fetch.sh`)
through this library on the target core, ASan/UBSan over the runtime and
Intl. Every test of `intl402/DateTimeFormat`, `intl402/Locale` and
`intl402/Intl` passes or is listed in `tools/test262/expected/` with its
reason: 308 of 490, 216 of 380 and 6 of 132 run as written and strict,
the rest Temporal, calendars, locales and numbering systems the data does
not hold, the Locale Info proposal, A2's and A3's constructors and
functions, `$262`'s second realm, and a zone's name, kept as Chrome gives
it. `tools/test_intl_capture_host.sh` holds the formats to Chrome 156's
capture (`tools/intl_captures/`), byte for byte: 5,635 of 5,635 fields. The `js` runner's suites pass (199 fake-library and 40 real
checks, an Intl case among them), and so does the acceptance suite. The
library gains one export, `os64_js_install_intl`, and imports
`os64_getenv`, `os64_tz_parse` and `os64_tz_offset_at`.

## Intl (ECMA-402, slice A2: NumberFormat, PluralRules) validation, 2026-11-05

`Intl.NumberFormat` and `Intl.PluralRules` (INTL.md § 4) join the install.
The runtime suite's Intl case formats a currency, a compact range and an
ordinal through them, and two sweeps join the first construction's: a
realm's first NumberFormat (the data and the number tables in one call:
474 allocations on the target core, 269 refused at the sweep's stride),
and a first PluralRules in a realm that has formatted a date (the number
tables, a deferred part of the data, then the plural rules parsed and a
select: 95 allocations, every one refused). Each refusal is the runtime's sticky failure and frees
everything. The suite passes: 5,298 checks on the target core, 22,005
sanitized.

`tools/test262_host.sh` adds `intl402/NumberFormat` and
`intl402/PluralRules` (at the same pin): 410 of 502 and 98 of 106 run as
written and strict, the rest listed with their reasons in
`tools/test262/expected/` (locales and numbering systems the data does not
hold, Collator and `Number.prototype.toLocaleString` from later cuts,
`$262`'s second realm). The earlier directories are unchanged. Chrome 156's
capture still agrees in all 5,635 fields; it predates NumberFormat, so
NumberFormat's and PluralRules' strings wait for the next capture
(`tools/pages/intl-capture.html` now asks them), and until then follow
test262 where it speaks and V8 where it is silent (INTL.md § 9.6). The `js`
runner's suites (199 and 40 checks) and the acceptance suite (383 checks)
pass. The library's exports and imports are unchanged.

## Intl (ECMA-402, slice A2: RelativeTimeFormat, ListFormat) validation, 2026-11-05

`Intl.RelativeTimeFormat` and `Intl.ListFormat` join the install. The
runtime suite's Intl case formats "yesterday" and a disjunction through
them, and two sweeps join the others: a realm's first RelativeTimeFormat
(the data and the number tables, which hold its fields: 355 allocations on
the target core, every one refused) and its first ListFormat (the data
alone: 259, every one refused). Each refusal is the runtime's sticky
failure and frees everything. The suite passes: 8,325 checks on the target
core, 25,679 sanitized.

`tools/test262_host.sh` adds `intl402/RelativeTimeFormat` and
`intl402/ListFormat`: 142 of 160 and 150 of 162 run as written and strict,
the rest locales the data does not hold (Polish, Spanish, and the
locales-valid tests' others), a numbering system other than latn and
`$262`'s second realm, each listed with its reason. The earlier directories are unchanged, and Chrome 156's capture
still agrees in all 5,635 fields; the capture page now asks both
constructors' cases for the next capture (INTL.md § 8, § 9.6). The `js`
runner's suites (199 and 40 checks) and the acceptance suite pass. The
library's exports and imports are unchanged.

## Intl (ECMA-402, slice A2: Collator) validation, 2026-11-05

`Intl.Collator` joins the install, over CLDR root's collation elements for
Latin, the combining marks and general punctuation (INTL.md § 4.1). The
runtime suite's Intl case sorts with it, and a sweep refuses each
allocation of a realm's first Collator, which builds the collation, a
deferred part of the data (365 allocations on the target core, every one
refused): each refusal is the runtime's sticky failure and frees
everything. The suite passes: 10,451 checks on the target core, 27,491
sanitized.

`tools/test262_host.sh` adds `intl402/Collator`: 120 of 130 run as written
and strict, the rest German and Thai (locales the data does not hold),
canonical equivalence with stacked marks reordered (the collator does not
normalize; DEBTS) and `$262`'s second realm. Four tests elsewhere that had
waited on a Collator now pass and left their exclusion lists. The capture
page asks the sign of Collator comparisons for the next capture.

## Intl (ECMA-402, slice A3: the redefined built-ins, Intl's functions) validation, 2026-11-05

The install redefines, as its last step, the built-ins ECMA-402 redefines:
`Date.prototype.toLocaleString`, `toLocaleDateString` and
`toLocaleTimeString`, `Number.prototype.toLocaleString`,
`BigInt.prototype.toLocaleString`, `Array.prototype.toLocaleString`,
`String.prototype.localeCompare`, `toLocaleUpperCase` and
`toLocaleLowerCase`; and `Intl` gains `getCanonicalLocales` and
`supportedValuesOf`. The runtime suite's Intl case calls them, and the
refused-locale case shows a refused install leaves every built-in as it
was. The install's allocation sweep covers the redefinitions.

`tools/test262_host.sh` adds `intl402/Date`, `Number`, `BigInt`, `String`
and `Array`: 24 of 24, 14 of 14, 20 of 22, 26 of 38 and 4 of 4, the rest
German, Turkish, Azeri and Lithuanian (locales the data does not hold).
`intl402/Intl` now passes 116 of 132 (it was 6): the rest the calendars,
numbering systems and DisplayNames not held, three `-u-` values not
canonicalized and one region alias resolved by a language's likely region
(DEBTS). Tests elsewhere that waited on A3 now pass and left
their lists (DateTimeFormat 312 of 490, Locale 218 of 380, NumberFormat
414 of 502). The methods' own `built-ins/` directories join too (Array,
BigInt, Date's three, Number, String's localeCompare and both cases):
every test passes but localeCompare's canonical-equivalence one (DEBTS).
The runtime suite passes (9,885 checks on the target core, 27,514
sanitized), and so do the DOM host (211,049) and yonder's scripted pages
(16,569).

## Census questions and listings validation

Patch 0063 adds to the global and member census of a page's lookups a
census of its questions and one of its listings, and exports
`JS_SetGlobalAskHandler`, `JS_SetMemberAskHandler` and
`JS_SetMemberListHandler`. The global-miss and member-miss records above
say `in`, `hasOwnProperty` and a descriptor query are not heard by the
miss handlers, and after 0063 they still are not: each is heard by the ask
handler of the object asked when it answers that the name is missing (an
own-property question only when nothing on the chain has the name), and
the DOM host's global-miss and member-miss cases hold the miss handlers'
records as they were before 0063. libdom's host part `member-miss` first
holds that with miss hooks set and no ask hook a question is heard by
nobody and a read by the miss hook, then asks every question form
of window by each of its names (`window`, `self`, `globalThis`, `frames`,
`parent`, `top`), of `navigator`, `Navigator.prototype` and `Navigator`,
and lists each of them every way, with each answer asserted, and
`Array.prototype` by `for-in`, which the engine walks as a fast array
without asking it for names; a question
answered yes, an own question about a name the chain has, a symbol, an
index, a page's own object, an object made from a watched one,
`getOwnPropertySymbols`, making the census, a page's `Proxy` over a
watched object, and a chain a page's `Proxy` answers for (its traps
counted: one `has`, from the page's own `in`, and none from the census)
are not heard; a name read and asked is heard twice, once by each kind of
hook, and clearing one ask hook leaves the other and the miss hooks
hearing.
`Response.json(navigator)` is heard as a listing, the host's
`JS_JSONStringify` under the page's script; and `Object.keys` given to a
promise as its reaction, which runs with no script on the stack, is not
heard, a second script holding that the reaction ran. Part
`frames-door` gives a parent and its frame a census each: each hears its
own reads on its miss hook and its own questions on its ask hooks, and its
listing, an own question about a name the window's
named properties supply (an element's id, answered by the chain's exotic
object without a descriptor) is not heard, and neither hears the other's
script, through the other's proxy, its navigator, or the other's own
builtins
(`parent.hasOwnProperty`, `parent.Object.keys(parent)`), which run in the
other's realm. An earlier placement of the helpers between 0008's hearing
and `JS_GetPropertyInternal` failed `tools/test_js_prepare.py`'s 0008 pin,
and the frames-door case failed before the asker check (the parent heard
its frame's `parent.hasOwnProperty`). The full DOM host passes (707,586 target-core and
1,249,349 sanitized-core checks, 0 failed); yonder's scripted-page host
passes frames off and on (29,106 and 58,010 checks, 0 failed), its diag
cases writing a read's `global` and `member` lines and a question's
`asked-global` and `asked-member` lines apart;
`tools/test_js_prepare.py` passes and pins every hearing site, the absence
of one in `JS_HasProperty`, that a question reaches no miss handler, and
the Proxy walk's order.

## Census across windows validation

Patch 0064 hands a member hearing to the realm that made the object,
relaxes 0063's asker test to a script on the stack, recognises the field
read's resumed walk, adds the instance mark, and exports
`JS_SetMemberInstancesHeard`, `JS_IsLanguagePrototype` and
`JS_CensusChainLacks`. `tools/test_js_prepare.py` passes (6 tests): 0008's
two hunks moved only by the `return` after the global call, and 0064's
pins: the order in `js_hear_global_miss` (named, then the resumed walk,
then the owner), the owner's two handlers tested and no `ctx->member_miss`
left, both bits cleared at birth, the instance test's body, `JSObject`'s
size asserted, an asker test that compares no realm, the exported chain
test asking the whole chain, and each hearing calling the owner's
handlers. With the patch alone, libdom unchanged, the DOM host's
`member-miss` and `frames-door` parts pass on both profiles (605 checks
each, 0 failed) once the frames-door case expects what the relaxed asker
hears: a frame's `parent.hasOwnProperty('x')`,
`parent.Object.hasOwn(parent, 'x')` and `parent.Object.keys(parent)` heard
by the parent, its parent's `frames[0].hasOwnProperty('x')` by the frame
(the run before that change failed exactly those two checks); yonder's
scripted-page host passes frames off (30,414 checks, 0 failed), and
frames on failed one check of 60,624, the diag case's SVG page, which now
writes `member SVGCircleElement.cx` and a verdict of 4 with the switch on
as with it off: the resumed walk, the expectation that case had held
since CL.35 booked the gap. The case now expects the line both ways; the
record it printed is that expectation's text. A later revision of 0064
changes comments alone (what `js_census_named` reads, and what
`js_census_resumed` tests: any lookup of the resumed walk's shape, a
`super` from such a home object included), so its hash moved in the
manifest; `tools/test_js_prepare.py` passes (6 tests), and with libdom's
asker test beside it the DOM host's `member-miss`, `frames-door` and
`web-audio` parts pass on both profiles (1211 checks each, 0 failed) and
yonder's scripted-page host passes frames off (30,418 checks) and on
(60,633), 0 failed.

The outside review's revision asks the asking script too. A builtin runs
in its own realm, so a frame's script calling the parent's
`Object.keys`, `Object.hasOwn`, `Reflect.has` or `Reflect.get` on the
parent's objects left the parent as the only context tested, and was
heard with the frame's census off. `js_census_script_realm` replaces the
asker test and answers the nearest script frame's realm, or NULL: a
question and a listing need it with its `global_miss` set; a member miss
needs that only when it is not NULL (a host's own read stays heard), and
asks after the object is named and its owner found; and 0008's global
branch asks the same, which the frames-door case found: the window
proxy's own-realm forward reads the parent's global in the parent's
context for the frame's `parent.Reflect.get(parent, name)`. The export
`JS_GetNearestScriptContext` gives a host the same answer, and libdom's
two forwards that tell their own miss (the window proxy's and a framed
`location`'s) ask it through `d_census_script_listens`, since the current
settings they tested are the builtin's. `tools/test_js_prepare.py`
passes (6 tests) with pins for the helper's body, its place after the
owner in the miss, both miss guards, the question's and the listing's
tests and the export. The DOM host's `member-miss`, `frames-door` and
`web-audio` parts pass on both profiles (1227 checks each, 0 failed),
the frames-door case now driving a frame's script with its census off
and on through the parent's builtins (two listings each of navigator
and the window, four questions, three reads, one through the parent's
`location`), the same builtins as promise reactions with no script on
the stack (the read heard, the listing and the question not), and a
read of a third window through the parent's `Reflect.get`. A hand
mutant per guard (the question's, the listing's, the member miss's
removed and turned to refuse a host's read, the global branch's, and
each libdom forward's) fails that part, each on one check. The heard
miss costs what it did, within the run's noise (one script reading a
missing name a million times, `-O2`, frames on, the census on: a plain
object 9.4 ns over a hit, a `DOMPoint` 131 ns, an `EventTarget` 148 ns,
navigator 134 ns, against 10.1, 135, 144 and 132 before). yonder's
scripted-page host passes frames off (30,418 checks) and on (60,633), 0
failed.

The review's second round hears a kept proxy for the window it names.
A context's proxy is made in its first binding's realm when the context
is made, so a frame whose first window had no census left every question
and listing through the parent's kept proxy unheard after the frame
navigated to a window with the census on. `js_census_hearer` hands a
question or a listing whose maker has no handler for it to the asking
script's context when that one has it; a miss is untouched.
`tools/test_js_prepare.py` passes (6 tests) with pins for the hearer's
body, the question's and the listing's use of it, and its absence from
the miss. The frames-door part's new case (a frame's first window with no
hook ever set, the next with every one) hears the parent's question and
listing through the kept proxy in the next window, before and after the
first one's departure finishes, and nothing once that window's census is
off; a hand mutant of the fallback (`return script` made `return NULL`)
fails it on two checks. The DOM host's `member-miss`, `frames-door` and
`web-audio` parts pass on both profiles (1,241 checks each, 0
failed), and yonder's scripted-page host passes frames off (30,418
checks) and on (60,633), 0 failed.

The census's rules on libdom's and yonder's side are mutants of
`tools/test_yonder_diag_mutants.py`, run through `tools/mutants_parallel.py`
(`--with kernel`): a member the language asks of every resolved value is
no line; an instance is heard as its interface, and the language's own
instances, nodes and events, style declarations and named properties are
not; a window's table holds only its own realm's objects and hears a
question or a listing only for an asker of its origin; a window proxy is
marked at birth, and its questions and listings are the window's it names
and not its maker's, heard only for an asker of that window's origin; a
forward that tells its own miss asks whether the reading script's census
is on; a read of another same-origin window through its proxy is that
window's line; a framed location's read is its own window's line and not
the asker's, is not heard with the reader's census off, and its chain
test runs no trap. Each mutant breaks one of these and is caught, as are
the four older
ones on libdom's census. Two of those named lines that now sit four
spaces deeper; the constructor's mutant had matched only as the tail of
the deeper line, where `statics = false` broke no rule, and both now name
their lines whole. The mutant
of a Proxy on a framed window's chain is not among them: no page can put
one there (the frames-door part asserts the window's chain refuses it),
so it changed nothing a page could see. Two rules had no case, and their
mutants were missed until the frames-door part gained one each. The
location's chain: the child puts a Proxy whose `has` trap counts on its
Location's chain, the parent reads past it, nothing is heard and no trap
runs. The table's realm: with the child's census off, the parent asks
about and lists the child's constructor it hung before its own census was
made, which reaches the parent's table only through the asker's fallback,
and nothing is heard. The harness's
case time is an hour, since a worker first runs every suite it names
inside one case's time. `tools/test_dom_mutants.py`'s
`census-untold-svg-prototypes` is caught. The engine's rules in patch
0064 stay hand mutants, as recorded above: one per guard of the script
realm's test, and the hearer's fallback.

## Strict native answers validation

Patch 0065 adds `JS_NATIVE_ANSWER` at the two native returns.
`tools/test_js_prepare.py` passes (7 tests): the placement pins, and the
prepared engine compiled with and without the patch (host `cc -O2 -g`,
debug prefix mapped) gives the same object bytes; by hand, the unpatched
engine with one blank line added gives different bytes, so the compare
sees a moved line. The DOM host's sanitized profile defines
`OS64_JS_STRICT_NATIVE`, and its `frames-door` part passes there (1426
checks, 0 failed), every native returning an exception with one pending.
By hand, libdom's `d_inert` made to return `JS_EXCEPTION` for its zero
rows stops that probe at the first such member, its message naming the
native and its magic with the sanitizer's stack beneath. The engine
identity (`OS64_JS_ENGINE_ID`) follows the prepared sources, so it
changes with this patch and a bytecode blob cached before it is refused
once.

## A get no census hears validation

Patch 0069 turns `JS_GetPropertyInternal`'s `throw_ref_error` into flags
and adds `JS_GET_PROPERTY_UNHEARD`. `tools/test_js_prepare.py` passes (7
tests), and its pins now include the end of the walk's hearing guard, the
throw test on upstream's bit, the two unheard entry points, and the
opcode order that lets `OP_get_var` pass `opcode - OP_get_var_undef` as
the throw bit. The
prepared engine compiled before and after the patch (host `cc -O2` with
that script's flags, no `-g`) differs in `JS_GetPropertyInternal` in three
places, and nowhere on a found property's path. The miss tail's throw
test is `and r11d,0x1` where it was `test r11d,r11d`, the same count.
Inside the hearing, which is reached only with a census installed and an
object looked up, one `test r11b,0x2` and its branch are added. The rest
is the same blocks in another order and one `nop`'s encoding. The engine
host probes pass (`test_js_port_host.sh`, `test_js_engine_host.sh`,
`test_js_runtime_host.sh`, 145,788 runtime checks). Against the
integration tree it merges (cc937665a), the DOM host's parallel run passes
both profiles with one part changed, member-miss. Its fifth case (the
window, its location and its document as an event's init) came after that
run, and the part run alone in each profile is 586 checks on the base and
596 here, the five new cases' two checks apiece. The scripted-page host
passes with frames off (30,258 checks) and on (56,565), each check the same
by name as the base's. By hand, libdom's `d_dictionary_get` and
`d_dictionary_get_atom` made heard gets (`JS_GetPropertyStr`,
`JS_GetProperty`) fail all five cases, each hearing the dictionary's
members (`DOMRect.w`, `DOMPoint.height`, `bubbles`, `Location.bubbles` and
the rest) beside the page's own misses. The engine
identity (`OS64_JS_ENGINE_ID`) follows the prepared sources, so a bytecode
blob cached before this patch is refused once.

## Host autoinits validation

Patch 0070 adds `JS_AUTOINIT_ID_HOST` and `JS_DefineAutoInitHostProperty`
(CONTRACT.md § Host autoinits). `tools/test_js_prepare.py` passes (7
tests), and its pins now include the id's place in the enum, the alignment
assert, the three-bit realm mask, the host id's dispatch, the init called
before the autoinit is freed, the listing recheck reading the shape, and
the two public declarations. The prepared sources equal the patch's own
`b/` copies byte for byte.

The runtime host suite (`test_js_runtime_host.sh`, 145,830 checks, 0
failures) holds the doors one by one:
- `in`, getOwnPropertyNames, for-in, a spread, Object.assign and
  Reflect.ownKeys make nothing;
- Object.keys, values, entries and JSON.stringify of thirteen
  non-enumerable host autoinits make none; getOwnPropertyDescriptors makes
  all thirteen;
- an enumerable one is listed by the keys and by for-in unmade, and values,
  entries, a spread and Object.assign make it;
- an object that is not extensible, a Proxy and an array are refused;
- in one Object.values walk, a name an earlier getter deleted is skipped
  and one it made is a value;
- a define that changes a flag makes it first, and the keys then read the
  value's flags;
- a delete removes one unasked;
- a function's `prototype`, upstream's own autoinit, is still made by
  Object.keys, measured in the engine's bytes;
- a refused init leaves it to ask again, on an object and on the global; a
  script naming a refused global fails before it runs, and a name in a
  branch never taken is made at the script's start;
- the init runs in the defining realm whichever realm touched it;
- a property that dies unasked never reads its descriptor, even one the
  host freed first (under ASan).

The global's variable reference is allocated from the engine's arenas, so
its failure branch cannot be driven from outside the engine. That branch
returns before anything changes and is checked by reading alone. The
engine host probes pass (`test_js_engine_host.sh`, `test_js_port_host.sh`,
443 adaptation checks).

The DOM host's parallel run passes both profiles (611,125 and 1,095,680
checks). Its new gpu part holds the WebGL family to Chrome 159's capture in
a window, a worker and three frames (another origin's, the page's own
origin's and an opaque one). It also checks that:
- no listing of the window makes the family, and Object.keys, values,
  entries and JSON.stringify are among the listings;
- getOwnPropertyDescriptors makes it;
- every allocation of a first touch, the binding's and the engine's,
  refused in turn, leaves the family unmade and the next touch makes it;
- a retired window's untouched names read undefined while touched ones
  keep their interfaces;
- a drained binding's names read undefined;
- through a window proxy (a window with a browsing context), Object.keys,
  for-in, a spread, Object.assign and JSON.stringify make the family, and
  getOwnPropertyNames and Reflect.ownKeys do not; over a frame's raw
  global the first four make none. The proxy rows are a debt (DEBTS.md, "A
  window proxy's listings make every family") and flip when it is paid.

A family made costs 4,584 engine bytes and 6 host allocations in the target
profile; before it is made, each name costs only a property slot. Measured
there with diagnostics off: a window without a browsing context holds
1,664,520 engine bytes, and an Object.keys(window) leaves 176 more; through
a window proxy (five windows, 7,525,944 bytes) an Object.keys(globalThis)
leaves 8,392, the family among them. yonder's
scripted-page host passes with frames off (30,557 checks) and on (57,090). The
engine identity (`OS64_JS_ENGINE_ID`) follows the prepared sources, so a
bytecode blob cached before this patch is refused once.

## F.1 — shared-runtime realms (2026-11-10)

The [F.1 validation record](../../docs/design/pending/IFRAME_F1_REALMS_VALIDATION.md)
records the two-engine sanitizer matrix, guest JSRT proof, routing mutants,
allocation/teardown coverage and unchanged named WPT results against its base.
The [realm contract](CONTRACT.md#realms) defines ABI 3 and the primary-realm
compatibility boundary; multiple DOM bindings and independent retirement are
outside this cut.
