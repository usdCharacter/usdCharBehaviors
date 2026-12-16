// The extension's entry point: registers the classes and the runtime
// loaders at the scene level, and the importers at the editor level.
#include "godot/brain_character.h"
#include "godot/brain_loaders.h"
#include "godot/brain_pose_modifier.h"
#include "godot/brain_program.h"
#include "godot/rig_program.h"
#if defined(USDBRAIN_GODOT_EDITOR)
#include "godot/brain_import_plugins.h"
#endif

#include "brain_c.h"

#include <gdextension_interface.h>
#include <godot_cpp/classes/resource_loader.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/core/defs.hpp>
#include <godot_cpp/godot.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

using namespace godot;

namespace {

Ref<BrainExecLoader> g_brainLoader;
Ref<RigExecLoader> g_rigLoader;

void
initialize_usdbrain(ModuleInitializationLevel level)
{
    if (level == MODULE_INITIALIZATION_LEVEL_SCENE) {
        if (brain_api_version() != BRAIN_C_API_VERSION)
            UtilityFunctions::push_error("usdBrain: brain_c is API ", int64_t(brain_api_version()),
                                         ", the plugin was built for ",
                                         int64_t(BRAIN_C_API_VERSION));
        GDREGISTER_CLASS(BrainProgram);
        GDREGISTER_CLASS(RigProgram);
        GDREGISTER_CLASS(BrainExecLoader);
        GDREGISTER_CLASS(RigExecLoader);
        GDREGISTER_CLASS(BrainCharacter);
        GDREGISTER_CLASS(BrainPoseModifier3D);
        g_brainLoader.instantiate();
        g_rigLoader.instantiate();
        ResourceLoader::get_singleton()->add_resource_format_loader(g_brainLoader);
        ResourceLoader::get_singleton()->add_resource_format_loader(g_rigLoader);
    }
#if defined(USDBRAIN_GODOT_EDITOR)
    if (level == MODULE_INITIALIZATION_LEVEL_EDITOR) {
        GDREGISTER_CLASS(BrainExecImporter);
        GDREGISTER_CLASS(RigExecImporter);
    }
#endif
}

void
uninitialize_usdbrain(ModuleInitializationLevel level)
{
    if (level == MODULE_INITIALIZATION_LEVEL_SCENE) {
        ResourceLoader::get_singleton()->remove_resource_format_loader(g_brainLoader);
        ResourceLoader::get_singleton()->remove_resource_format_loader(g_rigLoader);
        g_brainLoader.unref();
        g_rigLoader.unref();
    }
}

} // namespace

extern "C" {

GDExtensionBool GDE_EXPORT
usdbrain_library_init(GDExtensionInterfaceGetProcAddress get_proc_address,
                      GDExtensionClassLibraryPtr library,
                      GDExtensionInitialization *initialization)
{
    GDExtensionBinding::InitObject init(get_proc_address, library, initialization);
    init.register_initializer(initialize_usdbrain);
    init.register_terminator(uninitialize_usdbrain);
    init.set_minimum_library_initialization_level(MODULE_INITIALIZATION_LEVEL_SCENE);
    return init.init();
}

}
