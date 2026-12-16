#ifndef BRAIN_TRACE_SCRIPT_H
#define BRAIN_TRACE_SCRIPT_H

/// A line-based input script that drives a brain headless, for tests and
/// bug reports (`braintrace record`). USD-free. One command per line;
/// `#` starts a comment; tokens are separated by spaces or tabs:
///
///   tick <N> push <channel> <value...> [<source>]
///   tick <N> tap <tap> <value...>
///   tick <N> drag <rigInput> <type> <value...>
///   tick <N> release <rigInput>
///   tick <N> sensor <sensor> <value...> [<confidence>]
///   tick <N> sensor <sensor> none
///   tick <N> enable <source> on|off
///   end <N>
///
/// `tick N` commands are applied, in file order, just before tick N runs
/// (so tick N consumes them); N is at least 1 and never smaller than on an
/// earlier line. A channel, source, tap or sensor is named by its label or
/// by its index. A value has as many components as its type: the channel's
/// type for push, the tap slot's for tap, the sensor result slot's for
/// sensor, and the type named for drag (bool, int, float, float2, float3,
/// quatf); a bool or event is true, false, 1 or 0. A push without a
/// source comes from source 0. A sensor command makes the script's host
/// answer that sensor's query on tick N (when the sensor queries then);
/// a sensor the script does not answer gets no answer. `end N` runs
/// through tick N; without it the script runs through the last tick it
/// names.

#include "brainBinary/program.h"
#include "brainRuntime/runtime.h"
#include "brainTrace/recorder.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace brain {

struct ScriptCommand {
    enum class Kind : uint8_t { Push, Tap, Drag, Release, Sensor, SensorNone, Enable };
    Kind kind = Kind::Push;
    uint64_t tick = 0;
    /// Channel, tap, rig input, sensor or source.
    uint32_t index = 0;
    /// Push: the source.
    uint32_t source = 0;
    Value value;
    /// Sensor: the answer's confidence.
    float confidence = 1;
    /// Enable: on or off.
    bool on = true;
    /// 1-based line in the script.
    size_t line = 0;
};

struct InputScript {
    std::vector<ScriptCommand> commands;
    /// The last tick to run.
    uint64_t endTick = 0;
};

/// Parses \p text against \p program. False with "line N: reason" for the
/// first line that is not a command of the grammar above.
bool ParseInputScript(const std::string &text, const Program &program,
                      InputScript *script, std::string *error);

/// A Host that accepts every rig write and answers the sensor queries the
/// script names, on their tick.
class ScriptHost : public Host {
public:
    explicit ScriptHost(const InputScript *script) : _script(script) {}

    /// The tick being run; set before each Tick.
    uint64_t now = 0;

    bool SetRigInput(uint32_t input, uint8_t hostKind, const void *data) override;
    bool ResetRigInput(uint32_t input) override;
    void CommitRigInputs() override;
    bool QuerySensor(uint32_t sensor, Value *result, float *confidence) override;
    void EmitEvent(uint32_t output, EventPhase phase, const Value *payload,
                   size_t payloadCount) override;
    void MoveCapsule(const float velocity[3], float dt) override;

private:
    const InputScript *_script;
};

/// Applies the commands of tick \p tick to \p brain. False with "line N:
/// the brain refused ..." for a command the brain refuses.
bool ApplyScriptTick(const InputScript &script, uint64_t tick, Brain *brain,
                     std::string *error);

/// Creates a brain of \p program (with options.seed when useSeed), runs
/// \p script through its end tick with a TraceRecorder attached from tick
/// 0, and streams the trace to \p out.
bool RecordScript(std::shared_ptr<const Program> program, const InputScript &script,
                  const TraceOptions &options, TraceOutput *out, std::string *error);

} // namespace brain

#endif
