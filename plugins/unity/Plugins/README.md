# Native binaries

This folder ships no binaries. Build them from `native~/` (see the package
[README](../README.md#building-the-native-library)) and copy the installed files
here, one folder per platform:

| Folder | Files |
|---|---|
| `Windows/x86_64/` | `usdbrain_unity.dll`, `rigExecBuiltins.dll`, `rigExecOpCore.dll` |
| `Linux/x86_64/` | `libusdbrain_unity.so`, `librigExecBuiltins.so`, `librigExecOpCore.so` |
| `macOS/` | `libusdbrain_unity.dylib`, `librigExecBuiltins.dylib`, `librigExecOpCore.dylib` (universal: x86_64 and arm64) |
| `Android/arm64-v8a/` | `libusdbrain_unity.so` and the two rigExec libraries |
| `iOS/` | static libraries linked into the player (`__Internal`); see the README |

In each binary's Plugin Inspector, enable it for its platform and CPU and for
the Editor on the platform you edit on, so that the importers can load it.
Unity writes those settings into the binary's `.meta` file; commit it with
the binary.
