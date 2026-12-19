#!/usr/bin/env python3
"""Writes town_set.usda: plain props that mark the five places of
town_npc_usdview.usda, so the errands read in a viewport. Positions come
from make_town_usdview.PLACES (cm, the biped's units).

    python3 examples/usdview/make_town_set.py
"""

import os

from pxr import Gf, Sdf, Usd, UsdGeom

import make_town_usdview as town

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, "town_set.usda")


def box(stage, path, center, size, color, rotate_y=0.0):
    cube = UsdGeom.Cube.Define(stage, path)
    cube.CreateSizeAttr(1.0)
    cube.CreateDisplayColorAttr([Gf.Vec3f(*color)])
    xf = UsdGeom.XformCommonAPI(cube)
    xf.SetTranslate(Gf.Vec3d(*center))
    xf.SetRotate(Gf.Vec3f(0, rotate_y, 0))
    xf.SetScale(Gf.Vec3f(*size))
    return cube


def cylinder(stage, path, center, radius, height, color):
    cyl = UsdGeom.Cylinder.Define(stage, path)
    cyl.CreateAxisAttr("Y")
    cyl.CreateRadiusAttr(radius)
    cyl.CreateHeightAttr(height)
    cyl.CreateDisplayColorAttr([Gf.Vec3f(*color)])
    UsdGeom.XformCommonAPI(cyl).SetTranslate(Gf.Vec3d(*center))
    return cyl


def main():
    stage = Usd.Stage.CreateNew(OUT)
    stage.SetMetadata("comment", (
        "Props for town_npc_usdview.usda: a ground and one marker per "
        "place, at make_town_usdview.PLACES. Written by make_town_set.py."))
    UsdGeom.SetStageMetersPerUnit(stage, 0.01)
    UsdGeom.SetStageUpAxis(stage, UsdGeom.Tokens.y)
    root = UsdGeom.Xform.Define(stage, "/Town")
    stage.SetDefaultPrim(root.GetPrim())

    ground = UsdGeom.Mesh.Define(stage, "/Town/Ground")
    h = 1100.0
    ground.CreatePointsAttr([(-h, 0, -h), (h, 0, -h), (h, 0, h), (-h, 0, h)])
    ground.CreateFaceVertexCountsAttr([4])
    ground.CreateFaceVertexIndicesAttr([0, 3, 2, 1])
    ground.CreateExtentAttr([(-h, 0, -h), (h, 0, h)])
    ground.CreateDisplayColorAttr([Gf.Vec3f(0.42, 0.55, 0.36)])

    p = town.PLACES
    # Home: a cottage beside the starting spot, with a hearth stone.
    hx, hz = p["home"]
    box(stage, "/Town/Home/Cottage", (hx - 170, 95, hz + 130), (220, 190, 200),
        (0.78, 0.68, 0.52))
    box(stage, "/Town/Home/Roof", (hx - 170, 215, hz + 130), (240, 70, 220),
        (0.55, 0.22, 0.16))
    box(stage, "/Town/Home/Hearth", (hx - 40, 12, hz + 40), (50, 24, 50),
        (0.35, 0.33, 0.32))
    # Well: a stone ring and a little roof on two posts.
    wx, wz = p["well"]
    cylinder(stage, "/Town/Well/Ring", (wx, 35, wz), 55, 70, (0.55, 0.55, 0.58))
    cylinder(stage, "/Town/Well/Water", (wx, 66, wz), 45, 4, (0.2, 0.35, 0.6))
    box(stage, "/Town/Well/PostA", (wx - 50, 90, wz), (8, 180, 8), (0.4, 0.27, 0.15))
    box(stage, "/Town/Well/PostB", (wx + 50, 90, wz), (8, 180, 8), (0.4, 0.27, 0.15))
    box(stage, "/Town/Well/Roof", (wx, 185, wz), (130, 10, 80), (0.55, 0.22, 0.16))
    # Market: a stall with a striped canopy and crates of produce.
    mx, mz = p["market"]
    box(stage, "/Town/Market/Counter", (mx, 45, mz), (170, 90, 70), (0.6, 0.42, 0.25))
    box(stage, "/Town/Market/Canopy", (mx, 210, mz + 10), (200, 8, 110), (0.85, 0.25, 0.25))
    box(stage, "/Town/Market/PostA", (mx - 95, 105, mz + 50), (8, 210, 8), (0.4, 0.27, 0.15))
    box(stage, "/Town/Market/PostB", (mx + 95, 105, mz + 50), (8, 210, 8), (0.4, 0.27, 0.15))
    for i, c in enumerate([(0.9, 0.55, 0.1), (0.2, 0.6, 0.2), (0.8, 0.15, 0.2)]):
        box(stage, "/Town/Market/Produce%d" % i, (mx - 55 + 55 * i, 98, mz),
            (40, 16, 40), c)
    # Smithy: a forge and an anvil on a stump.
    sx, sz = p["smithy"]
    cylinder(stage, "/Town/Smithy/Stump", (sx, 25, sz), 25, 50, (0.4, 0.27, 0.15))
    box(stage, "/Town/Smithy/Anvil", (sx, 62, sz), (60, 24, 26), (0.18, 0.18, 0.2))
    box(stage, "/Town/Smithy/Forge", (sx - 120, 50, sz - 40), (90, 100, 90), (0.32, 0.3, 0.3))
    box(stage, "/Town/Smithy/Coals", (sx - 120, 102, sz - 40), (60, 6, 60), (0.95, 0.35, 0.05))
    # Tavern: a table and barrels in front of the inn.
    tx, tz = p["tavern"]
    box(stage, "/Town/Tavern/Inn", (tx + 60, 130, tz - 260), (360, 260, 200), (0.7, 0.55, 0.38))
    box(stage, "/Town/Tavern/InnRoof", (tx + 60, 280, tz - 260), (380, 60, 220), (0.35, 0.18, 0.12))
    box(stage, "/Town/Tavern/Table", (tx, 38, tz), (90, 76, 70), (0.5, 0.33, 0.18))
    cylinder(stage, "/Town/Tavern/Barrel", (tx + 110, 45, tz - 30), 30, 90, (0.45, 0.3, 0.17))
    cylinder(stage, "/Town/Tavern/Tankard", (tx, 86, tz), 6, 18, (0.75, 0.75, 0.7))

    # Each place's point on the ground, where the brain walks to; the
    # brainLoaderTownUsdview test checks the NPC arrives at each.
    for name, (x, z) in p.items():
        place = stage.GetPrimAtPath("/Town/" + name.capitalize())
        place.SetCustomDataByKey("townPlace", Gf.Vec2d(x, z))
    stage.GetRootLayer().Save()
    print("wrote", OUT)


if __name__ == "__main__":
    main()
