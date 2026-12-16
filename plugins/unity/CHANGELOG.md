# Changelog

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
