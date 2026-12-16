# Readiness

usdBrain is work in progress, and this is its first pass: the USD-free core
only. Every library below works end to end for the cases its tests cover
and is unfinished: APIs, behavior and the `.brainexec` format may change
without notice.

Readiness levels, as usdRig uses them:

- **Prototype.** Works end to end for the covered cases; expect gaps,
  churn, and breaking changes.
- **Beta.** More mature and broader in coverage, but still pre-stable.
- **Stable.** Not claimed by anything here.

## Libraries

| Library | Covers | Readiness | Notes |
|---|---|---|---|
| `libs/brainBinary` | `Program`, `.brainexec` writer, reader and upgrader, `ValidateProgram`, program limits, rig pin | Prototype | Format version 1. The upgrader mechanism exists and is tested with made-up steps; no real upgrade step exists because no second version does. A program has [upper limits](docs/brainexec-format.md#limits) that are not part of the encoding. |
| `libs/brainOps` | op registry, 46 built-in logic ops | Prototype | Float, vector, compare, bool, timer, edge, latch, delay, random and slot-metadata ops. No blend ops, no int or quaternion math. The registry locks itself and may be used from any threads. |
| `libs/brainCompile` | `BrainDesc` to `Program`, diagnostics | Prototype | Input is a C++ structure; nothing reads USD yet. There is no op upgrader: a node must ask for the registered version of its op. |
| `libs/brainRuntime` | fixed tick, arbitration, sources switched at run time, state machines, goals, rig bindings, layer drives, drags, events and event windows, sensors, capsule locomotion, snapshot, rollback of the rig's inputs, recording | Prototype | Four authored fields are stored, not yet applied: a locomotion's `turnRate` and `deterministic`, and a rig binding's `space` and `targetKind`. Character-space conversion is not implemented; values are written to the rig as given. Locomotion modes `RootMotion` and `Learned` move nothing. Held controls are available to the host by rig input index (`GetHeldRigInputs`), not as the blackboard token array the spec describes: tokens are not a brain value type. See [known limitations](docs/tick.md#known-limitations). |
| `libs/brainRig` | `RigHost`, rig table and pin, `TapReader` over the rigExec runtime | Prototype | Built only with `USDBRAIN_WITH_RIGEXEC=ON`. Tracks one usdRig ref ([compat](docs/compat.md)); no real bake publishes op outputs to tap yet. |
| `capi` (`brain_c`) | C API over brainRuntime and the reading half of brainBinary | Prototype | API version 1, not yet shipped: its surface changed in this pass (a size-stamped `brain_host`, an event phase, an explicit calling convention) without a version bump. Enough to load, bind, tick, snapshot and restore, with the lookups the event, tap and sensor bridges and a debugger need; what is still missing is listed under [gaps](docs/c-api.md#gaps). No engine plugin has been built on it. |
| Build, packaging, CI | CMake package `usdBrain`, boundary checks, `bin/` scripts, GitHub workflow | Prototype | The Linux paths are exercised locally. The Windows job and the workflow as a whole have not run on GitHub yet. |

## What is tested

All tests are plain executables or CMake scripts registered with ctest;
`bin/build.sh` runs them.

| Area | Tests | What they hold |
|---|---|---|
| USD boundary | `boundaryNoUsdHeaders`, `boundaryCheckSelfTest`, `boundaryNoUsdLinkage` | no OpenUSD include or type name in the band; the scanner catches planted violations; `brain_c` links no OpenUSD or TBB (Linux) |
| Documentation | `docsOpsTableCurrent`, `docsCApiCurrent` | the op table of `docs/ops.md` equals the registry; every function `capi/brain_c.h` declares is named in `docs/c-api.md`, exported by `capi/brain_c.map` and called by the C99 driver |
| `.brainexec` | `brainBinaryRoundTripTest`, `brainBinaryRefusalTest`, `brainBinaryFuzzTest`, `brainBinaryUpgradeTest`, `brainBinaryRigPinTest`, `brainBinaryLimitsTest` | write/read round trip and byte-stable output; refusal of truncated, foreign, mis-sized, corrupted, too-new and invalid files, and of programs whose rig writes could not be carried out (host kinds, outputs sharing a rig input); no out-of-bounds read on mutated input; the upgrade chain; the rig pin rules; every table limit at and one past its value, the state word and transitions-per-tick caps, machines nested in themselves or too deep (reachable from the entry machine or not), goals that enter a machine nothing runs |
| Ops | `brainOpsKernelsTest`, `brainOpsThreadsTest` | every built-in op's kernel against expected values written in the test (division by zero, clamp and lerp edges, edge and latch sequences, the one-tick delays, timer saturation, `fresh.*` and `confident.*` for every type including a slot never written, pinned draws of the random generator), a meta-test that fails for a built-in op with no entry, and what `RegisterOp` refuses; concurrent first use, registration and lookup of the registry (under ThreadSanitizer in CI) |
| Compiler | `brainCompileExample`, `brainCompileErrors`, `brainCompileOrder`, `brainCompileMachines`, `brainCompileHostKinds` | the design's worked example; one case per compile error and warning, the program limits included; op ordering, wire and state layout; transition lists, `fromAny` expansion and nesting; the value type to host kind table |
| Runtime | `brainRuntimeInputs`, `brainRuntimeOps`, `brainRuntimeMachines`, `brainRuntimeOutputs`, `brainRuntimeDeterminism`, `brainRuntimeLimits`, `brainRuntimeRollback`, `brainRuntimeNoAlloc` | channel arbitration, taps, sensors and the upstream link, a brain with no sources, sources switched off and on (snapshot and replay included), merge rules across every kind of slot writer, refusal of non-finite inputs, Out channel types; op evaluation, cycle-breaking delays, slot writes and merge rules, seeded random ops against pinned draws, what `Create` refuses; state machines, transitions, blends, nesting and goals; bindings, layer drives and their fade over any range, drags and the held inputs, locomotion, events, event windows, the canonical NaN, and host kind conversions; identical runs, snapshot and restore, replay, refusal of foreign snapshots (another program of the same shape included); what `Create` refuses to allocate, a machine taking its 64 transitions per tick, 64 nested machines, snapshots forged into impossible machine states; the rig's inputs after a rollback for every kind of target, two restores before a tick, a snapshot with inputs pending restored from a later state; no allocation in any tick, the ticks after a restore and a 64-transition tick included (left out of sanitizer builds) |
| brainRig | `brainRigHost`, `brainRigMinimal`, `brainRigDrive` | `RigHost` over a mock of rigExec's host inputs; table and pin of the smallest real `.rigexec`; driving usdRig's rolling-ball rig and reading taps from outputs published by editing the file in memory |
| C API | `brainCApiSymbols`, `brainE2ECApiC99`, `brainE2ECApiStatic`, `brainE2ECApiSafety` | the shared library's exported symbols; the API driven from C99, shared and static; a mind destroyed before its bodies and instances linked in a ring (use after free and leaks, under AddressSanitizer in CI), an exception out of a host callback and the failed state, the size-stamped host struct, sources, held inputs and the rollback queue against the C++ runtime |
| End to end | `brainE2EPipeline`, `brainE2EGolden`, `brainE2EGoldenSourcesO0`, `brainE2EGoldenSourcesO2`, `brainE2EGoldenSourcesO3`, `brainE2EGoldenFma`, `brainE2ECrossCheck`, `brainE2ERandom`, `brainE2EThreads`, `brainE2EWriteExample`, `brainE2ERig` | description to file to instance, C API against C++ runtime; pinned digests of a scripted run, reproduced by the libraries as built and by every library source compiled into the test at `-O0`, `-O2`, `-O3` and (x86-64) `-O2 -mfma`; cross-library agreement (what the compiler accepts, the file keeps and the runtime and C API do); random brains through compiler, file, runtime and C API with a rollback that compares the rig's resulting inputs; eight threads whose first action is a compile or a create; the full loop against a real `.rigexec`, a rollback compared by the reader's joint poses included (with rigExec) |
| Packaging | `bin/test_install.sh` (not a ctest) | install to a scratch prefix; a C program on `usdBrain::brain_c`, the same on `brain_c_static`, a C++ program on the static libraries, a brainRig program, and the engine loop extracted from `docs/c-api.md` build and run against the installed package |
| Repository | `bin/lint` (not a ctest) | boundary scan and its self-test, whitespace, include guards, every `.cpp` named in its `CMakeLists.txt`, version constants readable, the C API against its documentation, export list and C99 driver |

CI runs these on Linux with GCC and Clang and on Windows with MSVC (Debug
and Release) without rigExec, on Linux against the pinned usdRig with
rigExec, on Linux against the checked standard library, on Linux under
AddressSanitizer and UndefinedBehaviorSanitizer, and the two concurrency
tests on Linux under ThreadSanitizer.

Outside `Release` and `MinSizeRel`, GCC and Clang builds compile the
repository's own targets with `_GLIBCXX_ASSERTIONS`
(`cmake/brainFlags.cmake`), so libstdc++ aborts on an out-of-range vector
index or an element taken from an empty vector, as MSVC's debug iterators
do. The default `RelWithDebInfo` build of `bin/build.sh` is such a build.

## What is not tested

- **Anything USD.** There are no schemas and no scene walk; no test starts
  from a stage.
- **A real engine.** `brain_c` is driven by test programs only.
- **Real taps.** No bake publishes op outputs, so taps are tested against
  files edited in memory, never against an asset as authored.
- **Cross-platform bit identity.** The golden tests pin digests of a
  scripted run and reproduce them from the libraries as built and from all
  library sources at `-O0`, `-O2`, `-O3` and `-O2 -mfma`. The same pinned
  digests pass with GCC 13 and Clang 18 on x86-64 Linux. MSVC and arm64 have
  not been tried; the Windows CI job will show whether they hold there. A
  NaN the brain computes is given one bit pattern so that it would agree
  across CPUs, and a test pins the pattern, but only x86-64 has run it.
- **Windows and macOS locally.** Windows is in CI but that job has not run;
  macOS is not in CI. The linkage check is Linux only.
- **Format upgrades from a real older version**, since version 1 is the first.
- **Large programs and long runs.** No performance or soak test; the
  no-allocation test covers one warm brain.
- **Threading at scale.** Eight threads creating, ticking and destroying
  their own brains, and racing the registry's first use, run clean under
  ThreadSanitizer. Nothing runs hundreds of brains across a thread pool,
  and nothing tests a mind and its bodies on different threads (which the
  rules forbid while both tick).
- **A 32-bit build.** Table sizes are computed in `size_t` with overflow
  checks and bounded by the program limits, with armv7 and wasm32 in
  mind; no 32-bit target has been built.
- **The features listed as not yet in the [README](README.md)**: blend ops,
  brainRobot, engine plugins, brainTrace, translators.

Current behavior is defined by source and tests rather than by this page;
treat any mismatch as a prompt to update the page.
