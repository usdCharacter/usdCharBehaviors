# usdBrain for Unity

`com.usdcharacter.usdbrain` runs a usdBrain brain in Unity. A brain is authored
in USD, compiled to a `.brainexec`, and ticked on a fixed deterministic step;
each tick writes the inputs of a usdRig rig (a `.rigexec`, evaluated by the
USD-free rigExec runtime) and reads its results back as taps. No USD ships:
the package is a native library, a C# binding over it, and the Unity
components that connect it to an Animator, a CharacterController, physics,
navigation and the Input System.

Status: 0.1.0, prototype. The engine-independent half was built and tested on
Linux against the real native library; the Unity half has not been compiled
or run in Unity. [What was verified](#what-was-verified) says exactly what ran
where.

## Layout

| Path | Holds |
|---|---|
| `native~/` | CMake that stages the one native library, the usdBrain package's `brain_rig_c` (`brain_c.h`, the brain's C API, and `brain_rig_c.h`, its rig bridge over the rigExec runtime and brainRig), with rigExec's two shared libraries. The `~` keeps Unity from importing it. |
| `Runtime/Interop/` | `UsdBrain.Interop`, no UnityEngine reference: P/Invoke declarations for every function of `brain_c.h` and `brain_rig_c.h`, safe handles, `BrainProgram`, `BrainInstance`, `RigProgram`, the fixed-step clock, the rig-to-engine space conversion and `BrainCharacterCore`, the engine-independent step loop. |
| `Runtime/` | `UsdBrain.Runtime`: the assets, `BrainCharacter`, the pose job, the world query bridge, the sensor layer map, and (with the Input System) `BrainInputActionBinding`. |
| `Editor/` | `UsdBrain.Editor`: the `.brainexec` and `.rigexec` importers and the `BrainCharacter` inspector. |
| `Plugins/` | Where the built binaries go, one folder per platform ([Plugins/README.md](Plugins/README.md)). |
| `Tests/Runtime/`, `Tests/Editor/` | Unity Test Framework tests, for the editor's Test Runner. |
| `Tests/Standalone~/` | The checks that run without Unity: the console test suite over the native library, the binding check, the C and C++ reference runs, and the stub compile. |

## Building the native library

The package loads one library, `brain_rig_c` (`BrainLibrary.Name`), which the
usdBrain build makes: `brain_c` and the rig bridge, with brainRig and
rigExec's static runtime inside, exporting only the `brain_*` functions of
its two headers (checked by the repository's `brainRigCApiSymbols` test).
rigExec's `rigExecBuiltins` and `rigExecOpCore` are shared libraries, so they
ship beside it; the usdBrain install puts them next to it, and the library
finds them in its own directory. `native~/` compiles nothing: it collects
the three files for `Plugins/<platform>/`.

First build and install usdBrain with brainRig, against the same rigExec SDK
(see the repository [README](../../README.md)):

```sh
cmake -S <usdbrain-source> -B build/core -DCMAKE_BUILD_TYPE=Release \
      -DUSDBRAIN_WITH_RIGEXEC=ON -DUSDBRAIN_BUILD_TESTS=OFF \
      -DCMAKE_PREFIX_PATH=<rigexec-prefix> -DCMAKE_INSTALL_PREFIX=<usdbrain-prefix>
cmake --build build/core --config Release
cmake --install build/core --config Release
```

Then the plugin:

```sh
cmake -S "plugins/unity/native~" -B build/unity-native \
      -DCMAKE_PREFIX_PATH="<usdbrain-prefix>;<rigexec-prefix>"
cmake --install build/unity-native --prefix <out>
```

`<out>` then holds `brain_rig_c`, the two rigExec libraries and
`include/brain_c.h`, `include/brain_rig_c.h`. Copy the libraries into
`Plugins/<platform>/`.

- **Linux (x86_64).** As above with GCC or Clang. Built and tested here.
- **Windows (x64, MSVC).** Use a Visual Studio 2022 generator,
  `-G "Visual Studio 17 2022" -A x64`, for the core and the plugin, both
  against a Windows build of the rigExec SDK with the same runtime library
  (`/MD`); the DLL is `brain_rig_c.dll`. Not built here.
- **macOS (universal).** Configure the core, the rigExec SDK and the plugin
  with `-DCMAKE_OSX_ARCHITECTURES="arm64;x86_64"`, or build each architecture
  and join them with `lipo -create`. The library looks for the rigExec
  libraries at `@loader_path`. Unity takes the `.dylib` as is; sign it as your
  distribution requires. Not built here.
- **Android (arm64-v8a).** Use the NDK's CMake toolchain file
  (`-DCMAKE_TOOLCHAIN_FILE=<ndk>/build/cmake/android.toolchain.cmake
  -DANDROID_ABI=arm64-v8a`) for the core, rigExec and the plugin. Not built here.
- **iOS, tvOS, WebGL.** Players link native code statically and P/Invoke
  `__Internal` (`BrainLibrary.Name` switches to it). That needs
  `usdBrain::brain_rig_c_static` and static rigExec libraries; the rigExec
  SDK used here provides `rigExecBuiltins` and `rigExecOpCore` only as
  shared libraries.

## Installing the package

Add it by path or Git URL in the Package Manager, or reference it from
`Packages/manifest.json`:

```json
"com.usdcharacter.usdbrain": "file:<path-to-usdCharBehaviors>/plugins/unity"
```

Put the binaries in `Plugins/` and set each one's platforms in the Plugin
Inspector, including the Editor, because the importers load the library. A
package fetched by Git URL is read-only in Unity and needs the binaries and
their `.meta` files committed; use a local (`file:`) or embedded copy while
you build them. To run the package's tests, list it under `testables` in the
manifest.

Optional packages: `com.unity.inputsystem` 1.1 or later enables
`BrainInputActionBinding` (define `USDBRAIN_INPUT_SYSTEM`), and
`com.unity.burst` 1.6 or later marks the pose job `[BurstCompile]` (define
`USDBRAIN_BURST`). The package compiles without either.

## The seven pieces

| Piece | Component | What it does |
|---|---|---|
| Importer | `BrainExecImporter`, `RigExecImporter` (ScriptedImporter) | `.brainexec` → `BrainProgramAsset` (bytes and tables for inspectors); `.rigexec` → `RigProgramAsset` (bytes, host inputs, op outputs, joints, table hash). The brain is checked at import time against its paired rig (the importer's *Paired Rig*, or the `.rigexec` of the same name beside it) with `brain_program_check_rig`; a mismatch fails the import with the library's message. The rig's up axis and `metersPerUnit` are import settings, because a `.rigexec` does not record them. |
| Channel adapter | `BrainCharacter.PushInput` / `TriggerInput` / `ReleaseInput`, `BrainInputActionBinding` | Labels resolve to indices once (`ResolveChannel`, `ResolveSource`). A pushed value is held and pushed before every tick until replaced; an event is pushed before the next tick only. AI scripts push with their own source index. `BrainInputActionBinding` maps `InputActionReference`s to channels. |
| Tick driver | `BrainCharacter.FixedUpdate` → `BrainCharacterCore.Advance` → `FixedStepClock` | Whole ticks of the program's period from `Time.fixedDeltaTime`, which need not equal it: a 60 Hz brain under a 50 Hz physics step runs one or two ticks per step and carries the remainder. At most *Max Steps Per Fixed Update* ticks run per step; the rest is dropped and counted. Each tick: held inputs, `brain_tick`, rig evaluation, tap feed, pose conversion, then events and root motion. |
| Pose bridge | `BrainPoseJob` (IAnimationJob) in a PlayableGraph on the Animator, via `BrainPoseBridge` | rigExec's asset-space joint matrices become engine-space local transforms on the main thread after each tick; the job writes them through `TransformStreamHandle`s, blending the last two ticks on render frames. Without an Animator, `LateUpdate` sets the bones directly. Bones are found under *Skeleton Root* by the last element of each joint path. |
| Root motion bridge | `BrainCharacter` with a `CharacterController` | `move_capsule` velocities (character space, m/s) are summed over the tick and handed to `CharacterController.Move`. The resolved position and the controller's velocity can be pushed back as Float3 channels in the rig's axes. |
| Event bridge | `BrainCharacter.EventRaised` (C# event) and *Event Bindings* (UnityEvents by output name) | Events are queued during the tick and dispatched after it, with their phase (fire, or the open and close of a window) and payload. |
| World query bridge | `BrainWorldQueryBridge`, `BrainSensorLayerMap` | Answers `query_sensor` inside the tick with `Physics.Raycast`, `Physics.OverlapSphereNonAlloc`, `Physics.Linecast` and `NavMesh.CalculatePath`, by sensor kind, range and field of view; filter tags pick layers through the map. The result shapes per kind are in the class's documentation. Nothing allocates. |

Rollback: `BrainCharacter.SaveSnapshot(ref NativeArray<byte>)` and
`RestoreSnapshot` wrap `brain_snapshot` and `brain_restore`; the restore
hands the rig the resets `brain_pending_rig_resets` lists, as
[docs/c-api.md](../../docs/c-api.md#rollback-with-brain_snapshot-and-brain_restore)
prescribes. `Resimulate(ticks)` replays with events and capsule motion
suppressed. The inspector shows the tick, each machine's active state and
every slot while playing.

## Space conversion

rigExec matrices are row-major with row vectors (`p' = p M`), translation in
elements 12–14, in the rig's right-handed asset space and units. Unity is
left-handed, Y-up, metres, with column vectors. `RigSpaceConversion` is the
signed permutation `C` (the rig's up axis turned onto +Y, then one engine axis
negated; Z by default) and the scale `s = metersPerUnit`:

    point       p_unity = s C p
    direction   v_unity = C v              (velocities are already m/s)
    transform   L_unity = C L C^T,   T_unity = s C T

`det C = -1`, so a rotation by `a` about rig axis `k` becomes a rotation by
`-a` about Unity axis `C k`: with Y up and the Z mirror, `-a` about X, `-a`
about Y and `+a` about Z. Locals are `parent^-1 * joint` in Unity space;
shear is dropped. The standalone suite checks all of this numerically
against `System.Numerics`.

## Minimal usage

```csharp
using UnityEngine;
using UsdBrain.Unity;

public sealed class PatrolAi : MonoBehaviour
{
    [SerializeField] BrainCharacter character = null;
    int _move, _ai, _attack;

    void Start()
    {
        _move = character.ResolveChannel("Move");
        _ai = character.ResolveSource("Ai");
        _attack = character.ResolveChannel("Attack");
        character.EventRaised += e => Debug.Log($"{e.Label} {e.Phase}");
    }

    void Update()
    {
        character.PushInput(_move, new Vector2(0f, 1f), _ai);
        if (Input.GetKeyDown(KeyCode.Space))
            character.TriggerInput(_attack, _ai);
    }
}
```

`BrainCharacter` needs a `BrainProgramAsset` and, for a rigged brain, a
`RigProgramAsset`; add an Animator for the job path, a CharacterController for
root motion and a `BrainWorldQueryBridge` for sensors. Without Unity,
`BrainCharacterCore` runs the same loop from any host.

## IL2CPP and AOT

- Every P/Invoke signature is blittable (pointers, integers, `IntPtr`,
  explicit-layout structs), so no marshalling stub is generated.
- Callbacks are static methods carrying `[MonoPInvokeCallback]` (the package
  declares its own attribute class of that name; IL2CPP matches it by name),
  passed as function pointers made once from static delegates. The instance
  is reached through a weak `GCHandle` in `ctx`.
- A managed exception never crosses into native code: each callback catches,
  answers "no answer" or drops its output, and `BrainInstance.Tick` throws
  `BrainCallbackException` after the tick has finished. The instance is not
  marked failed.
- `BrainLibrary.Name` is `__Internal` on iOS, tvOS and WebGL players.

## Threading and determinism

- Everything runs on the main thread: `FixedUpdate` ticks, callbacks arrive
  inside the tick, and the job only reads arrays filled before it runs. One
  `BrainInstance` and its `RigProgram` belong to one thread at a time; a
  program is shared freely.
- Inputs are sampled at the tick boundary. Push from `Update` or a script;
  the value reaches the brain at the next tick.
- Two runs with the same program, seed, per-tick inputs, tap values and sensor
  answers are bit-identical (the standalone suite compares the C# run with C
  and C++ runs byte for byte). Sensor answers come from Unity physics, so for
  rollback or lockstep keep the world reproducible or record the answers.
- Floating point in the brain is the native library's; nothing in C# feeds
  back into the brain except pushed values.
- After warm-up a tick allocates no managed memory (checked over 1000 ticks).

## Unity API levels

| Feature | Needs |
|---|---|
| Package as a whole, `ReadOnlySpan`, C# 9 | Unity 2022.3 LTS or Unity 6 (.NET Standard 2.1) |
| `ScriptedImporter` in `UnityEditor.AssetImporters`, `AssetImportContext.LogImportError` | 2020.2 or later |
| Animation C# Jobs (`IAnimationJob`, `AnimationScriptPlayable`, `BindStreamTransform`) | 2019.1 or later |
| Generic `UnityEvent<T>` serialization | 2020.1 or later |
| `NativeArray`, `NativeArrayUnsafeUtility` | 2018.1 or later |
| `Physics.*NonAlloc`, `NavMesh.CalculatePath`, `CharacterController.Move` | long-standing; `com.unity.modules.physics` and `com.unity.modules.ai` |
| `InputAction.IsPressed`, `WasPerformedThisFrame` | Input System 1.1 or later |
| `[BurstCompile]` on the pose job | Burst 1.6 or later (optional) |

## brain_rig_c

The rig bridge is the repository's `capi/brain_rig_c.h`
([docs/c-api.md](../../docs/c-api.md#the-rig-bridge-brain_rig_c)), written
once for the Unity, Unreal and Godot plugins; this package's own shim, which
it was designed from, is gone. `RigProgram` wraps it: open a rig (evaluated
once at its defaults), its host inputs, op outputs and joints, the program
check, `brain_rig_make_host` (the rig callbacks write into the rig in native
code, the others forward to the managed host, `drag_released` and
`move_capsule_output` included), evaluation, joint matrices as float or
double, taps bound from a loaded `BrainProgram` and fed with brainRig's
`TapReader`, and the pending rig resets after a restore. `BrainRigC` binds
every function, the driver and the joint-angle reader included.

## What was verified

Run on Linux x86_64 (GCC 13, .NET 8 SDK from apt, no NuGet access) with
`Tests/Standalone~/run.sh`:

- The native library is the usdBrain package's `brain_rig_c`, staged from
  an install (its warnings, exports and C API are the repository's tests).
- The C reference run (through `brain_c` and `brain_rig_c`) and the C++
  reference run (through brainRuntime and brainRig directly) of a 60-tick
  script on the repository's tutorial rolling-ball rig are byte-identical:
  snapshots, joint matrices and every callback with its payload.
- `UsdBrain.Interop`, compiled as is for .NET Standard 2.1 and C# 9 with
  nullable checks and warnings as errors, and a console test suite against
  the library: struct layouts against the C compiler's `sizeof`/`offsetof`;
  every P/Invoke called (an IL walk from the tests fails on any binding never
  reached, and `check_bindings.py` fails on a header function without a
  binding: 177 functions of `brain_c.h` and `brain_rig_c.h`, all bound); the C# run byte-identical to the C reference; callback phases and
  payloads; rollback with resimulation bit for bit; callback exceptions kept
  out of native code; zero managed allocation over 1000 ticks; the space
  conversion against `System.Numerics`; the fixed-step clock; and C API
  version 2 (the new lookups, `move_capsule_output`, slot metadata, the
  snapshot bound, recording replayed into a second instance, the driver).
  28 tests, all passing.
- The Unity-dependent assemblies, compiled against hand-written stubs of the
  Unity API surface they use (`Tests/Standalone~/UnityStubs`), with and
  without the Input System and Burst defines. This checks syntax, types and
  nullability against the stubs' signatures, not against Unity.

Not verified: anything inside Unity. The Unity Test Framework tests in
`Tests/Runtime` and `Tests/Editor` have not been run; they find the
standalone suite's fixtures through `USDBRAIN_UNITY_FIXTURES`. Windows,
macOS, Android and iOS builds were not made.
