#ifndef BRAIN_OPS_OPS_H
#define BRAIN_OPS_OPS_H

/// The brain op registry: every LogicNode op is a registered OpInfo, and
/// `brain:op` is the only token resolved through it. Registration is the
/// only extension mechanism; the built-in ops register the same way.
/// USD-free. Kernels must be deterministic: no clocks, no global state,
/// no allocation; their only memory is ctx.state.

#include "brainBinary/value.h"

#include <cstddef>
#include <cstdint>
#include <string_view>

namespace brain {

inline constexpr int kOpMaxInputs = 4;
inline constexpr int kOpMaxOutputs = 2;

struct OpContext {
    float dt = 0;        // seconds per tick, fixed
    uint64_t seed = 0;   // instance seed
    uint64_t tick = 0;   // tick being run
    uint32_t node = 0;   // the op's index in Program::ops
    uint32_t *state = nullptr; // OpInfo::stateWords words, zero at reset
    /// Per input: ticks since the value was written and its confidence.
    /// A wire or constant is age 0, confidence 1. A slot never written is
    /// infinitely old: its age is UINT64_MAX.
    const uint64_t *inputAge = nullptr;
    const float *inputConfidence = nullptr;
};

using OpKernel = void (*)(const OpContext &ctx, const Value *in, Value *out);

struct OpInfo {
    const char *name = nullptr; // e.g. "compare.less"
    uint16_t version = 1;
    uint8_t inputCount = 0;
    ValueType inputTypes[kOpMaxInputs] = {};
    /// Value of an input the brain leaves unconnected and unauthored.
    Value inputDefaults[kOpMaxInputs] = {};
    const char *inputNames[kOpMaxInputs] = {};
    uint8_t outputCount = 0;
    ValueType outputTypes[kOpMaxOutputs] = {};
    const char *outputNames[kOpMaxOutputs] = {};
    uint8_t stateWords = 0;
    /// True for an op whose outputs this tick depend only on its state
    /// (a one-tick delay): the compiler lets a cycle pass through it, and
    /// the runtime publishes its outputs before any op runs.
    bool breaksCycle = false;
    OpKernel kernel = nullptr;
    /// breaksCycle ops only: writes the outputs from state before the op
    /// list runs; `kernel` then runs in order and stores the next state.
    OpKernel emit = nullptr;
};

/// Thread safety: RegisterOp, RegisterBuiltinOps, FindOp, GetOpCount and
/// GetOp may be called from any threads at once. The built-in ops are
/// registered exactly once, before the first call of any of them
/// returns, so a registered op can never take a built-in's name. A
/// returned OpInfo pointer stays valid, and its contents unchanged, for
/// the life of the process. Lookups happen when a program is compiled or
/// an instance is created, never inside a tick. An op registered after a
/// program was compiled is simply not known to that compile: register
/// before compiling or loading what uses it.

/// Adds an op. False when the name is taken or the info is malformed.
/// \p info.name is copied.
bool RegisterOp(const OpInfo &info);

/// Makes sure the built-in ops are registered; every other call here does
/// the same, so calling it is never required.
void RegisterBuiltinOps();

/// Null when no op has that name.
const OpInfo *FindOp(std::string_view name);

/// Ops are numbered in registration order, built-ins first. The count
/// only grows.
size_t GetOpCount();
const OpInfo *GetOp(size_t index);

/// The counter-based generator random ops use: a pure function of
/// (seed, tick, node, stream), uniform in [0, 1).
float RandomUnit(uint64_t seed, uint64_t tick, uint32_t node, uint32_t stream);

} // namespace brain

#endif
