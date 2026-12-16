#!/usr/bin/env python3
"""Fail on breaks of the mechanical rules AGENTS.md would otherwise state as prose.

usage: tools/check_agent_rules.py [--root DIR] [--self-test]

Each check is textual and runs in well under a second, so an agent runs it
with the rest of bin/lint instead of rereading the rules before every commit.
The rules are usdRig's (its tools/check_agent_rules.py), scoped to this
repository's layout:

  usd-free-include   a `pxr/` include in the USD-free band. The band is the
                     BRAIN_SCAN_DIRS list of cmake/checkNoUsdHeaders.cmake
                     minus its BRAIN_SCAN_EXCLUDE list when it has one
                     (comma-separated: tools/brainc and tools/brainbake),
                     read from that file: the band is spelled once, there.
                     libs/brainLoader and libs/brainScene are outside the
                     band, so USD-bound.
                     That script (bin/lint's usd-boundary check, and a build
                     step) also catches OpenUSD type names; this rule is its
                     fast include half.
  private-include    an include of a library's private header (one the root
                     CMakeLists.txt does not install, such as
                     brainBinary/binaryInternal.h or brainRuntime/impl.h) from
                     outside that library's directory
  tracked-artifact   a tracked build tree, generated site, cache or assistant
                     state file
  local-path         a text file that spells a home directory
  stage-write        a stage-authoring call (CreateAttribute, DefinePrim,
                     SetEditTarget, a session layer, ...) in libs/brainLoader
                     or tools/brainc: the scene walk and the compiler read
                     the stage and never author it. Their tests/ directories
                     build in-memory layers and are exempt.
  schema-literal     a string literal that is a usdBrain schema name (a
                     `"Brain<Name>"` prim type or a `"brain:<name>"` property)
                     in C++ under libs/, capi/ or tools/, outside
                     libs/usdBrain, tests/ directories, the one token header
                     libs/brainLoader/schemaTokens.h and
                     TF_DEFINE_PRIVATE_TOKENS lines. The USD-free band keys on
                     no schema name at all (nothing is looked up by name at
                     run time); the loader names them through its token header.
  prim-name          a string literal in a child or path lookup (GetChild,
                     AppendChild, GetPrimAtPath, SdfPath(...)) in
                     libs/brainLoader or tools/brainc outside tests/: the
                     scene walk finds prims by schema type and relationship,
                     never by a conventional prim name. usdRig's scope-name,
                     restated for this layout.
  md-link            a relative Markdown link to a file that is not tracked.
                     A target that exists but is not committed yet is printed
                     as a `note:` and does not fail; it becomes a failure the
                     moment the file is gone.
  example-fixture    a stage under examples/ that no test names: its path
                     relative to examples/ appears in no CMakeLists.txt, no
                     *.cmake file and no file under a tests/ directory

Not carried over from usdRig, because each names a directory this repository
does not have:
  kernel-include     rigExecMath `*Kernel.h` files compiled into the USD-free
                     runtime; the band here is whole directories, covered by
                     usd-free-include
  evalcore-source    the header-only libs/rigExecEvalCore and its installed
                     source manifests
  scope-name         usdRig's authoring scopes ("Movers", "Solvers", ...);
                     prim-name above is the same rule for this layout
  skill-index        skills/<name>/SKILL.md files; there is no skills/ here

Files are those git tracks plus untracked files git does not ignore, so a
break is reported before its file is committed; tracked-artifact looks at
tracked files only. Indirect includes are not followed. The scan is the rule;
it carries no allowlist file. A deliberate exception is a change to this
file: the *_KNOWN sets record today's sites and may only shrink.
"""
import argparse
import pathlib
import posixpath
import re
import subprocess
import sys
import tempfile

# The one spelling of the USD-free band.
BOUNDARY_SCRIPT = "cmake/checkNoUsdHeaders.cmake"
_SCAN_DIRS = re.compile(r'set\s*\(\s*BRAIN_SCAN_DIRS\s+"([^"]+)"\s*\)')
_SCAN_EXCLUDE = re.compile(
    r'set\s*\(\s*BRAIN_SCAN_EXCLUDE\s+"([^"]+)"\s*\)')

SOURCE_SUFFIXES = {".h", ".hh", ".hpp", ".hxx", ".cpp", ".cc", ".cxx", ".c",
                   ".inl"}
TEXT_SUFFIXES = SOURCE_SUFFIXES | {
    ".py", ".md", ".txt", ".cmake", ".json", ".usda", ".sh", ".bat", ".yml",
    ".yaml", ".toml", ".in", ".map"}
# Scripts without a suffix.
TEXT_NAMES = {"bin/lint", ".gitignore", ".gitattributes"}

_PXR_INCLUDE = re.compile(r'^\s*#\s*include\s*[<"]\s*pxr/')
_INCLUDE = re.compile(r'^\s*#\s*include\s*[<"]\s*([\w.]+)/([\w./]+)\s*[>"]')
_LOCAL_PATH = re.compile(
    r"(?<![\w.])(?:/home/[a-z][\w-]*/|/Users/[A-Za-z][\w-]*/|"
    r"[A-Za-z]:[\\/]+Users[\\/]+[A-Za-z][\w-]*)")
_ARTIFACT = re.compile(
    r"^(?:build[^/]*/|site/|docs/site/|\.cache/|\.ccache/)|"
    r"(?:^|/)(?:CLAUDE\.local\.md|settings\.local\.json|\.DS_Store|"
    r"Thumbs\.db|CMakeCache\.txt)$|"
    r"(?:^|/)(?:__pycache__|\.pytest_cache|\.claude|\.codex[^/]*)/|"
    r"(?:^|/)\.(?:aider[^/]*|cursor|windsurf)(?:/|$)|"
    r"\.py[cod]$")
_PLACEHOLDER_USERS = {"user", "username", "runner", "me", "you", "name"}
# Sites that predate the check: (file, matched text). May only shrink.
LOCAL_PATH_KNOWN = set()

# The scene walk and the compiler tool: they read the stage, never author it.
STAGE_READ_ONLY_DIRS = ("libs/brainLoader/", "tools/brainc/")
_STAGE_WRITE = re.compile(
    r"\b(?:CreateAttribute|CreateRelationship|CreatePrimvar|DefinePrim|"
    r"OverridePrim|CreateClassPrim|RemovePrim|SetEditTarget|GetSessionLayer|"
    r"SetMetadata|SetCustomData|SetCustomLayerData|SetTargets|AddTarget|"
    r"SetConnections|AddConnection|ClearDefault|SetActive|SetTypeName|"
    r"SdfCreatePrimInLayer|SdfCopySpec)\s*\(")
# Sites that predate the check: (file, call). May only shrink.
STAGE_WRITE_KNOWN = set()

# Where a schema name may not be spelled as a literal.
SCHEMA_LITERAL_DIRS = ("libs/", "capi/", "tools/")
SCHEMA_LITERAL_EXEMPT_DIRS = ("libs/usdBrain/",)
SCHEMA_TOKENS = "libs/brainLoader/schemaTokens.h"
_SCHEMA_NAME = re.compile(r"^(?:Brain[A-Z]\w*|brain:[\w:]+)$")
# Sites that predate the check: (file, literal). May only shrink; it is
# empty today. A name a diagnostic prints is spelled from its token.
SCHEMA_LITERAL_KNOWN = {
}
_TOKEN_DECL = re.compile(r"\(\(\s*\w+\s*,\s*\"")

_PRIM_NAME = re.compile(
    r"\b(?:GetChild|AppendChild|GetPrimAtPath|GetObjectAtPath|SdfPath)"
    r"\s*[({][^;]*\"")
# Sites that predate the check: (file, stripped line). May only shrink.
PRIM_NAME_KNOWN = set()

EXAMPLES_DIR = "examples/"
STAGE_SUFFIXES = (".usd", ".usda", ".usdc", ".usdz")
# Stages no test names today, relative to examples/. May only shrink.
EXAMPLE_UNTESTED = frozenset()

_STRING = re.compile(r'"((?:[^"\\\n]|\\.)*)"')
_MD_LINK = re.compile(r'\[[^\]]*\]\(([^)\s]+)(?:\s+"[^"]*")?\)')
_FENCE = re.compile(r"^(```|~~~).*?^\1", re.M | re.S)
_INSTALL_HEADERS = re.compile(r"brain_install_headers\s*\(\s*(\w+)([^)]*)\)")


def _git_files(root, *flags):
    out = subprocess.run(["git", "-C", str(root), "ls-files", "-z", *flags],
                         check=True, capture_output=True).stdout
    return [p for p in out.decode("utf-8").split("\0") if p]


def _files(root):
    """(tracked, present): what git tracks, and that plus what it would add.

    Outside a git checkout both are every file under the root but build*/.
    """
    try:
        top = subprocess.run(
            ["git", "-C", str(root), "rev-parse", "--show-toplevel"],
            check=True, capture_output=True).stdout.decode("utf-8").strip()
        if pathlib.Path(top).resolve() != root.resolve():
            raise OSError("not the top of a checkout")
        tracked = _git_files(root)
        untracked = _git_files(root, "-o", "--exclude-standard")
        present = sorted(set(tracked) | set(untracked))
        return tracked, [p for p in present if (root / p).is_file()]
    except (OSError, subprocess.CalledProcessError):
        files = sorted(
            p.relative_to(root).as_posix() for p in root.rglob("*")
            if p.is_file() and ".git" not in p.relative_to(root).parts
            and not p.relative_to(root).parts[0].startswith("build"))
        return files, files


def _strip_line_comment(line):
    """The line up to a // that is outside a string or character literal."""
    quote = None
    i, n = 0, len(line)
    while i < n:
        ch = line[i]
        if quote:
            if ch == "\\":
                i += 1
            elif ch == quote:
                quote = None
        elif ch in "\"'":
            quote = ch
        elif ch == "/" and line[i + 1:i + 2] == "/":
            return line[:i]
        i += 1
    return line


def _code_lines(text):
    """Yield (number, code) with comments removed; string contents are kept."""
    in_block = False
    for number, line in enumerate(text.splitlines(), 1):
        stripped = line.strip()
        if in_block:
            if "*/" in stripped:
                in_block = False
            continue
        if stripped.startswith("/*") and "*/" not in stripped:
            in_block = True
            continue
        if stripped.startswith(("//", "*")):
            continue
        yield number, _strip_line_comment(line)


def _dir_list(text):
    return tuple(d.strip().rstrip("/") + "/" for d in text.split(",")
                 if d.strip())


def usd_free_dirs(root):
    """(band, excluded): the USD-free band as cmake/checkNoUsdHeaders.cmake
    spells it, and the directories inside it that the script leaves out."""
    script = pathlib.Path(root) / BOUNDARY_SCRIPT
    if not script.is_file():
        return None
    text = script.read_text(encoding="utf-8")
    match = _SCAN_DIRS.search(text)
    if not match:
        return None
    exclude = _SCAN_EXCLUDE.search(text)
    return _dir_list(match.group(1)), _dir_list(
        exclude.group(1) if exclude else "")


def _private_headers(root, present):
    """{"<lib>/<header>"} for headers of libs/<lib> the root does not install."""
    lists = pathlib.Path(root) / "CMakeLists.txt"
    if not lists.is_file():
        return set()
    installed = {}
    for lib, names in _INSTALL_HEADERS.findall(
            lists.read_text(encoding="utf-8")):
        installed.setdefault(lib, set()).update(names.split())
    private = set()
    for rel in present:
        parts = rel.split("/")
        if len(parts) == 3 and parts[0] == "libs" and parts[1] in installed \
                and parts[2].endswith((".h", ".hpp")) \
                and parts[2] not in installed[parts[1]]:
            private.add(parts[1] + "/" + parts[2])
    return private


def _is_test(rel):
    return "/tests/" in rel or rel.startswith("tests/")


def _markdown_hits(rel, text, tracked, present, folders):
    body = _FENCE.sub(lambda m: "\n" * m.group(0).count("\n"), text)
    for number, line in enumerate(body.splitlines(), 1):
        for match in _MD_LINK.finditer(line):
            url = match.group(1)
            if re.match(r"^[A-Za-z][\w+.-]*:", url) or url.startswith(("#", "<")):
                continue
            target = url.split("#", 1)[0]
            if not target:
                continue
            resolved = posixpath.normpath(
                posixpath.join(posixpath.dirname(rel), target))
            if resolved in tracked or resolved in folders["tracked"]:
                continue
            if resolved in present or resolved in folders["present"]:
                yield rel, number, "md-link-note", url
            else:
                yield rel, number, "md-link", url


def _folders(files):
    folders = set()
    for name in files:
        folder = posixpath.dirname(name)
        while folder and folder not in folders:
            folders.add(folder)
            folder = posixpath.dirname(folder)
    return folders


def _example_hits(root, present):
    stages = [rel for rel in present if rel.startswith(EXAMPLES_DIR)
              and rel.endswith(STAGE_SUFFIXES)]
    if not stages:
        return
    haystack = []
    for rel in present:
        name = posixpath.basename(rel)
        if name == "CMakeLists.txt" or name.endswith(".cmake") or (
                _is_test(rel) and pathlib.PurePosixPath(rel).suffix
                in TEXT_SUFFIXES):
            haystack.append((root / rel).read_text(encoding="utf-8",
                                                   errors="replace"))
    text = "\n".join(haystack)
    for rel in stages:
        stage = rel[len(EXAMPLES_DIR):]
        if stage not in text and stage not in EXAMPLE_UNTESTED:
            yield rel, 0, "example-fixture", f"no test names {stage}"


def scan(root, files=None):
    """Every hit as (path, line, rule, text). `files` overrides git:
    (tracked, present)."""
    root = pathlib.Path(root)
    tracked_list, present_list = files if files else _files(root)
    tracked, present = set(tracked_list), set(present_list)
    folders = {"tracked": _folders(tracked), "present": _folders(present)}
    band = usd_free_dirs(root)
    private = _private_headers(root, present)
    hits = []
    if band is None:
        hits.append((BOUNDARY_SCRIPT, 0, "usd-free-include",
                     "no set(BRAIN_SCAN_DIRS \"a,b,c\") line to read the "
                     "USD-free band from"))
        band = ((), ())
    for rel in tracked_list:
        if _ARTIFACT.search(rel):
            hits.append((rel, 0, "tracked-artifact", "tracked"))
    hits.extend(_example_hits(root, present_list))
    for rel in present_list:
        path = root / rel
        suffix = path.suffix
        if _ARTIFACT.search(rel):
            continue
        if (suffix not in TEXT_SUFFIXES and rel not in TEXT_NAMES
                and path.name != "CMakeLists.txt") or not path.is_file():
            continue
        text = path.read_text(encoding="utf-8", errors="replace")
        if suffix == ".md":
            hits.extend(_markdown_hits(rel, text, tracked, present, folders))
        local = ("/home/" in text or "/Users/" in text or "Users\\" in text
                 or "Users/" in text)
        for number, line in enumerate(text.splitlines() if local else (), 1):
            match = _LOCAL_PATH.search(line)
            if match and not any(f"/{u}/" in match.group(0).lower()
                                 or match.group(0).lower().endswith(u)
                                 for u in _PLACEHOLDER_USERS) \
                    and (rel, match.group(0)) not in LOCAL_PATH_KNOWN:
                hits.append((rel, number, "local-path", match.group(0)))
        if suffix not in SOURCE_SUFFIXES:
            continue
        usd_free = rel.startswith(band[0]) and not rel.startswith(band[1])
        test = _is_test(rel)
        read_only = rel.startswith(STAGE_READ_ONLY_DIRS) and not test
        literal = (rel.startswith(SCHEMA_LITERAL_DIRS)
                   and not rel.startswith(SCHEMA_LITERAL_EXEMPT_DIRS)
                   and rel != SCHEMA_TOKENS and not test)
        for number, code in _code_lines(text):
            if usd_free and _PXR_INCLUDE.search(code):
                hits.append((rel, number, "usd-free-include", code.strip()))
            include = _INCLUDE.search(code)
            if include and private:
                name = include.group(1) + "/" + include.group(2)
                if name in private and not rel.startswith(
                        "libs/" + include.group(1) + "/"):
                    hits.append((rel, number, "private-include", name))
            if read_only:
                match = _STAGE_WRITE.search(code)
                if match and (rel, match.group(0)) not in STAGE_WRITE_KNOWN:
                    hits.append((rel, number, "stage-write", match.group(0)))
                if _PRIM_NAME.search(code) and \
                        (rel, code.strip()) not in PRIM_NAME_KNOWN:
                    hits.append((rel, number, "prim-name", code.strip()))
            if literal and not _TOKEN_DECL.search(code):
                for match in _STRING.finditer(code):
                    name = match.group(1)
                    if _SCHEMA_NAME.match(name) and \
                            (rel, name) not in SCHEMA_LITERAL_KNOWN:
                        hits.append((rel, number, "schema-literal",
                                     f'"{name}"'))
    return hits


def _self_test():
    band = "libs/brainRuntime,libs/brainOps,capi,tests,tools"
    cases = {
        BOUNDARY_SCRIPT: (f'    set(BRAIN_SCAN_DIRS\n        "{band}")\n'
                          '    set(BRAIN_SCAN_EXCLUDE\n'
                          '        "tools/brainc,tools/brainbake")\n',
                          None),
        "tools/doc.cpp": ("#include <pxr/base/tf/token.h>\n",
                          "usd-free-include"),
        "CMakeLists.txt": ("brain_install_headers(brainRuntime runtime.h)\n",
                           None),
        "libs/brainRuntime/runtime.h": ("int x;\n", None),
        "libs/brainRuntime/impl.h": ("int y;\n", None),
        "libs/brainRuntime/bad.h": ('#include "pxr/base/gf/vec3f.h"\n',
                                    "usd-free-include"),
        "capi/bad.cpp": ("#include <pxr/usd/usd/stage.h>\n",
                         "usd-free-include"),
        "libs/brainRuntime/ok.h": ('// #include "pxr/base/gf/vec3f.h"\n', None),
        "libs/brainLoader/ok.h": ('#include "pxr/usd/usd/stage.h"\n', None),
        "tools/brainc/ok.cpp": ("#include <pxr/usd/usd/stage.h>\n", None),
        "tools/brainbake/ok.cpp": ("#include <pxr/usd/usd/stage.h>\n", None),
        "libs/brainScene/ok.cpp": ("#include <pxr/usd/usd/stage.h>\n", None),
        "libs/brainRuntime/tick.cpp": ('#include "brainRuntime/impl.h"\n',
                                       None),
        "capi/reach.cpp": ('#include "brainRuntime/impl.h"\n',
                           "private-include"),
        "capi/public.cpp": ('#include "brainRuntime/runtime.h"\n', None),
        # Spelled in pieces so this file does not trip its own scan.
        "tools/leak.py": ('ROOT = "/ho' 'me/alice/usd-install"\n', "local-path"),
        "bin/win.bat": ("set USD=C:\\" "Users\\alice\\usd\n", "local-path"),
        "bin/lint": ("cd /ho" "me/alice/usdBrain\n", "local-path"),
        "README.md": ("See `/home/user/usdBrain` for an example.\n", None),
        "build/CMakeCache.txt": ("x\n", "tracked-artifact"),
        "build-asan/a.txt": ("x\n", "tracked-artifact"),
        "docs/site/index.html": ("x\n", "tracked-artifact"),
        "CLAUDE.local.md": ("x\n", "tracked-artifact"),
        ".cursor/rules": ("x\n", "tracked-artifact"),
        "tools/__pycache__/a.pyc": ("x\n", "tracked-artifact"),
        "docs/images/site/hero.txt": ("x\n", None),
        "docs/building.md": ("x\n", None),
        "libs/brainLoader/write.cpp": ("stage->SetEditTarget(layer);\n",
                                       "stage-write"),
        "tools/brainc/session.cpp": ("auto l = s->GetSessionLayer();\n",
                                     "stage-write"),
        "libs/brainLoader/read.cpp": ("auto a = prim.GetAttribute(name);\n",
                                      None),
        "libs/brainLoader/tests/make.cpp": (
            'auto p = stage->DefinePrim(SdfPath("/Brain"), TfToken("BrainRoot"));'
            "\n", None),
        SCHEMA_TOKENS: ('#define T(X) X(BrainRoot, "BrainRoot") '
                        'X(id, "brain:id")\n', None),
        "libs/brainLoader/literal.cpp": ('const TfToken t("BrainState");\n',
                                         "schema-literal"),
        "libs/brainLoader/property.cpp": (
            'auto a = prim.GetAttribute(TfToken("brain:manip:commit"));\n',
            "schema-literal"),
        "libs/brainRuntime/keyed.cpp": ('if (kind == "BrainGoal") {}\n',
                                        "schema-literal"),
        "libs/brainLoader/tokens.cpp": (
            'TF_DEFINE_PRIVATE_TOKENS(_t, ((root, "BrainRoot")));\n', None),
        "libs/brainLoader/message.cpp": (
            'Report("a BrainState needs brain:to on its transitions");\n',
            None),
        "libs/brainLoader/commented.cpp": (
            'int x; // the "BrainRoot" prim\n', None),
        "libs/usdBrain/python/names.py": ('KIND = "BrainRoot"\n', None),
        "libs/brainLoader/child.cpp": (
            'auto m = root.GetChild(TfToken("Memory"));\n', "prim-name"),
        "tools/brainc/path.cpp": (
            'auto p = stage->GetPrimAtPath(SdfPath("/World/Brain"));\n',
            "prim-name"),
        "libs/brainLoader/typed.cpp": (
            "for (const UsdPrim &child : root.GetChildren()) "
            "if (child.GetTypeName() == tokens.BrainState) Visit(child);\n",
            None),
        "tools/brainc/argument.cpp": ("auto p = SdfPath(argv[2]);\n", None),
        "docs/broken.md": ("See [the guide](missing.md).\n", "md-link"),
        "docs/pending.md": ("See [the loader](uncommitted.md).\n",
                            "md-link-note"),
        "docs/uncommitted.md": ("Not committed yet.\n", None),
        "docs/fine.md": ("[a](building.md#top) [w](https://example.com) "
                         "[d](images/site)\n```\n[f](nope.md)\n```\n", None),
        "examples/hero/a.usda": ("#usda 1.0\n", None),
        "examples/hero/b.usda": ("#usda 1.0\n", "example-fixture"),
        "examples/hero/c.usda": ("#usda 1.0\n", None),
        "examples/hero/notes.txt": ("x\n", None),
        "libs/usdBrain/CMakeLists.txt": (
            'add_test(NAME x COMMAND v "${_examples}/hero/a.usda")\n', None),
        "libs/usdBrain/tests/testExamples.py": (
            'LAYER = os.path.join(EXAMPLES, "hero/c.usda")\n', None),
    }
    untracked = {"docs/uncommitted.md"}
    with tempfile.TemporaryDirectory() as tmp:
        root = pathlib.Path(tmp)
        for rel, (body, _) in cases.items():
            (root / rel).parent.mkdir(parents=True, exist_ok=True)
            (root / rel).write_text(body, encoding="utf-8")
        present = sorted(cases)
        tracked = [rel for rel in present if rel not in untracked]
        found = {}
        for rel, _number, kind, _text in scan(root, (tracked, present)):
            found.setdefault(rel, set()).add(kind)
        clean = {rel: body for rel, (body, expected) in cases.items()
                 if expected is None and rel not in untracked}
        clean_root = root / "clean"
        for rel, body in clean.items():
            (clean_root / rel).parent.mkdir(parents=True, exist_ok=True)
            (clean_root / rel).write_text(body, encoding="utf-8")
        clean_hits = scan(clean_root, (sorted(clean), sorted(clean)))
        (clean_root / BOUNDARY_SCRIPT).write_text("# no list\n",
                                                  encoding="utf-8")
        no_band = scan(clean_root, (sorted(clean), sorted(clean)))
    failures = []
    for rel, (_, expected) in cases.items():
        got = found.get(rel, set())
        if expected is None and got:
            failures.append(f"{rel}: expected no hit, got {sorted(got)}")
        elif expected is not None and expected not in got:
            failures.append(f"{rel}: expected {expected}, got {sorted(got)}")
    for hit in clean_hits:
        failures.append(f"clean tree: unexpected {hit}")
    if [kind for _, _, kind, _ in no_band] != ["usd-free-include"]:
        failures.append(f"a boundary script with no list: got {no_band}")
    for failure in failures:
        print(failure)
    print("self-test " + ("failed" if failures else
                          f"ok: {len(cases)} cases and a clean tree"))
    return 1 if failures else 0


HINTS = {
    "usd-free-include": "this directory is in the USD-free band "
                        f"({BOUNDARY_SCRIPT}); move the code to a USD-bound "
                        "directory (libs/brainLoader, tools/brainc, "
                        "libs/brainScene, tools/brainbake) and pass the band "
                        "plain ids, values and labels",
    "private-include": "include the library's public header, or move what "
                       "you need into one and list it in brain_install_headers "
                       "in the root CMakeLists.txt",
    "tracked-artifact": "git rm --cached it; build trees, generated sites, "
                        "caches and assistant state stay out of the index",
    "local-path": "spell the path relative to the checkout, through a "
                  "variable, or as a placeholder such as <prefix>",
    "stage-write": "the scene walk and brainc read the stage and author "
                   "nothing; carry a derived value in the BrainDesc instead",
    "schema-literal": f"use the token in {SCHEMA_TOKENS} (add it there and to "
                      "libs/usdBrain/schema.usda if new); USD-free code takes "
                      "an id or index, never a schema name",
    "prim-name": "find the prim by its schema type among the children, or "
                 "through a relationship; take a path from the caller",
    "md-link": "link a tracked file with a path relative to the Markdown file",
    "example-fixture": "name the stage (its path under examples/) in a test: "
                       "a row in libs/usdBrain/CMakeLists.txt or a tests/ "
                       "source that loads it",
}


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    parser.add_argument("--root", type=pathlib.Path,
                        default=pathlib.Path(__file__).resolve().parents[1])
    parser.add_argument("--self-test", action="store_true",
                        help="check the rules against synthetic sources")
    args = parser.parse_args()
    if args.self_test:
        return _self_test()
    hits = scan(args.root.resolve())
    notes = [hit for hit in hits if hit[2] == "md-link-note"]
    hits = [hit for hit in hits if hit[2] != "md-link-note"]
    for rel, number, _kind, text in notes:
        print(f"note: {rel}:{number}: md-link: {text} exists but is not "
              "tracked; commit it with the link")
    for rel, number, kind, text in hits:
        print(f"{rel}:{number}: {kind}: {text}; fix: {HINTS[kind]}")
    if hits:
        print(f"\n{len(hits)} rule break(s)")
        return 1
    print("ok: agent rules hold")
    return 0


if __name__ == "__main__":
    sys.exit(main())
