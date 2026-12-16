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
| `BrainRoot` | tick rate, seed, entry machine, the rig pin, `brain:manip:releaseBlend` and `brain:manip:heldSlot` |
| `BrainIntentSource` | a source: kind, priority, arbitration, enabled, and whether `brain:upstream` names a mind |
| `BrainIntentChannel` | a channel: value type, direction, semantic, default, range, slot. Its name is its prim name |
| `BrainBlackboard` | one slot per `slot:<name>` attribute: type, initial value, merge rule from `customData` |
| `BrainLogicNode` | a node: op, op version, and `inputs:<name>` matched to the op's inputs by name through the op registry (a value, or a connection to a slot or another node's output) |
| `slot:x.connect` | a slot write |
| `BrainStateMachine`, `BrainState`, `BrainTransition` | machines, states and transitions. A machine under a state is that state's nested machine; a transition's source is its parent state |
| `BrainRigBinding`, `BrainLayerDrive`, `BrainLocomotion`, `BrainEvent` | outputs, with rig targets resolved to host input indices |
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
`slot 'Memory.slot:jump'` into `/Hero/Brain/Memory.slot:jump`.

## Several brains

`LoadBrains` finds every `BrainRoot` at or under a prim, loads each, and
orders them by their `IntentSource` `brain:upstream` links: a mind before
every body it feeds, visit order otherwise. It reports each link as (body,
source index, mind) with the channels the two pair by name. A cycle of
upstream links is refused (`upstream-cycle`, on every link of the cycle).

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
| an anim layer prim (`LayerDrive` `brain:layer`) | the host input `<prim>.rigExec:influence` |
| any other prim, `</Rig/Root_ctrl>` | the host input named by the prim path (a transform input) |
| a tapped property, `</Rig/Legs/ContactL.outputs:contact>` | the op output published under that path |

- `RigexecResolver` works over an opened `.rigexec`
  (`rigExec::RigExecRuntimeReader`). It asks `brainRig`'s `TapReader` whether
  an op output's registered type can become the tap slot's type.
- `TableResolver` works over a rig table file. It is for tests and for brains
  authored against a stand-in rig.

`MapPrefix(stagePath, rigPath)` rewrites paths before the lookup, for a rig
baked at another prim path than the stage has it at.

Two limits of today's rigs, both reported as `rig-target` with the names the
rig does offer:

- A control prim has no single host input. A bake names a control's avars one
  by one (`Move.avars:tx`, `Move.avars:ty`, ...), and only an anchored
  transform prim gets an input named by its prim path. A `RigBinding`,
  `Locomotion` root or `Sensor` origin that targets a control prim therefore
  does not resolve against a real `.rigexec`; target one avar property with a
  float source instead. The example rig tables name such prims as transform
  inputs, which is a stand-in.
- No usdRig bake publishes op outputs yet, so a `TapBinding` does not resolve
  against a real `.rigexec`. The convention used here, the tapped property's
  path as the published name, is this library's proposal for the bake.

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
| `unresolved-target`, `wrong-target`, `cross-brain-target` | a relationship target or connection source that does not exist, is the wrong kind of object, or is under another `BrainRoot` |
| `lost-target` | targets authored in a layer that composition dropped: they lie outside the reference that brings the prim in |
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
| `structure` | a rule of the spec: an initial state that is not a child, a transition that leaves its machine, a nested entry machine, a sensor faster than the tick, a range with min above max, two nested machines in one state |
| `bridge-without-safety` | a `HardwareBridge` that names no `Safety` |
| `format-version`, `bad-value` | an authored format version the walk does not read; a number out of range |
| `upstream-cycle`, `upstream-outside`, `upstream-type` | from `LoadBrains` |

Warnings: `not-compiled`, `id-not-compiled`, `time-samples`,
`target-outside-rig`, `slot-merge` (a foreign `customData` key),
`upstream-no-channel`. Notes: `input-profile`, `label-not-carried`.

`CompileBrain` adds the compiler's own diagnostics (`cycle`,
`type-mismatch`, `shared-rig-input`, `unused-slot`, `unreachable-state` and
the rest of `brainCompile/compile.h`), mapped back to prim paths. `brainc`
compiles only a description that loaded without errors.

The walk reports every error the Python validator
(`libs/usdBrain/python/usdBrainValidate.py`) reports on compiled prims, and
uses the validator's codes where the check is the same.
`braincValidatorCrossCheck` holds that.

## Not compiled in this version

Authored, valid, and not in the program yet. Each is reported, never dropped
silently.

| What | Report |
|---|---|
| `BrainInputMap`, `BrainInputContext` | note `input-profile`: the optional input profile, skipped by design |
| `BrainSafety`, `BrainHardwareBridge` | warning `not-compiled`, per prim. A bridge without a safety is an error already |
| `BrainLayerDrive` `brain:clip`, `brain:rate`, `brain:param`, `brain:loop`, `brain:syncGroup`, `brain:syncRole` | warning `not-compiled`, per authored property. A drive with a clip and no layer is left out of the program, with every reference to it |
| `BrainLocomotion` `brain:gaitOp` | warning `not-compiled` |
| `BrainRoot` `brain:innerRate`, `brain:manip:commit`, `brain:manip:layer` | warning `not-compiled` when authored to something other than the fallback |
| `brain:id` | warning `id-not-compiled`, once per brain |
| `BrainInteractionPoint` | warning `not-compiled` from `LoadBrains`: it lives on a world prim |
| `BrainEvent` `brain:label` | note `label-not-carried`: the output's label is its prim path |
| time samples | warning `time-samples` |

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
| `brainLoaderGuard` | two brains ordered and run linked; a cycle refused; `examples/robot` |
| `brainLoaderBall` | `examples/ball` against the real rolling-ball `.rigexec`, run with the rig |
| `brainLoaderWriteNegativeCases` | writes the negative layers for the validator cross-check |
