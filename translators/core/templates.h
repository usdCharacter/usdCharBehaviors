#ifndef USDBRAIN_TRANSLATORS_CORE_TEMPLATES_H
#define USDBRAIN_TRANSLATORS_CORE_TEMPLATES_H

/// Fixed engine-side files the translators copy into their output: the
/// Godot glue scripts, the Unity glue behaviour and the Unreal editor
/// importer. Their sources are the files under translators/*/templates/;
/// the build embeds them (cmake/embed in translators/CMakeLists.txt), so a
/// translator never reads the file system.

#include <string>

namespace brainXlate {

/// The text of template \p name ("godot/usdbrain_glue.gd", ...); empty for
/// an unknown name.
std::string EmbeddedTemplate(const std::string &name);

} // namespace brainXlate

#endif
