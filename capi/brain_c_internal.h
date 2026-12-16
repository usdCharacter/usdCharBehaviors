#ifndef USDBRAIN_CAPI_BRAIN_C_INTERNAL_H
#define USDBRAIN_CAPI_BRAIN_C_INTERNAL_H

/// What brain_c's handles hold, for the sources compiled into the same
/// library (the rig bridge brain_rig_c.cpp, the trace API
/// brain_trace_c.cpp). Not installed: no host sees it, and nothing outside
/// capi/ includes it.

#include "brain_c.h"

#include "brainBinary/program.h"
#include "brainRuntime/runtime.h"

#include <cstdio>
#include <memory>
#include <vector>

struct brain_program {
    std::shared_ptr<const brain::Program> program;
};

namespace brain_c_internal {

/// What a brain_instance handle owns, shared with every instance linked
/// to it as their upstream mind: a body's brain::Brain reads its mind's
/// on each tick, so the mind's Core lives until the last of them lets go.
struct Core {
    // Declared in this order so the brain goes before the hosts it calls
    // and the program it reads.
    std::shared_ptr<const brain::Program> program;
    /// The host over the caller's brain_host callbacks.
    std::unique_ptr<brain::Host> host;
    /// A host wrapping `host` that the brain calls instead, or null: the
    /// brain::TraceHost of brain_create_traced.
    std::unique_ptr<brain::Host> wrapper;
    std::unique_ptr<brain::Brain> brain;
    /// Per source, the mind brain_set_upstream linked, or null.
    std::vector<std::shared_ptr<Core>> minds;
    /// brain_replay_next_tick's events as brain::InputEvent; it grows to
    /// the largest batch replayed and is then reused.
    std::vector<brain::InputEvent> replay;
    /// What brain_set_recording last set.
    bool recording = false;
    /// True while a brain_trace is attached: the brain's recording is the
    /// recorder's then.
    bool traced = false;
    /// Set when an exception escaped brain_tick; cleared by a restore.
    bool failed = false;
    char error[256] = "";

    void Fail(const char *what) noexcept
    {
        failed = true;
        std::snprintf(error, sizeof(error), "brain_tick threw: %s",
                      what ? what : "an unknown exception");
    }
};

/// Makes the host the brain calls in place of \p inner, which it wraps.
using WrapHost = std::unique_ptr<brain::Host> (*)(brain::Host *inner);

/// brain_create's body; with \p wrap the brain's host is what it makes.
brain_instance *CreateInstance(const brain_program *program,
                               const brain_host *host, uint64_t seed,
                               WrapHost wrap, char **error);

} // namespace brain_c_internal

struct brain_instance {
    std::shared_ptr<brain_c_internal::Core> core;
};

#endif
