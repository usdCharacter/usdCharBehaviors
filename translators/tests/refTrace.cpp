// brainxlateRefTrace: runs a recorded input through brainRuntime and writes
// the trace the conformance tests compare each translated version with.
//
//   brainxlateRefTrace <stage> <brain path> <rig table | -> <input.json> <trace.json>
//
// The input (translators/tests/README.md describes it) is one sample per
// tick: channel values pushed from one source, and values fed to the
// slots that runtime-only prims (taps) write, which the translated
// versions take as parameters. The trace holds, per tick, the leaf state,
// every LayerDrive's influence, the events and the capsule velocity.

#include "brainBinary/program.h"
#include "brainLoader/loader.h"
#include "brainLoader/rigResolver.h"
#include "brainRuntime/runtime.h"
#include "translators/core/json.h"

#include <pxr/usd/usd/stage.h>

#include <cstdio>
#include <fstream>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

PXR_NAMESPACE_USING_DIRECTIVE
using brainXlate::Json;

namespace {

struct RecordingHost : brain::Host {
    std::vector<std::pair<uint32_t, brain::EventPhase>> events;
    bool moved = false;
    float velocity[3] = {0, 0, 0};

    bool SetRigInput(uint32_t, uint8_t, const void *) override { return true; }
    bool ResetRigInput(uint32_t) override { return true; }
    void CommitRigInputs() override {}
    bool QuerySensor(uint32_t, brain::Value *, float *) override { return false; }
    void EmitEvent(uint32_t output, brain::EventPhase phase, const brain::Value *,
                   size_t) override
    {
        events.emplace_back(output, phase);
    }
    void MoveCapsule(const float v[3], float) override
    {
        if (moved)
            return; // the first capsule output of the tick
        moved = true;
        for (int k = 0; k < 3; ++k)
            velocity[k] = v[k];
    }
};

bool
ReadFile(const std::string &path, std::string *out)
{
    std::ifstream stream(path, std::ios::binary);
    if (!stream)
        return false;
    std::ostringstream text;
    text << stream.rdbuf();
    *out = text.str();
    return true;
}

bool
ToValue(const Json &json, brain::ValueType type, brain::Value *out)
{
    switch (type) {
    case brain::ValueType::Bool: *out = brain::Value::Bool(json.AsBool()); return json.IsBool();
    case brain::ValueType::Event: *out = brain::Value::Event(json.AsBool()); return json.IsBool();
    case brain::ValueType::Int: *out = brain::Value::Int(int32_t(json.AsNumber())); return json.IsNumber();
    case brain::ValueType::Float: *out = brain::Value::Float(float(json.AsNumber())); return json.IsNumber();
    case brain::ValueType::Float2:
        if (!json.IsArray() || json.Size() != 2)
            return false;
        *out = brain::Value::Float2(float(json[0].AsNumber()), float(json[1].AsNumber()));
        return true;
    case brain::ValueType::Float3:
        if (!json.IsArray() || json.Size() != 3)
            return false;
        *out = brain::Value::Float3(float(json[0].AsNumber()), float(json[1].AsNumber()),
                                    float(json[2].AsNumber()));
        return true;
    default: return false;
    }
}

int
Fail(const std::string &why)
{
    std::fprintf(stderr, "brainxlateRefTrace: %s\n", why.c_str());
    return 1;
}

} // namespace

int
main(int argc, char **argv)
{
    if (argc != 6)
        return Fail("usage: brainxlateRefTrace <stage> <brain> <rig table|-> "
                    "<input.json> <trace.json>");
    std::string error;
    if (!brainLoader::RegisterSchemaPlugin({BRAINXLATE_SOURCE_PLUGIN_DIR}, &error))
        return Fail(error);
    const UsdStageRefPtr stage = UsdStage::Open(argv[1]);
    if (!stage)
        return Fail(std::string("cannot open ") + argv[1]);
    std::unique_ptr<brainLoader::TableResolver> resolver;
    if (std::string(argv[3]) != "-") {
        resolver = brainLoader::TableResolver::Open(argv[3], &error);
        if (!resolver)
            return Fail(error);
    }
    brain::BrainDesc desc;
    brainLoader::BrainPaths paths;
    std::vector<brainLoader::LoadDiagnostic> diagnostics;
    if (!brainLoader::LoadBrain(stage, SdfPath(argv[2]), resolver.get(), &desc,
                                &diagnostics, &paths)) {
        for (const auto &d : diagnostics)
            std::fprintf(stderr, "%s\n", brainLoader::FormatDiagnostic(d).c_str());
        return Fail("the brain did not load");
    }
    auto program = std::make_shared<brain::Program>();
    if (!brainLoader::CompileBrain(desc, paths, program.get(), &diagnostics)) {
        for (const auto &d : diagnostics)
            std::fprintf(stderr, "%s\n", brainLoader::FormatDiagnostic(d).c_str());
        return Fail("the brain did not compile");
    }
    RecordingHost host;
    std::unique_ptr<brain::Brain> instance =
        brain::Brain::Create(program, &host, &error);
    if (!instance)
        return Fail(error);
    const brain::Program &p = *program;

    std::string text;
    Json input;
    if (!ReadFile(argv[4], &text) || !brainXlate::ParseJson(text, &input, &error))
        return Fail(std::string("cannot read ") + argv[4] + ": " + error);

    // The pushing source: named, else the highest-priority one that is
    // enabled and fed by no mind.
    uint32_t source = brain::kNone;
    const std::string sourceLabel = input.Get("source").AsString();
    for (uint32_t s = 0; s < desc.sources.size(); ++s) {
        const auto &sd = desc.sources[s];
        if (!sourceLabel.empty()) {
            if (sd.label == sourceLabel)
                source = s;
        } else if (sd.enabled && !sd.upstream &&
                   (source == brain::kNone ||
                    sd.priority > desc.sources[source].priority)) {
            source = s;
        }
    }

    const auto channelOf = [&](const std::string &label) {
        for (uint32_t c = 0; c < p.channels.size(); ++c)
            if (desc.channels[c].label == label)
                return c;
        return brain::kNone;
    };
    const auto tapOf = [&](const std::string &slotLabel) {
        for (uint32_t t = 0; t < desc.taps.size(); ++t)
            if (desc.taps[t].slot < desc.slots.size() &&
                desc.slots[desc.taps[t].slot].label == slotLabel)
                return t;
        return brain::kNone;
    };

    Json trace = Json::Object();
    trace.Set("trace", Json::Int(1));
    trace.Set("brain", Json::String(desc.label));
    trace.Set("producer", Json::String("brainRuntime"));
    Json ticks = Json::Array();
    const int64_t count = int64_t(input.Get("ticks").AsNumber());
    for (int64_t t = 1; t <= count; ++t) {
        for (const Json &step : input.Get("steps").Items()) {
            if (t < int64_t(step.Get("from").AsNumber()) ||
                t > int64_t(step.Get("to").AsNumber()))
                continue;
            const Json &channels = step.Get("channels");
            for (size_t k = 0; k < channels.Keys().size(); ++k) {
                const uint32_t c = channelOf(channels.Keys()[k]);
                if (c == brain::kNone)
                    return Fail("no channel " + channels.Keys()[k]);
                brain::Value value;
                if (!ToValue(channels[k], p.channels[c].type, &value))
                    return Fail("bad value for channel " + channels.Keys()[k]);
                if (source == brain::kNone ||
                    !instance->PushInput(c, source, value))
                    return Fail("cannot push channel " + channels.Keys()[k]);
            }
            const Json &slots = step.Get("slots");
            for (size_t k = 0; k < slots.Keys().size(); ++k) {
                const uint32_t tap = tapOf(slots.Keys()[k]);
                if (tap == brain::kNone)
                    return Fail("slot " + slots.Keys()[k] + " is fed by no tap");
                brain::Value value;
                const brain::ValueType type = desc.slots[desc.taps[tap].slot].type;
                if (!ToValue(slots[k], type, &value) || !instance->FeedTap(tap, value))
                    return Fail("cannot feed slot " + slots.Keys()[k]);
            }
        }
        host.events.clear();
        host.moved = false;
        host.velocity[0] = host.velocity[1] = host.velocity[2] = 0;
        instance->Tick();

        Json tick = Json::Object();
        tick.Set("t", Json::Int(t));
        std::string leaf;
        uint32_t machine = p.entryMachine;
        for (int depth = 0; machine != brain::kNone && depth < 64; ++depth) {
            const uint32_t s = instance->GetActiveState(machine);
            if (s == brain::kNone)
                break;
            leaf = p.states[s].label;
            machine = p.states[s].childMachine;
        }
        tick.Set("state", Json::String(leaf));
        Json layers = Json::Object();
        for (size_t o = 0; o < p.outputs.size(); ++o) {
            const brain::OutputDef &od = p.outputs[o];
            if (od.kind != brain::OutputKind::LayerDrive)
                continue;
            const uint32_t in = od.rigInput != brain::kNone ? od.rigInput
                                                            : od.clipWeightInput;
            brain::Value value;
            const double weight =
                in != brain::kNone && instance->GetLastRigWrite(in, &value)
                    ? double(value.f[0])
                    : 0.0;
            layers.Set(od.label, Json::Number(weight));
        }
        tick.Set("layers", layers);
        Json events = Json::Array();
        for (const auto &event : host.events) {
            Json item = Json::Array();
            item.Push(Json::String(p.outputs[event.first].label));
            item.Push(Json::String(event.second == brain::EventPhase::Fire
                                       ? "fire"
                                       : event.second == brain::EventPhase::Open
                                             ? "open"
                                             : "close"));
            events.Push(item);
        }
        tick.Set("events", events);
        Json velocity = Json::Array();
        for (int k = 0; k < 3; ++k)
            velocity.Push(Json::Number(double(host.velocity[k])));
        tick.Set("velocity", velocity);
        ticks.Push(tick);
    }
    trace.Set("ticks", ticks);
    std::ofstream out(argv[5], std::ios::binary | std::ios::trunc);
    out << trace.Write(true);
    return out ? 0 : Fail(std::string("cannot write ") + argv[5]);
}
