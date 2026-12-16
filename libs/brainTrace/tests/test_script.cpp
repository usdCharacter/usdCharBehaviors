/// The input script: its grammar, its refusals with line numbers, and a
/// scripted recording that verifies and holds what the script fed.

#include "traceTestUtil.h"

#include "brainTrace/script.h"

using namespace traceTest;

namespace {

bool
Refused(const Program &program, const std::string &text, const std::string &expected)
{
    InputScript script;
    std::string error;
    if (ParseInputScript(text, program, &script, &error)) {
        std::fprintf(stderr, "accepted: %s", text.c_str());
        return false;
    }
    if (error.find(expected) == std::string::npos) {
        std::fprintf(stderr, "'%s' does not hold '%s'\n", error.c_str(), expected.c_str());
        return false;
    }
    return true;
}

void
TestGrammar()
{
    const std::shared_ptr<const Program> program = Sink::Build();
    const Program &p = *program;
    InputScript script;
    std::string error;
    const char *text =
        "# a comment\n"
        "tick 1 push move 0.5 -0.25\n"
        "tick 1 push 2 0.75 source1   # by index, with a source\n"
        "tick 2 push jump true\n"
        "tick 2 tap tap1 -1.5\n"
        "tick 3 drag 99 float 0.5\n"
        "tick 3 drag 1 float3 1 2 3\n"
        "tick 5 sensor sight 4.5 0.75\n"
        "tick 6 release 99\n"
        "tick 7 enable source3 on\n"
        "tick 10 sensor 0 none\n"
        "end 12\n";
    CHECK_MSG(ParseInputScript(text, p, &script, &error), "%s", error.c_str());
    CHECK(script.endTick == 12 && script.commands.size() == 10);
    const ScriptCommand &push = script.commands[1];
    CHECK(push.kind == ScriptCommand::Kind::Push && push.index == 2 && push.source == 1 &&
          push.value == Value::Float(0.75f) && push.line == 3);
    CHECK(script.commands[0].value == Value::Float2(0.5f, -0.25f));
    CHECK(script.commands[2].value == Value::Event(true));
    CHECK(script.commands[4].kind == ScriptCommand::Kind::Drag &&
          script.commands[4].index == 99);
    CHECK(script.commands[5].value == Value::Float3(1, 2, 3));
    CHECK(script.commands[6].kind == ScriptCommand::Kind::Sensor &&
          script.commands[6].confidence == 0.75f);
    CHECK(script.commands[8].kind == ScriptCommand::Kind::Enable && script.commands[8].on);
    CHECK(script.commands[9].kind == ScriptCommand::Kind::SensorNone);

    CHECK(ParseInputScript("tick 4 push aim 1\n", p, &script, &error) &&
          script.endTick == 4);
    CHECK(Refused(p, "tick 0 push aim 1\n", "line 1"));
    CHECK(Refused(p, "\n\ntick 2 push aim\n", "line 3: a float value needs 1"));
    CHECK(Refused(p, "tick 2 push nothing 1\n", "channel"));
    CHECK(Refused(p, "tick 2 push status 1\n", "Out channel"));
    CHECK(Refused(p, "tick 2 push aim 1 nobody\n", "not a source"));
    CHECK(Refused(p, "tick 2 push aim 1 source0 extra\n", "unexpected"));
    CHECK(Refused(p, "tick 2 push aim nan\n", "finite"));
    CHECK(Refused(p, "tick 2 push jump maybe\n", "true, false"));
    CHECK(Refused(p, "tick 3 push aim 1\ntick 2 push aim 1\n", "line 2: tick 2 comes after"));
    CHECK(Refused(p, "end 3\ntick 4 push aim 1\n", "after end"));
    CHECK(Refused(p, "end 3\nend 4\n", "second"));
    CHECK(Refused(p, "tick 2 jump\n", "unknown command"));
    CHECK(Refused(p, "tick 2 drag 1 vector 1\n", "drag <rigInput>"));
    CHECK(Refused(p, "tick 2 enable source0 maybe\n", "enable"));
    CHECK(Refused(p, "tick 2 sensor sight\n", "needs 1"));
    CHECK(Refused(p, "push aim 1\n", "expected 'tick"));
}

void
TestRecord()
{
    const std::shared_ptr<const Program> program = Sink::Build();
    std::string script =
        "tick 1 push move 0.5 0.5\n"
        "tick 1 tap tap0 true\n"
        "tick 2 push jump 1\n"
        "tick 3 tap tap1 -2\n"
        "tick 4 drag 99 float 0.25\n"
        "tick 9 release 99\n"
        "tick 10 sensor sight 3.5 0.5\n"
        "tick 11 enable source3 on\n"
        "tick 12 push aim 0.9 source3\n"
        "end 40\n";
    InputScript parsed;
    std::string error;
    CHECK(ParseInputScript(script, *program, &parsed, &error));
    TraceOptions options;
    options.keyframeInterval = 8;
    TraceMemoryOutput out;
    CHECK_MSG(RecordScript(program, parsed, options, &out, &error), "%s", error.c_str());
    TraceReader reader = OpenOrDie(out.bytes, program);
    CHECK(reader.GetFirstTick() == 0 && reader.GetLastTick() == 40);
    const VerifyReport report = VerifyTrace(reader, program);
    CHECK_MSG(report.ok, "%s", report.first.message.c_str());

    // The sensor is queried every 5 ticks: tick 10 takes the answer, and
    // it lands in the result slot (slot 7) on tick 11.
    TraceState state;
    CHECK(reader.Seek(10, &state));
    bool answered = false;
    for (const InputEvent &e : state.frame.inputs)
        answered = answered || (e.kind == InputEvent::Kind::SensorAnswer &&
                                e.value == Value::Float(3.5f));
    CHECK(answered);
    CHECK(reader.Seek(11, &state) && state.slots[7] == Value::Float(3.5f));
    CHECK(reader.Seek(12, &state));
    bool enabled = false;
    for (const InputEvent &e : state.frame.inputs)
        enabled = enabled || (e.kind == InputEvent::Kind::Input && e.source == 3);
    CHECK(enabled);

    // Recording the same script twice gives the same bytes.
    TraceMemoryOutput again;
    CHECK(RecordScript(program, parsed, options, &again, &error));
    CHECK(again.bytes == out.bytes);

    // An input the brain refuses names its line.
    InputScript refused;
    CHECK(ParseInputScript("tick 2 push aim 1 source3\n", *program, &refused, &error));
    TraceMemoryOutput ignored;
    CHECK(!RecordScript(program, refused, options, &ignored, &error));
    CHECK_MSG(error.find("line 1: the brain refused the push") != std::string::npos, "%s",
              error.c_str());
}

} // namespace

int
main()
{
    TestGrammar();
    TestRecord();
    return Finish("brainTraceScript");
}
