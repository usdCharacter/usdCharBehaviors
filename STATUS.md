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
| `libs/brainBinary` | `Program`, `.brainexec` writer, reader and upgrader, `ValidateProgram`, rig pin | Prototype | Format version 1. The upgrader mechanism exists and is tested with made-up steps; no real upgrade step exists because no second version does. |
| `libs/brainOps` | op registry, 46 built-in logic ops | Prototype | Float, vector, compare, bool, timer, edge, latch, delay, random and slot-metadata ops. No blend ops, no int or quaternion math. |
| `libs/brainCompile` | `BrainDesc` to `Program`, diagnostics | Prototype | Input is a C++ structure; nothing reads USD yet. There is no op upgrader: a node must ask for the registered version of its op. |
| `libs/brainRuntime` | fixed tick, arbitration, state machines, goals, rig bindings, layer drives, drags, events, sensors, capsule locomotion, snapshot, recording | Prototype | Four authored fields are stored, not yet applied: a locomotion's `turnRate` and `deterministic`, and a rig binding's `space` and `targetKind`. Character-space conversion is not implemented; values are written to the rig as given. Locomotion modes `RootMotion` and `Learned` move nothing. See [known limitations](docs/tick.md#known-limitations). |
| `libs/brainRig` | `RigHost`, rig table and pin, `TapReader` over the rigExec runtime | Prototype | Built only with `USDBRAIN_WITH_RIGEXEC=ON`. Tracks one usdRig ref ([compat](docs/compat.md)); no real bake publishes op outputs to tap yet. |
| `capi` (`brain_c`) | C API over brainRuntime and the reading half of brainBinary | Prototype | API version 1. Enough to load, bind, tick, snapshot and restore, with the lookups the event, tap and sensor bridges and a debugger need; what is still missing is listed under [gaps](docs/c-api.md#gaps). No engine plugin has been built on it. |
| Build, packaging, CI | CMake package `usdBrain`, boundary checks, `bin/` scripts, GitHub workflow | Prototype | The Linux paths are exercised locally. The Windows job and the workflow as a whole have not run on GitHub yet. |

## What is tested

All tests are plain executables or CMake scripts registered with ctest;
`bin/build.sh` runs them.

| Area | Tests | What they hold |
|---|---|---|
| USD boundary | `boundaryNoUsdHeaders`, `boundaryCheckSelfTest`, `boundaryNoUsdLinkage` | no OpenUSD include or type name in the band; the scanner catches planted violations; `brain_c` links no OpenUSD or TBB (Linux) |
| Documentation | `docsOpsTableCurrent`, `docsCApiCurrent` | the op table of `docs/ops.md` equals the registry; every function `capi/brain_c.h` declares is named in `docs/c-api.md`, exported by `capi/brain_c.map` and called by the C99 driver |
| `.brainexec` | `brainBinaryRoundTripTest`, `brainBinaryRefusalTest`, `brainBinaryFuzzTest`, `brainBinaryUpgradeTest`, `brainBinaryRigPinTest` | write/read round trip and byte-stable output; refusal of truncated, foreign, mis-sized, corrupted, too-new and invalid files, and of programs whose rig writes could not be carried out (host kinds, outputs sharing a rig input); no out-of-bounds read on mutated input; the upgrade chain; the rig pin rules |
| Compiler | `brainCompileExample`, `brainCompileErrors`, `brainCompileOrder`, `brainCompileMachines`, `brainCompileHostKinds` | the design's worked example; one case per compile error and warning; op ordering, wire and state layout; transition lists, `fromAny` expansion and nesting; the value type to host kind table |
| Runtime | `brainRuntimeInputs`, `brainRuntimeOps`, `brainRuntimeMachines`, `brainRuntimeOutputs`, `brainRuntimeDeterminism`, `brainRuntimeNoAlloc` | channel arbitration, taps, sensors and the upstream link, a brain with no sources, merge rules across every kind of slot writer, refusal of non-finite inputs, Out channel types; op evaluation, cycle-breaking delays, slot writes and merge rules, seeded random ops, what `Create` refuses; state machines, transitions, blends, nesting and goals; bindings, layer drives, drags, locomotion, events and host kind conversions; identical runs, snapshot and restore, replay, refusal of foreign snapshots (another program of the same shape included); no allocation in a warm tick (left out of sanitizer builds) |
| brainRig | `brainRigHost`, `brainRigMinimal`, `brainRigDrive` | `RigHost` over a mock of rigExec's host inputs; table and pin of the smallest real `.rigexec`; driving usdRig's rolling-ball rig and reading taps from outputs published by editing the file in memory |
| C API | `brainCApiSymbols`, `brainE2ECApiC99`, `brainE2ECApiStatic` | the shared library's exported symbols; the API driven from C99, shared and static |
| End to end | `brainE2EPipeline`, `brainE2EGoldenO0`, `brainE2EGoldenO2`, `brainE2EGoldenSourcesO0`, `brainE2ECrossCheck`, `brainE2EWriteExample`, `brainE2ERig` | description to file to instance, C API against C++ runtime; pinned digests of a scripted run at two optimisation levels; cross-library agreement (what the compiler accepts, the file keeps and the runtime and C API do); the full loop against a real `.rigexec` (with rigExec) |
| Packaging | `bin/test_install.sh` (not a ctest) | install to a scratch prefix; a C program on `usdBrain::brain_c`, the same on `brain_c_static`, a C++ program on the static libraries, a brainRig program, and the engine loop extracted from `docs/c-api.md` build and run against the installed package |
| Repository | `bin/lint` (not a ctest) | boundary scan and its self-test, whitespace, include guards, every `.cpp` named in its `CMakeLists.txt`, version constants readable, the C API against its documentation, export list and C99 driver |

CI runs these on Linux with GCC and Clang and on Windows with MSVC without
rigExec, on Linux against the pinned usdRig with rigExec, on Linux against
the checked standard library, and on Linux under AddressSanitizer and
UndefinedBehaviorSanitizer.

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
  scripted run and compare them at two optimisation levels. The same pinned
  digests pass with GCC 13 and Clang 18 on x86-64 Linux. MSVC and arm64 have
  not been tried; the Windows CI job will show whether they hold there.
- **Windows and macOS locally.** Windows is in CI but that job has not run;
  macOS is not in CI. The linkage check is Linux only.
- **Format upgrades from a real older version**, since version 1 is the first.
- **Large programs and long runs.** No performance or soak test; the
  no-allocation test covers one warm brain.
- **Threading.** One brain per thread is the rule; nothing tests many
  brains ticking in parallel.
- **The features listed as not yet in the [README](README.md)**: blend ops,
  brainRobot, engine plugins, brainTrace, translators.

Current behavior is defined by source and tests rather than by this page;
treat any mismatch as a prompt to update the page.
