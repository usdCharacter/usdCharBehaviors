#!/usr/bin/env python3
"""Verify tools/license_manifest.json against the checkout.

usage: tools/check_licenses.py [--root DIR] [--self-test]

The manifest sorts every file into a license family. A third-party family
lists its files one by one, with where each came from and its SHA-256; the
original family claims the rest by glob (`**` spans directories, `*` does
not). The check fails, one line per break, when

  unclaimed     a file no family claims: a new top-level entry, usually
  third-party   a listed third-party file is missing, or its bytes differ
                from the recorded SHA-256 (it was edited or replaced without
                updating its provenance)
  provenance    a third-party family lacks its source, commit, SPDX id,
                holder or licence text record, or names a `notice_in` file
                that does not mention the holder
  license-file  the repository's own licence file is missing, or does not
                carry the original family's SPDX licence name and holder
  stale         a manifest entry that matches no file

Files are those git tracks plus untracked files git does not ignore. This is
the small form of usdRig's tools/check_licenses.py: this repository installs
no third-party code and ships no archives, so there is no install map and no
archive inventory to audit. The manifest is the only exception source.
"""
import argparse
import hashlib
import json
import pathlib
import re
import subprocess
import sys
import tempfile

MANIFEST = "tools/license_manifest.json"
_SPDX_TITLES = {"MIT": "MIT License", "Apache-2.0": "Apache License"}
_THIRD_PARTY_FIELDS = ("spdx", "holder", "source", "source_commit",
                       "license_text")


def _glob_re(glob):
    out, i = [], 0
    while i < len(glob):
        if glob.startswith("**", i):
            out.append(".*")
            i += 2
        elif glob[i] == "*":
            out.append("[^/]*")
            i += 1
        else:
            out.append(re.escape(glob[i]))
            i += 1
    return re.compile("".join(out) + r"\Z")


def _files(root):
    try:
        top = subprocess.run(
            ["git", "-C", str(root), "rev-parse", "--show-toplevel"],
            check=True, capture_output=True).stdout.decode("utf-8").strip()
        if pathlib.Path(top).resolve() != root.resolve():
            raise OSError("not the top of a checkout")
        out = subprocess.run(
            ["git", "-C", str(root), "ls-files", "-z", "-co",
             "--exclude-standard"], check=True, capture_output=True).stdout
        names = [p for p in out.decode("utf-8").split("\0") if p]
    except (OSError, subprocess.CalledProcessError):
        names = [p.relative_to(root).as_posix() for p in root.rglob("*")
                 if ".git" not in p.relative_to(root).parts
                 and not p.relative_to(root).parts[0].startswith("build")]
    return sorted(n for n in names if (root / n).is_file())


def audit(root):
    """Every break as (path, rule, text)."""
    root = pathlib.Path(root)
    path = root / MANIFEST
    if not path.is_file():
        return [(MANIFEST, "license-file", "the manifest is missing")]
    manifest = json.loads(path.read_text(encoding="utf-8"))
    files = _files(root)
    claimed = set()
    hits = []
    original = None
    for family in manifest["families"]:
        name = family.get("id", "?")
        if family.get("category") == "third-party":
            for field in _THIRD_PARTY_FIELDS:
                if not str(family.get(field, "")).strip():
                    hits.append((MANIFEST, "provenance",
                                 f"family {name} has no {field}"))
            if not re.fullmatch(r"[0-9a-f]{40}",
                                str(family.get("source_commit", ""))):
                hits.append((MANIFEST, "provenance",
                             f"family {name}: source_commit is not a full "
                             "commit id"))
            notice = family.get("notice_in")
            if notice and (not (root / notice).is_file()
                           or str(family.get("holder")) not in
                           (root / notice).read_text(encoding="utf-8")):
                hits.append((notice, "provenance",
                             f"does not name {family.get('holder')}, the "
                             f"holder of family {name}"))
            for entry in family.get("files", []):
                rel = entry["path"]
                claimed.add(rel)
                if rel not in files:
                    hits.append((rel, "third-party",
                                 f"listed in family {name} but missing"))
                    continue
                digest = hashlib.sha256((root / rel).read_bytes()).hexdigest()
                if digest != entry.get("sha256"):
                    hits.append((rel, "third-party",
                                 f"SHA-256 is {digest}, family {name} "
                                 f"records {entry.get('sha256')}"))
                if not entry.get("origin"):
                    hits.append((rel, "provenance",
                                 "no origin path in the source repository"))
        else:
            original = original or family
            for glob in family.get("globs", []):
                pattern = _glob_re(glob)
                matched = {f for f in files if pattern.match(f)}
                if not matched:
                    hits.append((MANIFEST, "stale",
                                 f"glob {glob} of family {name} matches "
                                 "no file"))
                claimed |= matched
    for rel in files:
        if rel not in claimed:
            hits.append((rel, "unclaimed", "no license family claims it"))
    license_file = manifest.get("license_file", "LICENSE")
    if not (root / license_file).is_file():
        hits.append((license_file, "license-file", "missing"))
    elif original:
        text = (root / license_file).read_text(encoding="utf-8")
        title = _SPDX_TITLES.get(original.get("spdx"), original.get("spdx"))
        for needle in (title, original.get("holder")):
            if not needle or needle not in text:
                hits.append((license_file, "license-file",
                             f"does not contain '{needle}', which the "
                             f"manifest's {original.get('id')} family states"))
    return hits


HINTS = {
    "unclaimed": "add a glob to the original family of " + MANIFEST + ", or, "
                 "for a file copied from elsewhere, an entry with origin and "
                 "sha256 in a third-party family",
    "third-party": "restore the file, or update its entry (origin, "
                   "source_commit, sha256) to the copy now in the tree",
    "provenance": "record where the family came from: source, a full "
                  "source_commit, spdx, holder, license_text, and keep the "
                  "holder named in the notice_in file",
    "license-file": "keep LICENSE and the original family's spdx and holder "
                    "in step",
    "stale": "remove the entry from " + MANIFEST,
}


def _self_test():
    mit = "MIT License\n\nCopyright (c) 2026 Example Holder\n"
    blob = b"\x00rig"
    manifest = {
        "license_file": "LICENSE",
        "families": [
            {"id": "vendored", "category": "third-party", "spdx": "MIT",
             "holder": "Upstream Author", "source": "https://example.com/up",
             "source_commit": "a" * 40, "license_text": "upstream LICENSE",
             "notice_in": "README.md",
             "files": [{"path": "fixtures/a.rigexec", "origin": "t/a.rigexec",
                        "sha256": hashlib.sha256(blob).hexdigest()}]},
            {"id": "original", "category": "original", "spdx": "MIT",
             "holder": "Example Holder",
             "globs": ["LICENSE", "README.md", "libs/**", "tools/*"]},
        ],
    }

    def tree(root, edit=None, files=None):
        base = {"LICENSE": mit, "README.md": "Fixtures (c) Upstream Author\n",
                "libs/a/b.cpp": "int x;\n", "fixtures/a.rigexec": blob}
        base.update(files or {})
        doc = json.loads(json.dumps(manifest))
        if edit:
            edit(doc)
        base[MANIFEST] = json.dumps(doc)
        for rel, body in base.items():
            if body is None:
                continue
            target = root / rel
            target.parent.mkdir(parents=True, exist_ok=True)
            if isinstance(body, bytes):
                target.write_bytes(body)
            else:
                target.write_text(body, encoding="utf-8")
        return sorted({rule for _, rule, _ in audit(root)})

    def drop(field):
        return lambda doc: doc["families"][0].pop(field)

    cases = [
        ("clean", {}, []),
        ("new top-level file", {"files": {"NOTES.txt": "x\n"}}, ["unclaimed"]),
        ("fixture not listed", {"files": {"fixtures/b.rigexec": b"\x01"}},
         ["unclaimed"]),
        ("fixture edited", {"files": {"fixtures/a.rigexec": b"\x02"}},
         ["third-party"]),
        ("fixture gone", {"files": {"fixtures/a.rigexec": None}},
         ["third-party"]),
        ("no source commit", {"edit": drop("source_commit")}, ["provenance"]),
        ("no holder notice", {"files": {"README.md": "Fixtures.\n"}},
         ["provenance"]),
        ("license gone", {"files": {"LICENSE": None}},
         ["license-file", "stale"]),
        ("license of another holder",
         {"files": {"LICENSE": "MIT License\n\nCopyright (c) Someone\n"}},
         ["license-file"]),
        ("stale glob", {"edit": lambda doc: doc["families"][1]["globs"]
                        .append("thirdparty/**")}, ["stale"]),
        ("one star stays in its directory",
         {"files": {"tools/deep/x.py": "x\n"}}, ["unclaimed"]),
    ]
    failures = []
    for name, arguments, expected in cases:
        with tempfile.TemporaryDirectory() as tmp:
            found = tree(pathlib.Path(tmp), **arguments)
        if found != expected:
            failures.append(f"{name}: got {found}, expected {expected}")
    for failure in failures:
        print(f"self-test FAIL {failure}")
    print("self-test " + ("failed" if failures else f"ok: {len(cases)} cases"))
    return 1 if failures else 0


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    parser.add_argument("--root", type=pathlib.Path,
                        default=pathlib.Path(__file__).resolve().parents[1])
    parser.add_argument("--self-test", action="store_true",
                        help="check the audit against synthetic trees")
    args = parser.parse_args()
    if args.self_test:
        return _self_test()
    hits = audit(args.root.resolve())
    for rel, rule, text in hits:
        print(f"{rel}:0: {rule}: {text}; fix: {HINTS[rule]}")
    if hits:
        print(f"\n{len(hits)} license manifest break(s)")
        return 1
    print("ok: every file has a license family")
    return 0


if __name__ == "__main__":
    sys.exit(main())
