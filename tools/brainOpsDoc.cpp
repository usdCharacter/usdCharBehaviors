/// brainOpsDoc: prints the built-in brain op table as Markdown, straight
/// from the op registry. docs/ops.md holds its output between two marker
/// lines; the ctest docsOpsTableCurrent regenerates and compares, and the
/// build target updateOpsDoc rewrites the document. USD-free.
///
/// Names, versions, inputs, defaults, outputs, state and the cycle flag
/// come from the registered OpInfo. The one-line note per op is kept here,
/// since OpInfo carries no description; an op without a note prints an
/// empty cell, and the tool fails when a note names an op the registry
/// does not hold, so a renamed op cannot keep a stale note.

#include "brainOps/ops.h"

#include <cstdio>
#include <cstring>
#include <string>

namespace {

struct Note {
    const char *op;
    const char *text;
};

const Note kNotes[] = {
    {"math.add", "`a + b`"},
    {"math.sub", "`a - b`"},
    {"math.mul", "`a * b`"},
    {"math.div", "`a / b`; 0 when `b` is 0"},
    {"math.min", "the smaller of `a` and `b`"},
    {"math.max", "the larger of `a` and `b`"},
    {"math.abs", "magnitude of `a`"},
    {"math.neg", "`-a`"},
    {"math.clamp", "`a` limited to [`min`, `max`]"},
    {"math.lerp", "`a + (b - a) * t`; `t` is not clamped"},
    {"math.select", "`a` when `condition`, else `b`"},
    {"vec.length2", "Euclidean length"},
    {"vec.length3", "Euclidean length"},
    {"vec.make2", "(`x`, `y`)"},
    {"vec.make3", "(`x`, `y`, `z`)"},
    {"vec.break2", "the two components"},
    {"vec.break3", "the three components: a float3 split across three per-avar bindings"},
    {"vec.scale2", "`a * b`, per component"},
    {"vec.scale3", "`a * b`, per component"},
    {"vec.add3", "`a + b`, per component"},
    {"compare.less", "`a < b`"},
    {"compare.lessEqual", "`a <= b`"},
    {"compare.greater", "`a > b`"},
    {"compare.greaterEqual", "`a >= b`"},
    {"compare.equal", "`a == b`, exact"},
    {"compare.notEqual", "`a != b`, exact"},
    {"bool.and", "`a and b`"},
    {"bool.or", "`a or b`"},
    {"bool.xor", "exactly one of `a`, `b`"},
    {"bool.not", "`not a`"},
    {"bool.fromEvent", "true on the tick the event fires"},
    {"timer.elapsed",
     "seconds `a` has been true, counted in ticks (one tick's worth on the "
     "first true tick); 0 while false. The count saturates, it does not wrap"},
    {"edge.rising", "true for one tick when `a` goes false to true"},
    {"edge.falling", "true for one tick when `a` goes true to false"},
    {"bool.latch", "`set` turns it on, `reset` turns it off; `reset` wins"},
    {"delay.bool", "`a` of the previous tick; false on the first tick"},
    {"delay.float", "`a` of the previous tick; 0 on the first tick"},
    {"random.uniform",
     "uniform between `min` and `max`, a new value every tick; a pure function of "
     "seed, tick and node"},
    {"random.chance",
     "true with the given probability, drawn anew every tick; a pure "
     "function of seed, tick and node"},
    {"fresh.bool", nullptr},
    {"fresh.float", nullptr},
    {"fresh.float2", nullptr},
    {"fresh.float3", nullptr},
    {"confident.bool", nullptr},
    {"confident.float", nullptr},
    {"confident.float2", nullptr},
    {"confident.float3", nullptr},
    {"math.sin", "sine of `a` radians; deterministic: computed in double with "
                 "+ - * / and floor only, rounded once to float"},
    {"math.cos", "cosine of `a` radians; deterministic, as `math.sin`"},
    {"math.atan2", "angle of (`x`, `y`) in radians, in [-pi, pi]; 0 for "
                   "(0, 0); deterministic, as `math.sin`"},
    {"math.wrap", "`a` moved by whole periods of `max - min` into [`min`, "
                  "`max`), e.g. an angle into [-180, 180) or a phase into "
                  "[0, 1); `a` unchanged when `max <= min`"},
    {"rotation.integrate",
     "the orientation that `angularVelocity` (radians per second about the "
     "parent's x, y, z) turns to, tick by tick from no rotation, as rigExec "
     "XYZ Euler degrees (rx, ry, rz), R = Rz Ry Rx; rz is 0 at ry = +-90. "
     "Kept as a quaternion, so a ball rolls in any direction without its "
     "angles fighting; deterministic, as `math.sin`"},
};

const char *const kFreshNote =
    "true when the slot feeding `value` was written at most `maxAge` seconds "
    "ago; false for a slot never written; a wire or constant is always fresh";
const char *const kConfidentNote =
    "true when the confidence of the slot feeding `value` is at least `min`; "
    "a wire or constant has confidence 1";

const char *
NoteFor(const char *op)
{
    for (const Note &note : kNotes) {
        if (std::strcmp(note.op, op) != 0)
            continue;
        if (note.text)
            return note.text;
        return std::strncmp(op, "fresh.", 6) == 0 ? kFreshNote : kConfidentNote;
    }
    return "";
}

std::string
Number(float v)
{
    char text[32];
    std::snprintf(text, sizeof(text), "%g", double(v));
    return text;
}

std::string
ValueText(const brain::Value &v)
{
    using brain::ValueType;
    switch (v.type) {
    case ValueType::Bool: return v.i ? "true" : "false";
    case ValueType::Event: return v.i ? "fired" : "not fired";
    case ValueType::Int: return std::to_string(v.i);
    default: break;
    }
    const int n = brain::ValueTypeFloatCount(v.type);
    if (n == 1)
        return Number(v.f[0]);
    std::string text = "(";
    for (int k = 0; k < n; ++k) {
        if (k)
            text += ", ";
        text += Number(v.f[k]);
    }
    return text + ")";
}

} // namespace

int
main()
{
    int status = 0;
    for (const Note &note : kNotes) {
        if (!brain::FindOp(note.op)) {
            std::fprintf(stderr,
                         "brainOpsDoc: a note names op '%s', which the "
                         "registry does not hold; fix kNotes in "
                         "tools/brainOpsDoc.cpp\n",
                         note.op);
            status = 1;
        }
    }
    if (status)
        return status;

    const size_t count = brain::GetOpCount();
    std::printf("%zu ops. Limits: at most %d inputs and %d outputs per op.\n\n",
                count, brain::kOpMaxInputs, brain::kOpMaxOutputs);
    std::printf("| Op | Version | Inputs (name: type = default) | Outputs | "
                "State words | Notes |\n");
    std::printf("|---|---|---|---|---|---|\n");
    for (size_t i = 0; i < count; ++i) {
        const brain::OpInfo &op = *brain::GetOp(i);
        std::string inputs;
        for (int k = 0; k < op.inputCount; ++k) {
            if (k)
                inputs += "<br>";
            inputs += std::string("`") + (op.inputNames[k] ? op.inputNames[k] : "?") +
                      "`: " + brain::ValueTypeName(op.inputTypes[k]) + " = " +
                      ValueText(op.inputDefaults[k]);
        }
        std::string outputs;
        for (int k = 0; k < op.outputCount; ++k) {
            if (k)
                outputs += "<br>";
            outputs += std::string("`") + (op.outputNames[k] ? op.outputNames[k] : "?") +
                       "`: " + brain::ValueTypeName(op.outputTypes[k]);
        }
        std::string notes = NoteFor(op.name);
        if (op.breaksCycle)
            notes += notes.empty() ? "breaks cycles" : ". Breaks cycles";
        std::printf("| `%s` | %u | %s | %s | %u | %s |\n", op.name,
                    unsigned(op.version), inputs.c_str(), outputs.c_str(),
                    unsigned(op.stateWords), notes.c_str());
    }
    return 0;
}
