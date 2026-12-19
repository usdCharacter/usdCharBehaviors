#!/usr/bin/env python3
"""Writes town_npc_usdview.usda: examples/town's townsperson made host-free,
so it runs in usdview (or any UsdImaging viewport) under brainImaging with
no game around it.

    python3 examples/usdview/make_town_usdview.py

The town brain asks its host for three things a viewport does not give:
the Clock (World source), the body's Velocity (Body source) and ten
navQuery answers, and it hands its steer to a capsule Locomotion. This
script keeps every other prim of examples/town/town_npc.usda as it is and
replaces those four with logic inside the brain:

- the Clock runs from 05:36 at 0.2 game hours a second
  (timer.elapsed), so a day of errands takes about 80 seconds;
- the body integrates its own velocity: the steer, turned from the body's
  frame to the stage's by the heading the brain already keeps, times the
  capsule's 140 cm/s, eased (math.lerp) in place of the capsule's
  acceleration limit, and added to the position each tick (delay.float);
- each place is a fixed point on the ground; its "navQuery" answers are
  the straight line to it, in the body's frame, and its length;
- the position goes to the biped's Main.avars:tx and tz, as Heading
  already sends Main.avars:ry.

The output is an over on /Biped: compose it over usdRig's
examples/biped/Biped.usda (bin/usdview_town.sh does) with town_set.usda,
the props that mark the places.
"""

import json
import os
import sys

from pxr import Sdf

HERE = os.path.dirname(os.path.abspath(__file__))
SRC = os.path.join(HERE, "..", "town", "town_npc.usda")
OUT = os.path.join(HERE, "town_npc_usdview.usda")
TABLE_SRC = os.path.join(HERE, "..", "town", "biped_rig_table.json")
TABLE_OUT = os.path.join(HERE, "biped_rig_table.json")

BRAIN = Sdf.Path("/Biped/Brain")
MAIN = "/Biped/Rig/Main"

# Ground positions, cm (x, z). town_set.usda puts its props here.
PLACES = {
    "home": (0.0, 0.0),
    "well": (450.0, 350.0),
    "market": (-250.0, 650.0),
    "smithy": (-550.0, 0.0),
    "tavern": (300.0, -450.0),
}
CLOCK_START = 5.6       # hours
CLOCK_RATE = 0.2        # game hours per real second
MAX_SPEED = 140.0       # cm/s, the capsule's
EASE = 0.05             # per tick, in place of maxAccel 220 cm/s^2
DT = 1.0 / 60.0         # brain:tickRate 60

DOC = '''
    The townsperson of examples/town, host-free, for usdview: the same
    daily round (Home, Well, Market, Smithy, Tavern), procedural walk,
    relaxed hands and work gestures, with what the game gave it computed
    inside the brain instead. Written by make_town_usdview.py from
    examples/town/town_npc.usda; edit that script, not this file.

    - Clock: from 05:36, 0.2 game hours a second (timer.elapsed).
    - Body: velocity = the steer turned from the body's frame to the
      stage's by the heading, times 140 cm/s, eased; position = its sum
      over the ticks. The position drives Main.avars:tx and tz; Heading
      still drives Main.avars:ry.
    - Places: fixed points (town_set.usda marks them); the "path" to each
      is the straight line, in the body's frame, and its length.

    Run it under brainImaging over usdRig's biped:

        bin/usdview_town.sh <usdRig>/examples/biped/Biped.usda

    The brain ticks on usdview's timeline (brain/time), 60 times a second
    of stage time; play forward from the start frame.
'''


def node(layer, name, op, inputs, outputs, comment=None):
    path = BRAIN.AppendChild(name)
    spec = Sdf.CreatePrimInLayer(layer, path)
    spec.specifier = Sdf.SpecifierDef
    spec.typeName = "BrainLogicNode"
    if comment:
        spec.comment = comment
    attr = Sdf.AttributeSpec(spec, "brain:id", Sdf.ValueTypeNames.String,
                             variability=Sdf.VariabilityUniform)
    attr.default = "townNpcView.node." + name[0].lower() + name[1:]
    a = Sdf.AttributeSpec(spec, "brain:op", Sdf.ValueTypeNames.Token,
                          variability=Sdf.VariabilityUniform)
    a.default = op
    for key, (vtype, value) in inputs.items():
        a = Sdf.AttributeSpec(spec, "inputs:" + key, vtype)
        if isinstance(value, str) and value.startswith("/"):
            a.connectionPathList.explicitItems = [Sdf.Path(value)]
        else:
            a.default = value
    for key, vtype in outputs.items():
        Sdf.AttributeSpec(spec, "outputs:" + key, vtype)
    return path


def out(name, port="result"):
    return str(BRAIN.AppendChild(name)) + ".outputs:" + port


def binding(layer, name, source, target):
    spec = Sdf.CreatePrimInLayer(layer, BRAIN.AppendChild(name))
    spec.specifier = Sdf.SpecifierDef
    spec.typeName = "BrainRigBinding"
    a = Sdf.AttributeSpec(spec, "brain:id", Sdf.ValueTypeNames.String,
                          variability=Sdf.VariabilityUniform)
    a.default = "townNpcView.out." + name[0].lower() + name[1:]
    r = Sdf.RelationshipSpec(spec, "brain:source")
    r.targetPathList.explicitItems = [Sdf.Path(source)]
    r = Sdf.RelationshipSpec(spec, "brain:target")
    r.targetPathList.explicitItems = [Sdf.Path(target)]
    a = Sdf.AttributeSpec(spec, "brain:targetKind", Sdf.ValueTypeNames.Token,
                          variability=Sdf.VariabilityUniform)
    a.default = "hostInput"


def main():
    F = Sdf.ValueTypeNames.Float
    F2 = Sdf.ValueTypeNames.Float2
    F3 = Sdf.ValueTypeNames.Float3
    B = Sdf.ValueTypeNames.Bool

    src = Sdf.Layer.FindOrOpen(SRC)
    if not src:
        sys.exit("cannot open " + SRC)
    layer = Sdf.Layer.CreateAnonymous(".usda")
    layer.TransferContent(src)
    layer.comment = DOC
    layer.documentation = ""
    # The real rig comes from usdRig's Biped.usda: drop the stand-in, and
    # make /Biped an over so it composes onto the biped's own prim.
    biped = layer.GetPrimAtPath("/Biped")
    biped.specifier = Sdf.SpecifierOver
    biped.typeName = ""
    del biped.nameChildren["Rig"]
    brain = layer.GetPrimAtPath(BRAIN)
    brain.GetAttributeAtPath(BRAIN.AppendProperty("brain:id")).default = \
        "townNpcView.brain"

    # The host's sources, channels, sensors and capsule go.
    for name in ["World", "Body", "Clock", "Velocity", "Locomotion"]:
        del brain.nameChildren[name]
    for child in list(brain.nameChildren):
        if child.typeName == "BrainSensor":
            del brain.nameChildren[child.name]

    # --- the clock ------------------------------------------------------------
    node(layer, "RunTime", "timer.elapsed", {"a": (B, True)}, {"result": F},
         "Seconds since the brain started: the input is always true.")
    node(layer, "DayHours", "math.mul",
         {"a": (F, out("RunTime")), "b": (F, CLOCK_RATE)}, {"result": F})
    node(layer, "DayHoursSum", "math.add",
         {"a": (F, out("DayHours")), "b": (F, CLOCK_START)}, {"result": F})
    node(layer, "DayClock", "math.wrap",
         {"a": (F, out("DayHoursSum")), "min": (F, 0.0), "max": (F, 24.0)},
         {"result": F})

    # --- the body: heading, velocity, position ---------------------------------
    node(layer, "HeadingRadians", "math.mul",
         {"a": (F, out("LastHeading")), "b": (F, 0.017453293)}, {"result": F},
         "The heading the brain kept last tick, for turning the steer from "
         "the body's frame to the stage's and the places back.")
    node(layer, "HeadingCos", "math.cos",
         {"a": (F, out("HeadingRadians"))}, {"result": F})
    node(layer, "HeadingSin", "math.sin",
         {"a": (F, out("HeadingRadians"))}, {"result": F})
    node(layer, "SteerParts", "vec.break2",
         {"a": (F2, str(BRAIN.AppendChild("Memory")) + ".slot:steer")},
         {"x": F, "y": F})
    node(layer, "SteerXCos", "math.mul",
         {"a": (F, out("SteerParts", "x")), "b": (F, out("HeadingCos"))},
         {"result": F})
    node(layer, "SteerZSin", "math.mul",
         {"a": (F, out("SteerParts", "y")), "b": (F, out("HeadingSin"))},
         {"result": F})
    node(layer, "SteerXSin", "math.mul",
         {"a": (F, out("SteerParts", "x")), "b": (F, out("HeadingSin"))},
         {"result": F})
    node(layer, "SteerZCos", "math.mul",
         {"a": (F, out("SteerParts", "y")), "b": (F, out("HeadingCos"))},
         {"result": F})
    node(layer, "WorldSteerX", "math.add",
         {"a": (F, out("SteerXCos")), "b": (F, out("SteerZSin"))},
         {"result": F})
    node(layer, "WorldSteerZ", "math.sub",
         {"a": (F, out("SteerZCos")), "b": (F, out("SteerXSin"))},
         {"result": F})
    for axis in ("X", "Z"):
        node(layer, "WantV" + axis, "math.mul",
             {"a": (F, out("WorldSteer" + axis)), "b": (F, MAX_SPEED)},
             {"result": F})
        node(layer, "LastV" + axis, "delay.float",
             {"a": (F, out("V" + axis))}, {"result": F})
        node(layer, "V" + axis, "math.lerp",
             {"a": (F, out("LastV" + axis)), "b": (F, out("WantV" + axis)),
              "t": (F, EASE)}, {"result": F})
        node(layer, "Step" + axis, "math.mul",
             {"a": (F, out("V" + axis)), "b": (F, DT)}, {"result": F})
        node(layer, "LastP" + axis, "delay.float",
             {"a": (F, out("P" + axis))}, {"result": F})
        node(layer, "P" + axis, "math.add",
             {"a": (F, out("LastP" + axis)), "b": (F, out("Step" + axis))},
             {"result": F})
    node(layer, "BodyVelocity", "vec.make2",
         {"x": (F, out("VX")), "y": (F, out("VZ"))}, {"result": F2})

    # --- the places: straight lines, in the body's frame -----------------------
    for place, (px, pz) in PLACES.items():
        cap = place[0].upper() + place[1:]
        node(layer, cap + "DX", "math.sub",
             {"a": (F, px), "b": (F, out("LastPX"))}, {"result": F})
        node(layer, cap + "DZ", "math.sub",
             {"a": (F, pz), "b": (F, out("LastPZ"))}, {"result": F})
        node(layer, cap + "DXCos", "math.mul",
             {"a": (F, out(cap + "DX")), "b": (F, out("HeadingCos"))},
             {"result": F})
        node(layer, cap + "DZSin", "math.mul",
             {"a": (F, out(cap + "DZ")), "b": (F, out("HeadingSin"))},
             {"result": F})
        node(layer, cap + "DXSin", "math.mul",
             {"a": (F, out(cap + "DX")), "b": (F, out("HeadingSin"))},
             {"result": F})
        node(layer, cap + "DZCos", "math.mul",
             {"a": (F, out(cap + "DZ")), "b": (F, out("HeadingCos"))},
             {"result": F})
        node(layer, cap + "BodyX", "math.sub",
             {"a": (F, out(cap + "DXCos")), "b": (F, out(cap + "DZSin"))},
             {"result": F})
        node(layer, cap + "BodyZ", "math.add",
             {"a": (F, out(cap + "DXSin")), "b": (F, out(cap + "DZCos"))},
             {"result": F})
        node(layer, cap + "Way", "vec.make3",
             {"x": (F, out(cap + "BodyX")), "y": (F, 0.0),
              "z": (F, out(cap + "BodyZ"))}, {"result": F3})
        node(layer, cap + "Flat", "vec.make2",
             {"x": (F, out(cap + "DX")), "y": (F, out(cap + "DZ"))},
             {"result": F2})
        node(layer, cap + "Distance", "vec.length2",
             {"a": (F2, out(cap + "Flat"))}, {"result": F})

    # The slots the host filled now follow the nodes.
    memory = layer.GetPrimAtPath(BRAIN.AppendChild("Memory"))
    links = {"slot:clock": out("DayClock"), "slot:velocity": out("BodyVelocity")}
    for place in PLACES:
        cap = place[0].upper() + place[1:]
        links["slot:%sCorner" % place] = out(cap + "Way")
        links["slot:%sPath" % place] = out(cap + "Distance")
    for slot, source in links.items():
        attr = memory.attributes[slot]
        attr.connectionPathList.explicitItems = [Sdf.Path(source)]
    memory.attributes["slot:clock"].default = CLOCK_START
    # Where the body is and which way it faces, as slots, so a debugger or
    # a viewport overlay can read them off the blackboard.
    for slot, source in [("slot:posX", out("PX")), ("slot:posZ", out("PZ")),
                         ("slot:heading", out("HeadingValue"))]:
        attr = Sdf.AttributeSpec(memory, slot, F)
        attr.default = 0.0
        attr.connectionPathList.explicitItems = [Sdf.Path(source)]

    binding(layer, "RootX", out("PX"), MAIN + ".avars:tx")
    binding(layer, "RootZ", out("PZ"), MAIN + ".avars:tz")

    layer.Export(OUT)
    print("wrote", OUT)
    write_table()


def write_table():
    """The town's stand-in rig table, plus the two inputs RootX and RootZ
    write, for compiling this brain without a bake of the biped (the
    brainLoaderTownUsdview test)."""
    with open(TABLE_SRC) as f:
        table = json.load(f)
    table["comment"] = (
        "examples/town/biped_rig_table.json plus /Biped/Rig/Main.avars:tx "
        "and tz, which RootX and RootZ write. Written by "
        "make_town_usdview.py; under usdview the real biped is baked instead.")
    names = [i["name"] for i in table["inputs"]]
    at = names.index(MAIN + ".avars:ry") + 1
    for axis in ("tz", "tx"):
        if MAIN + ".avars:" + axis not in names:
            table["inputs"].insert(at, {"name": MAIN + ".avars:" + axis,
                                        "kind": "double"})
    # The town table's layout: one input per line.
    inputs = ",\n".join("    " + json.dumps(i, separators=(", ", ": "))
                         .replace("{", "{ ").replace("}", " }")
                         for i in table.pop("inputs"))
    text = json.dumps(table, indent=2)
    text = text[:-2] + ',\n  "inputs": [\n' + inputs + "\n  ]\n}\n"
    with open(TABLE_OUT, "w") as f:
        f.write(text)
    print("wrote", TABLE_OUT)


if __name__ == "__main__":
    main()
