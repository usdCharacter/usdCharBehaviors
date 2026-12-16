#ifndef BRAIN_COMPILE_COMPILE_H
#define BRAIN_COMPILE_COMPILE_H

/// Compiles a neutral BrainDesc into a Program. USD-free.

#include "brainCompile/desc.h"

#include <string>
#include <vector>

namespace brain {

struct Diagnostic {
    enum class Severity : uint8_t { Error, Warning };
    Severity severity = Severity::Error;
    /// Stable machine-readable code, e.g. "cycle", "slot-writers",
    /// "type-mismatch", "unknown-op", "bad-index", "tick-rate",
    /// "shared-rig-input".
    std::string code;
    /// Human message naming the prims by label.
    std::string message;
};

/// Compiles \p desc. On any Error diagnostic returns false and leaves
/// \p program untouched. The result is a pure function of \p desc and the
/// op registry: compiling twice gives equal programs.
///
/// Compile errors (the spec's list, plus index and type checks):
///  - a connection cycle with no breaksCycle op on it            "cycle"
///  - two writers to one slot in a tick, where the slot declares
///    no merge rule (writers: channels, taps, sensors, slot
///    writes, the manip held flag). With a merge rule the
///    runtime combines every writer of a tick, whatever it is    "slot-writers"
///  - a type mismatch between a tap and its slot, a channel and
///    its slot, a ref and the input it feeds, a guard that is
///    not Bool, a score that is not Float, a binding source its
///    rig input's kind cannot take, a locomotion root input that
///    is not vec3d, vec3f or matrix4d, outputs that share a rig
///    input and disagree on its kind, rig bindings that share a
///    rig input and whose sources differ in type, and so on      "type-mismatch"
///  - outputs of different kinds (rig binding, layer drive,
///    locomotion root) writing one rig input. Several rig
///    bindings of one type on an input blend by weight, and
///    several layer drives take the largest                      "shared-rig-input"
///  - an op name the registry does not hold, or an op version
///    other than the registered one: there is no op upgrader
///    yet, so an older version is refused like a newer one, and
///    the runtime binds only the registered version              "unknown-op"
///  - any index outside its table, a transition whose target is
///    not a sibling state, a machine whose initial state is not
///    its child, parentState/childMachine links that disagree     "bad-index"
///  - tickRate not finite or not in (0, 1000]                    "tick-rate"
///  - a negative or non-finite time or number, a required ref
///    left unset, an unknown enum value                          "bad-value"
///  - formatVersion other than kBrainFormatVersion               "format-version"
///  - the compiled program failed ValidateProgram (a bug)        "internal"
/// Warnings, which do not fail the compile: "unused-slot",
/// "unreachable-state", "no-sources", "unused-machine" (a top-level
/// machine that is not the entry machine never runs), and
/// "not-implemented" (a field the runtime stores but does not apply yet:
/// a rig binding in Space::Parent, a locomotion in mode RootMotion or
/// Learned, a locomotion with deterministic false).
///
/// Order: ops are sorted by dependency (Kahn), ties by authored node
/// order, breaksCycle ops' outputs counting as available from the start.
/// State transition lists are sorted priority high to low, then authored
/// order; a fromAny transition joins the list of every state of its
/// machine but its own target.
bool Compile(const BrainDesc &desc, Program *program,
             std::vector<Diagnostic> *diagnostics);

} // namespace brain

#endif
