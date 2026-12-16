#ifndef BRAIN_TRACE_FORMAT_H
#define BRAIN_TRACE_FORMAT_H

/// The data of a .braintrace debugger recording, as the reader hands it
/// out and the recorder captures it. USD-free. docs/trace.md has the byte
/// layout; this header is the in-memory form.
///
/// A trace is a sequence of frames, one per tick a TraceRecorder
/// captured. A frame holds what the tick changed: the slots whose value or
/// meta differ from the previous frame, the machines whose active state or
/// blend flag differ, the out channels whose value differs, and in full
/// the transitions fired, the inputs the tick consumed and the host calls
/// it made. A keyframe holds every slot, machine and out channel, and a
/// Brain::Snapshot from which a live brain can resume.

#include "brainBinary/program.h"
#include "brainRuntime/runtime.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace brain {

/// The .braintrace format version this code writes; it reads this one and
/// every older one its upgrader knows (there is none older yet).
inline constexpr uint32_t kTraceFormatVersion = 1;

/// Most bytes of one SetRigInput element (a matrix4d).
inline constexpr size_t kTraceMaxHostDataBytes = 128;

/// What a trace says about the run it recorded. A trace names its program
/// by content hash (the FNV-1a 64 of the .brainexec bytes WriteProgram
/// gives, as Brain::Snapshot uses) and, optionally, carries those bytes.
struct TraceHeader {
    uint32_t formatVersion = kTraceFormatVersion;
    /// Ticks between keyframes: a keyframe is taken on every tick that is
    /// a multiple of it, and on the first frame and every seam.
    uint32_t keyframeInterval = 0;
    uint64_t programHash = 0;
    double tickRate = 0;
    /// The instance seed of the recorded brain.
    uint64_t seed = 0;
    /// The program's table sizes, for bounds checks without the program.
    uint32_t slotCount = 0;
    uint32_t machineCount = 0;
    uint32_t stateCount = 0;
    uint32_t transitionCount = 0;
    uint32_t channelCount = 0;
    uint32_t sourceCount = 0;
    uint32_t tapCount = 0;
    uint32_t sensorCount = 0;
    uint32_t outputCount = 0;
    /// The .brainexec bytes, when the trace carries its program; empty
    /// otherwise.
    std::vector<uint8_t> embeddedProgram;
};

enum class HostCallKind : uint8_t {
    SetRigInput = 0,
    ResetRigInput = 1,
    CommitRigInputs = 2,
    QuerySensor = 3,
    EmitEvent = 4,
    MoveCapsule = 5,
    DragReleased = 6,
};
inline constexpr uint8_t kHostCallKindCount = 7;

/// "set", "reset", "commit", "query", "event", "capsule", "released".
const char *HostCallKindName(HostCallKind kind);

/// QuerySensor outcomes as recorded.
enum class SensorAnswerKind : uint8_t {
    None = 0,    // the host returned false
    Value = 1,   // the host returned true with a value of a known type
    Invalid = 2, // the host returned true with a value of no ValueType
};

/// One Host call of a tick, with every byte it carried.
struct HostCall {
    HostCallKind kind = HostCallKind::CommitRigInputs;
    /// SetRigInput, ResetRigInput, DragReleased: the rig input.
    /// QuerySensor: the sensor. EmitEvent: the output. MoveCapsule: the
    /// Locomotion output (Host::MoveCapsuleOutput), kNone for a direct
    /// MoveCapsule call.
    uint32_t index = 0;
    /// SetRigInput: the host kind.
    uint8_t hostKind = 0;
    /// EmitEvent: the EventPhase. DragReleased: the ManipCommit.
    uint8_t phase = 0;
    /// QuerySensor: a SensorAnswerKind.
    uint8_t answered = 0;
    /// SetRigInput: the bytes of the element written (its host kind's
    /// size; 0 for a kind the brain never writes).
    uint8_t byteCount = 0;
    uint8_t data[kTraceMaxHostDataBytes] = {};
    /// QuerySensor (answered Value): the answer. DragReleased: the value.
    Value value;
    /// QuerySensor (answered Value): the confidence.
    float confidence = 0;
    /// MoveCapsule.
    float velocity[3] = {0, 0, 0};
    float dt = 0;
    /// EmitEvent: the payload slots' values.
    std::vector<Value> payload;
};

/// Bitwise equality of every field the call's kind uses.
bool operator==(const HostCall &a, const HostCall &b);
inline bool
operator!=(const HostCall &a, const HostCall &b)
{
    return !(a == b);
}

struct TraceSlotChange {
    uint32_t slot = 0;
    Value value;
    SlotMeta meta;
};

struct TraceMachineChange {
    uint32_t machine = 0;
    uint32_t activeState = kNone;
    bool blending = false;
};

struct TraceOutChange {
    uint32_t channel = 0;
    Value value;
};

/// One captured tick, as stored.
struct TraceFrame {
    uint64_t tick = 0;
    bool keyframe = false;
    /// The frame does not continue the one before it: the first frame, a
    /// frame after a gap in the ticks, after a rollback (a Restore to an
    /// earlier tick) or after frames that were dropped. Always a keyframe.
    bool seam = false;
    /// Changes against the previous frame; every entry in a keyframe.
    /// Ascending by index.
    std::vector<TraceSlotChange> slots;
    std::vector<TraceMachineChange> machines;
    std::vector<TraceOutChange> outs;
    /// Brain::GetFiredTransitions after the tick.
    std::vector<uint32_t> fired;
    /// What the tick consumed, as Brain's recording holds it: tap feeds
    /// and source enables in arrival order, then channel pushes and drag
    /// samples as step 1 took them, then sensor answers. Every event's
    /// tick is this frame's tick.
    std::vector<InputEvent> inputs;
    /// Every host call of the tick, in call order.
    std::vector<HostCall> hostCalls;
    /// How many of the NEXT frame's first inputs arrived between this
    /// tick and its capture: the brain already held them when this frame
    /// was captured (a keyframe's snapshot includes them).
    uint32_t carried = 0;
    /// Keyframe only: Brain::Snapshot at the capture.
    std::vector<uint8_t> snapshot;
};

/// The full recorded state at one tick: what TraceReader::Seek gives.
struct TraceState {
    uint64_t tick = 0;
    /// The position of the frame in the trace.
    size_t frameIndex = 0;
    /// The tick of the keyframe this state was rebuilt from.
    uint64_t keyframeTick = 0;
    std::vector<Value> slots;
    std::vector<SlotMeta> slotMeta;
    std::vector<uint32_t> activeStates;
    std::vector<uint8_t> blending;
    /// Per channel: 1 for an Out channel the trace holds a value of.
    std::vector<uint8_t> hasOut;
    std::vector<Value> outs;
    /// The frame of this tick, as stored (its changes, fired transitions,
    /// inputs and host calls).
    TraceFrame frame;
};

/// A value as stable text: "float2 0.5 -1", "bool 1", "quatf 0 0 0 1".
/// Floats print with %.9g, which reads back to the same bits; a NaN
/// prints as nan(0x<bits>).
std::string FormatTraceValue(const Value &value);

/// A host call as stable text, e.g. "set 3 double 0x3ff0000000000000".
std::string FormatHostCall(const HostCall &call);

/// An input event as stable text, without its tick.
std::string FormatInputEvent(const InputEvent &event);

/// The name of an InputEvent kind: "push", "drag", "tap", "sensor",
/// "enable".
const char *InputEventKindName(InputEvent::Kind kind);

/// FNV-1a 64, the checksum of every .braintrace block and the program
/// content hash.
uint64_t TraceFnv1a64(const uint8_t *bytes, size_t size);

/// The content hash of \p program: TraceFnv1a64 of WriteProgram's bytes.
/// False when the program cannot be written.
bool TraceProgramHash(const Program &program, uint64_t *hash,
                      std::string *error);

} // namespace brain

#endif
