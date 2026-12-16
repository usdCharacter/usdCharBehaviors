# Contributing to usdCharBehaviors

usdCharBehaviors (its libraries are named usdBrain) is a prototype under active development; see [STATUS.md](STATUS.md)
for what each library covers. This guide gets a change from a checkout to a
pull request.

## Environment

CMake 3.26 or newer, a C++17 compiler, bash and Python 3; Ninja is used when
present. The USD-free core needs nothing else. `brainRig` needs a rigExec
SDK, `brainLoader` and `brainc` need an OpenUSD install, and the schema tests
need a Python that can import `pxr` (`pip install usd-core jinja2`). The
[README](README.md#build) has the commands for each.

## Making a change

1. Create a branch per change and keep commits atomic: one coherent change
   per commit, with a message that says what it does (see
   [AGENTS.md](AGENTS.md)).
2. Run the textual checks before building and again before committing:
   ```sh
   bin/lint            # every check, a few seconds, no build tree
   bin/lint --list     # what each check holds
   ```
   Every failure prints how to fix it. The rules live in the checkers
   (`tools/check_agent_rules.py`, `tools/check_hidden_locks.py`,
   `tools/check_allocations.py`, `tools/check_licenses.py`,
   `cmake/checkNoUsdHeaders.cmake`), not in
   prose. A deliberate exception is a reviewed change to a checker's known
   sites or allowlist; those lists may only shrink otherwise.
3. Build and test:
   ```sh
   bin/build.sh                               # without rigExec, in build-norig/
   bin/build.sh --rigexec <rigexec-prefix>    # with brainRig, in build/
   ctest --test-dir build -R brainRuntime --output-on-failure   # one area again
   bin/test_install.sh build --rigexec <rigexec-prefix>         # the installed package
   ```
   `bin/build.sh --sanitize address,undefined --build-dir build-asan` is the
   sanitizer run CI does.

## Tests

Every test is a plain executable, a Python script or a CMake script
registered with ctest. Unit tests sit beside their library in
`libs/<library>/tests/` and `capi/tests/`; tests that cross libraries are in
`tests/`; the schema tests are in `libs/usdBrain/tests/`. A new `.cpp` must
be named in the `CMakeLists.txt` beside it, and a new stage under `examples/`
must be named by a test; `bin/lint` checks both.

## Generated files

These are checked in, and a test fails when one is out of date:

| File | Regenerate with |
|---|---|
| the op table of `docs/ops.md` | `cmake --build <build-dir> --target updateOpsDoc` |
| `libs/usdBrain/resources/` and the reference in `libs/usdBrain/README.md` | `libs/usdBrain/generate.sh` after editing `libs/usdBrain/schema.usda` |
| the pinned digests in `tests/brainE2EGolden.cpp` | by hand: the failing test prints the values it computed |

Change a golden digest only for a deliberate change of behavior or of the
`.brainexec` format, and say so in the commit message.

## Pull requests

- One pull request per coherent change; describe what changed and how it was
  verified (the [template](.github/pull_request_template.md) asks for both).
- The `usdBrain` workflow must pass: `bin/lint`, the core on Linux (GCC,
  Clang) and Windows (MSVC), a build against the pinned usdRig commit, and
  the sanitizer runs.
- A change to the `.brainexec` format, the C API or the schemas updates the
  matching page under `docs/` in the same pull request.
- The C API headers (`capi/brain_c.h`, `capi/brain_rig_c.h`) only grow:
  append functions, enumerators and `brain_host` callbacks, never remove or
  change one, and raise `BRAIN_C_API_VERSION` (or `BRAIN_RIG_C_API_VERSION`)
  once per release that adds anything
  ([versions](docs/c-api.md#versions)). `bin/lint` and `docsCApiCurrent`
  check that a new function is documented, exported and called from C99.

## Reporting bugs

Use the [bug report template](.github/ISSUE_TEMPLATE/bug_report.md). Include
the brain (a `.usda`, a `.brainexec` or the C++ description), the rig it was
compiled against, the platform, and what was expected versus observed.

## License

Contributions are under the repository's [MIT license](LICENSE). Source
files carry no license header. A file copied from another project goes into
a third-party family of
[tools/license_manifest.json](tools/license_manifest.json) with its origin,
commit and SHA-256; `bin/lint` fails a file no family claims.
