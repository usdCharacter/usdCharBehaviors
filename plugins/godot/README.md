# usdBrain for Godot

A GDExtension that runs usdBrain programs (`.brainexec`) on rigExec rigs
(`.rigexec`) inside Godot 4.7 or later. It is a thin layer over the C API
([`capi/brain_c.h`](../../capi/brain_c.h)) and its rig bridge
([`capi/brain_rig_c.h`](../../capi/brain_rig_c.h)), both walked through in
[docs/c-api.md](../../docs/c-api.md), linked statically
(`usdBrain::brain_rig_c_static`, which carries the USD-free rigExec runtime):
no OpenUSD is needed at run time.

The extension is C++ and could call brainRig directly, but it goes through
the rig bridge like the Unity and Unreal plugins: one tested rig path for all
three engines (taps through brainRig's `TapReader`, joint matrices copied
without allocating, the pin check, the registry set-up), where the plugin
had kept a port of the tap conversion table of its own before. The engine
side stays behind the `RigBackend` seam, so the core tests still run a
mock rig.

- godot-cpp **10.0.1-stable**, built for the Godot **4.7** API
  (`compatibility_minimum = "4.7"`). godot-cpp 10 is versioned apart from
  Godot and selects the engine API with `GODOTCPP_API_VERSION`; the newest
  `4.x` branch of godot-cpp is `4.5`, which cannot target 4.7.
- C++17, CMake 3.22+.

## The seven pieces

| Piece ([architecture](../../docs/architecture.md)) | Class | What it does |
|---|---|---|
| Importer | `BrainProgram`, `RigProgram`, `BrainExecImporter`, `RigExecImporter`, `BrainExecLoader`, `RigExecLoader` | Resources holding the file bytes and their tables; editor importers; run-time loaders for unimported files. The brain importer checks the rig at **import time**: its `rig_program` option names the paired `.rigexec`, whose tables are hashed with `brain_hash_rig_table` and checked with `brain_program_check_rig`; a mismatch fails the import with the C API's message. `BrainProgram.check_rig(rig)` is the same check for scripts. |
| Channel adapter | `BrainCharacter.push_input`, `set_input`, `bind_action`, `bind_axis`, `bind_vector`, `set_source_enabled`, `push_drag` | InputMap actions bound to In channels and sampled once per fixed step; script pushes by name or index. Names resolve through tables built at bind, never per tick. |
| Tick driver | `BrainCharacter` (`_physics_process`) | A fixed-step accumulator at `brain_program_tick_rate`, independent of the physics rate. |
| Pose bridge | `BrainPoseModifier3D` (a `SkeletonModifier3D`) | Copies rigExec's joint poses onto `Skeleton3D` bones, interpolated between the last two steps. |
| Root motion bridge | `BrainCharacter.body_path` | `move_capsule` drives a `CharacterBody3D` with `move_and_slide()`; its position and velocity go back to the `Position` / `Velocity` In channels when the program has them. |
| Event bridge | `brain_event` signal, optional `event_<label>` signals | Every fire, open and close of an Event output, with its payload. |
| World query bridge | `BrainCharacter.sensor_*` | `query_sensor` answered with `PhysicsDirectSpaceState3D` raycasts and sphere overlaps and `NavigationServer3D.map_get_path`; or by a script `sensor_handler`. |

Rollback is `snapshot()` / `restore(bytes)`; debug views are the read-only
`debug_active_states` and `debug_slots` properties (shown in the remote
inspector). The class reference is in `doc_classes/` and is compiled into
debug builds of the extension, so the editor's help shows it.

## Layout

```
plugins/godot/
  CMakeLists.txt         builds the core, the extension, the tests
  build_profile.json     the Godot classes godot-cpp generates bindings for
  addons/usdbrain/       usdbrain.gdextension, plugin.cfg, plugin.gd
  src/core/              engine-independent core: no Godot header
  src/godot/             the Godot classes
  tests/                 unit tests of the core and the asset generator
  test_project/          the headless Godot smoke test
  doc_classes/           class reference XML
  cmake/runGodotTest.cmake
```

`src/core` holds everything that can be tested without the engine: the
fixed-step clock (`fixed_step.h`), the matrix conversion and pose
interpolation (`xform.h`), the program tables (`program_info.h`), the rig
runtime over the rig bridge (`rig_runtime.h`), the action sampling
(`input_bindings.h`) and the character loop (`character_core.h`).

## Building

You need an installed usdBrain package built with brainRig (the root
project with `-DUSDBRAIN_WITH_RIGEXEC=ON`, installed to `<usdbrain-prefix>`;
the extension links its `brain_rig_c_static`),
the rigExec SDK (`<rigexec-prefix>`), CMake, Python 3 (godot-cpp's binding
generator) and git (godot-cpp is fetched at configure time; pass
`-DGODOT_CPP_DIR=<godot-cpp checkout>` to use your own).

### Linux

```sh
cmake -S <usdbrain>/plugins/godot -B <build> -G Ninja \
      -DCMAKE_BUILD_TYPE=Release \
      -DCMAKE_PREFIX_PATH="<usdbrain-prefix>;<rigexec-prefix>"
cmake --build <build> -j
```

The addon is assembled in `<build>/addons/usdbrain` (override with
`-DUSDBRAIN_GODOT_ADDON_DIR=<project>/addons/usdbrain`), or installed with
`cmake --install <build> --prefix <project>` (it goes to
`<project>/addons/usdbrain`). `bin/` holds `libusdbrain.linux.<target>.x86_64.so`
and the two shared rigExec libraries it loads from its own folder
(`librigExecOpCore.so`, `librigExecBuiltins.so`, found through `$ORIGIN`).

The default godot-cpp target is `template_debug`, which the editor and
debug exports load. For release exports configure a second build with
`-DGODOTCPP_TARGET=template_release` and the same addon folder.

### Windows (MSVC)

From a "x64 Native Tools Command Prompt for VS 2022":

```bat
cmake -S <usdbrain>\plugins\godot -B <build> -G "Visual Studio 17 2022" -A x64 ^
      -DCMAKE_PREFIX_PATH="<usdbrain-prefix>;<rigexec-prefix>"
cmake --build <build> --config Release
```

The usdBrain package and the rigExec SDK must be built with the same MSVC
toolset and runtime library as godot-cpp (godot-cpp's CMake sets
`CMAKE_MSVC_RUNTIME_LIBRARY` when it is not cached; set it the same way for
all three). `bin\` receives `libusdbrain.windows.<target>.x86_64.dll` and
the rigExec DLLs beside it.

### Options

| Option | Default | |
|---|---|---|
| `USDBRAIN_GODOT_BUILD_EXTENSION` | ON | the GDExtension (needs godot-cpp) |
| `USDBRAIN_GODOT_BUILD_TESTS` | OFF | the core's unit tests (need `usdBrain::brainCompile` and `brainRig`) |
| `USDBRAIN_GODOT_WITH_EDITOR` | ON | compile the importers in; OFF builds a runtime-only library |
| `USDBRAIN_GODOT_CPP_TAG` | `10.0.1-stable` | the godot-cpp tag fetched |
| `USDBRAIN_GODOT_API_VERSION` | `4.7` | `GODOTCPP_API_VERSION` |
| `USDBRAIN_GODOT_USE_BUILD_PROFILE` | ON | generate only the classes in `build_profile.json` (a much faster godot-cpp build) |
| `GODOT_CPP_DIR` | | a local godot-cpp checkout instead of fetching |
| `GODOT_EXECUTABLE` | | a Godot 4.7+ binary: adds the `godotHeadless` test |

The plugin detects at configure time which later additions its copy of
`brain_c.h` has (`drag_released`, `brain_program_output_clip_length`, ...)
and uses them when present, so it builds against the first C API version
too.

## Installing into a project

1. Copy `addons/usdbrain` (with `bin/`) into the project's `addons/`.
2. Restart the editor: the extension loads from `usdbrain.gdextension`.
3. Enable **usdBrain** in Project Settings > Plugins to get the importers.
   Without it, `.brainexec` and `.rigexec` files still load through the
   run-time loaders, but nothing checks the rig at import.
4. Select the `.brainexec` in the FileSystem dock, set **rig_program** in
   the Import dock to its `.rigexec`, and Reimport. A brain compiled against
   another rig fails here with the reason.

If usdRig's own Godot addon is installed too, it may also import
`.rigexec`; this plugin's importer has a lower priority, so pick
"usdBrain Rig (rigExec)" in the Import dock for the rigs a BrainCharacter
uses. Both addons register rigExec's op registry in the same process
(`librigExecOpCore`): they must come from the same rigExec build.

## Using it

Scene: `CharacterBody3D` > `BrainCharacter` (brain_program, body_path
`..`, skeleton_path to the model's `Skeleton3D`). A `BrainPoseModifier3D`
is added under the skeleton when it has none.

```gdscript
extends CharacterBody3D

@onready var brain: BrainCharacter = $BrainCharacter


func _ready() -> void:
    # Sampled in the fixed step; names resolve once, here.
    brain.bind_vector("move_left", "move_right", "move_forward", "move_back", "Move")
    brain.bind_action("jump", "Jump")      # an Event channel: one fire per press
    brain.brain_event.connect(_on_brain_event)


func _on_brain_event(output_name: StringName, phase: int, payload: Array) -> void:
    if output_name == &"Landed" and phase == BrainProgram.PHASE_FIRE:
        $Dust.restart()


func _on_spotted(enemy: Node3D) -> void:
    # From an AI: a held value on the Ai source, pushed on every step.
    brain.set_input("Target", enemy.global_position, "Ai")
```

Rollback (`snapshot()` sizes itself; the bytes are for this run only, not
save games):

```gdscript
var saved := brain.snapshot()
# ... later, when a late input arrives:
brain.restore(saved)            # resets the rig inputs the rollback left behind
for tick in ticks_to_replay:
    brain.push_input("Move", corrected_moves[tick])
    brain.step()
```

## Behaviour and rules

- **Tick driver.** Physics frames add their delta to a fixed-point
  accumulator (units of 2^-32 of a step, rounding carried so it never
  drifts); each whole step runs once. 250 frames of 1/50 s at 60 Hz are
  300 steps; an hour of 144 Hz frames at 60 Hz is exactly 216 000 steps.
  A spike runs at most `max_steps_per_frame` (8) steps; the excess whole
  steps are dropped (`get_dropped_steps()`), the pending fraction is kept.
- **One step**, in order: held inputs (`set_input`), bound actions, then
  the Position/Velocity write-back are pushed; `brain_tick` (capsule
  velocity recorded, rig inputs written to the reader, events queued,
  sensors answered); the rig evaluates and the taps are fed for the next
  tick; the step's joint poses become the newest pose; queued events are
  emitted; the body moves with `move_and_slide()` scaled so it travels
  `velocity * step` whatever the physics delta; `stepped(tick)` is emitted.
- **Interpolation.** Render frames show the pose at
  `get_interpolation_alpha()` between the previous and the newest step
  (translation and scale lerp, rotation slerps): the accumulator's pending
  time plus Godot's physics interpolation fraction, over the step. The
  shown pose trails the newest step by up to one step.
- **Matrices.** rigExec and the brain write 4x4 matrices row-major in the
  row-vector convention (translation in elements 12-14,
  [docs/tick.md](../../docs/tick.md)); Godot's `Transform3D` is
  column-vector, so the 3x3 block is transposed and row 3 becomes the
  origin. Both are right-handed. `rig_up_axis = Z` turns a Z-up rig Y-up
  with `(x, y, z) -> (x, z, -y)`; `rig_meters_per_unit` scales translations.
  The joint poses are asset-space and are written as the bones' global
  (skeleton-space) poses.
- **Character space** for the capsule is the `BrainCharacter` node's frame;
  Godot's forward is `-Z`. A `Float2` Move is `(x, z)`, so
  `bind_vector(left, right, forward, back, "Move")` gives `z < 0` forward.
- **Sensors** are answered inside the tick and land in the slot on the next
  tick (the runtime handles the delay). Kind: raycast casts along `-Z` for
  the range; proximity and hearing take the colliders within the range;
  sight adds the field of view and a line-of-sight ray; a nav query paths to
  the nearest match with `NavigationServer3D`. Filter tags map to collision
  layers (`sensor_tag_layers`) and node groups (`sensor_tag_groups`). The
  answer follows the sensor's result type: Bool found, Int count, Float
  distance (the range when nothing was found), Float3 the point in the
  character's space. The origin is the sensor's origin rig input as the
  brain last wrote it, else the node's origin.
- **Threads.** Use a `BrainCharacter` from the main thread. Signals fire
  from the step, after `brain_tick` returns; a handler may push inputs.
- **Determinism.** The brain is bit-exact for the same program, seed and
  per-tick inputs. Bind and push by tick, not by frame, for replays; what
  Godot's physics feeds back is as deterministic as Godot's physics.
- **Allocation.** After warm-up the core's step allocates nothing
  (measured with a counting `operator new`); inside the rig bridge,
  rigExec's evaluation and its joint-pose accessor do (a vector and one
  path string per joint per evaluation), and the Godot layer allocates when
  it builds signal arguments. Reading the poses back copies from the
  bridge's storage and allocates nothing.

## Verification

What was run where it was built (Linux x86_64, GCC 13, against an install
of the usdBrain tree with the rig bridge, C API version 2, and the rigExec
SDK 0.2.0, `.rigexec` format 77), after the move to the rig bridge:

- `ctest` in a build with `-DUSDBRAIN_GODOT_BUILD_TESTS=ON` (7 of 7, and 8
  of 8 with `godotHeadless`): the asset generator and six core suites (`fixedStep`, `xform`, `bindings`,
  `character`, `rollbackAndDeterminism`, `rig`): accumulator behaviour at
  several physics and tick rates, non-integer ratios, spikes and bad
  deltas; the matrix convention checked numerically and against the
  brain's own Quatf-to-matrix4d writes; get_vector math and press latching;
  a full headless character with a mock rig and mock engine (states, out
  channels, event windows, capsule, sensors a tick late, taps, rollback
  with pending rig resets); identical snapshots and events under four frame
  choppings; zero allocations in 600 steps after warm-up; and the real
  tutorial rolling-ball rig (pin check, taps, joint poses, Z-up, rollback).
- The extension compiled warning-free (`-Wall -Wextra`) and linked against
  godot-cpp 10.0.1-stable for API 4.7 (`template_debug`).
- `godotHeadless` with the official Godot 4.7.2 Linux binary: imports the
  test project (the mismatched brain's import is refused, the paired one
  passes), then `run_tests.gd` drives InputMap actions over 150 physics
  frames at 60 Hz against a 30 Hz brain and checks 48 conditions: classes,
  resources and tables, the rig check, bindings, ticks, taps, the state
  machine, signals and their phases, root motion and write-back, the
  sensor, the bone pose, debug properties and rollback.

Not run: Windows and macOS builds, `template_release` builds, an editor
session with a display, and exports.
