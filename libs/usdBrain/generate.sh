#!/bin/sh
# Regenerates the checked-in schema resources (resources/plugInfo.json,
# resources/generatedSchema.usda, resources/usdBrain/schema.usda) and the
# schema reference in README.md from schema.usda.
#
#   libs/usdBrain/generate.sh            rewrite them
#   libs/usdBrain/generate.sh --check    fail if they are out of date
#
# Needs a Python with OpenUSD's `pxr` and jinja2:
#   pip install usd-core jinja2
# Set PYTHON to choose the interpreter.
set -eu
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
exec "${PYTHON:-python3}" "$here/python/usdBrainGenerate.py" "$@"
