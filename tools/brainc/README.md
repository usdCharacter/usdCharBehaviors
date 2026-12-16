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

# against a real baked rig
brainc examples/ball/ball_brain.usda \
    --rigexec libs/brainRig/tests/fixtures/tutorial_rolling_ball.rigexec \
    -o ball.brainexec

# check only, and look at what the walk read
brainc examples/robot/g1_safety.usda \
    --rig-table examples/robot/g1_rig_table.json --check --print-desc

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
  with its separators as underscores (`/Guard/Mind` is `Guard_Mind.brainexec`).
  `--out-dir` defaults to the current directory.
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
`--print-program` each compiled program, as stable text.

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
strict, printDesc, manifest, errors, rigexec) and
`braincValidatorCrossCheck`, which runs the Python validator and brainc over
the examples and the negative layers and fails when brainc misses an error
the validator reports. After a deliberate change to the printed text, rerun a
case with `-DUPDATE_GOLDEN=ON`.
