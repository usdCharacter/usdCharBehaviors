// brainxlate: translates one brain of a USD stage to an engine's own assets.
// See ../README.md for the command line and what each target writes.

#include "brainLoader/loader.h"
#include "brainLoader/rigResolver.h"
#ifdef BRAINLOADER_HAS_RIGEXEC
#include "brainLoader/rigexecResolver.h"
#endif
#include "translators/core/translator.h"
#include "translators/usd/contextReader.h"

#include <pxr/base/arch/systemInfo.h>
#include <pxr/base/tf/fileUtils.h>
#include <pxr/base/tf/pathUtils.h>
#include <pxr/base/tf/stringUtils.h>
#include <pxr/usd/usd/stage.h>

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

PXR_NAMESPACE_USING_DIRECTIVE

namespace {

const char kUsage[] =
    "usage: brainxlate <stage> --target omniverse|godot|unity|unreal -o <dir>\n"
    "                  [--brain </Path/To/BrainRoot>]\n"
    "                  [--rig-table <table.json> | --rigexec <file.rigexec> |"
    " --no-rig]\n"
    "                  [--rig-prefix <stagePath>=<rigPath>] [--plugin-path <dir>]\n"
    "                  [--strict] [--report text|json] [--name <base name>]\n"
    "                  [--up-axis Y|Z] [--meters-per-unit <m>]\n"
    "       brainxlate --list-targets\n"
    "\n"
    "Writes the engine's own assets for one brain into <dir>, with the\n"
    "sidecar manifest <dir>/.usdbrain_export.json that a later export into\n"
    "the same directory matches by brain:id, and prints the report.\n"
    "\n"
    "  --target T         the engine to write\n"
    "  -o DIR             the output directory (made when missing)\n"
    "  --brain PATH       the BrainRoot (default: the stage's only one)\n"
    "  --rig-table FILE   resolve rig targets against a rig table JSON file\n"
    "  --rigexec FILE     resolve rig targets against a baked .rigexec\n"
    "  --no-rig           the brain is bound to no rig (the default)\n"
    "  --strict           fail instead of dropping anything\n"
    "  --report FORMAT    the report on stdout: text (default) or json\n"
    "  --name NAME        the base name of the files (default: from the\n"
    "                     BrainRoot's asset path hint, else its label)\n"
    "  --up-axis, --meters-per-unit  override the stage's conventions\n"
    "\n"
    "Exit status: 0 ok, 1 the brain cannot be loaded or the export failed\n"
    "(--strict with drops), 2 usage.\n";

struct Options {
    std::string stage, brain, target, outDir, rigTable, rigexec, pluginPath;
    std::string report = "text", name, upAxis;
    double metersPerUnit = 0;
    std::vector<std::pair<std::string, std::string>> prefixes;
    bool noRig = false, strict = false, listTargets = false;
};

int
Usage(const std::string &why)
{
    std::fprintf(stderr, "brainxlate: %s\n%s", why.c_str(), kUsage);
    return 2;
}

int
Parse(int argc, char **argv, Options *o, bool *help)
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
        } else if (arg == "--list-targets") {
            o->listTargets = true;
        } else if (arg == "--target") {
            if (!value(&o->target))
                return Usage("--target needs a target");
        } else if (arg == "-o") {
            if (!value(&o->outDir))
                return Usage("-o needs a directory");
        } else if (arg == "--brain") {
            if (!value(&o->brain))
                return Usage("--brain needs a prim path");
        } else if (arg == "--rig-table") {
            if (!value(&o->rigTable))
                return Usage("--rig-table needs a file");
        } else if (arg == "--rigexec") {
            if (!value(&o->rigexec))
                return Usage("--rigexec needs a file");
        } else if (arg == "--no-rig") {
            o->noRig = true;
        } else if (arg == "--rig-prefix") {
            if (!value(&text) || text.find('=') == std::string::npos)
                return Usage("--rig-prefix needs <stagePath>=<rigPath>");
            o->prefixes.emplace_back(text.substr(0, text.find('=')),
                                     text.substr(text.find('=') + 1));
        } else if (arg == "--plugin-path") {
            if (!value(&o->pluginPath))
                return Usage("--plugin-path needs a directory");
        } else if (arg == "--strict") {
            o->strict = true;
        } else if (arg == "--report") {
            if (!value(&o->report) || (o->report != "text" && o->report != "json"))
                return Usage("--report takes text or json");
        } else if (arg == "--name") {
            if (!value(&o->name))
                return Usage("--name needs a name");
        } else if (arg == "--up-axis") {
            if (!value(&o->upAxis) || (o->upAxis != "Y" && o->upAxis != "Z"))
                return Usage("--up-axis takes Y or Z");
        } else if (arg == "--meters-per-unit") {
            if (!value(&text))
                return Usage("--meters-per-unit needs a number");
            char *end = nullptr;
            o->metersPerUnit = std::strtod(text.c_str(), &end);
            if (!end || *end || !(o->metersPerUnit > 0))
                return Usage("--meters-per-unit needs a positive number");
        } else if (!arg.empty() && arg[0] == '-') {
            return Usage("unknown option " + arg);
        } else if (o->stage.empty()) {
            o->stage = arg;
        } else {
            return Usage("more than one stage: " + o->stage + " and " + arg);
        }
    }
    if (o->listTargets)
        return 0;
    if (o->stage.empty())
        return Usage("no stage given");
    if (o->target.empty())
        return Usage("no --target given");
    if (o->outDir.empty())
        return Usage("no -o directory given");
    if (int(!o->rigTable.empty()) + int(!o->rigexec.empty()) + int(o->noRig) > 1)
        return Usage("give at most one of --rig-table, --rigexec and --no-rig");
    if (!o->brain.empty() && !SdfPath::IsValidPathString(o->brain))
        return Usage("--brain " + o->brain + " is not a prim path");
    return 0;
}

bool
ReadFile(const std::string &path, std::string *out)
{
    std::ifstream stream(path, std::ios::binary);
    if (!stream)
        return false;
    std::ostringstream text;
    text << stream.rdbuf();
    *out = text.str();
    return true;
}

bool
WriteFile(const std::filesystem::path &path, const std::string &bytes)
{
    std::error_code error;
    std::filesystem::create_directories(path.parent_path(), error);
    std::ofstream stream(path, std::ios::binary | std::ios::trunc);
    if (!stream)
        return false;
    stream.write(bytes.data(), std::streamsize(bytes.size()));
    return bool(stream.flush());
}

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
    if (options.listTargets) {
        for (const brainXlate::BrainTranslator *t : brainXlate::GetTranslators())
            std::printf("%s\n", t->Target());
        return 0;
    }
    const brainXlate::BrainTranslator *translator =
        brainXlate::FindTranslator(options.target);
    if (!translator)
        return Usage("unknown target " + options.target +
                     " (--list-targets lists them)");

    // --- the rig ------------------------------------------------------------
    std::unique_ptr<brainLoader::NamedRigResolver> resolver;
    std::string error;
    if (!options.rigexec.empty()) {
#ifdef BRAINLOADER_HAS_RIGEXEC
        auto rigexec = brainLoader::RigexecResolver::Open(options.rigexec, &error);
        if (!rigexec) {
            std::fprintf(stderr, "brainxlate: %s\n", error.c_str());
            return 1;
        }
        resolver = std::move(rigexec);
#else
        std::fprintf(stderr, "brainxlate: this build has no rigExec; use "
                             "--rig-table\n");
        return 2;
#endif
    } else if (!options.rigTable.empty()) {
        resolver = brainLoader::TableResolver::Open(options.rigTable, &error);
        if (!resolver) {
            std::fprintf(stderr, "brainxlate: %s\n", error.c_str());
            return 1;
        }
    }
    if (resolver)
        for (const auto &prefix : options.prefixes)
            resolver->MapPrefix(SdfPath(prefix.first), SdfPath(prefix.second));

    // --- the schema plugin and the stage -----------------------------------
    std::vector<std::string> pluginDirectories{options.pluginPath};
    pluginDirectories.push_back(TfNormPath(
        TfGetPathName(ArchGetExecutablePath()) + "../plugin/usdBrain/resources"));
#ifdef BRAINXLATE_SOURCE_PLUGIN_DIR
    pluginDirectories.push_back(BRAINXLATE_SOURCE_PLUGIN_DIR);
#endif
    if (!brainLoader::RegisterSchemaPlugin(pluginDirectories, &error)) {
        std::fprintf(stderr, "brainxlate: %s\n", error.c_str());
        return 1;
    }
    const UsdStageRefPtr stage = UsdStage::Open(options.stage);
    if (!stage) {
        std::fprintf(stderr, "brainxlate: cannot open stage %s\n",
                     options.stage.c_str());
        return 1;
    }

    // --- load one brain -----------------------------------------------------
    SdfPath root;
    if (options.brain.empty()) {
        const std::vector<SdfPath> roots =
            brainLoader::FindBrainRoots(stage, SdfPath::AbsoluteRootPath());
        if (roots.size() != 1) {
            std::fprintf(stderr,
                         "brainxlate: the stage has %zu BrainRoot prims; name "
                         "one with --brain\n",
                         roots.size());
            return roots.empty() ? 1 : 2;
        }
        root = roots.front();
    } else {
        root = SdfPath(options.brain);
    }
    std::vector<brainLoader::LoadDiagnostic> diagnostics;
    brain::BrainDesc desc;
    brainLoader::BrainPaths paths;
    const bool loaded = brainLoader::LoadBrain(stage, root, resolver.get(), &desc,
                                               &diagnostics, &paths);
    bool failed = !loaded;
    for (const auto &diagnostic : diagnostics) {
        if (diagnostic.severity == brainLoader::Severity::Info)
            continue;
        std::fprintf(stderr, "%s\n",
                     brainLoader::FormatDiagnostic(diagnostic).c_str());
        failed = failed || diagnostic.severity == brainLoader::Severity::Error;
    }
    if (failed) {
        std::fprintf(stderr, "brainxlate: <%s> did not load\n", root.GetText());
        return 1;
    }
    // The compiler's checks too: a brain the runtime would refuse (a
    // non-finite layer value, fade or blend time, range, window or speed:
    // "bad-value") never reaches a translator, whose writers would emit
    // it as inf, nan or null. The program itself is not used.
    {
        brain::Program program;
        std::vector<brainLoader::LoadDiagnostic> compileDiagnostics;
        const bool compiled = brainLoader::CompileBrain(desc, paths, &program,
                                                        &compileDiagnostics);
        for (const auto &diagnostic : compileDiagnostics)
            if (diagnostic.severity != brainLoader::Severity::Info)
                std::fprintf(stderr, "%s\n",
                             brainLoader::FormatDiagnostic(diagnostic).c_str());
        if (!compiled || brainLoader::HasErrors(compileDiagnostics)) {
            std::fprintf(stderr, "brainxlate: <%s> did not compile\n",
                         root.GetText());
            return 1;
        }
    }

    // --- the context ----------------------------------------------------------
    brainXlate::TranslateContext context;
    context.options.strict = options.strict;
    context.options.baseName = options.name;
    const std::filesystem::path outDir(options.outDir);
    std::string previous;
    if (ReadFile((outDir / brainXlate::kManifestFileName).string(), &previous)) {
        if (!brainXlate::ParseManifest(previous, &context.previous, &error)) {
            std::fprintf(stderr, "brainxlate: %s: %s\n",
                         (outDir / brainXlate::kManifestFileName).string().c_str(),
                         error.c_str());
            return 1;
        }
        context.hasPrevious = true;
        for (const std::string &asset : context.previous.assets) {
            if (asset.empty() || asset[0] == '/' ||
                asset.find("..") != std::string::npos)
                continue;
            std::string bytes;
            if (ReadFile((outDir / asset).string(), &bytes))
                context.existingAssets[asset] = std::move(bytes);
        }
    }
    brainXlate::ContextReadOptions readOptions;
    readOptions.upAxis = options.upAxis;
    readOptions.metersPerUnit = options.metersPerUnit;
    std::vector<std::string> warnings;
    brainXlate::ReadTranslateContext(stage, desc, paths, resolver.get(),
                                     readOptions, &context, &warnings);
    for (const std::string &warning : warnings)
        std::fprintf(stderr, "brainxlate: warning: %s\n", warning.c_str());

    // --- translate and write --------------------------------------------------
    brainXlate::TranslateResult result;
    const bool ok = translator->Translate(desc, context, &result);
    const std::string report = options.report == "json"
                                   ? brainXlate::WriteReportJson(result.report)
                                   : brainXlate::WriteReportText(result.report);
    std::fputs(report.c_str(), stdout);
    if (!ok) {
        std::fprintf(stderr, "brainxlate: the export to %s failed%s\n",
                     options.target.c_str(),
                     result.report.strictFailed ? " (--strict: drops)" : "");
        return 1;
    }
    for (const brainXlate::Asset &asset : result.assets) {
        if (asset.path.empty() || asset.path[0] == '/' ||
            asset.path.find("..") != std::string::npos) {
            std::fprintf(stderr, "brainxlate: refusing asset path %s\n",
                         asset.path.c_str());
            return 1;
        }
        if (!WriteFile(outDir / asset.path, asset.bytes)) {
            std::fprintf(stderr, "brainxlate: cannot write %s\n",
                         (outDir / asset.path).string().c_str());
            return 1;
        }
    }
    if (!WriteFile(outDir / brainXlate::kManifestFileName,
                   brainXlate::WriteManifest(result.manifest))) {
        std::fprintf(stderr, "brainxlate: cannot write the manifest\n");
        return 1;
    }
    return 0;
}
