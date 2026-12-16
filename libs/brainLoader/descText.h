#ifndef BRAIN_LOADER_DESC_TEXT_H
#define BRAIN_LOADER_DESC_TEXT_H

/// Stable text dumps of a BrainDesc and of a compiled Program, for
/// debugging and golden tests: one element per line, indices spelled out,
/// floats with enough digits to round-trip, nothing that varies between
/// runs or machines. USD-free.

#include "brainBinary/program.h"
#include "brainCompile/desc.h"

#include <string>

namespace brainLoader {

std::string DescToText(const brain::BrainDesc &desc);
std::string ProgramToText(const brain::Program &program);

} // namespace brainLoader

#endif
