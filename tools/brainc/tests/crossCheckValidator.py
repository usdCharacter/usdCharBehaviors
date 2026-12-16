#!/usr/bin/env python3
"""Cross-checks the C++ scene walk (through brainc --check) against the
Python validator, libs/usdBrain/python/usdBrainValidate.py.

On every example layer and every negative layer that
brainLoaderWriteNegativeCases wrote, each error the validator reports must
also be reported by brainc as an error on the same prim and, where both
name one, the same property. The codes may differ; the comparison is by
prim path and property. The walk may report more than the validator: it
knows the op registry and the rig.

Errors of the validator on the optional input profile (BrainInputMap,
BrainInputContext and BrainInputBindingAPI properties) are left out: the
compiler skips those prims by design.

Exit status 0 when brainc covers every validator error, 1 otherwise. The
errors only brainc reports are counted and, with --verbose, listed.
"""

import argparse
import os
import re
import subprocess
import sys

LINE = re.compile(r"^(-|/[^:]*):(.*?): (error|warning|info) \[([^\]]+)\]: (.*)$")
INPUT_PROFILE_TYPES = ("BrainInputMap", "BrainInputContext")


def split_path(path):
    """A validator issue path as (prim path, property or '-')."""
    if not path.startswith("/"):
        return "-", "-"  # a finding about the layer as a whole
    slash = path.rfind("/")
    dot = path.find(".", slash)
    if dot == -1:
        return path, "-"
    return path[:dot], path[dot + 1:]


def run_brainc(brainc, layer, rig):
    """brainc --check on `layer`; returns (status, [(prim, property, code)])
    for its errors."""
    command = [brainc, layer, "--check", "--quiet"] + rig
    done = subprocess.run(command, stdout=subprocess.PIPE,
                          stderr=subprocess.PIPE, universal_newlines=True)
    errors = []
    for line in done.stderr.splitlines():
        match = LINE.match(line)
        if match and match.group(3) == "error":
            errors.append((match.group(1), match.group(2), match.group(4)))
    return done.returncode, errors


def covered(prim, prop, errors):
    for cprim, cprop, _ in errors:
        if cprim != prim:
            continue
        if prop == "-" or cprop == "-" or prop == cprop:
            return True
    return False


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--brainc", required=True)
    parser.add_argument("--validator", required=True,
                        help="directory holding usdBrainValidate.py")
    parser.add_argument("--plugin", required=True,
                        help="directory holding the usdBrain plugInfo.json")
    parser.add_argument("--cases", required=True,
                        help="directory brainLoaderWriteNegativeCases wrote")
    parser.add_argument("--examples", required=True)
    parser.add_argument("--ball-rigexec", default="",
                        help="the .rigexec the ball example compiles against")
    parser.add_argument("--verbose", action="store_true")
    args = parser.parse_args()

    os.environ["PXR_PLUGINPATH_NAME"] = args.plugin
    sys.path.insert(0, args.validator)
    import usdBrainValidate
    from pxr import Usd

    layers = []  # (label, path, rig arguments)
    examples = args.examples
    for name, table in (("hero/hero_brain.usda", "hero/hero_rig_table.json"),
                        ("hero/hero_dcc.usda", "hero/hero_rig_table.json"),
                        ("hero/hero_blend.usda",
                         "hero/hero_blend_rig_table.json"),
                        ("guard/guard.usda", "guard/guard_rig_table.json"),
                        ("robot/g1_safety.usda", "robot/g1_rig_table.json")):
        layers.append((name, os.path.join(examples, name),
                       ["--rig-table", os.path.join(examples, table)]))
    ball = os.path.join(examples, "ball", "ball_brain.usda")
    if os.path.isfile(ball):
        layers.append(("ball/ball_brain.usda", ball,
                       ["--rigexec", args.ball_rigexec] if args.ball_rigexec
                       else ["--no-rig"]))
    # The examples against real bakes, which ship beside them.
    for name, rigexec in (("ik/ik_brain.usda", "ik/two_bone_ik_taps.rigexec"),
                          ("layers/layers_brain.usda",
                           "layers/anim_layers.rigexec")):
        layers.append((name, os.path.join(examples, name),
                       ["--rigexec", os.path.join(examples, rigexec)]
                       if args.ball_rigexec else ["--no-rig"]))
    index = os.path.join(args.cases, "cases.tsv")
    if not os.path.isfile(index):
        print("crossCheckValidator: %s is missing; run "
              "brainLoaderWriteNegativeCases first" % index)
        return 1
    table = os.path.join(args.cases, "rig_table.json")
    expected = {}
    with open(index) as handle:
        for line in handle:
            name, severity, code, path, rig = line.rstrip("\n").split("\t")
            layers.append((name, os.path.join(args.cases, name + ".usda"),
                           ["--rig-table", table] if rig == "rig"
                           else ["--no-rig"]))
            expected[name] = (severity, code, path)

    failures = 0
    only_cpp = 0
    only_cpp_codes = {}
    both_clean = 0
    for label, path, rig in layers:
        issues = usdBrainValidate.ValidateFile(path)
        stage = Usd.Stage.Open(path)
        wanted = []
        for issue in issues:
            if issue.severity != usdBrainValidate.ERROR:
                continue
            prim, prop = split_path(issue.path)
            if prim != "-" and stage:
                usd_prim = stage.GetPrimAtPath(prim)
                if usd_prim and usd_prim.GetTypeName() in INPUT_PROFILE_TYPES:
                    continue
            wanted.append((prim, prop, issue.code, issue.message))
        status, errors = run_brainc(args.brainc, path, rig)
        if status not in (0, 1):
            print("FAIL %s: brainc exited with %d" % (label, status))
            failures += 1
            continue
        if bool(errors) != (status == 1):
            print("FAIL %s: brainc exit status %d with %d errors"
                  % (label, status, len(errors)))
            failures += 1
        for prim, prop, code, message in wanted:
            if prim == "-" or covered(prim, prop, errors):
                continue
            failures += 1
            print("FAIL %s: the validator reports [%s] at %s%s and brainc "
                  "reports no error there\n       validator: %s\n       "
                  "brainc errors: %s" % (
                      label, code, prim, "" if prop == "-" else "." + prop,
                      message,
                      ", ".join("%s:%s [%s]" % e for e in errors) or "none"))
        if not wanted and not errors:
            both_clean += 1
        for cprim, cprop, ccode in errors:
            if not any(w[0] == cprim and (w[1] == "-" or cprop == "-" or
                                          w[1] == cprop) for w in wanted):
                only_cpp += 1
                only_cpp_codes.setdefault(ccode, []).append(label)
                if args.verbose:
                    print("note %s: only brainc reports [%s] at %s:%s"
                          % (label, ccode, cprim, cprop))
        # A negative case that expects an error must fail in brainc.
        if label in expected and expected[label][0] == "error" and status != 1:
            print("FAIL %s: expected an error [%s] and brainc exited with 0"
                  % (label, expected[label][1]))
            failures += 1

    print("crossCheckValidator: %d layers; %d clean in both; %d errors only "
          "brainc reports" % (len(layers), both_clean, only_cpp))
    for code in sorted(only_cpp_codes):
        print("    only brainc: [%s] in %s" % (
            code, ", ".join(sorted(set(only_cpp_codes[code])))))
    if failures:
        print("crossCheckValidator: %d FAILED" % failures)
        return 1
    print("crossCheckValidator: ok")
    return 0


if __name__ == "__main__":
    sys.exit(main())
