# Architecture

usdBrain turns an authored brain into a compiled program, and ticks that
program against a rig. This page covers the pipeline, the rule that keeps
OpenUSD out of the runtime, and how the libraries depend on each other.
What one tick does is in [tick.md](tick.md); how a DCC runs a brain on a
live stage and bakes it is in [dcc.md](dcc.md); debugger recordings are in
[trace.md](trace.md).

## The pipeline

```
USD stage                      authored brain prims (schemas: libs/usdBrain)
   |
   |  brainLoader / brainc     scene walk (USD-bound; USDBRAIN_WITH_USD)
   v
BrainDesc                      neutral description: ids, types, labels, seconds
   |
   |  brain::Compile           brainCompile
   v
Program                        ordered, indexed, times in ticks
   |
   |  brain::WriteProgram      brainBinary
   v
.brainexec                     the file an engine ships
   |
   |  brain::ReadProgram       brainBinary (brain_load in C)
   v
Program
   |
   |  brain::Brain::Create     brainRuntime (brain_create in C)
   v
Brain  ---- Tick() ---->  Host  ---->  rig
                           ^             |
                           |  taps       |  rig evaluates
                           +-------------+
```

Stage by stage:

1. **USD stage to `BrainDesc`** (`libs/brainLoader`, driven by
   `tools/brainc`). The scene walk reads the brain prims the schemas of
   `libs/usdBrain` define, resolves every rig target to an index into the
   rig's host inputs or published op outputs, converts nothing else, and
   fills a `BrainDesc` (`libs/brainCompile/desc.h`). No USD type crosses
   into the description. It is the one USD-bound step, built only with
   `USDBRAIN_WITH_USD`; see the READMEs of the three directories. A
   `BrainDesc` can also be built in C++, as the tests of the band do.
2. **`BrainDesc` to `Program`** (`brain::Compile`). The compiler checks
   indices and types, resolves op names through the op registry, sorts the
   logic nodes by dependency, converts authored seconds to ticks
   (round-to-nearest of `seconds * tickRate`), expands `fromAny`
   transitions, and orders each state's transitions by priority. It reports
   every problem as a `Diagnostic` with a stable code. The result is a pure
   function of the description and the op registry.
3. **`Program` to `.brainexec` and back** (`WriteProgram`, `ReadProgram`).
   The bytes are a pure function of the program. The reader validates
   framing, checksum and every cross-reference before it returns; see
   [brainexec-format.md](brainexec-format.md).
4. **`Program` to `Brain`** (`Brain::Create`). The instance binds each op to
   the registry, checks what validation cannot see without it (arity, input
   and output types, op version, evaluation order, and that the program's
   op state words are exactly what its ops use), and starts at the
   program's initial state.
5. **`Brain` to rig, through `Host`**. The runtime never includes a rigExec
   header. Everything outside the brain is the `Host` interface of
   `libs/brainRuntime/runtime.h`: six calls for rig inputs, sensors, events
   and capsule movement. Two adapters implement it:
   - `brain::RigHost` (brainRig) over `rigExec::RigExecHostInputs`, which the
     `.rigexec` reader and a DCC's evaluator adapter both implement;
   - the callback host inside `brain_c`, over an engine's C function
     pointers (`brain_host`); the rig bridge of `brain_rig_c`
     (`brain_rig_make_host`) puts brainRig's `RigHost` behind those
     callbacks for an engine that plays a `.rigexec`.

   A third wraps either: `brain::TraceHost` (brainTrace) forwards every
   call and, while a `TraceRecorder` is attached, logs it into a
   `.braintrace` recording ([trace.md](trace.md)), which `TraceReader`
   seeks, resumes and `VerifyTrace` re-simulates bit for bit (the
   `braintrace` tool, `tools/braintrace`; `brain_trace_c.h` from C).

   Values come back from the rig as taps: `brain::TapReader` (brainRig)
   reads the rig's published op outputs after each evaluation and the caller
   feeds them with `Brain::FeedTap`; an engine does the same through
   `brain_feed_tap`.

One frame of a character driven through brainRig:

```cpp
brain->Tick();                // writes rig inputs through RigHost
reader->Execute(&error);      // the rig evaluates
taps->Visit([&](uint32_t tap, const brain::Value &v) { brain->FeedTap(tap, v); });
```

## The USD boundary

The rule: **brainBinary, brainOps, brainCompile, brainRuntime, brainRobot,
brainRig, brainRigOps, brainTrace and brain_c include no OpenUSD header and
name no OpenUSD type.** OpenUSD stays on the authoring side: the schemas
(`libs/usdBrain`), the scene walk (`libs/brainLoader`), the compiler front
end (`tools/brainc`), and the DCC live binding (`libs/brainScene`,
`tools/brainbake`; [dcc.md](dcc.md)), and the translators to engine
assets (`translators/`, `brainxlate`;
[translators/README.md](../translators/README.md)).
An engine that ships a `.brainexec` links no OpenUSD and no TBB.

Rules that follow from it:

- A `BrainDesc` and a `Program` hold indices, plain values and debug labels.
  A rig target is an index into the rig's tables, never a path.
- The runtime looks nothing up by name during a tick. Names are matched at
  bind time: op names in `Brain::Create`, channel labels in
  `Brain::SetUpstream`, labels in the `brain_program_find_*` calls.
- brainRuntime is free of rigExec as well. The numbers of rigExec's host
  value kinds are repeated in `libs/brainBinary/hostKinds.h`, the one table
  `ValidateProgram`, the compiler and the runtime share
  (`brainCompile/hostKinds.h` forwards to it); brainRig holds a
  `static_assert` per kind against it so the two cannot drift.
- brainRig may include rigExec's USD-free headers and nothing else of usdRig.

### How the build enforces it

Three checks, all registered with ctest; the first also runs in every build.

| Check | What it does | When |
|---|---|---|
| `boundaryNoUsdHeaders` | `cmake/checkNoUsdHeaders.cmake` scans every C and C++ source and header under `libs/brainBinary`, `libs/brainOps`, `libs/brainCompile`, `libs/brainRuntime`, `libs/brainRig`, `libs/brainRigOps`, `libs/brainRobot`, `libs/brainTrace`, `capi`, `tests`, `tools` (without `tools/brainc` and `tools/brainbake`, which are USD-bound) and `cmake/consumerTest`. Outside comments, it refuses an `#include` of `pxr/` in either form (`<pxr/...>`, `"pxr/..."`) and the identifiers `SdfPath`, `TfToken`, `VtValue`, `UsdStage`, `UsdPrim` as whole words. Each hit is reported as `file:line`. | target `boundaryNoUsdHeadersCheck`, part of `ALL` and a dependency of every band library, so the build stops before compiling; ctest; `bin/lint` |
| `boundaryNoUsdLinkage` | `cmake/checkNoUsdLinkage.cmake` inspects the built `brain_c` shared library: `ldd` and `readelf -d` must show no dependency named `libusd_*`, `libpxr*` or `libtbb*`, and `nm -D` no undefined symbol of the `pxr` namespace. | ctest, on Linux. Skipped (not failed) when the `brain_c` target is not in the build, the host is not Linux, or none of the tools is installed |
| `boundaryCheckSelfTest` | `cmake/checkNoUsdHeadersSelfTest.cmake` runs the scanner on scratch directories: planted violations (both include forms, each identifier position, after block comments, beside strings, inside macro continuations) must fail with the right `file:line`, and files with the words only in comments, in longer identifiers or in prose must pass. | ctest; `bin/lint` |

What the scanner does not do: it strips `//` and `/* */` comments and
respects string and character literals, but it does not know raw string
literals, and an identifier inside an ordinary string literal counts as a
violation. It does not preprocess, so a header reached only through another
include is caught by the second check, not the first.

On top of these, no target of the band has an OpenUSD include path: only a
build with `USDBRAIN_WITH_USD` calls `find_package(pxr)`, and only the
USD-bound targets link it, so an include that slipped past the scanner
would fail to compile.

The USD-bound code is outside the scanned directories (`libs/usdBrain`,
`libs/brainLoader`, and `tools/brainc`, which the scan of `tools` leaves
out by name), and the scan list at the top of
`cmake/checkNoUsdHeaders.cmake` stays the definition of the band.
`hardware/ros2_control` is outside the build altogether
([robot.md](robot.md)).

## Library dependency graph

As the `CMakeLists.txt` link lines have it. An arrow points at what a
library needs.

```
brainBinary        (nothing)
brainOps           (nothing linked; includes brainBinary/value.h, header-only)
brainCompile  -->  brainBinary, brainOps            PUBLIC
brainRuntime  -->  brainBinary, brainOps            PUBLIC
brainRig      -->  brainBinary, rigExec::rigExecRuntime   PUBLIC
              -->  rigExec::rigExecBuiltins               PRIVATE
                   (includes brainRuntime/runtime.h for class Host;
                    does not link brainRuntime and never calls Brain)
brainRigOps   -->  rigExec::rigExecOpCore                 PUBLIC
              -->  rigExec::rigExecBuiltins               PRIVATE
                   (the four blend ops as a rigExec op library; no brain
                    library at all)
brainRobot    -->  brainBinary, Threads                   PUBLIC
brain_c       -->  brainRuntime, brainRobot, brainBinary, brainOps    PRIVATE
brain_c_static --> brainRuntime, brainRobot, brainBinary, brainOps    PRIVATE
```

Consequences:

- **brainRuntime does not depend on brainCompile.** An engine that only
  loads and ticks links brainRuntime (or `brain_c`), brainBinary and
  brainOps; the compiler stays in tools.
- **brainRuntime does not depend on brainRig or rigExec.** A host that has
  its own rig (or none) implements `Host` and needs neither.
- **brainRobot depends on neither brainRuntime nor rigExec.** A joint loop
  takes targets as numbers; a robot host may run it with no brain in the
  process. Only its `Program` structures come from brainBinary.
- **brainRigOps depends on no brain library.** It is rigExec code that
  lives here until usdRig takes it
  ([rigexec-additions.md](rigexec-additions.md)); its kernels include
  nothing of rigExec either.
- **brainRig does not depend on brainRuntime at link time.** It implements
  the `Host` interface and hands tap values to a callback; the caller
  connects the two.
- **`brain_c` exports only the `brain_*` symbols.** The shared library
  links the static libraries privately, with hidden visibility, and hands
  the linker its export list outright (the version script `capi/brain_c.map`
  on Linux, an exported-symbol pattern on macOS), since the static
  libraries and the standard library's templates would otherwise leak into
  its export table; the ctest `brainCApiSymbols` holds it. `brain_c` covers brainRuntime and the reading half of brainBinary;
  it does not expose the compiler, and it does not link brainRig: an engine
  talks to its own rig runtime and bridges through the `brain_host`
  callbacks.

All libraries except `brain_c` are static. Every target takes the flags of
`cmake/brainFlags.cmake`: warnings, and `-ffp-contract=off -fno-fast-math`
(`/fp:precise` on MSVC), because the determinism contract is bit for bit and
the compiler may not fuse or reorder float operations.

## Versions that cross the boundary

| Version | Defined in | Read by |
|---|---|---|
| `.brainexec` format | `kBrainFormatVersion`, `libs/brainBinary/program.h` | the root `CMakeLists.txt` (regex), exported as `usdBrain_FORMAT_VERSION`; `brain_format_version()` |
| C API | `BRAIN_C_API_VERSION`, `capi/brain_c.h` | the root `CMakeLists.txt` (regex), exported as `usdBrain_C_API_VERSION`; `brain_api_version()`, and `brain_api_has()` for single additions ([versions](c-api.md#versions)) |
| Rig bridge C API | `BRAIN_RIG_C_API_VERSION`, `capi/brain_rig_c.h` | the same, exported as `usdBrain_RIG_C_API_VERSION`; `brain_rig_api_version()` |
| `.rigexec` format | `RigExecFormatVersion`, rigExec's `rigExecBinary/format.h` | brainRig (`MakeRigPin`, `CheckRigPin`); the root `CMakeLists.txt` reads it from the installed header, exported as `usdBrain_RIGEXEC_FORMAT_VERSION` |
| Op registry ABI | `kRigExecRegistryAbiVersion`, rigExec's `rigExec/api/registry.h` | the same, exported as `usdBrain_RIGEXEC_REGISTRY_ABI_VERSION` |

Configure fails if any of them cannot be read. [compat.md](compat.md) lists
the current values.
