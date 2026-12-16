# Engine plugins

Each directory here is one engine's plugin over the C API (`capi/brain_c.h`).
They are built with the engine's own tools, not by `bin/build.sh`, and each
has its own README saying what it needs and what has been verified.

| Directory | Engine |
|---|---|
| `godot/` | Godot 4, as a GDExtension |
| `unity/` | Unity, as a package with a native library |
| `unreal/` | Unreal Engine 5, as a plugin with a prebuilt native library |
