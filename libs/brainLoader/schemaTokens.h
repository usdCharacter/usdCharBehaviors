#ifndef BRAIN_LOADER_SCHEMA_TOKENS_H
#define BRAIN_LOADER_SCHEMA_TOKENS_H

/// Every usdBrain schema name the scene walk uses: prim type names,
/// property names, allowed token values and the documented conventions
/// that no schema can declare. Nothing else in brainLoader or brainc
/// spells a schema name. The brainLoaderSchemaTokens test checks each
/// entry against libs/usdBrain/resources/generatedSchema.usda, so this
/// header cannot drift from the schema.
///
/// The lists are X-macros: X(identifier, "text"). Tokens() gives them as
/// TfToken members; AllSchemaTokens() gives them with their category.

#include <pxr/base/tf/token.h>

#include <vector>

namespace brainLoader {

/// Concrete prim types of generatedSchema.usda.
#define BRAINLOADER_PRIM_TYPE_TOKENS(X)                                      \
    X(BrainRoot, "BrainRoot")                                                \
    X(BrainIntentSource, "BrainIntentSource")                                \
    X(BrainIntentChannel, "BrainIntentChannel")                              \
    X(BrainInputMap, "BrainInputMap")                                        \
    X(BrainInputContext, "BrainInputContext")                                \
    X(BrainStateMachine, "BrainStateMachine")                                \
    X(BrainState, "BrainState")                                              \
    X(BrainTransition, "BrainTransition")                                    \
    X(BrainLogicNode, "BrainLogicNode")                                      \
    X(BrainBlackboard, "BrainBlackboard")                                    \
    X(BrainTapBinding, "BrainTapBinding")                                    \
    X(BrainSensor, "BrainSensor")                                            \
    X(BrainGoal, "BrainGoal")                                                \
    X(BrainRigBinding, "BrainRigBinding")                                    \
    X(BrainLayerDrive, "BrainLayerDrive")                                    \
    X(BrainLocomotion, "BrainLocomotion")                                    \
    X(BrainEvent, "BrainEvent")                                              \
    X(BrainSafety, "BrainSafety")                                            \
    X(BrainHardwareBridge, "BrainHardwareBridge")                            \
    X(BrainInteractionPoint, "BrainInteractionPoint")

/// Properties declared by a class of generatedSchema.usda.
#define BRAINLOADER_PROPERTY_TOKENS(X)                                       \
    X(id, "brain:id")                                                        \
    X(consumes, "brain:consumes")                                            \
    X(active, "brain:active")                                                \
    X(activeWhen, "brain:activeWhen")                                        \
    X(tickRate, "brain:tickRate")                                            \
    X(innerRate, "brain:innerRate")                                          \
    X(seed, "brain:seed")                                                    \
    X(formatVersion, "brain:formatVersion")                                  \
    X(rig, "brain:rig")                                                      \
    X(entry, "brain:entry")                                                  \
    X(manipReleaseBlend, "brain:manip:releaseBlend")                         \
    X(manipCommit, "brain:manip:commit")                                     \
    X(manipLayer, "brain:manip:layer")                                       \
    X(manipHeldSlot, "brain:manip:heldSlot")                                 \
    X(manipPauseWhileHeld, "brain:manip:pauseWhileHeld")                     \
    X(inertializers, "brain:inertializers")                                  \
    X(sourceKind, "brain:sourceKind")                                        \
    X(priority, "brain:priority")                                            \
    X(arbitration, "brain:arbitration")                                      \
    X(enabled, "brain:enabled")                                              \
    X(upstream, "brain:upstream")                                            \
    X(semantic, "brain:semantic")                                            \
    X(valueType, "brain:valueType")                                          \
    X(direction, "brain:direction")                                          \
    X(range, "brain:range")                                                  \
    X(slot, "brain:slot")                                                    \
    X(initial, "brain:initial")                                              \
    X(maxTransitionsPerTick, "brain:maxTransitionsPerTick")                  \
    X(onEnter, "brain:onEnter")                                              \
    X(onUpdate, "brain:onUpdate")                                            \
    X(onExit, "brain:onExit")                                                \
    X(minDuration, "brain:minDuration")                                      \
    X(resetOnEnter, "brain:resetOnEnter")                                    \
    X(to, "brain:to")                                                        \
    X(fromAny, "brain:fromAny")                                              \
    X(guard, "brain:guard")                                                  \
    X(blendTime, "brain:blendTime")                                          \
    X(blendCurve, "brain:blendCurve")                                        \
    X(interruptible, "brain:interruptible")                                  \
    X(blendMode, "brain:blendMode")                                          \
    X(op, "brain:op")                                                        \
    X(opVersion, "brain:opVersion")                                          \
    X(scope, "brain:scope")                                                  \
    X(tap, "brain:tap")                                                      \
    X(reduce, "brain:reduce")                                                \
    X(confidence, "brain:confidence")                                        \
    X(sensorKind, "brain:sensorKind")                                        \
    X(fov, "brain:fov")                                                      \
    X(rate, "brain:rate")                                                    \
    X(origin, "brain:origin")                                                \
    X(filterTags, "brain:filterTags")                                        \
    X(resultSlot, "brain:resultSlot")                                        \
    X(score, "brain:score")                                                  \
    X(weight, "brain:weight")                                                \
    X(commitTime, "brain:commitTime")                                        \
    X(enter, "brain:enter")                                                  \
    X(source, "brain:source")                                                \
    X(target, "brain:target")                                                \
    X(targetKind, "brain:targetKind")                                        \
    X(space, "brain:space")                                                  \
    X(smoothing, "brain:smoothing")                                          \
    X(holdOnExit, "brain:holdOnExit")                                        \
    X(layer, "brain:layer")                                                  \
    X(value, "brain:value")                                                  \
    X(fadeTime, "brain:fadeTime")                                            \
    X(clip, "brain:clip")                                                    \
    X(param, "brain:param")                                                  \
    X(loop, "brain:loop")                                                    \
    X(syncGroup, "brain:syncGroup")                                          \
    X(syncRole, "brain:syncRole")                                            \
    X(mode, "brain:mode")                                                    \
    X(move, "brain:move")                                                    \
    X(root, "brain:root")                                                    \
    X(maxSpeed, "brain:maxSpeed")                                            \
    X(maxAccel, "brain:maxAccel")                                            \
    X(turnRate, "brain:turnRate")                                            \
    X(gaitOp, "brain:gaitOp")                                                \
    X(deterministic, "brain:deterministic")                                  \
    X(label, "brain:label")                                                  \
    X(trigger, "brain:trigger")                                              \
    X(edge, "brain:edge")                                                    \
    X(window, "brain:window")                                                \
    X(payload, "brain:payload")                                              \
    X(safety, "brain:safety")                                                \
    X(joints, "brain:joints")                                                \
    X(hardwareJoints, "brain:hardwareJoints")                                \
    X(hardwareAxes, "brain:hardwareAxes")                                    \
    X(bridgeKind, "brain:bridgeKind")                                        \
    X(guards, "brain:guards")                                                \
    X(maxVelocity, "brain:maxVelocity")                                      \
    X(maxTorque, "brain:maxTorque")                                          \
    X(limits, "brain:limits")                                                \
    X(watchdog, "brain:watchdog")                                            \
    X(estop, "brain:estop")                                                  \
    X(onTrip, "brain:onTrip")

/// Values of a schema attribute's allowedTokens.
#define BRAINLOADER_VALUE_TOKENS(X)                                          \
    X(player, "player")                                                      \
    X(ai, "ai")                                                              \
    X(timeline, "timeline")                                                  \
    X(network, "network")                                                    \
    X(script, "script")                                                      \
    X(override_, "override")                                                 \
    X(blend, "blend")                                                        \
    X(max, "max")                                                            \
    X(move_, "move")                                                         \
    X(look, "look")                                                          \
    X(action, "action")                                                      \
    X(custom, "custom")                                                      \
    X(bool_, "bool")                                                         \
    X(float_, "float")                                                       \
    X(float2, "float2")                                                      \
    X(float3, "float3")                                                      \
    X(quatf, "quatf")                                                        \
    X(event, "event")                                                        \
    X(in, "in")                                                              \
    X(out, "out")                                                            \
    X(linear, "linear")                                                      \
    X(smoothstep, "smoothstep")                                              \
    X(easeIn, "easeIn")                                                      \
    X(easeOut, "easeOut")                                                    \
    X(crossfade, "crossfade")                                                \
    X(inertialize, "inertialize")                                            \
    X(latest, "latest")                                                      \
    X(any, "any")                                                            \
    X(all, "all")                                                            \
    X(min, "min")                                                            \
    X(sight, "sight")                                                        \
    X(hearing, "hearing")                                                    \
    X(navQuery, "navQuery")                                                  \
    X(raycast, "raycast")                                                    \
    X(proximity, "proximity")                                                \
    X(control, "control")                                                    \
    X(ikGoal, "ikGoal")                                                      \
    X(moverInput, "moverInput")                                              \
    X(hostInput, "hostInput")                                                \
    X(world, "world")                                                        \
    X(character, "character")                                                \
    X(parent, "parent")                                                      \
    X(rootMotion, "rootMotion")                                              \
    X(capsule, "capsule")                                                    \
    X(procedural, "procedural")                                              \
    X(learned, "learned")                                                    \
    X(rising, "rising")                                                      \
    X(falling, "falling")                                                    \
    X(level, "level")                                                        \
    X(none, "none")                                                          \
    X(animation, "animation")                                                \
    X(default_, "default")                                                   \
    X(layer_, "layer")                                                       \
    X(loop_, "loop")                                                         \
    X(once, "once")                                                          \
    X(pingPong, "pingPong")                                                  \
    X(auto_, "auto")                                                         \
    X(leader, "leader")                                                      \
    X(follower, "follower")                                                  \
    X(holdPose, "holdPose")                                                  \
    X(damp, "damp")                                                          \
    X(zeroTorque, "zeroTorque")                                              \
    X(ros2Control, "ros2_control")

/// Applied API schemas of generatedSchema.usda (typeless classes). The
/// scene walk compiles none of them: the input profile is skipped and the
/// engine hints are for the translators (the runtime ignores them).
#define BRAINLOADER_API_SCHEMA_TOKENS(X)                                     \
    X(BrainInputBindingAPI, "BrainInputBindingAPI")                          \
    X(BrainRigAPI, "BrainRigAPI")                                            \
    X(BrainUnrealAPI, "BrainUnrealAPI")                                      \
    X(BrainUnityAPI, "BrainUnityAPI")                                        \
    X(BrainGodotAPI, "BrainGodotAPI")                                        \
    X(BrainOmniAPI, "BrainOmniAPI")

/// Property namespaces of the API schemas: each prefixes at least one
/// property of generatedSchema.usda. bindingPrefix + <instance> + ":" +
/// a binding property name names a BrainInputBindingAPI property; the
/// hint prefixes are the four engine hint namespaces.
#define BRAINLOADER_NAMESPACE_TOKENS(X)                                      \
    X(bindingPrefix, "brain:binding:")                                       \
    X(hintUnreal, "brain:unreal:")                                           \
    X(hintUnity, "brain:unity:")                                             \
    X(hintGodot, "brain:godot:")                                             \
    X(hintOmni, "brain:omni:")

/// Base names of the multiple-apply BrainInputBindingAPI's properties:
/// brain:binding:__INSTANCE_NAME__:<name> in generatedSchema.usda.
#define BRAINLOADER_BINDING_TOKENS(X)                                        \
    X(bindingDevice, "device")                                               \
    X(bindingTrigger, "trigger")                                             \
    X(bindingDeadzone, "deadzone")                                           \
    X(bindingHoldTime, "holdTime")                                           \
    X(bindingTapTime, "tapTime")                                             \
    X(bindingModifiers, "modifiers")                                         \
    X(bindingChannel, "channel")                                             \
    X(bindingContext, "context")

/// Conventions documented in libs/usdBrain/README.md ("Conventions that
/// are not schema properties"); no schema declares them.
///   slotPrefix, inputsPrefix, outputsPrefix: the namespaces of Blackboard
///     slots and LogicNode parameters.
///   channelDefault: BrainIntentChannel brain:default.
///   merge, mergeMax, mergeOr, mergeSum: the slot customData key and its
///     values (max and or are also schema value tokens; listed apart
///     because their meaning here comes from the convention).
///   int_: the one slot type that is not a channel value type.
///   Scope: the grouping prim type.
#define BRAINLOADER_CONVENTION_TOKENS(X)                                     \
    X(slotPrefix, "slot:")                                                   \
    X(inputsPrefix, "inputs:")                                               \
    X(outputsPrefix, "outputs:")                                             \
    X(channelDefault, "brain:default")                                       \
    X(merge, "merge")                                                        \
    X(mergeMax, "max")                                                       \
    X(mergeOr, "or")                                                         \
    X(mergeSum, "sum")                                                       \
    X(int_, "int")                                                           \
    X(Scope, "Scope")

/// Names of usdRig's schemas the rig target rules use (rigResolver.h).
/// Not usdBrain schema names; checked by nothing here.
///   rigInfluence: RigExecAnimLayer's weight attribute, the host input a
///     LayerDrive writes.
///   rigPosedSpace: the single transform host input a bake gives every
///     RigExecControl and RigExecJoint, <prim>.posed:space (matrix4d, the
///     posed transform in asset space); rigAvarsPrefix: the namespace of
///     its scalar avar inputs (avars:tx ... avars:sz, rotations degrees).
///   rigInputsTime ... rigInputsDuration: the driven inputs of the four
///     proposed blend ops (libs/brainRigOps/schema.usda, a proposal):
///     a clip player's or blend space's time, weight and parameters, an
///     inertializer's trigger and duration.
///   rigLength: the clip length attribute of RigExecClipPlayer and
///     RigExecBlendSpace in the same proposal, seconds.
///   RigExec*: the rig prim types a target is checked against when the
///     prim is typed (the examples' rig prims are typeless stand-ins).
///   physicsLowerLimit, physicsUpperLimit: UsdPhysicsRevoluteJoint's limit
///     attributes (degrees), which a Safety's brain:limits reads from the
///     bridge's joint prims: RigExecJoint has no limit attributes.
#define BRAINLOADER_RIG_TOKENS(X)                                            \
    X(rigInfluence, "rigExec:influence")                                     \
    X(rigPosedSpace, "posed:space")                                          \
    X(rigAvarsPrefix, "avars:")                                              \
    X(rigInputsTime, "inputs:time")                                          \
    X(rigInputsWeight, "inputs:weight")                                      \
    X(rigInputsParamX, "inputs:paramX")                                      \
    X(rigInputsParamY, "inputs:paramY")                                      \
    X(rigInputsTrigger, "inputs:trigger")                                    \
    X(rigInputsDuration, "inputs:duration")                                  \
    X(rigLength, "rigExec:length")                                           \
    X(RigExecClipPlayer, "RigExecClipPlayer")                                \
    X(RigExecBlendSpace, "RigExecBlendSpace")                                \
    X(RigExecInertialize, "RigExecInertialize")                              \
    X(RigExecAnimLayer, "RigExecAnimLayer")                                  \
    X(RigExecJoint, "RigExecJoint")                                          \
    X(physicsLowerLimit, "physics:lowerLimit")                               \
    X(physicsUpperLimit, "physics:upperLimit")

struct SchemaTokensType {
#define BRAINLOADER_TOKEN_MEMBER(identifier, text)                           \
    const pxr::TfToken identifier{text, pxr::TfToken::Immortal};
    BRAINLOADER_PRIM_TYPE_TOKENS(BRAINLOADER_TOKEN_MEMBER)
    BRAINLOADER_PROPERTY_TOKENS(BRAINLOADER_TOKEN_MEMBER)
    BRAINLOADER_VALUE_TOKENS(BRAINLOADER_TOKEN_MEMBER)
    BRAINLOADER_CONVENTION_TOKENS(BRAINLOADER_TOKEN_MEMBER)
    BRAINLOADER_RIG_TOKENS(BRAINLOADER_TOKEN_MEMBER)
    BRAINLOADER_API_SCHEMA_TOKENS(BRAINLOADER_TOKEN_MEMBER)
    BRAINLOADER_NAMESPACE_TOKENS(BRAINLOADER_TOKEN_MEMBER)
    BRAINLOADER_BINDING_TOKENS(BRAINLOADER_TOKEN_MEMBER)
#undef BRAINLOADER_TOKEN_MEMBER
};

/// The tokens. Thread-safe; lives for the life of the process.
const SchemaTokensType &Tokens();

enum class SchemaTokenKind {
    PrimType,
    Property,
    Value,
    Convention,
    Rig,
    ApiSchema,
    Namespace,
    BindingProperty
};

struct SchemaTokenEntry {
    SchemaTokenKind kind;
    const char *identifier;
    const char *text;
};

/// Every entry of the lists above, in the order they are written.
const std::vector<SchemaTokenEntry> &AllSchemaTokens();

} // namespace brainLoader

#endif
