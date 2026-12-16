# Readiness

usdBrain is work in progress. Every library below works end to end for the
cases its tests cover and is unfinished: APIs, behavior and the `.brainexec` format may change
without notice.

Readiness levels, as usdRig uses them:

- **Prototype.** Works end to end for the covered cases; expect gaps,
  churn, and breaking changes.
- **Beta.** More mature and broader in coverage, but still pre-stable.
- **Stable.** Not claimed by anything here.

## Libraries

| Library | Covers | Readiness | Notes |
|---|---|---|---|
| `libs/brainBinary` | `Program`, `.brainexec` writer, reader and upgrader, `ValidateProgram`, program limits, rig pin | Prototype | Format version 2 (clips, sync groups, inertializers, the manip commit, Safety and HardwareBridge, and the stage's upAxis and metersPerUnit). A version 1 file is upgraded on read by the one real upgrader step, tested against a file the version 1 writer made. A program has [upper limits](docs/brainexec-format.md#limits) that are not part of the encoding. |
| `libs/brainOps` | op registry, 47 built-in logic ops | Prototype | Float, vector, compare, bool, timer, edge, latch, delay, random and slot-metadata ops. No blend ops, no int or quaternion math. The registry locks itself and may be used from any threads. |
| `libs/brainCompile` | `BrainDesc` to `Program`, diagnostics | Prototype | Input is the neutral C++ description that `libs/brainLoader` fills from a stage (or a test builds by hand). There is no op upgrader: a node must ask for the registered version of its op. |
| `libs/brainRuntime` | fixed tick, arbitration, sources switched at run time, state machines, goals, rig bindings, layer drives, clip time and loop modes, sync groups, blend-space parameters, inertialize pulses, drags with release reports and the pause-while-held option, holds from outside (`SetHeld`), events and event windows, sensors, capsule locomotion, snapshot, rollback of the rig's inputs, recording | Prototype | The brain's half of blended animation is complete; the rig's half (the four ops) is not in usdRig yet, so no authored asset plays a clip ([rigexec-additions](docs/rigexec-additions.md)). Four authored fields are stored, not yet applied: a locomotion's `turnRate` and `deterministic`, and a rig binding's `space` and `targetKind`. Character-space conversion is not implemented; values are written to the rig as given. Locomotion modes `RootMotion` and `Learned` move nothing. The manip commits `animation`, `default` and `layer` are reported to the host, not performed: they are DCC authoring actions. Held controls are available to the host by rig input index (`GetHeldRigInputs`), not as the blackboard token array the spec describes. See [known limitations](docs/tick.md#known-limitations). |
| `libs/brainRig` | `RigHost`, rig table and pin, `TapReader`, and `JointAngleReader` (joint target angles for a hardware bridge, also from matrices a host already copied) over the rigExec runtime | Prototype | Built only with `USDBRAIN_WITH_RIGEXEC=ON`. Tracks one usdRig ref ([compat](docs/compat.md)); no real bake publishes op outputs to tap yet. Hinge angles are verified on one hinge of one fixture rig. |
| `libs/brainRigOps` | the four blend ops proposed for rigExec (clip player, blend space, avar mask, inertialize): their math, and a rigExec op library of them | Prototype | Built only with `USDBRAIN_WITH_RIGEXEC=ON`. The ops register, save their settings and run in a compiled rigExec program driven by a brain. They cannot be authored, baked or run from a `.rigexec` until usdRig adds what [rigexec-additions](docs/rigexec-additions.md) lists; `schema.usda` there is a proposal that nothing loads. |
| `libs/brainRobot` | `JointLoop`: one hardware bridge with its Safety, between brain targets and joint commands | Prototype | Interpolation, joint limits, velocity and torque caps, watchdog, latching e-stop, trip behaviours, reset rules, a dynamics hook. Tested on a desk only: no robot and no simulator has run it, and it has no acceleration cap. See [robot.md](docs/robot.md). |
| `libs/brainTrace`, `tools/braintrace` | debugger recordings: `TraceHost`, `TraceRecorder` (rewind ring, streaming), `TraceReader` (seek, resume, queries), `VerifyTrace`, `DiffTraces`, the `braintrace` tool; from C, `capi/brain_trace_c.h` | Prototype | USD-free; see [trace.md](docs/trace.md) for what is recorded, its limits and its tests. Verified only against recordings made by this build. |
| `plugins/godot`, `plugins/unity`, `plugins/unreal` | engine plugins over `brain_c` and the unified rig bridge `brain_rig_c` | **In progress** | Godot: the GDExtension is built and runs in a headless Godot 4.7.2 (48 checks). Unity: the native staging, the binding check (every C function bound), the engine-independent assembly and its 28 console tests run with .NET 8; the Unity-dependent code is only stub-compiled, never compiled by Unity. Unreal: the staged library and a bit-for-bit loop against the C++ libraries run in ctest; the engine module has never been compiled by Unreal. Windows and macOS untried. See [plugins/README.md](plugins/README.md). |
| `hardware/ros2_control` | a ros2_control controller over `JointLoop` | **Unbuilt, untested** | Written against the documented ROS 2 Jazzy API without a ROS 2 installation. Never compiled, never loaded, never run. Outside the build, the tests and CI. |
| `libs/usdBrain` | the brain schemas: a codeless OpenUSD schema plugin, a validator, the generated reference | Prototype | USD side of the boundary. Its `usdBrainSchema*` tests run where a Python with `pxr` is found. See its [README](libs/usdBrain/README.md). |
| `libs/brainLoader` | the scene walk: a stage's brain prims to a `BrainDesc`, rig targets resolved to indices | Prototype | USD-bound; built only with `USDBRAIN_WITH_USD`. See its [README](libs/brainLoader/README.md) for what the walk reads and what it does not yet. |
| `tools/brainc` | stage to `.brainexec` files | Prototype | USD-bound; built only with `USDBRAIN_WITH_USD`. See its [README](tools/brainc/README.md). |
| `libs/brainScene`, `tools/brainbake` | the DCC live binding: a brain ticking against the live rig of an open stage, drags, release commits, and the bake to a `.rigexec` / `.brainexec` pair | Prototype | USD-bound; built only with `USDBRAIN_WITH_RIGEXEC_USD=ON`. See [dcc.md](docs/dcc.md). The drag commit mode `layer` is not implemented (refused with the reason): the rules that key a value into an anim layer live only in ovRig's scene library (`ovrigScene/animLayers.cpp`), which no installed usdRig library offers; `none`, `animation` and `default` are. |
| `translators`, `brainxlate` | translators from an authored brain to Godot, Unity, Unreal and Omniverse assets, the portable-subset report, the conformance corpus | Prototype | USD-bound; built only with `USDBRAIN_WITH_USD`. Godot output is loaded and run in a headless Godot 4.7.2; Unity and Unreal output is checked structurally and against models of the engines written for the tests, never in the engines; Omniverse output only structurally. See [translators/README.md](translators/README.md). |
| `capi` (`brain_c`, `brain_rig_c`) | C API over brainRuntime, the reading half of brainBinary and brainRobot's joint loop; with rigExec, the rig bridge `brain_rig_c.h` over rigExec's runtime and brainRig, in one shared library `brain_rig_c` | Prototype | `brain_c` API version 2 (the plugins' gaps closed: event payloads, `move_capsule_output`, machine structure, slot metadata, the snapshot bound, recording and replay, stage conventions, `brain_api_has`), not yet tagged; the [version policy](docs/c-api.md#versions) is append-only with one raise per release. Rig bridge version 1. What is declined is under [gaps](docs/c-api.md#gaps). The three engine plugins use it; no robot host has been built on it. |
| Build, packaging, CI | CMake package `usdBrain`, boundary checks, `bin/` scripts, GitHub workflow | Prototype | The Linux paths are exercised locally. The Windows job and the workflow as a whole have not run on GitHub yet. |

## What is tested

All tests are plain executables or CMake scripts registered with ctest;
`bin/build.sh` runs them.

| Area | Tests | What they hold |
|---|---|---|
| USD boundary | `boundaryNoUsdHeaders`, `boundaryCheckSelfTest`, `boundaryNoUsdLinkage` | no OpenUSD include or type name in the band; the scanner catches planted violations; `brain_c` links no OpenUSD or TBB (Linux) |
| Documentation | `docsOpsTableCurrent`, `docsCApiCurrent` | the op table of `docs/ops.md` equals the registry; every function `capi/brain_c.h` and `capi/brain_rig_c.h` declare is named in `docs/c-api.md`, exported by its library's version script and called by its C99 driver |
| `.brainexec` | `brainBinaryRoundTripTest`, `brainBinaryRefusalTest`, `brainBinaryFuzzTest`, `brainBinaryUpgradeTest`, `brainBinaryRigPinTest`, `brainBinaryLimitsTest` | write/read round trip and byte-stable output; refusal of truncated, foreign, mis-sized, corrupted, too-new and invalid files, and of programs whose rig writes could not be carried out (host kinds, outputs sharing a rig input); no out-of-bounds read on mutated input; the upgrade chain, and a version 1 file made by the version 1 writer read as the same program the version 2 compiler makes; the rig pin rules; every table limit at and one past its value, the state word and transitions-per-tick caps, machines nested in themselves or too deep (reachable from the entry machine or not), goals that enter a machine nothing runs |
| Ops | `brainOpsKernelsTest`, `brainOpsThreadsTest` | every built-in op's kernel against expected values written in the test (division by zero, clamp and lerp edges, edge and latch sequences, the one-tick delays, timer saturation, `fresh.*` and `confident.*` for every type including a slot never written, pinned draws of the random generator), a meta-test that fails for a built-in op with no entry, and what `RegisterOp` refuses; concurrent first use, registration and lookup of the registry (under ThreadSanitizer in CI) |
| Compiler | `brainCompileExample`, `brainCompileErrors`, `brainCompileOrder`, `brainCompileMachines`, `brainCompileHostKinds`, `brainCompileFormat2` | the design's worked example; one case per compile error and warning, the program limits included; op ordering, wire and state layout; transition lists, `fromAny` expansion and nesting; the value type to host kind table; clips, sync groups, inertializers, the manip commit, Safety and HardwareBridge compiled, with one case per rule they add (a bridge with no Safety among them) |
| Runtime | `brainRuntimeInputs`, `brainRuntimeOps`, `brainRuntimeMachines`, `brainRuntimeOutputs`, `brainRuntimeDeterminism`, `brainRuntimeLimits`, `brainRuntimeRollback`, `brainRuntimeNoAlloc`, `brainRuntimeClips` | channel arbitration, taps, sensors and the upstream link, a brain with no sources, sources switched off and on (snapshot and replay included), merge rules across every kind of slot writer, refusal of non-finite inputs, Out channel types; op evaluation, cycle-breaking delays, slot writes and merge rules, seeded random ops against pinned draws, what `Create` refuses; state machines, transitions, blends, nesting and goals; bindings, layer drives and their fade over any range, drags and the held inputs, locomotion, events, event windows, the canonical NaN, and host kind conversions; identical runs, snapshot and restore, replay, refusal of foreign snapshots (another program of the same shape included); what `Create` refuses to allocate, a machine taking its 64 transitions per tick, 64 nested machines, snapshots forged into impossible machine states; the rig's inputs after a rollback for every kind of target, two restores before a tick, a snapshot with inputs pending restored from a later state, the snapshot size bound reached exactly; no allocation in any tick, the ticks after a restore, a 64-transition tick and a brain with clips, a sync group and inertializers included (left out of sanitizer builds); clip time against an integer oracle over long runs (no drift), the three loop modes, rate clamping, sync phase and leader changes, blend-space parameters, inertialize pulses, release reports for each commit mode, the pause-while-held option, and snapshot, restore and replay of all of it |
| brainRig | `brainRigHost`, `brainRigMinimal`, `brainRigDrive`, `brainRigJointAngles` | `RigHost` over a mock of rigExec's host inputs; table and pin of the smallest real `.rigexec`; driving usdRig's rolling-ball rig and reading taps from outputs published by editing the file in memory; hinge angles from matrices written in the test (scale, wrap at pi, bad input) and from one joint of the rolling-ball rig |
| brainRigOps | `brainRigOpsKernels`, `brainRigOpsOps`, `brainRigOpsRigexec` | curve sampling, wrapping, 1D and 2D blend weights, the avar mask and the inertialize decay against values worked out a second way in the test; the four ops accepted by rigExec's registry, their settings through its payload codec, and run in a compiled rigExec program that a brain drives (clip time, weights and an inertialize pulse); what a `.rigexec` does with these ops today, pinned as the present limits (with rigExec) |
| brainRobot | `brainRobotJointLoop`, `brainRobotThreads` | interpolation, limits, velocity and torque caps, the watchdog, e-stop, every trip reason and trip behaviour, the reset rules, a fixed-seed fuzz that holds the limits and caps on every command, an adversarial fixed-seed fuzz (dt NaN/inf/negative/denormal/huge, targets to the double range, non-finite measurements, zero-width and absent limits) that also holds every running command finite, e-stop requests withdrawn before a step, trips before any known pose, identical runs, no allocation in `Step`; a brain thread publishing against an inner loop stepping (under ThreadSanitizer when built with it) |
| Recordings | `brainTrace*` (see [trace.md](docs/trace.md)), `brainE2ETraceCApiC99` | the recorder, reader, verifier and differ (their own tests), and the trace C API from C99: record, save to memory and a file, stream, read, verify, resume, diff |
| C API | `brainCApiSymbols`, `brainE2ECApiC99`, `brainE2ECApiStatic`, `brainE2ECApiSafety` | the shared library's exported symbols; the API driven from C99, shared and static, version 2 included (the probes, the new lookups, `move_capsule_output`, slot metadata, fired transitions, the snapshot bound, a recording replayed into a second instance); a mind destroyed before its bodies and instances linked in a ring (use after free and leaks, under AddressSanitizer in CI), an exception out of a host callback and the failed state, the size-stamped host struct, sources, held inputs and the rollback queue against the C++ runtime; a host struct of the size before `drag_released` existed; clip, manip and bridge lookups and the joint loop from C99 |
| Rig bridge | `brainRigCApiSymbols`, `brainE2ERigFixtures`, `brainE2ERigCApiC99`, `brainE2ERigCApiCompare` | `brain_rig_c` exports the functions of both headers and nothing else; every rig bridge function from C99 against the library alone (tables, the made host, taps, rollback resets, the driver, joint angles of a three-joint bridge, NULL and refusals); the driver loop bit for bit against the C++ libraries on the rolling-ball rig (snapshots, posed and rest matrices, joint angles), a rollback, and a rollback whose sensor answers come from the recording (with rigExec) |
| End to end | `brainE2EPipeline`, `brainE2EGolden`, `brainE2EGoldenSourcesO0`, `brainE2EGoldenSourcesO2`, `brainE2EGoldenSourcesO3`, `brainE2EGoldenFma`, `brainE2ECrossCheck`, `brainE2ERandom`, `brainE2EThreads`, `brainE2EWriteExample`, `brainE2ERig`, `brainE2EUpgrade`, `brainE2ESnapshotBlend` | description to file to instance, C API against C++ runtime; pinned digests of two scripted runs (the worked example, and a brain with clips, a sync group and inertializers), reproduced by the libraries as built and by every library source compiled into the test at `-O0`, `-O2`, `-O3` and (x86-64) `-O2 -mfma`; cross-library agreement (what the compiler accepts, the file keeps and the runtime and C API do); random brains through compiler, file, runtime and C API with a rollback that compares the rig's resulting inputs, and no snapshot larger than `brain_snapshot_max_size`; eight threads whose first action is a compile or a create; the full loop against a real `.rigexec`, a rollback compared by the reader's joint poses included (with rigExec); the version 1 example file upgraded, compared with a fresh compile and ticked to the host calls the version 1 build made; the blend brain (with and without pause-while-held and SetHeld) restored at every seventh tick into a fresh brain and run on to the straight run's snapshots and host calls, every snapshot within the bound |
| Packaging | `bin/test_install.sh` (not a ctest) | install to a scratch prefix; a C program on `usdBrain::brain_c`, the same on `brain_c_static`, a C++ program on the static libraries (brainRobot included), a brainRig and brainRigOps program, a C program on `brain_rig_c` alone loading the rigExec libraries installed beside it, a brainTrace recording verified from the installed static libraries, and the engine loop extracted from `docs/c-api.md` build and run against the installed package |
| Plugins | the plugins' own ctest and scripts (not in this tree's ctest; in CI) | Unreal: the loop through `brain_rig_c` bit for bit against the C++ libraries, the core under Unreal's flags, the pose handoff under ThreadSanitizer, the exports. Unity: C and C++ reference runs byte-identical, every header function bound, 28 C# tests against the library, the stub compile. Godot: six core suites over the rig bridge, the extension built, and 48 checks in a headless Godot 4.7.2 |
| Repository | `bin/lint` (not a ctest) | boundary scan and its self-test, whitespace, include guards, every `.cpp` named in its `CMakeLists.txt`, version constants readable, the C API against its documentation, export list and C99 driver, the agent rules, no hidden locks, no bare `new`, every file claimed by a licence family; each checker has a self-test |

CI runs these on Linux with GCC and Clang and on Windows with MSVC (Debug
and Release) without rigExec, on Linux against the pinned usdRig with
rigExec, on Linux against the checked standard library, on Linux under
AddressSanitizer and UndefinedBehaviorSanitizer, the concurrency tests
(the op registry's and the robot joint loop's) on Linux under
ThreadSanitizer, and on Linux against a core-only OpenUSD 26.08 with
rigExec; the Linux jobs install `usd-core` so the schema tests run. The
plugins' native libraries and engine-independent tests, and the headless
Godot run, are jobs of their own.

Outside `Release` and `MinSizeRel`, GCC and Clang builds compile the
repository's own targets with `_GLIBCXX_ASSERTIONS`
(`cmake/brainFlags.cmake`), so libstdc++ aborts on an out-of-range vector
index or an element taken from an empty vector, as MSVC's debug iterators
do. The default `RelWithDebInfo` build of `bin/build.sh` is such a build.

## What is not tested

- **The USD side from here.** The schemas (`libs/usdBrain`), the scene
  walk (`libs/brainLoader`) and `tools/brainc` exist and have their own
  tests; see their READMEs for what those cover. The band's tests on this
  page start from a `BrainDesc`, not from a stage.
- **Blended animation against a real asset.** The four ops are not in
  usdRig, so no baked rig holds one: clips, sync and inertialize are
  tested brain-side against logging hosts, and op-side inside a rigExec
  program built by hand. No animation data has been played.
- **A robot.** `JointLoop` has run in unit tests only, and
  `hardware/ros2_control` has never been compiled.
- **A real engine, beyond Godot.** The Godot extension runs in a headless
  Godot; the Unity and Unreal engine code has never been compiled by its
  engine, and their native sides are driven by test programs only.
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
- **Format upgrades across more than one version.** The 1 to 2 step is
  tested on one version 1 file, the worked example.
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
- **The features listed as not yet in the [README](README.md)**: a debugger
  UI. The translators' Unity and Unreal output has never been loaded by
  Unity or Unreal, and Omniverse output never by Kit.

Current behavior is defined by source and tests rather than by this page;
treat any mismatch as a prompt to update the page.
