# brainLoader

The USD-bound scene walk of usdBrain. It reads the prims under a `BrainRoot`
on a composed stage, resolves every relationship once to an index, and fills
the neutral `brain::BrainDesc` that `brainCompile` takes. It never writes to a
stage or a layer.

This library is on the USD side of the boundary. It links OpenUSD and is not
part of the USD-free band; nothing here may be linked into `brain_c`. It is
built only under `USDBRAIN_WITH_USD`.

| File | What it holds |
|---|---|
| `loader.h` | `LoadBrain`, `LoadBrains`, diagnostics, `CompileBrain`, `RegisterSchemaPlugin` |
| `rigResolver.h` | `RigResolver`, the name rules, `TableResolver` and the rig table file |
| `rigexecResolver.h` | `RigexecResolver`, over a baked `.rigexec` (only with rigExec) |
| `descText.h` | Stable text dumps of a `BrainDesc` and a `Program` |
| `schemaTokens.h` | Every schema name the walk uses, in one place |

```cpp
brainLoader::RegisterSchemaPlugin({pluginDir}, &error);   // before any stage
UsdStageRefPtr stage = UsdStage::Open("hero_brain.usda");
auto resolver = brainLoader::TableResolver::Open("hero_rig_table.json", &error);

brain::BrainDesc desc;
brainLoader::BrainPaths paths;
std::vector<brainLoader::LoadDiagnostic> diagnostics;
if (brainLoader::LoadBrain(stage, SdfPath("/Hero/Brain"), resolver.get(),
                           &desc, &diagnostics, &paths)) {
    brain::Program program;
    brainLoader::CompileBrain(desc, paths, &program, &diagnostics);
}
```

## What the walk reads

Everything the compiler's `BrainDesc` can hold:

| Prim | Becomes |
|---|---|
| `BrainRoot` | tick rate, seed, entry machine, the rig pin and the rig's joint count, `brain:innerRate`, the `brain:manip:*` options (release blend, held slot, commit, the commit layer's influence input, pause while held), `brain:inertializers`, and the stage's `upAxis` and `metersPerUnit` (`UsdGeomGetStageUpAxis`, `UsdGeomGetStageMetersPerUnit`; recorded, never converted) |
| `BrainIntentSource` | a source: kind, priority, arbitration, enabled, and whether `brain:upstream` names a mind |
| `BrainIntentChannel` | a channel: value type, direction, semantic, default, range, slot. Its name is its prim name |
| `BrainBlackboard` | one slot per `slot:<name>` attribute: type, initial value, merge rule from `customData` |
| `BrainLogicNode` | a node: op, op version, and `inputs:<name>` matched to the op's inputs by name through the op registry (a value, or a connection to a slot or another node's output) |
| `slot:x.connect` | a slot write |
| `BrainStateMachine`, `BrainState`, `BrainTransition` | machines, states and transitions. A machine under a state is that state's nested machine; a transition's source is its parent state; an inertialize transition's `brain:inertializers` become indices into the root's |
| `BrainRigBinding`, `BrainLayerDrive`, `BrainLocomotion`, `BrainEvent` | outputs, with rig targets resolved to host input indices. A LayerDrive's `brain:clip` gives the clip's time, weight and parameter inputs and its length; `brain:rate`, `brain:param`, `brain:loop`, `brain:syncGroup`, `brain:syncRole` the rest of the clip fields |
| `BrainSafety` | a safety: guards (RigBinding output indices), caps, watchdog, e-stop, onTrip, and joint limits in radians read from the bridge joints |
| `BrainHardwareBridge` | a bridge: kind, its Safety, rate, and per joint a `BridgeJointDef` (pose-matrix joint with parent and axis, published op output, or host input) with its hardware id |
| `BrainTapBinding` | a tap, resolved to a published op output index and checked against its slot's type |
| `BrainSensor`, `BrainGoal` | sensors and goals |

Children are found by type. `Scope` prims may group them. Prims that are
inactive, not defined (a bare `over`), abstract or unloaded are not part of
the brain.

Attributes are read at the default time. An attribute with time samples and
no default is read at its earliest sample. Either way an animatable attribute
with samples gets a `time-samples` warning: samples are not compiled.

`brain:formatVersion` versions the authored prims. The walk reads version 1
(`kAuthoredFormatVersion`) and refuses another. It always asks the compiler
for the `.brainexec` format the compiler writes, which has its own version.

## Order

The walk is deterministic, and its order is the "authored order" that the
compiler breaks ties by.

- Prims are visited depth-first in composed child order:
  `UsdPrim::GetFilteredChildren` with the default predicate and instance
  proxies. Each kind of prim is numbered in that order, on its own. Moving a
  state machine past a logic node changes nothing.
- Composed order includes a stronger layer's `reorder nameChildren`.
- Slots are numbered blackboard by blackboard, and within one blackboard in
  the order of `UsdPrim::GetAuthoredPropertiesInNamespace`: dictionary order
  of the names unless a property order is authored. Text order within the
  layer does not count.
- A node's inputs follow the op's input order, whatever order they are
  authored in.
- Relationship targets keep their composed order (`brain:onEnter`,
  `brain:payload`).
- No unordered container is iterated.

What order decides: transitions of equal priority are checked in child order,
and nodes with no dependency between them run in child order. A priority or
a dependency beats child order. `brainLoaderDeterminism` holds each of these.

## Labels and paths

Labels are debug text; nothing is looked up by them at run time.

- A prim's label is its path relative to the `BrainRoot`: `Main/Ground/ToJump`.
- A slot's is `<Blackboard>.slot:<name>`: `Memory.slot:footL:contact`.
- The brain's is the `BrainRoot` path.
- A channel's is its prim name alone. The channel name is what upstream
  binding matches a mind's out channels to a body's in channels by, so two
  channels of one brain may not share a name (`duplicate-channel`).

`BrainPaths` is the exact side table: one `SdfPath` per element of each
`BrainDesc` array. `MapCompileDiagnostics` uses it to turn the compiler's
`slot 'Memory.slot:jump'` into `/Hero/Brain/Memory.slot:jump`. Beside
the compiled arrays it names the input profile's maps and contexts
(`inputMaps`, `inputContexts`; not compiled) and holds every authored
`brain:id` of the brain by prim path (`ids`, `IdOf()`), which the compiled
description does not carry; the translators read both from it. Engine
hints (`brain:<engine>:...` of the four hint API schemas, applied) are
accepted and not compiled: the runtime ignores them.

## Several brains

`LoadBrains` finds every `BrainRoot` at or under a prim, loads each, and
orders them by their `IntentSource` `brain:upstream` links: a mind before
every body it feeds, visit order otherwise. It reports each link as (body,
source index, mind) with the channels the two pair by name. A cycle of
upstream links is refused (`upstream-cycle`, on every link of the cycle).

## Blend and robot properties

The authoring rules are in
[libs/usdBrain/README.md](../usdBrain/README.md#blend-and-robot-authoring-rules);
the validator holds the same ones. How the walk fills the description:

| Authored | `BrainDesc` |
|---|---|
| `BrainRoot` `brain:manip:commit` | `manipCommit` |
| `brain:manip:layer` (an anim layer prim) | `manipLayerInput`: the host input `<layer>.rigExec:influence`. Resolved whatever the commit; the compiler drops it with `unused-manip-layer` unless the commit is `layer` |
| `brain:manip:pauseWhileHeld` | `manipPauseWhileHeld` |
| `brain:innerRate` | `innerRate` (the bridge's rate is what a joint loop steps at) |
| `BrainRoot` `brain:inertializers` | `inertializers`, in target order: `<op>.inputs:trigger` and `<op>.inputs:duration` |
| `BrainTransition` `brain:inertializers` | `TransitionDesc::inertializers` (empty: every inertializer) |
| `BrainLayerDrive` `brain:clip` | `clipTimeInput` (`<clip>.inputs:time`), `clipWeightInput` (`inputs:weight`, when the rig has it), `clipLength` (the clip prim's `rigExec:length`, seconds) |
| `brain:param` (float or float2 slot) | `param`; `clipParamInput` (`inputs:paramX`) and, for float2, `clipParamInputY` (`inputs:paramY`) |
| `brain:rate` | a connection to a float slot or node output as `rate`, else the value as `rateValue` |
| `brain:loop`, `brain:syncGroup`, `brain:syncRole` | `loop`, `syncGroup` (the token text), `syncRole` |
| `BrainSafety` | `SafetyDesc`; `lowerLimits` / `upperLimits` from each bridge joint prim's `physics:lowerLimit` / `physics:upperLimit`, degrees to radians, in the joint order of the first bridge that names it |
| `BrainHardwareBridge` `brain:joints` | per target: a joint prim is `PoseMatrix` (index and parent from the resolver's joint table, `rigJoint` its rig name, `axis` from `brain:hardwareAxes`); a property is `OpOutput` when the rig publishes it, else `RigInput` (a double or float host input) |
| `rigJointCount` | the resolver's joint count |

## Rig targets

A `RigResolver` turns a rig target on the stage into an index of the rig
program:

```cpp
class RigResolver {
    virtual bool FindHostInput(const SdfPath &primOrProperty, RigTargetHint hint,
                               uint32_t *index, uint8_t *hostKind,
                               std::string *why) = 0;
    virtual bool FindOpOutput(const SdfPath &property, brain::ValueType wanted,
                              uint32_t *index, brain::ValueType *type,
                              std::string *why) = 0;
    virtual const brain::RigTable &GetRigTable() const = 0;
    virtual brain::RigPin GetRigPin() const = 0;
    // Bridge joints read from pose matrices; the defaults have no joints.
    virtual const std::vector<RigJointInfo> &GetJoints() const;
    virtual bool FindJoint(const SdfPath &prim, uint32_t *index,
                           uint32_t *parent, std::string *name,
                           std::string *why);
};
```

The interface takes USD paths; `BrainDesc` gets only the indices, kinds and
types. The pin and the table sizes go into the description, so a compiled
program is tied to that rig by table hash.

Two resolvers ship, and both resolve by name the way a `.rigexec` names
things (`NamedRigResolver`):

| Target on the stage | Looked up as |
|---|---|
| a property, `</Rig/Controls/Hips.avars:tx>` | the host input named `/Rig/Controls/Hips.avars:tx` |
| a mover input, `</Rig/Movers/Bend.inputs:angle>` | the host input of that name |
| an anim layer prim (`LayerDrive` `brain:layer`, `brain:manip:layer`) | the host input `<prim>.rigExec:influence` (float in a real bake) |
| any other prim: a control or joint, `</Rig/Root_ctrl>` (RigBinding, IK goal, Locomotion root, Sensor origin) | the host input `<prim>.posed:space` (matrix4d): the control's posed transform in asset space |
| a blend op prim (`brain:clip`, `brain:inertializers`) | the host inputs `<prim>.inputs:time`, `inputs:weight`, `inputs:paramX`, `inputs:paramY`; `<prim>.inputs:trigger`, `inputs:duration` |
| a tapped property, `</Rig/Legs/ContactL.outputs:contact>` | the op output published under that path, else the one published as `<prim>.<port>` (`/Rig/Legs/ContactL.contact`), which is how a bake with `rigExec:bake:opOutputs` names it |
| a bridge joint prim | the joint of that name in the resolver's joint table; its parent is the nearest ancestor joint |

- `RigexecResolver` works over an opened `.rigexec`
  (`rigExec::RigExecRuntimeReader`). It asks `brainRig`'s `TapReader` whether
  an op output's registered type can become the tap slot's type.
- `TableResolver` works over a rig table file. It is for tests and for brains
  authored against a stand-in rig. A key repeated in one JSON object, and
  an input or op output named twice, are errors (the JSON reader would keep
  one of the values silently).

`MapPrefix(stagePath, rigPath)` rewrites paths before the lookup, for a rig
baked at another prim path than the stage has it at.

What a real usdRig bake gives (established against the bakes under
`examples/ik` and `examples/layers` and the rolling ball):

- **Controls have two routes.** Every `RigExecControl` and `RigExecJoint`
  is baked as its scalar avars (`avars:tx ty tz rx ry rz rspin sx sy sz
  unitScaleFactor`, double, rotations in degrees, plus `avars:rotationOrder`
  and `avars:rotationSign`) **and** one transform input,
  `<prim>.posed:space` (matrix4d). A prim target uses `posed:space`; the
  IK effector is driven the same way (there is no input named after
  `rigExec:effectorControl`). The limit: the brain converts a `float3`
  source to a translation-only matrix and a `quatf` source to a
  rotation-only matrix (`docs/tick.md`, "Conversion to the host kind"), so
  a `float3` binding on a control prim **sets the position and resets the
  rotation to identity**. To move a control and keep its rotation, bind the
  avars one by one (`brain:targetKind = "hostInput"`, the avar property as
  target, a float source; `vec.break2` splits a float2; there is no
  `vec.break3` op yet). `examples/ball` uses the per-avar route,
  `examples/ik` the `posed:space` route. When a control has avars but no
  `posed:space`, the error lists the avars to bind.
- **Scope transforms move nothing.** A bake also gives some scopes a
  transform input named by their prim path (`/Rig`, `/Rig/Controls`,
  `/Rig/Joints`), anchored to the asset root; writing one does not move
  any control. A prim target never resolves to one, and the error says so.
- **Connected mover inputs.** A mover's `inputs:value` and the like are
  host inputs, but one that is connected in the rig takes its connection
  whatever the host sets. The table does not say which; a binding to one
  compiles and has no effect.
- **Taps need a bake that publishes them.** Upstream usdRig publishes no
  op outputs. With the proposed `rigExec:bake:opOutputs` (a local patch,
  `examples/ik/two_bone_ik_taps.rigexec` was baked with it) a bake
  publishes `"<prim>.<port>"`, which the stage side names
  `<prim>.outputs:<port>`. A scalar published through
  `GetPropertyValues` (a property chain) is readable without a patch but
  is not an op output, and a TapBinding cannot read it (yet).

### Backing the resolver with a live evaluator

A DCC does not need a baked file. It implements `RigResolver` over its
evaluator:

- `FindHostInput` calls `RigExecHostInputs::FindHostInput` on the evaluator's
  adapter, with the same names, and may use the hint and the prim's schema
  type to pick an input (the effector control of an IK op, for one).
- `FindOpOutput` answers from the taps the evaluator can publish, comparing
  the output's `RigExecTypeHandle` with the wanted type.
- `GetRigTable` and `GetRigPin` give the tables and pin of the `.rigexec` the
  rig would bake to, so the program still loads in an engine. A one-step
  "bake the rig, compile the brain" plugs in here too.

### Rig table file

```json
{
  "rigTable": 1,
  "rigexecFormatVersion": 77,
  "registryAbiVersion": 16,
  "inputs": [
    { "name": "/Hero/Rig/Layers/Crouch.rigExec:influence", "kind": "float" },
    { "name": "/Hero/Rig/Root_ctrl", "kind": "matrix4d" }
  ],
  "opOutputs": [
    { "name": "/Hero/Rig/Legs/ContactL.outputs:contact", "types": ["bool"] }
  ]
}
```

- `rigTable` is the file's version and must be 1.
- `inputs` are the rig's host inputs in index order. `kind` is a host kind
  name of `brainBinary/hostKinds.h`: `double`, `float`, `bool`, `int`,
  `matrix4d`, `token`, `vec3d`, `vec3f` and the array kinds.
- `opOutputs` are the published op outputs in index order. `types` (or one
  `type`) are the brain value types a tap may read the output as: `bool`,
  `int`, `float`, `float2`, `float3`, `quatf`.
- `joints` (optional) are the rig's joints in the order of its joint pose
  matrices, `{ "name": "<prim path>" }` each; a joint's parent is its
  nearest ancestor in the list. They are not in the pin's hash: a program
  records each pose-matrix joint's name and the adapter checks it.
- `rigexecFormatVersion` and `registryAbiVersion` go into the pin. They
  default to 0.
- `comment` is free text. Any other key is refused.

The pin's hash is `brain::HashRigTable` over names and kinds, so a table file
that lists a `.rigexec`'s inputs and outputs gives the same pin as the file.
`brainc --print-rig-table --rigexec <file>` writes one from a baked rig.

## Diagnostics

Every finding names a prim or property and has a stable code. The walk
collects all of them and does not stop at the first. `brainc` prints them as
`<prim path>:<property>: <severity> [<code>]: <message>`.

Errors:

| Code | Meaning |
|---|---|
| `no-brain`, `no-schema` | the path is not a `BrainRoot`; the schema plugin is not registered |
| `foreign-prim`, `unknown-type`, `placement` | a prim that is not a brain prim, or sits under the wrong parent |
| `unknown-property`, `wrong-kind`, `wrong-type`, `wrong-variability` | an authored property against the schema |
| `bad-token` | a token outside `allowedTokens` |
| `connection` | a connection where none is taken, or more than one |
| `unresolved-target`, `wrong-target`, `cross-brain-target` | a relationship target or connection source that does not exist (an inactive or class brain prim counts as absent: the walk does not compile it), is the wrong kind of object, or is under another `BrainRoot` |
| `load-failed` | the walk failed without another error saying why: a loader defect, reported so that no caller takes the load for a clean one |
| `lost-target` | a target or connection authored in a layer that composition dropped, alone or beside targets that survived: it lies outside the reference that brings the prim in |
| `too-many-targets`, `missing-target` | a single-target relationship with several targets; a required one with none |
| `value-type` | a slot or node output of the wrong value type for the relationship |
| `slot-type`, `slot-merge` | an unsupported slot or parameter type; a bad merge rule |
| `slot-writers` | two writers to one slot and no merge rule |
| `duplicate-channel`, `duplicate-id` | two channels of one name; two prims of one `brain:id` |
| `missing-op`, `unknown-op` | a `LogicNode` without an op, or with one the registry does not hold |
| `unknown-input`, `unknown-output` | an `inputs:` or `outputs:` name the op does not have |
| `type-mismatch` | a parameter authored with another type than the op's |
| `rig-unbound` | a rig target in a brain compiled against no rig |
| `rig-target` | a rig target the resolver cannot find, with its reason |
| `tap-type` | a tapped output that cannot be read as the slot's type |
| `structure` | a rule of the spec: an initial state that is not a child, a transition that leaves its machine, a nested entry machine, a sensor faster than the tick, a range with min above max, two nested machines in one state; and of the blend and robot properties: a param or sync group without a clip, a clip that plays once in a sync group, transition inertializers on a crossfade or not listed by the root, joints, ids and axes that do not pair up, a joint prim without an axis, limits read from below a joint, bridges sharing a Safety with different joints, a target named twice |
| `clip-length` | a clip prim without a `rigExec:length` above 0 |
| `joint-limits` | a bridge joint without `physics:lowerLimit` / `physics:upperLimit`, or with limits out of order |
| `bridge-without-safety` | a `HardwareBridge` that names no `Safety` |
| `format-version`, `bad-value` | an authored format version the walk does not read; a number out of range |
| `upstream-cycle`, `upstream-outside`, `upstream-type` | from `LoadBrains` |

Warnings: `not-compiled`, `id-not-compiled`, `time-samples`,
`target-outside-rig`, `slot-merge` (a foreign `customData` key),
`upstream-no-channel`, `unused-property` (a clip property without a clip,
a sync role without a group, limits on a Safety no bridge names),
`rig-target` as a warning (a clip with no weight input and no layer),
`joint-unwritten`, `no-limits`, `value-ignored` (a LogicNode input,
`brain:weight` or `brain:rate` authored with a connection and a value: the
connection is read). Notes: `input-profile`,
`label-not-carried`.

`CompileBrain` adds the compiler's own diagnostics (`cycle`,
`type-mismatch`, `shared-rig-input`, `unused-slot`, `unreachable-state` and
the rest of `brainCompile/compile.h`), mapped back to prim paths through
the labels it names (`inertializer`, `safety` and `bridge` included), and
to the property the code is about: `no-inertializer` to the transition's
`brain:blendMode`, `inner-rate` to the bridge's `brain:rate`,
`bridge-without-safety` to `brain:safety`, `unused-manip-layer` and the
manip commit errors to the root's `brain:manip:layer`. `brainc` compiles
only a description that loaded without errors.

The walk reports every error the Python validator
(`libs/usdBrain/python/usdBrainValidate.py`) reports on compiled prims, and
uses the validator's codes where the check is the same.
`braincValidatorCrossCheck` holds that.

## Not carried in this version

Authored, valid, and not in the program. Each is reported, never dropped
silently.

| What | Report |
|---|---|
| `BrainInputMap`, `BrainInputContext` | note `input-profile`: the optional input profile, skipped by design |
| `BrainLocomotion` `brain:gaitOp` | warning `not-compiled`: checked to be a rig prim; the program records the mode, move slot, root input and limits and has no field for a gait op |
| `brain:id` | warning `id-not-compiled`, once per brain: checked for uniqueness; a program carries indices and labels (prim paths relative to the BrainRoot) only |
| `BrainInteractionPoint` | warning `not-compiled` from `LoadBrains`: it lives on a world prim; no program carries its interaction, approach, radius, capacity or tags |
| `BrainEvent` `brain:label` | note `label-not-carried`: engines get the output index; the program's label is the prim path |
| time samples | warning `time-samples`: one value per property is compiled (the default, or the earliest sample) |
| `BrainIntentSource` `brain:upstream` | no report: the program records only that the source is upstream; which BrainRoot feeds it is in `LoadedBrains::links` and `brainc`'s `brains.json` |

## Schema names

No file here but `schemaTokens.h` spells a schema name. Its lists are checked
by `brainLoaderSchemaTokens` against
`libs/usdBrain/resources/generatedSchema.usda`: every prim type, property and
token value in the header exists in the schema, every concrete type of the
schema is in the header, and the documented conventions (`slot:`, `inputs:`,
`outputs:`, `brain:default`, `merge`) are in no schema.

## Tests

`ctest -L brainLoader`. Each test registers the schema plugin of the
checkout through `PXR_PLUGINPATH_NAME`.

| ctest | What it holds |
|---|---|
| `brainLoaderSchemaTokens` | the header against the schema |
| `brainLoaderResolver` | the rig table file, the name rules, prefix mapping, and `RigexecResolver` on a real `.rigexec` |
| `brainLoaderDiagnostics` | every diagnostic, each from a small layer with one thing wrong |
| `brainLoaderDeterminism` | the same bytes twice; what authored order decides |
| `brainLoaderHero` | `examples/hero` to a program, checked in detail and run in `brainRuntime` |
| `brainLoaderBlend` | `examples/hero/hero_blend.usda`: clip time written to the rig table's inputs, the sync group's shared phase, the blend space's parameter and rate, the inertialize pulse on ToJump, the drag release callback with the authored commit, pause while held |
| `brainLoaderGuard` | two brains ordered and run linked; a cycle refused; `examples/robot` compiles |
| `brainLoaderRobot` | `examples/robot` end to end: limits, joints and axes; the `.brainexec` read back; a `JointLoop` stepped with synthetic measurements (limits held, velocity capped, watchdog trip) |
| `brainLoaderBall` | `examples/ball` against the real rolling-ball `.rigexec`, run with the rig; a translation bound avar by avar |
| `brainLoaderRealRigs` | `examples/ik` against the real two-bone IK bake with published op outputs (a control prim through `posed:space`, a tap of the solver's output, a state change a tick after the rig moved) and `examples/layers` against the real anim layers bake (a LayerDrive on a real influence input) |
| `brainLoaderWriteNegativeCases` | writes the negative layers for the validator cross-check |
