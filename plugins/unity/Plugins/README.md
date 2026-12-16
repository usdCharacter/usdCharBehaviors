# Native binaries

This folder ships no binaries. Stage them with `native~/` (see the package
[README](../README.md#building-the-native-library)) and copy the installed files
here, one folder per platform:

| Folder | Files |
|---|---|
| `Windows/x86_64/` | `brain_rig_c.dll`, `rigExecBuiltins.dll`, `rigExecOpCore.dll` |
| `Linux/x86_64/` | `libbrain_rig_c.so`, `librigExecBuiltins.so`, `librigExecOpCore.so` |
| `macOS/` | `libbrain_rig_c.dylib`, `librigExecBuiltins.dylib`, `librigExecOpCore.dylib` (universal: x86_64 and arm64) |
| `Android/arm64-v8a/` | `libbrain_rig_c.so` and the two rigExec libraries |
| `iOS/` | static libraries linked into the player (`__Internal`); see the README |

In each binary's Plugin Inspector, enable it for its platform and CPU and for
the Editor on the platform you edit on, so that the importers can load it.
Unity writes those settings into the binary's `.meta` file; commit it with
the binary.
