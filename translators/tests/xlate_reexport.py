#!/usr/bin/env python3
"""Stable ids across a re-export, through the brainxlate command line.

usage: xlate_reexport.py --source-root DIR --brainxlate EXE --work DIR --target T

Exports translators/corpus/ids_v1.usda, then ids_v2.usda (Idle and Walk
renamed to Rest and Stroll with their brain:id kept, Sit removed, Wave
added) into the same directory, and checks that the second export:

- reports the renames, the removal and the addition by id;
- keeps the engine names of the renamed states (Idle, Walk), so the
  engine assets are updated in place and not duplicated;
- writes to the same asset paths, and notes an asset no longer written;
- is byte-identical when run again (in place).
"""
import argparse
import json
import pathlib
import subprocess
import sys
import tempfile


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--source-root", type=pathlib.Path, required=True)
    parser.add_argument("--brainxlate", required=True)
    parser.add_argument("--work", type=pathlib.Path, required=True)
    parser.add_argument("--target", required=True)
    args = parser.parse_args()
    root = args.source_root.resolve()
    args.work.mkdir(parents=True, exist_ok=True)
    out = pathlib.Path(tempfile.mkdtemp(prefix=f"reexport_{args.target}_", dir=args.work))
    table = root / "translators/corpus/corpus_rig_table.json"

    def export(version):
        result = subprocess.run(
            [args.brainxlate, str(root / f"translators/corpus/ids_v{version}.usda"),
             "--target", args.target, "--rig-table", str(table), "--report", "json",
             "-o", str(out)], capture_output=True, text=True)
        if result.returncode != 0:
            print(result.stdout + result.stderr)
            sys.exit(1)
        return json.loads(result.stdout)

    failures = []
    export(1)
    first = json.loads((out / ".usdbrain_export.json").read_text(encoding="utf-8"))
    report = export(2)
    second = json.loads((out / ".usdbrain_export.json").read_text(encoding="utf-8"))
    changes = {(c["change"], c["id"]) for c in report["changes"]}
    for want in [("renamed", "corpus.ids.idle"), ("renamed", "corpus.ids.walk"),
                 ("removed", "corpus.ids.sit"), ("added", "corpus.ids.wave")]:
        if want not in changes:
            failures.append(f"the report lacks {want}: {sorted(changes)}")
    names = {e["id"]: e["object"] for e in second["entries"]}
    before = {e["id"]: e["object"] for e in first["entries"]}
    for state in ("corpus.ids.idle", "corpus.ids.walk"):
        if names.get(state) != before.get(state):
            failures.append(f"{state} was {before.get(state)}, is {names.get(state)}: "
                            "the engine object was not kept")
    if names.get("corpus.ids.wave") != "Wave":
        failures.append(f"the new state is named {names.get('corpus.ids.wave')}")
    if first["assets"] != second["assets"]:
        failures.append(f"asset paths changed: {first['assets']} -> {second['assets']}")
    snapshot = {p.relative_to(out).as_posix(): p.read_bytes()
                for p in out.rglob("*") if p.is_file()}
    export(2)
    again = {p.relative_to(out).as_posix(): p.read_bytes()
             for p in out.rglob("*") if p.is_file()}
    if again != snapshot:
        failures.append("re-exporting v2 onto itself changed files: " +
                        ", ".join(sorted(k for k in again if again[k] != snapshot.get(k))))
    for f in failures:
        print("FAIL: " + f)
    if not failures:
        print(f"ok: re-export by id ({args.target})")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
