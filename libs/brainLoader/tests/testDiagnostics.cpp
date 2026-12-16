// Every diagnostic the walk reports, each from a small layer with one
// thing wrong: a valid brain (kBase) with one edit. With
// `--write <dir>` the layers are written out instead, with the rig table
// and an index, for the validator cross-check (crossCheckValidator.py).
#include "testSupport.h"

#include "brainLoader/rigResolver.h"

#include <pxr/base/tf/fileUtils.h>

#include <fstream>
#include <memory>

PXR_NAMESPACE_USING_DIRECTIVE
using namespace brain;
using namespace brainLoader;

namespace {

/// A small valid brain over a stand-in rig. Every case edits one line.
const char kBase[] = R"(#usda 1.0
(
    defaultPrim = "C"
)

def Xform "C"
{
    def "Rig"
    {
        def "Ctl"
        {
            custom double avars:tx = 0
        }
        def "Layer"
        {
        }
        def "Root"
        {
        }
        def "Foot"
        {
            custom bool outputs:contact
            custom bool outputs:unpublished
        }
        def "Clip"
        {
            uniform double rigExec:length = 2
            custom double inputs:time = 0
        }
        def "Space"
        {
            uniform double rigExec:length = 1
        }
        def "Orphan"
        {
            uniform double rigExec:length = 1
        }
        def Scope "Typed"
        {
            uniform double rigExec:length = 1
        }
        def "Inert"
        {
        }
        def "Spare"
        {
            custom float inputs:angle = 0
        }
        def "J"
        {
            custom float physics:lowerLimit = -90
            custom float physics:upperLimit = 90
            def "K"
            {
                custom double physics:lowerLimit = 0
                custom double physics:upperLimit = 150
                def "L"
                {
                }
            }
        }
    }

    def BrainRoot "Brain"
    {
        uniform double brain:tickRate = 60
        uniform int brain:formatVersion = 1
        rel brain:rig = </C/Rig>
        rel brain:entry = </C/Brain/Main>

        def BrainIntentSource "Player"
        {
            bool brain:enabled = true
        }

        def BrainIntentChannel "Move"
        {
            uniform token brain:valueType = "float2"
            uniform float2 brain:default = (0, 0)
            rel brain:slot = </C/Brain/Mem.slot:move>
        }

        def BrainIntentChannel "Go"
        {
            uniform token brain:valueType = "bool"
            rel brain:slot = </C/Brain/Mem.slot:go>
        }

        def BrainBlackboard "Mem"
        {
            float2 slot:move = (0, 0)
            bool slot:go = false
            bool slot:contact = false
            float slot:speed = 0
            float slot:speed.connect = </C/Brain/Len.outputs:result>
        }

        def BrainLogicNode "Len"
        {
            uniform token brain:op = "vec.length2"
            float2 inputs:a.connect = </C/Brain/Mem.slot:move>
            float outputs:result
        }

        def BrainLogicNode "Fast"
        {
            uniform token brain:op = "compare.greater"
            float inputs:a.connect = </C/Brain/Len.outputs:result>
            float inputs:b = 0.5
            bool outputs:result
        }

        def BrainLogicNode "Grounded"
        {
            uniform token brain:op = "bool.and"
            bool inputs:a.connect = </C/Brain/Mem.slot:contact>
            bool inputs:b.connect = </C/Brain/Mem.slot:go>
            bool outputs:result
        }

        def BrainStateMachine "Main"
        {
            rel brain:initial = </C/Brain/Main/Idle>

            def BrainState "Idle"
            {
                def BrainTransition "ToRun"
                {
                    rel brain:to = </C/Brain/Main/Run>
                    rel brain:guard = </C/Brain/Fast.outputs:result>
                }
            }

            def BrainState "Run"
            {
                rel brain:onEnter = </C/Brain/Drive>

                def BrainTransition "ToIdle"
                {
                    rel brain:to = </C/Brain/Main/Idle>
                    rel brain:guard = </C/Brain/Grounded.outputs:result>
                }
            }
        }

        def BrainRigBinding "Bind"
        {
            rel brain:source = </C/Brain/Mem.slot:speed>
            rel brain:target = </C/Rig/Ctl.avars:tx>
            uniform token brain:targetKind = "hostInput"
        }

        def BrainLayerDrive "Drive"
        {
            rel brain:layer = </C/Rig/Layer>
        }

        def BrainTapBinding "Tap"
        {
            rel brain:tap = </C/Rig/Foot.outputs:contact>
            rel brain:slot = </C/Brain/Mem.slot:contact>
        }

        def BrainEvent "Ev"
        {
            rel brain:trigger = </C/Brain/Fast.outputs:result>
        }
    }
}
)";

const char kTable[] = R"({
  "rigTable": 1,
  "inputs": [
    { "name": "/C/Rig/Ctl.avars:tx", "kind": "double" },
    { "name": "/C/Rig/Layer.rigExec:influence", "kind": "float" },
    { "name": "/C/Rig/Root.posed:space", "kind": "matrix4d" },
    { "name": "/C/Rig/Clip.inputs:time", "kind": "double" },
    { "name": "/C/Rig/Clip.inputs:weight", "kind": "double" },
    { "name": "/C/Rig/Space.inputs:time", "kind": "double" },
    { "name": "/C/Rig/Space.inputs:paramX", "kind": "double" },
    { "name": "/C/Rig/Inert.inputs:trigger", "kind": "int" },
    { "name": "/C/Rig/Inert.inputs:duration", "kind": "double" },
    { "name": "/C/Rig/Spare.inputs:angle", "kind": "float" },
    { "name": "/C/Rig/Typed.inputs:time", "kind": "double" }
  ],
  "opOutputs": [
    { "name": "/C/Rig/Foot.outputs:contact", "types": ["bool"] }
  ],
  "joints": [
    { "name": "/C/Rig/J" },
    { "name": "/C/Rig/J/K" },
    { "name": "/C/Rig/J/K/L" }
  ]
}
)";

struct Edit {
    std::string find, replacement;
};

struct Case {
    const char *name;
    std::vector<Edit> edits;
    Severity severity;
    const char *code;
    const char *path; // the prim or property the diagnostic is about
    const char *part; // text the message holds
    bool rig = true;  // compiled against kTable
};

/// Appends \p text before the closing brace of the BrainRoot.
Edit
InBrain(const std::string &text)
{
    return {"        def BrainEvent \"Ev\"", text + "\n        def BrainEvent \"Ev\""};
}

/// A Safety and a HardwareBridge naming it, with the joints, hardware
/// ids and axes given (an empty \p axes or \p limits is left out).
std::string
Robot(const std::string &joints, const std::string &ids,
      const std::string &axes, const std::string &limits = "</C/Rig>",
      const std::string &safetyExtra = "")
{
    std::string text = "        def BrainSafety \"Safe\"\n        {\n";
    if (safetyExtra.find("brain:guards") == std::string::npos)
        text += "            rel brain:guards = </C/Brain/Bind>\n";
    if (!limits.empty())
        text += "            rel brain:limits = " + limits + "\n";
    text += safetyExtra + "        }\n";
    text += "        def BrainHardwareBridge \"Hw\"\n        {\n"
            "            rel brain:safety = </C/Brain/Safe>\n"
            "            rel brain:joints = " + joints + "\n"
            "            uniform token[] brain:hardwareJoints = " + ids + "\n";
    if (!axes.empty())
        text += "            uniform float3[] brain:hardwareAxes = " + axes + "\n";
    return text + "        }";
}

const std::vector<Case> &
Cases()
{
    static const std::vector<Case> cases = {
        // --- prims --------------------------------------------------------
        {"foreignPrim", {InBrain("        def Xform \"Helper\"\n        {\n        }")},
         Severity::Error, "foreign-prim", "/C/Brain/Helper", "only Brain* prims"},
        {"unknownType", {InBrain("        def BrainThing \"Thing\"\n        {\n        }")},
         Severity::Error, "unknown-type", "/C/Brain/Thing", "BrainThing"},
        {"placementTransition",
         {InBrain("        def BrainTransition \"Loose\"\n        {\n"
                  "            rel brain:to = </C/Brain/Main/Idle>\n        }")},
         Severity::Error, "placement", "/C/Brain/Loose", "lives under BrainState"},
        {"placementNestedRoot",
         {InBrain("        def BrainRoot \"Inner\"\n        {\n        }")},
         Severity::Error, "placement", "/C/Brain/Inner",
         "does not live under a BrainRoot"},
        {"placementChannelInState",
         {{"                rel brain:onEnter = </C/Brain/Drive>",
           "                rel brain:onEnter = </C/Brain/Drive>\n"
           "                def BrainIntentChannel \"Stray\"\n                {\n"
           "                    rel brain:slot = </C/Brain/Mem.slot:speed>\n"
           "                }"}},
         Severity::Error, "placement", "/C/Brain/Main/Run/Stray",
         "lives under BrainRoot"},
        {"twoNestedMachines",
         {{"                rel brain:onEnter = </C/Brain/Drive>",
           "                rel brain:onEnter = </C/Brain/Drive>\n"
           "                def BrainStateMachine \"SubA\"\n                {\n"
           "                    rel brain:initial = </C/Brain/Main/Run/SubA/S>\n"
           "                    def BrainState \"S\"\n                    {\n                    }\n"
           "                }\n"
           "                def BrainStateMachine \"SubB\"\n                {\n"
           "                    rel brain:initial = </C/Brain/Main/Run/SubB/S>\n"
           "                    def BrainState \"S\"\n                    {\n                    }\n"
           "                }"}},
         Severity::Error, "structure", "/C/Brain/Main/Run/SubB",
         "one nested StateMachine"},

        // --- properties against the schema ----------------------------------
        {"unknownProperty",
         {{"uniform double brain:tickRate = 60", "uniform double brain:tickrate = 60"}},
         Severity::Error, "unknown-property", "/C/Brain.brain:tickrate",
         "did you mean brain:tickRate?"},
        {"wrongType",
         {{"uniform double brain:tickRate = 60", "uniform float brain:tickRate = 60"}},
         Severity::Error, "wrong-type", "/C/Brain.brain:tickRate",
         "the schema says double"},
        {"wrongVariability",
         {{"uniform double brain:tickRate = 60", "double brain:tickRate = 60"}},
         Severity::Error, "wrong-variability", "/C/Brain.brain:tickRate",
         "the schema says uniform"},
        {"uniformTimeSamples",
         {{"uniform double brain:tickRate = 60",
           "uniform double brain:tickRate.timeSamples = { 0: 30, 10: 60 }"}},
         Severity::Error, "wrong-variability", "/C/Brain.brain:tickRate",
         "cannot carry time samples"},
        {"wrongKind",
         {{"rel brain:entry = </C/Brain/Main>", "uniform token brain:entry = \"Main\""}},
         Severity::Error, "wrong-kind", "/C/Brain.brain:entry",
         "a relationship in the schema"},
        {"badToken",
         {{"uniform token brain:valueType = \"float2\"",
           "uniform token brain:valueType = \"vec2\""}},
         Severity::Error, "bad-token", "/C/Brain/Move.brain:valueType",
         "is not one of bool, float, float2"},
        {"badTokenUncompiled",
         {{"rel brain:layer = </C/Rig/Layer>",
           "rel brain:layer = </C/Rig/Layer>\n"
           "            uniform token brain:loop = \"forever\""}},
         Severity::Error, "bad-token", "/C/Brain/Drive.brain:loop",
         "loop, once, pingPong"},
        {"connectionNotTaken",
         {{"uniform double brain:tickRate = 60",
           "uniform double brain:tickRate = 60\n"
           "        uniform double brain:tickRate.connect = </C/Brain/Mem.slot:speed>"}},
         Severity::Error, "connection", "/C/Brain.brain:tickRate",
         "does not take a connection"},
        {"duplicateId",
         {{"            bool brain:enabled = true",
           "            bool brain:enabled = true\n"
           "            uniform string brain:id = \"same\""},
          {"            uniform token brain:op = \"vec.length2\"",
           "            uniform token brain:op = \"vec.length2\"\n"
           "            uniform string brain:id = \"same\""}},
         Severity::Error, "duplicate-id", "/C/Brain/Len.brain:id",
         "also the id of </C/Brain/Player>"},
        {"idNotCompiled",
         {{"            bool brain:enabled = true",
           "            bool brain:enabled = true\n"
           "            uniform string brain:id = \"c.player\""}},
         Severity::Warning, "id-not-compiled", "/C/Brain.brain:id",
         "authored on 1 prim(s)"},
        {"timeSamples",
         {{"            bool brain:enabled = true",
           "            bool brain:enabled.timeSamples = { 0: false, 10: true }"}},
         Severity::Warning, "time-samples", "/C/Brain/Player.brain:enabled",
         "the earliest sample"},
        {"formatVersion",
         {{"uniform int brain:formatVersion = 1", "uniform int brain:formatVersion = 7"}},
         Severity::Error, "format-version", "/C/Brain.brain:formatVersion",
         "has no upgrader"},
        {"tickRateZero",
         {{"uniform double brain:tickRate = 60", "uniform double brain:tickRate = 0"}},
         Severity::Error, "structure", "/C/Brain.brain:tickRate",
         "must be above zero"},
        {"badValue",
         {{"            rel brain:initial = </C/Brain/Main/Idle>",
           "            rel brain:initial = </C/Brain/Main/Idle>\n"
           "            uniform int brain:maxTransitionsPerTick = 0"}},
         Severity::Error, "bad-value",
         "/C/Brain/Main.brain:maxTransitionsPerTick", "outside 1.."},

        // --- relationship targets -------------------------------------------
        {"unresolvedTarget",
         {{"rel brain:guard = </C/Brain/Fast.outputs:result>",
           "rel brain:guard = </C/Brain/Nope.outputs:result>"}},
         Severity::Error, "unresolved-target",
         "/C/Brain/Main/Idle/ToRun.brain:guard", "no such prim"},
        {"unresolvedProperty",
         {{"rel brain:guard = </C/Brain/Fast.outputs:result>",
           "rel brain:guard = </C/Brain/Fast.outputs:other>"}},
         Severity::Error, "unresolved-target",
         "/C/Brain/Main/Idle/ToRun.brain:guard", "has no property outputs:other"},
        // A target to a deactivated or class brain prim: the walk does not
        // collect it, and once failed the load with no diagnostic (brainc
        // then wrote an empty .brainexec, or with --brain compiled the
        // state without its onEnter output).
        {"inactiveOutputTarget",
         {{"def BrainLayerDrive \"Drive\"",
           "def BrainLayerDrive \"Drive\" (\n            active = false\n        )"}},
         Severity::Error, "unresolved-target",
         "/C/Brain/Main/Run.brain:onEnter", "inactive, active = false"},
        {"inactiveNodeTarget",
         {{"def BrainLogicNode \"Grounded\"",
           "def BrainLogicNode \"Grounded\" (\n            active = false\n        )"}},
         Severity::Error, "unresolved-target",
         "/C/Brain/Main/Run/ToIdle.brain:guard", "inactive, active = false"},
        {"classOutputTarget",
         {{"rel brain:onEnter = </C/Brain/Drive>",
           "rel brain:onEnter = </C/Brain/Drive>\n"
           "                rel brain:onExit = </C/AnEvent>"},
          {"    def BrainRoot \"Brain\"",
           "    class BrainEvent \"AnEvent\"\n    {\n    }\n\n    def BrainRoot \"Brain\""}},
         Severity::Error, "unresolved-target",
         "/C/Brain/Main/Run.brain:onExit", "abstract (class) prim"},
        {"wrongTarget",
         {{"rel brain:to = </C/Brain/Main/Run>", "rel brain:to = </C/Brain/Mem>"}},
         Severity::Error, "wrong-target", "/C/Brain/Main/Idle/ToRun.brain:to",
         "it takes a BrainState"},
        {"wrongTargetRigForSlot",
         {{"            rel brain:slot = </C/Brain/Mem.slot:go>",
           "            rel brain:slot = </C/Rig/Ctl.avars:tx>"}},
         Severity::Error, "wrong-target", "/C/Brain/Go.brain:slot",
         "it takes a blackboard slot"},
        {"wrongTargetBrainForRig",
         {{"rel brain:target = </C/Rig/Ctl.avars:tx>",
           "rel brain:target = </C/Brain/Mem.slot:go>"}},
         Severity::Error, "wrong-target", "/C/Brain/Bind.brain:target",
         "a rig prim outside the brain"},
        {"valueType",
         {{"rel brain:guard = </C/Brain/Fast.outputs:result>",
           "rel brain:guard = </C/Brain/Len.outputs:result>"}},
         Severity::Error, "value-type", "/C/Brain/Main/Idle/ToRun.brain:guard",
         "it takes bool"},
        {"channelSlotType",
         {{"            rel brain:slot = </C/Brain/Mem.slot:go>",
           "            rel brain:slot = </C/Brain/Mem.slot:speed>"}},
         Severity::Error, "value-type", "/C/Brain/Go.brain:slot", "it takes bool"},
        {"tooManyTargets",
         {{"rel brain:initial = </C/Brain/Main/Idle>",
           "rel brain:initial = [</C/Brain/Main/Idle>, </C/Brain/Main/Run>]"}},
         Severity::Error, "too-many-targets", "/C/Brain/Main.brain:initial",
         "takes one target and has 2"},
        {"missingTarget",
         {{"            rel brain:initial = </C/Brain/Main/Idle>\n", ""}},
         Severity::Error, "missing-target", "/C/Brain/Main.brain:initial",
         "needs a brain:initial target"},
        {"missingBindingTarget",
         {{"            rel brain:target = </C/Rig/Ctl.avars:tx>\n", ""}},
         Severity::Error, "missing-target", "/C/Brain/Bind.brain:target",
         "needs a brain:target target"},
        {"layerDriveNoLayer",
         {{"            rel brain:layer = </C/Rig/Layer>\n", ""}},
         Severity::Error, "missing-target", "/C/Brain/Drive",
         "needs a brain:layer or a brain:clip"},
        {"crossBrainTarget",
         {{"rel brain:guard = </C/Brain/Fast.outputs:result>",
           "rel brain:guard = </C/Other/Mem.slot:flag>"},
          {"    def BrainRoot \"Brain\"",
           "    def BrainRoot \"Other\"\n    {\n"
           "        def BrainBlackboard \"Mem\"\n        {\n"
           "            bool slot:flag = false\n        }\n    }\n\n"
           "    def BrainRoot \"Brain\""}},
         Severity::Error, "cross-brain-target",
         "/C/Brain/Main/Idle/ToRun.brain:guard", "not under this prim's BrainRoot"},
        {"initialNotChild",
         {{"rel brain:initial = </C/Brain/Main/Idle>",
           "rel brain:initial = </C/Brain/Other/S>"},
          InBrain("        def BrainStateMachine \"Other\"\n        {\n"
                  "            rel brain:initial = </C/Brain/Other/S>\n"
                  "            def BrainState \"S\"\n            {\n            }\n"
                  "        }")},
         Severity::Error, "structure", "/C/Brain/Main.brain:initial",
         "must be a child State"},
        {"transitionLeavesMachine",
         {{"rel brain:to = </C/Brain/Main/Run>", "rel brain:to = </C/Brain/Other/S>"},
          InBrain("        def BrainStateMachine \"Other\"\n        {\n"
                  "            rel brain:initial = </C/Brain/Other/S>\n"
                  "            def BrainState \"S\"\n            {\n            }\n"
                  "        }")},
         Severity::Error, "structure", "/C/Brain/Main/Idle/ToRun.brain:to",
         "the same StateMachine"},
        {"entryNested",
         {{"rel brain:entry = </C/Brain/Main>", "rel brain:entry = </C/Brain/Main/Run/Sub>"},
          {"                rel brain:onEnter = </C/Brain/Drive>",
           "                rel brain:onEnter = </C/Brain/Drive>\n"
           "                def BrainStateMachine \"Sub\"\n                {\n"
           "                    rel brain:initial = </C/Brain/Main/Run/Sub/S>\n"
           "                    def BrainState \"S\"\n                    {\n                    }\n"
           "                }"}},
         Severity::Error, "structure", "/C/Brain.brain:entry", "is nested"},
        {"upstreamSelf",
         {{"            bool brain:enabled = true",
           "            bool brain:enabled = true\n"
           "            rel brain:upstream = </C/Brain>"}},
         Severity::Error, "wrong-target", "/C/Brain/Player.brain:upstream",
         "its own BrainRoot"},

        // --- slots ----------------------------------------------------------
        {"slotType",
         {{"            bool slot:go = false", "            double slot:go = 0"}},
         Severity::Error, "slot-type", "/C/Brain/Mem.slot:go",
         "the supported types are bool, int, float"},
        {"slotMergeUnknown",
         {{"            bool slot:go = false",
           "            bool slot:go = false (\n"
           "                customData = { token merge = \"avg\" }\n            )"}},
         Severity::Error, "slot-merge", "/C/Brain/Mem.slot:go", "not one of max, or, sum"},
        {"slotMergeWrongType",
         {{"            bool slot:go = false",
           "            bool slot:go = false (\n"
           "                customData = { token merge = \"sum\" }\n            )"}},
         Severity::Error, "slot-merge", "/C/Brain/Mem.slot:go", "applies to int, float"},
        {"slotMergeForeignKey",
         {{"            bool slot:go = false",
           "            bool slot:go = false (\n"
           "                customData = { token blend = \"x\" }\n            )"}},
         Severity::Warning, "slot-merge", "/C/Brain/Mem.slot:go",
         "not part of the slot convention"},
        {"slotConnectionType",
         {{"float slot:speed.connect = </C/Brain/Len.outputs:result>",
           "float slot:speed.connect = </C/Brain/Fast.outputs:result>"}},
         Severity::Error, "value-type", "/C/Brain/Mem.slot:speed", "it takes float"},
        {"slotWriters",
         {{"            rel brain:slot = </C/Brain/Mem.slot:go>",
           "            rel brain:slot = </C/Brain/Mem.slot:contact>"}},
         Severity::Error, "slot-writers", "/C/Brain/Mem.slot:contact",
         "in channel </C/Brain/Go>; tap </C/Brain/Tap>"},

        // --- channels -------------------------------------------------------
        {"duplicateChannel",
         {InBrain("        def Scope \"More\"\n        {\n"
                  "            def BrainIntentChannel \"Move\"\n            {\n"
                  "                uniform token brain:valueType = \"bool\"\n"
                  "                uniform token brain:direction = \"out\"\n"
                  "                rel brain:slot = </C/Brain/Mem.slot:go>\n"
                  "            }\n        }")},
         Severity::Error, "duplicate-channel", "/C/Brain/More/Move",
         "also the name of </C/Brain/Move>"},
        {"channelDefaultType",
         {{"uniform float2 brain:default = (0, 0)", "uniform float brain:default = 0"}},
         Severity::Error, "wrong-type", "/C/Brain/Move.brain:default",
         "a float2 channel's default is float2"},
        {"channelDefaultVarying",
         {{"uniform float2 brain:default = (0, 0)", "float2 brain:default = (0, 0)"}},
         Severity::Error, "wrong-variability", "/C/Brain/Move.brain:default",
         "it is uniform"},
        {"channelRangeOrder",
         {{"uniform float2 brain:default = (0, 0)",
           "uniform float2 brain:range = (1, -1)"}},
         Severity::Error, "structure", "/C/Brain/Move.brain:range",
         "min is above max"},
        {"channelRangeType",
         {{"            uniform token brain:valueType = \"bool\"",
           "            uniform token brain:valueType = \"bool\"\n"
           "            uniform float2 brain:range = (0, 1)"}},
         Severity::Error, "structure", "/C/Brain/Go.brain:range",
         "this channel is bool"},

        // --- logic nodes ----------------------------------------------------
        {"unknownOp",
         {{"uniform token brain:op = \"vec.length2\"",
           "uniform token brain:op = \"vec.lenght2\""}},
         Severity::Error, "unknown-op", "/C/Brain/Len.brain:op",
         "nearest: vec.length2"},
        {"missingOp",
         {{"            uniform token brain:op = \"vec.length2\"\n", ""}},
         Severity::Error, "missing-op", "/C/Brain/Len.brain:op", "needs a brain:op"},
        {"unknownInput",
         {{"float inputs:b = 0.5", "float inputs:threshold = 0.5"}},
         Severity::Error, "unknown-input", "/C/Brain/Fast.inputs:threshold",
         "op compare.greater has no input 'threshold' (it has a, b)"},
        {"unknownOutput",
         {{"            float inputs:b = 0.5\n            bool outputs:result",
           "            float inputs:b = 0.5\n            bool outputs:result\n"
           "            bool outputs:other"}},
         Severity::Error, "unknown-output", "/C/Brain/Fast.outputs:other",
         "has no output 'other' (it has result)"},
        {"inputTypeMismatch",
         {{"float inputs:b = 0.5", "bool inputs:b = true"}},
         Severity::Error, "type-mismatch", "/C/Brain/Fast.inputs:b",
         "input 'b' of op compare.greater is float"},
        {"inputConnectionType",
         {{"bool inputs:b.connect = </C/Brain/Mem.slot:go>",
           "bool inputs:b.connect = </C/Brain/Mem.slot:speed>"}},
         Severity::Error, "value-type", "/C/Brain/Grounded.inputs:b", "it takes bool"},
        {"inputParameterType",
         {{"float inputs:b = 0.5", "double inputs:b = 0.5"}},
         Severity::Error, "slot-type", "/C/Brain/Fast.inputs:b",
         "LogicNode parameter inputs:b has type double"},
        {"outputConnected",
         {{"            float inputs:b = 0.5\n            bool outputs:result",
           "            float inputs:b = 0.5\n            bool outputs:result\n"
           "            bool outputs:result.connect = </C/Brain/Mem.slot:go>"}},
         Severity::Error, "connection", "/C/Brain/Fast.outputs:result",
         "is an output"},
        // A value beside a connection is never read; it once went unsaid.
        {"inputValueBesideConnection",
         {{"float inputs:a.connect = </C/Brain/Len.outputs:result>",
           "float inputs:a = 3\n"
           "            float inputs:a.connect = </C/Brain/Len.outputs:result>"}},
         Severity::Warning, "value-ignored", "/C/Brain/Fast.inputs:a",
         "the value is ignored"},
        {"weightValueBesideConnection",
         {{"uniform token brain:targetKind = \"hostInput\"",
           "uniform token brain:targetKind = \"hostInput\"\n"
           "            double brain:weight = 0.5\n"
           "            double brain:weight.connect = </C/Brain/Mem.slot:speed>"}},
         Severity::Warning, "value-ignored", "/C/Brain/Bind.brain:weight",
         "the value is ignored"},
        {"cycle",
         {{"bool inputs:b.connect = </C/Brain/Mem.slot:go>",
           "bool inputs:b.connect = </C/Brain/Grounded.outputs:result>"}},
         Severity::Error, "cycle", "/C/Brain/Grounded", "cycle"},

        // --- the rig --------------------------------------------------------
        {"rigTargetControlPrim",
         {{"rel brain:target = </C/Rig/Ctl.avars:tx>", "rel brain:target = </C/Rig/Ctl>"}},
         Severity::Error, "rig-target", "/C/Brain/Bind.brain:target",
         "'/C/Rig/Ctl.avars:tx'"},
        {"rigTargetUnpublishedTap",
         {{"rel brain:tap = </C/Rig/Foot.outputs:contact>",
           "rel brain:tap = </C/Rig/Foot.outputs:unpublished>"}},
         Severity::Error, "rig-target", "/C/Brain/Tap.brain:tap",
         "publishes no op output named '/C/Rig/Foot.outputs:unpublished'"},
        {"rigTargetLayer",
         {{"rel brain:layer = </C/Rig/Layer>", "rel brain:layer = </C/Rig/Root>"}},
         Severity::Error, "rig-target", "/C/Brain/Drive.brain:layer",
         "'/C/Rig/Root.rigExec:influence'"},
        {"tapType",
         {{"            rel brain:slot = </C/Brain/Mem.slot:contact>",
           "            rel brain:slot = </C/Brain/Mem.slot:move>"}},
         Severity::Error, "tap-type", "/C/Brain/Tap.brain:tap",
         "cannot be read as float2"},
        {"bindingSourceKind",
         {{"rel brain:source = </C/Brain/Mem.slot:speed>",
           "rel brain:source = </C/Brain/Mem.slot:go>"}},
         Severity::Error, "type-mismatch", "/C/Brain/Bind", "double"},
        {"rigUnbound", {}, Severity::Error, "rig-unbound",
         "/C/Brain/Bind.brain:target", "no .rigexec or rig table was given", false},
        {"rigUnboundNoRig",
         {{"        rel brain:rig = </C/Rig>\n", ""}},
         Severity::Error, "rig-unbound", "/C/Brain/Tap.brain:tap",
         "its brain:rig is empty"},
        {"rigIsBrainPrim",
         {{"rel brain:rig = </C/Rig>", "rel brain:rig = </C/Brain/Mem>"}},
         Severity::Error, "wrong-target", "/C/Brain.brain:rig",
         "a rig prim outside the brain"},
        {"targetOutsideRig",
         {{"rel brain:rig = </C/Rig>", "rel brain:rig = </C/Rig/Foot>"}},
         Severity::Warning, "target-outside-rig", "/C/Brain/Bind.brain:target",
         "not under the brain's rig </C/Rig/Foot>"},

        // --- sensors and robot prims -----------------------------------------
        {"sensorRate",
         {InBrain("        def BrainSensor \"Eyes\"\n        {\n"
                  "            uniform double brain:rate = 120\n"
                  "            rel brain:resultSlot = </C/Brain/Mem.slot:go>\n"
                  "        }")},
         Severity::Error, "structure", "/C/Brain/Eyes.brain:rate",
         "above the brain's tickRate"},
        {"bridgeWithoutSafety",
         {InBrain("        def BrainHardwareBridge \"Hw\"\n        {\n        }")},
         Severity::Error, "bridge-without-safety", "/C/Brain/Hw.brain:safety",
         "without Safety does not compile"},
        {"bridgeSafetyWrongTarget",
         {InBrain("        def BrainHardwareBridge \"Hw\"\n        {\n"
                  "            rel brain:safety = </C/Brain/Mem>\n        }")},
         Severity::Error, "wrong-target", "/C/Brain/Hw.brain:safety",
         "it takes a BrainSafety"},
        {"bridgeJointsUnpaired",
         {InBrain("        def BrainSafety \"Safe\"\n        {\n        }\n"
                  "        def BrainHardwareBridge \"Hw\"\n        {\n"
                  "            rel brain:safety = </C/Brain/Safe>\n"
                  "            rel brain:joints = </C/Rig/Ctl>\n        }")},
         Severity::Error, "structure", "/C/Brain/Hw", "they pair up in order"},
        {"bridgeJointNotAJoint",
         {InBrain(Robot("</C/Rig/Ctl>", "[\"c\"]", "[(0, 0, 1)]"))},
         Severity::Error, "rig-target", "/C/Brain/Hw.brain:joints",
         "the rig has no joint named '/C/Rig/Ctl'"},
        {"bridgeAxesMissing",
         {InBrain(Robot("[</C/Rig/J>, </C/Rig/J/K>]", "[\"j\", \"k\"]", ""))},
         Severity::Error, "structure", "/C/Brain/Hw.brain:hardwareAxes",
         "gives no axis"},
        {"bridgeAxesCount",
         {InBrain(Robot("[</C/Rig/J>, </C/Rig/J/K>]", "[\"j\", \"k\"]",
                        "[(0, 0, 1)]"))},
         Severity::Error, "structure", "/C/Brain/Hw.brain:hardwareAxes",
         "they pair up in order"},
        {"bridgeZeroAxis",
         {InBrain(Robot("[</C/Rig/J>, </C/Rig/J/K>]", "[\"j\", \"k\"]",
                        "[(0, 0, 1), (0, 0, 0)]"))},
         Severity::Error, "bad-value", "/C/Brain/Hw.brain:hardwareAxes",
         "not zero"},
        {"bridgeJointProperty",
         {InBrain(Robot("</C/Rig/Foot.outputs:unpublished>", "[\"f\"]", ""))},
         Severity::Error, "rig-target", "/C/Brain/Hw.brain:joints",
         "neither publishes as an op output nor takes as a host input"},
        {"bridgeJointUnwritten",
         {InBrain(Robot("</C/Rig/Spare.inputs:angle>", "[\"s\"]", "", ""))},
         Severity::Warning, "joint-unwritten", "/C/Brain/Hw.brain:joints",
         "written by no RigBinding"},
        {"bridgesShareSafety",
         {InBrain(Robot("</C/Rig/J>", "[\"j\"]", "[(0, 0, 1)]") +
                  "\n        def BrainHardwareBridge \"Hw2\"\n        {\n"
                  "            rel brain:safety = </C/Brain/Safe>\n"
                  "            rel brain:joints = </C/Rig/J/K>\n"
                  "            uniform token[] brain:hardwareJoints = [\"k\"]\n"
                  "            uniform float3[] brain:hardwareAxes = [(0, 0, 1)]\n"
                  "        }")},
         Severity::Error, "structure", "/C/Brain/Safe.brain:limits",
         "list different joints"},
        {"safetyLimitsMissing",
         {InBrain(Robot("[</C/Rig/J>, </C/Rig/J/K/L>]", "[\"j\", \"l\"]",
                        "[(0, 0, 1), (0, 0, 1)]"))},
         Severity::Error, "joint-limits", "/C/Brain/Safe.brain:limits",
         "physics:lowerLimit (float or double, degrees) from the joint "
         "</C/Rig/J/K/L>"},
        {"safetyLimitsNotAbove",
         {InBrain(Robot("</C/Rig/J>", "[\"j\"]", "[(0, 0, 1)]",
                        "</C/Rig/J/K>"))},
         Severity::Error, "structure", "/C/Brain/Safe.brain:limits",
         "is not at or under it"},
        {"safetyVelocity",
         {InBrain(Robot("</C/Rig/J>", "[\"j\"]", "[(0, 0, 1)]", "</C/Rig>",
                        "            uniform double brain:maxVelocity = 0\n"))},
         Severity::Error, "bad-value", "/C/Brain/Safe.brain:maxVelocity",
         "above 0"},
        {"safetyGuardsNotABinding",
         {InBrain(Robot("</C/Rig/J>", "[\"j\"]", "[(0, 0, 1)]", "</C/Rig>",
                        "            rel brain:guards = </C/Brain/Drive>\n"))},
         Severity::Error, "wrong-target", "/C/Brain/Safe.brain:guards",
         "it takes a BrainRigBinding"},
        {"safetyNoLimits",
         {InBrain(Robot("</C/Rig/J>", "[\"j\"]", "[(0, 0, 1)]", ""))},
         Severity::Warning, "no-limits", "/C/Brain/Safe.brain:limits",
         "clamps no joint position"},
        {"innerRateMismatch",
         {InBrain(Robot("</C/Rig/J>", "[\"j\"]", "[(0, 0, 1)]")),
          {"uniform double brain:tickRate = 60",
           "uniform double brain:tickRate = 60\n"
           "        uniform double brain:innerRate = 500"}},
         Severity::Warning, "inner-rate", "/C/Brain/Hw.brain:rate",
         "the joint loop steps at the bridge's rate"},
        {"innerRateNegative",
         {{"uniform double brain:tickRate = 60",
           "uniform double brain:tickRate = 60\n"
           "        uniform double brain:innerRate = -1"}},
         Severity::Error, "bad-value", "/C/Brain.brain:innerRate", "above 0"},

        // --- clips --------------------------------------------------------
        {"clipNoLength",
         {{"rel brain:layer = </C/Rig/Layer>", "rel brain:clip = </C/Rig/Inert>"}},
         Severity::Error, "clip-length", "/C/Brain/Drive.brain:clip",
         "has no rigExec:length value"},
        {"clipNoTimeInput",
         {{"rel brain:layer = </C/Rig/Layer>", "rel brain:clip = </C/Rig/Orphan>"}},
         Severity::Error, "rig-target", "/C/Brain/Drive.brain:clip",
         "whose inputs:time the brain drives, and the rig has no host input "
         "named '/C/Rig/Orphan.inputs:time'"},
        {"clipWrongType",
         {{"rel brain:layer = </C/Rig/Layer>", "rel brain:clip = </C/Rig/Typed>"}},
         Severity::Error, "wrong-target", "/C/Brain/Drive.brain:clip",
         "it takes a RigExecClipPlayer or a RigExecBlendSpace"},
        {"clipOnceInSyncGroup",
         {{"rel brain:layer = </C/Rig/Layer>",
           "rel brain:clip = </C/Rig/Clip>\n"
           "            uniform token brain:loop = \"once\"\n"
           "            uniform token brain:syncGroup = \"gait\""}},
         Severity::Error, "structure", "/C/Brain/Drive.brain:syncGroup",
         "loops or ping-pongs"},
        {"clipParamNoInput",
         {{"rel brain:layer = </C/Rig/Layer>",
           "rel brain:clip = </C/Rig/Clip>\n"
           "            rel brain:param = </C/Brain/Mem.slot:speed>"}},
         Severity::Error, "rig-target", "/C/Brain/Drive.brain:param",
         "'/C/Rig/Clip.inputs:paramX'"},
        {"clipParamFloat2",
         {{"rel brain:layer = </C/Rig/Layer>",
           "rel brain:clip = </C/Rig/Space>\n"
           "            rel brain:param = </C/Brain/Mem.slot:move>"}},
         Severity::Error, "rig-target", "/C/Brain/Drive.brain:param",
         "'/C/Rig/Space.inputs:paramY'"},
        {"clipParamType",
         {{"rel brain:layer = </C/Rig/Layer>",
           "rel brain:clip = </C/Rig/Space>\n"
           "            rel brain:param = </C/Brain/Mem.slot:go>"}},
         Severity::Error, "value-type", "/C/Brain/Drive.brain:param",
         "it takes float or float2"},
        {"clipRateType",
         {{"rel brain:layer = </C/Rig/Layer>",
           "rel brain:clip = </C/Rig/Clip>\n"
           "            double brain:rate.connect = </C/Brain/Mem.slot:go>"}},
         Severity::Error, "value-type", "/C/Brain/Drive.brain:rate",
         "it takes float"},
        {"paramWithoutClip",
         {{"rel brain:layer = </C/Rig/Layer>",
           "rel brain:layer = </C/Rig/Layer>\n"
           "            rel brain:param = </C/Brain/Mem.slot:speed>"}},
         Severity::Error, "structure", "/C/Brain/Drive.brain:param",
         "has no brain:clip"},
        {"syncGroupWithoutClip",
         {{"rel brain:layer = </C/Rig/Layer>",
           "rel brain:layer = </C/Rig/Layer>\n"
           "            uniform token brain:syncGroup = \"gait\""}},
         Severity::Error, "structure", "/C/Brain/Drive.brain:syncGroup",
         "has no brain:clip"},
        {"rateWithoutClip",
         {{"rel brain:layer = </C/Rig/Layer>",
           "rel brain:layer = </C/Rig/Layer>\n"
           "            double brain:rate = 2"}},
         Severity::Warning, "unused-property", "/C/Brain/Drive.brain:rate",
         "it is ignored"},
        {"syncRoleWithoutGroup",
         {{"rel brain:layer = </C/Rig/Layer>",
           "rel brain:clip = </C/Rig/Clip>\n"
           "            uniform token brain:syncRole = \"leader\""}},
         Severity::Warning, "unused-property", "/C/Brain/Drive.brain:syncRole",
         "in no sync group"},
        {"sharedClipInput",
         {{"rel brain:layer = </C/Rig/Layer>", "rel brain:clip = </C/Rig/Clip>"},
          {"rel brain:target = </C/Rig/Ctl.avars:tx>",
           "rel brain:target = </C/Rig/Clip.inputs:time>"}},
         Severity::Error, "shared-rig-input", "/C/Brain/Bind",
         "a clip input of output 'Drive'"},
        {"unusedSafety",
         {InBrain("        def BrainSafety \"Safe\"\n        {\n"
                  "            rel brain:guards = </C/Brain/Bind>\n        }")},
         Severity::Warning, "unused-safety", "/C/Brain/Safe",
         "named by no hardware bridge"},

        // --- inertializers ----------------------------------------------------
        {"inertializerNoInputs",
         {{"rel brain:entry = </C/Brain/Main>",
           "rel brain:entry = </C/Brain/Main>\n"
           "        rel brain:inertializers = </C/Rig/Layer>"}},
         Severity::Error, "rig-target", "/C/Brain.brain:inertializers",
         "'/C/Rig/Layer.inputs:trigger'"},
        {"inertializerWrongTarget",
         {{"rel brain:entry = </C/Brain/Main>",
           "rel brain:entry = </C/Brain/Main>\n"
           "        rel brain:inertializers = </C/Brain/Mem>"}},
         Severity::Error, "wrong-target", "/C/Brain.brain:inertializers",
         "RigExecInertialize"},
        {"inertializersOnCrossfade",
         {{"rel brain:entry = </C/Brain/Main>",
           "rel brain:entry = </C/Brain/Main>\n"
           "        rel brain:inertializers = </C/Rig/Inert>"},
          {"rel brain:to = </C/Brain/Main/Run>",
           "rel brain:to = </C/Brain/Main/Run>\n"
           "                    rel brain:inertializers = </C/Rig/Inert>"}},
         Severity::Error, "structure", "/C/Brain/Main/Idle/ToRun.brain:inertializers",
         "is not \"inertialize\""},
        {"inertializerNotListed",
         {{"rel brain:entry = </C/Brain/Main>",
           "rel brain:entry = </C/Brain/Main>\n"
           "        rel brain:inertializers = </C/Rig/Inert>"},
          {"rel brain:to = </C/Brain/Main/Run>",
           "rel brain:to = </C/Brain/Main/Run>\n"
           "                    uniform token brain:blendMode = \"inertialize\"\n"
           "                    rel brain:inertializers = </C/Rig/Spare>"}},
         Severity::Error, "structure", "/C/Brain/Main/Idle/ToRun.brain:inertializers",
         "not one of the BrainRoot's brain:inertializers (</C/Rig/Inert>)"},
        {"noInertializer",
         {{"rel brain:to = </C/Brain/Main/Run>",
           "rel brain:to = </C/Brain/Main/Run>\n"
           "                    uniform token brain:blendMode = \"inertialize\""}},
         Severity::Warning, "no-inertializer",
         "/C/Brain/Main/Idle/ToRun.brain:blendMode", "switches at once"},

        // --- direct manipulation ---------------------------------------------
        {"manipLayerMissing",
         {{"uniform double brain:tickRate = 60",
           "uniform double brain:tickRate = 60\n"
           "        uniform token brain:manip:commit = \"layer\""}},
         Severity::Error, "missing-target", "/C/Brain.brain:manip:layer",
         "names none"},
        {"manipLayerUnresolved",
         {{"uniform double brain:tickRate = 60",
           "uniform double brain:tickRate = 60\n"
           "        uniform token brain:manip:commit = \"layer\"\n"
           "        rel brain:manip:layer = </C/Rig/Ctl>"}},
         Severity::Error, "rig-target", "/C/Brain.brain:manip:layer",
         "'/C/Rig/Ctl.rigExec:influence'"},
        {"manipLayerUnused",
         {{"uniform double brain:tickRate = 60",
           "uniform double brain:tickRate = 60\n"
           "        rel brain:manip:layer = </C/Rig/Layer>"}},
         Severity::Warning, "unused-manip-layer", "/C/Brain.brain:manip:layer",
         "dropped"},

        // --- authored, valid, and not carried ---------------------------------
        {"gaitOp",
         {InBrain("        def BrainLocomotion \"Walk\"\n        {\n"
                  "            rel brain:move = </C/Brain/Mem.slot:move>\n"
                  "            rel brain:root = </C/Rig/Root>\n"
                  "            rel brain:gaitOp = </C/Rig/Foot>\n        }")},
         Severity::Warning, "not-compiled", "/C/Brain/Walk.brain:gaitOp",
         "has no field for a gait op"},
        {"eventLabel",
         {{"rel brain:trigger = </C/Brain/Fast.outputs:result>",
           "rel brain:trigger = </C/Brain/Fast.outputs:result>\n"
           "            uniform token brain:label = \"started\""}},
         Severity::Info, "label-not-carried", "/C/Brain/Ev.brain:label", "started"},
        {"inputProfile",
         {InBrain("        def BrainInputContext \"OnFoot\"\n        {\n"
                  "            uniform token brain:bogus = \"skipped\"\n        }")},
         Severity::Info, "input-profile", "/C/Brain", "skips them by design"},

        // --- from the compiler, mapped back to prims -------------------------
        {"unusedSlot",
         {{"            bool slot:go = false",
           "            bool slot:go = false\n            int slot:spare = 0"}},
         Severity::Warning, "unused-slot", "/C/Brain/Mem.slot:spare",
         "never read or written"},
        {"unreachableState",
         {{"            def BrainState \"Run\"",
           "            def BrainState \"Island\"\n            {\n            }\n\n"
           "            def BrainState \"Run\""}},
         Severity::Warning, "unreachable-state", "/C/Brain/Main/Island", "Island"},
    };
    return cases;
}

std::string
Apply(const Case &c)
{
    std::string text = kBase;
    for (const Edit &edit : c.edits)
        text = loaderTest::Replaced(text, edit.find, edit.replacement);
    return text;
}

/// Loads and, when the load is clean, compiles /C/Brain of \p stage.
std::vector<LoadDiagnostic>
Diagnose(const UsdStageRefPtr &stage, const SdfPath &root, RigResolver *resolver,
         bool *compiled = nullptr)
{
    std::vector<LoadDiagnostic> diags;
    BrainDesc desc;
    BrainPaths paths;
    Program program;
    const bool loaded = LoadBrain(stage, root, resolver, &desc, &diags, &paths);
    CHECK(loaded == !HasErrors(diags));
    const bool ok = loaded && CompileBrain(desc, paths, &program, &diags);
    if (compiled)
        *compiled = ok;
    return diags;
}

/// A brain that arrives by reference without its rig: every rig target
/// lies outside the reference and is dropped by composition.
const char kAsset[] = R"(#usda 1.0
def Xform "Asset"
{
    def "Rig"
    {
        def "Ctl"
        {
            custom double avars:tx = 0
        }
    }
    def BrainRoot "Brain"
    {
        rel brain:rig = </Asset/Rig>
        def BrainBlackboard "Mem"
        {
            float slot:speed = 0
        }
        def BrainRigBinding "Bind"
        {
            rel brain:source = </Asset/Brain/Mem.slot:speed>
            rel brain:target = </Asset/Rig/Ctl.avars:tx>
            uniform token brain:targetKind = "hostInput"
        }
    }
}
)";

std::string
ReferencingLayer(const std::string &asset)
{
    return "#usda 1.0\n(\n    defaultPrim = \"Shot\"\n)\n\ndef Xform \"Shot\"\n{\n"
           "    def \"Brain\" (\n        references = @" + asset +
           "@</Asset/Brain>\n    )\n    {\n    }\n}\n";
}

bool
WriteText(const std::string &path, const std::string &text)
{
    std::ofstream stream(path, std::ios::binary | std::ios::trunc);
    stream << text;
    return bool(stream.flush());
}

int
WriteCases(const std::string &directory)
{
    TfMakeDirs(directory);
    CHECK(WriteText(directory + "/rig_table.json", kTable));
    CHECK(WriteText(directory + "/valid.usda", kBase));
    std::string index = "valid\t-\t-\t-\trig\n";
    for (const Case &c : Cases()) {
        CHECK(WriteText(directory + "/" + c.name + ".usda", Apply(c)));
        index += std::string(c.name) + "\t" + SeverityName(c.severity) + "\t" +
                 c.code + "\t" + c.path + "\t" + (c.rig ? "rig" : "norig") + "\n";
    }
    CHECK(WriteText(directory + "/lostAsset.usda", kAsset));
    CHECK(WriteText(directory + "/lostTarget.usda",
                    ReferencingLayer("./lostAsset.usda")));
    index += "lostTarget\terror\tlost-target\t/Shot/Brain/Bind.brain:target\t"
             "norig\n";
    CHECK(WriteText(directory + "/cases.tsv", index));
    return loaderTest::Finish("brainLoaderWriteNegativeCases");
}

} // namespace

int
main(int argc, char **argv)
{
    if (argc == 3 && std::string(argv[1]) == "--write")
        return WriteCases(argv[2]);

    RigTableFile file;
    std::string error;
    CHECK(ParseRigTable(kTable, &file, &error));
    TableResolver resolver(file);
    const SdfPath root("/C/Brain");

    // The base is clean: no diagnostic at all, and it compiles.
    {
        const UsdStageRefPtr stage = loaderTest::StageFromText(kBase);
        CHECK(stage);
        bool compiled = false;
        const std::vector<LoadDiagnostic> diags =
            Diagnose(stage, root, &resolver, &compiled);
        if (!diags.empty())
            loaderTest::Print(diags);
        CHECK(diags.empty());
        CHECK(compiled);
    }

    // The engine hints the translators read, authored with their API
    // schemas, are hints: no diagnostic at all (the runtime ignores them),
    // and the compiled program is the base's.
    {
        std::string text = loaderTest::Replaced(
            kBase, "def BrainRoot \"Brain\"\n    {",
            "def BrainRoot \"Brain\" (\n"
            "        prepend apiSchemas = [\"BrainUnrealAPI\", \"BrainOmniAPI\"]\n"
            "    )\n    {\n"
            "        uniform asset brain:unreal:assetPath = @/Game/C@\n"
            "        uniform asset brain:unreal:skeleton = @/Game/C/SK_C@\n"
            "        uniform asset brain:omni:assetPath = @c.usda@");
        text = loaderTest::Replaced(
            text, "def BrainRigBinding \"Bind\"\n        {",
            "def BrainRigBinding \"Bind\" (\n"
            "            prepend apiSchemas = [\"BrainGodotAPI\", \"BrainUnityAPI\", "
            "\"BrainUnrealAPI\", \"BrainOmniAPI\"]\n"
            "        )\n        {\n"
            "            uniform string brain:godot:rigTarget = \"Mod\"\n"
            "            uniform bool brain:unity:bake = true\n"
            "            uniform string brain:unreal:rigTarget = \"CR.Ctl\"\n"
            "            uniform bool brain:omni:bake = true");
        text = loaderTest::Replaced(
            text, "def BrainLayerDrive \"Drive\"\n        {",
            "def BrainLayerDrive \"Drive\" (\n"
            "            prepend apiSchemas = [\"BrainGodotAPI\"]\n"
            "        )\n        {\n"
            "            uniform bool brain:godot:bake = true");
        const UsdStageRefPtr stage = loaderTest::StageFromText(text);
        CHECK(stage);
        bool compiled = false;
        const std::vector<LoadDiagnostic> diags =
            Diagnose(stage, root, &resolver, &compiled);
        if (!diags.empty())
            loaderTest::Print(diags);
        CHECK(diags.empty());
        CHECK(compiled);
        // A hint without its API schema is still an unknown property.
        const UsdStageRefPtr bare = loaderTest::StageFromText(
            loaderTest::Replaced(kBase, "def BrainLayerDrive \"Drive\"\n        {",
                                 "def BrainLayerDrive \"Drive\"\n        {\n"
                                 "            uniform bool brain:godot:bake = true"));
        CHECK(loaderTest::Has(Diagnose(bare, root, &resolver, &compiled),
                              Severity::Error, "unknown-property",
                              "/C/Brain/Drive.brain:godot:bake", ""));
    }

    size_t codes = 0;
    std::vector<std::string> seen;
    for (const Case &c : Cases()) {
        const UsdStageRefPtr stage = loaderTest::StageFromText(Apply(c));
        if (!stage) {
            ++loaderTest::failures;
            std::printf("FAIL: case %s does not open\n", c.name);
            continue;
        }
        bool compiled = false;
        const std::vector<LoadDiagnostic> diags =
            Diagnose(stage, root, c.rig ? &resolver : nullptr, &compiled);
        const bool found =
            loaderTest::Has(diags, c.severity, c.code, c.path, c.part);
        if (!found) {
            ++loaderTest::failures;
            std::printf("FAIL: case %s: expected %s [%s] at %s holding \"%s\"; "
                        "got:\n", c.name, SeverityName(c.severity), c.code,
                        c.path, c.part);
            loaderTest::Print(diags);
        }
        // An error fails the compile; a warning or a note does not.
        if (c.severity == Severity::Error && compiled) {
            ++loaderTest::failures;
            std::printf("FAIL: case %s compiled despite its error\n", c.name);
        }
        if (c.severity != Severity::Error && !compiled) {
            ++loaderTest::failures;
            std::printf("FAIL: case %s did not compile:\n", c.name);
            loaderTest::Print(diags);
        }
        // Every diagnostic names a prim under the stage and formats as
        // path:property: severity [code]: message.
        for (const LoadDiagnostic &diagnostic : diags) {
            CHECK(!diagnostic.path.IsEmpty());
            CHECK(!diagnostic.code.empty() && !diagnostic.message.empty());
            const std::string line = FormatDiagnostic(diagnostic);
            CHECK(line.find(std::string(": ") +
                            SeverityName(diagnostic.severity) + " [" +
                            diagnostic.code + "]: ") != std::string::npos);
        }
        if (std::find(seen.begin(), seen.end(), c.code) == seen.end()) {
            seen.push_back(c.code);
            ++codes;
        }
    }
    CHECK(codes >= 30);

    // Several problems at once are all reported: the walk does not stop.
    {
        std::string text = kBase;
        for (const char *name : {"unknownProperty", "badToken", "unknownOp",
                                 "wrongTarget", "rigTargetControlPrim",
                                 "bridgeWithoutSafety"})
            for (const Case &c : Cases())
                if (std::string(c.name) == name)
                    for (const Edit &edit : c.edits)
                        text = loaderTest::Replaced(text, edit.find,
                                                    edit.replacement);
        const UsdStageRefPtr stage = loaderTest::StageFromText(text);
        CHECK(stage);
        const std::vector<LoadDiagnostic> diags = Diagnose(stage, root, &resolver);
        for (const char *code : {"unknown-property", "bad-token", "unknown-op",
                                 "wrong-target", "rig-target",
                                 "bridge-without-safety"})
            CHECK(loaderTest::Has(diags, Severity::Error, code));
        CHECK(loaderTest::Count(diags, Severity::Error) >= 6);
    }

    // Targets dropped by composition.
    {
        const SdfLayerRefPtr asset = loaderTest::LayerFromText(kAsset);
        CHECK(asset);
        const UsdStageRefPtr stage =
            loaderTest::StageFromText(ReferencingLayer(asset->GetIdentifier()));
        CHECK(stage);
        const std::vector<LoadDiagnostic> diags =
            Diagnose(stage, SdfPath("/Shot/Brain"), nullptr);
        CHECK(loaderTest::Has(diags, Severity::Error, "lost-target",
                              "/Shot/Brain/Bind.brain:target",
                              "names </Asset/Rig/Ctl.avars:tx>"));
        CHECK(loaderTest::Has(diags, Severity::Error, "lost-target",
                              "/Shot/Brain.brain:rig"));
        // The lost target is reported once, not again as a missing one.
        CHECK(!loaderTest::Has(diags, Severity::Error, "missing-target"));
        // The asset itself, opened directly, is fine but for its rig.
        const UsdStageRefPtr direct = UsdStage::Open(asset);
        const std::vector<LoadDiagnostic> own =
            Diagnose(direct, SdfPath("/Asset/Brain"), nullptr);
        CHECK(!loaderTest::Has(own, Severity::Error, "lost-target"));
        CHECK(loaderTest::Has(own, Severity::Error, "rig-unbound"));
    }

    // One target of several dropped by composition: the others survive,
    // and the dropped one once went unreported (the state lost its
    // second onEnter output silently).
    {
        const std::string partial = loaderTest::Replaced(
            loaderTest::Replaced(
                kAsset, "        def BrainRigBinding \"Bind\"\n",
                "        def BrainStateMachine \"M\"\n        {\n"
                "            rel brain:initial = </Asset/Brain/M/S>\n"
                "            def BrainState \"S\"\n            {\n"
                "                rel brain:onEnter = [</Asset/Brain/Bind>, "
                "</Asset/Extra>]\n            }\n        }\n"
                "        def BrainRigBinding \"Bind\"\n"),
            "    def \"Rig\"\n", "    def BrainEvent \"Extra\"\n    {\n    }\n"
                                 "    def \"Rig\"\n");
        const SdfLayerRefPtr asset = loaderTest::LayerFromText(partial);
        CHECK(asset);
        const UsdStageRefPtr stage =
            loaderTest::StageFromText(ReferencingLayer(asset->GetIdentifier()));
        CHECK(stage);
        const std::vector<LoadDiagnostic> diags =
            Diagnose(stage, SdfPath("/Shot/Brain"), nullptr);
        CHECK(loaderTest::Has(diags, Severity::Error, "lost-target",
                              "/Shot/Brain/M/S.brain:onEnter",
                              "names </Asset/Extra>"));
        CHECK(loaderTest::Has(diags, Severity::Error, "lost-target",
                              "/Shot/Brain/M/S.brain:onEnter",
                              "that one of its targets does not"));
        // The surviving target is not reported.
        CHECK(!loaderTest::Has(diags, Severity::Error, "lost-target",
                               "/Shot/Brain/M/S.brain:onEnter",
                               "names </Asset/Brain/Bind>"));
    }

    // Not a brain at all.
    {
        const UsdStageRefPtr stage = loaderTest::StageFromText(kBase);
        BrainDesc desc;
        std::vector<LoadDiagnostic> diags;
        CHECK(!LoadBrain(stage, SdfPath("/C/Rig"), nullptr, &desc, &diags));
        CHECK(loaderTest::Has(diags, Severity::Error, "no-brain", "/C/Rig",
                              "not a BrainRoot"));
        diags.clear();
        CHECK(!LoadBrain(stage, SdfPath("/C/Nowhere"), nullptr, &desc, &diags));
        CHECK(loaderTest::Has(diags, Severity::Error, "no-brain", "/C/Nowhere"));
        CHECK(!LoadBrain(UsdStagePtr(), root, nullptr, &desc, nullptr));
    }

    // A deactivated or merely over'd prim is not part of the brain.
    {
        std::string text = loaderTest::Replaced(
            kBase, "        def BrainTapBinding \"Tap\"\n",
            "        def BrainTapBinding \"Tap\" (\n            active = false\n"
            "        )\n");
        text = loaderTest::Replaced(text, "        def BrainEvent \"Ev\"",
                                    "        over BrainEvent \"Ev\"");
        const UsdStageRefPtr stage = loaderTest::StageFromText(text);
        CHECK(stage);
        BrainDesc desc;
        std::vector<LoadDiagnostic> diags;
        CHECK(LoadBrain(stage, root, &resolver, &desc, &diags));
        CHECK(desc.taps.empty());
        CHECK_EQ(desc.outputs.size(), 2u); // Bind and Drive; no Ev
    }

    return loaderTest::Finish("brainLoaderDiagnostics");
}
