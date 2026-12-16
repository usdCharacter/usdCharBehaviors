# Compatibility with usdRig

usdBrain is a sidecar of [usdRig](https://github.com/usdCharacter/usdRig): it
builds against an installed rigExec SDK and extends it from outside. This
page records which versions it speaks, the row it adds to usdRig's
[compatibility matrix](https://github.com/usdCharacter/usdRig/blob/main/docs/compat-matrix.md),
what it still needs from usdRig, and feedback found while building against
the SDK.

It documents current behavior, not a stability promise: every library here
is a prototype ([STATUS.md](../STATUS.md)).

## What usdBrain speaks

| Contract | Value | Defined in | Enforced by |
|---|---|---|---|
| `.brainexec` format (writer and reader) | **2** | `kBrainFormatVersion`, `libs/brainBinary/program.h` | `ReadProgram` refuses a newer file and upgrades an older one it has an upgrader for (version 1); see [brainexec-format.md](brainexec-format.md) |
| brain_c C API | **2** | `BRAIN_C_API_VERSION`, `capi/brain_c.h` | `brain_api_version()`; a caller refuses a library older than its header, and probes additions with `brain_api_has` ([versions](c-api.md#versions)) |
| brain_rig_c C API (the rig bridge) | **1** | `BRAIN_RIG_C_API_VERSION`, `capi/brain_rig_c.h` | `brain_rig_api_version()`; in the `brain_rig_c` library only, built with rigExec |
| `.rigexec` format it pins brains to | **77** | rigExec's `RigExecFormatVersion` (`rigExecBinary/format.h`), compiled into brainRig | `CheckRigPin` refuses a brain pinned to another |
| rigExec op registry ABI it pins brains to | **16** | rigExec's `kRigExecRegistryAbiVersion` (`rigExec/api/registry.h`), compiled into brainRig | `CheckRigPin` refuses a brain pinned to another |
| rigExec package | **0.2.0** | `find_package(rigExec)` | CMake |
| usdRig ref | branch `ovrig-series-4/05-cpp-scene`, commit `590ed15` (PRs #271 to #281 of the `ovrig-series-4` stack merged down into it) | `USDRIG_REF` in `.github/workflows/ci.yml` | CI builds that ref |

The installed CMake package reports the same numbers:
`usdBrain_FORMAT_VERSION`, `usdBrain_C_API_VERSION`,
`usdBrain_RIG_C_API_VERSION` (empty without rigExec),
`usdBrain_RIGEXEC_VERSION`, `usdBrain_RIGEXEC_FORMAT_VERSION`,
`usdBrain_RIGEXEC_REGISTRY_ABI_VERSION`. The rigExec values are read at
configure time from the SDK being built against, so they are whatever that
SDK is; the table above is the SDK this pass was developed and tested on.

Rules:

- brainRig is rebuilt against the SDK of the rigExec it runs with. It
  follows rigExec's reader rule: only the one `.rigexec` version.
- A `.brainexec` compiled against a rig is valid for exactly that rig's
  host input and published op output tables, that `.rigexec` format and
  that registry ABI. After a rebake that changes the tables, or a usdRig
  bump of either version, **recompile the brain**. There is no upgrade path
  across a rig change, by design: the indices would be wrong.
- `brain_rig_c` links rigExec's static runtime in and loads
  `rigExecBuiltins` and `rigExecOpCore` from its own directory: ship those
  two with it, from the same SDK it was built against.
- brainBinary, brainOps, brainCompile, brainRuntime and brain_c contain no
  rigExec code. They only carry the two version numbers and the table hash
  as integers, so they build and run without usdRig.

## The sidecar row

The row usdBrain adds to usdRig's "Sidecar compatibility" table:

| Repository | What it consumes | Pin today | `.rigexec` it reads | Plugin API |
|---|---|---|---|---|
| usdBrain | the installed USD-free rigExec SDK (`find_package(rigExec)`): `rigExec::rigExecRuntime` and `rigExec::rigExecBuiltins`, through `rigExec/api/hostInputs.h`, `rigExec/api/registry.h`, `rigExecRuntime/runtime.h`, `rigExecBinary/format.h`, `rigExecStdTypes/stdTypes.h` and `rigExecRigTypes/rigTypes.h`. `libs/brainRigOps` also links `rigExec::rigExecOpCore` (`rigExec/api/opPorts.h`, `payloadCodec.h`, `rigDesc.h`, `rigExecStdTypes/array.h`). Only those two libraries use rigExec; the rest of usdBrain builds without usdRig. | usdRig `ovrig-series-4/05-cpp-scene` (`590ed15`), set as `USDRIG_REF` in its CI | 77, through `RigExecRuntimeReader`; it does not parse the file itself. A compiled brain is also pinned to the rig's host input and op output tables | op registry ABI 16, stamped into each compiled brain and checked at bind. `libs/brainRigOps` is an op library of four ops (name space `brain`) handed to the registry through `RigExecRegistryInit`; it is not an OpenUSD plugin and brings no binder ([rigexec-additions.md](rigexec-additions.md)) |

And for usdRig's bump checklist: after a `.rigexec` format or registry ABI
bump, rebuild usdBrain against the new SDK, update the table above and
`USDRIG_REF`, refresh the `.rigexec` fixtures under
`libs/brainRig/tests/fixtures` (copies of usdRig's `tests/fixtures/minimal.rigexec`
and `docs/examples/tutorial_rolling_ball.rigexec`), and recompile shipped
brains.

## Still needed from usdRig

Four items, with their state after this pass. Items 2 and 4 were checked
against a full, USD-enabled usdRig build (usdRig `05aec37`, content equal
to the pinned `590ed15`, with OpenUSD 26.08) and real bakes of usdRig's own
stages (`examples/ik/two_bone_ik_taps.rigexec`,
`examples/layers/anim_layers.rigexec`).

| # | Need | State | Detail |
|---|---|---|---|
| 1 | A stability promise for the headers usdBrain builds on: `taps.h`, `hostInputs.h`, `inputWriter.h`, `registry.h`, `rigExecRuntime/runtime.h` | **open** | usdRig marks every layer prototype or beta and promises nothing for these headers. brainRig compiles against `hostInputs.h`, `registry.h` and `rigExecRuntime/runtime.h` as they are at the pinned ref, and the pin (format 77, ABI 16) is the only guard: a change that keeps both numbers but alters a signature or a layout breaks brainRig at compile time at best. `taps.h` and `inputWriter.h` are not used by this pass. |
| 2 | Taps in the bake: a way for a bake to publish chosen op outputs by name, so a brain can tap them | **solved by a local patch, pending upstreaming** | Unpatched usdRig publishes no op outputs from a bake (only a test hook injects them). The 77-line patch [`docs/usdrig-patches/0001-bake-authored-op-outputs.patch`](usdrig-patches/README.md) to `libs/rigExec/internal/bakedOpNodes.cpp` lets a `RigExecRoot` author `custom string[] rigExec:bake:opOutputs = ["<primPath>.<port>", ...]`, and the bake publishes those ports under that text; the runtime reader needs no change. Demonstrated end to end: `two_bone_ik_taps.rigexec` publishes the IK solver's frames (`rig:PointFrameArray`) and a scalar mover (`std:Float`), and a brain taps both. Until it is upstream, a bake with taps needs a patched usdRig. |
| 3 | Avar ops from a plugin: registering the blend ops' avar outputs as rigExec ops from outside usdRig | **answered: the op half works from outside, the authoring and bake half does not** | See below. |
| 4 | Taps in a DCC: the native, USD-bound evaluator (`RigExecRigEvaluator`) reporting op outputs | **open** | The native evaluator has no tap API: `SetTaps` exists only on the op-core `RigExecEvaluator`. A DCC binding that drives the native evaluator cannot read a brain's taps from it; an evaluation observer can stand in for scalar signals (a property value read after each evaluation), not for solver frames. |

Facts from the real bakes that the brain side relies on: a control exposes
`<control>.posed:space` (matrix4d) as a host input besides its scalar
avars, which are in degrees for rotations; an anim layer's influence is
the host input `<layer>.rigExec:influence` (float), which a LayerDrive
writes; a rig's published property values (`GetPropertyValues`) are not
op outputs and cannot be tapped.

### Item 3: avar ops from a plugin

The question was whether the external plugin path, documented for point
movers, can take the four blend ops, which work on avars. It has two
halves and they have different answers.

**The op half: yes.** An op library from outside usdRig registers ops of
any port types, and nothing in the registry is specific to movers or
points. `libs/brainRigOps` is such a library: four ops over `std:Double`,
`std:Int` and `std:DoubleArray`, two with saved payloads, two with
per-node state. Evidence, all USD-free and run by ctest:

- `RigExecRegistry::Validate` accepts the built-ins plus the library and
  gives a fingerprint of its own; `RigExecEnsureBuiltinRegistry` registers
  it (`brainRigOpsOps`).
- The ops run inside a program built with `RigExecRigDescBuilder`,
  compiled with `RigExecCompile` and evaluated by `RigExecEvaluator`,
  including the state the inertializer keeps between evaluations, and a
  brain drives that program through its `Host` (`brainRigOpsOps`).
- `RigExecRuntimeReader` resolves `brain:AvarMask` and `brain:Inertialize`
  from a `.rigexec` manifest against the registry and accepts nodes of
  them (`brainRigOpsRigexec`).

**The authoring and bake half: no, not through the documented path.**
`docs/concepts/external-movers.md` and `rigExecScene/externalOps.h` bind
an external op to a *mover*: the `External` revision op "in the points
domain", through a `RigExecExternalOpBinder` whose feeds are the points
entering a revision, the base points, declared inputs, the mover's
transform and its influences (`RigExecExternalOpSource`). There is no
feed for an avar, no property-domain `External` op
(`RigExecMoverDomain` has `PropertyFloat`, but the scene walk admits
external handlers for `Points` only: `sceneDescriptors.cpp`), and
nothing by which an op's output becomes an avar's value. So a codeless
schema for `RigExecClipPlayer` cannot be bound to `brain:ClipPlayer` by
a plugin today, the native and frozen evaluators cannot run it from a
stage, and the bake cannot emit it.

Three things in the `.rigexec` itself also stand in the way of a baked
rig running these ops, each pinned by `brainRigOpsRigexec`:

1. A node runs only as a step of the baked step graph (`File.steps`,
   clustering, cones). A node added to `op_graph.nodes` without a step is
   opened, its outputs are published, and it never runs.
2. An output whose size comes from the rig description
   (`RigExecOutputBound::Host`, which the clip player and blend space use
   for their avar arrays) has no field in the file: Open refuses the node
   ("needs a bound from the description").
3. An op input is another node's output, a constant, or a lookup of a
   value of the baked rig; a lookup belongs to the node the bake made it
   for. No feed says "host input N", so a brain's `time`, `weight` and
   `trigger` cannot reach an op.

**So:** by the design's own rule ("if it can't take them, the four ops
move into rigExec itself"), the ops belong in usdRig, or usdRig grows a
property-domain external binder. Either way the math and the op
descriptors are written and tested here, and
[rigexec-additions.md](rigexec-additions.md) lists what usdRig has to
add.

## Feedback for the usdRig stack

Found while building brainRig against the SDK (first at `05aec37`, now `590ed15`). None blocks
usdBrain today.

1. **`rigExecConfig.cmake` expands `@PACKAGE_INIT@` three times.** The
   template's comment mentions the placeholder twice in prose, and
   `configure_package_config_file` substitutes it there as well: the
   installed file carries the whole init block (the prefix computation and
   the `set_and_check` / `check_required_components` macros) three times,
   twice in the middle of a comment sentence. It works, since the block is
   idempotent, but the comment is unreadable and the macros are defined
   three times. Spell the placeholder differently in the comment.
2. **Only the Release configuration is exported.** The SDK installs
   `rigExecTargets-release.cmake` alone. A single-configuration consumer in
   another configuration still links (CMake falls back to the one imported
   configuration), which is how usdBrain's `RelWithDebInfo` build works. A
   multi-configuration or MSVC Debug consumer gets Release libraries, with
   the runtime-library mismatch that implies. Either document Release as
   the only supported configuration or install more than one.
3. **`RigExecRuntimeOpOutput::value` before the first `Execute`.**
   `rigExecRuntime/runtime.h` says the pointer is null before the first
   `Execute` and after one that failed. The reader returns non-null pointers
   to default-constructed values before the first `Execute`
   (`testRigDrive.cpp` records it). `TapReader` skips a null value as the
   header says, so today it feeds default values if asked before the first
   `Execute`. Make the code match the comment, or the comment the code.
4. **`GetOpOutput` copies the name on every call.** `RigExecRuntimeOpOutput`
   holds a `std::string name`, so reading one output's value per frame
   copies (and may allocate) its name. A per-frame reader wants the value
   and type without the name: an overload, or a `const std::string &` /
   `string_view`.
5. **The C++ layout of op output types is not documented in `runtime.h`.**
   `value` is a `const void *` to "registered type `type`". What that
   points at for each standard and rig type (`std:Vec3f`, `std:Mat4d`,
   `rig:PointFrame`, the array types) has to be read out of
   `rigExecStdTypes` and `rigExecRigTypes`. A table in `runtime.h`, or a
   typed accessor, would make a consumer independent of those internals.
   brainRig's reading of them is the table in `libs/brainRig/rigBinding.h`.
