# The brain in a DCC

How a DCC (ovRig, a usdview-like host, the owner's own DCC) runs a brain
against the live rig on an open stage, and how the same stage becomes the
`.rigexec` and `.brainexec` pair an engine ships. The library is
`libs/brainScene`; the command line is `tools/brainbake`. Both are
USD-bound and build only with `USDBRAIN_WITH_RIGEXEC_USD=ON`, against a
rigExec SDK built with OpenUSD (one whose package has
`rigExec::rigExecScene`); see [Building](#building).

```text
stage ──LoadBrain(LiveRigResolver)──> Program ──> brain::Brain
                                                   │ Tick
   RigHost ── RigExecRigEvaluatorHostInputs ── SetUpstreamInputs ──┐
   drags ───────────────────────── SetInteractiveOverrides ────────┤
                                            RigExecRigEvaluator::Evaluate
   taps <── evaluation observer (FrameEvaluated) <─────────────────┘
```

## Embedding SceneBrain

```cpp
#include "brainScene/sceneBrain.h"

brainScene::SceneBrainOptions options;
options.other = &myHost;            // sensors, events, capsule moves
std::vector<brainLoader::LoadDiagnostic> diagnostics;
auto scene = brainScene::SceneBrain::Create(stage, SdfPath("/Hero/Brain"),
                                            options, &diagnostics);

// Every viewport frame:
scene->GetBrain().PushInput(moveChannel, playerSource, value);
scene->AdvanceTo(currentTimeCode);  // whole fixed ticks, then Evaluate
draw(scene->GetPose());             // the RigExecRigPose of the last tick
```

`Create` reads the BrainRoot's `brain:rig`, builds and compiles a
`RigExecRigEvaluator` for it, takes the live rig table (below), walks and
compiles the brain against it with brainLoader, and creates the
`brain::Brain`. The process must have registered rigExec's plugins and the
usdBrain schema plugin before the stage was opened (`PXR_PLUGINPATH_NAME`,
or `brainScene::RegisterPluginDirectories` and
`SceneBrainOptions::schemaPluginDirectories`).

**Time.** `Advance(seconds)` runs as many whole ticks of `1 / brain:tickRate`
as the accumulated time holds (at most `maxTicksPerAdvance`, extra time is
dropped); `AdvanceTo(timeCode)` advances by the time since the last call in
the stage's time codes per second and evaluates at that time code. Going
back in time runs no tick: the brain does not run backwards. `Step()` is one
tick whatever the time. One tick:

1. drags are sampled (below);
2. the taps staged by the previous tick's evaluation are fed
   (`Brain::FeedTap`);
3. `Brain::Tick`: the brain's targets go through `brain::RigHost` to
   `RigExecRigEvaluatorHostInputs::SetHostInput`, and `CommitHostInputs`
   hands them to the evaluator as upstream inputs;
4. a releasing drag's override is moved (release blend);
5. `RigExecRigEvaluator::Evaluate(time)`; an evaluation observer stages the
   pose's tap values for the next tick;
6. released drags are committed (`brain:manip:commit`).

Measured on the IK fixture (two cores shared with other builds, so loose
numbers): `Create` about 225 ms, of which the in-memory bake about 75 ms;
one tick with its evaluation about 0.09 ms (the evaluation alone about
0.02 ms). Per-tick allocation is not measured; `RigExecRigEvaluatorHostInputs`
builds a new upstream input vector on every commit and `Evaluate` returns
a pose by value, so a tick allocates.

**Changes.** With `trackChanges` (the default) a `UsdNotice::ObjectsChanged`
listener marks the brain stale on any edit under the BrainRoot, a resync of
a prim at, above or under the rig, or an edit of the rig's
`rigExec:bake:opOutputs`. Value edits on the rig (an animator keying a
control, a commit) do not. A stale brain is recompiled at the next tick
boundary of `Advance`/`AdvanceTo` (`recompileOnChange`), or by an explicit
`Recompile()`. A recompile starts a new brain from its start state: every
host input the old one held is reset, drags end, staged taps and the
recording are dropped. A recompile that fails keeps the running brain and
returns the diagnostics; `Advance` does not try again (and so does not walk,
compile and bake every frame over a broken edit) until a further edit makes
the brain stale, and `GetFailedRecompileCount()` counts the failures.

## Live and baked tables

The native evaluator has no list of the host inputs it admits:
`RigExecRigEvaluatorHostInputs` takes whatever list its caller passes (and
usdRig's own tests build that list from a bake's
`RigExecRuntimeReader::GetHostInputInfo`). So the live binding bakes the
rig in memory (`RigExecBakeToBinary` on a scratch evaluator, the default
options: the stage's start time) at every compile and takes the file's
tables, host inputs and published op outputs in file order. Consequences:

- A brain compiled live has the same indices and the same rig pin as one
  compiled against a bake of the same stage: the tests compare the two
  `.brainexec` files byte for byte. **A live binding pins to the hash of
  the live table, which is the table a bake of the stage at that moment
  writes.** The `.brainexec` written for an engine is always compiled
  against the bake that ships beside it (`brainbake`); a live program is
  never shipped.
- A rig the bake refuses (`IsBakeable` reasons) cannot be bound live either.
- Target resolution is brainLoader's (`NamedRigResolver`, for the live
  and the baked resolver alike): a property binds its own host input, a
  layer prim `<layer>.rigExec:influence`, any other prim (a control, an IK
  goal, a locomotion root) `<prim>.posed:space` (matrix4d).
- The bake also lists transform inputs named by a prim path (for the
  fixture rig, `/IkAsset/Rig/Controls` and `/IkAsset/Rig/Joints`, `fed`,
  anchored at the asset). A `.rigexec` takes a matrix there and moves every
  joint below; `RigExecRigEvaluatorHostInputs` refuses them ("names no
  attribute"). brainLoader's rules never bind one, and `LiveRigResolver`
  refuses one should a rule ever reach it, so a brain that compiles in the
  DCC runs there.

## Taps

The spec's tap intake for the DCC is `RigExecTapCallback`. That API exists
only on the op-core `RigExecEvaluator` (`SetTaps`), and
`RigExecRigEvaluator` neither has it nor exposes its op-core evaluator
(`GetBakedProgram()` is a const structural view). The DCC's tap is
therefore "the op output's value read from the evaluated pose": an
evaluation observer (`RigExecEvaluationObserver::FrameEvaluated`) copies it
into a staging buffer during the tick's own `Evaluate` (not during a
`Preview` or any other evaluation, so the history stays deterministic), and
the next tick feeds it. Which published op outputs have a route:

| Op output (as the bake publishes it) | Live route | Values fed |
|---|---|---|
| any `std:Vec3fArray` output in `RigExecRigPose::opOutputs` | `PoseOpOutput` | one Float3 per point |
| a solver's `rig:PointFrameArray` (`<solver>.out`) | `SolverFrames`: `pose.served`, `RigExecFrameDomain::SolverFrames` | one Float3 (the frame origin) per frame |
| a property mover's `std:Float` / `std:Double` (`<mover>.out`) that is the last revision of the one property it moves | `MovedProperty`: `pose.movedProperties[<moved property>]` | one Float |
| anything else (a mover that is not the last revision, other types, pose interpolator outputs) | none: the brain does not compile live | |

A TapBinding whose output has no live route is refused at compile time with
the reason, so a brain that compiles in the DCC is one whose taps work
there. The routes feed exactly what brainRig's `TapReader` feeds from the
`.rigexec` (the equivalence test measures no difference at all on the
fixtures).

Only outputs the bake publishes can be tapped, live or baked: the rig
must author `custom string[] rigExec:bake:opOutputs = ["<prim>.<port>", ...]`
on its RigExecRoot, which only a usdRig with the local patch
`0001-bake-authored-op-outputs` honours (both the live program and the
export program read it; without the patch the bake publishes nothing and
no TapBinding compiles anywhere). The scene walk also wants a tap target to
be a property on the stage, and an op port is none, so the fixture brain
layers declare one (`over "ArmIK" { custom float3[] out }`).

## Direct manipulation

The spec's ranking, as rigExec implements it and SceneBrain uses it:

| Layer, low to high | Set by | Call |
|---|---|---|
| Stage value | authored USD | none |
| Brain targets | `Brain::Tick` through `brain::RigHost` | `RigExecRigEvaluatorHostInputs::SetHostInput`, `CommitHostInputs` → `RigExecRigEvaluator::SetUpstreamInputs` |
| Held drag | the DCC's tools | `RigExecRigEvaluator::SetInteractiveOverrides({RigExecValueOverride{prim, attribute, value}})`, `ClearInteractiveOverrides()` |

The DCC's tools call `BeginDrag(attribute, value)`, `UpdateDrag` and
`EndDrag` with a host input of the live table: an avar
(`<control>.avars:tx`) or the whole transform (`<control>.posed:space`,
a `GfMatrix4d` that is a translation or a rotation). A value the input's
kind cannot take (`brain::CanWriteHostKind`: a vector or a bool onto a
double avar, say) is refused with the reason, rather than shown as a
converted override the brain refuses. A value goes to the
evaluator as an interactive override converted exactly as the brain would
write it, so a held drag beats the brain on the same input by rigExec's own
ranking.

- **Running.** Drag values are sampled once per tick, at the tick boundary
  (the last value before it wins), go to the override and to
  `Brain::PushDrag(input, value, true)`, and are recorded in the input
  history. `EndDrag` is taken at the next boundary
  (`PushDrag(input, value, false)`).
- **Held flag.** The brain learns that an input is held only through
  `PushDrag`, which also makes the brain write the dragged value over its
  own on that input. The ranking above still holds (the override is the
  value shown), and both carry the same value, so behaviour matches; but
  the brain does not keep computing its own target underneath. Asked of
  brainRuntime: `Brain::SetHeld(rigInput, bool)`, which raises the held
  flag (and `GetHeldRigInputs`) and records it, without replacing the
  brain's write.
- **Release blend.** With `brain:manip:releaseBlend` N ticks above zero the
  override is kept after the release and takes, each tick, the value the
  brain wrote to the input (`Brain::GetLastRigWrite`, which during the
  runtime's release blend is `lerp(dragged, brain, k / N)`); on the blend's
  last tick (R + N − 1) the brain's own value is shown and the override is
  cleared. With 0 it is cleared on the release tick.
- **Paused** (`SetPaused(true)`): no tick runs, drags change the override
  as `UpdateDrag` is called (mouse rate), `Preview()` evaluates without
  ticking, and the brain hears nothing. Over a paused brain the override
  stands above the brain's last host inputs, which is the ranking table
  above without any brain involvement.
- **Replay.** `ReplayStep(history)` applies a recorded tick's drag events
  to the overrides exactly as the live path did and the rest through
  `Brain::ReplayNextTick`; the replay test reproduces a session with a drag
  and its blend bit for bit, poses included.

### Commits

On release (`Host::OnDragReleased`, or `EndDrag` while paused) SceneBrain
reports a `DragRelease` (`GetReleases`) and, when the DCC has set an edit
target (`SetCommitTarget(UsdEditTarget)`), commits it with
`brainScene::CommitDragRelease` (`authoring.cpp`, the only file of
brainScene that writes a stage, always into the target it is given):

| `brain:manip:commit` | Authored |
|---|---|
| `none` | nothing |
| `animation` | the last dragged value as a time sample of the attribute at the evaluation time |
| `default` | the last dragged value as the attribute's default |
| `layer` | **not done**: refused with the reason |

`layer` needs the rules by which a key is routed into a `RigExecAnimLayer`
(which mover of the layer holds the avar, a new mover's operation, keying
`inputs:value` so the stack shows the value, turning a muted mover on).
Those live in ovRig's scene library (`PlanLayerKey`, `CreateLayerMover`,
`LayeredValue` in `ovrig/libs/ovrigScene/src/animLayers.cpp`), which no
installed usdRig library offers (`rigExecAuthoring` has no anim layer API);
copying them would fork usdRig's layer semantics.

While the brain writes an input, its host input stands above any authored
value, so a commit shows only once the brain lets go of the input.

## brainbake

```sh
brainbake hero.usda -o build/hero            # <rig>.rigexec, <brain>.brainexec, brains.json
brainbake hero.usda -o out --publish /Hero/Rig/Legs/ContactL.out
brainbake --check out/Rig.rigexec out/Hero_Brain.brainexec
```

The spec's one-step path after format churn: bake the rig with
`RigExecBakeToBinary` (the stage's start time), compile every brain bound
to it against that fresh bake (one rig per run; `--rig`, `--brain`), write
the files and `brains.json` (brainc's manifest plus a `rigexec` entry with
the table hash and published outputs), and run each pair once through the
USD-free path (pin check, `RigHost`, `TapReader`, one tick and one rig
execute). Two runs give byte-identical files. A `.brainexec` checked
against a different bake, of another rig or of the same rig with other
published outputs, is refused with brainBinary's message to recompile.

`--publish` adds entries to the rig's `rigExec:bake:opOutputs` for that
bake only, through the stage's session layer, restored afterwards. A
rigExec that does not honour the attribute publishes none of them, which
brainbake reports as a warning; a tap a brain names that the bake did not
publish is reported by name before the compile error. An output published
only through `--publish` is in the `.rigexec` table but not in the live
table, so the DCC and the engine then pin to different tables: author the
list on the rig instead.

The CLI lives in `libs/brainScene/bakeTool.cpp` (`BrainBakeMain`), because
`tools/` is in the USD-free band and only `tools/brainc` is exempt; the
tool's `main.cpp` names no OpenUSD type. It is meant to become a brainc mode.

## Building

```sh
cmake -S . -B build-dcc -G Ninja -DUSDBRAIN_WITH_RIGEXEC=ON -DUSDBRAIN_WITH_USD=ON \
    -DUSDBRAIN_WITH_RIGEXEC_USD=ON \
    -DCMAKE_PREFIX_PATH="<rigexec-usd-prefix>;<openusd-prefix>"
```

The rigExec prefix is usdRig built with `RIGEXEC_WITH_USD=ON`; its
package config finds pxr through `rigExec_USD_INSTALL_DIR`, and pxr's
config needs OpenSubdiv's config (the Ubuntu 24.04 package's is broken; the
SDK used here carries a shim in the OpenUSD prefix). Tests and a
build-tree `brainbake` need rigExec's plugins: the tests get
`PXR_PLUGINPATH_NAME` from `rigExec_PLUGINPATHS`, brainbake registers them
itself. The tests (`ctest -L brainScene`) use usdRig's `two_bone_ik.usda`
and `anim_layers.usda` (copied, see `tools/license_manifest.json`), the
taps layer `two_bone_ik_taps.usda` written for these tests, and brain
layers over them.

## Feedback for usdRig

1. **A tap list on `RigExecRigEvaluator`.** `SetTaps(RigExecTapList,
   RigExecTapCallback, context)` with taps named as the bake names op
   outputs (`<prim>.<port>`), called after each successful `Evaluate`. The
   smallest form: the baked program already binds the authored outputs
   (patch 0001); publishing their values of any registered type, not only
   `Vec3fArray`, into `RigExecRigPose::opOutputs` (as a type-tagged value,
   not `VtValue` of `VtVec3fArray`) would close the gap without a new
   callback.
2. **Op outputs in the bake** (patch 0001, `rigExec:bake:opOutputs`), or an
   equivalent `RigExecBakeOpts::publishOpOutputs`, upstream. Without it no
   TapBinding compiles against any bake. The patch is not wired into change
   tracking: editing the attribute on a live stage does not rebuild the
   standing program.
3. **Enumerate admissible host inputs** without baking:
   `RigExecRigEvaluator::GetHostInputInfos()` (the bake's table), so a live
   binding does not pay for a bake per compile and works for a rig the bake
   refuses.
4. **Transform inputs named by a prim** (`/…/Rig/Controls`,
   `/…/Rig/Joints`): a `.rigexec` takes them, `RigExecRigEvaluatorHostInputs`
   refuses them. Either the adapter should take them (as an override of
   the prim's transform) or the bake's table should say they are
   file-only; today a brain may bind one that works only in an engine.
5. **Op ports are not properties.** A published op output is named
   `<prim>.<port>`, but the port is not a USD property, so a relationship to
   it does not resolve; a brain layer has to declare a stand-in attribute.
   A schema-declared output attribute per published port would do.
6. **`RigExecValueOverride` is in `rigExec/internal/valueAddress.h`**, yet
   it is the argument type of the public `SetInteractiveOverrides`.
7. **Allocation per call.** `RigExecRuntimeReader::GetJointPoseMatrices`
   and `GetJointRestMatrices` return new vectors on every call;
   `RigExecRigEvaluatorHostInputs::CommitHostInputs` builds a new upstream
   list; `Evaluate` returns the pose by value.
8. **Package.** The installed package config pulls pxr through
   `rigExec_USD_INSTALL_DIR`, and pxr's config fails on Ubuntu 24.04's
   OpenSubdiv config (it names a missing `libosdCPU.a`); a consumer needs a
   shim config. The schema plugin's library is `rigExecImaging`, so USD
   imaging (and OpenSubdiv) is needed even by a headless consumer.
   `rigExec::rigExecScene` must be linked into every executable that
   compiles a stage (its `INTERFACE_SOURCES` anchor); linking it through a
   static library works because CMake propagates the interface source.
