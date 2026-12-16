---
name: Bug report
about: Report a problem with the compiler, the tick, the C API, the schemas or a build
title: "[Bug] "
labels: bug
---

## What happened

A clear description of the observed behavior.

## How to reproduce

- Brain used (attach the `.usda`, the `.brainexec`, or the C++ description; or name an example under `examples/`):
- Rig used, if any (the `.rigexec`, and the usdRig commit it was built from):
- Commands run:
- Platform (OS, architecture, compiler) and build configuration (`bin/build.sh` arguments or CMake options):

## Expected vs. observed

What the brain should have written to the rig (or the compiler should have reported) versus what it did.

## Diagnostics

Compiler diagnostics, `ctest --output-on-failure` output, or the output of `bin/lint`, if any.
