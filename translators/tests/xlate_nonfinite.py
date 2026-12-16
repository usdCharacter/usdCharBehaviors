#!/usr/bin/env python3
"""Non-finite numbers never reach a translator.

A layer value, fade time, blend time, range, event window or locomotion
speed of inf or nan loads (the scene walk reads any double) but the
compiler refuses it ("bad-value"); brainxlate runs the compiler's checks
before translating, so no writer ever sees one (they would emit inf, nan or
null). Each case edits one corpus brain, and every target must refuse it
and write nothing.

usage: xlate_nonfinite.py --source-root DIR --brainxlate EXE --work DIR
"""

import argparse
import pathlib
import subprocess
import sys
import tempfile

# (corpus stage, text, replacement, what the compiler names)
CASES = [
    ("layers.usda", "double brain:value = 0.6", "double brain:value = inf", "value"),
    ("layers.usda", "double brain:value = 0.3", "double brain:value = nan", "value"),
    ("layers.usda", "uniform double brain:fadeTime = 0.05",
     "uniform double brain:fadeTime = nan", "fade time"),
    ("layers.usda", "uniform double brain:blendTime = 0.1",
     "uniform double brain:blendTime = inf", "blend time"),
    ("layers.usda", "uniform double2 brain:range = (0, 0.8)",
     "uniform double2 brain:range = (0, inf)", "range maximum"),
    ("layers.usda", "uniform double2 brain:range = (0, 0.8)",
     "uniform double2 brain:range = (-inf, 0.8)", "range minimum"),
    ("events.usda", "uniform double brain:window = 0.1",
     "uniform double brain:window = inf", "window"),
    ("locomotion.usda", "uniform double brain:maxSpeed = 4",
     "uniform double brain:maxSpeed = inf", "max speed"),
]
TARGETS = ["godot", "unity", "unreal", "omniverse"]


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    parser.add_argument("--source-root", type=pathlib.Path, required=True)
    parser.add_argument("--brainxlate", required=True)
    parser.add_argument("--work", type=pathlib.Path, required=True)
    args = parser.parse_args()
    corpus = args.source_root.resolve() / "translators/corpus"
    args.work.mkdir(parents=True, exist_ok=True)
    work = pathlib.Path(tempfile.mkdtemp(prefix="nonfinite_", dir=args.work))
    failures = []
    for n, (stage, old, new, what) in enumerate(CASES):
        text = (corpus / stage).read_text(encoding="utf-8")
        if text.count(old) < 1:
            failures.append(f"{stage}: {old!r} is not in the corpus brain")
            continue
        # Beside the corpus stage's copy, so nothing relative changes.
        edited = work / f"case{n}_{stage}"
        edited.write_text(text.replace(old, new, 1), encoding="utf-8")
        for target in TARGETS:
            out = work / f"case{n}_{target}"
            result = subprocess.run(
                [args.brainxlate, str(edited), "--target", target,
                 "--brain", "/Corpus/Brain", "--rig-table",
                 str(corpus / "corpus_rig_table.json"), "-o", str(out)],
                capture_output=True, text=True)
            label = f"{new} -> {target}"
            if result.returncode == 0:
                failures.append(f"{label}: translated (exit 0)")
            if "[bad-value]" not in result.stderr or what not in result.stderr:
                failures.append(f"{label}: no bad-value diagnostic naming "
                                f"the {what}:\n{result.stderr}")
            if "did not compile" not in result.stderr:
                failures.append(f"{label}: not refused as a compile failure")
            if out.exists() and any(out.rglob("*")):
                failures.append(f"{label}: files were written")
    # The unedited brains still translate.
    for stage in sorted({c[0] for c in CASES}):
        result = subprocess.run(
            [args.brainxlate, str(corpus / stage), "--target", "godot",
             "--brain", "/Corpus/Brain", "--rig-table",
             str(corpus / "corpus_rig_table.json"), "-o", str(work / ("ok_" + stage))],
            capture_output=True, text=True)
        if result.returncode != 0:
            failures.append(f"{stage} unedited: exit {result.returncode}\n{result.stderr}")
    for failure in failures:
        print("FAIL: " + failure)
    if failures:
        return 1
    print(f"ok: {len(CASES)} non-finite cases refused by every target")
    return 0


if __name__ == "__main__":
    sys.exit(main())
