# JavaScript embedding library

R2's two slices implement runtime construction/destruction, ABI-checked context
access, serialized class-ID allocation, bounded source evaluation, controlled
Promise jobs, execute-and-drain, diagnostics, sticky cancellation, bounded file
loading, selected output bindings and copied arguments. Native
hosts register capabilities through the borrowed context using the pinned
QuickJS API. Creation removes SharedArrayBuffer exposure and grants no host
output, arguments, filesystem, networking or process functions.

F.1 adds explicit realms within one engine: separate globals, module providers,
script hosts and output state, sharing the job queue, task budget and failure
state. Legacy operations address the primary realm. A runtime admits up to 65
realms and keeps them until whole-runtime destruction; this does not enable
iframe elements or independent child retirement. See CONTRACT.md § Realms.

F.16 adds a separate native-host-certified child recovery constructor. It can
contain supported child execution overruns after native preparation and a
generation-bound commit. Default/diagnostic constructors and browser consumers
retain terminal failure. See CONTRACT.md § Opt-in child execution recovery.

D8 adds creation-selected teardown reporting/reclamation for audited browser
hosts. Ordinary creation and raw engine destruction retain the fatal policy.
The contract and audits are in [TEARDOWN.md](TEARDOWN.md); independent review
is required before treating this as an accepted browser gate.

`make -C userland js-core` builds the freestanding engine and compiler helpers.
`make -C userland js-library` links the engine and runtime against the real
libmath/libos64 libraries. The default build also produces `libjs.so`, as the
`js` runner's library, so os64get can serve it. The normal ext2 root and FAT
rescue image install `/bin/js`, `/lib/libjs.so`, its libmath/libos64 dependencies,
the pinned QuickJS notice at `/etc/licenses/quickjs.txt`, and V8's notice
for the parts of V8 the patches carry at `/etc/licenses/v8.txt`.
`js-runtime-test` additionally builds the guest consumer at
`userland/obj/js/runtime-core-test`, for installation as `/tests/jsembedtest`
in a disposable validation image. Its reserved slot preserves the existing
application addresses.

Read CONTRACT.md before implementing a consumer and port/README.md for the
adapter's accounting, headers and diagnostic formats. Upstream originals stay
byte-identical; generated copies receive the hash-checked manifest patch series.
`exports.map` publishes the pinned engine binding symbols and public
`os64_js_*` embedding operations, with adapter/compiler helpers private.
The standalone runner integration,
image/licence installation and independent
validation are tracked in JAVASCRIPT_TASKS.md.

Checks:

- `tools/test_js_runtime_host.sh`: shared guest/host consumer cases, the actual
  cross-built engine and M1 maths, an ASan engine build, ASan/UBSan wrapper and
  support fixtures, normal-exit leak checks, allocation-failure sweeps, clock
  failures/deadlines, native bindings/finalizers, Promise checkpoints, class
  allocation across threads, cross-thread cancellation, owned input cleanup,
  EOF probes before buffer growth and memory-budget boundary cases,
  partial output writes, transactional property/handle publication, copied
  arguments and installer failure sweeps. Fatal fixtures
  verify the full JSFA badge through a host exit hook.
- `tools/test_js_realms_host.sh`: focused target-engine realm ownership cases
  from the full runtime suite; `tools/test_js_realms_mutants.py` injects routing
  mistakes through the isolated `tools/mutants_parallel.py` runner.
- `tools/test_js_port_target.sh`: strict target core and binding example,
  import/export and ELF audits, a symbol-only core link with trap dependencies,
  real shared-library dependencies, public maths headers and relink triggers.
- `tools/test_js_contract_headers.sh`: source hashes and contract examples.
- `python3 tools/test_js_image.py`: after `make`, compare the runner, its
  complete shared-library dependency chain and pinned QuickJS notice with
  the standalone ext2 image, disk ext2 root and FAT rescue volume.
- `make -C userland js-measure-test`: build the optional J2 guest consumer
  for recursion/native stack, representative budgets and floating-point state
  across scheduling. `tools/js_measure/README.md` explains its measurements.
- `tools/test_js_port_host.sh`: adapter fixtures with ASan/UBSan and the actual
  cross-built core on the host, using host libm as a substitute for M1.
- `tools/test_js_engine_host.sh`: isolated upstream engine baseline.
- `tools/test_js_support_host.sh`: libos64 prerequisites.

VALIDATION.md records measured results and distinguishes host fixtures from
actual os64 execution. These checks do not establish full ECMAScript/numerical
conformance, complete interrupt coverage or browser event-loop integration.
