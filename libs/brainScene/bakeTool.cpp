#include "brainScene/bakeTool.h"

#include "brainScene/bake.h"
#include "brainScene/liveRig.h"

#include "brainLoader/loader.h"

#include <pxr/base/arch/systemInfo.h>
#include <pxr/base/tf/pathUtils.h>
#include <pxr/base/tf/stringUtils.h>
#include <pxr/usd/usd/stage.h>

#include <cstdio>
#include <string>
#include <vector>

PXR_NAMESPACE_USING_DIRECTIVE

namespace brainScene {

namespace {

const char kUsage[] =
    "usage: brainbake <stage> [--rig <path>] [--brain <path>]... -o <dir>\n"
    "                 [--publish <prim.port>]... [--plugin-path <dir>] "
    "[--quiet]\n"
    "       brainbake --check <file.rigexec> <file.brainexec>...\n"
    "\n"
    "Bakes the rig a stage's brains drive and compiles them against the\n"
    "fresh bake: <dir>/<rig>.rigexec, one .brainexec per brain and\n"
    "brains.json. Each pair is then run for one tick without OpenUSD.\n"
    "\n"
    "  --rig PATH         the RigExecRoot to bake (default: the one rig the\n"
    "                     brains name)\n"
    "  --brain PATH       a BrainRoot to compile (repeatable; default: every\n"
    "                     brain bound to the rig)\n"
    "  -o, --out-dir DIR  where the files go\n"
    "  --publish P.PORT   publish this op output in the bake as well\n"
    "                     (repeatable; needs a rigExec that honours\n"
    "                     rigExec:bake:opOutputs)\n"
    "  --plugin-path DIR  where the usdBrain schema plugin's plugInfo.json is\n"
    "  --check            verify .brainexec files against a .rigexec\n"
    "  --quiet            print only problems\n";

int
Usage(const std::string &message)
{
    if (!message.empty())
        std::fprintf(stderr, "brainbake: %s\n", message.c_str());
    std::fputs(kUsage, stderr);
    return 2;
}

std::vector<std::string>
Split(const std::string &list)
{
    std::vector<std::string> out;
    for (const std::string &item : TfStringSplit(list, ","))
        if (!item.empty())
            out.push_back(item);
    return out;
}

} // namespace

int
BrainBakeMain(int argc, char **argv, const BrainBakeDefaults &defaults)
{
    std::vector<std::string> args(argv + 1, argv + argc);
    if (args.empty())
        return Usage("");
    if (args[0] == "--help" || args[0] == "-h") {
        std::fputs(kUsage, stdout);
        return 0;
    }
    if (args[0] == "--check") {
        if (args.size() < 3)
            return Usage("--check takes a .rigexec and one or more .brainexec");
        int status = 0;
        for (size_t i = 2; i < args.size(); ++i) {
            std::string error;
            if (brainScene::VerifyPairFiles(args[1], args[i], &error)) {
                std::printf("brainbake: %s runs against %s\n", args[i].c_str(),
                            args[1].c_str());
            } else {
                std::fprintf(stderr, "brainbake: %s: %s\n", args[i].c_str(),
                             error.c_str());
                status = 1;
            }
        }
        return status;
    }

    std::string stagePath, outDir, pluginPath;
    bool quiet = false;
    brainScene::BakeOptions options;
    for (size_t i = 0; i < args.size(); ++i) {
        const std::string &arg = args[i];
        const auto value = [&](std::string *out) {
            if (i + 1 >= args.size())
                return false;
            *out = args[++i];
            return true;
        };
        std::string text;
        if (arg == "--rig") {
            if (!value(&text) || !SdfPath::IsValidPathString(text))
                return Usage("--rig needs a prim path");
            options.rig = SdfPath(text);
        } else if (arg == "--brain") {
            if (!value(&text) || !SdfPath::IsValidPathString(text))
                return Usage("--brain needs a prim path");
            options.brains.push_back(SdfPath(text));
        } else if (arg == "-o" || arg == "--out-dir") {
            if (!value(&outDir))
                return Usage(arg + " needs a directory");
        } else if (arg == "--publish") {
            if (!value(&text))
                return Usage("--publish needs <prim path>.<port>");
            options.publish.push_back(text);
        } else if (arg == "--plugin-path") {
            if (!value(&pluginPath))
                return Usage("--plugin-path needs a directory");
        } else if (arg == "--quiet") {
            quiet = true;
        } else if (!arg.empty() && arg[0] == '-') {
            return Usage("unknown option " + arg);
        } else if (stagePath.empty()) {
            stagePath = arg;
        } else {
            return Usage("one stage at a time");
        }
    }
    if (stagePath.empty())
        return Usage("no stage");
    if (outDir.empty())
        return Usage("no output directory (-o)");

    // rigExec's schema and op plugins, and the usdBrain schema plugin, as
    // this build found them; PXR_PLUGINPATH_NAME may name others first.
    brainScene::RegisterPluginDirectories(Split(defaults.rigexecPluginPaths));
    std::vector<std::string> schemaDirs;
    schemaDirs.push_back(pluginPath);
    schemaDirs.push_back(TfNormPath(TfGetPathName(ArchGetExecutablePath()) +
                                    "/../plugin/usdBrain/resources"));
    schemaDirs.push_back(defaults.schemaPluginDir);
    std::string error;
    if (!brainLoader::RegisterSchemaPlugin(schemaDirs, &error)) {
        std::fprintf(stderr, "brainbake: %s\n", error.c_str());
        return 1;
    }

    const UsdStageRefPtr stage = UsdStage::Open(stagePath);
    if (!stage) {
        std::fprintf(stderr, "brainbake: cannot open %s\n", stagePath.c_str());
        return 1;
    }
    brainScene::BakeOutput output;
    std::vector<brainLoader::LoadDiagnostic> diagnostics;
    const bool ok = brainScene::BakeBrains(stage, options, &output, &diagnostics);
    for (const brainLoader::LoadDiagnostic &d : diagnostics)
        std::fprintf(stderr, "%s\n", brainLoader::FormatDiagnostic(d).c_str());
    for (const std::string &warning : output.warnings)
        std::fprintf(stderr, "brainbake: warning: %s\n", warning.c_str());
    if (!ok)
        return 1;
    if (!brainScene::WriteBakeOutput(output, outDir, &error)) {
        std::fprintf(stderr, "brainbake: %s\n", error.c_str());
        return 1;
    }
    if (!quiet) {
        std::fprintf(stderr, "brainbake: baked <%s> to %s (%zu bytes, %zu op "
                             "outputs)\n",
                     output.rig.GetText(),
                     TfStringCatPaths(outDir, output.rigexecFile).c_str(),
                     output.rigexec.size(), output.opOutputs.size());
        for (const brainScene::BakedBrain &brain : output.brains)
            std::fprintf(stderr, "brainbake: compiled <%s> to %s (%zu bytes)\n",
                         brain.root.GetText(),
                         TfStringCatPaths(outDir, brain.file).c_str(),
                         brain.bytes.size());
        std::fputs(output.manifest.c_str(), stdout);
    }
    return 0;
}

} // namespace brainScene
