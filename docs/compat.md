# Compatibility with usdRig

usdBrain is a sidecar of [usdRig](https://github.com/usdCharacter/usdRig): it
builds against an installed rigExec SDK and extends it from outside. This
page records which versions it speaks, the row it adds to usdRig's
[compatibility matrix](https://github.com/usdCharacter/usdRig/blob/main/docs/compat-matrix.md),
what it still needs from usdRig, and feedback found while building against
the SDK.

It documents current behavior, not a stability promise: every library here
is a prototype ([STATUS.md](../STATUS.md)).

## What usdBrain speaks

| Contract | Value | Defined in | Enforced by |
|---|---|---|---|
| `.brainexec` format (writer and reader) | **1** | `kBrainFormatVersion`, `libs/brainBinary/program.h` | `ReadProgram` refuses a newer file and upgrades an older one it has an upgrader for (none exist yet); see [brainexec-format.md](brainexec-format.md) |
| brain_c C API | **1** | `BRAIN_C_API_VERSION`, `capi/brain_c.h` | `brain_api_version()`; the caller compares |
| `.rigexec` format it pins brains to | **77** | rigExec's `RigExecFormatVersion` (`rigExecBinary/format.h`), compiled into brainRig | `CheckRigPin` refuses a brain pinned to another |
| rigExec op registry ABI it pins brains to | **16** | rigExec's `kRigExecRegistryAbiVersion` (`rigExec/api/registry.h`), compiled into brainRig | `CheckRigPin` refuses a brain pinned to another |
| rigExec package | **0.2.0** | `find_package(rigExec)` | CMake |
| usdRig ref | PR stack `ovrig-series-4`, tip PR #281, branch `ovrig-series-4/16-lint-ci`, commit `05aec37` | `USDRIG_REF` in `.github/workflows/ci.yml` | CI builds that ref |

The installed CMake package reports the same numbers:
`usdBrain_FORMAT_VERSION`, `usdBrain_C_API_VERSION`,
`usdBrain_RIGEXEC_VERSION`, `usdBrain_RIGEXEC_FORMAT_VERSION`,
`usdBrain_RIGEXEC_REGISTRY_ABI_VERSION`. The rigExec values are read at
configure time from the SDK being built against, so they are whatever that
SDK is; the table above is the SDK this pass was developed and tested on.

Rules:

- brainRig is rebuilt against the SDK of the rigExec it runs with. It
  follows rigExec's reader rule: only the one `.rigexec` version.
- A `.brainexec` compiled against a rig is valid for exactly that rig's
  host input and published op output tables, that `.rigexec` format and
  that registry ABI. After a rebake that changes the tables, or a usdRig
  bump of either version, **recompile the brain**. There is no upgrade path
  across a rig change, by design: the indices would be wrong.
- brainBinary, brainOps, brainCompile, brainRuntime and brain_c contain no
  rigExec code. They only carry the two version numbers and the table hash
  as integers, so they build and run without usdRig.

## The sidecar row

The row usdBrain adds to usdRig's "Sidecar compatibility" table:

| Repository | What it consumes | Pin today | `.rigexec` it reads | Plugin API |
|---|---|---|---|---|
| usdBrain | the installed USD-free rigExec SDK (`find_package(rigExec)`): `rigExec::rigExecRuntime` and `rigExec::rigExecBuiltins`, through `rigExec/api/hostInputs.h`, `rigExec/api/registry.h`, `rigExecRuntime/runtime.h`, `rigExecBinary/format.h`, `rigExecStdTypes/stdTypes.h` and `rigExecRigTypes/rigTypes.h`. Only `libs/brainRig` uses them; the rest of usdBrain builds without usdRig. | usdRig `ovrig-series-4/16-lint-ci` (`05aec37`), set as `USDRIG_REF` in its CI | 77, through `RigExecRuntimeReader`; it does not parse the file itself. A compiled brain is also pinned to the rig's host input and op output tables | op registry ABI 16, stamped into each compiled brain and checked at bind; no op plugin of its own yet |

And for usdRig's bump checklist: after a `.rigexec` format or registry ABI
bump, rebuild usdBrain against the new SDK, update the table above and
`USDRIG_REF`, refresh the `.rigexec` fixtures under
`libs/brainRig/tests/fixtures` (copies of usdRig's `tests/fixtures/minimal.rigexec`
and `docs/examples/tutorial_rolling_ball.rigexec`), and recompile shipped
brains.

## Still needed from usdRig

Three items from the design, with their state after this pass.

| # | Need | State | Detail |
|---|---|---|---|
| 1 | A stability promise for the headers usdBrain builds on: `taps.h`, `hostInputs.h`, `inputWriter.h`, `registry.h`, `rigExecRuntime/runtime.h` | **open** | usdRig marks every layer prototype or beta and promises nothing for these headers. brainRig compiles against `hostInputs.h`, `registry.h` and `rigExecRuntime/runtime.h` as they are at the pinned ref, and the pin (format 77, ABI 16) is the only guard: a change that keeps both numbers but alters a signature or a layout breaks brainRig at compile time at best. `taps.h` and `inputWriter.h` are not used by this pass. |
| 2 | Taps in the bake: a way for a bake to publish chosen op outputs by name, so a brain can tap them | **open** | No bake publishes op outputs. The shipped fixtures publish none; the brainRig tests publish outputs of op nodes the file already runs by editing the `.rigexec` in memory before opening it (`libs/brainRig/tests/testRigDrive.cpp`). `TapReader` and the rig pin work against whatever a file publishes, so nothing in usdBrain changes when the bake learns to do it, but until then no real asset has taps. |
| 3 | Avar ops from a plugin: registering the blend ops' avar outputs as rigExec ops from outside usdRig | **not reached** | The blend ops (clip player, blend space, avar mask, inertialize) are not in this pass, so the question was not exercised. |

## Feedback for the usdRig stack

Found while building brainRig against the SDK at `05aec37`. None blocks
usdBrain today.

1. **`rigExecConfig.cmake` expands `@PACKAGE_INIT@` three times.** The
   template's comment mentions the placeholder twice in prose, and
   `configure_package_config_file` substitutes it there as well: the
   installed file carries the whole init block (the prefix computation and
   the `set_and_check` / `check_required_components` macros) three times,
   twice in the middle of a comment sentence. It works, since the block is
   idempotent, but the comment is unreadable and the macros are defined
   three times. Spell the placeholder differently in the comment.
2. **Only the Release configuration is exported.** The SDK installs
   `rigExecTargets-release.cmake` alone. A single-configuration consumer in
   another configuration still links (CMake falls back to the one imported
   configuration), which is how usdBrain's `RelWithDebInfo` build works. A
   multi-configuration or MSVC Debug consumer gets Release libraries, with
   the runtime-library mismatch that implies. Either document Release as
   the only supported configuration or install more than one.
3. **`RigExecRuntimeOpOutput::value` before the first `Execute`.**
   `rigExecRuntime/runtime.h` says the pointer is null before the first
   `Execute` and after one that failed. The reader returns non-null pointers
   to default-constructed values before the first `Execute`
   (`testRigDrive.cpp` records it). `TapReader` skips a null value as the
   header says, so today it feeds default values if asked before the first
   `Execute`. Make the code match the comment, or the comment the code.
4. **`GetOpOutput` copies the name on every call.** `RigExecRuntimeOpOutput`
   holds a `std::string name`, so reading one output's value per frame
   copies (and may allocate) its name. A per-frame reader wants the value
   and type without the name: an overload, or a `const std::string &` /
   `string_view`.
5. **The C++ layout of op output types is not documented in `runtime.h`.**
   `value` is a `const void *` to "registered type `type`". What that
   points at for each standard and rig type (`std:Vec3f`, `std:Mat4d`,
   `rig:PointFrame`, the array types) has to be read out of
   `rigExecStdTypes` and `rigExecRigTypes`. A table in `runtime.h`, or a
   typed accessor, would make a consumer independent of those internals.
   brainRig's reading of them is the table in `libs/brainRig/rigBinding.h`.
