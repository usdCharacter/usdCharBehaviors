"""The validator catches what it claims to catch.

Each case takes a valid example layer, makes one edit, and expects one
specific finding. A case fails when the edit does not apply (the example
changed), when the expected finding is missing, or when the edit raises
unrelated errors. The two cases the task names outright, a misspelled
property and a bad token, are tests of their own as well.
"""

import os
import shutil
import tempfile
import unittest

import usdBrainTestSupport as support
import usdBrainValidate

HERO = ("hero", "hero_brain.usda")
PAD = ("hero", "hero_dcc.usda")
GUARD = ("guard", "guard.usda")
ROBOT = ("robot", "g1_safety.usda")
BLEND = ("hero", "hero_blend.usda")

# (case, layer, text to find, replacement, expected code,
#  path the finding is on or None, extra codes the edit may also raise)
CASES = [
    ("misspelled property", HERO,
     "uniform double brain:tickRate = 60",
     "uniform double brain:tickRat = 60",
     "unknown-property", "/Hero/Brain.brain:tickRat", ()),
    ("misspelled relationship", HERO,
     "rel brain:entry = </Hero/Brain/Main>",
     "rel brain:entri = </Hero/Brain/Main>",
     "unknown-property", "/Hero/Brain.brain:entri", ()),
    ("property outside the brain namespace", HERO,
     "uniform int brain:seed = 0",
     "uniform int brain:seed = 0\n        custom int notes = 3",
     "unknown-property", "/Hero/Brain.notes", ()),
    ("bad token", HERO,
     'uniform token brain:targetKind = "ikGoal"',
     'uniform token brain:targetKind = "ikgoal"',
     "bad-token", "/Hero/Brain/PlantFootL.brain:targetKind", ()),
    ("bad token in an array", PAD,
     'uniform token brain:binding:jump:trigger = "pressed"',
     'uniform token brain:binding:jump:trigger = "pressed"\n'
     '            uniform token[] brain:binding:jump:modifiers = ["negate", "flip"]',
     "bad-token", "/Hero/Brain/PadMap.brain:binding:jump:modifiers", ()),
    ("bad token on an API instance property", PAD,
     'uniform token brain:binding:jump:trigger = "pressed"',
     'uniform token brain:binding:jump:trigger = "press"',
     "bad-token", "/Hero/Brain/PadMap.brain:binding:jump:trigger", ()),
    ("wrong value type", HERO,
     "uniform double brain:tickRate = 60",
     "uniform float brain:tickRate = 60",
     "wrong-type", "/Hero/Brain.brain:tickRate", ()),
    ("varying where the schema says uniform", HERO,
     "uniform double brain:fadeTime = 0.08",
     "double brain:fadeTime = 0.08",
     "wrong-variability", "/Hero/Brain/CrouchLayer.brain:fadeTime", ()),
    ("uniform where the schema says animatable", HERO,
     "double brain:value = 0.6",
     "uniform double brain:value = 0.6",
     "wrong-variability", "/Hero/Brain/CrouchLayer.brain:value", ()),
    ("time samples on a uniform attribute", HERO,
     "uniform double brain:fadeTime = 0.08",
     "uniform double brain:fadeTime.timeSamples = { 0: 0.08, 10: 0.2 }",
     "wrong-variability", "/Hero/Brain/CrouchLayer.brain:fadeTime", ()),
    ("attribute authored where the schema has a relationship", HERO,
     "rel brain:entry = </Hero/Brain/Main>",
     'uniform token brain:entry = "Main"',
     "wrong-kind", "/Hero/Brain.brain:entry", ()),
    # The spec's own example authors this line.
    ("brain:default authored varying, as in the spec's example", HERO,
     "uniform float2 brain:default = (0, 0)",
     "float2 brain:default = (0, 0)",
     "wrong-variability", "/Hero/Brain/Move.brain:default", ()),
    ("brain:default of the wrong type", HERO,
     "uniform float2 brain:default = (0, 0)",
     "uniform float brain:default = 0",
     "wrong-type", "/Hero/Brain/Move.brain:default", ()),
    ("brain:default on an event channel", HERO,
     'uniform token brain:valueType = "event"',
     'uniform token brain:valueType = "event"\n'
     '            uniform bool brain:default = false',
     "wrong-type", "/Hero/Brain/Jump.brain:default", ()),
    ("channel slot of another type", HERO,
     "rel brain:slot = </Hero/Brain/Memory.slot:jump>",
     "rel brain:slot = </Hero/Brain/Memory.slot:verticalSpeed>",
     "value-type", "/Hero/Brain/Jump.brain:slot", ("slot-writers",)),
    ("target prim does not exist", HERO,
     "rel brain:layer = </Hero/Rig/Layers/Crouch>",
     "rel brain:layer = </Hero/Rig/Layers/Crouched>",
     "unresolved-target", "/Hero/Brain/CrouchLayer.brain:layer", ()),
    ("target property does not exist", HERO,
     "rel brain:tap = </Hero/Rig/Legs/ContactR.outputs:contact>",
     "rel brain:tap = </Hero/Rig/Legs/ContactR.outputs:touching>",
     "unresolved-target", "/Hero/Brain/FootContactR.brain:tap", ()),
    ("slot does not exist", HERO,
     "rel brain:guard = </Hero/Brain/Memory.slot:jump>",
     "rel brain:guard = </Hero/Brain/Memory.slot:jmp>",
     "unresolved-target", "/Hero/Brain/Main/Ground/ToJump.brain:guard", ()),
    ("connection source does not exist", HERO,
     "bool inputs:b.connect = </Hero/Brain/Falling.outputs:result>",
     "bool inputs:b.connect = </Hero/Brain/Fallen.outputs:result>",
     "unresolved-target", "/Hero/Brain/Landed.inputs:b", ()),
    ("target of the wrong kind", HERO,
     "rel brain:to = </Hero/Brain/Main/Jump>",
     "rel brain:to = </Hero/Brain/Main>",
     "wrong-target", "/Hero/Brain/Main/Ground/ToJump.brain:to", ()),
    ("a prim where a slot is wanted", HERO,
     "rel brain:move = </Hero/Brain/Memory.slot:move>",
     "rel brain:move = </Hero/Brain/Memory>",
     "wrong-target", "/Hero/Brain/Locomotion.brain:move", ()),
    ("guard of the wrong value type", HERO,
     "rel brain:guard = </Hero/Brain/Memory.slot:jump>",
     "rel brain:guard = </Hero/Brain/Memory.slot:verticalSpeed>",
     "value-type", "/Hero/Brain/Main/Ground/ToJump.brain:guard", ()),
    ("connection of the wrong value type", HERO,
     "bool inputs:a.connect = </Hero/Brain/Memory.slot:footL:contact>",
     "bool inputs:a.connect = </Hero/Brain/Memory.slot:verticalSpeed>",
     "value-type", "/Hero/Brain/Landed.inputs:a", ()),
    ("two targets on a single-target relationship", HERO,
     "rel brain:initial = </Hero/Brain/Main/Ground>",
     "rel brain:initial = [</Hero/Brain/Main/Ground>, </Hero/Brain/Main/Jump>]",
     "too-many-targets", "/Hero/Brain/Main.brain:initial", ()),
    ("two rigs", HERO,
     "rel brain:rig = </Hero/Rig>",
     "rel brain:rig = [</Hero/Rig>, </Hero/Rig/Legs>]",
     "too-many-targets", "/Hero/Brain.brain:rig", ()),
    ("state machine without an initial state", HERO,
     "rel brain:initial = </Hero/Brain/Main/Ground>",
     "",
     "missing-target", "/Hero/Brain/Main.brain:initial", ()),
    ("transition to nowhere", HERO,
     "rel brain:to = </Hero/Brain/Main/Land>",
     "",
     "missing-target", "/Hero/Brain/Main/Jump/ToLand.brain:to", ()),
    ("hardware bridge without Safety", ROBOT,
     "rel brain:safety = </G1/Brain/Safety>",
     "",
     "missing-target", "/G1/Brain/Ros2.brain:safety", ()),
    ("joints and hardware ids do not pair up", ROBOT,
     '["left_hip_pitch_joint", "left_knee_joint", "left_ankle_pitch_joint"]',
     '["left_hip_pitch_joint", "left_knee_joint"]',
     "structure", "/G1/Brain/Ros2", ()),
    ("Safety guarding something that is not a RigBinding", ROBOT,
     "</G1/Brain/LegTargets>,",
     "</G1/Brain/Memory>,",
     "wrong-target", "/G1/Brain/Safety.brain:guards", ()),
    ("unregistered Brain type", HERO,
     'def BrainLayerDrive "CrouchLayer"',
     'def BrainLayerDriver "CrouchLayer"',
     "unknown-type", "/Hero/Brain/CrouchLayer", ("wrong-target",)),
    ("abstract base used as a prim type", HERO,
     'def BrainLayerDrive "CrouchLayer"',
     'def BrainPrim "CrouchLayer"',
     "unknown-type", "/Hero/Brain/CrouchLayer", ("wrong-target",)),
    ("typeless prim under a BrainRoot", HERO,
     'def BrainBlackboard "Memory"',
     'def "Notes"\n        {\n        }\n\n        def BrainBlackboard "Memory"',
     "foreign-prim", "/Hero/Brain/Notes", ()),
    ("non-brain prim under a BrainRoot", HERO,
     'def BrainBlackboard "Memory"',
     'def Xform "Gizmo"\n        {\n        }\n\n        def BrainBlackboard "Memory"',
     "foreign-prim", "/Hero/Brain/Gizmo", ()),
    ("transition outside a state", HERO,
     'def BrainLogicNode "Falling"',
     'def BrainTransition "Stray"\n        {\n'
     '            rel brain:to = </Hero/Brain/Main/Ground>\n'
     '            uniform string brain:id = "stray"\n        }\n\n'
     '        def BrainLogicNode "Falling"',
     "placement", "/Hero/Brain/Stray", ()),
    ("interaction point inside a brain", HERO,
     'def BrainLogicNode "Falling"',
     'def BrainInteractionPoint "Seat"\n        {\n'
     '            uniform string brain:id = "seat"\n        }\n\n'
     '        def BrainLogicNode "Falling"',
     "placement", "/Hero/Brain/Seat", ()),
    ("initial state of another machine", GUARD,
     "rel brain:initial = </Guard/Mind/Main/Patrol>",
     "rel brain:initial = </Guard/Brain/Main/Ground>",
     "cross-brain-target", "/Guard/Mind/Main.brain:initial", ("structure",)),
    ("slot of another brain", GUARD,
     "rel brain:score = </Guard/Mind/Memory.slot:patrolScore>",
     "rel brain:score = </Guard/Brain/Memory.slot:verticalSpeed>",
     "cross-brain-target", "/Guard/Mind/Patrol.brain:score", ()),
    ("upstream naming its own brain", GUARD,
     "rel brain:upstream = </Guard/Mind>",
     "rel brain:upstream = </Guard/Brain>",
     "wrong-target", "/Guard/Brain/Ai.brain:upstream", ()),
    ("sensor faster than the tick", GUARD,
     "uniform double brain:rate = 10",
     "uniform double brain:rate = 120",
     "structure", "/Guard/Mind/Eyes.brain:rate", ()),
    ("approach that is not Xformable", GUARD,
     "rel brain:approach = </Bench/Seat/Approach>",
     "rel brain:approach = </Guard/Rig/Head_jnt>",
     "wrong-target", "/Bench/Seat.brain:approach", ()),
    ("binding property without its API instance", PAD,
     'prepend apiSchemas = ["BrainInputBindingAPI:stick", "BrainInputBindingAPI:jump"]',
     'prepend apiSchemas = ["BrainInputBindingAPI:stick"]',
     "api-not-applied", "/Hero/Brain/PadMap.brain:binding:jump:device", ()),
    ("misspelled API schema", PAD,
     '"BrainInputBindingAPI:jump"]',
     '"BrainInputBindingsAPI:jump"]',
     "unknown-api", "/Hero/Brain/PadMap", ("api-not-applied",)),
    ("engine hint without its API", HERO,
     'uniform token brain:mode = "capsule"',
     'uniform token brain:mode = "capsule"\n'
     '            uniform asset brain:unreal:assetPath = @/Game/Hero/Loco@',
     "api-not-applied", "/Hero/Brain/Locomotion.brain:unreal:assetPath", ()),
    ("slot of an unsupported type", HERO,
     "float slot:verticalSpeed = 0",
     "double slot:verticalSpeed = 0",
     "slot-type", "/Hero/Brain/Memory.slot:verticalSpeed",
     ("value-type",)),
    ("unknown merge rule", HERO,
     "float slot:verticalSpeed = 0",
     'float slot:verticalSpeed = 0 (\n'
     '                customData = { token merge = "average" }\n            )',
     "slot-merge", "/Hero/Brain/Memory.slot:verticalSpeed", ()),
    ("merge rule on the wrong slot type", HERO,
     "bool slot:jump = false",
     'bool slot:jump = false (\n'
     '                customData = { token merge = "sum" }\n            )',
     "slot-merge", "/Hero/Brain/Memory.slot:jump", ()),
    ("two writers to one slot and no merge rule", HERO,
     "rel brain:slot = </Hero/Brain/Memory.slot:footR:contact>",
     "rel brain:slot = </Hero/Brain/Memory.slot:footL:contact>",
     "slot-writers", "/Hero/Brain/Memory.slot:footL:contact", ()),
    ("connection on an attribute that takes none", HERO,
     "uniform double brain:fadeTime = 0.08",
     "uniform double brain:fadeTime = 0.08\n"
     "            uniform double brain:fadeTime.connect = </Hero/Brain/Memory.slot:verticalSpeed>",
     "connection", "/Hero/Brain/CrouchLayer.brain:fadeTime", ()),
    ("logic node without an op", HERO,
     'uniform token brain:op = "bool.and"',
     "",
     "structure", "/Hero/Brain/Landed.brain:op", ()),
    ("duplicate brain:id in one brain", HERO,
     'uniform string brain:id = "hero.main.jump"',
     'uniform string brain:id = "hero.main.ground"',
     "duplicate-id", "/Hero/Brain/Main/Jump.brain:id", ()),
    ("range with min above max", HERO,
     "uniform float2 brain:range = (-1, 1)",
     "uniform float2 brain:range = (1, -1)",
     "structure", "/Hero/Brain/Move.brain:range", ()),

    # --- the blend and robot authoring rules (README, "Blend and robot
    # authoring rules"), which the scene walk shares ---------------------
    ("a clip that plays once in a sync group", BLEND,
     'uniform token brain:loop = "loop"',
     'uniform token brain:loop = "once"',
     "structure", "/Hero/Brain/WalkRun.brain:syncGroup", ()),
    ("a clip without a length", BLEND,
     "uniform double rigExec:length = 0.8\n",
     "",
     "clip-length", "/Hero/Brain/ArmSwing.brain:clip", ()),
    ("a clip length of zero", BLEND,
     "uniform double rigExec:length = 0.8",
     "uniform double rigExec:length = 0",
     "clip-length", "/Hero/Rig/Clips/ArmSwing.rigExec:length", ()),
    ("a param without a clip", BLEND,
     "rel brain:source = </Hero/Brain/Memory.slot:lean>",
     "rel brain:source = </Hero/Brain/Memory.slot:lean>\n"
     "            rel brain:param = </Hero/Brain/Memory.slot:speed>",
     "structure", "/Hero/Brain/Lean.brain:param", ()),
    ("a sync group without a clip", BLEND,
     "rel brain:source = </Hero/Brain/Memory.slot:lean>",
     "rel brain:source = </Hero/Brain/Memory.slot:lean>\n"
     '            uniform token brain:syncGroup = "gait"',
     "structure", "/Hero/Brain/Lean.brain:syncGroup", ()),
    ("a transition pulsing an op the BrainRoot does not list", BLEND,
     "                    rel brain:inertializers = </Hero/Rig/Inertialize/Body>",
     "                    rel brain:inertializers = </Hero/Rig/Layers/Pose>",
     "structure", "/Hero/Brain/Main/Ground/ToJump.brain:inertializers", ()),
    ("a layer commit without a layer", BLEND,
     "        rel brain:manip:layer = </Hero/Rig/Layers/Pose>\n",
     "",
     "missing-target", "/Hero/Brain.brain:manip:layer", ()),
    ("hinge axes that do not pair with the joints", ROBOT,
     "[(0, 1, 0), (0, 1, 0), (0, 1, 0)]",
     "[(0, 1, 0)]",
     "structure", "/G1/Brain/Ros2.brain:hardwareAxes", ()),
    ("a zero hinge axis", ROBOT,
     "[(0, 1, 0), (0, 1, 0), (0, 1, 0)]",
     "[(0, 1, 0), (0, 0, 0), (0, 1, 0)]",
     "bad-value", "/G1/Brain/Ros2.brain:hardwareAxes", ()),
    ("joint prims without hinge axes", ROBOT,
     "            uniform float3[] brain:hardwareAxes = [(0, 1, 0), (0, 1, 0), (0, 1, 0)]\n",
     "",
     "structure", "/G1/Brain/Ros2.brain:hardwareAxes", ()),
    ("a joint without a limit", ROBOT,
     "                    custom float physics:upperLimit = 165\n",
     "",
     "joint-limits", "/G1/Brain/Safety.brain:limits", ()),
    ("limits read from below the joints", ROBOT,
     "rel brain:limits = </G1/Rig>",
     "rel brain:limits = </G1/Rig/Movers>",
     "structure", "/G1/Brain/Safety.brain:limits", ()),
    ("a velocity cap of zero", ROBOT,
     "uniform double brain:maxVelocity = 1.2",
     "uniform double brain:maxVelocity = 0",
     "bad-value", "/G1/Brain/Safety.brain:maxVelocity", ()),
]

# Edits that must stay valid: the validator is not just refusing everything.
STILL_VALID = [
    ("two writers with a merge rule", HERO,
     [("rel brain:slot = </Hero/Brain/Memory.slot:footR:contact>",
       "rel brain:slot = </Hero/Brain/Memory.slot:footL:contact>"),
      ("bool slot:footL:contact = true",
       'bool slot:footL:contact = true (\n'
       '                customData = { token merge = "or" }\n            )')]),
    ("time samples on an animatable attribute", HERO,
     [("double brain:value = 0.6",
       "double brain:value.timeSamples = { 0: 0, 24: 0.6 }")]),
    ("playback rate connected to a slot", HERO,
     [("double brain:value = 0.6",
       "double brain:value = 0.6\n"
       "            double brain:rate.connect = </Hero/Brain/Memory.slot:verticalSpeed>")]),
    ("scope grouping the outputs", HERO,
     [('def BrainLayerDrive "CrouchLayer"\n        {',
       'def Scope "Outputs"\n        {\n            def BrainLayerDrive "CrouchLayer"\n        {'),
      ('            uniform double brain:fadeTime = 0.08\n        }',
       '            uniform double brain:fadeTime = 0.08\n        }\n        }'),
      ("</Hero/Brain/CrouchLayer>", "</Hero/Brain/Outputs/CrouchLayer>")]),
    ("engine hint with its API applied", HERO,
     [('def BrainLocomotion "Locomotion"\n        {',
       'def BrainLocomotion "Locomotion" (\n'
       '            prepend apiSchemas = ["BrainUnrealAPI"]\n        )\n        {\n'
       '            uniform asset brain:unreal:assetPath = @/Game/Hero/Loco@')]),
    ("BrainRigAPI pointing back at the brain", HERO,
     [('def RigExecRoot "Rig"\n    {',
       'def RigExecRoot "Rig" (\n        prepend apiSchemas = ["BrainRigAPI"]\n    )\n    {\n'
       '        rel brain:brain = </Hero/Brain>')]),
]


class NegativeTest(unittest.TestCase):

    @classmethod
    def setUpClass(cls):
        # A private copy of the examples, so relative references and
        # sublayers of an edited layer still resolve.
        cls.scratch = tempfile.mkdtemp(prefix="usdBrainNegative")
        cls.examples = os.path.join(cls.scratch, "examples")
        shutil.copytree(support.EXAMPLES_DIR, cls.examples)

    @classmethod
    def tearDownClass(cls):
        shutil.rmtree(cls.scratch, ignore_errors=True)

    def Edited(self, layer, edits):
        """Writes an edited copy of `layer` beside the original and returns
        its path."""
        source = os.path.join(self.examples, *layer)
        with open(source, encoding="utf-8") as f:
            text = f.read()
        if layer == PAD:
            # hero_dcc.usda only sublayers; edit the layers it composes.
            texts = {}
            for name in ("hero_engine_hints.usda", "hero_pad_profile.usda",
                         "hero_brain.usda"):
                with open(os.path.join(self.examples, "hero", name),
                          encoding="utf-8") as f:
                    texts[name] = f.read()
            directory = tempfile.mkdtemp(prefix="case", dir=self.scratch)
            for old, new in edits:
                hits = [n for n in texts if old in texts[n]]
                self.assertEqual(len(hits), 1, "the text %r must be in "
                                 "exactly one hero layer" % old)
                self.assertEqual(texts[hits[0]].count(old), 1, old)
                texts[hits[0]] = texts[hits[0]].replace(old, new)
            for name, content in texts.items():
                with open(os.path.join(directory, name), "w",
                          encoding="utf-8") as f:
                    f.write(content)
            shutil.copyfile(source, os.path.join(directory, "hero_dcc.usda"))
            return os.path.join(directory, "hero_dcc.usda")
        for old, new in edits:
            self.assertEqual(text.count(old), 1,
                             "the text %r must occur exactly once in %s"
                             % (old, "/".join(layer)))
            text = text.replace(old, new)
        handle, path = tempfile.mkstemp(suffix=".usda", prefix="case",
                                        dir=os.path.dirname(source))
        with os.fdopen(handle, "w", encoding="utf-8") as f:
            f.write(text)
        return path

    def Errors(self, path):
        issues = usdBrainValidate.ValidateFile(path)
        return [i for i in issues if i.severity == usdBrainValidate.ERROR]

    def test_examples_are_clean_in_the_scratch_copy(self):
        for layer in (HERO, PAD, GUARD, ROBOT):
            path = os.path.join(self.examples, *layer)
            self.assertEqual([str(i) for i in
                              usdBrainValidate.ValidateFile(path)], [])

    def test_misspelled_property(self):
        path = self.Edited(HERO, [("uniform int brain:seed = 0",
                                   "uniform int brain:sead = 0")])
        errors = self.Errors(path)
        self.assertEqual([(e.code, e.path) for e in errors],
                         [("unknown-property", "/Hero/Brain.brain:sead")])
        self.assertIn("did you mean brain:seed", errors[0].message)
        self.assertEqual(usdBrainValidate.main(["-q", path]), 1)

    def test_bad_token(self):
        path = self.Edited(HERO, [('uniform token brain:sourceKind = "ai"',
                                   'uniform token brain:sourceKind = "robot"')])
        errors = self.Errors(path)
        self.assertEqual([(e.code, e.path) for e in errors],
                         [("bad-token", "/Hero/Brain/Ai.brain:sourceKind")])
        self.assertIn("player, ai, timeline, network, script",
                      errors[0].message)
        self.assertEqual(usdBrainValidate.main(["-q", path]), 1)

    def test_cases(self):
        for case, layer, old, new, code, where, alsoAllowed in CASES:
            with self.subTest(case=case):
                errors = self.Errors(self.Edited(layer, [(old, new)]))
                found = [(e.code, e.path) for e in errors]
                self.assertTrue(
                    any(c == code and (where is None or p == where)
                        for c, p in found),
                    "%s: expected %s on %s, got %s" % (
                        case, code, where, [str(e) for e in errors]))
                stray = [str(e) for e in errors
                         if e.code != code and e.code not in alsoAllowed]
                self.assertEqual(stray, [], "%s raised unrelated errors" % case)

    def test_valid_edits_stay_valid(self):
        for case, layer, edits in STILL_VALID:
            with self.subTest(case=case):
                issues = usdBrainValidate.ValidateFile(self.Edited(layer, edits))
                self.assertEqual([str(i) for i in issues], [], case)

    def test_nested_machine_and_a_transition_leaving_it(self):
        nested = [(
            'def BrainTransition "ToGround"',
            'def BrainStateMachine "Recover"\n                {\n'
            '                    uniform string brain:id = "hero.recover"\n'
            '                    rel brain:initial = </Hero/Brain/Main/Land/Recover/Crouch>\n\n'
            '                    def BrainState "Crouch"\n                    {\n'
            '                        uniform string brain:id = "hero.recover.crouch"\n\n'
            '                        def BrainTransition "Up"\n                        {\n'
            '                            uniform string brain:id = "hero.recover.up"\n'
            '                            rel brain:to = </Hero/Brain/Main/Land/Recover/Rise>\n'
            '                        }\n                    }\n\n'
            '                    def BrainState "Rise"\n                    {\n'
            '                        uniform string brain:id = "hero.recover.rise"\n'
            '                    }\n                }\n\n'
            '                def BrainTransition "ToGround"')]
        # A StateMachine nested in a State is valid.
        path = self.Edited(HERO, nested)
        self.assertEqual([str(i) for i in usdBrainValidate.ValidateFile(path)],
                         [])
        # A transition may not leave its machine.
        path = self.Edited(HERO, nested + [
            ("rel brain:to = </Hero/Brain/Main/Land/Recover/Rise>",
             "rel brain:to = </Hero/Brain/Main/Ground>")])
        self.assertEqual(
            [(e.code, e.path) for e in self.Errors(path)],
            [("structure", "/Hero/Brain/Main/Land/Recover/Crouch/Up.brain:to")])
        # Nor may a machine start in a state that is not its child.
        path = self.Edited(HERO, nested + [
            ("rel brain:initial = </Hero/Brain/Main/Land/Recover/Crouch>",
             "rel brain:initial = </Hero/Brain/Main/Ground>")])
        self.assertEqual(
            [(e.code, e.path) for e in self.Errors(path)],
            [("structure", "/Hero/Brain/Main/Land/Recover.brain:initial")])

    def test_missing_ids_are_a_warning(self):
        path = self.Edited(HERO, [('uniform string brain:id = "hero.memory"\n',
                                   "\n")])
        issues = usdBrainValidate.ValidateFile(path)
        self.assertEqual([(i.severity, i.code) for i in issues],
                         [(usdBrainValidate.WARNING, "missing-id")])
        self.assertEqual(usdBrainValidate.main(["-q", path]), 0)
        self.assertEqual(usdBrainValidate.main(["-q", "--strict", path]), 1)

    def test_engine_hints(self):
        """The translator hints validate where they are read and warn
        where no translator reads them."""
        layer = [('def BrainLocomotion "Locomotion"\n        {',
                  'def BrainLocomotion "Locomotion" (\n'
                  '            prepend apiSchemas = ["BrainUnrealAPI", "BrainGodotAPI"]\n'
                  '        )\n        {\n'
                  '            uniform string brain:unreal:rigTarget = "CR_Hero"\n'
                  '            uniform bool brain:godot:bake = true')]
        issues = usdBrainValidate.ValidateFile(self.Edited(HERO, layer))
        self.assertEqual(sorted((i.severity, i.code, i.path) for i in issues),
                         [(usdBrainValidate.WARNING, "hint-unused",
                           "/Hero/Brain/Locomotion.brain:godot:bake"),
                          (usdBrainValidate.WARNING, "hint-unused",
                           "/Hero/Brain/Locomotion.brain:unreal:rigTarget")])
        layer = [('def BrainLayerDrive "CrouchLayer"\n        {',
                  'def BrainLayerDrive "CrouchLayer" (\n'
                  '            prepend apiSchemas = ["BrainUnityAPI", "BrainOmniAPI"]\n'
                  '        )\n        {\n'
                  '            uniform string brain:unity:rigTarget = "Crouch"\n'
                  '            uniform bool brain:omni:bake = true')]
        self.assertEqual([str(i) for i in usdBrainValidate.ValidateFile(
            self.Edited(HERO, layer))], [])
        layer = [('def BrainLayerDrive "CrouchLayer"\n        {',
                  'def BrainLayerDrive "CrouchLayer" (\n'
                  '            prepend apiSchemas = ["BrainUnityAPI"]\n'
                  '        )\n        {\n'
                  '            uniform token brain:unity:bake = "yes"')]
        self.assertIn("wrong-type", [e.code for e in self.Errors(
            self.Edited(HERO, layer))])

    def test_spec_example_duplicate_sibling_does_not_parse(self):
        """The spec's hero example names both an IntentChannel and the
        Locomotion prim "Move" under one parent; USD refuses the layer."""
        path = self.Edited(HERO, [('def BrainLocomotion "Locomotion"',
                                   'def BrainLocomotion "Move"')])
        errors = self.Errors(path)
        self.assertEqual([e.code for e in errors], ["open"])
        self.assertEqual(usdBrainValidate.main(["-q", path]), 2)

    SPEC_GUARD = """#usda 1.0

def Xform "Guard"
{
    def BrainRoot "Body" (
        references = @../hero/hero_brain.usda@<%s>
    )
    {
    }
}
"""

    def WriteGuard(self, primPath):
        directory = os.path.join(self.examples, "guard")
        handle, path = tempfile.mkstemp(suffix=".usda", prefix="spec",
                                        dir=directory)
        with os.fdopen(handle, "w", encoding="utf-8") as f:
            f.write(self.SPEC_GUARD % primPath)
        return path

    def test_spec_example_reference_path_does_not_exist(self):
        """The spec's guard references @hero_brain.usda@</Brain>; the brain
        is at </Hero/Brain>."""
        errors = self.Errors(self.WriteGuard("/Brain"))
        self.assertIn("composition", [e.code for e in errors])

    def test_spec_example_brain_only_reference_loses_its_rig(self):
        """Referencing the brain prim alone, as the spec's guard means to,
        drops every target that names the rig: those paths lie outside the
        reference. The validator reports each one instead of reading the
        relationships as empty."""
        errors = self.Errors(self.WriteGuard("/Hero/Brain"))
        lost = sorted(e.path for e in errors if e.code == "lost-target")
        self.assertEqual(lost, [
            "/Guard/Body.brain:rig",
            "/Guard/Body/CrouchLayer.brain:layer",
            "/Guard/Body/FootContactL.brain:tap",
            "/Guard/Body/FootContactPosL.brain:tap",
            "/Guard/Body/FootContactR.brain:tap",
            "/Guard/Body/Locomotion.brain:root",
            "/Guard/Body/PlantFootL.brain:target",
            "/Guard/Body/VerticalSpeed.brain:tap",
        ])
        # Targets inside the brain are remapped and stay valid.
        self.assertEqual(
            [str(e) for e in errors
             if e.code not in ("lost-target", "missing-target")], [])

    def test_unreadable_and_missing_files(self):
        self.assertEqual(usdBrainValidate.main(
            ["-q", os.path.join(self.scratch, "no_such_file.usda")]), 2)
        garbage = os.path.join(self.scratch, "garbage.usda")
        with open(garbage, "w") as f:
            f.write("#usda 1.0\ndef BrainRoot \"Brain\" {\n")
        self.assertEqual([e.code for e in self.Errors(garbage)], ["open"])


if __name__ == "__main__":
    unittest.main(verbosity=2)
