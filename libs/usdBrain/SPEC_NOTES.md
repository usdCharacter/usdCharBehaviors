# Notes for the design spec's author

Every place where the usdBrain schemas, the validator or the scene walk
(`libs/brainLoader`, `tools/brainc`) had to go beyond the design spec, or
against it. Items 1 to 27 are the schema's own decisions, re-derived from
`schema.usda` and this library's README (the schema author's original list
was not kept). The rest come from the scene walk and from making the blend
and robot properties compile. "Spec addition" marks a property the spec
does not have.

## Schema

1. **An abstract base.** `BrainPrim` (abstract typed) carries the one
   property every brain prim has, `brain:id`; the twenty concrete prims
   inherit it. The spec lists `brain:id` per prim only under "Stable ids".
2. **`rel` and `rel[]` are one USD type.** USD relationships are always
   lists; the spec's single-target `rel` is recorded as the absence of
   `customData` `brainMultiple`, and the validator and the walk refuse a
   second target (`too-many-targets`).
3. **Relationship annotations live in `customData`** (`brainTargets`,
   `brainValueTypes`, `brainRequired`, `brainMultiple`).
   `usdGenSchema` strips property `customData` from `generatedSchema.usda`,
   so the plugin ships a copy of `schema.usda` for the validator to read.
4. **"none" means no fallback.** A spec Default of "none" is a property
   declared without a value, except `brain:manip:commit`, whose fallback
   is the token `"none"`.
5. **Variability.** Only the attributes the spec calls animatable
   (`enabled`, `active`, `weight`, `value`, `rate`, `estop`) are varying;
   everything else is uniform.
6. **Slots are a naming convention.** "Typed slot: attributes" became one
   attribute per slot named `slot:<name>`, nested names with `:`; the
   types are bool, int, float, float2, float3, quatf. No schema can declare
   them.
7. **Merge rules are slot metadata**, `customData = { token merge = "max" }`
   (max, or, sum): a `slot:<name>:merge` sibling would collide with nested
   slot names.
8. **A slot the brain writes carries `.connect`.** The spec does not say how
   logic writes a slot; `slot:x.connect` names the LogicNode output or slot
   that writes it, at the end of the tick.
9. **LogicNode parameters** are `inputs:<name>` / `outputs:<name>`
   attributes typed and defaulted by the op; an input holds a value or one
   connection.
10. **`brain:default` is dynamically typed** (follows `brain:valueType`), so
    it is a convention, not a schema property; an event channel takes none.
11. **Channels match by prim name.** Upstream binding pairs a mind's out
    channels with a body's in channels by name, so the prim name is the
    channel name and must be unique within a BrainRoot
    (`duplicate-channel`); a channel's debug label is its prim name.
12. **An event is held in a bool slot.**
13. **Input bindings are a multiple-apply API**, `BrainInputBindingAPI`,
    one instance per binding (`brain:binding:<n>:device` and its siblings),
    applicable to `BrainInputMap` only.
14. **Engine hint APIs** (`BrainUnrealAPI`, `BrainUnityAPI`,
    `BrainGodotAPI`, `BrainOmniAPI`) define what the translators read:
    `assetPath`, `rigTarget` (string) and `bake` (bool, false) on each,
    and `skeleton` (asset) on Unreal's. The rest of each namespace
    (gameplay tags, avatar masks) is reserved until a translator reads it.
    The scene walk accepts them only with their API applied and compiles
    none of them; the validator warns (`hint-unused`) when `rigTarget` or
    `bake` sits on a prim other than a RigBinding or LayerDrive, or
    `skeleton` on one other than the BrainRoot.
15. **`BrainRigAPI`** applies only to `RigExecRoot` and names the brain
    (`brain:brain`); applying it needs no usdRig change.
16. **"Lives under" is recorded** as class `customData` `brainLivesUnder`;
    `Scope` prims may group brain prims and are skipped.
17. **Two relationships cross brains**: `brain:upstream` and `BrainRigAPI`
    `brain:brain`. Every other brain target must be under the same
    BrainRoot (`cross-brain-target`).
18. **`BrainInteractionPoint` is not Xformable**; `brain:approach` names the
    transform an NPC aligns to.
19. **`brain:scope` allows only `character`**; squad and world are open.
20. **Required targets**: `BrainStateMachine` `brain:initial`,
    `BrainTransition` `brain:to`, `BrainHardwareBridge` `brain:safety`.
21. **Channel `brain:range`** is a `float2` (min, max), unset means
    unbounded, and clamps per component; only float, float2, float3
    channels take it.
22. **Two format versions.** `brain:formatVersion` versions the authored
    prims (the walk reads 1 and has no upgrader); the `.brainexec` has its
    own version, which the compiler sets (2 now). The authored value is not
    the file's.
23. **`brain:seed` is a 32-bit int**; the program's seed is 64-bit and gets
    the int's bit pattern.
24. **A transition's source is its parent State**, as the spec's layout
    implies; `brain:fromAny` adds it to every sibling state.
25. **Time samples are not compiled.** An attribute is read at its default,
    or at its earliest sample when it has no default, with a
    `time-samples` warning; a timeline source is the way to animate.
26. **A LayerDrive with a clip needs no layer**: the spec's `brain:layer`
    is optional when `brain:clip` is set.
27. **A brain must be referenced with its rig.** Referencing the BrainRoot
    alone puts every rig target outside the reference, and OpenUSD drops
    such targets (`lost-target`); the spec's guard example references the
    brain alone.

## Scene walk and compile

28. **Debug labels are paths.** A prim's label is its path relative to the
    BrainRoot (`Main/Ground/ToJump`), a slot's `<Blackboard>.slot:<name>`;
    engines get indices.
29. **Control prims are written through `posed:space`.** A real usdRig bake
    gives every `RigExecControl` and `RigExecJoint` scalar avar inputs
    (rotations in degrees) and one transform input, `<prim>.posed:space`
    (matrix4d, the posed transform in asset space). A RigBinding, IK goal,
    Locomotion root or Sensor origin that names a control prim resolves to
    it; the IK effector has no input of its own and is driven the same way.
    **Limit:** a float3 source becomes a translation-only matrix and a quatf
    a rotation-only one, so a float3 binding on a control prim sets the
    position **and resets the rotation**. A position-only write that keeps
    the rotation must bind `avars:tx`, `ty`, `tz` one by one (the per-avar
    route; `examples/ball`). Both routes are documented and the
    diagnostics name both.
30. **Scope transform inputs are refused.** A bake also gives scopes such
    as `/Rig`, `/Rig/Controls` and `/Rig/Joints` transform inputs named by
    the prim path, anchored to the asset root; writing one moves no
    control, so a prim target never resolves to it.
31. **Mover inputs are host inputs** (`inputs:value`, `min`, `max`,
    `defaultWeight`, `enabled`), but a connected one takes its connection
    whatever the host sets, and the rig's table does not say which are
    connected. A binding to one compiles and has no effect.
32. **Taps are not published by any upstream bake.** The walk names a tap by
    the tapped property's path, or as `"<prim>.<port>"` for a stage property
    `outputs:<port>`, which is what a bake publishes for a RigExecRoot's
    `rigExec:bake:opOutputs` with a proposed usdRig patch (not upstream;
    `examples/ik/two_bone_ik_taps.rigexec` was baked with it). Without the
    patch, a scalar published as a property chain is readable through
    `RigExecRuntimeReader::GetPropertyValues()`; that is not an op output,
    and the brain's TapReader cannot read it today. A tap bridge could.
33. **There is no `vec.break3` op**, so a float3 slot cannot be split into
    three per-avar bindings; `examples/ball` binds a translation from a
    float2 and a float.
34. **Spec addition: inertializers are relationships, not a prim.**
    `BrainRoot` `rel brain:inertializers` lists the rig's
    `RigExecInertialize` op prims the brain drives;
    `BrainTransition` `rel brain:inertializers` names the subset an
    inertialize transition pulses (empty: all of them). The walk resolves
    each op to `<op>.inputs:trigger` and `<op>.inputs:duration`. Nothing is
    looked up by name, and the spec's "20 typed prims" stays 20.
35. **Spec addition: `brain:manip:pauseWhileHeld`** (BrainRoot, uniform bool,
    default false) answers the spec's open question as an option: with it,
    the outputs that write a held input stand still; the default is what
    the spec's text describes.
36. **Spec addition: `brain:hardwareAxes`** (HardwareBridge, uniform
    float3[]): the hinge axis of each joint in its rest frame, required for
    joint-prim targets. `RigExecJoint` has no axis or limit attribute.
37. **`brain:joints` takes properties as well as joint prims**: a property
    is read as a scalar angle in radians, from a published op output or,
    failing that, a host input the brain writes. The spec says
    "RigExecJoint prims".
38. **Joint limits use UsdPhysics names.** `brain:limits` names a rig prim
    at or above the bridge's joints, and each joint prim carries
    `physics:lowerLimit` / `physics:upperLimit` in degrees (the
    `UsdPhysicsRevoluteJoint` names and units); the program holds radians.
    The spec's "for example RigExecJoint limits" has no counterpart in
    usdRig. `brain:limits` no longer takes a property target.
39. **One Safety, one joint list.** A Safety holds one list of limits, so two
    bridges that name one Safety with limits must list the same joints.
40. **Joint hierarchy by nesting.** A pose-matrix joint's parent is its
    nearest ancestor joint, as `RigExecJoint` defines the hierarchy; rig
    table files gained an optional `joints` list, which is not in the rig
    pin's hash (the adapter checks each joint's name at bind time).
41. **`brain:innerRate` versus a bridge's `brain:rate`.** The spec leaves the
    relation open. The program stores `innerRate` as information; a joint
    loop steps at its bridge's rate, and a bridge rate that differs from a
    non-zero `innerRate` is the warning `inner-rate`.
42. **Clip lengths come from `rigExec:length`** on the clip prim, the
    attribute the proposed `RigExecClipPlayer` and `RigExecBlendSpace`
    schemas declare. The clip's driven inputs are found by the proposal's
    names: `inputs:time`, `inputs:weight` (optional), `inputs:paramX`,
    `inputs:paramY`.
43. **A clip that plays once cannot join a sync group** (the spec is silent);
    a param or a sync group without a clip is an error, and a rate, loop or
    role without one is ignored with a warning.
44. **`brain:rate` may connect to a LogicNode output**, not only to a slot.
45. **Spaces are recorded, not converted.** The spec says the compiler
    inserts the conversion for character space; the program records the
    stage's `upAxis` and `metersPerUnit` and converts nothing.
46. **Not carried**: `brain:id` (checked for uniqueness), Event
    `brain:label`, Locomotion `brain:gaitOp`, `BrainInteractionPoint`, time
    samples, and which BrainRoot feeds an upstream source (in `brainc`'s
    `brains.json`, not in the program). Each is reported where it applies.
47. **Array taps are reduced.** A rig output that is an array (the IK
    solver's `rig:PointFrameArray`) feeds one value per element; the tap's
    `brain:reduce` picks one (`latest`: the end frame).
48. **Inactive and class prims are not part of a brain.** The walk visits
    what USD's default traversal visits, so a deactivated (`active = false`)
    or `class` brain prim is not compiled, and a target to one is
    `unresolved-target`, like a target to a prim that does not exist.
49. **Partial composition loss is reported.** `lost-target` names the
    first authored target or connection of a property that composition
    dropped, also when others of it survived; each authored path is mapped
    through the composition arc its layer contributes through.
