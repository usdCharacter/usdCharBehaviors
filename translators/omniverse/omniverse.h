#ifndef USDBRAIN_TRANSLATORS_OMNIVERSE_OMNIVERSE_H
#define USDBRAIN_TRANSLATORS_OMNIVERSE_OMNIVERSE_H

/// The Omniverse translator: the design's Action Graph and Animation Graph
/// adapter, the first of the four translators. It writes one USD layer:
///
/// - an Action Graph in OmniGraph's USD layout (verified against NVIDIA's
///   "OmniGraph and USD" page as the spec cites it): an OmniGraph prim with
///   evaluator:type = "execution" and fileFormatVersion (int2), OmniGraphNode
///   children with node:type and node:typeVersion, inputs: and outputs:
///   attributes, and inputs:x.connect connections. It holds the guard logic
///   (compare and boolean nodes writing one variable per condition), the
///   intents, an on-tick node with a fixed-step accumulator, and the
///   brain-only nodes (tap read, rig binding, layer drive, event,
///   locomotion) in their own node:type namespace, "usdBrain.", with the
///   brain's data in customData so Kit preserves and ignores it;
/// - graph variables for the blackboard slots (layout UNVERIFIED);
/// - an Animation Graph holding the state machines (prim types and
///   attribute names UNVERIFIED: one table, OmniAnimGraphNames(), marked
///   provisional in the layer and in every report).
///
/// The reader turns such a layer back into a BrainDesc and its context, so
/// a write, a read and a write again give the same bytes, and nodes it does
/// not know are kept as they are on a re-export.

#include "translators/core/translator.h"

#include <string>
#include <vector>

namespace brainXlate {

/// The names the Animation Graph half is written with. NOT VERIFIED against
/// a Kit file: the spec marks Animation Graph prim types and variable
/// layouts unverified. Every name the writer and the reader use for it is
/// here, so confirming them against a .usda saved from Kit changes this
/// table only.
struct OmniAnimGraphNames {
    const char *graphType;        // the graph prim
    const char *stateMachineType;
    const char *stateType;
    const char *transitionType;
    const char *initialState;     // rel on a state machine
    const char *transitionTarget; // rel on a transition
    const char *condition;        // token: the Action Graph variable it reads
    const char *duration;         // float, seconds of cross-fade
    const char *skelRoot;         // rel: the SkelRoot the graph animates
};

const OmniAnimGraphNames &OmniAnimGraphNames_();

/// The OmniGraph node types the writer uses, and whether the type name
/// itself is verified (only the layout is; see the README).
struct OmniNodeType {
    const char *role;     // "onTick", "compare", ...
    const char *nodeType; // node:type
    int typeVersion;
    bool verified;
};

const std::vector<OmniNodeType> &OmniNodeTypes();

/// The node:type namespace of the brain-only nodes.
inline constexpr const char *kOmniBrainNamespace = "usdBrain.";

/// Reads a layer written by the Omniverse translator. Fills \p desc and
/// \p context (ids, hints, rig input names) with what the writer needs to
/// write the same layer again, and lists the paths of the OmniGraphNode
/// prims whose node:type it does not know in \p unknownNodes. False with
/// the reason when the text is not such a layer.
bool ReadOmniLayer(const std::string &text, brain::BrainDesc *desc,
                   TranslateContext *context,
                   std::vector<std::string> *unknownNodes, std::string *error);

/// Structural checks of an OmniGraph layer: every OmniGraph prim has
/// evaluator:type and an int2 fileFormatVersion, every OmniGraphNode has
/// node:type and node:typeVersion, every connection names an attribute that
/// exists in the layer. The problems, empty when there is none.
std::vector<std::string> CheckOmniLayer(const std::string &text);

} // namespace brainXlate

#endif
