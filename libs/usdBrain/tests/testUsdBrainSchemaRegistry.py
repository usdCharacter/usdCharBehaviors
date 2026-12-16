"""The plugin registers, and the schema registry holds exactly the types and
properties of the design spec.

EXPECTED below is transcribed from the spec's property tables (Root and
inputs; Logic and memory; Outputs and external; Blended animation, "What the
brain adds"; Direct manipulation, "BrainRoot properties for manipulation";
the IntentChannel paragraph for brain:range and brain:direction; and
"Stable ids" for brain:id). It is written independently of schema.usda, so a
slip in either shows up as a difference here.

Four properties go beyond the spec's tables, each one of the spec additions
numbered in libs/usdBrain/SPEC_NOTES.md: BrainRoot brain:manip:pauseWhileHeld
(the spec's open question on held drags, answered as an option), BrainRoot
and BrainTransition brain:inertializers (which RigExecInertialize ops an
inertialize transition pulses), and BrainHardwareBridge brain:hardwareAxes
(the hinge axis of each joint). They are transcribed from SPEC_NOTES.md, as
are the relationship target kinds in REL_TARGETS.
"""

import os
import unittest

import usdBrainTestSupport as support

from pxr import Gf, Sdf, Tf, Usd, UsdGeom

U = Sdf.VariabilityUniform
V = Sdf.VariabilityVarying
NONE = None  # the spec's Default "none": no fallback value

# type name -> {attribute: (Sdf type, variability, default, allowedTokens)}
ATTRIBUTES = {
    "BrainRoot": {
        "brain:tickRate": ("double", U, 60.0, None),
        "brain:innerRate": ("double", U, 0.0, None),
        "brain:seed": ("int", U, 0, None),
        "brain:formatVersion": ("int", U, 1, None),
        "brain:manip:releaseBlend": ("double", U, 0.2, None),
        "brain:manip:commit": ("token", U, "none",
                               ["none", "animation", "default", "layer"]),
        # Spec addition (SPEC_NOTES.md).
        "brain:manip:pauseWhileHeld": ("bool", U, False, None),
    },
    "BrainIntentSource": {
        "brain:sourceKind": ("token", U, "player",
                             ["player", "ai", "timeline", "network", "script"]),
        "brain:priority": ("int", U, 0, None),
        "brain:arbitration": ("token", U, "override",
                              ["override", "blend", "max"]),
        "brain:enabled": ("bool", V, True, None),
    },
    "BrainIntentChannel": {
        "brain:semantic": ("token", U, "custom",
                           ["move", "look", "action", "custom"]),
        "brain:valueType": ("token", U, "float",
                            ["bool", "float", "float2", "float3", "quatf",
                             "event"]),
        "brain:range": ("float2", U, NONE, None),
        "brain:direction": ("token", U, "in", ["in", "out"]),
    },
    "BrainInputMap": {},
    "BrainInputContext": {
        "brain:priority": ("int", U, 0, None),
        "brain:consumes": ("bool", U, True, None),
        "brain:active": ("bool", V, False, None),
    },
    "BrainStateMachine": {
        "brain:maxTransitionsPerTick": ("int", U, 1, None),
    },
    "BrainState": {
        "brain:minDuration": ("double", U, 0.0, None),
        "brain:resetOnEnter": ("bool", U, True, None),
    },
    "BrainTransition": {
        "brain:fromAny": ("bool", U, False, None),
        "brain:priority": ("int", U, 0, None),
        "brain:blendTime": ("double", U, 0.2, None),
        "brain:blendCurve": ("token", U, "smoothstep",
                             ["linear", "smoothstep", "easeIn", "easeOut"]),
        "brain:interruptible": ("bool", U, True, None),
        "brain:blendMode": ("token", U, "crossfade",
                            ["crossfade", "inertialize"]),
    },
    "BrainLogicNode": {
        "brain:op": ("token", U, NONE, None),
        "brain:opVersion": ("int", U, 1, None),
    },
    "BrainBlackboard": {
        "brain:scope": ("token", U, "character", ["character"]),
    },
    "BrainTapBinding": {
        "brain:reduce": ("token", U, "latest",
                         ["latest", "any", "all", "min", "max"]),
        "brain:confidence": ("float", U, 1.0, None),
    },
    "BrainSensor": {
        "brain:sensorKind": ("token", U, "sight",
                             ["sight", "hearing", "navQuery", "raycast",
                              "proximity"]),
        "brain:range": ("double", U, 15.0, None),
        "brain:fov": ("double", U, 110.0, None),
        "brain:rate": ("double", U, 10.0, None),
        "brain:filterTags": ("token[]", U, [], None),
    },
    "BrainGoal": {
        "brain:weight": ("double", U, 1.0, None),
        "brain:commitTime": ("double", U, 1.0, None),
    },
    "BrainRigBinding": {
        "brain:targetKind": ("token", U, "control",
                             ["control", "ikGoal", "moverInput", "hostInput"]),
        "brain:space": ("token", U, "character",
                        ["world", "character", "parent"]),
        "brain:weight": ("double", V, 1.0, None),
        "brain:smoothing": ("double", U, 0.0, None),
        "brain:holdOnExit": ("bool", U, False, None),
    },
    "BrainLayerDrive": {
        "brain:value": ("double", V, 1.0, None),
        "brain:fadeTime": ("double", U, 0.15, None),
        "brain:range": ("double2", U, Gf.Vec2d(0, 1), None),
        "brain:rate": ("double", V, 1.0, None),
        "brain:loop": ("token", U, "loop", ["loop", "once", "pingPong"]),
        "brain:syncGroup": ("token", U, NONE, None),
        "brain:syncRole": ("token", U, "auto", ["auto", "leader", "follower"]),
    },
    "BrainLocomotion": {
        "brain:mode": ("token", U, "capsule",
                       ["rootMotion", "capsule", "procedural", "learned"]),
        "brain:maxSpeed": ("double", U, 5.0, None),
        "brain:maxAccel": ("double", U, 10.0, None),
        "brain:turnRate": ("double", U, 540.0, None),
        "brain:deterministic": ("bool", U, True, None),
    },
    "BrainEvent": {
        "brain:label": ("token", U, NONE, None),
        "brain:edge": ("token", U, "rising", ["rising", "falling", "level"]),
        "brain:window": ("double", U, 0.0, None),
    },
    "BrainSafety": {
        "brain:maxVelocity": ("double", U, 1.5, None),
        "brain:maxTorque": ("double", U, 0.0, None),
        "brain:watchdog": ("double", U, 0.1, None),
        "brain:estop": ("bool", V, False, None),
        "brain:onTrip": ("token", U, "holdPose",
                         ["holdPose", "damp", "zeroTorque"]),
    },
    "BrainHardwareBridge": {
        "brain:bridgeKind": ("token", U, "ros2_control",
                             ["ros2_control", "custom"]),
        "brain:hardwareJoints": ("token[]", U, [], None),
        # Spec addition (SPEC_NOTES.md).
        "brain:hardwareAxes": ("float3[]", U, [], None),
        "brain:rate": ("double", U, 1000.0, None),
    },
    "BrainInteractionPoint": {
        "brain:interaction": ("token", U, NONE,
                              ["sit", "open", "grab", "lean", "custom"]),
        "brain:radius": ("double", U, 0.5, None),
        "brain:capacity": ("int", U, 1, None),
        "brain:tags": ("token[]", U, [], None),
    },
}

RELATIONSHIPS = {
    "BrainRoot": ["brain:rig", "brain:entry", "brain:manip:layer",
                  "brain:manip:heldSlot", "brain:inertializers"],
    "BrainIntentSource": ["brain:upstream"],
    "BrainIntentChannel": ["brain:slot"],
    "BrainInputMap": [],
    "BrainInputContext": ["brain:activeWhen"],
    "BrainStateMachine": ["brain:initial"],
    "BrainState": ["brain:onEnter", "brain:onUpdate", "brain:onExit"],
    "BrainTransition": ["brain:to", "brain:guard", "brain:inertializers"],
    "BrainLogicNode": [],
    "BrainBlackboard": [],
    "BrainTapBinding": ["brain:tap", "brain:slot"],
    "BrainSensor": ["brain:origin", "brain:resultSlot"],
    "BrainGoal": ["brain:score", "brain:enter"],
    "BrainRigBinding": ["brain:source", "brain:target"],
    "BrainLayerDrive": ["brain:layer", "brain:source", "brain:clip",
                        "brain:param"],
    "BrainLocomotion": ["brain:move", "brain:root", "brain:gaitOp"],
    "BrainEvent": ["brain:trigger", "brain:payload"],
    "BrainSafety": ["brain:guards", "brain:limits"],
    "BrainHardwareBridge": ["brain:safety", "brain:joints"],
    "BrainInteractionPoint": ["brain:approach"],
}

# (type, relationship) -> (target kinds, several targets?) for the
# relationships the scene walk resolves to rig op prims, joints and limits:
# what the schema's customData annotations must say.
REL_TARGETS = {
    ("BrainRoot", "brain:inertializers"): (["rigPrim"], True),
    ("BrainTransition", "brain:inertializers"): (["rigPrim"], True),
    ("BrainRoot", "brain:manip:layer"): (["rigPrim"], False),
    ("BrainLayerDrive", "brain:clip"): (["rigPrim"], False),
    ("BrainLayerDrive", "brain:param"): (["slot"], False),
    ("BrainSafety", "brain:guards"): (["BrainRigBinding"], True),
    ("BrainSafety", "brain:limits"): (["rigPrim"], False),
    ("BrainHardwareBridge", "brain:joints"): (["rigPrim", "rigProperty"], True),
    ("BrainHardwareBridge", "brain:safety"): (["BrainSafety"], False),
}

# Every brain prim carries it (spec: Stable ids).
COMMON_ATTRIBUTES = {"brain:id": ("string", U, NONE, None)}

# API schema -> (kind, {attribute: ...}, [relationships]); the multiple-apply
# schema's names are the instance property base names.
APIS = {
    "BrainInputBindingAPI": ("multipleApplyAPI", {
        "device": ("token", U, NONE, None),
        "trigger": ("token", U, "value",
                    ["value", "pressed", "released", "held", "tap"]),
        "deadzone": ("float", U, 0.15, None),
        "holdTime": ("float", U, 0.3, None),
        "tapTime": ("float", U, 0.2, None),
        "modifiers": ("token[]", U, [],
                      ["negate", "swizzleYX", "scale", "normalize"]),
    }, ["channel", "context"]),
    "BrainRigAPI": ("singleApplyAPI", {}, ["brain:brain"]),
    "BrainUnrealAPI": ("singleApplyAPI", {
        "brain:unreal:assetPath": ("asset", U, NONE, None),
        "brain:unreal:rigTarget": ("string", U, NONE, None),
        "brain:unreal:bake": ("bool", U, False, None),
        "brain:unreal:skeleton": ("asset", U, NONE, None),}, []),
    "BrainUnityAPI": ("singleApplyAPI", {
        "brain:unity:assetPath": ("asset", U, NONE, None),
        "brain:unity:rigTarget": ("string", U, NONE, None),
        "brain:unity:bake": ("bool", U, False, None),}, []),
    "BrainGodotAPI": ("singleApplyAPI", {
        "brain:godot:assetPath": ("asset", U, NONE, None),
        "brain:godot:rigTarget": ("string", U, NONE, None),
        "brain:godot:bake": ("bool", U, False, None),}, []),
    "BrainOmniAPI": ("singleApplyAPI", {
        "brain:omni:assetPath": ("asset", U, NONE, None),
        "brain:omni:rigTarget": ("string", U, NONE, None),
        "brain:omni:bake": ("bool", U, False, None),}, []),
}

# The "USD type" column of the spec's inventory.
INVENTORY = [
    "BrainRoot", "BrainIntentSource", "BrainIntentChannel", "BrainInputMap",
    "BrainInputContext", "BrainStateMachine", "BrainState", "BrainTransition",
    "BrainLogicNode", "BrainBlackboard", "BrainTapBinding", "BrainSensor",
    "BrainGoal", "BrainRigBinding", "BrainLayerDrive", "BrainLocomotion",
    "BrainEvent", "BrainSafety", "BrainHardwareBridge",
    "BrainInteractionPoint",
]


def _SameValue(got, want):
    if isinstance(want, float):
        return got is not None and abs(got - want) < 1e-6
    if isinstance(want, list):
        return got is not None and list(got) == want
    return got == want


class RegistryTest(unittest.TestCase):

    def setUp(self):
        self.registry = Usd.SchemaRegistry()

    def CheckAttribute(self, definition, where, name, expected):
        typeName, variability, default, allowed = expected
        self.assertEqual(definition.GetSpecType(name), Sdf.SpecTypeAttribute,
                         "%s.%s is not an attribute of the schema" % (where, name))
        attr = definition.GetAttributeDefinition(name)
        self.assertEqual(str(attr.GetTypeName()), typeName,
                         "%s.%s type" % (where, name))
        self.assertEqual(attr.GetVariability(), variability,
                         "%s.%s variability" % (where, name))
        fallback = attr.GetFallbackValue()
        if default is NONE:
            self.assertIsNone(fallback, "%s.%s must have no fallback, has %r"
                              % (where, name, fallback))
        else:
            self.assertTrue(_SameValue(fallback, default),
                            "%s.%s default is %r, expected %r"
                            % (where, name, fallback, default))
        got = attr.GetMetadata("allowedTokens")
        if allowed is None:
            self.assertFalse(got, "%s.%s must have no allowedTokens, has %r"
                             % (where, name, got))
        else:
            self.assertEqual(list(got or []), allowed,
                             "%s.%s allowedTokens" % (where, name))
            if default is not NONE and typeName == "token":
                self.assertIn(default, allowed,
                              "%s.%s default is not an allowed token"
                              % (where, name))

    def test_expected_table_is_complete(self):
        self.assertEqual(len(INVENTORY), 20)
        self.assertEqual(sorted(ATTRIBUTES), sorted(INVENTORY))
        self.assertEqual(sorted(RELATIONSHIPS), sorted(INVENTORY))

    def test_plugin(self):
        plugin = support.PLUGIN
        self.assertEqual(plugin.name, "usdBrain")
        self.assertTrue(plugin.isResource, "usdBrain must be a codeless, "
                        "resource-only plugin")
        resources = os.path.realpath(plugin.resourcePath)
        for name in ("plugInfo.json", "generatedSchema.usda",
                     os.path.join("usdBrain", "schema.usda")):
            self.assertTrue(os.path.isfile(os.path.join(resources, name)),
                            "%s is missing from %s" % (name, resources))
        self.assertTrue(plugin.FindPluginResource("usdBrain/schema.usda"))
        declared = plugin.metadata["Types"]
        self.assertEqual(sorted(declared),
                         sorted(INVENTORY + list(APIS) + ["BrainPrim"]),
                         "the plugin declares exactly the 20 prims, the "
                         "abstract base and the API schemas")

    def test_twenty_concrete_types(self):
        concrete = []
        for name, info in support.PLUGIN.metadata["Types"].items():
            if info["schemaKind"] == "concreteTyped":
                concrete.append(name)
        self.assertEqual(sorted(concrete), sorted(INVENTORY))
        base = Tf.Type.FindByName("BrainPrim")
        self.assertFalse(base.isUnknown)
        self.assertEqual(self.registry.GetSchemaKind(base),
                         Usd.SchemaKind.AbstractTyped)
        for name in INVENTORY:
            tfType = Tf.Type.FindByName(name)
            self.assertFalse(tfType.isUnknown, name)
            self.assertEqual(self.registry.GetSchemaKind(name),
                             Usd.SchemaKind.ConcreteTyped, name)
            self.assertEqual(self.registry.GetConcreteSchemaTypeName(tfType),
                             name, "prim type name of " + name)
            self.assertTrue(tfType.IsA(base), name + " derives from BrainPrim")
            self.assertIsNotNone(self.registry.FindConcretePrimDefinition(name))

    def test_prims_are_typed_not_xformable(self):
        stage = Usd.Stage.CreateInMemory()
        for name in INVENTORY:
            prim = stage.DefinePrim("/" + name, name)
            self.assertEqual(prim.GetTypeName(), name)
            self.assertTrue(prim.IsA(Tf.Type.FindByName(name)))
            self.assertTrue(prim.IsA(Tf.Type.FindByName("BrainPrim")))
            self.assertTrue(prim.IsA(Usd.Typed))
            self.assertFalse(prim.IsA(UsdGeom.Xformable), name)
            self.assertFalse(prim.IsA(UsdGeom.Imageable), name)

    def test_typed_properties(self):
        for name in INVENTORY:
            definition = self.registry.FindConcretePrimDefinition(name)
            attributes = dict(COMMON_ATTRIBUTES)
            attributes.update(ATTRIBUTES[name])
            for attrName, expected in attributes.items():
                self.CheckAttribute(definition, name, attrName, expected)
            for relName in RELATIONSHIPS[name]:
                self.assertEqual(definition.GetSpecType(relName),
                                 Sdf.SpecTypeRelationship,
                                 "%s.%s is not a relationship of the schema"
                                 % (name, relName))
            # Nothing but the spec's properties.
            self.assertEqual(
                sorted(definition.GetPropertyNames()),
                sorted(list(attributes) + RELATIONSHIPS[name]),
                "property set of " + name)

    def test_relationship_targets(self):
        """The customData target annotations of schema.usda, as the plugin
        ships it, for the relationships the walk resolves into the robot
        and blend fields."""
        path = support.PLUGIN.FindPluginResource("usdBrain/schema.usda")
        layer = Sdf.Layer.FindOrOpen(path)
        self.assertTrue(layer)
        for (typeName, relName), (kinds, multiple) in REL_TARGETS.items():
            spec = layer.GetPrimAtPath("/" + typeName)
            self.assertTrue(spec, typeName)
            prop = spec.properties.get(relName)
            self.assertTrue(prop, "%s.%s" % (typeName, relName))
            custom = dict(prop.customData)
            self.assertEqual(list(custom.get("brainTargets", [])), kinds,
                             "%s.%s brainTargets" % (typeName, relName))
            self.assertEqual(bool(custom.get("brainMultiple", False)),
                             multiple, "%s.%s brainMultiple"
                             % (typeName, relName))

    def test_api_schemas(self):
        for name, (kind, attributes, relationships) in APIS.items():
            self.assertEqual(support.PLUGIN.metadata["Types"][name]["schemaKind"],
                             kind, name)
            self.assertTrue(self.registry.IsAppliedAPISchema(name), name)
            multiple = kind == "multipleApplyAPI"
            self.assertEqual(self.registry.IsMultipleApplyAPISchema(name),
                             multiple, name)
            definition = self.registry.FindAppliedAPIPrimDefinition(name)
            self.assertIsNotNone(definition, name)

            def Full(base):
                if multiple:
                    return "brain:binding:__INSTANCE_NAME__:" + base
                return base
            for attrName, expected in attributes.items():
                self.CheckAttribute(definition, name, Full(attrName), expected)
            for relName in relationships:
                self.assertEqual(definition.GetSpecType(Full(relName)),
                                 Sdf.SpecTypeRelationship,
                                 "%s.%s" % (name, relName))
            self.assertEqual(
                sorted(definition.GetPropertyNames()),
                sorted(Full(n) for n in list(attributes) + relationships),
                "property set of " + name)

    def test_input_binding_instances(self):
        """brain:binding:<n>:device and its siblings, on an applied prim."""
        stage = Usd.Stage.CreateInMemory()
        prim = stage.DefinePrim("/Map", "BrainInputMap")
        self.assertTrue(prim.CanApplyAPI("BrainInputBindingAPI", "stick"))
        prim.ApplyAPI("BrainInputBindingAPI", "stick")
        prim.ApplyAPI("BrainInputBindingAPI", "jump")
        self.assertTrue(prim.HasAPI("BrainInputBindingAPI"))
        self.assertTrue(prim.HasAPI("BrainInputBindingAPI", "jump"))
        _, attributes, relationships = APIS["BrainInputBindingAPI"]
        definition = prim.GetPrimDefinition()
        for instance in ("stick", "jump"):
            for base, expected in attributes.items():
                full = "brain:binding:%s:%s" % (instance, base)
                self.CheckAttribute(definition, "BrainInputMap", full, expected)
                self.assertTrue(prim.GetAttribute(full).IsDefined(), full)
            for base in relationships:
                full = "brain:binding:%s:%s" % (instance, base)
                self.assertEqual(definition.GetSpecType(full),
                                 Sdf.SpecTypeRelationship, full)
        self.assertAlmostEqual(
            prim.GetAttribute("brain:binding:stick:deadzone").Get(), 0.15)
        self.assertEqual(
            prim.GetAttribute("brain:binding:jump:trigger").Get(), "value")
        # Only an InputMap takes bindings.
        other = stage.DefinePrim("/State", "BrainState")
        self.assertFalse(other.CanApplyAPI("BrainInputBindingAPI", "stick"))

    def test_single_apply_apis(self):
        stage = Usd.Stage.CreateInMemory()
        rig = stage.DefinePrim("/Rig", "RigExecRoot")
        rig.ApplyAPI("BrainRigAPI")
        self.assertTrue(rig.HasAPI("BrainRigAPI"))
        self.assertTrue(rig.GetRelationship("brain:brain").IsDefined())
        event = stage.DefinePrim("/Event", "BrainEvent")
        for engine in ("Unreal", "Unity", "Godot", "Omni"):
            api = "Brain%sAPI" % engine
            self.assertTrue(event.CanApplyAPI(api), api)
            event.ApplyAPI(api)
            attr = event.GetAttribute("brain:%s:assetPath" % engine.lower())
            self.assertTrue(attr.IsDefined(), api)
            self.assertEqual(str(attr.GetTypeName()), "asset")
            # The hints the translators read (translators/README.md).
            target = event.GetAttribute("brain:%s:rigTarget" % engine.lower())
            self.assertEqual(str(target.GetTypeName()), "string", api)
            bake = event.GetAttribute("brain:%s:bake" % engine.lower())
            self.assertEqual(bake.Get(), False, api)
        self.assertEqual(str(event.GetAttribute(
            "brain:unreal:skeleton").GetTypeName()), "asset")

    def test_fallbacks_on_a_stage(self):
        """A bare prim reads the spec's defaults."""
        stage = Usd.Stage.CreateInMemory()
        root = stage.DefinePrim("/Brain", "BrainRoot")
        self.assertEqual(root.GetAttribute("brain:tickRate").Get(), 60)
        self.assertEqual(root.GetAttribute("brain:manip:commit").Get(), "none")
        self.assertIsNone(root.GetAttribute("brain:id").Get())
        drive = stage.DefinePrim("/Brain/Drive", "BrainLayerDrive")
        self.assertEqual(drive.GetAttribute("brain:range").Get(),
                         Gf.Vec2d(0, 1))
        channel = stage.DefinePrim("/Brain/Move", "BrainIntentChannel")
        self.assertIsNone(channel.GetAttribute("brain:range").Get())
        self.assertEqual(channel.GetAttribute("brain:direction").Get(), "in")
        # Dynamic conventions are not schema properties.
        self.assertFalse(channel.GetAttribute("brain:default").IsDefined())


if __name__ == "__main__":
    unittest.main(verbosity=2)
