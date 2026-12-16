# usdBrain

> **Work in progress.** `usdBrain` is a placeholder name, and this is a first
> pass: a prototype whose APIs, behavior and file format may change without
> notice. See [STATUS.md](STATUS.md) for per-library readiness.

usdBrain is the brain layer of [usdRig](https://github.com/usdCharacter/usdRig):
a USD-authored system that sits above usdRig's rig engine, rigExec, and
decides on every fixed tick what a character's control rig should do. It
samples inputs, runs logic nodes and state machines, and writes the rig's
host inputs; the rig then evaluates and feeds values back. It ships as its
own repository and extends usdRig from outside: nothing in usdRig names it.

## What is in this first pass

This pass implements the **USD-free core**: everything from a neutral
description of a brain to a ticking instance, with no OpenUSD anywhere in
the build.

| In | What it is |
|---|---|
| `libs/brainBinary` | the compiled `Program`, the `.brainexec` reader, writer and upgrader, program validation, the rig pin |
| `libs/brainOps` | the logic op registry and the 46 built-in ops |
| `libs/brainCompile` | neutral description (`BrainDesc`) to ordered `Program`, with diagnostics |
| `libs/brainRuntime` | the deterministic tick, snapshot and restore, input recording and replay |
| `libs/brainRig` | the adapter over the USD-free rigExec runtime: rig host, rig table and pin, tap reader |
| `capi` (`brain_c`) | the C API over brainRuntime that engine plugins call |

**Not yet**, and not in this repository until a later pass:

- the 20 USD schemas (`libs/usdBrain`);
- `brainLoader` and the `brainc` scene walk that turn a USD stage into a
  `BrainDesc`, so today a brain is described in C++ (see
  [tests/exampleBrain.h](tests/exampleBrain.h));
- the blend ops: clip player, blend space, avar mask, inertialize;
- `brainRobot`: Safety and HardwareBridge;
- the engine plugins (Unreal, Unity, Godot, ros2_control);
- the `brainTrace` debugger;
- the phase 2 translators.

Known limits of what is here are listed in [docs/tick.md](docs/tick.md#known-limitations).
Among them: four authored fields are stored and not yet applied (`turnRate`,
`deterministic`, `space`, `targetKind`), so character-space conversion does
not happen and a binding's value is written to the rig as given; and there
is no op upgrader, so a node must ask for the registered version of its op.

## Build

Requirements: CMake 3.26 or newer and a C++17 compiler (GCC 13, Clang 18 and
MSVC 2022 are what CI builds with). No OpenUSD. Ninja is used when present.

### Without rigExec

Everything except `brainRig`:

```sh
bin/build.sh                      # configure, build, test in build-norig/
```

which is

```sh
cmake -S . -B build-norig -DUSDBRAIN_WITH_RIGEXEC=OFF -DCMAKE_BUILD_TYPE=RelWithDebInfo
cmake --build build-norig
ctest --test-dir build-norig --output-on-failure
```

### With rigExec

`brainRig` builds against an installed rigExec SDK in its USD-free
configuration. Build one from a usdRig checkout at the ref in
[the next section](#the-rigexec-this-is-built-against):

```sh
cmake -S usdRig -B usdRig-build -G Ninja -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_INSTALL_PREFIX=$PWD/rigexec-sdk \
    -DRIGEXEC_WITH_USD=OFF -DRIGEXEC_BUILD_TESTS=OFF -DRIGEXEC_BUILD_PYTHON=OFF \
    -DRIGEXEC_BUILD_OVRIG=OFF -DRIGEXEC_WITH_VULKAN=OFF
cmake --build usdRig-build
cmake --install usdRig-build
```

then

```sh
bin/build.sh --rigexec $PWD/rigexec-sdk      # configure, build, test in build/
```

which configures with `-DUSDBRAIN_WITH_RIGEXEC=ON
-DCMAKE_PREFIX_PATH=<rigexec-sdk>`. `bin/build.sh --help` lists the other
arguments (build directory, build type, sanitizers, the install test).

### CMake options

| Option | Default | Meaning |
|---|---|---|
| `USDBRAIN_WITH_RIGEXEC` | `ON` | build `brainRig`; needs `find_package(rigExec)` to succeed |
| `USDBRAIN_BUILD_TESTS` | `ON` | build the tests and register them with ctest |
| `USDBRAIN_INSTALL` | `ON` | install rules and the `usdBrain` CMake package |
| `USDBRAIN_SANITIZE` | empty | sanitizers for GCC and Clang, e.g. `address,undefined` |
| `USDBRAIN_RIGEXEC_FIXTURE_DIR` | `libs/brainRig/tests/fixtures` | where the brainRig tests find their `.rigexec` files |

### Checks

```sh
bin/lint                                  # textual checks, about a second, no build tree
bin/test_install.sh build --rigexec ...   # install to a scratch prefix, build and run a consumer
```

`bin/lint` prints how to fix each failure. Run it before building and before
committing; CI runs the same script.

Any build type other than `Release` and `MinSizeRel` compiles the
repository's own targets with `_GLIBCXX_ASSERTIONS` on GCC and Clang, so a
bad vector index or an element taken from an empty vector aborts the test
that did it, as MSVC's debug iterators would. The default build type of
`bin/build.sh`, `RelWithDebInfo`, is one of them.

## Use from another project

`cmake --install build --prefix <prefix>` installs the libraries, the public
headers and a CMake package:

```cmake
find_package(usdBrain CONFIG REQUIRED)

# An engine plugin: the C API, as a shared library ...
target_link_libraries(myPlugin PRIVATE usdBrain::brain_c)
# ... or linked in statically.
target_link_libraries(myPlugin PRIVATE usdBrain::brain_c_static)

# A C++ tool: the static libraries.
target_link_libraries(myTool PRIVATE usdBrain::brainCompile usdBrain::brainRuntime)
```

The package sets `usdBrain_FORMAT_VERSION`, `usdBrain_C_API_VERSION`,
`usdBrain_WITH_RIGEXEC` and, when built with rigExec,
`usdBrain_RIGEXEC_VERSION`, `usdBrain_RIGEXEC_FORMAT_VERSION` and
`usdBrain_RIGEXEC_REGISTRY_ABI_VERSION`. A package built with rigExec calls
`find_dependency(rigExec)`, so the rigExec prefix must be on
`CMAKE_PREFIX_PATH` too. [cmake/consumerTest](cmake/consumerTest) is a
complete consumer. The engine side is walked through in
[docs/c-api.md](docs/c-api.md).

## The rigExec this is built against

| | |
|---|---|
| usdRig ref | PR stack `ovrig-series-4`, tip PR #281, branch `ovrig-series-4/16-lint-ci`, commit `05aec37` |
| rigExec project version | 0.2.0 |
| `.rigexec` format | 77 |
| Op registry ABI | 16 |

A compiled brain is pinned to the `.rigexec` format, the registry ABI and the
rig's tables it was compiled against, and refuses to run against any other;
see [docs/compat.md](docs/compat.md). CI builds against the same ref
(`USDRIG_REF` in [.github/workflows/ci.yml](.github/workflows/ci.yml)); it
follows the ovRig PR stack until that lands on usdRig `main`.

## Layout

"USD" says whether the directory may include OpenUSD: the **free** band may
not, and the build fails if it does ([how](docs/architecture.md#the-usd-boundary)).
Rows marked *not yet* are planned names from the design, with no code here.

| Path | Holds | USD | Uses from usdRig | State |
|---|---|---|---|---|
| `libs/brainBinary` | `Program`, `Value`, `.brainexec` read/write/upgrade, `ValidateProgram`, `RigPin`, `HashRigTable`, host kind table | free | nothing (the pin stores rigExec's two version numbers as plain integers; `hostKinds.h` repeats the numbers of `RigExecHostValueKind`) | built |
| `libs/brainOps` | op registry, built-in ops, `RandomUnit` | free | nothing | built |
| `libs/brainCompile` | `BrainDesc`, `Compile`, diagnostics | free | nothing | built |
| `libs/brainRuntime` | `Brain`, `Host`, tick, snapshot, recording | free | nothing; reaches the rig only through `Host` | built |
| `libs/brainRig` | `RigHost`, `MakeRigTable`, `MakeRigPin`, `CheckRigPin`, `TapReader` | free | `rigExec::rigExecRuntime` (`rigExec/api/hostInputs.h`, `rigExec/api/registry.h`, `rigExecRuntime/runtime.h`, `rigExecBinary/format.h`), `rigExec::rigExecBuiltins` (`rigExecStdTypes`, `rigExecRigTypes`) | built, with `USDBRAIN_WITH_RIGEXEC=ON` |
| `capi` | `brain_c.h`, `brain_c` (shared), `brain_c_static` | free | nothing | built |
| `tests` | end-to-end tests of the band | free | nothing | built |
| `tools` | `brainOpsDoc`, which generates the op table of `docs/ops.md` | free | nothing | built |
| `cmake` | build flags, the boundary checks, the package config, the consumer test | n/a | reads rigExec's version constants at configure | built |
| `bin` | `build.sh`, `lint`, `test_install.sh` | n/a | n/a | built |
| `libs/usdBrain` | the 20 USD schemas | bound | OpenUSD; usdRig's schemas for rig targets | not yet |
| `libs/brainLoader`, `brainc` | the scene walk: USD stage to `BrainDesc`, rig targets resolved to indices, the pin stamped | bound | OpenUSD; the rig's host input and op output tables | not yet |
| blend ops | clip player, blend space, avar mask, inertialize | free | avar ops registered from a plugin | not yet |
| `brainRobot` | Safety, HardwareBridge | free | to be decided | not yet |
| engine plugins | Unreal, Unity, Godot, ros2_control, over `brain_c` | free | each engine's rigExec integration | not yet |
| `brainTrace` | debugger | to be decided | to be decided | not yet |
| translators | phase 2 | bound | to be decided | not yet |

## Documentation

- [docs/architecture.md](docs/architecture.md): the pipeline, the USD boundary, the library graph.
- [docs/tick.md](docs/tick.md): one tick in order, every runtime convention, known limitations.
- [docs/brainexec-format.md](docs/brainexec-format.md): the `.brainexec` byte layout, versioning, the rig pin.
- [docs/ops.md](docs/ops.md): the op table (generated) and how to register an op.
- [docs/c-api.md](docs/c-api.md): integrating an engine through `brain_c`.
- [docs/compat.md](docs/compat.md): versions spoken, and what is still needed from usdRig.
- [STATUS.md](STATUS.md): readiness, what is tested, what is not.

Header comments are the reference for each API; where a document and the
source disagree, the source is right and the document needs fixing.

## License

**To be set by the repository owner.** This repository carries no license
file yet. usdRig, the project it extends, uses the MIT License; nothing has
been copied from it into this repository's licensing on anyone's behalf.
