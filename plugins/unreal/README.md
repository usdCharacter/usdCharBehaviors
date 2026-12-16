# usdBrain for Unreal Engine

An Unreal Engine 5 plugin (UE 5.4 or newer) that runs a compiled usdBrain
program (`.brainexec`) against its rigExec rig (`.rigexec`) on a character:
it imports both as assets, ticks the brain on its fixed deterministic step,
runs the rig, puts the rig's pose on the skeleton, and connects the brain's
channels, capsule movement, events and sensors to Enhanced Input, AI,
Character Movement, gameplay events and engine physics. This is phase 1's
"run" path ([the spec's engine integration](../../docs/architecture.md),
[the C API walkthrough](../../docs/c-api.md), [tick order](../../docs/tick.md)).

**Status: the Unreal-dependent code (everything under `UsdBrain/Source`
except `UsdBrainRuntime/Private/Core`) is written, not compiled.** No Unreal
Engine was available where it was written. The native library and the
engine-independent core are built and tested; see
[What was verified, and where](#what-was-verified-and-where).

## Layout

```
plugins/unreal/
  Native/                       usdbrain_unreal: brain_c + the brain_rig C shim (CMake)
    include/brain_rig.h         the shim's C API
    src/brain_rig.cpp
    tests/                      ctest: shim loop, core, TSan handoff, exports
  UsdBrain/                     the Unreal plugin
    UsdBrain.uplugin
    Source/ThirdParty/UsdBrainNative/   External module over the prebuilt library
    Source/UsdBrainRuntime/     assets, UBrainComponent, FAnimNode_BrainPose, tests
      Private/Core/             engine-independent C++17 (no Unreal include)
    Source/UsdBrainStateTree/   StateTree tasks and condition
    Source/UsdBrainAnimGraph/   UAnimGraphNode_BrainPose (UncookedOnly)
    Source/UsdBrainEditor/      importers, reimport, asset definitions, details
```

Sources use four spaces, not tabs: Epic's coding standard indents with tabs,
but this repository's lint forbids tab characters in source files. Every
other part of Epic's standard (U/A/F/E/I prefixes, PascalCase, `b` for
bools, braces on their own lines) is followed.

## Why the plugin calls C only

The spec places engine plugins "over brain_c", and Unreal makes that the
safe choice: the engine builds with its own allocator, with exceptions and
RTTI off by default, with its own compiler flags (on Linux its own clang and
libc++), while brainRuntime and rigExecRuntime are C++17 libraries that use
the STL and, in rigExec's case, exceptions and a strict exact floating-point
rule (`-ffp-contract=off`, no fast math). Compiling them inside Unreal Build
Tool would put all of that at the mercy of UBT's settings. Instead:

- `Native/` builds **one** shared library, `usdbrain_unreal`, with the
  platform's own toolchain: `brain_c_static` linked whole, plus `brain_rig`,
  a small C shim over rigExecRuntime and brainRig (the brain has a C API,
  the rig runtime does not). Only `brain_*` symbols are exported (a version
  script on Linux, `-exported_symbol` on Mac, a generated `.def` on
  Windows). Nothing C++ crosses it, no exception leaves it.
- rigExec's two shared libraries (`rigExecBuiltins`, `rigExecOpCore`) are
  staged beside it.
- The plugin includes `brain_c.h` and `brain_rig.h` and calls C.

The Unity plugin (`plugins/unity/native/`) carries a similar shim written
at the same time. Its prefix is the same (`brain_rig_`) and this header is
self-contained, so the two should be merged into the repository's `capi/`
as one rig C API.

### The shim's API (`Native/include/brain_rig.h`)

| Function | What it does |
|---|---|
| `brain_rig_api_version`, `brain_rig_rigexec_format`, `brain_rig_registry_abi` | versions of the shim and of the rigExec runtime built in (what a program's rig pin is compared with) |
| `brain_rig_open`, `brain_rig_free` | open a `.rigexec` with the built-in op libraries (first Execute included) |
| `brain_rig_host_input_count/_name/_kind`, `brain_rig_find_host_input`, `brain_rig_op_output_count/_name` | the rig's tables |
| `brain_rig_table_hash`, `brain_rig_check_program` | the hash a program is pinned to; `brain_program_check_rig` against this rig |
| `brain_rig_execute` | run the rig |
| `brain_rig_joint_count/_path/_parent`, `brain_rig_joint_pose_matrices`, `brain_rig_joint_rest_matrices` | joints and their asset-space matrices (16 doubles, row-major, row-vector) |
| `brain_rig_driver_create`, `brain_rig_driver_free` | a brain instance bound to a rig: loads the program, checks the pin, binds taps, creates the instance; the engine's `brain_host` gets sensors, events and capsule moves, the driver owns the rig writes |
| `brain_rig_driver_brain`, `brain_rig_driver_program` | the `brain_instance` and `brain_program` for every other brain_c call |
| `brain_rig_driver_step` | `brain_tick`, rig Execute, taps fed back |
| `brain_rig_driver_evaluate`, `brain_rig_driver_taps_fed` | Execute and feed taps without a tick |
| `brain_rig_driver_apply_pending_resets` | after `brain_restore`: reset on the rig what `brain_pending_rig_resets` lists |
| `brain_rig_driver_last_input` | the value the brain last set on a rig input (sensor origins) |
| `brain_rig_driver_rig_write_failures`, `brain_rig_driver_last_rig_error` | rig writes the reader refused |

## Building the native library

You need a usdBrain install built with `USDBRAIN_WITH_RIGEXEC=ON` and the
USD-free rigExec SDK it was built against, both for the target platform.
Placeholders: `<repo>` is this repository, `<rigexec-sdk>` the rigExec SDK
prefix, `<usdbrain-prefix>` where usdBrain is installed.

### Windows (MSVC, x64) first

From a "x64 Native Tools Command Prompt for VS 2022":

```bat
cmake -S <repo> -B build\core -G "Visual Studio 17 2022" -A x64 ^
      -DUSDBRAIN_WITH_RIGEXEC=ON -DUSDBRAIN_BUILD_TESTS=OFF ^
      -DCMAKE_PREFIX_PATH=<rigexec-sdk>
cmake --build build\core --config Release
cmake --install build\core --config Release --prefix <usdbrain-prefix>

cmake -S <repo>\plugins\unreal\Native -B build\unreal-native -G "Visual Studio 17 2022" -A x64 ^
      -DCMAKE_PREFIX_PATH="<usdbrain-prefix>;<rigexec-sdk>"
cmake --build build\unreal-native --config Release
cmake --install build\unreal-native --config Release --prefix <repo>\plugins\unreal\UsdBrain
```

Build Release (the release CRT, `/MD`, as Unreal's own modules use); the
DLL frees its own strings (`brain_free_string`), so the CRT never matters
across the boundary anyway. The install stages:

```
UsdBrain/Source/ThirdParty/UsdBrainNative/include/brain_c.h, brain_rig.h
UsdBrain/Source/ThirdParty/UsdBrainNative/lib/Win64/usdbrain_unreal.lib
UsdBrain/Binaries/ThirdParty/UsdBrainNative/Win64/usdbrain_unreal.dll
                                                 rigExecBuiltins.dll, rigExecOpCore.dll
```

`UsdBrainNative.Build.cs` links the import library, marks the DLL
delay-loaded and lists the three DLLs as runtime dependencies (packaging
copies them). `FUsdBrainRuntimeModule::StartupModule` loads
`rigExecOpCore.dll`, `rigExecBuiltins.dll`, then `usdbrain_unreal.dll` by
full path, and refuses to run if the library's API versions differ from the
headers the plugin was compiled with.

### Linux and Mac

```sh
cmake -S <repo> -B build/core -DUSDBRAIN_WITH_RIGEXEC=ON -DUSDBRAIN_BUILD_TESTS=OFF \
      -DCMAKE_PREFIX_PATH=<rigexec-sdk> -DCMAKE_BUILD_TYPE=Release
cmake --build build/core -j && cmake --install build/core --prefix <usdbrain-prefix>
cmake -S <repo>/plugins/unreal/Native -B build/unreal-native -DCMAKE_BUILD_TYPE=Release \
      -DCMAKE_PREFIX_PATH="<usdbrain-prefix>;<rigexec-sdk>"
cmake --build build/unreal-native -j
cmake --install build/unreal-native --prefix <repo>/plugins/unreal/UsdBrain
```

This stages `libusdbrain_unreal.so` (or `.dylib`) with an `$ORIGIN`
(`@loader_path`) run path and the two rigExec libraries into
`UsdBrain/Binaries/ThirdParty/UsdBrainNative/<Linux|LinuxArm64|Mac>/`. On
Linux the library uses the system libstdc++ while Unreal uses its own
libc++; only C crosses, so they never meet, but the library needs a glibc
and libstdc++ at least as new as the build machine's (build on the oldest
distribution you ship to).

The Native tests (`-DUSDBRAIN_UNREAL_BUILD_TESTS=ON
-DUSDBRAIN_SOURCE_DIR=<repo>`, then `ctest`) need a usdBrain source tree for
shared test headers and the rig fixture.

## Enabling and packaging the plugin

1. Build and stage the native library (above).
2. Copy or link `plugins/unreal/UsdBrain` into your project's `Plugins/`,
   enable "usdBrain" (it enables EnhancedInput, StateTree and
   GameplayAbilities, which it depends on), and regenerate project files.
3. To build the plugin on its own, as a marketplace-style check:

```bat
"<UE>\Engine\Build\BatchFiles\RunUAT.bat" BuildPlugin ^
    -Plugin="<repo>\plugins\unreal\UsdBrain\UsdBrain.uplugin" ^
    -Package="<out>\UsdBrain" -TargetPlatforms=Win64
```

### First-compile checklist

Because the Unreal code has never been compiled, run through this once:

- [ ] `UsdBrain.Build.cs` files: UBT resolves every module name (Appendix).
- [ ] UHT accepts every `UCLASS`/`USTRUCT`/`UENUM` (watch `FQuat` as a
      `BlueprintReadWrite` member of `FBrainValue`, the StateTree instance
      data's `Output` category, the non-UFUNCTION `PushInput` overloads
      beside UFUNCTIONs).
- [ ] The editor starts and logs `usdBrain: native library loaded`.
- [ ] Import `ball.rigexec`, then `ball.brainexec` (the Native tests write
      them); importing `ball.brainexec` with only `ball_one.rigexec`
      imported fails with "recompile".
- [ ] Automation: set `USDBRAIN_TEST_FIXTURES` to the fixtures directory
      and run `Automation RunTests UsdBrain` (four tests).
- [ ] A character with a `UBrainComponent` and an Animation Blueprint whose
      graph is "Brain Pose" moves; `ShowDebug UsdBrain` shows its states.
- [ ] Package a Development build and check the three native files are in
      the staged `Binaries/ThirdParty/UsdBrainNative/<Platform>/`.

## The seven pieces

| Piece | Class | What it does |
|---|---|---|
| Importer | `UBrainProgramFactory` → `UBrainProgramAsset`; `URigProgramFactory` → `URigProgramAsset` | Import by extension, reimport through `FReimportHandler`. The brain import finds the rig asset whose `TableHash` the program is pinned to (asset registry, destination folder first) and runs `brain_program_check_rig`; a mismatch fails the import with the C API's message. Assets keep the file bytes unchanged (both formats are little-endian by definition, so cooking copies them as they are) and cache the tables for display. `UAssetDefinition_*` and a "Check Against Rig" details button. |
| Channel adapter | `UBrainComponent` | `PushInput(int32 Channel, …)` typed overloads (C++), name-based Blueprint functions resolved once and cached (`FLabelIndex`), held inputs pushed every step (`SetHeldInput`), sources, drags. Enhanced Input: `UBrainInputMapping` + `BindEnhancedInput` (held actions sampled per fixed step with `GetBoundActionValue`, event actions latched on `Started`). AI: `UBrainAIFunctionLibrary` (controller-facing, named source) and the StateTree `Brain Set Input`, `Brain Read Out Channel`, `Brain In State`. |
| Tick driver | `UBrainComponent::TickComponent` + `FFixedStepClock` | Whole fixed steps of 1 / tick rate in `TG_PrePhysics`; at most `MaxStepsPerFrame`, the rest of a backlog dropped. Movement and skeletal meshes are made to tick after it. Step = inputs → `brain_rig_driver_step` (tick, rig, taps) → pose published → events dispatched. |
| Pose bridge | `FAnimNode_BrainPose` / `UAnimGraphNode_BrainPose` | See [Threads](#threads) and [Coordinates](#coordinates). |
| Root motion bridge | `UBrainComponent` (`RootMotionMode`) | `move_capsule` → `RequestDirectMove` (default) or `AddMovementInput`; position/velocity written back as channels. |
| Event bridge | `OnBrainEvent`, `OnBrainGameplayEvent`, `EventTags` | Events are queued inside the tick and broadcast after it (the C API forbids calling back into the brain from a callback); a tagged event can also go to the ability system as a gameplay event. |
| World query bridge | `UBrainComponent::AnswerSensor` (BlueprintNativeEvent), `UBrainSensorMapping` | Raycast: a line trace; Sight: overlap + cone + line of sight; Hearing/Proximity: overlap; NavQuery: a synchronous navmesh path to the nearest find. Answers land in the slot on the next step, by the brain's design. |

Plus rollback (`SaveSnapshot`, `RestoreSnapshot`, `AdvanceFixedSteps`) and
debugging (`ShowDebug UsdBrain`, the anim node's debug data).

### Root motion: why RequestDirectMove

The brain's capsule velocity is already limited by its own max speed and
acceleration, so the movement component should take it as a velocity, not
as an intent: `RequestDirectMove` (with `bRequestedMoveUseAcceleration`
off, `bExactRequestedVelocity`) does that and still lets Character Movement
resolve collisions, steps, slopes and floors. Setting `Velocity` directly
would be overwritten by the movement component's own velocity computation
each frame; `AddMovementInput` reshapes the velocity through the movement
component's acceleration, but it is what client-side prediction replicates,
so `AddInputVector` mode is offered for autonomous proxies in networked
games (requested velocities are not part of Character Movement's saved
moves). The velocity is re-issued every frame until the next step, because
the movement component consumes a requested move per frame. Write-back:
`PositionChannel` gets the actor's world position (metres, the brain's
axes), `VelocityChannel` the actor's velocity in character space, sampled at
the start of each step (so they reflect the last movement update).

## Threads

- One brain instance is used from one thread (C API rule); here everything
  native runs on the **game thread**: steps, callbacks (sensor traces,
  events, capsule moves), snapshots.
- The pose crosses threads through `FPoseHandoff`
  (`Private/Core/BrainCorePoseHandoff.h`), a lock-free single-producer
  single-consumer triple buffer: the step loop publishes the last two step
  poses; `UBrainComponent::CopyPoseForAnimation` (game thread) acquires the
  newest. `FAnimNode_BrainPose::PreUpdate` (game thread, before the
  animation update) copies it into the node; `Update_AnyThread` and
  `Evaluate_AnyThread` (worker threads with parallel animation evaluation)
  read only the node's copy. The engine never runs a node's `PreUpdate`
  concurrently with its own update and evaluation.
- Async physics / substep ticking is **not provided**: the brain's
  callbacks drive Character Movement and run scene queries, which must not
  run off the game thread, and a step on the physics thread would need every
  callback deferred, breaking "answers land next tick" timing. The pose
  handoff is already thread-safe should the step loop move later.

## Coordinates

rigExec's joint matrices are row-major, row-vector (`p' = p · M`,
translation in elements 12–14), in the USD stage's up axis and units. Unreal
is left-handed, Z-up, centimetres, and `FMatrix` is also row-major,
row-vector, so no transpose is involved. A right-handed to left-handed
change needs a reflection `C` (determinant −1); the one Unreal's own USD
importer uses keeps X and keeps up:

| Stage | `C` (Unreal = C · USD) |
|---|---|
| `upAxis = "Y"` | (x, y, z) → (x, z, y) |
| `upAxis = "Z"` | (x, y, z) → (x, −y, z) |

For a matrix with linear block `A` and translation row `t`, the same
transform in Unreal is `A' = C·A·Cᵀ`, `t' = S·(t·Cᵀ)` with `S =
metersPerUnit × 100`; `A'` is a proper rotation again (the two reflections
cancel), so it converts to an `FQuat` with no sign trick, and its rotation
angle flips sign while points move to the mirrored places. This lives in
`Private/Core/BrainCoreBasis.*` and is unit-tested numerically (rotations
about each axis, both up axes, a parent chain, units, round trip, the
handedness of the mapped frame). A `.rigexec` does not record the stage's
up axis or units, so they are properties of `URigProgramAsset` (default
Y-up, metres; note USD's own fallback for a stage without metersPerUnit is
0.01). The brain's own vectors (capsule velocity, sensor answers) are
metres in the rig's axes, relative to the skeletal mesh component (whose
component space is the rig's asset space after conversion; set
`RigToComponent` on the node if your mesh differs).

## Blueprint and C++ usage

Blueprint: add a **Brain** component to a Character, set **Program** (its
**Rig** comes with it), set the Animation Blueprint's AnimGraph to
**Brain Pose → Output Pose**. In the pawn's input setup, call
**Bind Enhanced Input** with the Enhanced Input component and an
**Input Mapping** asset (`Move` held on `IA_Move`, `Jump` as Event on
`IA_Jump`). Bind **On Brain Event** to play sounds or effects.

C++:

```cpp
void AHero::SetupPlayerInputComponent(UInputComponent* PlayerInputComponent)
{
    Super::SetupPlayerInputComponent(PlayerInputComponent);
    Brain->BindEnhancedInput(CastChecked<UEnhancedInputComponent>(PlayerInputComponent));
    Brain->OnBrainEvent.AddDynamic(this, &AHero::HandleBrainEvent);
}

void AHeroAIController::Chase(const FVector2D& Stick)
{
    UBrainAIFunctionLibrary::SetAIInput(this, TEXT("Move"), FBrainValue::MakeFloat2(Stick), TEXT("Ai"));
}

// Index-based, resolved once:
const int32 Move = Brain->FindChannel(TEXT("Move"));
Brain->SetHeldInput(Move, FBrainValue::MakeFloat2(FVector2D(0.0, 1.0)), Brain->FindSource(TEXT("Player")));
Brain->PushInput(Brain->FindChannel(TEXT("Jump")), true);
```

## Rollback

`SaveSnapshot` after a step (`OnStepped`) stores the brain's whole state
(its size varies per tick; the component sizes every call).
`RestoreSnapshot` puts it back and immediately resets on the rig the inputs
the abandoned steps set (`brain_pending_rig_resets`, as
[c-api.md](../../docs/c-api.md) prescribes); it neither evaluates the rig
nor feeds taps, since the snapshot already holds the taps of its step.
Then push each corrected tick's inputs and call `AdvanceFixedSteps(1)` per
tick up to the present. Until the brain is back at the tick it was at,
events are suppressed (`bSuppressCallbacksWhileResimulating`) and the
capsule velocity of the last replayed step is the one applied. In a
rollback netcode loop (GGPO-style): keep a ring of snapshots per confirmed
tick and the per-tick input history; on a late input, restore the snapshot
of the tick before it, replay inputs (sensor answers must replay too: keep
them a function of reproducible world state or record them), and compare
snapshots across peers as a desync check (snapshots are a pure function of
the state). Snapshots are for one run of one build; never save them.

## What was verified, and where

Built and run on Linux x86-64 (GCC, CMake, `-j2`), against usdBrain's last
committed tree and the rigExec SDK, with `ctest` in the Native build:

| Test | What it shows |
|---|---|
| `unrealFixtures` | writes `ball.rigexec` (usdRig's tutorial rolling ball, two op outputs published), `ball_one.rigexec`, `ball.brainexec` (rig bindings, two taps, a tap-guarded machine, an event, a capsule locomotion, a raycast sensor, Out channels) and the repository's example brain |
| `unrealShim` | the full headless loop through the C API only: 30 steps compared **bit for bit** (snapshot and every joint matrix) with the same loop run through the C++ libraries; Root joint follows `tx`; capsule called every tick; sensor answered on its period and landing next tick; event fired with its payload; drag and release; rollback with a drag on a third input, pending resets applied, replay identical to a straight run; rig-pin refusals with the C API's "recompile" message; 90 steps identical at 60, 144, 30 Hz and jittered frames with a 250 ms spike, through `FFixedStepClock`; basis conversion on the real joint matrices |
| `unrealCore` | the core compiled with `-fno-exceptions -fno-rtti -Wall -Wextra -Wshadow -Wconversion -Werror` (also clean under clang 18 with `-Wshadow-all`): clock at several frame rates, spikes and bad input; labels; input latch; sensor answer shaping and the fov cone; quaternion/matrix agreement; basis conversion numerics; local pose composition against a parent chain with an undriven bone |
| `unrealPoseHandoff` | 200 000 frames through the triple buffer under **ThreadSanitizer**: no race, no torn or backwards frame |
| `unrealExports` | the library exports exactly the 96 `brain_*` functions the two headers declare and nothing else |

**Not verified:** every file under `UsdBrain/Source` except `Private/Core`
was written against the UE 5.4–5.6 API from documentation and memory and
has not been compiled, run through UHT, or loaded in the editor; the
Windows `.def` export path and the Mac link options were exercised only as
far as running `cmake/writeDef.cmake` on Linux (it produces the 96
entries); the automation tests have not run. A stub engine was deliberately
not used to "compile" it: it would prove nothing about UHT-generated code.

## Appendix: Unreal APIs assumed

Minimum engine 5.4 overall (the `.uplugin` says 5.4.0). "Least sure" marks
the ones a reviewer with the engine should check first.

| API | Header | Module | Since | Used in |
|---|---|---|---|---|
| `ModuleType.External`, `PublicSystemIncludePaths`, `PublicAdditionalLibraries`, `PublicDelayLoadDLLs`, `RuntimeDependencies`, `PublicRuntimeLibraryPaths`, `PluginDirectory`, `BuildException` | UBT | — | 4.x/5.0 | `UsdBrainNative.Build.cs` |
| `IPluginManager::FindPlugin`, `IPlugin::GetBaseDir` | `Interfaces/IPluginManager.h` | Projects | 4.x | runtime module |
| `FPlatformProcess::GetDllHandle/FreeDllHandle/PushDllDirectory/PopDllDirectory` | `HAL/PlatformProcess.h` | Core | 4.x | runtime module |
| `UDataAsset` | `Engine/DataAsset.h` | Engine | 4.x | assets |
| `UAssetImportData::Update/UpdateFilenameOnly/ExtractFilenames/GetFirstFilename` | `EditorFramework/AssetImportData.h` | Engine | 4.x | assets, factories |
| `AssetRegistrySearchable` property specifier | UHT | — | 4.x | `TableHash`, `RigHash` |
| `UFactory::FactoryCreateBinary`, `Formats`, `GetCurrentFilename`, `ImportPriority` | `Factories/Factory.h` | UnrealEd | 4.x | factories |
| `FReimportHandler` (`CanReimport`, `SetReimportPaths`, `Reimport`, `GetPriority`), `EReimportResult` | `EditorReimportHandler.h` | UnrealEd | 4.x | factories |
| `UImportSubsystem::BroadcastAssetPreImport/PostImport` | `Subsystems/ImportSubsystem.h`, `Editor.h` | UnrealEd | 4.24 | factories |
| `IAssetRegistry::GetAssetsByClass(FTopLevelAssetPath)`, `UClass::GetClassPathName`, `FAssetData::GetTagValue/GetAsset/GetObjectPathString/PackagePath` | `AssetRegistry/IAssetRegistry.h`, `AssetRegistry/AssetData.h` | AssetRegistry | 5.1 | brain factory |
| `UAssetDefinitionDefault`, `FAssetCategoryPath`, `EAssetCategoryPaths::Animation` | `AssetDefinitionDefault.h` | AssetDefinition | 5.2 | asset definitions |
| `IDetailCustomization`, `IDetailLayoutBuilder::EditCategory/GetObjectsBeingCustomized`, `AddCustomRow().WholeRowContent()`, `FPropertyEditorModule::RegisterCustomClassLayout` | `IDetailCustomization.h`, `DetailLayoutBuilder.h`, `DetailCategoryBuilder.h`, `DetailWidgetRow.h`, `PropertyEditorModule.h` | PropertyEditor | 4.x | details |
| `FSlateNotificationManager`, `FNotificationInfo`, `SNotificationItem`, `SButton` | `Framework/Notifications/NotificationManager.h`, `Widgets/Notifications/SNotificationList.h`, `Widgets/Input/SButton.h` | Slate, SlateCore | 4.x | details |
| `UActorComponent::TickComponent/BeginPlay/EndPlay/BeginDestroy`, `PrimaryComponentTick`, `TG_PrePhysics`, `AddTickPrerequisiteComponent`, `RemoveTickPrerequisiteComponent`, `SetComponentTickEnabled` | `Components/ActorComponent.h` | Engine | 4.x | component |
| `AActor::GetComponents` (`TSet`), `FindComponentByClass`, `GetActorEyesViewPoint`, `GetActorForwardVector`, `ActorHasTag`, `GetVelocity` | `GameFramework/Actor.h` | Engine | 5.0 | component, queries |
| `ACharacter::GetMesh/GetCharacterMovement`, `UCharacterMovementComponent::bRequestedMoveUseAcceleration` | `GameFramework/Character.h`, `GameFramework/CharacterMovementComponent.h` | Engine | 4.x | root motion |
| `UNavMovementComponent::RequestDirectMove(const FVector&, bool)`, `UMovementComponent::GetMaxSpeed`, `APawn::AddMovementInput/GetMovementComponent` | `GameFramework/PawnMovementComponent.h`, `GameFramework/Pawn.h` | Engine | 4.x | root motion |
| `TPimplPtr`, `MakePimpl`, `IsValid`, `Reset` (**least sure**: the exact member names) | `Templates/PimplPtr.h` | Core | 4.26 | component state |
| `EAllowShrinking::No` in `TArray::SetNum` | `Containers/Array.h` | Core | 5.4 | pose copy |
| `UE_KINDA_SMALL_NUMBER` | `Math/UnrealMathUtility.h` | Core | 5.1 | root motion |
| `DECLARE_DYNAMIC_MULTICAST_DELEGATE_*`, `BlueprintAssignable`, `BlueprintNativeEvent` with `_Implementation` declared in the class (**least sure**: UHT accepting the explicit `_Implementation` declaration alongside non-UFUNCTION `PushInput` overloads) | UHT | CoreUObject | 4.x | component |
| `FQuat` as a `BlueprintReadWrite` `UPROPERTY` (**least sure**) | `Math/Quat.h` | Core | 5.0 | `FBrainValue` |
| `UEnhancedInputComponent::BindActionValue/GetBoundActionValue/BindAction(…, ETriggerEvent::Started, …)`, `FInputActionInstance::GetSourceAction`, `FInputActionValue::Get<bool/float/FVector2D/FVector>` (**least sure**: `Get<float>` on a 2D action) | `EnhancedInputComponent.h`, `InputAction.h`, `InputActionValue.h` | EnhancedInput | 5.0 | channel adapter |
| `FGameplayTag`, `FGameplayEventData`, `UAbilitySystemBlueprintLibrary::SendGameplayEventToActor` | `GameplayTagContainer.h`, `Abilities/GameplayAbilityTypes.h`, `AbilitySystemBlueprintLibrary.h` | GameplayTags, GameplayAbilities | 4.x | event bridge |
| `UWorld::LineTraceSingleByChannel`, `OverlapMultiByObjectType`, `FCollisionQueryParams(SCENE_QUERY_STAT…)`, `FCollisionObjectQueryParams(TArray<TEnumAsByte<EObjectTypeQuery>>)`, `FCollisionShape::MakeSphere`, `FOverlapResult`, `FHitResult` | `Engine/World.h`, `CollisionQueryParams.h`, `Engine/OverlapResult.h`, `Engine/HitResult.h` | Engine | 5.3 (`OverlapResult.h`) | world queries |
| `UNavigationSystemV1::FindPathToLocationSynchronously`, `UNavigationPath::IsValid/IsPartial/GetPathLength/PathPoints` | `NavigationSystem.h`, `NavigationPath.h` | NavigationSystem | 4.20 | world queries |
| `DrawDebugLine/DrawDebugSphere`, `ENABLE_DRAW_DEBUG` | `DrawDebugHelpers.h` | Engine | 4.x | world queries |
| `FAnimNode_Base` (`Initialize_AnyThread`, `CacheBones_AnyThread`, `Update_AnyThread`, `Evaluate_AnyThread`, `GatherDebugData`, `HasPreUpdate`, `PreUpdate`, `GetEvaluateGraphExposedInputs`), `FPoseLink` (**least sure**: an unlinked `Source` evaluating to the reference pose) | `Animation/AnimNodeBase.h` | Engine | 4.x | pose bridge |
| `FPoseContext::Pose`, `FCompactPose::ForEachBoneIndex/GetParentBoneIndex/GetBoneContainer/GetNumBones`, `FBoneContainer::GetCompactPoseNumBones/MakeMeshPoseIndex/GetReferenceSkeleton/GetSerialNumber`, `FReferenceSkeleton::GetBoneName` | `BonePose.h`, `BoneContainer.h` | Engine | 4.x | pose bridge |
| `UAnimInstance::GetOwningActor`, `FTransform::Blend`, `FMemMark`, `TMemStackAllocator` | `Animation/AnimInstance.h`, `Misc/MemStack.h` | Engine, Core | 4.x | pose bridge |
| `UAnimGraphNode_Base` (`GetNodeTitle`, `GetTooltipText`, `GetNodeTitleColor`, `GetNodeCategory`) | `AnimGraphNode_Base.h` | AnimGraph, BlueprintGraph | 4.x | anim graph node |
| `FStateTreeTaskCommonBase` (`EnterState`, `Tick`, `ExitState` const, `GetInstanceDataType`), `FStateTreeConditionCommonBase::TestCondition`, `FStateTreeExecutionContext::GetInstanceData(*this)`, instance-data categories `Context`/`Parameter`/`Input`/`Output` (**least sure**: `Output` binding and `Context` auto-binding of `AActor`) | `StateTreeTaskBase.h`, `StateTreeConditionBase.h`, `StateTreeExecutionContext.h` | StateTreeModule | 5.2–5.4 | StateTree |
| `AHUD::OnShowDebugInfo`, `GetCurrentDebugTargetActor`, `FDebugDisplayInfo::IsDisplayOn`, `UCanvas::DisplayDebugManager` | `GameFramework/HUD.h`, `DisplayDebugHelpers.h`, `Engine/Canvas.h` | Engine | 4.x | debug |
| `IMPLEMENT_SIMPLE_AUTOMATION_TEST`, `EAutomationTestFlags` (namespaced enum in 5.4, enum class from 5.5: used through a macro), `TestTrue/TestEqual/TestNull/AddWarning` | `Misc/AutomationTest.h` | Core | 4.x | tests |
