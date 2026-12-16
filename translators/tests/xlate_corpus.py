#!/usr/bin/env python3
"""Runs one corpus brain through one translator and checks the result.

usage: xlate_corpus.py --source-root DIR --brainxlate EXE --reftrace EXE
                       --work DIR --entry NAME --target TARGET
                       [--godot EXE] [--update-goldens]

Checks, in order (translators/README.md, "Tests"):

1. determinism: two exports into fresh directories are byte-identical, and
   a re-export onto the first updates it in place: the same bytes, and the
   report names nothing added, renamed or removed;
2. the report against the golden in translators/corpus/expected/<entry>.json
   (the dropped and lossy entries, whether the run path is required);
3. --strict fails exactly when something is dropped;
4. the target's structural validation: Godot loads every resource in a
   real headless Godot (runner.gd), Unity's YAML and JSON are parsed and
   every fileID resolved (unity_model.py), Unreal's JSON is validated
   against its schema (unreal_model.py), Omniverse's layer is read back
   by the C++ round-trip test instead;
5. conformance, for a corpus entry with a recorded input: the input runs
   through brainRuntime (brainxlateRefTrace) and through the translated
   version (Godot: in the engine; Unity and Unreal: an independent model
   of the engine's documented semantics, labelled as such), one sample per
   tick, and the leaf state of every tick (so the tick of every
   transition), the layer weights (within 1e-5), the events and the
   capsule velocity must match.

Exit status 0 when everything checked passed, 1 on a failure, 77 when the
check needs a tool that is not there (Godot).
"""
import argparse
import filecmp
import json
import os
import pathlib
import shutil
import subprocess
import sys
import tempfile

HERE = pathlib.Path(__file__).resolve().parent
# The models are imported from the source tree; write no __pycache__ there.
sys.dont_write_bytecode = True
sys.path.insert(0, str(HERE))

LAYER_TOLERANCE = 1e-5
VELOCITY_TOLERANCE = 1e-5
SKIP = 77


def run(cmd, **kwargs):
    return subprocess.run([str(c) for c in cmd], capture_output=True, text=True,
                          **kwargs)


def same_tree(a, b):
    """The relative paths that differ between two directories."""
    diffs = []
    a, b = pathlib.Path(a), pathlib.Path(b)
    names = sorted({p.relative_to(a).as_posix() for p in a.rglob("*") if p.is_file()} |
                   {p.relative_to(b).as_posix() for p in b.rglob("*") if p.is_file()})
    for name in names:
        pa, pb = a / name, b / name
        if not pa.is_file() or not pb.is_file() or not filecmp.cmp(pa, pb, shallow=False):
            diffs.append(name)
    return diffs


def summarize(report):
    def key(entry, with_what):
        item = [entry["kind"], entry["label"]]
        if with_what:
            item.append(entry["what"])
        return item
    return {
        "dropped": sorted(key(e, False) for e in report["dropped"]),
        "lossy": sorted(key(e, True) for e in report["lossy"]),
        "runPath": report["runPath"],
        "unverified": len(report["unverified"]),
    }


def compare_traces(ref, got, label):
    """Differences between brainRuntime's trace and an engine's, as text."""
    problems = []
    a, b = ref["ticks"], got["ticks"]
    if len(a) != len(b):
        problems.append(f"{label}: {len(b)} ticks, brainRuntime ran {len(a)}")
    for x, y in zip(a, b):
        t = x["t"]
        if x["state"] != y["state"]:
            problems.append(f"tick {t}: state {y['state']!r}, brainRuntime {x['state']!r}")
        for name, weight in x["layers"].items():
            other = y["layers"].get(name)
            if other is None or abs(weight - other) > LAYER_TOLERANCE:
                problems.append(f"tick {t}: layer {name} {other}, brainRuntime {weight}")
        if [list(e) for e in x["events"]] != [list(e) for e in y["events"]]:
            problems.append(f"tick {t}: events {y['events']}, brainRuntime {x['events']}")
        if y.get("velocity") is not None and any(
                abs(p - q) > VELOCITY_TOLERANCE for p, q in zip(x["velocity"], y["velocity"])):
            problems.append(f"tick {t}: velocity {y['velocity']}, brainRuntime {x['velocity']}")
    return problems


def godot_trace(args, out_dir, input_path, work):
    """Loads the translation in headless Godot and returns its trace."""
    project = pathlib.Path(tempfile.mkdtemp(prefix="godot_", dir=work))
    shutil.copytree(args.source_root / "translators/godot/test_project", project,
                    dirs_exist_ok=True)
    shutil.copytree(out_dir, project / "gen", dirs_exist_ok=True)
    fragments = sorted((project / "gen").rglob("*_project_input.godot"))
    with open(project / "project.godot", "a", encoding="utf-8") as settings:
        for fragment in fragments:
            text = fragment.read_text(encoding="utf-8")
            settings.write(text[text.index("\n[input]\n"):])
    scenes = sorted(p for p in (project / "gen").rglob("*.tscn"))
    if len(scenes) != 1:
        return None, [f"expected one scene, found {len(scenes)}"]
    scene = "res://" + scenes[0].relative_to(project).as_posix()
    trace_path = project / "trace.json"
    result = run([args.godot, "--headless", "--path", project, "--script",
                  "res://runner.gd", "--", scene, input_path, trace_path],
                 timeout=600)
    errors = [line for line in (result.stdout + result.stderr).splitlines()
              if "SCRIPT ERROR" in line or line.startswith("ERROR")
              or line.startswith("runner:")]
    if not trace_path.is_file():
        return None, errors or [f"godot exited {result.returncode} without a trace"]
    trace = json.loads(trace_path.read_text(encoding="utf-8"))
    return trace, errors + list(trace.get("errors", []))


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    parser.add_argument("--source-root", type=pathlib.Path, required=True)
    parser.add_argument("--brainxlate", required=True)
    parser.add_argument("--reftrace", required=True)
    parser.add_argument("--work", type=pathlib.Path, required=True)
    parser.add_argument("--entry", required=True)
    parser.add_argument("--target", required=True)
    parser.add_argument("--godot")
    parser.add_argument("--update-goldens", action="store_true")
    args = parser.parse_args()
    args.source_root = args.source_root.resolve()
    args.work = args.work.resolve()

    corpus = json.loads((args.source_root / "translators/corpus/corpus.json")
                        .read_text(encoding="utf-8"))
    entry = next((e for e in corpus["entries"] if e["name"] == args.entry), None)
    if entry is None:
        print(f"no corpus entry {args.entry}")
        return 1
    args.work.mkdir(parents=True, exist_ok=True)
    work = pathlib.Path(tempfile.mkdtemp(prefix=f"{args.entry}_{args.target}_",
                                         dir=args.work))
    root = args.source_root
    stage = root / entry["stage"]
    base = [args.brainxlate, stage, "--target", args.target, "--report", "json"]
    if entry.get("brain"):
        base += ["--brain", entry["brain"]]
    if entry.get("rigTable"):
        base += ["--rig-table", root / entry["rigTable"]]
    if entry.get("rigexec"):
        base += ["--rigexec", root / entry["rigexec"]]
    failures = []

    # 1. Determinism and re-export in place.
    out1, out2 = work / "out1", work / "out2"
    first = run(base + ["-o", out1])
    if first.returncode != 0:
        print(first.stdout + first.stderr)
        print(f"FAIL: brainxlate exited {first.returncode}")
        return 1
    report = json.loads(first.stdout)
    second = run(base + ["-o", out2])
    if second.returncode != 0 or same_tree(out1, out2):
        failures.append(f"two exports differ: {same_tree(out1, out2)}")
    if second.stdout != first.stdout:
        failures.append("two reports differ")
    snapshot = work / "snapshot"
    shutil.copytree(out1, snapshot)
    again = run(base + ["-o", out1])
    if again.returncode != 0 or same_tree(out1, snapshot):
        failures.append(f"a re-export changed files: {same_tree(out1, snapshot)}")
    else:
        changes = json.loads(again.stdout)["changes"]
        moved = [c for c in changes if c["change"] != "updated"]
        if moved:
            failures.append(f"a re-export of the same brain reports changes: {moved}")

    # 1b. Authored values that must reach the report or the emitted files
    # (the entry's "expect", per target): the engine hints, end to end.
    expected_texts = entry.get("expect", {}).get(args.target, [])
    if expected_texts:
        seen = [t.get("what", "") for t in report["translated"]]
        for path in sorted(out1.rglob("*")):
            if path.is_file():
                # An asset path hint names the file written.
                seen.append(path.relative_to(out1).as_posix())
                seen.append(path.read_text(encoding="utf-8", errors="replace"))
        seen.append(json.dumps(report))
        for text in expected_texts:
            if not any(text in s for s in seen):
                failures.append(f"{text!r} is in neither the report nor the "
                                "emitted files")

    # 2. The report against the golden.
    golden_path = root / "translators/corpus/expected" / f"{args.entry}.json"
    goldens = json.loads(golden_path.read_text(encoding="utf-8")) if golden_path.is_file() else {}
    summary = summarize(report)
    if args.update_goldens:
        goldens[args.target] = summary
        golden_path.parent.mkdir(parents=True, exist_ok=True)
        golden_path.write_text(json.dumps(goldens, indent=2, sort_keys=True) + "\n",
                               encoding="utf-8")
    elif goldens.get(args.target) != summary:
        expected = goldens.get(args.target)
        failures.append("the report differs from the golden "
                        f"{golden_path.relative_to(root)} [{args.target}]:\n"
                        f"  expected {json.dumps(expected, sort_keys=True)}\n"
                        f"  got      {json.dumps(summary, sort_keys=True)}\n"
                        "  (rerun with --update-goldens after checking the change)")

    # 3. Strict.
    strict = run(base + ["-o", work / "strict", "--strict"])
    if (strict.returncode != 0) != bool(report["dropped"]):
        failures.append(f"--strict exited {strict.returncode} with "
                        f"{len(report['dropped'])} drop(s)")

    # 4 and 5. Structural validation and conformance.
    input_path = root / entry["input"] if entry.get("input") else None
    ref = None
    if input_path is not None and args.target in ("godot", "unity", "unreal"):
        ref_path = work / "reference.json"
        ref_stage = root / entry.get("runStage", entry["stage"])
        result = run([args.reftrace, ref_stage, entry["brain"] or "-",
                      root / entry["rigTable"] if entry.get("rigTable") else "-",
                      input_path, ref_path])
        if result.returncode != 0:
            failures.append("brainRuntime reference run failed: " + result.stderr.strip())
        else:
            ref = json.loads(ref_path.read_text(encoding="utf-8"))
    skipped = False
    if args.target == "godot":
        if not args.godot or not os.path.exists(args.godot):
            print("SKIP: no Godot executable (configure with -DUSDBRAIN_GODOT=<godot>)")
            skipped = True
        else:
            trace, errors = godot_trace(args, out1, input_path or
                                        HERE / "empty_input.json", work)
            failures += [f"godot: {e}" for e in errors]
            if ref is not None and trace is not None:
                failures += compare_traces(ref, trace, "godot")
    elif args.target == "unity":
        import unity_model
        model = unity_model.UnityModel(out1)
        failures += [f"unity structure: {e}" for e in model.errors]
        if ref is not None and not model.errors:
            failures += compare_traces(ref, model.run(input_path), "unity model")
    elif args.target == "unreal":
        import unreal_model
        model = unreal_model.UnrealModel(out1, root / "translators/unreal/usdbrain_import.schema.json")
        failures += [f"unreal structure: {e}" for e in model.errors]
        if ref is not None and not model.errors:
            failures += compare_traces(ref, model.run(input_path), "unreal model")

    for failure in failures[:40]:
        print("FAIL: " + failure)
    if len(failures) > 40:
        print(f"... and {len(failures) - 40} more")
    if failures:
        return 1
    if skipped:
        return SKIP
    print(f"ok: {args.entry} -> {args.target}"
          + (" (conformance matched)" if ref is not None else ""))
    return 0


if __name__ == "__main__":
    sys.exit(main())
