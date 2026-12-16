// braintrace: reads, checks and records .braintrace debugger recordings.
// USD-free. docs/trace.md has the file format and the command line.

#include "brainBinary/binary.h"
#include "brainTrace/reader.h"
#include "brainTrace/recorder.h"
#include "brainTrace/script.h"

#include <cinttypes>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

namespace {

using namespace brain;

const char kUsage[] =
    "usage: braintrace info <trace> [--program <p.brainexec>]\n"
    "       braintrace dump <trace> [--program <p.brainexec>] [--from <tick>]\n"
    "                       [--to <tick>] [--slots <a,b,...>] [--json]\n"
    "       braintrace verify <trace> [--program <p.brainexec>]\n"
    "       braintrace diff <a.braintrace> <b.braintrace> [--program <p.brainexec>]\n"
    "       braintrace record <p.brainexec> --script <script> -o <out.braintrace>\n"
    "                       [--keyframe <ticks>] [--seed <seed>] [--embed]\n"
    "       braintrace export <trace> (--csv | --json) [--program <p.brainexec>]\n"
    "                       [--from <tick>] [--to <tick>] [--slots <a,b,...>]\n"
    "                       [-o <file>]\n"
    "\n"
    "Reads, checks and records .braintrace debugger recordings (docs/trace.md).\n"
    "\n"
    "  info     the header, the frame and tick ranges, and any damage\n"
    "  dump     every frame as stable text (or JSON): the slots, states and out\n"
    "           channels that changed, the transitions fired, the inputs and the\n"
    "           host calls\n"
    "  verify   re-simulates the trace from its recorded inputs and reports the\n"
    "           first tick that differs (the determinism check)\n"
    "  diff     compares two traces and reports the first tick that differs\n"
    "  record   runs a brain headless from an input script and records it\n"
    "  export   slot values (and active states) per tick, for plotting\n"
    "\n"
    "  --program FILE  the .brainexec the trace was recorded with (labels,\n"
    "                  verify); default: the one the trace embeds\n"
    "  --from, --to    the first and last tick to print (inclusive)\n"
    "  --slots LIST    only these slots (labels or indices, comma-separated)\n"
    "  --keyframe N    record: a keyframe every N ticks (default 60)\n"
    "  --seed N        record: the instance seed (default: the program's)\n"
    "  --embed         record: carry the program in the trace\n"
    "\n"
    "Exit status: 0 ok, 1 failure (a divergence, a difference, an unreadable\n"
    "file, an input the brain refused), 2 usage.\n";

int
Usage(const std::string &why)
{
    std::fprintf(stderr, "braintrace: %s\n%s", why.c_str(), kUsage);
    return 2;
}

int
Error(const std::string &why)
{
    std::fprintf(stderr, "braintrace: %s\n", why.c_str());
    return 1;
}

struct Options {
    std::string command;
    std::vector<std::string> files;
    std::string program, script, output, slots;
    uint64_t from = 0, to = ~uint64_t(0);
    bool json = false, csv = false, embed = false, haveSeed = false;
    uint32_t keyframe = 60;
    uint64_t seed = 0;
};

bool
ParseNumber(const std::string &text, uint64_t *value)
{
    if (text.empty() || text.size() > 20)
        return false;
    uint64_t v = 0;
    for (const char c : text) {
        if (c < '0' || c > '9')
            return false;
        const uint64_t digit = uint64_t(c - '0');
        if (v > (~uint64_t(0) - digit) / 10)
            return false;
        v = v * 10 + digit;
    }
    *value = v;
    return true;
}

/// 0 when \p options is filled; otherwise the exit status.
int
Parse(int argc, char **argv, Options *options, bool *help)
{
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        const auto value = [&](std::string *out) {
            if (i + 1 >= argc)
                return false;
            *out = argv[++i];
            return true;
        };
        std::string text;
        uint64_t number = 0;
        if (arg == "-h" || arg == "--help") {
            *help = true;
            return 0;
        } else if (arg == "--program") {
            if (!value(&options->program))
                return Usage("--program needs a .brainexec file");
        } else if (arg == "--script") {
            if (!value(&options->script))
                return Usage("--script needs a file");
        } else if (arg == "-o") {
            if (!value(&options->output))
                return Usage("-o needs a file");
        } else if (arg == "--slots") {
            if (!value(&options->slots))
                return Usage("--slots needs a list of slots");
        } else if (arg == "--from") {
            if (!value(&text) || !ParseNumber(text, &options->from))
                return Usage("--from needs a tick");
        } else if (arg == "--to") {
            if (!value(&text) || !ParseNumber(text, &options->to))
                return Usage("--to needs a tick");
        } else if (arg == "--keyframe") {
            if (!value(&text) || !ParseNumber(text, &number) || number == 0 ||
                number > 0xffffffffu)
                return Usage("--keyframe needs a number of ticks of at least 1");
            options->keyframe = uint32_t(number);
        } else if (arg == "--seed") {
            if (!value(&text) || !ParseNumber(text, &options->seed))
                return Usage("--seed needs a number");
            options->haveSeed = true;
        } else if (arg == "--json") {
            options->json = true;
        } else if (arg == "--csv") {
            options->csv = true;
        } else if (arg == "--embed") {
            options->embed = true;
        } else if (!arg.empty() && arg[0] == '-') {
            return Usage("unknown option " + arg);
        } else if (options->command.empty()) {
            options->command = arg;
        } else {
            options->files.push_back(arg);
        }
    }
    const std::string &c = options->command;
    if (c.empty())
        return Usage("no command given");
    const size_t files = c == "diff" ? 2 : 1;
    if (c != "info" && c != "dump" && c != "verify" && c != "diff" && c != "record" &&
        c != "export")
        return Usage("unknown command " + c);
    if (options->files.size() != files)
        return Usage(c + " takes " + std::to_string(files) + " file" +
                     (files == 1 ? "" : "s"));
    if (c == "record" && (options->script.empty() || options->output.empty()))
        return Usage("record needs --script and -o");
    if (c == "export" && options->json == options->csv)
        return Usage("export needs exactly one of --csv and --json");
    if (options->from > options->to)
        return Usage("--from is after --to");
    return 0;
}

bool
ReadFile(const std::string &path, std::vector<uint8_t> *bytes, std::string *error)
{
    std::FILE *file = std::fopen(path.c_str(), "rb");
    if (!file) {
        *error = "cannot open " + path;
        return false;
    }
    uint8_t buffer[65536];
    size_t got = 0;
    while ((got = std::fread(buffer, 1, sizeof(buffer), file)) > 0)
        bytes->insert(bytes->end(), buffer, buffer + got);
    const bool failed = std::ferror(file) != 0;
    std::fclose(file);
    if (failed)
        *error = "reading " + path + " failed";
    return !failed;
}

std::shared_ptr<const Program>
LoadProgram(const std::string &path, std::string *error)
{
    std::vector<uint8_t> bytes;
    if (!ReadFile(path, &bytes, error))
        return nullptr;
    auto program = std::make_shared<Program>();
    std::string why;
    if (!ReadProgram(bytes.data(), bytes.size(), program.get(), &why)) {
        *error = path + ": " + why;
        return nullptr;
    }
    return program;
}

/// Opens \p path with --program when given (a mismatch is allowed only
/// for verify, which reports it).
bool
OpenTrace(const Options &options, const std::string &path, bool allowMismatch,
          TraceReader *reader, std::string *error)
{
    std::shared_ptr<const Program> program;
    if (!options.program.empty()) {
        program = LoadProgram(options.program, error);
        if (!program)
            return false;
    }
    if (!reader->OpenFile(path, program, error, allowMismatch)) {
        *error = path + ": " + *error;
        return false;
    }
    if (!reader->GetWarning().empty())
        std::fprintf(stderr, "braintrace: warning: %s: %s\n", path.c_str(),
                     reader->GetWarning().c_str());
    return true;
}

std::string
Hex64(uint64_t v)
{
    char text[24];
    std::snprintf(text, sizeof(text), "%016" PRIx64, v);
    return text;
}

std::string
Quoted(const std::string &label)
{
    return label.empty() ? std::string() : " \"" + label + "\"";
}

std::string
JsonString(const std::string &text)
{
    std::string out = "\"";
    for (const char c : text) {
        switch (c) {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\n': out += "\\n"; break;
        case '\t': out += "\\t"; break;
        default:
            if (uint8_t(c) < 0x20) {
                char esc[8];
                std::snprintf(esc, sizeof(esc), "\\u%04x", unsigned(uint8_t(c)));
                out += esc;
            } else {
                out += c;
            }
        }
    }
    return out + "\"";
}

/// A float as a JSON number, or a string for a NaN or an infinity.
std::string
JsonFloat(float f)
{
    if (std::isnan(f))
        return "\"nan\"";
    if (std::isinf(f))
        return f > 0 ? "\"inf\"" : "\"-inf\"";
    char text[48];
    std::snprintf(text, sizeof(text), "%.9g", double(f));
    return text;
}

std::string
JsonValue(const Value &v)
{
    std::string text = "{\"type\": " + JsonString(ValueTypeName(v.type)) + ", \"value\": ";
    const int floats = ValueTypeFloatCount(v.type);
    if (floats == 0)
        return text + std::to_string(v.i) + "}";
    text += "[";
    for (int k = 0; k < floats; ++k)
        text += (k ? ", " : "") + JsonFloat(v.f[k]);
    return text + "]}";
}

/// A float as a CSV cell: %.9g, or nan, inf, -inf.
std::string
CsvFloat(float f)
{
    if (std::isnan(f))
        return "nan";
    if (std::isinf(f))
        return f > 0 ? "inf" : "-inf";
    char text[48];
    std::snprintf(text, sizeof(text), "%.9g", double(f));
    return text;
}

std::string
Csv(const std::string &text)
{
    if (text.find_first_of(",\"\n") == std::string::npos)
        return text;
    std::string out = "\"";
    for (const char c : text)
        out += c == '"' ? std::string("\"\"") : std::string(1, c);
    return out + "\"";
}

/// Resolves --slots against the program's labels (or indices); all slots
/// when the list is empty.
bool
SelectSlots(const Options &options, const TraceReader &reader,
            std::vector<uint32_t> *slots, std::string *error)
{
    const uint32_t count = reader.GetHeader().slotCount;
    const Program *program = reader.GetProgram().get();
    slots->clear();
    if (options.slots.empty()) {
        for (uint32_t s = 0; s < count; ++s)
            slots->push_back(s);
        return true;
    }
    size_t start = 0;
    while (start <= options.slots.size()) {
        size_t end = options.slots.find(',', start);
        if (end == std::string::npos)
            end = options.slots.size();
        const std::string name = options.slots.substr(start, end - start);
        start = end + 1;
        if (name.empty())
            continue;
        uint64_t index = 0;
        bool found = false;
        if (ParseNumber(name, &index) && index < count) {
            slots->push_back(uint32_t(index));
            found = true;
        } else if (program) {
            for (uint32_t s = 0; s < program->slots.size() && s < count; ++s) {
                if (program->slots[s].label == name) {
                    slots->push_back(s);
                    found = true;
                    break;
                }
            }
        }
        if (!found) {
            *error = "no slot '" + name + "'" +
                     (program ? std::string() : " (no program for labels)");
            return false;
        }
    }
    return true;
}

std::string
SlotLabel(const Program *program, uint32_t slot)
{
    return program && slot < program->slots.size() ? program->slots[slot].label
                                                   : std::string();
}

int
Info(const Options &options)
{
    TraceReader reader;
    std::string error;
    if (!OpenTrace(options, options.files[0], true, &reader, &error))
        return Error(error);
    const TraceHeader &h = reader.GetHeader();
    std::printf("trace: %s\n", options.files[0].c_str());
    std::printf("format: %u\n", h.formatVersion);
    std::printf("program: %s (%s)", Hex64(h.programHash).c_str(),
                h.embeddedProgram.empty() ? "not embedded" : "embedded");
    if (reader.GetProgram())
        std::printf(", %s", reader.ProgramMatches() ? "the given program matches"
                                                    : "THE GIVEN PROGRAM DIFFERS");
    std::printf("\nseed: %" PRIu64 "\ntick rate: %.17g\nkeyframe interval: %u\n",
                h.seed, h.tickRate, h.keyframeInterval);
    std::printf("tables: slots %u, machines %u, states %u, transitions %u, channels %u,"
                " sources %u, taps %u, sensors %u, outputs %u\n",
                h.slotCount, h.machineCount, h.stateCount, h.transitionCount,
                h.channelCount, h.sourceCount, h.tapCount, h.sensorCount, h.outputCount);
    if (reader.GetFrameCount())
        std::printf("frames: %zu (keyframes %zu), ticks %" PRIu64 "..%" PRIu64 "\n",
                    reader.GetFrameCount(), reader.GetKeyframeCount(),
                    reader.GetFirstTick(), reader.GetLastTick());
    else
        std::printf("frames: 0\n");
    std::printf("bytes: %zu\n", reader.GetBytes().size());
    std::printf("complete: %s\n", reader.IsTruncated() ? "no (truncated)" : "yes");
    if (!reader.GetWarning().empty())
        std::printf("warning: %s\n", reader.GetWarning().c_str());
    return 0;
}

int
Dump(const Options &options)
{
    TraceReader reader;
    std::string error;
    if (!OpenTrace(options, options.files[0], false, &reader, &error))
        return Error(error);
    std::vector<uint32_t> slots;
    if (!SelectSlots(options, reader, &slots, &error))
        return Error(error);
    std::vector<uint8_t> wanted(reader.GetHeader().slotCount, 0);
    for (const uint32_t s : slots)
        wanted[s] = 1;
    const Program *p = reader.GetProgram().get();
    const auto label = [&](const auto &table, uint32_t k) {
        return p && k < table.size() ? Quoted(table[k].label) : std::string();
    };
    bool firstFrame = true;
    if (options.json)
        std::printf("{\"frames\": [");
    TraceFrame frame;
    for (size_t k = 0; k < reader.GetFrameCount(); ++k) {
        const uint64_t tick = reader.GetFrameTick(k);
        if (tick < options.from || tick > options.to)
            continue;
        if (!reader.GetFrame(k, &frame))
            return Error("the frame of tick " + std::to_string(tick) + " cannot be read");
        if (options.json) {
            std::string out = firstFrame ? "\n" : ",\n";
            firstFrame = false;
            out += "  {\"tick\": " + std::to_string(tick) + ", \"keyframe\": " +
                   (frame.keyframe ? "true" : "false") + ", \"seam\": " +
                   (frame.seam ? "true" : "false") + ",\n   \"slots\": [";
            bool first = true;
            for (const TraceSlotChange &c : frame.slots) {
                if (!wanted[c.slot])
                    continue;
                out += std::string(first ? "" : ", ") + "{\"slot\": " +
                       std::to_string(c.slot) + ", \"label\": " +
                       JsonString(SlotLabel(p, c.slot)) + ", \"value\": " +
                       JsonValue(c.value) + ", \"writeTick\": " +
                       std::to_string(c.meta.tick) + ", \"confidence\": " +
                       JsonFloat(c.meta.confidence) + ", \"source\": " +
                       (c.meta.source == kNone ? std::string("null")
                                               : std::to_string(c.meta.source)) +
                       "}";
                first = false;
            }
            out += "],\n   \"machines\": [";
            first = true;
            for (const TraceMachineChange &c : frame.machines) {
                out += std::string(first ? "" : ", ") + "{\"machine\": " +
                       std::to_string(c.machine) + ", \"state\": " +
                       (c.activeState == kNone ? std::string("null")
                                               : std::to_string(c.activeState)) +
                       ", \"blending\": " + (c.blending ? "true" : "false") + "}";
                first = false;
            }
            out += "],\n   \"outs\": [";
            first = true;
            for (const TraceOutChange &c : frame.outs) {
                out += std::string(first ? "" : ", ") + "{\"channel\": " +
                       std::to_string(c.channel) + ", \"value\": " + JsonValue(c.value) +
                       "}";
                first = false;
            }
            out += "],\n   \"fired\": [";
            for (size_t t = 0; t < frame.fired.size(); ++t)
                out += (t ? ", " : "") + std::to_string(frame.fired[t]);
            out += "],\n   \"inputs\": [";
            for (size_t t = 0; t < frame.inputs.size(); ++t)
                out += (t ? ", " : "") + JsonString(FormatInputEvent(frame.inputs[t]));
            out += "],\n   \"hostCalls\": [";
            for (size_t t = 0; t < frame.hostCalls.size(); ++t)
                out += (t ? ", " : "") + JsonString(FormatHostCall(frame.hostCalls[t]));
            out += "]";
            if (frame.keyframe)
                out += ",\n   \"snapshotBytes\": " + std::to_string(frame.snapshot.size()) +
                       ", \"carried\": " + std::to_string(frame.carried);
            out += "}";
            std::fputs(out.c_str(), stdout);
            continue;
        }
        std::printf("tick %" PRIu64 "%s%s\n", tick, frame.keyframe ? " keyframe" : "",
                    frame.seam ? " seam" : "");
        for (const TraceSlotChange &c : frame.slots) {
            if (!wanted[c.slot])
                continue;
            std::printf("  slot %u%s = %s (tick %" PRIu64 " confidence %.9g source %s)\n",
                        c.slot, p ? label(p->slots, c.slot).c_str() : "",
                        FormatTraceValue(c.value).c_str(), c.meta.tick,
                        double(c.meta.confidence),
                        c.meta.source == kNone ? "none"
                                               : std::to_string(c.meta.source).c_str());
        }
        for (const TraceMachineChange &c : frame.machines)
            std::printf("  machine %u%s -> %s%s%s\n", c.machine,
                        p ? label(p->machines, c.machine).c_str() : "",
                        c.activeState == kNone ? "none"
                                               : std::to_string(c.activeState).c_str(),
                        p && c.activeState != kNone ? label(p->states, c.activeState).c_str()
                                                    : "",
                        c.blending ? " blending" : "");
        for (const TraceOutChange &c : frame.outs)
            std::printf("  out %u%s = %s\n", c.channel,
                        p ? label(p->channels, c.channel).c_str() : "",
                        FormatTraceValue(c.value).c_str());
        for (const uint32_t t : frame.fired)
            std::printf("  fired %u%s\n", t, p ? label(p->transitions, t).c_str() : "");
        for (const InputEvent &e : frame.inputs)
            std::printf("  input %s\n", FormatInputEvent(e).c_str());
        for (const HostCall &c : frame.hostCalls)
            std::printf("  call %s\n", FormatHostCall(c).c_str());
        if (frame.keyframe)
            std::printf("  snapshot %zu bytes, carried %u\n", frame.snapshot.size(),
                        frame.carried);
    }
    if (options.json)
        std::printf("\n]}\n");
    return 0;
}

int
Verify(const Options &options)
{
    TraceReader reader;
    std::string error;
    if (!OpenTrace(options, options.files[0], true, &reader, &error))
        return Error(error);
    if (!reader.GetProgram())
        return Error(options.files[0] + ": the trace embeds no program; give --program");
    const VerifyReport report = VerifyTrace(reader, reader.GetProgram());
    if (!report.ok) {
        std::printf("diverged at tick %" PRIu64 " (%s): %s\n", report.first.tick,
                    DivergenceKindName(report.first.kind), report.first.message.c_str());
        if (!report.programMatches)
            std::printf("note: the program is not the one the trace was recorded with\n");
        return 1;
    }
    std::printf("ok: %" PRIu64 " ticks re-simulated from %" PRIu64
                " keyframe(s) of %zu frames; inputs, slots, states, fired transitions,"
                " out channels, host calls%s matched\n",
                report.ticksChecked, report.restores, reader.GetFrameCount(),
                report.programMatches ? " and snapshots" : "");
    if (!report.programMatches)
        std::printf("note: the program is not the one the trace was recorded with\n");
    if (reader.IsTruncated())
        std::printf("note: the trace is truncated; the frames it holds were verified\n");
    return 0;
}

int
Diff(const Options &options)
{
    TraceReader a, b;
    std::string error;
    if (!OpenTrace(options, options.files[0], false, &a, &error) ||
        !OpenTrace(options, options.files[1], true, &b, &error))
        return Error(error);
    const DiffReport report = DiffTraces(a, b);
    if (report.headersDiffer)
        std::printf("headers: %s\n", report.headerNote.c_str());
    if (report.first.kind != DivergenceKind::None) {
        std::printf("first difference at tick %" PRIu64 " (%s): %s\n", report.first.tick,
                    DivergenceKindName(report.first.kind), report.first.message.c_str());
        return 1;
    }
    std::printf("%s: %" PRIu64 " ticks compared (%" PRIu64 "..%" PRIu64 ")\n",
                report.identical ? "identical" : "same frames, different headers",
                report.ticksCompared, report.firstTick, report.lastTick);
    return report.identical ? 0 : 1;
}

int
Record(const Options &options)
{
    std::string error;
    std::shared_ptr<const Program> program = LoadProgram(options.files[0], &error);
    if (!program)
        return Error(error);
    std::vector<uint8_t> scriptBytes;
    if (!ReadFile(options.script, &scriptBytes, &error))
        return Error(error);
    InputScript script;
    if (!ParseInputScript(std::string(scriptBytes.begin(), scriptBytes.end()), *program,
                          &script, &error))
        return Error(options.script + ": " + error);
    TraceOptions traceOptions;
    traceOptions.keyframeInterval = options.keyframe;
    traceOptions.embedProgram = options.embed;
    traceOptions.useSeed = options.haveSeed;
    traceOptions.seed = options.seed;
    TraceFileOutput out;
    if (!out.Open(options.output, &error))
        return Error(error);
    if (!RecordScript(program, script, traceOptions, &out, &error)) {
        std::string ignored;
        out.Close(&ignored);
        return Error(options.script + ": " + error);
    }
    if (!out.Close(&error))
        return Error(error);
    std::printf("wrote %s: ticks 0..%" PRIu64 "\n", options.output.c_str(),
                script.endTick);
    return 0;
}

int
Export(const Options &options)
{
    TraceReader reader;
    std::string error;
    if (!OpenTrace(options, options.files[0], false, &reader, &error))
        return Error(error);
    std::vector<uint32_t> slots;
    if (!SelectSlots(options, reader, &slots, &error))
        return Error(error);
    const Program *p = reader.GetProgram().get();
    const TraceHeader &h = reader.GetHeader();

    // Columns: one per float component (name.x ...) or per integer slot,
    // then one per machine's active state.
    static const char *const axes[4] = {"x", "y", "z", "w"};
    std::vector<std::string> columns = {"tick"};
    TraceState state;
    if (reader.GetFrameCount() && !reader.Seek(reader.GetFirstTick(), &state))
        return Error("the first frame cannot be read");
    for (const uint32_t s : slots) {
        std::string name = SlotLabel(p, s);
        if (name.empty())
            name = "slot" + std::to_string(s);
        const ValueType type =
            p ? p->slots[s].type : (state.slots.empty() ? ValueType::Float : state.slots[s].type);
        const int floats = ValueTypeFloatCount(type);
        if (floats <= 1)
            columns.push_back(name);
        else
            for (int k = 0; k < floats; ++k)
                columns.push_back(name + "." + axes[k]);
    }
    for (uint32_t m = 0; m < h.machineCount; ++m) {
        std::string name = p && !p->machines[m].label.empty() ? p->machines[m].label
                                                               : "machine" + std::to_string(m);
        columns.push_back(name + ".state");
    }

    std::FILE *out = stdout;
    if (!options.output.empty()) {
        out = std::fopen(options.output.c_str(), "wb");
        if (!out)
            return Error("cannot open " + options.output + " for writing");
    }
    if (options.csv) {
        for (size_t k = 0; k < columns.size(); ++k)
            std::fprintf(out, "%s%s", k ? "," : "", Csv(columns[k]).c_str());
        std::fprintf(out, "\n");
    } else {
        std::fprintf(out, "{\"columns\": [");
        for (size_t k = 0; k < columns.size(); ++k)
            std::fprintf(out, "%s%s", k ? ", " : "", JsonString(columns[k]).c_str());
        std::fprintf(out, "],\n \"rows\": [");
    }
    bool firstRow = true;
    bool more = reader.GetFrameCount() > 0;
    for (; more; more = reader.Step(&state)) {
        if (state.tick < options.from)
            continue;
        if (state.tick > options.to)
            break;
        std::vector<std::string> cells = {std::to_string(state.tick)};
        for (const uint32_t s : slots) {
            const Value &v = state.slots[s];
            const ValueType type = p ? p->slots[s].type : v.type;
            const int floats = ValueTypeFloatCount(type);
            if (floats == 0)
                cells.push_back(std::to_string(v.i));
            for (int k = 0; k < floats; ++k)
                cells.push_back(options.csv ? CsvFloat(v.f[k]) : JsonFloat(v.f[k]));
        }
        for (uint32_t m = 0; m < h.machineCount; ++m)
            cells.push_back(state.activeStates[m] == kNone
                                ? std::string(options.csv ? "" : "null")
                                : std::to_string(state.activeStates[m]));
        if (options.csv) {
            for (size_t k = 0; k < cells.size(); ++k)
                std::fprintf(out, "%s%s", k ? "," : "", cells[k].c_str());
            std::fprintf(out, "\n");
        } else {
            std::fprintf(out, "%s\n  [", firstRow ? "" : ",");
            for (size_t k = 0; k < cells.size(); ++k)
                std::fprintf(out, "%s%s", k ? ", " : "", cells[k].c_str());
            std::fprintf(out, "]");
        }
        firstRow = false;
    }
    if (!options.csv)
        std::fprintf(out, "\n]}\n");
    if (out != stdout && std::fclose(out) != 0)
        return Error("writing " + options.output + " failed");
    return 0;
}

} // namespace

int
main(int argc, char **argv)
{
    Options options;
    bool help = false;
    const int status = Parse(argc, argv, &options, &help);
    if (help) {
        std::fputs(kUsage, stdout);
        return 0;
    }
    if (status)
        return status;
    if (options.command == "info")
        return Info(options);
    if (options.command == "dump")
        return Dump(options);
    if (options.command == "verify")
        return Verify(options);
    if (options.command == "diff")
        return Diff(options);
    if (options.command == "record")
        return Record(options);
    return Export(options);
}
