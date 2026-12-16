# Changelog

## Unreleased

- The native library is the usdBrain package's `brain_rig_c` (C API version
  2 and the repository's rig bridge `brain_rig_c.h`), which replaced this
  package's own shim; `BrainLibrary.Name` is `brain_rig_c`.
- `RigProgram.BindTaps` takes the loaded `BrainProgram`;
  `BrainCharacterCore` no longer takes the program's bytes.
- `BrainHost` gained `MoveCapsuleOutput`; bindings for every version 2
  function, `BrainInputEvent`, and the rig bridge's driver and joint-angle
  reader.

## 0.1.0

First version.

- `usdbrain_unity` native library: `brain_c` and `brain_rig_c`, the C shim
  over the rigExec runtime and brainRig, exporting only `brain_*`.
- `UsdBrain.Interop`: P/Invoke bindings for every function of `brain_c.h` and
  `brain_rig_c.h`, `BrainProgram`, `BrainInstance`, `RigProgram`,
  `FixedStepClock`, `RigSpaceConversion` and `BrainCharacterCore`.
- `UsdBrain.Runtime`: `BrainProgramAsset`, `RigProgramAsset`,
  `BrainCharacter`, `BrainPoseJob`, `BrainWorldQueryBridge`,
  `BrainSensorLayerMap` and `BrainInputActionBinding`.
- `UsdBrain.Editor`: the `.brainexec` and `.rigexec` importers and the
  `BrainCharacter` inspector.
- Standalone checks without Unity, and Unity Test Framework tests that have
  not yet been run in Unity.
