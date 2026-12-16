#ifndef BRAIN_RIG_RIG_BINDING_H
#define BRAIN_RIG_RIG_BINDING_H

/// brainRig: the adapter between a brain and a rigExec rig. USD-free.
///
/// One tick of a character driven through this library:
///
///     brain->Tick();                 // writes rig inputs through RigHost
///     reader->Execute(&error);       // the rig evaluates
///     taps->ForEach(feed, brain);    // op outputs go back as tap values,
///                                    // feed calling Brain::FeedTap
///
/// RigHost writes through rigExec::RigExecHostInputs, which both the
/// .rigexec reader (RigExecRuntimeReader) and a DCC's evaluator adapter
/// implement. MakeRigTable, MakeRigPin and CheckRigPin tie a compiled
/// program to the rig it indexes into. TapReader turns the rig's published
/// op outputs into brain values.
///
/// This library needs only the declarations of brainRuntime (class Host);
/// it does not link it and never calls Brain.

#include "brainBinary/program.h"
#include "brainRuntime/runtime.h"

#include "rigExec/api/hostInputs.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

namespace rigExec {
class RigExecRuntimeReader;
}

namespace brain {

/// A brain::Host whose rig calls go to a rigExec::RigExecHostInputs and
/// whose other calls (sensors, events, capsule moves, drag releases) go
/// to another Host.
/// Nothing throws: a refused write returns false, is counted, and leaves
/// its reason in GetLastError. Used from the thread that ticks the brain,
/// which must be the thread that owns the evaluator behind the inputs.
class RigHost : public Host {
public:
    /// \p inputs and \p other are borrowed and must outlive this host.
    /// With null \p inputs every rig write fails; with null \p other
    /// sensors give no answer and events and capsule moves are dropped.
    explicit RigHost(rigExec::RigExecHostInputs *inputs, Host *other = nullptr);

    /// What CommitRigInputs tells the rig about time: true says the source
    /// moved to another time, so the rig recomputes what a time change
    /// recomputes even where no value changed (the reader's
    /// TouchAnimatedInputs). False by default; it stays as set.
    void SetTimeMoved(bool timeMoved) { _timeMoved = timeMoved; }
    bool GetTimeMoved() const { return _timeMoved; }

    /// Writes one element of \p hostKind at \p data to host input \p input.
    /// False for a null \p data, a kind rigExec does not number, an index
    /// past the rig's inputs, or a value the rig refuses.
    bool SetRigInput(uint32_t input, uint8_t hostKind,
                     const void *data) override;
    bool ResetRigInput(uint32_t input) override;
    /// Ends the tick's push with the time-moved flag.
    void CommitRigInputs() override;

    bool QuerySensor(uint32_t sensor, Value *result,
                     float *confidence) override;
    void EmitEvent(uint32_t output, EventPhase phase, const Value *payload,
                   size_t payloadCount) override;
    void MoveCapsule(const float velocity[3], float dt) override;
    /// Forwarded to the other host's MoveCapsuleOutput, so it still learns
    /// which output moved.
    void MoveCapsuleOutput(uint32_t output, const float velocity[3],
                           float dt) override;
    void OnDragReleased(uint32_t rigInput, const Value &value,
                        ManipCommit commit) override;

    /// The reason of the last refused rig write; empty when none failed
    /// since construction or ClearErrors.
    const std::string &GetLastError() const { return _lastError; }
    /// Rig writes and resets refused since construction or ClearErrors.
    size_t GetFailureCount() const { return _failureCount; }
    /// CommitRigInputs calls that reached the rig.
    size_t GetCommitCount() const { return _commitCount; }
    void ClearErrors();

    rigExec::RigExecHostInputs *GetInputs() const { return _inputs; }
    Host *GetOther() const { return _other; }

private:
    bool _Fail(uint32_t input, const char *what, const std::string &reason);

    rigExec::RigExecHostInputs *_inputs;
    Host *_other;
    bool _timeMoved = false;
    size_t _failureCount = 0;
    size_t _commitCount = 0;
    std::string _lastError;
    std::string _scratch;
};

/// The rig table of \p inputs: its host inputs in index order with their
/// kinds, and no op outputs.
RigTable MakeRigTable(const rigExec::RigExecHostInputs &inputs);

/// The rig table of an opened .rigexec: its host inputs in index order
/// with their kinds, then its published op output names in index order.
RigTable MakeRigTable(const rigExec::RigExecRuntimeReader &reader);

/// The pin a program compiled against \p table carries: this build's
/// .rigexec format version and op registry ABI version, and the table's
/// hash. brainLoader and brainc stamp it into Program::rig.
RigPin MakeRigPin(const RigTable &table);

/// True when \p program was compiled against \p reader's rig and this
/// build's rigExec. False with a reason that says to recompile otherwise.
bool CheckRigPin(const Program &program,
                 const rigExec::RigExecRuntimeReader &reader,
                 std::string *error);

/// Reads a program's taps from a .rigexec reader's published op outputs.
/// Create resolves every tap once; ForEach and Read then convert without
/// looking anything up by name and without allocating.
///
/// How a rig op output's registered type becomes a value of the tap
/// slot's type (anything else is refused by Create):
///
///   std:Bool                     -> Bool, Int (0 or 1), Float (0 or 1)
///   std:Int                      -> Int, Bool (non-zero), Float
///   std:UInt                     -> Int (clamped to INT32_MAX),
///                                   Bool (non-zero), Float
///   std:Float, std:Double        -> Float (a double narrows to float)
///   std:Vec2f, std:Vec2d         -> Float2
///   std:Vec3f, std:Vec3d         -> Float3
///   std:Quatf, std:Quatd         -> Quatf (x, y, z, w)
///   std:Mat4f, std:Mat4d         -> Float3 (the translation, row 3),
///                                   Quatf (the rotation of an
///                                   orthonormal matrix)
///   rig:PointFrame               -> Float3 (the origin)
///   rig:PointLandmarks           -> Float3 (the origin)
///
/// An array output feeds one value per element, in element order, each
/// converted as its element type above: std:BoolArray, IntArray,
/// UIntArray, FloatArray, DoubleArray, Vec2fArray, Vec2dArray, Vec3fArray,
/// Vec3dArray, QuatfArray, QuatdArray, Mat4fArray, Mat4dArray,
/// rig:PointFrameList, rig:PointLandmarksList, and rig:PointFrameArray
/// (its frames). The brain reduces them by the tap's rule. An empty array
/// feeds nothing that tick.
class TapReader {
public:
    /// Called once per fed value: tap index and its value, of the tap
    /// slot's type.
    using Callback = void (*)(void *context, uint32_t tap, const Value &value);

    /// Resolves \p program's taps against \p reader, which is borrowed and
    /// must outlive the result. Null with a reason naming the tap when its
    /// op output index is past the reader's outputs, its slot index is
    /// past the program's slots, or the output's type cannot become the
    /// slot's type. A program without taps gives a reader that feeds
    /// nothing; the op registry is consulted only when there are taps.
    static std::unique_ptr<TapReader>
    Create(const Program &program, const rigExec::RigExecRuntimeReader &reader,
           std::string *error);

    ~TapReader();
    TapReader(const TapReader &) = delete;
    TapReader &operator=(const TapReader &) = delete;

    size_t GetTapCount() const;

    /// Call after each reader.Execute(). Feeds every tap's current value
    /// to \p callback, taps in index order, and returns how many values it
    /// fed. A tap whose output holds no value (before the first Execute,
    /// or after one that failed) is skipped. Allocates nothing.
    size_t ForEach(Callback callback, void *context);

    /// ForEach for any callable taking (uint32_t tap, const Value &).
    template <class F> size_t Visit(F &&visitor)
    {
        using Fn = std::remove_reference_t<F>;
        return ForEach(
            [](void *context, uint32_t tap, const Value &value) {
                (*static_cast<Fn *>(context))(tap, value);
            },
            const_cast<void *>(static_cast<const void *>(&visitor)));
    }

    /// ForEach into \p out, which is cleared first. Allocates only while
    /// \p out grows; a caller that keeps the vector allocates nothing once
    /// it has held a full tick.
    size_t Read(std::vector<std::pair<uint32_t, Value>> *out);

private:
    /// Create's key to the constructor: nothing else can make one.
    struct _FactoryTag {
        explicit _FactoryTag(int) {}
    };

public:
    /// For Create, which reaches it through std::make_unique.
    explicit TapReader(_FactoryTag);

private:
    struct Impl;
    std::unique_ptr<Impl> _impl;
};

} // namespace brain

#endif
