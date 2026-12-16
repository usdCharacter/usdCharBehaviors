# Working in usdCharBehaviors

usdCharBehaviors holds usdBrain, the brain layer of usdRig: a USD-authored
system above the rig engine rigExec that decides, every fixed tick, what a
character's control rig should do. The root README is the build entry point.

Run `bin/lint` before testing and again before committing; it prints how to
fix each failure. Build and test with `bin/build.sh` (add
`--rigexec <prefix>` to build `brainRig` against a rigExec SDK). Keep commits
atomic and report the checks you ran.
