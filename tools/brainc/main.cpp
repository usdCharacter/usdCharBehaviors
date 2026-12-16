// brainc: compiles the brains of a USD stage to .brainexec files.
// See README.md beside this file for the command line.

#include "brainBinary/binary.h"
#include "brainBinary/hostKinds.h"
#include "brainLoader/descText.h"
#include "brainLoader/loader.h"
#include "brainLoader/rigResolver.h"
#ifdef BRAINLOADER_HAS_RIGEXEC
#include "brainLoader/rigexecResolver.h"
#endif

#include <pxr/base/arch/systemInfo.h>
#include <pxr/base/tf/fileUtils.h>
#include <pxr/base/tf/pathUtils.h>
#include <pxr/base/tf/stringUtils.h>
#include <pxr/usd/usd/stage.h>

#include <cstdio>
#include <fstream>
#include <iostream>
#include <map>
#include <memory>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#ifdef _WIN32
#include <direct.h>
#else
#include <sys/stat.h>
#endif

PXR_NAMESPACE_USING_DIRECTIVE

namespace {

using brainLoader::LoadDiagnostic;
using brainLoader::Severity;

const char kUsage[] =
    "usage: brainc <stage> (--rigexec <file.rigexec> | --rig-table <table.json>"
    " | --no-rig)\n"
    "              [--brain </Path/To/BrainRoot>] [-o <out.brainexec> |"
    " --out-dir <dir>]\n"
    "              [--rig-prefix <stagePath>=<rigPath>] [--plugin-path <dir>]\n"
    "              [--check] [--strict] [--no-warn <code>] [--quiet]\n"
    "              [--print-desc] [--print-program]\n"
    "       brainc --print-rig-table --rigexec <file.rigexec>\n"
    "\n"
    "Compiles the BrainRoot prims of a USD stage to .brainexec files.\n"
    "\n"
    "  --rigexec FILE     resolve rig targets against a baked .rigexec\n"
    "  --rig-table FILE   resolve rig targets against a rig table JSON file\n"
    "  --no-rig           the brains are bound to no rig\n"
    "  --rig-prefix A=B   look up stage paths under A at B in the rig\n"
    "                     (a rig baked at another prim path); repeatable\n"
    "  --brain PATH       compile this BrainRoot only\n"
    "  -o FILE            the output file, for a single brain\n"
    "  --out-dir DIR      where <prim path>.brainexec files and brains.json go\n"
    "                     (default: the current directory)\n"
    "  --plugin-path DIR  the directory holding the usdBrain plugInfo.json\n"
    "  --check            compile and report, write nothing\n"
    "  --strict           warnings are errors\n"
    "  --no-warn CODE     drop warnings with this code; repeatable\n"
    "  --quiet            do not print info notes\n"
    "  --print-desc       print the neutral description of each brain\n"
    "  --print-program    print each compiled program\n"
    "  --print-rig-table  print a .rigexec's tables as a rig table JSON file\n"
    "\n"
    "Exit status: 0 ok, 1 diagnostics with errors, 2 usage.\n";

struct Options {
    std::string stage, brain, rigexec, rigTable, output, outDir, pluginPath;
    std::vector<std::pair<std::string, std::string>> prefixes;
    std::set<std::string> noWarn;
    bool noRig = false, check = false, strict = false, quiet = false;
    bool printDesc = false, printProgram = false, printRigTable = false;
};

int
Usage(const std::string &why)
{
    std::fprintf(stderr, "brainc: %s\n%s", why.c_str(), kUsage);
    return 2;
}

/// 0 when \p options is filled; otherwise the exit status.
int
Parse(int argc, char **argv, Options *options, bool *help)
{
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        const auto value = [&](std::string *out) {
            if (i + 1 >= argc)
                return false;
            *out = argv[++i];
            return true;
        };
        std::string text;
        if (arg == "-h" || arg == "--help") {
            *help = true;
            return 0;
        } else if (arg == "--brain") {
            if (!value(&options->brain))
                return Usage("--brain needs a prim path");
        } else if (arg == "--rigexec") {
            if (!value(&options->rigexec))
                return Usage("--rigexec needs a file");
        } else if (arg == "--rig-table") {
            if (!value(&options->rigTable))
                return Usage("--rig-table needs a file");
        } else if (arg == "--no-rig") {
            options->noRig = true;
        } else if (arg == "--rig-prefix") {
            if (!value(&text) || text.find('=') == std::string::npos)
                return Usage("--rig-prefix needs <stagePath>=<rigPath>");
            const size_t cut = text.find('=');
            options->prefixes.emplace_back(text.substr(0, cut),
                                           text.substr(cut + 1));
        } else if (arg == "-o") {
            if (!value(&options->output))
                return Usage("-o needs a file");
        } else if (arg == "--out-dir") {
            if (!value(&options->outDir))
                return Usage("--out-dir needs a directory");
        } else if (arg == "--plugin-path") {
            if (!value(&options->pluginPath))
                return Usage("--plugin-path needs a directory");
        } else if (arg == "--no-warn") {
            if (!value(&text))
                return Usage("--no-warn needs a diagnostic code");
            options->noWarn.insert(text);
        } else if (arg == "--check") {
            options->check = true;
        } else if (arg == "--strict") {
            options->strict = true;
        } else if (arg == "--quiet") {
            options->quiet = true;
        } else if (arg == "--print-desc") {
            options->printDesc = true;
        } else if (arg == "--print-program") {
            options->printProgram = true;
        } else if (arg == "--print-rig-table") {
            options->printRigTable = true;
        } else if (!arg.empty() && arg[0] == '-') {
            return Usage("unknown option " + arg);
        } else if (options->stage.empty()) {
            options->stage = arg;
        } else {
            return Usage("more than one stage: " + options->stage + " and " +
                         arg);
        }
    }
    const int rigs = int(!options->rigexec.empty()) +
                     int(!options->rigTable.empty()) + int(options->noRig);
    if (options->printRigTable) {
        if (options->rigexec.empty() || rigs != 1 || !options->stage.empty())
            return Usage("--print-rig-table takes --rigexec <file> and "
                         "nothing to compile");
        return 0;
    }
    if (options->stage.empty())
        return Usage("no stage given");
    if (rigs != 1)
        return Usage("give exactly one of --rigexec, --rig-table and --no-rig");
    if (!options->output.empty() && !options->outDir.empty())
        return Usage("-o and --out-dir exclude each other");
    if (!options->brain.empty() && !SdfPath::IsValidPathString(options->brain))
        return Usage("--brain " + options->brain + " is not a prim path");
    for (const auto &prefix : options->prefixes)
        if (!SdfPath::IsValidPathString(prefix.first) ||
            !SdfPath::IsValidPathString(prefix.second) ||
            !SdfPath(prefix.first).IsAbsolutePath() ||
            !SdfPath(prefix.second).IsAbsolutePath() ||
            !SdfPath(prefix.first).IsAbsoluteRootOrPrimPath() ||
            !SdfPath(prefix.second).IsAbsoluteRootOrPrimPath())
            // A relative or property path is a prefix of no target, and
            // was once taken and silently matched nothing.
            return Usage("--rig-prefix " + prefix.first + "=" + prefix.second +
                         " does not hold two absolute prim paths");
    return 0;
}

/// "/Guard/Mind" as "Guard_Mind": a file name that is the same on every
/// platform.
std::string
Sanitised(const SdfPath &path)
{
    std::string name;
    for (const char c : path.GetString()) {
        const bool keep = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                          (c >= '0' && c <= '9');
        if (keep)
            name += c;
        else if (!name.empty())
            name += '_';
    }
    return name.empty() ? std::string("brain") : name;
}

std::string
JsonString(const std::string &text)
{
    std::string out = "\"";
    for (const char c : text) {
        if (c == '"' || c == '\\')
            out += '\\';
        if (static_cast<unsigned char>(c) < 0x20) {
            char buffer[8];
            std::snprintf(buffer, sizeof(buffer), "\\u%04x", unsigned(c));
            out += buffer;
        } else {
            out += c;
        }
    }
    return out + "\"";
}

std::string
Hex(uint64_t value)
{
    char buffer[24];
    std::snprintf(buffer, sizeof(buffer), "0x%016llx",
                  (unsigned long long)value);
    return buffer;
}

bool
WriteFile(const std::string &path, const void *data, size_t size)
{
    std::ofstream stream(path, std::ios::binary | std::ios::trunc);
    if (!stream)
        return false;
    stream.write(static_cast<const char *>(data), std::streamsize(size));
    return bool(stream.flush());
}

void
MakeDirectory(const std::string &path)
{
#ifdef _WIN32
    _mkdir(path.c_str());
#else
    mkdir(path.c_str(), 0777);
#endif
}

/// Prints the diagnostics and returns whether they fail the run.
bool
Report(const std::vector<LoadDiagnostic> &diagnostics, const Options &options)
{
    bool failed = false;
    size_t errors = 0, warnings = 0;
    for (const LoadDiagnostic &diagnostic : diagnostics) {
        if (diagnostic.severity == Severity::Info) {
            if (options.quiet)
                continue;
        } else if (diagnostic.severity == Severity::Warning) {
            if (options.noWarn.count(diagnostic.code))
                continue;
            ++warnings;
            failed = failed || options.strict;
        } else {
            ++errors;
            failed = true;
        }
        std::fprintf(stderr, "%s\n",
                     brainLoader::FormatDiagnostic(diagnostic).c_str());
    }
    if (errors || warnings)
        std::fprintf(stderr, "brainc: %zu error(s), %zu warning(s)%s\n", errors,
                     warnings,
                     !errors && failed ? " (--strict: warnings are errors)" : "");
    return failed;
}

struct Compiled {
    SdfPath root;
    std::string file; // the file name in the manifest
    std::string path; // where it is written
    brain::Program program;
    std::vector<uint8_t> bytes;
};

} // namespace

int
main(int argc, char **argv)
{
    Options options;
    bool help = false;
    if (const int status = Parse(argc, argv, &options, &help))
        return status;
    if (help) {
        std::fputs(kUsage, stdout);
        return 0;
    }

    // --- the rig ------------------------------------------------------------
    std::unique_ptr<brainLoader::NamedRigResolver> resolver;
    std::string error;
    if (!options.rigexec.empty()) {
#ifdef BRAINLOADER_HAS_RIGEXEC
        std::unique_ptr<brainLoader::RigexecResolver> rigexec =
            brainLoader::RigexecResolver::Open(options.rigexec, &error);
        if (!rigexec) {
            std::fprintf(stderr, "brainc: %s\n", error.c_str());
            return 1;
        }
        if (options.printRigTable) {
            std::fputs(
                brainLoader::WriteRigTable(rigexec->MakeRigTableFile()).c_str(),
                stdout);
            return 0;
        }
        resolver = std::move(rigexec);
#else
        std::fprintf(stderr,
                     "brainc: this build has no rigExec (USDBRAIN_WITH_RIGEXEC "
                     "was off), so --rigexec is not available; use "
                     "--rig-table\n");
        return 2;
#endif
    } else if (!options.rigTable.empty()) {
        resolver = brainLoader::TableResolver::Open(options.rigTable, &error);
        if (!resolver) {
            std::fprintf(stderr, "brainc: %s\n", error.c_str());
            return 1;
        }
    }
    if (resolver)
        for (const auto &prefix : options.prefixes)
            resolver->MapPrefix(SdfPath(prefix.first), SdfPath(prefix.second));

    // --- the schema plugin and the stage -----------------------------------
    std::vector<std::string> pluginDirectories;
    pluginDirectories.push_back(options.pluginPath);
    // An install puts brainc in <prefix>/bin and the plugin in
    // <prefix>/plugin/usdBrain/resources.
    pluginDirectories.push_back(TfNormPath(
        TfGetPathName(ArchGetExecutablePath()) +
        "../plugin/usdBrain/resources"));
#ifdef BRAINC_SOURCE_PLUGIN_DIR
    pluginDirectories.push_back(BRAINC_SOURCE_PLUGIN_DIR);
#endif
    if (!options.pluginPath.empty() &&
        !TfIsFile(TfStringCatPaths(options.pluginPath, "plugInfo.json"))) {
        std::fprintf(stderr, "brainc: --plugin-path %s holds no plugInfo.json\n",
                     options.pluginPath.c_str());
        return 2;
    }
    if (!brainLoader::RegisterSchemaPlugin(pluginDirectories, &error)) {
        std::fprintf(stderr, "brainc: %s\n", error.c_str());
        return 1;
    }
    const UsdStageRefPtr stage = UsdStage::Open(options.stage);
    if (!stage) {
        std::fprintf(stderr, "brainc: cannot open stage %s\n",
                     options.stage.c_str());
        return 1;
    }

    // --- load ---------------------------------------------------------------
    std::vector<LoadDiagnostic> diagnostics;
    brainLoader::LoadedBrains loaded;
    const auto resolverFor = [&resolver](const SdfPath &, const SdfPath &rig)
        -> brainLoader::RigResolver * {
        return rig.IsEmpty() ? nullptr : resolver.get();
    };
    const bool single = !options.brain.empty();
    if (single) {
        const SdfPath root(options.brain);
        // The rig the brain names decides whether it gets the resolver.
        brainLoader::LoadedBrains one;
        brainLoader::LoadBrains(stage, root, resolverFor, &one, &diagnostics);
        if (one.brains.empty() || one.brains.front().paths.root != root) {
            // Not a BrainRoot: LoadBrain says what it is instead.
            diagnostics.clear();
            brainLoader::LoadedBrain brain;
            brain.ok = brainLoader::LoadBrain(stage, root, nullptr, &brain.desc,
                                              &diagnostics, &brain.paths);
            one = brainLoader::LoadedBrains();
            one.brains.push_back(std::move(brain));
        } else {
            // A link to a mind outside this one brain is not an error
            // here: only this brain is compiled.
            std::vector<LoadDiagnostic> kept;
            for (LoadDiagnostic &diagnostic : diagnostics)
                if (diagnostic.code != "upstream-outside")
                    kept.push_back(std::move(diagnostic));
            diagnostics.swap(kept);
            // ok stays LoadBrain's own answer: LoadBrains adds the
            // upstream diagnostics after it and never changes it.
        }
        loaded = std::move(one);
    } else {
        brainLoader::LoadBrains(stage, SdfPath::AbsoluteRootPath(), resolverFor,
                                &loaded, &diagnostics);
        if (loaded.brains.empty()) {
            LoadDiagnostic none;
            none.code = "no-brain";
            none.message = "the stage has no BrainRoot prim";
            diagnostics.push_back(none);
        }
    }
    if (!options.output.empty() && loaded.brains.size() > 1)
        return Usage("-o names one file and the stage has " +
                     std::to_string(loaded.brains.size()) +
                     " brains; use --out-dir or --brain");

    // --- compile ------------------------------------------------------------
    const std::string outDir = options.outDir.empty() ? "." : options.outDir;
    std::vector<Compiled> compiled(loaded.brains.size());
    bool loadFailed = brainLoader::HasErrors(diagnostics);
    // Two prim paths can sanitise to one file name ("/A/B" and "/A_B"), or
    // to names that differ only in case, which are one file on Windows and
    // macOS: the second brain would overwrite the first and the manifest
    // would name one file twice.
    std::map<std::string, SdfPath> fileOwners;
    for (size_t i = 0; i < loaded.brains.size(); ++i) {
        const brainLoader::LoadedBrain &brain = loaded.brains[i];
        Compiled &out = compiled[i];
        out.root = brain.paths.root;
        out.file = Sanitised(out.root) + ".brainexec";
        out.path = options.output.empty()
                       ? TfStringCatPaths(outDir, out.file)
                       : options.output;
        if (!options.output.empty())
            out.file = TfGetBaseName(options.output);
        const auto owner =
            fileOwners.emplace(TfStringToLower(out.file), out.root);
        if (!owner.second) {
            LoadDiagnostic collision;
            collision.code = "file-collision";
            collision.path = out.root;
            collision.message =
                "this brain's output file " + out.file + " is also the file of <" +
                owner.first->second.GetString() +
                "> (file names are the prim path with every other character "
                "as '_', compared without case); rename one of the prims, or "
                "compile each with --brain and -o";
            diagnostics.push_back(collision);
            loadFailed = true;
        }
        if (!brain.ok && !brainLoader::HasErrors(diagnostics)) {
            // LoadBrain always reports why it failed; never write an empty
            // program for a brain that did not load.
            LoadDiagnostic failed;
            failed.code = "load-failed";
            failed.path = out.root;
            failed.message = "the brain did not load and no error says why";
            diagnostics.push_back(failed);
            loadFailed = true;
        }
        if (options.printDesc && brain.ok)
            std::fputs(brainLoader::DescToText(brain.desc).c_str(), stdout);
        // A description with load errors is incomplete: compiling it
        // would only repeat them as index errors.
        if (!brain.ok || loadFailed)
            continue;
        if (!brainLoader::CompileBrain(brain.desc, brain.paths, &out.program,
                                       &diagnostics))
            continue;
        if (options.printProgram)
            std::fputs(brainLoader::ProgramToText(out.program).c_str(), stdout);
        if (!brain::WriteProgram(out.program, &out.bytes, &error)) {
            LoadDiagnostic failed;
            failed.code = "write";
            failed.path = out.root;
            failed.message = "cannot serialize the program: " + error;
            diagnostics.push_back(failed);
        }
    }
    if (Report(diagnostics, options))
        return 1;

    // --- the manifest -------------------------------------------------------
    std::ostringstream manifest;
    manifest << "{\n  \"brains\": [";
    for (size_t i = 0; i < compiled.size(); ++i) {
        const Compiled &brain = compiled[i];
        manifest << (i ? ",\n" : "\n") << "    {\n"
                 << "      \"file\": " << JsonString(brain.file) << ",\n"
                 << "      \"prim\": " << JsonString(brain.root.GetString())
                 << ",\n"
                 << "      \"tickRate\": " << TfStringify(brain.program.tickRate)
                 << ",\n"
                 << "      \"formatVersion\": " << brain.program.formatVersion
                 << ",\n"
                 << "      \"rigTableHash\": "
                 << JsonString(Hex(brain.program.rig.tableHash)) << ",\n"
                 << "      \"rigexecFormatVersion\": "
                 << brain.program.rig.rigexecFormatVersion << ",\n"
                 << "      \"registryAbiVersion\": "
                 << brain.program.rig.registryAbiVersion << ",\n"
                 << "      \"upstream\": [";
        bool first = true;
        for (const brainLoader::UpstreamLink &link : loaded.links) {
            if (link.body != i)
                continue;
            manifest << (first ? "\n" : ",\n") << "        { \"source\": "
                     << link.source << ", \"sourceLabel\": "
                     << JsonString(brain.program.sources[link.source].label)
                     << ", \"brain\": " << JsonString(compiled[link.mind].file)
                     << ", \"prim\": "
                     << JsonString(compiled[link.mind].root.GetString())
                     << ", \"channels\": [";
            for (size_t c = 0; c < link.channels.size(); ++c)
                manifest << (c ? ", " : "") << "{ \"name\": "
                         << JsonString(brain.program.channels[link.channels[c].second].label)
                         << ", \"from\": " << link.channels[c].first
                         << ", \"to\": " << link.channels[c].second << " }";
            manifest << "] }";
            first = false;
        }
        manifest << (first ? "]\n" : "\n      ]\n") << "    }";
    }
    manifest << (compiled.empty() ? "]\n}\n" : "\n  ]\n}\n");
    const bool wantManifest = !single && options.output.empty();

    // --- write --------------------------------------------------------------
    if (options.check) {
        if (wantManifest && !options.printDesc && !options.printProgram)
            std::fputs(manifest.str().c_str(), stdout);
        return 0;
    }
    if (options.output.empty())
        MakeDirectory(outDir);
    for (const Compiled &brain : compiled)
        if (brain.bytes.empty()) {
            // Unreachable when every failure is reported; never leave an
            // empty .brainexec behind as if it were a program.
            std::fprintf(stderr, "brainc: <%s> produced no program\n",
                         brain.root.GetText());
            return 1;
        }
    // Every file goes to a temporary name first and is renamed into place
    // only when all were written: a failed write partway through a
    // multi-brain run once left the earlier brains' files behind.
    struct Pending {
        std::string path;
        std::string temp;
        const void *data;
        size_t size;
    };
    std::vector<Pending> pending;
    for (const Compiled &brain : compiled)
        pending.push_back({brain.path, brain.path + ".brainc-tmp",
                           brain.bytes.data(), brain.bytes.size()});
    const std::string manifestText = manifest.str();
    if (wantManifest)
        pending.push_back({TfStringCatPaths(outDir, "brains.json"),
                           TfStringCatPaths(outDir, "brains.json.brainc-tmp"),
                           manifestText.data(), manifestText.size()});
    const auto discard = [&](size_t renamed) {
        // The files this run put in place, then every temporary.
        for (size_t i = 0; i < renamed; ++i)
            std::remove(pending[i].path.c_str());
        for (const Pending &file : pending)
            std::remove(file.temp.c_str());
    };
    for (const Pending &file : pending)
        if (!WriteFile(file.temp, file.data, file.size)) {
            std::fprintf(stderr, "brainc: cannot write %s; nothing was "
                                 "written\n", file.path.c_str());
            discard(0);
            return 1;
        }
    for (size_t i = 0; i < pending.size(); ++i) {
#ifdef _WIN32
        std::remove(pending[i].path.c_str()); // rename does not replace
#endif
        if (std::rename(pending[i].temp.c_str(), pending[i].path.c_str()) != 0) {
            std::fprintf(stderr, "brainc: cannot write %s; nothing was "
                                 "written\n", pending[i].path.c_str());
            discard(i);
            return 1;
        }
    }
    if (!options.quiet)
        for (const Compiled &brain : compiled)
            std::fprintf(stderr, "brainc: wrote %s (%zu bytes) from <%s>\n",
                         brain.path.c_str(), brain.bytes.size(),
                         brain.root.GetText());
    if (wantManifest && !options.printDesc && !options.printProgram)
        std::fputs(manifestText.c_str(), stdout);
    return 0;
}
