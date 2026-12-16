#!/usr/bin/env python3
"""Regenerates the checked-in schema resources of usdBrain from schema.usda.

    python usdBrainGenerate.py              # rewrite ../resources and ../README.md
    python usdBrainGenerate.py --check      # exit 1 if they are out of date
    python usdBrainGenerate.py --out DIR    # write the resources somewhere else

It runs OpenUSD's usdGenSchema (shipped inside the `pxr` Python package of
usd-core, or found on PATH in a full OpenUSD build) into a scratch directory
and then lays the result out as a codeless, resource-only plugin:

    <out>/plugInfo.json           Root ".", ResourcePath ".", Type "resource"
    <out>/generatedSchema.usda
    <out>/usdBrain/schema.usda    the source, where OpenUSD expects a schema
                                  library's schema.usda (other schema
                                  libraries sublayer it as
                                  @usdBrain/schema.usda@, and the validator
                                  reads its relationship annotations)

The output depends on the usdGenSchema version; the checked-in files are
those of OpenUSD 26.11. Needs `pxr` and `jinja2`.
"""

import argparse
import difflib
import os
import shutil
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
LIB_DIR = os.path.dirname(HERE)
SCHEMA = os.path.join(LIB_DIR, "schema.usda")
RESOURCES = os.path.join(LIB_DIR, "resources")
README = os.path.join(LIB_DIR, "README.md")
LIBRARY = "usdBrain"

# plugInfo.json sits in the resources directory itself, next to
# generatedSchema.usda, and the plugin has no library.
PLUG_INFO_SUBSTITUTIONS = {
    "@PLUG_INFO_LIBRARY_PATH@": "",
    "@PLUG_INFO_RESOURCE_PATH@": ".",
    "@PLUG_INFO_ROOT@": ".",
}


def _UsdGenSchemaCommand():
    """The command that runs usdGenSchema with this interpreter's pxr."""
    try:
        import pxr.Usd
    except ImportError:
        sys.exit("usdBrainGenerate: the Python module `pxr` is not importable "
                 "(pip install usd-core jinja2)")
    try:
        import jinja2  # noqa: F401  usdGenSchema needs it
    except ImportError:
        sys.exit("usdBrainGenerate: usdGenSchema needs jinja2 "
                 "(pip install jinja2)")
    inWheel = os.path.join(os.path.dirname(pxr.Usd.__file__), "usdGenSchema.py")
    if os.path.isfile(inWheel):
        return [sys.executable, inWheel]
    onPath = shutil.which("usdGenSchema")
    if onPath:
        return [sys.executable, onPath]
    sys.exit("usdBrainGenerate: usdGenSchema was found neither in the pxr "
             "package nor on PATH")


def Generate(outDir, schema=SCHEMA):
    """Writes the three resource files under outDir."""
    command = _UsdGenSchemaCommand()
    with tempfile.TemporaryDirectory(prefix="usdBrainGen") as scratch:
        # A private copy, so usdGenSchema never sees a stale plugInfo.json
        # beside the schema and its userDoc lookup stays empty.
        work = os.path.join(scratch, "work")
        gen = os.path.join(scratch, "gen")
        os.makedirs(work)
        os.makedirs(gen)
        workSchema = os.path.join(work, "schema.usda")
        shutil.copyfile(schema, workSchema)
        env = dict(os.environ)
        # The generator must not see an already registered usdBrain.
        env.pop("PXR_PLUGINPATH_NAME", None)
        result = subprocess.run(command + ["-q", workSchema, gen],
                                capture_output=True, text=True, env=env)
        if result.returncode != 0:
            sys.stderr.write(result.stdout)
            sys.stderr.write(result.stderr)
            sys.exit("usdBrainGenerate: usdGenSchema failed")
        for name in ("plugInfo.json", "generatedSchema.usda"):
            if not os.path.isfile(os.path.join(gen, name)):
                sys.stderr.write(result.stdout)
                sys.stderr.write(result.stderr)
                sys.exit("usdBrainGenerate: usdGenSchema wrote no " + name)

        with open(os.path.join(gen, "plugInfo.json"), encoding="utf-8") as f:
            plugInfo = f.read()
        for placeholder, value in PLUG_INFO_SUBSTITUTIONS.items():
            if placeholder not in plugInfo:
                sys.exit("usdBrainGenerate: plugInfo.json has no " + placeholder)
            plugInfo = plugInfo.replace(placeholder, value)
        # usdGenSchema leaves trailing blanks after commas.
        plugInfo = "\n".join(line.rstrip() for line in plugInfo.splitlines()) + "\n"

        os.makedirs(os.path.join(outDir, LIBRARY), exist_ok=True)
        with open(os.path.join(outDir, "plugInfo.json"), "w",
                  encoding="utf-8", newline="\n") as f:
            f.write(plugInfo)
        shutil.copyfile(os.path.join(gen, "generatedSchema.usda"),
                        os.path.join(outDir, "generatedSchema.usda"))
        shutil.copyfile(schema, os.path.join(outDir, LIBRARY, "schema.usda"))


GENERATED_FILES = ("plugInfo.json", "generatedSchema.usda",
                   os.path.join(LIBRARY, "schema.usda"))


def _Read(path):
    try:
        with open(path, encoding="utf-8") as f:
            return f.read().splitlines()
    except OSError:
        return None


def Check(resources=RESOURCES, readme=README):
    """Returns the list of problems; empty when everything is current."""
    problems = []
    with tempfile.TemporaryDirectory(prefix="usdBrainCheck") as fresh:
        Generate(fresh)
        for name in GENERATED_FILES:
            want = _Read(os.path.join(fresh, name))
            have = _Read(os.path.join(resources, name))
            if have is None:
                problems.append("%s is missing" % os.path.join(resources, name))
            elif have != want:
                diff = "\n".join(list(difflib.unified_diff(
                    have, want, "checked in: " + name, "regenerated: " + name,
                    lineterm=""))[:40])
                problems.append("%s is out of date:\n%s" % (name, diff))
    import usdBrainSchemaDoc
    have = _Read(readme)
    want = usdBrainSchemaDoc.UpdatedReadme(readme, SCHEMA)
    if have is None:
        problems.append("%s is missing" % readme)
    elif want is None:
        problems.append("%s has no generated-reference markers" % readme)
    elif have != want.splitlines():
        problems.append("the schema reference in README.md is out of date")
    return problems


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--out", default=RESOURCES,
                        help="resources directory to write [%(default)s]")
    parser.add_argument("--check", action="store_true",
                        help="write nothing; fail if the checked-in files "
                             "differ from a fresh generation")
    parser.add_argument("--no-readme", action="store_true",
                        help="leave README.md alone")
    args = parser.parse_args()
    sys.path.insert(0, HERE)
    if args.check:
        problems = Check()
        for problem in problems:
            print("usdBrainGenerate: " + problem, file=sys.stderr)
        if problems:
            print("usdBrainGenerate: run libs/usdBrain/generate.sh",
                  file=sys.stderr)
            return 1
        print("usdBrainGenerate: generated files are current")
        return 0
    Generate(os.path.abspath(args.out))
    print("usdBrainGenerate: wrote %s" % os.path.abspath(args.out))
    if not args.no_readme:
        import usdBrainSchemaDoc
        text = usdBrainSchemaDoc.UpdatedReadme(README, SCHEMA)
        if text is None:
            sys.exit("usdBrainGenerate: README.md has no generated-reference "
                     "markers")
        with open(README, "w", encoding="utf-8", newline="\n") as f:
            f.write(text)
        print("usdBrainGenerate: updated %s" % README)
    return 0


if __name__ == "__main__":
    sys.exit(main())
