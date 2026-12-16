# usdCharBehaviors

Character behaviors for [usdRig](https://github.com/usdCharacter/usdRig): a
brain authored in USD, compiled to a small program, and ticked at a fixed
rate to decide what a character's control rig should do. The libraries, the
schemas and the CMake package inside are named `usdBrain` and `brain*`, the
working name from the design.

> **Prototype.** APIs, behavior, the schemas and the `.brainexec` format may
> change without notice; [STATUS.md](STATUS.md) has per-library readiness,
> what is tested and what is not.

## What it is

A brain is authored as `Brain*` prims under a `BrainRoot`: intent channels,
logic nodes, state machines, goals, sensors, and bindings to a rig. The
scene walk reads those prims once and `brainc` compiles them to a
`.brainexec` file. At run time the program ticks deterministically: it
samples inputs, runs the logic and the state machines, writes the host
inputs of a [rigExec](https://github.com/usdCharacter/usdRig) rig, and reads
the rig's published values back as taps. The same program runs in the DCC
and, through a C API, in an engine that has no OpenUSD at all. usdBrain
extends usdRig from outside; nothing in usdRig names it.

```text
USD stage      Brain* prims under a BrainRoot      libs/usdBrain (schemas)
   |  brainc, brainLoader                           needs OpenUSD
   v
BrainDesc      ids, types, labels, seconds        ---- no OpenUSD below ----
   |  brainCompile
   v
Program  <-->  .brainexec                           brainBinary
   |  brainRuntime (brain_c for engines)
   v
Brain --Tick()--> Host --> rig inputs --> rigExec evaluates --> taps --> Brain
```

## Status

Built and tested today, on Linux x86-64:

- the USD-free core: `brainBinary`, `brainOps`, `brainCompile`,
  `brainRuntime`, and `brainRig` over the rigExec runtime;
- the C API `brain_c`, shared and static, its rig bridge `brain_rig_c` (one
  library engines link, with rigExec), and an installable CMake package;
- the codeless schema plugin `libs/usdBrain`, its validator and the example
  layers under [examples/](examples);
- the scene walk `brainLoader` and the compiler tool `brainc`.

The engine plugins under [plugins/](plugins) (Godot, Unity, Unreal) are in
progress: their native libraries and engine-independent tests are built in
CI, the Godot extension also runs in a headless Godot, and the Unity and
Unreal engine code has not been compiled by its engine. A ros2_control
controller is written under [hardware/](hardware) but has never been built.
Also prototypes: debugger recordings (`libs/brainTrace`, the `braintrace`
tool, and `brain_trace_c.h` from C); the DCC live binding and bake
(`libs/brainScene`, `tools/brainbake`; [docs/dcc.md](docs/dcc.md)); and
translators that write an engine's own assets from an authored brain
(`translators/`, the `brainxlate` tool): Godot output runs in a headless
Godot, Unity and Unreal output only against models of those engines,
Omniverse output only structurally ([translators/README.md](translators/README.md)).
A debugger UI does not exist. macOS and arm64 are untried.

## Build

Needs CMake 3.26 or newer and a C++17 compiler (GCC 13 and Clang 18 are the
ones tried); Ninja is used when present. `bin/build.sh` configures, builds
and runs the tests; `bin/build.sh --help` lists its arguments.

```sh
bin/lint                                   # textual checks, no build tree
bin/build.sh                               # the USD-free core, in build-norig/
bin/build.sh --rigexec <rigexec-prefix>    # plus brainRig, in build/
bin/build.sh --rigexec <rigexec-prefix> --usd <openusd-prefix>   # plus brainLoader and brainc, in build-usd/
```

`<rigexec-prefix>` is an install of usdRig's USD-free configuration, built
from a usdRig checkout at the commit named below:

```sh
cmake -S usdRig -B usdRig-build -G Ninja -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_INSTALL_PREFIX=<rigexec-prefix> \
    -DRIGEXEC_WITH_USD=OFF -DRIGEXEC_BUILD_TESTS=OFF -DRIGEXEC_BUILD_PYTHON=OFF \
    -DRIGEXEC_BUILD_OVRIG=OFF -DRIGEXEC_WITH_VULKAN=OFF
cmake --build usdRig-build
cmake --install usdRig-build
```

`<openusd-prefix>` is an OpenUSD install, the directory that holds
`pxrConfig.cmake`. The schema tests need no OpenUSD build: they register when
`python3` can import `pxr` (`pip install usd-core jinja2`).

The CMake options behind these are `USDBRAIN_WITH_RIGEXEC` (default `ON`),
`USDBRAIN_WITH_USD` (`OFF`), `USDBRAIN_BUILD_SCHEMAS` (`ON`),
`USDBRAIN_BUILD_TESTS` (`ON`), `USDBRAIN_INSTALL` (`ON`) and
`USDBRAIN_SANITIZE`. `cmake --install <build-dir> --prefix <prefix>` installs
the libraries, the headers, the schema plugin and a CMake package:
`find_package(usdBrain CONFIG)` gives `usdBrain::brain_c`, with rigExec
`usdBrain::brain_rig_c` (installed with rigExec's two shared libraries beside
it), and the static C++ libraries.

## Built against

usdRig commit `590ed15`, the tip of its ovRig PR stack (branch
`ovrig-series-4/05-cpp-scene`, PRs #271 to #281): rigExec 0.2.0, `.rigexec`
format 77, op registry ABI 16. OpenUSD 26.08 for `brainLoader` and `brainc`;
`usd-core` 26.x for the schema tests. A compiled brain is pinned to the rig
it was compiled against and refuses any other ([docs/compat.md](docs/compat.md));
CI builds the same commit (`USDRIG_REF` in
[.github/workflows/ci.yml](.github/workflows/ci.yml)).

## Layout

| Path | Holds | OpenUSD |
|---|---|---|
| `libs/usdBrain` | the schemas (`schema.usda`, generated resources), the validator | none to build; loaded by an OpenUSD runtime |
| `libs/brainLoader` | the scene walk: a stage's brain prims to a `BrainDesc`, rig targets resolved to indices | **bound** |
| `tools/brainc` | the compiler: a stage to `.brainexec` files | **bound** |
| `libs/brainScene`, `tools/brainbake` | the DCC live binding: a brain ticking against the live rig of an open stage, and the bake to a `.rigexec` / `.brainexec` pair ([dcc](docs/dcc.md)) | **bound** |
| `libs/brainCompile` | `BrainDesc` to an ordered `Program`, with diagnostics | free |
| `libs/brainBinary` | `Program`, the `.brainexec` reader, writer and upgrader, the rig pin | free |
| `libs/brainOps` | the op registry and the built-in ops | free |
| `libs/brainRuntime` | the tick, snapshot and restore, recording and replay | free |
| `libs/brainRig` | the adapter over the rigExec runtime: rig host, rig table, tap reader, joint angles | free |
| `libs/brainRigOps` | the four blend ops proposed for rigExec, as a rigExec op library | free |
| `libs/brainRobot` | the robot joint loop: one hardware bridge with its Safety | free |
| `libs/brainTrace`, `tools/braintrace` | debugger recordings (`.braintrace`): record, rewind, resume, verify, diff ([trace](docs/trace.md)) | free |
| `translators`, `brainxlate` | translators to Godot, Unity, Unreal and Omniverse assets, with a conformance corpus ([translators](translators/README.md)) | **bound** |
| `capi` | `brain_c.h`, the rig bridge `brain_rig_c.h`, and the libraries engines link | free |
| `plugins` | Godot, Unity and Unreal plugins over the C API (in progress) | free |
| `hardware` | a ros2_control controller over the joint loop (written, never built) | free |
| `tests`, `examples` | end-to-end tests of the core; example brains as USD layers | free; layers |

A free directory that includes an OpenUSD header fails the build and `bin/lint`.

## Documentation

[Architecture](docs/architecture.md) (the pipeline and the USD boundary) ·
[the tick](docs/tick.md) · [the `.brainexec` format](docs/brainexec-format.md) ·
[ops](docs/ops.md) · [the C API](docs/c-api.md) for engine integrations ·
[recordings](docs/trace.md) ·
[the brain in a DCC](docs/dcc.md) ·
[compatibility with usdRig](docs/compat.md) ·
[the schema reference and validator](libs/usdBrain/README.md) ·
[contributing](CONTRIBUTING.md) and [AGENTS.md](AGENTS.md).

## License

MIT — see [LICENSE](LICENSE). The two `.rigexec` test fixtures under
`libs/brainRig/tests/fixtures` are copied from usdRig (MIT, Copyright (c)
2026 Nick Burkard); [tools/license_manifest.json](tools/license_manifest.json)
records where each came from.
