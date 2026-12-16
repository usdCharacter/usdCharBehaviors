#!/usr/bin/env python3
"""Fails when a C header declares a function the C# interop layer does not bind.

    check_bindings.py <brain_c.h> [<brain_rig_c.h>] [--interop <Runtime/Interop dir>]

Every function a header declares (BRAIN_C_CALL name( or BRAIN_C_CALL\\nname() must have
a [DllImport] extern of the same name in the C# sources. C# externs no given header
declares are listed as a warning: they are functions of a newer header than the one
checked, or stale. Exit status 1 on a missing binding, 0 otherwise. Test-only.
"""
import argparse
import os
import re
import sys

HEADER_FUNCTION = re.compile(r"BRAIN_C_CALL\s+\*?\s*(brain_[a-z0-9_]+)\s*\(")
CSHARP_EXTERN = re.compile(
    r"\[DllImport\([^\]]*\)\]\s*(?:public|internal|private)\s+static\s+extern\s+[^\s(]+\s+(brain_[a-z0-9_]+)\s*\(")


def header_functions(path):
    with open(path, encoding="utf-8") as f:
        text = f.read()
    # Callback members of brain_host are function pointers, "(BRAIN_C_CALL *name)":
    # the pattern above needs BRAIN_C_CALL followed by the name, which they are not.
    return set(HEADER_FUNCTION.findall(text))


def csharp_externs(directory):
    found = set()
    for root, _, files in os.walk(directory):
        for name in files:
            if name.endswith(".cs"):
                with open(os.path.join(root, name), encoding="utf-8") as f:
                    found.update(CSHARP_EXTERN.findall(f.read()))
    return found


def main():
    here = os.path.dirname(os.path.abspath(__file__))
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("headers", nargs="+")
    parser.add_argument("--interop", default=os.path.join(here, "..", "..", "Runtime", "Interop"))
    args = parser.parse_args()

    declared = set()
    for header in args.headers:
        functions = header_functions(header)
        if not functions:
            print(f"error: no function found in {header}")
            return 1
        declared |= functions
    bound = csharp_externs(args.interop)

    missing = sorted(declared - bound)
    extra = sorted(bound - declared)
    for name in missing:
        print(f"error: {name} is declared but has no [DllImport] in {args.interop}")
    for name in extra:
        print(f"warning: {name} is bound but no given header declares it")
    print(f"{len(declared)} functions declared, {len(declared & bound)} bound, "
          f"{len(missing)} missing, {len(extra)} bound beyond the headers")
    return 1 if missing else 0


if __name__ == "__main__":
    sys.exit(main())
