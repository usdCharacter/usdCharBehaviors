#ifndef BRAIN_SCENE_BAKE_TOOL_H
#define BRAIN_SCENE_BAKE_TOOL_H

/// The brainbake command line (tools/brainbake), as a function, so that
/// the tool's own source names no OpenUSD type (tools/ is in the USD-free
/// band) and brainc can take the mode over later. This header includes no
/// OpenUSD header.
///
///   brainbake <stage> [--rig <path>] [--brain <path>]... -o <dir>
///             [--publish <prim.port>]... [--plugin-path <dir>] [--quiet]
///   brainbake --check <file.rigexec> <file.brainexec>...
///
/// Exit status: 0 done, 1 a bake, compile, write or check failed, 2 usage.

#include <string>

namespace brainScene {

/// Where a build-tree brainbake finds its plugins without
/// PXR_PLUGINPATH_NAME.
struct BrainBakeDefaults {
    /// rigExec's plugin directories (the package's rigExec_PLUGINPATHS),
    /// ','-separated.
    std::string rigexecPluginPaths;
    /// The usdBrain schema plugin's resources directory.
    std::string schemaPluginDir;
};

int BrainBakeMain(int argc, char **argv, const BrainBakeDefaults &defaults);

} // namespace brainScene

#endif
