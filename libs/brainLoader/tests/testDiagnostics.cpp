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
    { "name": "/C/Rig/Root", "kind": "matrix4d" }
  ],
  "opOutputs": [
    { "name": "/C/Rig/Foot.outputs:contact", "types": ["bool"] }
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
        {"bridgeNotCompiled",
         {InBrain("        def BrainSafety \"Safe\"\n        {\n        }\n"
                  "        def BrainHardwareBridge \"Hw\"\n        {\n"
                  "            rel brain:safety = </C/Brain/Safe>\n        }")},
         Severity::Warning, "not-compiled", "/C/Brain/Hw", "BrainHardwareBridge"},

        // --- authored, valid, and not compiled yet ----------------------------
        {"clipNotCompiled",
         {{"rel brain:layer = </C/Rig/Layer>",
           "rel brain:layer = </C/Rig/Layer>\n"
           "            rel brain:clip = </C/Rig/Root>\n"
           "            double brain:rate = 2"}},
         Severity::Warning, "not-compiled", "/C/Brain/Drive.brain:clip",
         "not compiled in this version: brain:clip"},
        {"clipOnlyLeftOut",
         {{"rel brain:layer = </C/Rig/Layer>", "rel brain:clip = </C/Rig/Root>"}},
         Severity::Warning, "not-compiled", "/C/Brain/Main/Run.brain:onEnter",
         "left out of the program"},
        {"manipCommit",
         {{"uniform double brain:tickRate = 60",
           "uniform double brain:tickRate = 60\n"
           "        uniform token brain:manip:commit = \"layer\"\n"
           "        rel brain:manip:layer = </C/Rig/Layer>"}},
         Severity::Warning, "not-compiled", "/C/Brain.brain:manip:commit",
         "brain:manip:commit = \"layer\""},
        {"gaitOp",
         {InBrain("        def BrainLocomotion \"Walk\"\n        {\n"
                  "            rel brain:move = </C/Brain/Mem.slot:move>\n"
                  "            rel brain:root = </C/Rig/Root>\n"
                  "            rel brain:gaitOp = </C/Rig/Foot>\n        }")},
         Severity::Warning, "not-compiled", "/C/Brain/Walk.brain:gaitOp",
         "brain:gaitOp"},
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
