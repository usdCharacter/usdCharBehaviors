#!/usr/bin/env python3
"""Writes the schema reference of README.md from schema.usda.

    python usdBrainSchemaDoc.py            # print the reference
    python usdBrainSchemaDoc.py --update   # rewrite it inside ../README.md

The reference sits between the two marker comments in README.md; everything
outside them is hand-written. generate.sh runs this, and the
usdBrainSchemaGenerated test fails when the README is out of date.
"""

import os
import re
import sys

from pxr import Sdf

HERE = os.path.dirname(os.path.abspath(__file__))
LIB_DIR = os.path.dirname(HERE)
BEGIN = "<!-- BEGIN GENERATED SCHEMA REFERENCE (libs/usdBrain/generate.sh) -->"
END = "<!-- END GENERATED SCHEMA REFERENCE -->"

GROUPS = [
    ("Common base", ["BrainPrim"]),
    ("Root", ["BrainRoot"]),
    ("Inputs", ["BrainIntentSource", "BrainIntentChannel"]),
    ("Input profile (optional, never compiled)",
     ["BrainInputMap", "BrainInputBindingAPI", "BrainInputContext"]),
    ("Logic", ["BrainStateMachine", "BrainState", "BrainTransition",
               "BrainLogicNode"]),
    ("Memory", ["BrainBlackboard", "BrainTapBinding", "BrainSensor",
                "BrainGoal"]),
    ("Output", ["BrainRigBinding", "BrainLayerDrive", "BrainLocomotion",
                "BrainEvent", "BrainSafety"]),
    ("External", ["BrainHardwareBridge", "BrainInteractionPoint"]),
    ("Applied API schemas", ["BrainRigAPI", "BrainUnrealAPI", "BrainUnityAPI",
                             "BrainGodotAPI", "BrainOmniAPI"]),
]

TARGET_NAMES = {
    "slot": "slot",
    "nodeOutput": "LogicNode output",
    "rigPrim": "rig prim",
    "rigProperty": "rig property",
    "xformable": "Xformable prim",
}


def _Cell(text):
    text = re.sub(r"\s+", " ", str(text)).strip()
    return text.replace("|", "\\|").replace("<", "&lt;").replace(">", "&gt;")


def _Number(value):
    return ("%r" % value) if isinstance(value, bool) else ("%g" % value)


def _Default(spec):
    if isinstance(spec, Sdf.RelationshipSpec):
        return "none"
    value = spec.default
    if value is None:
        return "none"
    typeName = str(spec.typeName)
    if typeName.endswith("[]"):
        return "`[%s]`" % ", ".join('"%s"' % v for v in value)
    if typeName == "bool":
        return "`true`" if value else "`false`"
    if typeName in ("token", "string"):
        return '`"%s"`' % value
    if typeName == "asset":
        return "`@%s@`" % value.path
    if hasattr(value, "__len__"):
        return "`(%s)`" % ", ".join("%g" % v for v in value)
    return "`%g`" % value


def _Type(spec):
    if isinstance(spec, Sdf.RelationshipSpec):
        return "rel[]" if spec.customData.get("brainMultiple") else "rel"
    prefix = "uniform " if spec.variability == Sdf.VariabilityUniform else ""
    return prefix + str(spec.typeName)


def _Constraint(spec):
    custom = spec.customData
    if isinstance(spec, Sdf.RelationshipSpec):
        parts = []
        targets = [TARGET_NAMES.get(t, "`%s`" % t)
                   for t in custom.get("brainTargets", [])]
        if targets:
            parts.append(" or ".join(targets))
        if custom.get("brainValueTypes"):
            parts.append("of type " + " or ".join(custom["brainValueTypes"]))
        if custom.get("brainRequired"):
            parts.append("required")
        return "; ".join(parts)
    allowed = spec.GetInfo("allowedTokens") if spec.HasInfo("allowedTokens") \
        else None
    if allowed:
        return ", ".join("`%s`" % t for t in allowed)
    return ""


def Reference(schemaPath):
    """The markdown reference for schema.usda, without the markers."""
    layer = Sdf.Layer.FindOrOpen(schemaPath)
    if not layer:
        raise RuntimeError("cannot open " + schemaPath)
    out = []
    documented = set()
    for group, names in GROUPS:
        out.append("### %s" % group)
        out.append("")
        for name in names:
            spec = layer.GetPrimAtPath("/" + name)
            if not spec:
                raise RuntimeError("schema.usda has no class " + name)
            documented.add(name)
            custom = spec.customData
            apiType = custom.get("apiSchemaType")
            prefix = custom.get("propertyNamespacePrefix")
            if apiType == "multipleApply":
                kind = "multiple-apply API schema, instance properties `%s:<n>:...`" % prefix
            elif apiType:
                kind = "single-apply API schema"
            elif spec.typeName:
                kind = "concrete typed prim"
            else:
                kind = "abstract typed base"
            facts = [kind]
            if custom.get("brainLivesUnder"):
                facts.append("lives under " + " or ".join(
                    "`%s`" % t for t in custom["brainLivesUnder"]))
            if custom.get("apiSchemaCanOnlyApplyTo"):
                facts.append("applies to " + " or ".join(
                    "`%s`" % t for t in custom["apiSchemaCanOnlyApplyTo"]))
            if not apiType and name != "BrainPrim":
                facts.append("inherits `BrainPrim` (`brain:id`)")
            out.append("#### %s" % name)
            out.append("")
            text = "; ".join(facts)
            out.append("*%s.*" % (text[0].upper() + text[1:]))
            out.append("")
            for paragraph in re.split(r"\n\s*\n", spec.documentation.strip()):
                out.append(_Cell(paragraph))
                out.append("")
            if not spec.properties:
                out.append("No properties of its own.")
                out.append("")
                continue
            out.append("| Property | Type | Default | Allowed tokens / targets | Notes |")
            out.append("|---|---|---|---|---|")
            for prop in spec.properties:
                shown = prop.name
                if apiType == "multipleApply":
                    shown = "%s:<n>:%s" % (prefix, prop.name)
                out.append("| `%s` | %s | %s | %s | %s |" % (
                    shown, _Type(prop), _Default(prop), _Constraint(prop),
                    _Cell(prop.documentation)))
            out.append("")
    extra = sorted(set(p.name for p in layer.rootPrims) - documented - {"GLOBAL"})
    if extra:
        raise RuntimeError("usdBrainSchemaDoc.GROUPS does not list: " +
                           ", ".join(extra))
    return "\n".join(out).rstrip() + "\n"


def UpdatedReadme(readmePath, schemaPath):
    """README.md with its generated section replaced; None when the file or
    its markers are missing."""
    try:
        with open(readmePath, encoding="utf-8") as f:
            text = f.read()
    except OSError:
        return None
    begin = text.find(BEGIN)
    end = text.find(END)
    if begin < 0 or end < begin:
        return None
    return (text[:begin] + BEGIN + "\n\n" + Reference(schemaPath) + "\n" +
            text[end:])


def main():
    schema = os.path.join(LIB_DIR, "schema.usda")
    readme = os.path.join(LIB_DIR, "README.md")
    if "--update" in sys.argv[1:]:
        text = UpdatedReadme(readme, schema)
        if text is None:
            sys.exit("usdBrainSchemaDoc: README.md or its markers are missing")
        with open(readme, "w", encoding="utf-8", newline="\n") as f:
            f.write(text)
        return 0
    sys.stdout.write(Reference(schema))
    return 0


if __name__ == "__main__":
    sys.exit(main())
