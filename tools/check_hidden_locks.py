#!/usr/bin/env python3
"""Fail on new hidden locks in the sources a tick runs through.

usage: tools/check_hidden_locks.py [--root DIR] [--write-allowlist] [--self-test]

A brain ticks on whatever thread its host gives it, many brains at once, and
a tick must not wait on another brain. Scans the libraries on that path
(brainRuntime, brainOps, whose kernels a tick calls, brainRig, whose RigHost
and TapReader a tick writes and reads through, and the C API over them;
their tests/ directories are not scanned) for the hidden locks FIX_GUIDE
below explains: a function-local static with dynamic initialization, an
environment read, an explicit lock, and a TfToken built from text. Every hit
must appear in tools/hidden_locks_allowlist.txt; a hit that does not fails
the check. Entries match by file, kind, and the line's text, so unrelated
edits that move a line do not break the check.

A deliberate hit (a lock that is taken at start-up, compile or Create and
never inside a tick) goes into the allowlist. --write-allowlist rewrites
the allowlist from the current tree, keeping the comment lines above each
file's entries; review its diff like code.

The scan is textual and per file: it cannot tell whether a function in a
scanned file runs inside a tick, so the op registry's lock in
libs/brainOps/ops.cpp is a hit that the allowlist carries, and it does not
see a lock taken inside a library call (an allocation, an iostream, a
printf). Review added lines by hand too; the no-allocation test
(brainRuntimeNoAlloc) covers the allocator. The band includes no OpenUSD
header, so the TfToken check cannot fire there today; it is kept so the rule
is the same as usdRig's, from whose tools/check_hidden_locks.py this is
ported. --self-test runs the patterns against synthetic sources.
"""
import argparse
import collections
import pathlib
import re
import sys
import tempfile

SCANNED_DIRS = [
    "libs/brainRuntime",
    "libs/brainOps",
    "libs/brainRig",
    "libs/brainRigOps",
    "libs/brainRobot",
    "libs/brainTrace",
    "capi",
]
SKIPPED_PARTS = {"tests"}
SUFFIXES = {".cpp", ".h"}
ALLOWLIST = "tools/hidden_locks_allowlist.txt"

# Types whose function-local static needs a guarded initialization. A class
# of this repository is UpperCamel; so is a function, which _FUNCTION_DECL
# tells apart.
_DYNAMIC_STATIC_TYPES = (
    r"TfToken|SdfPath|TfType|VtValue|auto|[A-Z]\w*|"
    r"std::(?:string|vector|set|map|multimap|unordered_\w+|array|regex|"
    r"function|shared_ptr|unique_ptr|deque|list|pair|tuple|initializer_list)"
)

CHECKS = [
    ("token-text", re.compile(
        r"\bTfToken\(\s*(?:\"|std::string\b|[^()\n]*\+|"
        r"[^()\n]*\.(?:c_str|data)\(\)|[A-Za-z_]\w*(?:\[[^\]]*\])+\s*[,)]|"
        r"[a-z_]\w*\s*\))")),
    ("token-text", re.compile(r"\bTfToken::Find\(")),
    ("token-text", re.compile(
        r"^\s+(?:const\s+)?TfToken\s+\w+\s*[({]\s*(?:\"|std::string\b|"
        r"[^(){}\n]*\+|[a-z_]\w*(?:\[[^\]]*\])*\s*[)}])")),
    ("local-static", re.compile(
        r"^\s+static\s+(?:thread_local\s+)?(?:const\s+)?"
        r"(?:" + _DYNAMIC_STATIC_TYPES + r")\b[^;(]*?\s[\w\[\]]+\s*(?:=|\{|\(|;)")),
    ("local-static", re.compile(
        r"^\s+static\s+(?:const\s+)?(?:bool|int|double|float|size_t)\s+\w+\s*="
        r"\s*[^;]*\w\(")),
    ("env", re.compile(r"\b(?:std::)?getenv\(|\bTfGetenv\w*\(|\bTfGetEnvSetting\(")),
    ("lock", re.compile(
        r"\bstd::(?:recursive_|shared_|timed_)?mutex\b|\b(?:lock_guard|unique_lock|"
        r"scoped_lock|shared_lock)\b|\bcall_once\b|\bcondition_variable\b")),
]

# A static member function declaration: functions are UpperCamel (optionally
# with a leading underscore) in this code base, variables are not.
_FUNCTION_DECL = re.compile(r"^\s+static\s+[\w:<>,\s\*&]+?\s+_?[A-Z]\w*\s*\(")

_HEADER = [
    "# Deliberate hits of tools/check_hidden_locks.py: file | kind | line.",
    "# Each is taken at start-up, compile or Create and never inside a tick;",
    "# the comment above a file's entries says why. Regenerate with",
    "# --write-allowlist and review the diff like code.",
]


def _normalize(line):
    return " ".join(line.strip().split())


def _scan_text(rel, text):
    hits = []
    in_block_comment = False
    for number, line in enumerate(text.splitlines(), 1):
        stripped = line.strip()
        if in_block_comment:
            if "*/" in stripped:
                in_block_comment = False
            continue
        if stripped.startswith("/*") and "*/" not in stripped:
            in_block_comment = True
            continue
        if stripped.startswith(("//", "*", "#include")):
            continue
        code = line.split("//", 1)[0]
        for kind, pattern in CHECKS:
            if not pattern.search(code):
                continue
            if kind == "local-static" and _FUNCTION_DECL.match(code):
                continue
            hits.append((rel, kind, _normalize(code), number))
            break
    return hits


def _scan(root):
    hits = []
    for top in SCANNED_DIRS:
        base = root / top
        if not base.is_dir():
            continue
        for path in sorted(base.rglob("*")):
            if path.suffix not in SUFFIXES or not path.is_file():
                continue
            rel = path.relative_to(root).as_posix()
            if SKIPPED_PARTS & set(rel.split("/")):
                continue
            hits.extend(_scan_text(rel, path.read_text(
                encoding="utf-8", errors="replace")))
    return hits


def _read_allowlist(path):
    allowed = collections.Counter()
    if not path.exists():
        return allowed
    for raw in path.read_text(encoding="utf-8").splitlines():
        if not raw.strip() or raw.lstrip().startswith("#"):
            continue
        parts = [part.strip() for part in raw.split(" | ", 2)]
        if len(parts) == 3:
            allowed[tuple(parts)] += 1
    return allowed


def _file_comments(path):
    """{file: the comment lines directly above its first entry}."""
    comments, pending = {}, []
    if not path.exists():
        return comments
    lines = path.read_text(encoding="utf-8").splitlines()
    for raw in lines[len(_HEADER):]:
        if raw.lstrip().startswith("#"):
            pending.append(raw)
        elif not raw.strip():
            pending = []
        else:
            comments.setdefault(raw.split(" | ", 1)[0].strip(), pending)
            pending = []
    return comments


def _write_allowlist(path, hits):
    comments = _file_comments(path)
    lines = list(_HEADER)
    previous = None
    for rel, kind, text, _ in sorted(hits, key=lambda h: (h[0], h[3])):
        if rel != previous:
            lines.append("")
            lines.extend(comments.get(rel, []))
            previous = rel
        lines.append(f"{rel} | {kind} | {text}")
    path.write_text("\n".join(lines) + "\n", encoding="utf-8", newline="\n")


# (source, the kinds expected, in order). Function-body lines are indented,
# as the patterns expect.
_SELF_CASES = [
    ("    static Registry r;", ["local-static"]),
    ("    static const std::string name = Build();", ["local-static"]),
    ("    static std::vector<int> table;", ["local-static"]),
    ("    static const int n = Count();", ["local-static"]),
    ("    static const int n = 4;", []),
    ('    static const char *const names[4] = {"a", "b"};', []),
    ("    static constexpr float kStep = 0.5f;", []),
    ("    static std::unique_ptr<Brain> Create(int seed);", []),
    ("static Registry r;", []),
    ('    const char *v = std::getenv("BRAIN_TRACE");', ["env"]),
    ('    const char *v = getenv("BRAIN_TRACE");', ["env"]),
    ("    std::lock_guard<std::mutex> lock(m);", ["lock"]),
    ("    std::shared_mutex mutex;", ["lock"]),
    ("    std::call_once(flag, Init);", ["lock"]),
    ("    std::shared_lock<std::shared_mutex> lock(r.mutex);", ["lock"]),
    ('    const TfToken name("brain:id");', ["token-text"]),
    ("    auto t = TfToken(text.c_str());", ["token-text"]),
    ("    // std::mutex is not used here", []),
    ("    /*\n    static Registry r;\n    */", []),
    ("#include <mutex>", []),
    ("    out[0] = in[0] + in[1];", []),
]


def _self_test():
    failures = []
    for source, expected in _SELF_CASES:
        found = [kind for _, kind, _, _ in _scan_text("case.cpp", source + "\n")]
        if found != expected:
            failures.append(f"{source!r}: got {found}, expected {expected}")
    with tempfile.TemporaryDirectory() as tmp:
        root = pathlib.Path(tmp)
        planted = {
            "libs/brainRuntime/tick.cpp": "    static Registry r;\n",
            "libs/brainRuntime/tests/test.cpp": "    std::mutex m;\n",
            "libs/brainCompile/compile.cpp": "    std::mutex m;\n",
            "libs/brainOps/ops.cpp": "    std::mutex m;\n",
        }
        for rel, body in planted.items():
            (root / rel).parent.mkdir(parents=True, exist_ok=True)
            (root / rel).write_text(body, encoding="utf-8")
        found = sorted((rel, kind) for rel, kind, _, _ in _scan(root))
        expected = [("libs/brainOps/ops.cpp", "lock"),
                    ("libs/brainRuntime/tick.cpp", "local-static")]
        if found != expected:
            failures.append(f"tree: got {found}, expected {expected}")
        allowlist = root / ALLOWLIST
        allowlist.parent.mkdir(parents=True)
        allowlist.write_text(
            "\n".join(_HEADER) + "\n\n# why\nlibs/brainOps/ops.cpp | lock | "
            "std::mutex m;\n", encoding="utf-8")
        if main(["--root", str(root)], quiet=True) != 1:
            failures.append("tree: a hit outside the allowlist passed")
        _write_allowlist(allowlist, _scan(root))
        if "# why\nlibs/brainOps/ops.cpp | lock" not in allowlist.read_text(
                encoding="utf-8"):
            failures.append("allowlist: a rewrite dropped a file's comment")
        if main(["--root", str(root)], quiet=True) != 0:
            failures.append("tree: failed with every hit in the allowlist")
    if failures:
        for failure in failures:
            print(f"self-test FAIL {failure}")
        return 1
    print(f"ok: hidden-lock checker self-test passed ({len(_SELF_CASES)} "
          "cases and a planted tree)")
    return 0


def main(argv=None, quiet=False):
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    parser.add_argument("--root", default=pathlib.Path(__file__).resolve().parents[1],
                        type=pathlib.Path, help="repository root")
    parser.add_argument("--write-allowlist", action="store_true",
                        help="rewrite the allowlist from the current tree")
    parser.add_argument("--self-test", action="store_true",
                        help="check the patterns against synthetic sources")
    args = parser.parse_args(argv)
    if args.self_test:
        return _self_test()
    say = (lambda *_: None) if quiet else print
    root = args.root.resolve()
    hits = _scan(root)
    allowlist = root / ALLOWLIST
    if args.write_allowlist:
        _write_allowlist(allowlist, hits)
        say(f"wrote {len(hits)} entries to {ALLOWLIST}")
        return 0
    allowed = _read_allowlist(allowlist)
    remaining = collections.Counter(allowed)
    new = []
    for rel, kind, text, number in hits:
        key = (rel, kind, text)
        if remaining[key] > 0:
            remaining[key] -= 1
        else:
            new.append((rel, number, kind, text))
    for rel, number, kind, text in new:
        say(f"{rel}:{number}: {kind}: {text}")
    stale = sum(remaining.values())
    if new:
        say(f"\n{len(new)} new hidden-lock site(s). Remove them, or add a "
            f"deliberate one to {ALLOWLIST}.\n{FIX_GUIDE}")
        return 1
    say(f"ok: {len(hits)} known site(s), none new"
        + (f"; {stale} allowlist entr{'y' if stale == 1 else 'ies'} no longer "
           f"match (run --write-allowlist to prune)" if stale else ""))
    return 0


FIX_GUIDE = """\
How to fix (brains tick in parallel; each of these makes one wait on another):
  - A function-local static runs a guarded initialization on every call:
    build the table once at namespace scope, or at compile or Create, and
    keep a pointer or index in the Program or the instance.
  - getenv locks and reads process state a replay cannot reproduce: read a
    setting once at Create and store it in the instance.
  - A mutex, call_once or condition variable on the tick path serializes
    brains: resolve what it guards (an op lookup, a table) at compile or
    Create, and keep per-instance results instead of shared containers.
  - TfToken from text locks OpenUSD's token registry, and no OpenUSD type
    belongs in the USD-free band: resolve names to indices in brainLoader.
  - printf and iostreams lock too: collect a message in the instance and let
    the host publish it after the tick."""


if __name__ == "__main__":
    sys.exit(main())
