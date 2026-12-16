#ifndef BRAIN_BINARY_BINARY_H
#define BRAIN_BINARY_BINARY_H

/// The .brainexec file: a Program, little-endian, with a magic, a format
/// version and an upgrader, as .rigexec has. USD-free.

#include "brainBinary/program.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace brain {

/// Serializes \p program (always at kBrainFormatVersion). The bytes are a
/// pure function of the program: equal programs give equal files.
bool WriteProgram(const Program &program, std::vector<uint8_t> *bytes,
                  std::string *error);

/// Reads a .brainexec image. A file of an older version the upgrader
/// knows is upgraded in memory; a newer or unknown version, a foreign or
/// truncated buffer, or an index that points outside its table is refused
/// with the reason. Never reads outside [bytes, bytes + size).
bool ReadProgram(const uint8_t *bytes, size_t size, Program *program,
                 std::string *error);

/// The format version stamped in \p bytes, without reading the rest.
bool PeekFormatVersion(const uint8_t *bytes, size_t size, uint32_t *version);

/// Checks every cross-reference of \p program (slot, wire, state, output,
/// op name indices, types of refs where the tables give them) and what
/// the rig writes need: a RigBinding's source type can be written to its
/// host kind (hostKinds.h), a LayerDrive targets a double or float input,
/// a Locomotion root input is vec3d, vec3f or matrix4d, and the outputs
/// sharing one rig host input are of one output kind, agree on its host
/// kind and, for RigBindings, have sources of one value type. ReadProgram
/// runs it, brainCompile runs it on what it produced, and Brain::Create
/// runs it on what it is given.
bool ValidateProgram(const Program &program, std::string *error);

/// Refuses a program pinned to another rig or another rigExec. \p table
/// may be null for a brain bound to no rig (then the pin must be 0).
bool CheckRigPin(const Program &program, const RigTable *table,
                 uint32_t rigexecFormatVersion, uint32_t registryAbiVersion,
                 std::string *error);

} // namespace brain

#endif
