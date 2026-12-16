# translators

Phase 2 of the design: translators that write an engine's **own** assets
from an authored brain, so that no brain runtime ships and a team can edit
the result with the engine's tools. Phase 1 (the engine plugins over
`brain_c`) stays the guarantee: every prim works there. A translation
carries only the portable subset, and its report says what it dropped.

|  | Run (phase 1) | Translate (phase 2) |
|---|---|---|
| What ships | plugin, `brain_c`, `.brainexec`, rigExecRuntime and `.rigexec` | engine-native assets only |
| Prims | all | the portable subset; the rest is reported as dropped |
| Edited in | the DCC, then recompiled | the engine's own editors after export |
| Determinism | bit for bit, with replay and rollback | whatever the engine gives |
| Rig | any rigExec rig | only what the engine can evaluate |

USD-bound, like `libs/brainLoader` and `tools/brainc`: built only with
`USDBRAIN_WITH_USD=ON`, never linked into `brain_c`.

> **Prototype, and verified unevenly.** Godot output is loaded and run in a
> real headless Godot 4.7.2. Unity and Unreal output is checked
> structurally and run against **models** of the engines written for the
> tests, never in Unity or Unreal. Omniverse output is checked structurally
> and by a write, read, write round trip, never in Kit. See
> [What is verified how](#what-is-verified-how).

## Layout

| Path | Holds |
|---|---|
| `core/translator.h` | the interface `BrainTranslator`, `TranslateContext`, `TranslateResult` (assets, report, manifest), the report and manifest writers, the registry |
| `core/portable.h` | the shared analysis: the portable-subset classification, the flattened state machine, guards as expression trees, layers, events, locomotion, inputs (`BuildPortable`), guards to DNF, names |
| `core/conventions.h` | axis and unit conversion per engine |
| `core/rigLimit.h` | "the rig is the limit": the per-engine capability tables |
| `core/targets.h` | what every translator shares at its end: asset paths, the manifest diff, strict mode, the glue data |
| `usd/contextReader.h` | fills a `TranslateContext` from a stage beside `brainLoader::LoadBrain` |
| `godot/`, `unity/`, `unreal/`, `omniverse/` | the four translators; `templates/` holds the engine-side files they copy (embedded at build time) |
| `tool/main.cpp` | `brainxlate`, the command line |
| `corpus/` | the conformance corpus: brains, recorded inputs, the expected reports |
| `tests/` | unit tests, the brainRuntime reference runner, the engine models, the corpus driver |
| `godot/test_project/` | the Godot project the Godot conformance test runs in |

## The interface

```cpp
class BrainTranslator {
public:
    virtual const char *Target() const = 0;                      // "godot", ...
    virtual std::vector<ElementKind> SupportedKinds() const = 0; // prim kinds it writes
    virtual bool Translate(const brain::BrainDesc &desc,
                           const TranslateContext &context,
                           TranslateResult *result) const = 0;
};
```

`Translate` takes the neutral description, `brain::BrainDesc`, and a
`TranslateContext` with what the description does not carry: each
element's `brain:id`, its prim path, the engine hint values, the input
profile (`BrainInputMap`, `BrainInputContext`, which the scene walk skips
by design), the rig's host input names, the stage's `upAxis` and
`metersPerUnit`, the options (`strict`, a base name), and the previous
export's manifest and assets. `brainxlate` hands a translator only a
brain that loads and compiles: it runs the compiler's checks first, so a
value the runtime refuses (a non-finite number, `bad-value`) never reaches
a writer. It returns in-memory assets (relative path,
bytes, role), a `TranslateReport` and the new manifest; it never touches
the file system. `GetTranslators()`, `FindTranslator(target)` and
`RegisterTranslator()` are the registry.

## The command line

```sh
brainxlate <stage.usda> --target omniverse|godot|unity|unreal -o <dir>
           [--brain </Path/To/BrainRoot>]
           [--rig-table <table.json> | --rigexec <file.rigexec> | --no-rig]
           [--rig-prefix A=B] [--plugin-path <dir>]
           [--strict] [--report text|json] [--name <base>]
           [--up-axis Y|Z] [--meters-per-unit <m>]
brainxlate --list-targets
```

Exit status 0 ok, 1 a load error or a failed export (`--strict` with
drops), 2 usage. The report goes to stdout. Output is deterministic: the
same brain gives byte-identical files (no timestamps, no absolute paths,
no unordered iteration); the corpus tests check it on every brain and
target.

## The report

Every export reports, per authored element: **translated** (and to what
engine object), **dropped** (and why), **lossy** (kept, with a meaning that
changed: slot timestamps and confidence dropped, end-of-tick write timing
not representable, a merged transition's blend), the **unverified
assumptions** it used about the engine, the **run path** requirements
("the rig is the limit"), and on a re-export the **changes** by id. Every
entry names the row of the portable-subset table (or rule) that decided
it. `--report json` gives the same as JSON (`ReportToJson`). With
`--strict` a non-empty dropped list fails the export and writes nothing.

## Re-export by id

Every export writes `<out>/.usdbrain_export.json`: per `brain:id` the asset
and the engine object (state name, parameter name, ...) it went to, and the
list of assets. A later export into the same directory reads it, gives an
element whose id it knows the **same engine name and the same asset**
(even when the prim was renamed), and reports what was added, renamed and
removed; assets no longer written are left in place and named in the
notes. Unity fileIDs and GUIDs are derived from ids, so they are stable
too. An element without `brain:id` is matched by its label, and the report
says so (lossy, rule "Stable ids"). The Omniverse translator also re-reads
its previous layer and keeps OmniGraph nodes it does not know untouched.

## Conventions

The stage's `upAxis` and `metersPerUnit` (from the stage, overridable with
`--up-axis` and `--meters-per-unit`; a `BrainDesc` that carries them is
used first) are converted with the maps the engine plugins use:

| Engine | upAxis Y | upAxis Z | units per metre | handedness |
|---|---|---|---|---|
| Godot | (x, y, z) | (x, z, −y) | 1 | right |
| Unity | (x, y, −z) | (x, z, y) | 1 | left |
| Unreal | (x, z, y) | (x, −y, z) | 100 | left |
| Omniverse | the stage's own | | | |

Brain speeds and velocities are metres per second whatever the stage's
units. What the stage does not author takes USD's fallbacks (Y-up, 0.01
metres per unit), and the report says so (lossy, rule Conventions).

## The portable subset as implemented

| Prims | The spec | As implemented |
|---|---|---|
| StateMachine, State, Transition | engine state machines; blendTime is the blend duration | Yes. The entry machine is the engine machine; **nested machines are flattened** into leaf states (lossy: a child transition on the tick its parent is entered waits a tick; deep history is not kept). Check order is the runtime's: priority high to low, authored order, fromAny expanded into every other state. Blend durations are whole ticks (`round(blendTime × tickRate)`, as the runtime counts). minDuration, one transition per tick and non-interruptible blends are kept (by glue in Godot and Unity, by conditions in Unreal). Inertialize blends are instant switches (lossy). maxTransitionsPerTick above 1 is lossy. A machine the entry does not reach is dropped (the runtime never runs it either). |
| IntentChannel, InputMap, InputContext | input actions with mapping contexts or action maps; Godot contexts become a script | Yes. In channels are actions; Out channels are published parameters; a quatf channel is dropped (no action type). Bindings use a small device table per engine (`gamepad:*`, `keyboard:*`, `keyboard:wasd`, `mouse:*`); an unknown device is dropped. Context priority and consumes have no Unity or Unreal equivalent (lossy). |
| LayerDrive | layer weights, blend weights, blend amounts | Yes, with the brain's fade and cross-fade rules computed by the glue (Godot, Unity) or described for the drive task (Unreal). Clip playback is lossy (the clip must be baked). A source that is not a float slot is lossy. |
| Blackboard | "Mostly"; timestamps and confidence dropped | Every slot is a parameter (Godot: a property of the brain node, because advance expressions cannot read AnimationTree parameters; Unity: Animator parameters, vectors split into components; Unreal: Blackboard keys, quatf as a Rotator). Timestamps and confidence are dropped; merge rules are lossy. A slot fed by a dropped prim (tap, sensor, logic) becomes a parameter game code writes. |
| BrainEvent | anim notifies, Animation Events, signals | Yes, evaluated on the brain's ticks with its edges and windows: Godot's `brain_event` signal, the Unity glue's `OnBrainEvent`; not method-call tracks or Animation Events, which fire on clip time. |
| Locomotion | capsule and rootMotion only | Yes: a CharacterBody3D script, a CharacterController, Character Movement (described); rootMotion turns on the engine's root motion (lossy: maxSpeed and maxAccel no longer limit it). procedural and learned are dropped and require the run path. |
| LogicNode | comparisons and boolean logic only | `compare.*`, `bool.and/or/xor/not`, `bool.fromEvent` become transition conditions and event triggers (an extension: the spec says transition conditions). Every other node is dropped; a transition whose guard needs one keeps its place with an **external parameter** as its condition (lossy: game code sets it). |
| RigBinding | only where the rig maps | See [the rig is the limit](#the-rig-is-the-limit). |
| TapBinding, Sensor, Goal, InteractionPoint, Safety, HardwareBridge | no | Dropped (Omniverse carries taps as brain-only nodes). |
| IntentSource, Inertializer | (not in the table) | Sources become the engine's input; several sources' arbitration is lossy; an upstream mind is dropped. Inertializers are dropped. |

Conditions keep the brain's float semantics: constants are written as the
shortest decimal that reads back as the brain's float (`0.1` is
`0.10000000149011612`), Unity's strict-only float conditions get
`nextafter` thresholds for `>=`, `<=` and `==`, and channel values are
rounded to float before they are compared. A comparison with an infinite
or NaN constant is rewritten exactly with finite constants (`x < inf` is
`x <= FLT_MAX`, anything `== nan` is false), since no engine format holds
an infinity; Unity's `nextafter` threshold next to ±FLT_MAX is clamped
(lossy at that one value, reported). NaN parameter values are not
preserved (a negated comparison is rewritten as its opposite). Numbers are
written and read as C text whatever `LC_NUMERIC` the host process set.

Authored text (labels, `brain:id`) reaches generated GDScript only as
quoted strings in `DATA` or in one-line comments with control characters
replaced, so a label cannot become code. Names the translators make (Unity's
`usdbrain_*` and vector-component parameters, Godot's `_slot` suffix for a
reserved slot name) never take a slot's name.

## The rig is the limit

Every RigBinding and LayerDrive target is checked against a small
capability table per engine (`core/rigLimit.cpp`), keyed by output kind,
target kind and the rig input's host kind. **The tables are policy**, not
engine knowledge:

| Target | Godot | Unity | Unreal | Omniverse |
|---|---|---|---|---|
| layer influence (double, float) | AnimationTree blend amount | Animator layer weight | AnimBP blend weight | Animation Graph variable |
| control (matrix4d, vec3) | SkeletonModifier3D | Animation Rigging constraint | Control Rig control | Write Prim Attribute |
| IK goal (matrix4d, vec3) | SkeletonModifier3D (IK target) | Two Bone IK target | Control Rig control | ControlRigAPI IK targets |
| host input (scalar) | AnimationTree parameter | Animator parameter | AnimBP variable | Write Prim Attribute |
| mover op input | no | no | no | no |

An engine hint maps what the table does not: `brain:<engine>:rigTarget`
(the engine object it is) or `brain:<engine>:bake` (it is baked to clips).
A target that maps to nothing is dropped, and the report's run-path list
names the rig input (and so the op behind it): that character must ship
with the engine plugin. A procedural or learned gait is the same.
Both are declared by the hint API schemas (with `assetPath`, and
`brain:unreal:skeleton` on the root for the Animation Blueprint), so they
are authored with the API applied: `corpus/hints.usda` carries them end
to end through every target, and its corpus entry checks that each value
reaches the report or the emitted files; the hero example carries an Unreal
skeleton and rig target the same way (`examples/hero/hero_engine_hints.usda`,
composed by `hero_dcc.usda`). The Omniverse target reads the
`brain:omni:` namespace of `BrainOmniAPI` (its report name is
`omniverse`).

## Per target

### Godot

| File | What |
|---|---|
| `<base>_tree.tres` | `AnimationNodeBlendTree`: the `States` `AnimationNodeStateMachine` (states, auto-advance transitions with `advance_expression`, `priority`, `xfade_time` and an `xfade_curve` whose Hermite tangents give exactly the brain's curve), and a `Blend2` per layer |
| `<base>_clips.tres` | `AnimationLibrary` of placeholder clips, one per state and layer, to replace with the character's |
| `<base>.tscn` | the character: a `CharacterBody3D` (capsule locomotion) or `Node3D`, the `AnimationTree` (manual process mode), the `Brain` node and the `Input` node |
| `<base>_brain.gd` | the brain node: one property per slot, the data, over `usdbrain_glue.gd` |
| `<base>_input.gd` | the input contexts script, over `usdbrain_input.gd` |
| `<base>_project_input.godot` | the `[input]` section to merge into `project.godot`: one action per binding and direction |
| `usdbrain_glue.gd`, `usdbrain_input.gd`, `usdbrain_movement.gd` | fixed scripts |

How the brain's rules hold in Godot's state machine, each checked by the
conformance test:

- **Order.** Godot takes the lowest-`priority` transition whose expression
  holds; each transition's priority is its rank in the brain's check
  order. Godot keeps one transition per pair of states, so two brain
  transitions to one state are merged into one expression that also
  excludes the transitions the brain checks between them.
- **One per tick, minimum duration, blocking blends.** Every expression
  starts with `gate(i)`, which holds only for the state the tick started
  in, after its minimum duration, and when no non-interruptible blend runs.
- **Blends.** Godot's state machine takes no transition while it
  cross-fades (verified from its source and in the engine). For a
  non-interruptible blend that is the brain's rule; for an interruptible
  one the brain node starts the next state directly (lossy: the pose cuts).
- Godot does not advance a clip that has no track at all, so each
  placeholder clip carries an empty method track on the brain node.
- Godot cannot re-enter the state it is in: self transitions are not taken
  but still block later transitions (lossy).

Drive it at the brain's tick rate (`Engine.physics_ticks_per_second`) or
call `brain_tick()`; push channels with `push_channel()`, and parameters
fed by runtime-only prims with `set_parameter()`.

### Unity

| File | What |
|---|---|
| `<base>.controller` (+ `.meta`) | Animator Controller: parameters, a base layer with the states and transitions, one layer per LayerDrive |
| `<base>.inputactions` (+ `.meta`) | Input System actions: an action map per context and one for context-free bindings |
| `<base>.glue.json` (+ `.meta`) | the glue's data (a TextAsset) |
| `UsdBrainAnimatorGlue.cs` (+ `.meta`) | the glue behaviour: samples channels, writes parameters, counts ticks in states (`usdbrain_ticks_*`), computes two-parameter conditions (`usdbrain_cond_*`), sets layer weights, raises `OnBrainEvent`, moves a CharacterController |

Guards become disjunctive normal form: each conjunction is one
`AnimatorStateTransition` with ANDed conditions, in check order. An
always-true guard gets `If usdbrain_true` (Unity ignores a transition with
no condition and no exit time). Interruptible blends use interruption
source Destination, the others None. Durations are fixed, in whole ticks.
fileIDs and GUIDs are derived from ids. Self transitions are re-entered
by the Animator but not seen by the glue (lossy).

### Unreal

| File | What | Built by `import_usdbrain.py` |
|---|---|---|
| `<base>_import.json` | the index | |
| `<base>_Input.json` | InputActions and InputMappingContexts | **in full** |
| `<base>_Blackboard.json` | BlackboardData and its keys | **in full** |
| `<base>_StateTree.json` | StateTree: states, OnTick transitions in check order with expression conditions, the minimum-duration and blend gates, and the brain rules a drive task follows | **asset only**: states and transitions are logged to build by hand |
| `<base>_AnimBP.json` | Animation Blueprint: the mirrored state machine with cross-fades, layered blends with weight variables, Control Rig targets | **asset only** (needs a skeleton, `brain:unreal:skeleton`): graphs are logged to build by hand |
| `import_usdbrain.py` | the editor importer | |

The StateTree holds the logic and does not blend poses, so cross-fades and
layer weights go to the Animation Blueprint, which follows the
StateTree's `ActiveState`. Run the importer in the editor:

```text
py "<out>/import_usdbrain.py" "<out>/<base>_import.json"
```

It tags every asset with `usdbrain.id` and on a later import updates (and
renames) the asset with that tag instead of making another. **It has never
been run**: it is written from the documented `unreal` Python API.

### Omniverse

One layer, `<base>.usda`, the design's Action Graph and Animation Graph
adapter:

- an Action Graph in OmniGraph's USD layout: an `OmniGraph` prim with
  `evaluator:type = "execution"` and an `int2 fileFormatVersion`,
  `OmniGraphNode` children with `node:type` and `node:typeVersion`,
  `inputs:`/`outputs:` attributes and `.connect` connections. An on-tick
  node feeds a fixed-step accumulator (divergence row 4); each intent
  writes its variable; each condition is compare and boolean nodes
  writing a `guard_*` variable;
- graph variables for the slots, with id, feed and the dropped metadata in
  customData (row 5, layout unverified);
- brain-only nodes in their own `usdBrain.` node:type namespace (intent,
  out channel, tap read, rig binding, layer drive, event, locomotion,
  fixed-step accumulator) carrying the brain's data in customData, which
  Kit keeps and ignores; they run only with the optional Kit extension
  that registers them, which does not exist yet;
- the write timing (row 6) and IK targets (row 8) as customData;
- no input profile: Action Graph has no input mapping, so InputMaps and
  InputContexts are reported dropped and the host writes the intent nodes;
- an Animation Graph mirroring the brain's machines (nesting and fromAny
  kept), **with provisional prim types and attribute names**.

`ReadOmniLayer` reads such a layer back into a `BrainDesc` and context:
write, read and write again gives the same bytes, and nodes of other
node:types are kept untouched on a re-export.

## Unverified assumptions

Each is also listed in every report that uses it.

| Where | Assumption | Table in code |
|---|---|---|
| Omniverse | Animation Graph prim types `AnimationGraph`, `AnimationGraphStateMachine`, `AnimationGraphState`, `AnimationGraphTransition` and attributes `initialState`, `target`, `inputs:condition`, `inputs:duration`, `skelRoot` (the spec: not published; confirm from a Kit file) | `OmniAnimGraphNames_()` |
| Omniverse | the node:type names (`omni.graph.action.OnTick`, `omni.graph.nodes.Compare`, `omni.graph.nodes.BooleanAnd`, `omni.graph.core.ReadVariable`, ...) and their typeVersions; the layout itself is verified | `OmniNodeTypes()` |
| Omniverse | graph variables as `graph:variable:<name>` attributes; evaluationMode, fabricCacheBacking, pipelineStage and fileFormatVersion (1, 9) values | the writer |
| Unity | the `.controller` YAML layout and serializedVersions; the Input System importer GUID `8404be70184654265930450def6a9037`; Animator semantics (checked against a model) | the writer, `tests/unity_model.py` |
| Unreal | the `unreal` Python API calls of the importer; StateTree semantics (checked against a model); Enhanced Input key names | `templates/import_usdbrain.py`, `tests/unreal_model.py` |

## What is verified how

| Target | Structure | Conformance |
|---|---|---|
| Godot | every resource **loaded by headless Godot 4.7.2**; types, states, transitions, expressions, layers and InputMap actions checked there | **in the engine**: the recorded input runs through Godot's AnimationTree at the brain's step and must match brainRuntime |
| Unity | the YAML parsed (Unity's `!u!` tags handled), every fileID resolved to an object of the right class, conditions checked against parameter types, `.meta` GUIDs unique, `.inputactions` ids and action references | against **a model of Unity's Animator** (`tests/unity_model.py`), not in Unity |
| Unreal | every JSON validated against `unreal/usdbrain_import.schema.json`; the four descriptions cross-checked | against **a model of StateTree** (`tests/unreal_model.py`), not in Unreal |
| Omniverse | the OmniGraph layout checked; write, read, write byte-identical; unknown nodes of a hand-made OmniGraph layer kept untouched | none (no Kit) |

The conformance test is the spec's: the same recorded input, one sample
per tick (`corpus/inputs/*.json`: channel values, and values for slots that
runtime-only prims feed), runs through brainRuntime
(`tests/refTrace.cpp`) and through the translated version at the same
fixed step. The leaf state of every tick (so the state sequence and the
tick of every transition) must match exactly, layer weights within 1e-5,
events exactly, capsule velocity within 1e-5. Poses are not compared.

## Tests

```sh
ctest -L translators                       # everything below
ctest -R brainxlateCorpus_hero_godot -V    # one brain, one target
```

| Test | Holds |
|---|---|
| `brainxlateCore` | JSON, conditions to DNF, names, conventions, the capability tables and hints, the analysis on hand-built descriptions, re-export by id, strict, the registry, hostile text in generated scripts, non-finite constants, made-name collisions (Unity's per-state tick parameters too), an event trigger past the DNF cap (reported dropped by Unity and Unreal, not written empty), the Omniverse hint namespace, a comma-decimal locale (run only when one is installed; `LOCPATH` works) |
| `brainxlateCorpus_<brain>_<target>` | determinism, re-export in place, the report against `corpus/expected/<brain>.json`, strict, structure, and conformance where the brain has an input |
| `brainxlateOmniRoundTrip` | the Omniverse layer of every corpus brain: structure, write-read-write (hints kept in the brain data), unknown nodes kept, and what a person adds around the brain's prims kept: a connection from an unknown node into a brain node, attribute metadata, a reference and a variant set on the graph prim |
| `brainxlateNonFinite` | inf and nan layer values, fade and blend times, ranges, an event window and a speed: brainxlate runs the compiler's checks and refuses them (`bad-value`) on every target, writing nothing |
| `brainxlateUnityGlueCompiles` | the Unity glue's C# type-checks against a stub of the UnityEngine API it calls (`unity/tests/UnityEngineStub.cs`), with the .NET SDK's own C# compiler, offline; skipped without .NET. Not Unity |
| `brainxlateReexport_<target>` | `corpus/ids_v1.usda` then `ids_v2.usda` into one directory: renames, removal and addition reported by id, engine names kept |

The Godot tests need a Godot 4 executable: configure with
`-DUSDBRAIN_GODOT=<godot>` (or set `USDBRAIN_GODOT`); without one they are
skipped. The Unity model needs Python with PyYAML. After a deliberate
change of what a translator reports, regenerate a golden with
`tests/xlate_corpus.py ... --update-goldens` and review the diff.

The corpus (`corpus/corpus.json`): one brain per portable prim type
(`sm_priorities`, `sm_equal` for tied priorities in authored order,
`sm_nested`, `intents`, `layers`, `blackboard`,
`events`, `locomotion`, `logic_guards`), two of prims that do not
translate (`runtime_only`, `rig_limit`), `rig_limit` with authored engine
hints (`hints`), and the design's examples (`hero`, `guard_body`,
`guard_mind`, `ball`, `robot`). The corpus brains bind to the stand-in rig
of `corpus/corpus_rig_table.json`. An entry's `expect` lists, per target,
texts that must appear in the report or the emitted files.

## What the translators need upstream

Added on this side for now, and worth moving:

- **`brain:id` in the description.** `BrainDesc` carries labels, not ids;
  `BrainPaths` (brainLoader's side table) now carries every `brain:id` the
  walk read (`ids`, `IdOf()`) and the paths of safeties, bridges,
  inertializers and the input profile's maps and contexts, so the context
  reader no longer walks the stage for them. Ids in the compiled
  description itself would still be the core's change.
- **Schema tokens** (done): the `BrainInputBindingAPI` properties, the
  input context's and the hint namespaces are in
  `libs/brainLoader/schemaTokens.h`, checked against the schema.
- **Hint API properties** (done): `rigTarget`, `bake` and Unreal's
  `skeleton` are declared. Gameplay tags and avatar masks are still
  reserved: no translator reads them yet.
- **Stage metrics.** `BrainDesc` now carries `upAxis` and
  `metersPerUnit`; the context reader uses them when they differ from the
  stage's UsdGeom values (detected at compile time, so it builds against a
  `BrainDesc` with or without them). Whether the stage authored them is
  still read from the stage.
- The lint scopes (`tools/check_agent_rules.py`, `check_allocations.py`,
  `bin/lint`'s cmake-sources) do not cover `translators/`; the stage-write
  rule does not apply there, which is right for the Omniverse writer.

## Limits

- Godot: the input contexts script is loaded but not driven by the tests;
  maxTransitionsPerTick above 1, nested-machine cross-fades and deep
  history are not translated.
- Unity and Unreal were never opened in their engines; the C# glue and the
  Python importer were never compiled or run.
- Omniverse: no Kit, so no conformance run; the brain node types have no
  Kit extension.
- Events are not method-call tracks, Animation Events or anim notifies;
  clips are placeholders; layer drives with clips need baked clips.
