#include "brainTrace/script.h"

#include <cerrno>
#include <cmath>
#include <cstdlib>

namespace brain {

namespace {

bool
Fail(std::string *error, const std::string &why)
{
    if (error)
        *error = why;
    return false;
}

std::vector<std::string>
Tokens(const std::string &line)
{
    std::vector<std::string> tokens;
    size_t k = 0;
    while (k < line.size()) {
        while (k < line.size() && (line[k] == ' ' || line[k] == '\t' || line[k] == '\r'))
            ++k;
        if (k >= line.size() || line[k] == '#')
            break;
        const size_t start = k;
        while (k < line.size() && line[k] != ' ' && line[k] != '\t' && line[k] != '\r' &&
               line[k] != '#')
            ++k;
        tokens.push_back(line.substr(start, k - start));
    }
    return tokens;
}

bool
ParseUnsigned(const std::string &text, uint64_t *value)
{
    if (text.empty() || text.size() > 19)
        return false;
    uint64_t v = 0;
    for (const char c : text) {
        if (c < '0' || c > '9')
            return false;
        v = v * 10 + uint64_t(c - '0');
    }
    *value = v;
    return true;
}

bool
ParseFloat(const std::string &text, float *value)
{
    if (text.empty())
        return false;
    errno = 0;
    char *end = nullptr;
    const float v = std::strtof(text.c_str(), &end);
    if (end != text.c_str() + text.size() || errno == ERANGE || !std::isfinite(v))
        return false;
    *value = v;
    return true;
}

bool
ParseInt(const std::string &text, int32_t *value)
{
    const bool negative = !text.empty() && text[0] == '-';
    uint64_t v = 0;
    if (!ParseUnsigned(negative ? text.substr(1) : text, &v) ||
        v > (negative ? uint64_t(2147483648u) : uint64_t(2147483647u)))
        return false;
    *value = negative ? int32_t(-int64_t(v)) : int32_t(v);
    return true;
}

bool
ParseTypeName(const std::string &text, ValueType *type)
{
    for (uint8_t t = 0; t < kValueTypeCount; ++t) {
        if (text == ValueTypeName(ValueType(t))) {
            *type = ValueType(t);
            return true;
        }
    }
    return false;
}

/// Reads a value of \p type from tokens[*at...]; advances *at.
bool
ParseValue(const std::vector<std::string> &tokens, size_t *at, ValueType type,
           Value *value, std::string *why)
{
    Value v = Value::Zero(type);
    const int floats = ValueTypeFloatCount(type);
    const size_t need = floats ? size_t(floats) : 1;
    if (tokens.size() - *at < need) {
        *why = std::string("a ") + ValueTypeName(type) + " value needs " +
               std::to_string(need) + " component(s)";
        return false;
    }
    if (floats == 0) {
        const std::string &t = tokens[*at];
        if (type == ValueType::Int) {
            if (!ParseInt(t, &v.i)) {
                *why = "'" + t + "' is not an int";
                return false;
            }
        } else if (t == "true" || t == "1") {
            v.i = 1;
        } else if (t == "false" || t == "0") {
            v.i = 0;
        } else {
            *why = "'" + t + "' is not true, false, 1 or 0";
            return false;
        }
    } else {
        for (int k = 0; k < floats; ++k) {
            if (!ParseFloat(tokens[*at + size_t(k)], &v.f[k])) {
                *why = "'" + tokens[*at + size_t(k)] + "' is not a finite float";
                return false;
            }
        }
    }
    *at += need;
    *value = v;
    return true;
}

/// An index given as digits, or the first entry whose label matches.
template <class Table>
bool
Lookup(const std::string &text, const Table &table, uint32_t *index)
{
    uint64_t v = 0;
    if (ParseUnsigned(text, &v)) {
        if (v >= table.size())
            return false;
        *index = uint32_t(v);
        return true;
    }
    for (size_t k = 0; k < table.size(); ++k) {
        if (table[k].label == text) {
            *index = uint32_t(k);
            return true;
        }
    }
    return false;
}

} // namespace

bool
ParseInputScript(const std::string &text, const Program &program, InputScript *script,
                 std::string *error)
{
    InputScript out;
    bool haveEnd = false;
    uint64_t lastTick = 0;
    size_t lineNumber = 0;
    size_t start = 0;
    while (start <= text.size()) {
        size_t end = text.find('\n', start);
        if (end == std::string::npos)
            end = text.size();
        const std::string line = text.substr(start, end - start);
        start = end + 1;
        ++lineNumber;
        const std::vector<std::string> t = Tokens(line);
        if (t.empty())
            continue;
        const std::string where = "line " + std::to_string(lineNumber) + ": ";
        uint64_t tick = 0;
        if (t[0] == "end") {
            if (t.size() != 2 || !ParseUnsigned(t[1], &tick))
                return Fail(error, where + "expected 'end <tick>'");
            if (haveEnd)
                return Fail(error, where + "a second 'end'");
            if (tick < lastTick)
                return Fail(error, where + "end " + std::to_string(tick) +
                                       " comes before tick " + std::to_string(lastTick));
            haveEnd = true;
            out.endTick = tick;
            continue;
        }
        if (t[0] != "tick" || t.size() < 3 || !ParseUnsigned(t[1], &tick) || tick == 0)
            return Fail(error, where + "expected 'tick <N> <command> ...' with N >= 1, "
                                       "or 'end <N>'");
        if (haveEnd && tick > out.endTick)
            return Fail(error, where + "tick " + std::to_string(tick) + " is after end " +
                                   std::to_string(out.endTick));
        if (tick < lastTick)
            return Fail(error, where + "tick " + std::to_string(tick) +
                                   " comes after tick " + std::to_string(lastTick));
        lastTick = tick;

        ScriptCommand c;
        c.tick = tick;
        c.line = lineNumber;
        const std::string &verb = t[2];
        size_t at = 4;
        std::string why;
        if (verb == "push") {
            c.kind = ScriptCommand::Kind::Push;
            if (t.size() < 4 || !Lookup(t[3], program.channels, &c.index))
                return Fail(error, where + "push needs a channel label or index");
            if (program.channels[c.index].direction != ChannelDirection::In)
                return Fail(error, where + "channel '" + t[3] + "' is an Out channel");
            if (!ParseValue(t, &at, program.channels[c.index].type, &c.value, &why))
                return Fail(error, where + why);
            if (at < t.size() && !Lookup(t[at++], program.sources, &c.source))
                return Fail(error, where + "'" + t[at - 1] + "' is not a source");
        } else if (verb == "tap") {
            c.kind = ScriptCommand::Kind::Tap;
            if (t.size() < 4 || !Lookup(t[3], program.taps, &c.index))
                return Fail(error, where + "tap needs a tap label or index");
            const ValueType type = program.slots[program.taps[c.index].slot].type;
            if (!ParseValue(t, &at, type, &c.value, &why))
                return Fail(error, where + why);
        } else if (verb == "drag") {
            c.kind = ScriptCommand::Kind::Drag;
            uint64_t input = 0;
            ValueType type = ValueType::Float;
            if (t.size() < 5 || !ParseUnsigned(t[3], &input) || input > 0xfffffffeu ||
                !ParseTypeName(t[4], &type))
                return Fail(error, where + "expected 'drag <rigInput> <type> <value...>'");
            c.index = uint32_t(input);
            at = 5;
            if (!ParseValue(t, &at, type, &c.value, &why))
                return Fail(error, where + why);
        } else if (verb == "release") {
            c.kind = ScriptCommand::Kind::Release;
            uint64_t input = 0;
            if (t.size() != 4 || !ParseUnsigned(t[3], &input) || input > 0xfffffffeu)
                return Fail(error, where + "expected 'release <rigInput>'");
            c.index = uint32_t(input);
        } else if (verb == "sensor") {
            if (t.size() < 4 || !Lookup(t[3], program.sensors, &c.index))
                return Fail(error, where + "sensor needs a sensor label or index");
            if (t.size() == 5 && t[4] == "none") {
                c.kind = ScriptCommand::Kind::SensorNone;
            } else {
                c.kind = ScriptCommand::Kind::Sensor;
                const ValueType type =
                    program.slots[program.sensors[c.index].resultSlot].type;
                if (!ParseValue(t, &at, type, &c.value, &why))
                    return Fail(error, where + why);
                if (at < t.size() && !ParseFloat(t[at++], &c.confidence))
                    return Fail(error, where + "'" + t[at - 1] +
                                           "' is not a finite confidence");
            }
        } else if (verb == "enable") {
            c.kind = ScriptCommand::Kind::Enable;
            if (t.size() != 5 || !Lookup(t[3], program.sources, &c.index) ||
                (t[4] != "on" && t[4] != "off"))
                return Fail(error, where + "expected 'enable <source> on|off'");
            c.on = t[4] == "on";
        } else {
            return Fail(error, where + "unknown command '" + verb +
                                   "' (push, tap, drag, release, sensor, enable)");
        }
        if (at < t.size() && c.kind != ScriptCommand::Kind::Release &&
            c.kind != ScriptCommand::Kind::Enable &&
            c.kind != ScriptCommand::Kind::SensorNone)
            return Fail(error, where + "unexpected '" + t[at] + "'");
        out.commands.push_back(c);
    }
    if (!haveEnd)
        out.endTick = lastTick;
    *script = std::move(out);
    return true;
}

bool
ScriptHost::SetRigInput(uint32_t input, uint8_t hostKind, const void *data)
{
    (void)input;
    (void)hostKind;
    (void)data;
    return true;
}

bool
ScriptHost::ResetRigInput(uint32_t input)
{
    (void)input;
    return true;
}

void
ScriptHost::CommitRigInputs()
{
}

void
ScriptHost::EmitEvent(uint32_t output, EventPhase phase, const Value *payload,
                      size_t payloadCount)
{
    (void)output;
    (void)phase;
    (void)payload;
    (void)payloadCount;
}

void
ScriptHost::MoveCapsule(const float velocity[3], float dt)
{
    (void)velocity;
    (void)dt;
}

bool
ScriptHost::QuerySensor(uint32_t sensor, Value *result, float *confidence)
{
    for (const ScriptCommand &c : _script->commands) {
        if (c.tick != now || c.index != sensor)
            continue;
        if (c.kind == ScriptCommand::Kind::SensorNone)
            return false;
        if (c.kind == ScriptCommand::Kind::Sensor) {
            *result = c.value;
            *confidence = c.confidence;
            return true;
        }
    }
    return false;
}

bool
ApplyScriptTick(const InputScript &script, uint64_t tick, Brain *brain,
                std::string *error)
{
    for (const ScriptCommand &c : script.commands) {
        if (c.tick != tick)
            continue;
        bool ok = true;
        const char *what = "";
        switch (c.kind) {
        case ScriptCommand::Kind::Push:
            ok = brain->PushInput(c.index, c.source, c.value);
            what = "the push";
            break;
        case ScriptCommand::Kind::Tap:
            ok = brain->FeedTap(c.index, c.value);
            what = "the tap feed";
            break;
        case ScriptCommand::Kind::Drag:
            ok = brain->PushDrag(c.index, c.value, true);
            what = "the drag";
            break;
        case ScriptCommand::Kind::Release:
            ok = brain->PushDrag(c.index, Value(), false);
            what = "the release";
            break;
        case ScriptCommand::Kind::Enable:
            ok = brain->SetSourceEnabled(c.index, c.on);
            what = "the source switch";
            break;
        case ScriptCommand::Kind::Sensor:
        case ScriptCommand::Kind::SensorNone:
            break;
        }
        if (!ok)
            return Fail(error, "line " + std::to_string(c.line) + ": the brain refused " +
                                   what + " (see Brain::PushInput, PushDrag, FeedTap)");
    }
    return true;
}

bool
RecordScript(std::shared_ptr<const Program> program, const InputScript &script,
             const TraceOptions &options, TraceOutput *out, std::string *error)
{
    if (!program)
        return Fail(error, "no program");
    ScriptHost scriptHost(&script);
    TraceHost traceHost(&scriptHost);
    const uint64_t seed = options.useSeed ? options.seed : program->seed;
    std::string why;
    std::unique_ptr<Brain> brain = Brain::Create(program, &traceHost, seed, &why);
    if (!brain)
        return Fail(error, "cannot create the brain: " + why);
    TraceRecorder recorder;
    TraceOptions attach = options;
    attach.useSeed = true;
    attach.seed = seed;
    if (!recorder.Attach(brain.get(), &traceHost, attach, error) ||
        !recorder.StartStream(out, error))
        return false;
    for (uint64_t tick = 1; tick <= script.endTick; ++tick) {
        if (!ApplyScriptTick(script, tick, brain.get(), error))
            return false;
        scriptHost.now = tick;
        recorder.Tick();
        if (tick % options.keyframeInterval == 0 && !recorder.Drain(error))
            return false;
    }
    return recorder.FinishStream(error);
}

} // namespace brain
