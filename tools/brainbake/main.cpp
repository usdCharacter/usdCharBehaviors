// brainbake: bakes a rig and compiles its brains against the fresh bake,
// in one step from the stage (libs/brainScene/bakeTool.h has the usage).

#include "brainScene/bakeTool.h"

int
main(int argc, char **argv)
{
    brainScene::BrainBakeDefaults defaults;
#ifdef BRAINBAKE_RIGEXEC_PLUGINPATHS
    defaults.rigexecPluginPaths = BRAINBAKE_RIGEXEC_PLUGINPATHS;
#endif
#ifdef BRAINBAKE_SOURCE_PLUGIN_DIR
    defaults.schemaPluginDir = BRAINBAKE_SOURCE_PLUGIN_DIR;
#endif
    return brainScene::BrainBakeMain(argc, argv, defaults);
}
