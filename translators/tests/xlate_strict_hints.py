#!/usr/bin/env python3
"""--strict and the rig limit with authored engine hints, on every target.

corpus/hints.usda without its procedural gait (which no hint can map) has
nothing to drop: every target exports it with --strict. Taking away one
hint (GaitLean's brain:<engine>:rigTarget, or GaitSpeed's
brain:<engine>:bake) makes that target's export drop the binding, so
--strict fails, the report names the rig input and the run path, and
nothing is written.

usage: xlate_strict_hints.py --source-root DIR --brainxlate EXE --work DIR
"""

import argparse
import json
import pathlib
import re
import subprocess
import sys
import tempfile

TARGETS = {"godot": "godot", "unity": "unity", "unreal": "unreal",
           "omniverse": "omni"}
GAIT = re.compile(r'\n        # A procedural gait.*?\n        }\n', re.S)


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    parser.add_argument("--source-root", type=pathlib.Path, required=True)
    parser.add_argument("--brainxlate", required=True)
    parser.add_argument("--work", type=pathlib.Path, required=True)
    args = parser.parse_args()
    corpus = args.source_root.resolve() / "translators/corpus"
    args.work.mkdir(parents=True, exist_ok=True)
    work = pathlib.Path(tempfile.mkdtemp(prefix="strict_hints_", dir=args.work))
    text = (corpus / "hints.usda").read_text(encoding="utf-8")
    base, count = GAIT.subn("\n", text)
    failures = []
    if count != 1:
        print("FAIL: the procedural gait is not in corpus/hints.usda as expected")
        return 1

    def run(stage_text, name, target):
        stage = work / f"{name}.usda"
        stage.write_text(stage_text, encoding="utf-8")
        out = work / f"{name}_{target}"
        result = subprocess.run(
            [args.brainxlate, str(stage), "--target", target, "--brain",
             "/Corpus/Brain", "--rig-table", str(corpus / "corpus_rig_table.json"),
             "--strict", "--report", "json", "-o", str(out)],
            capture_output=True, text=True)
        report = json.loads(result.stdout) if result.stdout.strip() else {}
        written = out.exists() and any(out.rglob("*"))
        return result, report, written

    for target, hints in TARGETS.items():
        result, report, written = run(base, "nogait", target)
        if result.returncode != 0 or report.get("dropped") or report.get("runPath"):
            failures.append(f"{target}: --strict with every target mapped exited "
                            f"{result.returncode}, dropped {report.get('dropped')}, "
                            f"run path {report.get('runPath')}\n{result.stderr}")
        if not written:
            failures.append(f"{target}: --strict wrote nothing for a clean brain")
        for hint, binding, rig_input in (
                ("rigTarget", "GaitLean", "Gait.inputs:lean"),
                ("bake", "GaitSpeed", "Gait.inputs:speed")):
            line = re.compile(r"\n *uniform \w+ brain:%s:%s = [^\n]*" % (hints, hint))
            edited, n = line.subn("", base)
            if n != 1:
                failures.append(f"{target}: brain:{hints}:{hint} is not authored once")
                continue
            result, report, written = run(edited, f"no_{hints}_{hint}", target)
            dropped = [d for d in report.get("dropped", []) if d.get("label") == binding]
            if result.returncode == 0 or not report.get("strictFailed"):
                failures.append(f"{target} without {hint}: --strict exited "
                                f"{result.returncode}")
            if not dropped or rig_input not in dropped[0].get("why", "") or \
                    f"brain:{hints}:{hint}" not in dropped[0].get("why", ""):
                failures.append(f"{target} without {hint}: {binding} is not "
                                f"dropped naming {rig_input} and the hint: {dropped}")
            if not report.get("runPath"):
                failures.append(f"{target} without {hint}: no run path")
            if written:
                failures.append(f"{target} without {hint}: --strict wrote files")
    for failure in failures:
        print("FAIL: " + failure)
    if failures:
        return 1
    print("ok: --strict and the rig limit with authored hints, every target")
    return 0


if __name__ == "__main__":
    sys.exit(main())
