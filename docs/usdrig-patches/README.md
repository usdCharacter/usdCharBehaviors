# usdRig patches

Changes to usdRig that usdBrain needs and that are not upstream yet, kept
here so a bake can be reproduced. Each is a `git apply`-able diff against
the usdRig commit named; they are derived from usdRig (MIT, Copyright (c)
2026 Nick Burkard) and claimed in `tools/license_manifest.json`.

| Patch | Against | What it does |
|---|---|---|
| `0001-bake-authored-op-outputs.patch` | usdRig `05aec37` (content equal to `590ed15`), `libs/rigExec/internal/bakedOpNodes.cpp` | **Taps in the bake.** A `RigExecRoot` may author `custom string[] rigExec:bake:opOutputs = ["<primPath>.<port>", ...]`; each entry names an output port already bound in the baked op program of a solver, a pose interpolator or a property mover at `<primPath>`, and the bake publishes it under the entry's text in `File.op_graph.outputs`, where `RigExecRuntimeReader::FindOpOutput` / `GetOpOutput` (and so brainRig's `TapReader`) find it. Inert when the attribute is absent: the rolling-ball docs bake is byte-identical with it. The runtime reader needs no change. |

0001 is being upstreamed as usdRig PR #321 (with a test and a spec
section); CI builds that PR's commit, so the patch is only needed for a
usdRig older than it. Delete it once #321 is on usdRig main.

`examples/ik/two_bone_ik_taps.rigexec` was baked with 0001: it publishes the
two-bone IK solver's frames and a scalar mover output, and a brain taps
them. To apply: `git -C <usdRig> apply <this dir>/0001-bake-authored-op-outputs.patch`,
then build usdRig with OpenUSD and bake as its README says.
