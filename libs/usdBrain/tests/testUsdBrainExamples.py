"""Every example layer opens, composes and validates clean.

The validator (python/usdBrainValidate.py) does the detailed checking; this
test also re-derives the basic facts itself, without the validator, so that
a validator that checked nothing could not pass: the layers compose without
errors, each holds the brain prims it is meant to hold, every prim under a
BrainRoot has a registered Brain* type, every authored property of a brain
prim is known, and every relationship target and connection resolves.
"""

import os
import unittest

import usdBrainTestSupport as support
import usdBrainValidate

from pxr import Sdf, Usd

# layer -> {brain type: number of prims of it on the composed stage}
EXAMPLES = {
    ("hero", "hero_brain.usda"): {
        "BrainRoot": 1, "BrainIntentSource": 2, "BrainIntentChannel": 2,
        "BrainBlackboard": 1, "BrainTapBinding": 4, "BrainLogicNode": 2,
        "BrainStateMachine": 1, "BrainState": 3, "BrainTransition": 3,
        "BrainLayerDrive": 1, "BrainRigBinding": 1, "BrainLocomotion": 1,
    },
    ("hero", "hero_dcc.usda"): {
        "BrainRoot": 1, "BrainIntentSource": 2, "BrainIntentChannel": 2,
        "BrainBlackboard": 1, "BrainTapBinding": 4, "BrainLogicNode": 2,
        "BrainStateMachine": 1, "BrainState": 3, "BrainTransition": 3,
        "BrainLayerDrive": 1, "BrainRigBinding": 1, "BrainLocomotion": 1,
        "BrainInputContext": 1, "BrainInputMap": 1,
    },
    ("guard", "guard.usda"): {
        # the hero's body brain, plus the mind, plus the bench
        "BrainRoot": 2, "BrainIntentSource": 2, "BrainIntentChannel": 3,
        "BrainBlackboard": 2, "BrainTapBinding": 4, "BrainLogicNode": 7,
        "BrainStateMachine": 2, "BrainState": 5, "BrainTransition": 3,
        "BrainLayerDrive": 1, "BrainRigBinding": 1, "BrainLocomotion": 1,
        "BrainSensor": 2, "BrainGoal": 2, "BrainInteractionPoint": 1,
    },
    ("hero", "hero_blend.usda"): {
        "BrainRoot": 1, "BrainIntentSource": 2, "BrainIntentChannel": 2,
        "BrainBlackboard": 1, "BrainTapBinding": 4, "BrainLogicNode": 5,
        "BrainStateMachine": 1, "BrainState": 3, "BrainTransition": 3,
        "BrainLayerDrive": 4, "BrainRigBinding": 1, "BrainLocomotion": 1,
    },
    ("robot", "g1_safety.usda"): {
        "BrainRoot": 1, "BrainIntentSource": 1, "BrainIntentChannel": 3,
        "BrainBlackboard": 1, "BrainRigBinding": 3, "BrainSafety": 1,
        "BrainHardwareBridge": 1,
    },
    ("ik", "ik_brain.usda"): {
        "BrainRoot": 1, "BrainIntentSource": 1, "BrainIntentChannel": 1,
        "BrainBlackboard": 1, "BrainTapBinding": 2, "BrainLogicNode": 3,
        "BrainStateMachine": 1, "BrainState": 2, "BrainTransition": 2,
        "BrainRigBinding": 1,
    },
    ("layers", "layers_brain.usda"): {
        "BrainRoot": 1, "BrainIntentSource": 1, "BrainIntentChannel": 1,
        "BrainBlackboard": 1, "BrainLayerDrive": 1,
    },
}

CONVENTIONS = {
    "BrainBlackboard": ("slot:",),
    "BrainLogicNode": ("inputs:", "outputs:"),
}


def _BrainTypes():
    return set(name for name, info in support.PLUGIN.metadata["Types"].items()
               if info["schemaKind"] == "concreteTyped")


class ExamplesTest(unittest.TestCase):

    def Open(self, parts):
        path = support.Example(*parts)
        self.assertTrue(os.path.isfile(path), path)
        stage = Usd.Stage.Open(path)
        self.assertTrue(stage, path)
        return stage

    def test_validator_passes(self):
        for parts in EXAMPLES:
            issues = usdBrainValidate.ValidateFile(support.Example(*parts))
            self.assertEqual([str(i) for i in issues], [],
                             "%s must validate with no errors and no "
                             "warnings" % "/".join(parts))

    def test_pad_profile_validates_over_its_brain(self):
        profile = support.Example("hero", "hero_pad_profile.usda")
        # Alone it is a layer of overs: nothing to check, and it says so.
        issues = usdBrainValidate.ValidateFile(profile)
        self.assertEqual([i.code for i in issues], ["undefined-overs"])
        self.assertEqual(issues[0].severity, usdBrainValidate.WARNING)
        # Over the brain it composes into the same stage as hero_dcc.usda.
        issues = usdBrainValidate.ValidateFile(
            profile, base=[support.Example("hero", "hero_brain.usda")])
        self.assertEqual([str(i) for i in issues], [])

    def test_engine_hints_validate_over_their_brain(self):
        hints = support.Example("hero", "hero_engine_hints.usda")
        # Alone, a layer of overs: no error.
        issues = usdBrainValidate.ValidateFile(hints)
        self.assertEqual([str(i) for i in issues
                          if i.severity == usdBrainValidate.ERROR], [])
        issues = usdBrainValidate.ValidateFile(
            hints, base=[support.Example("hero", "hero_brain.usda")])
        self.assertEqual([str(i) for i in issues], [])
        # hero_dcc.usda composes them: the hints the translators read.
        stage = self.Open(("hero", "hero_dcc.usda"))
        brain = stage.GetPrimAtPath("/Hero/Brain")
        self.assertTrue(brain.HasAPI("BrainUnrealAPI"))
        self.assertEqual(
            brain.GetAttribute("brain:unreal:skeleton").Get().path,
            "/Game/Characters/Hero/SK_Hero_Skeleton")
        self.assertEqual(stage.GetPrimAtPath("/Hero/Brain/PlantFootL")
                         .GetAttribute("brain:unreal:rigTarget").Get(),
                         "CR_Hero.FootL_IK")

    def test_compose_without_errors(self):
        for parts in EXAMPLES:
            stage = self.Open(parts)
            self.assertEqual([str(e) for e in stage.GetCompositionErrors()],
                             [], "/".join(parts))
            self.assertTrue(stage.GetDefaultPrim(), "/".join(parts))

    def test_prim_inventory(self):
        brainTypes = _BrainTypes()
        for parts, expected in EXAMPLES.items():
            stage = self.Open(parts)
            counts = {}
            for prim in stage.Traverse():
                if prim.GetTypeName() in brainTypes:
                    counts[prim.GetTypeName()] = \
                        counts.get(prim.GetTypeName(), 0) + 1
            self.assertEqual(counts, expected, "/".join(parts))

    def test_every_prim_under_a_brain_root_is_a_brain_prim(self):
        brainTypes = _BrainTypes()
        for parts in EXAMPLES:
            stage = self.Open(parts)
            roots = [p for p in stage.Traverse()
                     if p.GetTypeName() == "BrainRoot"]
            self.assertTrue(roots, "/".join(parts))
            for root in roots:
                for prim in Usd.PrimRange(root):
                    self.assertIn(prim.GetTypeName(), brainTypes,
                                  "%s in %s" % (prim.GetPath(), "/".join(parts)))

    def test_properties_are_known_and_typed(self):
        brainTypes = _BrainTypes()
        for parts in EXAMPLES:
            stage = self.Open(parts)
            for prim in stage.Traverse():
                typeName = prim.GetTypeName()
                if typeName not in brainTypes:
                    continue
                definition = prim.GetPrimDefinition()
                known = set(definition.GetPropertyNames())
                for prop in prim.GetAuthoredProperties():
                    name = prop.GetName()
                    where = "%s in %s" % (prop.GetPath(), "/".join(parts))
                    if name in known:
                        if isinstance(prop, Usd.Attribute):
                            attrDef = definition.GetAttributeDefinition(name)
                            self.assertTrue(attrDef, where)
                            for spec in prop.GetPropertyStack():
                                self.assertEqual(spec.typeName,
                                                 str(attrDef.GetTypeName()),
                                                 where)
                                self.assertEqual(spec.variability,
                                                 attrDef.GetVariability(), where)
                            allowed = attrDef.GetMetadata("allowedTokens")
                            if allowed and prop.Get() is not None:
                                value = prop.Get()
                                values = [value] if isinstance(value, str) \
                                    else list(value)
                                for token in values:
                                    self.assertIn(token, list(allowed), where)
                        else:
                            self.assertEqual(definition.GetSpecType(name),
                                             Sdf.SpecTypeRelationship, where)
                    elif name == "brain:default":
                        self.assertEqual(typeName, "BrainIntentChannel", where)
                        self.assertEqual(
                            str(prop.GetTypeName()),
                            prim.GetAttribute("brain:valueType").Get(), where)
                    else:
                        self.assertTrue(
                            name.startswith(CONVENTIONS.get(typeName, ("\0",))),
                            where + " is neither a schema property nor a "
                            "documented convention")
                        self.assertIn(str(prop.GetTypeName()),
                                      usdBrainValidate.SLOT_TYPES, where)

    def test_targets_resolve(self):
        brainTypes = _BrainTypes()
        for parts in EXAMPLES:
            stage = self.Open(parts)
            seen = 0
            for prim in stage.Traverse():
                if prim.GetTypeName() not in brainTypes:
                    continue
                for prop in prim.GetAuthoredProperties():
                    if isinstance(prop, Usd.Relationship):
                        paths = prop.GetTargets()
                    else:
                        paths = prop.GetConnections()
                    for path in paths:
                        seen += 1
                        where = "%s -> %s in %s" % (prop.GetPath(), path,
                                                    "/".join(parts))
                        target = stage.GetPrimAtPath(path.GetPrimPath())
                        self.assertTrue(target and target.IsDefined(), where)
                        if path.IsPropertyPath():
                            self.assertTrue(
                                target.GetProperty(path.name).IsDefined(), where)
            self.assertGreater(seen, 3, "/".join(parts))

    def test_guard_body_is_the_hero_brain(self):
        """The mind + body example: the body brain arrives by reference and
        its targets land on the guard's own rig and blackboard."""
        stage = self.Open(("guard", "guard.usda"))
        body = stage.GetPrimAtPath("/Guard/Brain")
        self.assertEqual(body.GetTypeName(), "BrainRoot")
        self.assertEqual(body.GetRelationship("brain:rig").GetTargets(),
                         [Sdf.Path("/Guard/Rig")])
        ai = stage.GetPrimAtPath("/Guard/Brain/Ai")
        self.assertEqual(ai.GetAttribute("brain:sourceKind").Get(), "ai")
        self.assertEqual(ai.GetRelationship("brain:upstream").GetTargets(),
                         [Sdf.Path("/Guard/Mind")])
        # The mind publishes the channel the body reads, by name.
        out = stage.GetPrimAtPath("/Guard/Mind/Move")
        self.assertEqual(out.GetAttribute("brain:direction").Get(), "out")
        body_in = stage.GetPrimAtPath("/Guard/Brain/Move")
        self.assertEqual(body_in.GetAttribute("brain:direction").Get(), "in")
        self.assertEqual(out.GetAttribute("brain:valueType").Get(),
                         body_in.GetAttribute("brain:valueType").Get())
        seat = stage.GetPrimAtPath("/Bench/Seat")
        self.assertEqual(seat.GetTypeName(), "BrainInteractionPoint")

    def test_pad_profile_bindings(self):
        stage = self.Open(("hero", "hero_dcc.usda"))
        pad = stage.GetPrimAtPath("/Hero/Brain/PadMap")
        self.assertTrue(pad.HasAPI("BrainInputBindingAPI", "stick"))
        self.assertTrue(pad.HasAPI("BrainInputBindingAPI", "jump"))
        self.assertEqual(
            pad.GetAttribute("brain:binding:jump:trigger").Get(), "pressed")
        # Unauthored on the stick binding: the schema's fallback.
        self.assertEqual(
            pad.GetAttribute("brain:binding:stick:trigger").Get(), "value")
        self.assertEqual(
            pad.GetRelationship("brain:binding:stick:channel").GetTargets(),
            [Sdf.Path("/Hero/Brain/Move")])

    def test_cli(self):
        files = [support.Example(*parts) for parts in EXAMPLES]
        self.assertEqual(usdBrainValidate.main(["--strict", "-q"] + files), 0)
        self.assertEqual(usdBrainValidate.main(
            ["--strict", "-q", "--base",
             support.Example("hero", "hero_brain.usda"),
             support.Example("hero", "hero_pad_profile.usda")]), 0)


if __name__ == "__main__":
    unittest.main(verbosity=2)
