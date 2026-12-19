# brainc

Compiles the brains of a USD stage to `.brainexec` files. It runs the scene
walk (`libs/brainLoader`), then the compiler, then writes the program.
USD-bound; built only under `USDBRAIN_WITH_USD`.

```
brainc <stage> (--rigexec <file.rigexec> | --rig-table <table.json> | --no-rig)
       [--brain </Path/To/BrainRoot>] [-o <out.brainexec> | --out-dir <dir>]
       [--rig-prefix <stagePath>=<rigPath>] [--plugin-path <dir>]
       [--check] [--strict] [--no-warn <code>] [--quiet]
       [--print-desc] [--print-program]
brainc --print-rig-table --rigexec <file.rigexec>
```

## Examples

From the root of a checkout:

```sh
# the spec's worked example, against its stand-in rig table
brainc examples/hero/hero_brain.usda \
    --rig-table examples/hero/hero_rig_table.json -o hero.brainexec

# a mind and a body: two files in tick order, and brains.json
brainc examples/guard/guard.usda \
    --rig-table examples/guard/guard_rig_table.json --out-dir out/guard

# the blended hero: a blend space and a clip in a sync group, an additive
# layer, an inertialized jump, the direct manipulation options
brainc examples/hero/hero_blend.usda \
    --rig-table examples/hero/hero_blend_rig_table.json -o hero_blend.brainexec

# a townsperson for usdRig's biped: errands by the hour, nav sensors, a
# procedural walk; against the biped's stand-in table
brainc examples/town/town_npc.usda \
    --rig-table examples/town/biped_rig_table.json -o town_npc.brainexec

# against real baked rigs
brainc examples/ball/ball_brain.usda \
    --rigexec libs/brainRig/tests/fixtures/tutorial_rolling_ball.rigexec \
    -o ball.brainexec
brainc examples/ball/ball_controller.usda \
    --rigexec libs/brainRig/tests/fixtures/tutorial_rolling_ball.rigexec \
    -o ball_controller.brainexec
brainc examples/ik/ik_brain.usda \
    --rigexec examples/ik/two_bone_ik_taps.rigexec -o ik.brainexec
brainc examples/layers/layers_brain.usda \
    --rigexec examples/layers/anim_layers.rigexec -o layers.brainexec

# the robot, end to end, with its Safety and bridge; look at what the
# walk read and what the compiler made of it
brainc examples/robot/g1_safety.usda \
    --rig-table examples/robot/g1_rig_table.json -o g1.brainexec
brainc examples/robot/g1_safety.usda \
    --rig-table examples/robot/g1_rig_table.json --check --print-desc --print-program

# a .rigexec's tables as a rig table file
brainc --print-rig-table \
    --rigexec libs/brainRig/tests/fixtures/tutorial_rolling_ball.rigexec
```

## The rig

Exactly one of three:

- `--rigexec <file>` resolves rig targets against a baked `.rigexec`, the
  file an engine ships beside the `.brainexec`. The program is pinned to it
  by table hash. Needs a build with rigExec.
- `--rig-table <file>` resolves against a rig table JSON file
  (`libs/brainLoader/README.md`, "Rig table file").
- `--no-rig` compiles brains bound to no rig. A brain that names a rig target
  then fails with `rig-unbound`.

A brain whose `brain:rig` is empty is compiled against no rig whatever the
option.

`--rig-prefix /Guard=/Hero` looks up stage paths under `/Guard` at `/Hero` in
the rig, for a rig baked at another prim path than the stage has it at.

The spec's "bake the rig and compile the brain in one step" needs usdRig's
USD-bound bake library. This version takes an already baked `.rigexec`; the
one-step bake is future work and plugs in through `RigResolver`.

## What is compiled

- With `--brain`, that `BrainRoot` alone. An upstream link to a mind is
  compiled as a flag on the source and the mind is left alone.
- Without it, every `BrainRoot` of the stage, in tick order: a mind before
  the body it feeds. A cycle of upstream links is an error.

## Output

- `-o <file>` names the file, for a single brain.
- Otherwise each brain goes to `<out-dir>/<prim path>.brainexec`, the path
  with every character but ASCII letters and digits as an underscore
  (`/Guard/Mind` is `Guard_Mind.brainexec`), so no file name leaves
  `--out-dir`. Two brains whose file names are equal, ignoring case
  (`/A/B` and `/A_B`, or `/Hero` and `/hero`), fail the run with
  `file-collision` and nothing is written. `--out-dir` defaults to the
  current directory. Every file (and `brains.json`) is written under a
  temporary name (`<file>.brainc-tmp`) and renamed into place once all
  were written: a write that fails partway removes this run's files and
  temporaries, and the run fails with `cannot write <file>; nothing was
  written`.
- Without `--brain` and `-o`, `brains.json` is written beside the files and
  printed:

```json
{
  "brains": [
    {
      "file": "Guard_Mind.brainexec",
      "prim": "/Guard/Mind",
      "tickRate": 60,
      "formatVersion": 1,
      "rigTableHash": "0x07cd179d71bee3ce",
      "rigexecFormatVersion": 77,
      "registryAbiVersion": 16,
      "upstream": []
    },
    {
      "file": "Guard_Brain.brainexec",
      "prim": "/Guard/Brain",
      "upstream": [
        { "source": 1, "sourceLabel": "Ai", "brain": "Guard_Mind.brainexec",
          "prim": "/Guard/Mind",
          "channels": [{ "name": "Move", "from": 0, "to": 0 }] }
      ]
    }
  ]
}
```

  The list is in tick order. `upstream` says which source of the brain is fed
  by which file, and which out channel index of the mind feeds which in
  channel index of the body. An engine calls `SetUpstream` with them.
- Nothing is written when there is an error, or under `--check`.
- The output is deterministic: the same stage gives the same bytes.

`--print-desc` prints the neutral description of each brain, and
`--print-program` each compiled program, as stable text. Both print the
root's manip options, inner rate, joint count, up axis and meters per unit;
a clip drive's inputs, length, rate, param, loop and sync; an inertialize
transition's inertializers; and the inertializer, safety and bridge tables
(each bridge joint with its source, index, parent, axis, rig name and
hardware id).

## Diagnostics and exit status

Diagnostics go to stderr, one per line:

```
/Hero/Brain/PlantFootL:brain:target: error [rig-unbound]: brain:target targets ...
/Hero/Brain:brain:id: warning [id-not-compiled]: not compiled in this version: ...
```

`<prim path>:<property>: <severity> [<code>]: <message>`, with `-` where
there is no property. The codes are listed in `libs/brainLoader/README.md`.

| Exit status | Meaning |
|---|---|
| 0 | compiled |
| 1 | diagnostics with errors, or a file that cannot be read or written |
| 2 | usage |

`--strict` makes warnings errors. `--no-warn <code>` drops warnings of one
code first, so `--strict --no-warn id-not-compiled` is a strict build of a
stage whose prims carry `brain:id`. `--quiet` hides notes.

## The schema plugin

brainc registers the usdBrain schema plugin itself. It looks, in order, in
`--plugin-path`, in `PXR_PLUGINPATH_NAME` (OpenUSD reads it), in
`<prefix>/plugin/usdBrain/resources` beside an installed
`<prefix>/bin/brainc`, and in the checkout it was built from.

## Tests

`ctest -L brainc`: the cases of `tests/braincTest.cmake` (usage, hero, check,
strict, printDesc, manifest, errors, rigexec; the goldens under
`tests/golden` include the blended hero's and the robot's description and
the IK brain's against its real bake) and
`braincValidatorCrossCheck`, which runs the Python validator and brainc over
the examples and the negative layers and fails when brainc misses an error
the validator reports. After a deliberate change to the printed text, rerun a
case with `-DUPDATE_GOLDEN=ON`.
