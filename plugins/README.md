# Engine plugins

Each directory here is one engine's plugin over the C API: `capi/brain_c.h`
and its rig bridge `capi/brain_rig_c.h`, which all three call to play a
`.rigexec` ([docs/c-api.md](../docs/c-api.md#the-rig-bridge-brain_rig_c)).
Unity and Unreal load the usdBrain package's one shared library,
`brain_rig_c`; Godot links its static twin into the GDExtension. The engine
parts are built with the engine's own tools, not by `bin/build.sh`; their
native libraries and engine-independent tests are built in CI
(`plugins` job), and each plugin's README says what it needs and what has
been verified.

| Directory | Engine |
|---|---|
| `godot/` | Godot 4, as a GDExtension |
| `unity/` | Unity, as a package with a native library |
| `unreal/` | Unreal Engine 5, as a plugin with a prebuilt native library |
