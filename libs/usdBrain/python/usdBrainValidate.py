#!/usr/bin/env python3
"""Validates authored usdBrain prims against the usdBrain schemas.

    python usdBrainValidate.py hero_brain.usda [more.usda ...]
    python usdBrainValidate.py --base hero_brain.usda hero_pad_profile.usda
    python usdBrainValidate.py --strict file.usda      # warnings fail too

Each file is opened as a stage and every brain prim on it is checked:

  * the layer opens and composes without errors;
  * every prim under a BrainRoot has a registered Brain* type (Scope prims
    may group them) and sits under the prim type the spec's inventory names;
  * every authored property of a brain prim is a schema property, a property
    of an applied Brain API schema, or one of the documented conventions
    (Blackboard slot:<name>, LogicNode inputs:<name> / outputs:<name>,
    IntentChannel brain:default), with the schema's type and variability;
  * token values are within the schema's allowedTokens;
  * every relationship target and attribute connection survives
    composition and resolves on the composed stage, is the kind of object the schema names, has the right
    value type, and stays inside its own BrainRoot;
  * the structural rules the spec states outright (a StateMachine's initial
    state is its child, a HardwareBridge names its Safety, ...), and the
    authoring rules of the blend and robot properties that the scene walk
    shares (clips, sync groups, inertializers, joints, axes and limits; see
    README.md, "Blend and robot authoring rules").

Exit status: 0 clean, 1 with errors (or warnings under --strict), 2 when a
file cannot be read at all.

The module needs nothing but OpenUSD's `pxr`. The usdBrain plugin must be
registered (PXR_PLUGINPATH_NAME=<...>/usdBrain/resources); when it is not,
the resources directory beside this script's directory is registered.

As a library:

    import usdBrainValidate
    issues = usdBrainValidate.ValidateFile("hero_brain.usda")
    issues = usdBrainValidate.ValidateStage(stage)
    errors = [i for i in issues if i.severity == usdBrainValidate.ERROR]
"""

import argparse
import difflib
import math
import os
import sys

from pxr import Plug, Sdf, Tf, Usd, UsdGeom

ERROR = "error"
WARNING = "warning"

PLUGIN_NAME = "usdBrain"
SCHEMA_RESOURCE = "usdBrain/schema.usda"

# The value types a blackboard slot, a LogicNode parameter and a channel
# default may have, as Sdf value type names.
SLOT_TYPES = ("bool", "int", "float", "float2", "float3", "quatf")

# brain:valueType -> the Sdf type of the channel's slot and brain:default.
CHANNEL_VALUE_TYPES = {
    "bool": "bool",
    "float": "float",
    "float2": "float2",
    "float3": "float3",
    "quatf": "quatf",
    "event": "bool",  # an event is held in a bool slot and takes no default
}

# Slot merge rules (customData token merge) and the slot types each takes.
MERGE_RULES = {
    "max": ("int", "float"),
    "sum": ("int", "float", "float2", "float3"),
    "or": ("bool",),
}

# Prim types that may group brain prims without being one.
GROUPING_TYPES = ("Scope",)

# Relationships that may name a prim under another BrainRoot.
CROSS_BRAIN_RELS = (("BrainIntentSource", "brain:upstream"),
                    ("BrainRigAPI", "brain:brain"))

# usdRig names the authoring rules read on rig prims (not usdBrain schema
# names): the clip length of the proposed RigExecClipPlayer and
# RigExecBlendSpace, the UsdPhysicsRevoluteJoint limit attributes (degrees)
# a Safety's brain:limits reads from the bridge's joint prims, and the rig
# types a typed target is checked against (typeless stand-ins are trusted).
RIG_LENGTH = "rigExec:length"
LIMIT_NAMES = ("physics:lowerLimit", "physics:upperLimit")
RIG_TYPES = {
    ("BrainRoot", "brain:inertializers"): ("RigExecInertialize",),
    ("BrainTransition", "brain:inertializers"): ("RigExecInertialize",),
    ("BrainRoot", "brain:manip:layer"): ("RigExecAnimLayer",),
    ("BrainLayerDrive", "brain:layer"): ("RigExecAnimLayer",),
    ("BrainLayerDrive", "brain:clip"): ("RigExecClipPlayer",
                                        "RigExecBlendSpace"),
    ("BrainHardwareBridge", "brain:joints"): ("RigExecJoint",),
}

# Schema attributes that may carry a connection, and the value types of the
# slot or node output they connect to.
CONNECTABLE = {("BrainLayerDrive", "brain:rate"): ("float",),
               ("BrainRigBinding", "brain:weight"): ("float",)}


class Issue(object):
    """One finding: severity (ERROR or WARNING), a short stable code, the
    path of the prim or property it is about, and a message."""

    __slots__ = ("severity", "code", "path", "message")

    def __init__(self, severity, code, path, message):
        self.severity = severity
        self.code = code
        self.path = str(path)
        self.message = message

    def __str__(self):
        return "%s: %s: %s [%s]" % (self.path, self.severity, self.message,
                                    self.code)

    __repr__ = __str__


def EnsurePlugin():
    """Returns the usdBrain plugin, registering the resources directory next
    to this script's directory when PXR_PLUGINPATH_NAME does not name one.
    Must run before the first stage is opened."""
    registry = Plug.Registry()
    plugin = registry.GetPluginWithName(PLUGIN_NAME)
    if plugin:
        return plugin
    here = os.path.dirname(os.path.abspath(__file__))
    candidate = os.path.join(os.path.dirname(here), "resources")
    if os.path.isfile(os.path.join(candidate, "plugInfo.json")):
        registry.RegisterPlugins(candidate)
        plugin = registry.GetPluginWithName(PLUGIN_NAME)
    if not plugin:
        raise RuntimeError(
            "the usdBrain schema plugin is not registered: set "
            "PXR_PLUGINPATH_NAME to the directory holding its plugInfo.json "
            "(<prefix>/plugin/usdBrain/resources)")
    return plugin


class _Schema(object):
    """What the validator knows about the schema library: the registered
    types, and the annotations of the source schema.usda that usdGenSchema
    does not carry into generatedSchema.usda."""

    _instance = None

    @classmethod
    def Get(cls):
        if cls._instance is None:
            cls._instance = cls()
        return cls._instance

    def __init__(self):
        plugin = EnsurePlugin()
        types = plugin.metadata.get("Types", {})
        self.kinds = dict((name, info.get("schemaKind", ""))
                          for name, info in types.items())
        self.concrete = set(n for n, k in self.kinds.items()
                            if k == "concreteTyped")
        self.apis = set(n for n, k in self.kinds.items() if k.endswith("API"))
        self.multipleApply = set(n for n, k in self.kinds.items()
                                 if k == "multipleApplyAPI")
        path = plugin.FindPluginResource(SCHEMA_RESOURCE)
        layer = Sdf.Layer.FindOrOpen(path) if path else None
        if not layer:
            raise RuntimeError(
                "the usdBrain plugin at %s has no %s; reinstall it or run "
                "generate.sh" % (plugin.resourcePath, SCHEMA_RESOURCE))
        self.annotations = {}  # schema name -> {property base name -> dict}
        self.livesUnder = {}   # schema name -> tuple of parent type names
        self.prefixes = {}     # multiple-apply API -> property namespace
        self.canOnlyApplyTo = {}
        for spec in layer.rootPrims:
            if spec.name not in self.kinds:
                continue
            custom = dict(spec.customData)
            if "brainLivesUnder" in custom:
                self.livesUnder[spec.name] = tuple(custom["brainLivesUnder"])
            if "propertyNamespacePrefix" in custom:
                self.prefixes[spec.name] = custom["propertyNamespacePrefix"]
            if "apiSchemaCanOnlyApplyTo" in custom:
                self.canOnlyApplyTo[spec.name] = tuple(
                    custom["apiSchemaCanOnlyApplyTo"])
            self.annotations[spec.name] = dict(
                (prop.name, dict(prop.customData)) for prop in spec.properties)
        registry = Usd.SchemaRegistry()
        missing = [n for n in sorted(self.concrete)
                   if not registry.FindConcretePrimDefinition(n)]
        if missing:
            raise RuntimeError(
                "the usdBrain plugin is registered but the schema registry "
                "has no definition for %s; it was probably registered after "
                "the registry was first used" % ", ".join(missing))

    def Annotation(self, prim, name):
        """The schema.usda customData of property `name` as it applies to
        `prim`, and the schema that declares it; ({}, None) when no brain
        schema of the prim declares it."""
        typeName = prim.GetTypeName()
        if typeName in self.annotations and name in self.annotations[typeName]:
            return self.annotations[typeName][name], typeName
        if name in self.annotations.get("BrainPrim", {}) and \
                typeName in self.concrete:
            return self.annotations["BrainPrim"][name], "BrainPrim"
        for applied in _AppliedSchemas(prim):
            api, _, instance = applied.partition(":")
            if api not in self.annotations:
                continue
            if api in self.multipleApply:
                prefix = "%s:%s:" % (self.prefixes.get(api, ""), instance)
                if name.startswith(prefix):
                    base = name[len(prefix):]
                    if base in self.annotations[api]:
                        return self.annotations[api][base], api
            elif name in self.annotations[api]:
                return self.annotations[api][name], api
        return {}, None


def _AppliedSchemas(prim):
    """Every authored apiSchemas entry, known to the registry or not."""
    return list(prim.GetPrimTypeInfo().GetAppliedAPISchemas())


def _TypeName(attr):
    return str(attr.GetTypeName())


class _Validator(object):

    def __init__(self, stage):
        self.stage = stage
        self.schema = _Schema.Get()
        self.issues = []
        self._owners = {}
        self.writers = {}  # slot attribute path -> descriptions of writers

    # -- reporting ----------------------------------------------------------

    def Error(self, code, path, message):
        self.issues.append(Issue(ERROR, code, path, message))

    def Warn(self, code, path, message):
        self.issues.append(Issue(WARNING, code, path, message))

    # -- helpers ------------------------------------------------------------

    def IsBrainType(self, prim):
        return prim.GetTypeName() in self.schema.concrete

    def Owner(self, prim):
        """The BrainRoot `prim` belongs to: itself when it is one, else its
        nearest BrainRoot ancestor, else None."""
        path = prim.GetPath()
        if path in self._owners:
            return self._owners[path]
        owner = None
        p = prim
        while p and not p.IsPseudoRoot():
            if p.GetTypeName() == "BrainRoot":
                owner = p.GetPath()
                break
            p = p.GetParent()
        self._owners[path] = owner
        return owner

    def Describe(self, path):
        """Classifies a relationship target or connection source. Returns
        (kinds, description, prim, attribute); kinds is empty when the path
        does not resolve."""
        prim = self.stage.GetPrimAtPath(path.GetPrimPath())
        if not prim or not prim.IsDefined():
            return set(), "nothing (no such prim)", None, None
        typeName = prim.GetTypeName()
        inBrain = self.Owner(prim) is not None or self.IsBrainType(prim)
        if path.IsPropertyPath():
            prop = prim.GetProperty(path.name)
            if not prop or not prop.IsDefined():
                return set(), "nothing (%s has no property %s)" % (
                    prim.GetPath(), path.name), None, None
            attr = prim.GetAttribute(path.name)
            attr = attr if attr and attr.IsDefined() else None
            if attr and typeName == "BrainBlackboard" and \
                    path.name.startswith("slot:"):
                return {"slot"}, "a %s slot" % _TypeName(attr), prim, attr
            if attr and typeName == "BrainLogicNode" and \
                    path.name.startswith("outputs:"):
                return ({"nodeOutput"}, "a %s LogicNode output" %
                        _TypeName(attr), prim, attr)
            if not inBrain:
                return ({"rigProperty"}, "a property of a prim outside the "
                        "brain", prim, attr)
            return ({"brainProperty"}, "a property of a %s" %
                    (typeName or "typeless prim"), prim, attr)
        kinds = set()
        if self.IsBrainType(prim):
            kinds.add(typeName)
        elif not inBrain:
            kinds.add("rigPrim")
        if prim.IsA(UsdGeom.Xformable):
            kinds.add("xformable")
        described = "a %s prim" % typeName if typeName else "a typeless prim"
        return kinds, described, prim, None

    # -- stage --------------------------------------------------------------

    def Run(self):
        stage = self.stage
        for error in stage.GetCompositionErrors():
            self.Error("composition", stage.GetRootLayer().identifier,
                       str(error))
        checked = 0
        predicate = Usd.TraverseInstanceProxies(Usd.PrimDefaultPredicate)
        for prim in Usd.PrimRange.Stage(stage, predicate):
            typeName = prim.GetTypeName()
            applied = _AppliedSchemas(prim)
            brainApis = [a for a in applied if a.startswith("Brain")]
            isBrain = typeName in self.schema.concrete
            if isBrain or brainApis:
                checked += 1
            if not isBrain:
                self.CheckNonBrainPrim(prim, typeName)
            if brainApis:
                self.CheckAppliedSchemas(prim, brainApis)
            if isBrain:
                self.CheckPlacement(prim)
            try:
                if isBrain or brainApis:
                    self.CheckProperties(prim, isBrain)
                if isBrain:
                    getattr(self, "Check" + typeName, lambda p: None)(prim)
            except Tf.ErrorException as e:
                self.Error("composition", prim.GetPath(),
                           "OpenUSD raised an error while reading this "
                           "prim: %s" % str(e).strip().splitlines()[-1])
        self.CheckIds()
        self.CheckWriters()
        if checked == 0:
            overs = [p for p in stage.TraverseAll()
                     if not p.IsDefined() and
                     p.GetTypeName() in self.schema.concrete]
            if overs:
                self.Warn("undefined-overs", stage.GetRootLayer().identifier,
                          "the %d brain prims of this layer sit under "
                          "undefined 'over' prims and were not checked; "
                          "validate the stage that composes them (--base)"
                          % len(overs))
        return self.issues

    def CheckNonBrainPrim(self, prim, typeName):
        if typeName.startswith("Brain") and \
                self.schema.kinds.get(typeName) != "concreteTyped":
            close = difflib.get_close_matches(
                typeName, sorted(self.schema.concrete), 1)
            hint = "; did you mean %s?" % close[0] if close else ""
            if typeName in self.schema.kinds:
                hint = "; %s is not a concrete prim type" % typeName
            self.Error("unknown-type", prim.GetPath(),
                       "%s is not a registered brain prim type%s"
                       % (typeName, hint))
            return
        owner = self.Owner(prim)
        if owner is not None and typeName not in GROUPING_TYPES:
            self.Error("foreign-prim", prim.GetPath(),
                       "%s under BrainRoot %s: only Brain* prims (and Scope "
                       "prims that group them) live under a BrainRoot"
                       % ("a %s prim" % typeName if typeName
                          else "a typeless prim", owner))

    def CheckAppliedSchemas(self, prim, brainApis):
        schema = self.schema
        for applied in brainApis:
            api, _, instance = applied.partition(":")
            if api not in schema.apis:
                close = difflib.get_close_matches(api, sorted(schema.apis), 1)
                self.Error("unknown-api", prim.GetPath(),
                           "apiSchemas names %s, which is not a registered "
                           "brain API schema%s" % (
                               applied,
                               "; did you mean %s?" % close[0] if close else ""))
                continue
            if api in schema.multipleApply and not instance:
                self.Error("unknown-api", prim.GetPath(),
                           "%s is a multiple-apply schema and needs an "
                           "instance name (%s:<name>)" % (api, api))
            if api not in schema.multipleApply and instance:
                self.Error("unknown-api", prim.GetPath(),
                           "%s is a single-apply schema and takes no "
                           "instance name" % api)
            only = schema.canOnlyApplyTo.get(api)
            if only and prim.GetTypeName() not in only:
                self.Error("placement", prim.GetPath(),
                           "%s can only be applied to %s, not to %s" % (
                               api, " or ".join(only),
                               prim.GetTypeName() or "a typeless prim"))
            elif api.endswith(("UnrealAPI", "UnityAPI", "GodotAPI", "OmniAPI")) \
                    and not self.IsBrainType(prim):
                self.Error("placement", prim.GetPath(),
                           "%s is an engine hint for brain prims; %s is not "
                           "one" % (api, prim.GetTypeName() or "a typeless prim"))

    def CheckPlacement(self, prim):
        typeName = prim.GetTypeName()
        parent = prim.GetParent()
        while parent and not parent.IsPseudoRoot() and \
                parent.GetTypeName() in GROUPING_TYPES:
            parent = parent.GetParent()
        parentType = parent.GetTypeName() if parent else ""
        owner = self.Owner(parent) if parent and not parent.IsPseudoRoot() \
            else None
        want = self.schema.livesUnder.get(typeName)
        if want is None:
            # BrainRoot and BrainInteractionPoint: outside every brain.
            if owner is not None:
                self.Error("placement", prim.GetPath(),
                           "a %s does not live under a BrainRoot (%s)"
                           % (typeName, owner))
        elif parentType not in want:
            self.Error("placement", prim.GetPath(),
                       "a %s lives under %s, not under %s" % (
                           typeName, " or ".join(want),
                           parentType or "a typeless prim"))

    # -- properties ---------------------------------------------------------

    def CheckProperties(self, prim, isBrain):
        definition = prim.GetPrimDefinition()
        schemaNames = set(definition.GetPropertyNames())
        typeName = prim.GetTypeName()
        for prop in prim.GetAuthoredProperties():
            name = prop.GetName()
            if name in schemaNames:
                annotation, declaredBy = self.schema.Annotation(prim, name)
                if declaredBy is None:
                    continue  # a property of some other schema; not ours
                self.CheckEngineHint(prim, prop)
                self.CheckSchemaProperty(prim, prop, definition, annotation,
                                         declaredBy)
            elif not isBrain:
                if name.startswith("brain:"):
                    self.UnknownProperty(prim, prop, schemaNames)
            elif typeName == "BrainBlackboard" and name.startswith("slot:"):
                self.CheckSlot(prim, prop)
            elif typeName == "BrainLogicNode" and \
                    name.startswith(("inputs:", "outputs:")):
                self.CheckNodeParameter(prim, prop)
            elif typeName == "BrainIntentChannel" and name == "brain:default":
                pass  # checked with the channel
            else:
                self.UnknownProperty(prim, prop, schemaNames)
        # Required relationships.
        for applied in [typeName] + _AppliedSchemas(prim):
            api, _, instance = applied.partition(":")
            for base, annotation in self.schema.annotations.get(api, {}).items():
                if not annotation.get("brainRequired"):
                    continue
                name = base
                if api in self.schema.multipleApply:
                    name = "%s:%s:%s" % (self.schema.prefixes[api], instance, base)
                if not _Targets(prim, name):
                    self.Error("missing-target", prim.GetPath().AppendProperty(name),
                               "a %s needs a %s target" % (api, name))

    # Engine hints the translators read, and the prim types they read them
    # on (translators/README.md); on any other prim a translator ignores the
    # hint, which is worth a warning, not an error: the runtime ignores
    # every hint.
    HINT_PLACES = {
        "rigTarget": ("BrainRigBinding", "BrainLayerDrive"),
        "bake": ("BrainRigBinding", "BrainLayerDrive"),
        "skeleton": ("BrainRoot",),
    }

    def CheckEngineHint(self, prim, prop):
        parts = prop.GetName().split(":")
        if len(parts) != 3 or parts[0] != "brain" or \
                parts[1] not in ("unreal", "unity", "godot", "omni"):
            return
        places = self.HINT_PLACES.get(parts[2])
        if places is None or not prop.IsAuthored():
            return
        if prim.GetTypeName() not in places:
            self.Warn("hint-unused", prop.GetPath(),
                      "%s is read only on a %s; no translator reads it on a "
                      "%s" % (prop.GetName(), " or ".join(places),
                              prim.GetTypeName() or "typeless prim"))

    def UnknownProperty(self, prim, prop, schemaNames):
        name = prop.GetName()
        typeName = prim.GetTypeName()
        schema = self.schema
        # A property of a Brain API schema that is not applied?
        for api, prefix in schema.prefixes.items():
            if name.startswith(prefix + ":"):
                rest = name[len(prefix) + 1:]
                instance, _, base = rest.partition(":")
                if base in schema.annotations.get(api, {}):
                    self.Error("api-not-applied", prop.GetPath(),
                               "%s is a property of %s:%s, which is not in "
                               "the prim's apiSchemas" % (name, api, instance))
                    return
        for api in schema.apis - schema.multipleApply:
            if name in schema.annotations.get(api, {}):
                self.Error("api-not-applied", prop.GetPath(),
                           "%s is a property of %s, which is not in the "
                           "prim's apiSchemas" % (name, api))
                return
        candidates = sorted(schemaNames)
        if typeName == "BrainIntentChannel":
            candidates.append("brain:default")
        close = difflib.get_close_matches(name, candidates, 1)
        hint = "; did you mean %s?" % close[0] if close else ""
        self.Error("unknown-property", prop.GetPath(),
                   "%s is not a property of %s%s" % (
                       name, typeName or "the applied brain API schemas", hint))

    def CheckSchemaProperty(self, prim, prop, definition, annotation,
                            declaredBy):
        name = prop.GetName()
        path = prop.GetPath()
        specType = definition.GetSpecType(name)
        isRelDef = specType == Sdf.SpecTypeRelationship
        # The authored specs say what was written; the composed property
        # object follows the schema.
        for spec in prop.GetPropertyStack(Usd.TimeCode.Default()):
            if isinstance(spec, Sdf.RelationshipSpec) != isRelDef:
                self.Error("wrong-kind", path,
                           "%s is %s in the schema but authored as %s in %s"
                           % (name,
                              "a relationship" if isRelDef else "an attribute",
                              "an attribute" if isRelDef else "a relationship",
                              spec.layer.GetDisplayName()))
                return
        if isRelDef:
            self.CheckRelationship(prim, prop, annotation, declaredBy)
            return
        attrDef = definition.GetAttributeDefinition(name)
        wantType = str(attrDef.GetTypeName())
        wantVariability = attrDef.GetVariability()
        for spec in prop.GetPropertyStack(Usd.TimeCode.Default()):
            where = spec.layer.GetDisplayName()
            if str(spec.typeName) != wantType:
                self.Error("wrong-type", path,
                           "%s is authored as %s in %s; the schema says %s"
                           % (name, spec.typeName, where, wantType))
            if spec.HasInfo("variability") and \
                    spec.variability != wantVariability:
                self.Error("wrong-variability", path,
                           "%s is authored as %s in %s; the schema says %s" % (
                               name, _VariabilityName(spec.variability), where,
                               _VariabilityName(wantVariability)))
        if wantVariability == Sdf.VariabilityUniform and \
                prop.GetNumTimeSamples() > 0:
            self.Error("wrong-variability", path,
                       "%s is uniform and cannot carry time samples" % name)
        allowed = attrDef.GetMetadata("allowedTokens")
        if allowed:
            allowed = list(allowed)
            for value in _AuthoredValues(prop):
                tokens = value if wantType.endswith("[]") else [value]
                for token in tokens or []:
                    if token not in allowed:
                        self.Error("bad-token", path,
                                   "%s = \"%s\" is not one of %s" % (
                                       name, token, ", ".join(allowed)))
        connections = prop.GetConnections()
        self.CheckNothingLost(prop, connections, "connectionPathList",
                              "connections")
        if connections:
            key = (declaredBy, name)
            if key not in CONNECTABLE:
                self.Error("connection", path,
                           "%s does not take a connection" % name)
            else:
                self.CheckSources(prim, prop, connections, CONNECTABLE[key],
                                  "connection")

    def CheckRelationship(self, prim, rel, annotation, declaredBy):
        name = rel.GetName()
        path = rel.GetPath()
        targets = rel.GetTargets()
        self.CheckNothingLost(rel, targets, "targetPathList", "targets")
        if len(targets) > 1 and not annotation.get("brainMultiple"):
            self.Error("too-many-targets", path,
                       "%s takes one target and has %d" % (name, len(targets)))
        want = list(annotation.get("brainTargets", []))
        valueTypes = list(annotation.get("brainValueTypes", []))
        baseName = name.rsplit(":", 1)[-1] if declaredBy in \
            self.schema.multipleApply else name
        crossBrain = (declaredBy, baseName) in CROSS_BRAIN_RELS
        owner = self.Owner(prim)
        for target in targets:
            kinds, described, targetPrim, attr = self.Describe(target)
            if not kinds and targetPrim is None:
                self.Error("unresolved-target", path,
                           "%s targets <%s>, which is %s" % (
                               name, target, described))
                continue
            if want and not (kinds & set(want)):
                self.Error("wrong-target", path,
                           "%s targets <%s>, which is %s; it takes %s" % (
                               name, target, described, _KindList(want)))
                continue
            brainKind = bool(kinds - {"rigPrim", "rigProperty", "xformable"})
            if brainKind and not crossBrain and owner is not None and \
                    self.Owner(targetPrim) != owner:
                self.Error("cross-brain-target", path,
                           "%s targets <%s>, which is not under this prim's "
                           "BrainRoot <%s>" % (name, target, owner))
            if crossBrain and owner is not None and \
                    targetPrim.GetPath() == owner:
                self.Error("wrong-target", path,
                           "%s targets its own BrainRoot" % name)
            if attr is not None and valueTypes and \
                    _TypeName(attr) not in valueTypes:
                self.Error("value-type", path,
                           "%s targets <%s>, which is %s; it takes %s" % (
                               name, target, described,
                               " or ".join(valueTypes)))

    def CheckSources(self, prim, attr, sources, valueTypes, what,
                     single=True):
        """An attribute connection: a slot or node output of this brain."""
        path = attr.GetPath()
        if single and len(sources) > 1:
            self.Error("connection", path,
                       "%s has %d connections; it takes one" % (
                           attr.GetName(), len(sources)))
        owner = self.Owner(prim)
        for source in sources:
            kinds, described, sourcePrim, sourceAttr = self.Describe(source)
            if not kinds and sourcePrim is None:
                self.Error("unresolved-target", path,
                           "%s connects to <%s>, which is %s" % (
                               attr.GetName(), source, described))
                continue
            if not (kinds & {"slot", "nodeOutput"}):
                self.Error("wrong-target", path,
                           "%s connects to <%s>, which is %s; it takes a "
                           "blackboard slot or a LogicNode output" % (
                               attr.GetName(), source, described))
                continue
            if self.Owner(sourcePrim) != owner:
                self.Error("cross-brain-target", path,
                           "%s connects to <%s>, which is not under this "
                           "prim's BrainRoot <%s>" % (
                               attr.GetName(), source, owner))
            if _TypeName(sourceAttr) not in valueTypes:
                self.Error("value-type", path,
                           "%s connects to <%s>, which is %s; it takes %s" % (
                               attr.GetName(), source, described,
                               " or ".join(valueTypes)))

    def CheckNothingLost(self, prop, composed, listName, what):
        """Targets that point outside a reference or payload do not survive
        composition: OpenUSD drops them with a warning and the property
        reads as empty."""
        if composed:
            return
        for spec in prop.GetPropertyStack(Usd.TimeCode.Default()):
            listOp = getattr(spec, listName, None)
            if listOp is None:
                continue
            authored = list(listOp.explicitItems) + list(listOp.addedItems) + \
                list(listOp.prependedItems) + list(listOp.appendedItems)
            if authored:
                self.Error("lost-target", prop.GetPath(),
                           "%s names <%s> in %s, but no %s survive "
                           "composition: the path lies outside the reference "
                           "that brings this prim in" % (
                               prop.GetName(), authored[0],
                               spec.layer.GetDisplayName(), what))
                return

    # -- conventions --------------------------------------------------------

    def CheckDynamicAttribute(self, prop, what):
        """Common to slots and node parameters. Returns the attribute, or
        None when it cannot be one."""
        if not isinstance(prop, Usd.Attribute):
            self.Error("wrong-kind", prop.GetPath(),
                       "%s %s is a relationship; it must be an attribute"
                       % (what, prop.GetName()))
            return None
        typeName = _TypeName(prop)
        if typeName not in SLOT_TYPES:
            self.Error("slot-type", prop.GetPath(),
                       "%s %s has type %s; the supported types are %s" % (
                           what, prop.GetName(), typeName,
                           ", ".join(SLOT_TYPES)))
            return None
        for spec in prop.GetPropertyStack(Usd.TimeCode.Default()):
            if str(spec.typeName) != typeName:
                self.Error("wrong-type", prop.GetPath(),
                           "%s is %s in %s and %s elsewhere" % (
                               prop.GetName(), spec.typeName,
                               spec.layer.GetDisplayName(), typeName))
        return prop

    def CheckSlot(self, prim, prop):
        attr = self.CheckDynamicAttribute(prop, "slot")
        if prop.GetName() == "slot:" or prop.GetName().endswith(":"):
            self.Error("unknown-property", prop.GetPath(), "a slot needs a name")
        if attr is None:
            return
        sources = attr.GetConnections()
        self.CheckNothingLost(attr, sources, "connectionPathList",
                              "connections")
        if sources:
            # slot:x.connect: the brain writes its own slot from logic.
            self.CheckSources(prim, attr, sources, (_TypeName(attr),),
                              "connection", single=False)
            for source in sources:
                self.writers.setdefault(attr.GetPath(), []).append(
                    "the connection to <%s>" % source)
        custom = attr.GetCustomData()
        for key in custom:
            if key != "merge":
                self.Warn("slot-merge", attr.GetPath(),
                          "customData key %s is not part of the slot "
                          "convention (only merge is)" % key)
        if "merge" in custom:
            rule = custom["merge"]
            if rule not in MERGE_RULES:
                self.Error("slot-merge", attr.GetPath(),
                           "merge rule \"%s\" is not one of %s" % (
                               rule, ", ".join(sorted(MERGE_RULES))))
            elif _TypeName(attr) not in MERGE_RULES[rule]:
                self.Error("slot-merge", attr.GetPath(),
                           "merge rule %s applies to %s slots, not to %s" % (
                               rule, ", ".join(MERGE_RULES[rule]),
                               _TypeName(attr)))

    def CheckNodeParameter(self, prim, prop):
        attr = self.CheckDynamicAttribute(prop, "LogicNode parameter")
        if attr is None:
            return
        name = attr.GetName()
        sources = attr.GetConnections()
        self.CheckNothingLost(attr, sources, "connectionPathList",
                              "connections")
        if name.startswith("outputs:"):
            if sources:
                self.Error("connection", attr.GetPath(),
                           "%s is an output and does not take a connection"
                           % name)
            return
        if sources:
            self.CheckSources(prim, attr, sources, (_TypeName(attr),),
                              "connection")

    # -- per-type rules -----------------------------------------------------

    def CheckBrainRoot(self, prim):
        # The entry machine must be a direct part of this brain.
        self.NoteWriter(prim, "brain:manip:heldSlot", "the held flag of")
        entry = _Targets(prim, "brain:entry")
        for target in entry:
            machine = self.stage.GetPrimAtPath(target)
            if machine and machine.GetTypeName() == "BrainStateMachine":
                parent = machine.GetParent()
                while parent and parent.GetTypeName() in GROUPING_TYPES:
                    parent = parent.GetParent()
                if parent != prim:
                    self.Error("structure", prim.GetPath().AppendProperty(
                        "brain:entry"),
                        "brain:entry must be a top-level StateMachine of "
                        "this BrainRoot, and <%s> is nested" % target)
        for name in ("brain:tickRate",):
            value = prim.GetAttribute(name).Get()
            if value is not None and value <= 0:
                self.Error("structure", prim.GetPath().AppendProperty(name),
                           "%s must be above zero" % name)
        inner = prim.GetAttribute("brain:innerRate").Get()
        if inner is not None and not (inner >= 0 and math.isfinite(inner)):
            self.Error("bad-value", prim.GetPath().AppendProperty(
                "brain:innerRate"),
                "brain:innerRate is 0 (no joint loop) or above 0")
        if prim.GetAttribute("brain:manip:commit").Get() == "layer" and \
                not _Targets(prim, "brain:manip:layer"):
            self.Error("missing-target", prim.GetPath().AppendProperty(
                "brain:manip:layer"),
                "brain:manip:commit = \"layer\" keys a released drag into an "
                "anim layer, and brain:manip:layer names none")
        self.CheckRigTypes(prim, "BrainRoot", "brain:manip:layer")
        self.CheckRigTypes(prim, "BrainRoot", "brain:inertializers")
        targets = _Targets(prim, "brain:inertializers")
        if len(set(targets)) != len(targets):
            self.Error("structure", prim.GetPath().AppendProperty(
                "brain:inertializers"),
                "brain:inertializers names a prim twice")

    def CheckRigTypes(self, prim, typeName, relName):
        """A typed rig target must have the rig type the walk drives."""
        want = RIG_TYPES[(typeName, relName)]
        for target in _Targets(prim, relName):
            rigPrim = self.stage.GetPrimAtPath(target.GetPrimPath())
            if target.IsPropertyPath() or not rigPrim or \
                    self.Owner(rigPrim) is not None:
                continue
            got = rigPrim.GetTypeName()
            if got and got not in want:
                self.Error("wrong-target", prim.GetPath().AppendProperty(
                    relName),
                    "%s targets <%s>, which is a %s prim; it takes a %s" % (
                        relName, target, got, " or a ".join(want)))

    def CheckBrainIntentChannel(self, prim):
        valueType = prim.GetAttribute("brain:valueType").Get()
        want = CHANNEL_VALUE_TYPES.get(valueType)
        if want is None:
            return  # reported as a bad token
        if prim.GetAttribute("brain:direction").Get() != "out":
            self.NoteWriter(prim, "brain:slot", "in channel")
        default = prim.GetAttribute("brain:default")
        if default and default.IsAuthored():
            path = default.GetPath()
            if valueType == "event":
                self.Error("wrong-type", path,
                           "an event channel takes no brain:default")
            for spec in default.GetPropertyStack(Usd.TimeCode.Default()):
                if valueType != "event" and str(spec.typeName) != want:
                    self.Error("wrong-type", path,
                               "brain:default is authored as %s; a %s "
                               "channel's default is %s" % (
                                   spec.typeName, valueType, want))
                if spec.variability != Sdf.VariabilityUniform:
                    self.Error("wrong-variability", path,
                               "brain:default is authored as varying; it "
                               "is uniform")
            if default.GetNumTimeSamples() > 0:
                self.Error("wrong-variability", path,
                           "brain:default is uniform and cannot carry time "
                           "samples")
            if default.GetConnections():
                self.Error("connection", path,
                           "brain:default does not take a connection")
        for target in _Targets(prim, "brain:slot"):
            kinds, described, _, attr = self.Describe(target)
            if attr is not None and "slot" in kinds and \
                    _TypeName(attr) != want:
                self.Error("value-type", prim.GetPath().AppendProperty(
                    "brain:slot"),
                    "a %s channel fills a %s slot, and <%s> is %s" % (
                        valueType, want, target, described))
        rangeAttr = prim.GetAttribute("brain:range")
        if rangeAttr and rangeAttr.HasAuthoredValue():
            value = rangeAttr.Get()
            if value is not None and value[0] > value[1]:
                self.Error("structure", rangeAttr.GetPath(),
                           "brain:range is (min, max) and min is above max")
            if valueType not in ("float", "float2", "float3"):
                self.Error("structure", rangeAttr.GetPath(),
                           "brain:range clamps float, float2 and float3 "
                           "channels; this channel is %s" % valueType)

    def CheckBrainInputContext(self, prim):
        rel = prim.GetRelationship("brain:activeWhen")
        for target in _Targets(prim, "brain:activeWhen"):
            channel = self.stage.GetPrimAtPath(target)
            if not channel or channel.GetTypeName() != "BrainIntentChannel":
                continue
            direction = channel.GetAttribute("brain:direction").Get()
            valueType = channel.GetAttribute("brain:valueType").Get()
            if direction != "out" or valueType != "bool":
                self.Error("structure", rel.GetPath(),
                           "brain:activeWhen takes a bool out channel; <%s> "
                           "is a %s %s channel" % (target, valueType, direction))

    def CheckBrainStateMachine(self, prim):
        rel = prim.GetRelationship("brain:initial")
        for target in _Targets(prim, "brain:initial"):
            state = self.stage.GetPrimAtPath(target)
            if state and state.GetTypeName() == "BrainState" and \
                    _Machine(state) != prim:
                self.Error("structure", rel.GetPath(),
                           "brain:initial must be a child State, and <%s> "
                           "is not a child of <%s>" % (target, prim.GetPath()))

    def CheckBrainTransition(self, prim):
        rel = prim.GetRelationship("brain:to")
        source = prim.GetParent()
        while source and source.GetTypeName() in GROUPING_TYPES:
            source = source.GetParent()
        if not source or source.GetTypeName() != "BrainState":
            return  # reported as a placement error
        for target in _Targets(prim, "brain:to"):
            state = self.stage.GetPrimAtPath(target)
            if state and state.GetTypeName() == "BrainState" and \
                    _Machine(state) != _Machine(source):
                self.Error("structure", rel.GetPath(),
                           "brain:to must be a State of the same "
                           "StateMachine as its source <%s>, and <%s> is not"
                           % (source.GetPath(), target))
        targets = _Targets(prim, "brain:inertializers")
        if not targets:
            return
        at = prim.GetPath().AppendProperty("brain:inertializers")
        if prim.GetAttribute("brain:blendMode").Get() != "inertialize":
            self.Error("structure", at,
                       "brain:inertializers names the ops an inertialize "
                       "transition pulses, and this transition's "
                       "brain:blendMode is not \"inertialize\"")
            return
        owner = self.Owner(prim)
        root = self.stage.GetPrimAtPath(owner) if owner else None
        listed = _Targets(root, "brain:inertializers") if root else []
        for target in targets:
            if target not in listed and \
                    self.stage.GetPrimAtPath(target.GetPrimPath()):
                self.Error("structure", at,
                           "brain:inertializers targets <%s>, which is not "
                           "one of the BrainRoot's brain:inertializers" %
                           target)
        if len(set(targets)) != len(targets):
            self.Error("structure", at,
                       "brain:inertializers names a prim twice")

    def CheckBrainLogicNode(self, prim):
        op = prim.GetAttribute("brain:op")
        if not op.HasAuthoredValue() or not op.Get():
            self.Error("structure", prim.GetPath().AppendProperty("brain:op"),
                       "a LogicNode needs a brain:op")

    def CheckBrainTapBinding(self, prim):
        self.NoteWriter(prim, "brain:slot", "tap")

    def CheckBrainSensor(self, prim):
        self.NoteWriter(prim, "brain:resultSlot", "sensor")
        rate = prim.GetAttribute("brain:rate").Get()
        owner = self.Owner(prim)
        root = self.stage.GetPrimAtPath(owner) if owner else None
        if root and rate is not None:
            tickRate = root.GetAttribute("brain:tickRate").Get()
            if tickRate is not None and rate > tickRate:
                self.Error("structure", prim.GetPath().AppendProperty(
                    "brain:rate"),
                    "brain:rate (%g Hz) is above the brain's tickRate "
                    "(%g Hz)" % (rate, tickRate))

    def CheckBrainLayerDrive(self, prim):
        if not _Targets(prim, "brain:layer") and \
                not _Targets(prim, "brain:clip"):
            self.Error("missing-target", prim.GetPath(),
                       "a LayerDrive needs a brain:layer or a brain:clip")
        value = prim.GetAttribute("brain:range").Get()
        if value is not None and value[0] > value[1]:
            self.Error("structure", prim.GetPath().AppendProperty(
                "brain:range"),
                "brain:range is (min, max) and min is above max")
        self.CheckRigTypes(prim, "BrainLayerDrive", "brain:layer")
        self.CheckRigTypes(prim, "BrainLayerDrive", "brain:clip")
        path = prim.GetPath()
        clips = _Targets(prim, "brain:clip")
        group = prim.GetAttribute("brain:syncGroup")
        grouped = group.HasAuthoredValue() and bool(group.Get())
        if not clips:
            if _Targets(prim, "brain:param"):
                self.Error("structure", path.AppendProperty("brain:param"),
                           "brain:param writes a blend space's parameter, "
                           "and this LayerDrive has no brain:clip")
            if group.HasAuthoredValue():
                self.Error("structure", path.AppendProperty(
                    "brain:syncGroup"),
                    "brain:syncGroup shares a clip's phase, and this "
                    "LayerDrive has no brain:clip")
            return
        if grouped and prim.GetAttribute("brain:loop").Get() == "once":
            self.Error("structure", path.AppendProperty("brain:syncGroup"),
                       "brain:loop is \"once\" and the clip is in sync group "
                       "\"%s\"; a synced clip loops or ping-pongs"
                       % group.Get())
        rate = prim.GetAttribute("brain:rate").Get()
        if rate is not None and not math.isfinite(rate):
            self.Error("bad-value", path.AppendProperty("brain:rate"),
                       "brain:rate is not a finite number")
        clip = self.stage.GetPrimAtPath(clips[0].GetPrimPath())
        if not clip or clips[0].IsPropertyPath() or \
                self.Owner(clip) is not None:
            return  # reported as an unresolved or wrong target
        if _Targets(prim, "brain:param") and \
                clip.GetTypeName() == "RigExecClipPlayer":
            self.Error("wrong-target", path.AppendProperty("brain:param"),
                       "brain:param writes a blend space's parameter, and "
                       "<%s> is a RigExecClipPlayer" % clips[0])
        length = clip.GetAttribute(RIG_LENGTH)
        value = length.Get() if length else None
        if value is None:
            self.Error("clip-length", path.AppendProperty("brain:clip"),
                       "brain:clip targets <%s>, which has no %s value: the "
                       "clip's length in seconds is read from it" % (
                           clips[0], RIG_LENGTH))
        elif not isinstance(value, float) or not math.isfinite(value) or \
                value <= 0:
            self.Error("clip-length", length.GetPath(),
                       "%s is %r; a clip needs a double length above 0 "
                       "seconds" % (RIG_LENGTH, value))

    def CheckBrainHardwareBridge(self, prim):
        joints = _Targets(prim, "brain:joints")
        ids = prim.GetAttribute("brain:hardwareJoints").Get() or []
        if len(joints) != len(ids):
            self.Error("structure", prim.GetPath(),
                       "brain:joints has %d targets and brain:hardwareJoints "
                       "%d ids; they pair up in order" % (len(joints), len(ids)))
        self.CheckRigTypes(prim, "BrainHardwareBridge", "brain:joints")
        rate = prim.GetAttribute("brain:rate").Get()
        if rate is not None and not (math.isfinite(rate) and rate > 0):
            self.Error("bad-value", prim.GetPath().AppendProperty("brain:rate"),
                       "brain:rate must be finite and above 0 Hz")
        axesAttr = prim.GetAttribute("brain:hardwareAxes")
        authored = axesAttr.HasAuthoredValue()
        axes = list(axesAttr.Get() or []) if authored else []
        at = prim.GetPath().AppendProperty("brain:hardwareAxes")
        if authored and len(axes) != len(joints):
            self.Error("structure", at,
                       "brain:hardwareAxes has %d axes and brain:joints %d "
                       "targets; they pair up in order" % (len(axes),
                                                           len(joints)))
        for i, target in enumerate(joints):
            if target.IsPropertyPath():
                continue
            if not authored:
                self.Error("structure", at,
                           "brain:joints targets the joint prim <%s>, read "
                           "as a hinge, and brain:hardwareAxes gives no axis"
                           % target)
                break
            if i < len(axes):
                axis = axes[i]
                if not all(math.isfinite(c) for c in axis) or \
                        all(c == 0 for c in axis):
                    self.Error("bad-value", at,
                               "the hinge axis of <%s> is %s; it must be "
                               "finite and not zero" % (target, tuple(axis)))

    def CheckBrainSafety(self, prim):
        path = prim.GetPath()
        for name, positive in (("brain:maxVelocity", True),
                               ("brain:maxTorque", False),
                               ("brain:watchdog", True)):
            value = prim.GetAttribute(name).Get()
            if value is None:
                continue
            if not math.isfinite(value) or value < 0 or \
                    (positive and value == 0):
                self.Error("bad-value", path.AppendProperty(name),
                           "%s must be finite and %s" % (
                               name, "above 0" if positive else
                               "not negative"))
        guards = _Targets(prim, "brain:guards")
        if len(set(guards)) != len(guards):
            self.Error("structure", path.AppendProperty("brain:guards"),
                       "brain:guards names a prim twice")
        limits = _Targets(prim, "brain:limits")
        if not limits:
            return
        source = limits[0]
        at = path.AppendProperty("brain:limits")
        # The bridges of this brain that name this Safety, in visit order.
        owner = self.Owner(prim)
        bridges = []
        predicate = Usd.TraverseInstanceProxies(Usd.PrimDefaultPredicate)
        root = self.stage.GetPrimAtPath(owner) if owner else None
        if root is None:
            return
        for other in Usd.PrimRange(root, predicate):
            if other.GetTypeName() == "BrainHardwareBridge" and \
                    path in _Targets(other, "brain:safety"):
                bridges.append(other)
        if not bridges:
            return
        first = [t.GetPrimPath() for t in _Targets(bridges[0], "brain:joints")]
        for other in bridges[1:]:
            mine = [t.GetPrimPath() for t in _Targets(other, "brain:joints")]
            if mine != first:
                self.Error("structure", at,
                           "bridges <%s> and <%s> name this Safety and list "
                           "different joints" % (bridges[0].GetPath(),
                                                 other.GetPath()))
        for joint in first:
            if not joint.HasPrefix(source):
                self.Error("structure", at,
                           "brain:limits targets <%s>, and the bridge joint "
                           "<%s> is not at or under it" % (source, joint))
                continue
            jointPrim = self.stage.GetPrimAtPath(joint)
            for name in LIMIT_NAMES:
                attr = jointPrim.GetAttribute(name) if jointPrim else None
                value = attr.Get() if attr else None
                if not isinstance(value, float):
                    self.Error("joint-limits", at,
                               "brain:limits reads %s (float or double, "
                               "degrees) from the joint <%s>, which has none"
                               % (name, joint))

    # -- slot writers -------------------------------------------------------

    def NoteWriter(self, prim, relName, what):
        for target in _Targets(prim, relName):
            kinds, _, _, attr = self.Describe(target)
            if attr is not None and "slot" in kinds:
                self.writers.setdefault(attr.GetPath(), []).append(
                    "%s <%s>" % (what, prim.GetPath()))

    def CheckWriters(self):
        """Two writers to one slot in a tick is a compile error unless the
        slot declares a merge rule."""
        for path in sorted(self.writers):
            writers = self.writers[path]
            if len(writers) < 2:
                continue
            attr = self.stage.GetAttributeAtPath(path)
            if attr.GetCustomDataByKey("merge"):
                continue
            self.Error("slot-writers", path,
                       "%d writers (%s) and no merge rule; declare one with "
                       "customData = { token merge = \"max\" } (max, or, sum)"
                       % (len(writers), "; ".join(writers)))

    # -- ids ----------------------------------------------------------------

    def CheckIds(self):
        seen = {}
        missing = {}
        predicate = Usd.TraverseInstanceProxies(Usd.PrimDefaultPredicate)
        for prim in Usd.PrimRange.Stage(self.stage, predicate):
            if not self.IsBrainType(prim):
                continue
            owner = self.Owner(prim)
            attr = prim.GetAttribute("brain:id")
            value = attr.Get() if attr.HasAuthoredValue() else None
            if not value:
                missing.setdefault(owner, []).append(prim.GetPath())
                continue
            first = seen.setdefault((owner, value), prim.GetPath())
            if first != prim.GetPath() and owner is not None:
                self.Error("duplicate-id", attr.GetPath(),
                           "brain:id \"%s\" is also the id of <%s>; ids are "
                           "unique within a BrainRoot" % (value, first))
        for owner, paths in sorted(missing.items(), key=lambda kv: str(kv[0])):
            where = "BrainRoot <%s>" % owner if owner else "the stage"
            self.Warn("missing-id", owner or paths[0],
                      "%d brain prim%s of %s carr%s no brain:id (first: <%s>); "
                      "phase 2 re-exports match assets by it" % (
                          len(paths), "" if len(paths) == 1 else "s", where,
                          "ies" if len(paths) == 1 else "y", paths[0]))


def _Targets(prim, name):
    """The composed targets of a relationship; empty when it has none, does
    not exist, or was authored as an attribute (reported as wrong-kind)."""
    rel = prim.GetRelationship(name)
    if not rel:
        return []
    try:
        return rel.GetTargets()
    except Tf.ErrorException:
        return []


def _Machine(state):
    parent = state.GetParent()
    while parent and parent.GetTypeName() in GROUPING_TYPES:
        parent = parent.GetParent()
    return parent


def _VariabilityName(variability):
    return "uniform" if variability == Sdf.VariabilityUniform else "varying"


def _KindList(kinds):
    names = {
        "slot": "a blackboard slot",
        "nodeOutput": "a LogicNode output",
        "rigPrim": "a rig prim outside the brain",
        "rigProperty": "a property of a rig prim outside the brain",
        "xformable": "an Xformable prim",
    }
    return " or ".join(names.get(k, "a %s" % k) for k in kinds)


def _AuthoredValues(attr):
    values = []
    if attr.HasAuthoredValue():
        default = attr.Get()
        if default is not None:
            values.append(default)
        for time in attr.GetTimeSamples():
            value = attr.Get(time)
            if value is not None:
                values.append(value)
    return values


def ValidateStage(stage):
    """Checks every brain prim of an open stage. Returns a list of Issue."""
    return _Validator(stage).Run()


def ValidateFile(path, base=None):
    """Opens `path` as a stage and validates it. With `base` (a list of
    layer paths), `path` is composed as the strongest sublayer over them,
    which is how an input profile layer is checked. A file that cannot be
    opened yields a single "open" error."""
    _Schema.Get()  # registers the plugin before the first stage opens
    try:
        if base:
            root = Sdf.Layer.CreateAnonymous("usdBrainValidate.usda")
            root.subLayerPaths = [os.path.abspath(p) for p in [path] + list(base)]
            for layerPath in root.subLayerPaths:
                if not Sdf.Layer.FindOrOpen(layerPath):
                    return [Issue(ERROR, "open", layerPath,
                                  "cannot open the layer")]
            stage = Usd.Stage.Open(root)
        else:
            stage = Usd.Stage.Open(path)
    except Tf.ErrorException as e:
        return [Issue(ERROR, "open", path, "cannot open the layer: %s" % e)]
    if not stage:
        return [Issue(ERROR, "open", path, "cannot open the layer")]
    return ValidateStage(stage)


def main(argv=None):
    parser = argparse.ArgumentParser(
        description="Validate usdBrain prims against the usdBrain schemas.")
    parser.add_argument("files", nargs="+", help="USD layers to validate")
    parser.add_argument("--base", action="append", default=[],
                        metavar="LAYER",
                        help="compose each file as a sublayer over LAYER "
                             "(repeatable), for layers of overs such as an "
                             "input profile")
    parser.add_argument("--strict", action="store_true",
                        help="treat warnings as errors")
    parser.add_argument("-q", "--quiet", action="store_true",
                        help="print only errors and the summary of failures")
    args = parser.parse_args(argv)
    try:
        _Schema.Get()
    except RuntimeError as e:
        print("usdBrainValidate: %s" % e, file=sys.stderr)
        return 2
    status = 0
    for path in args.files:
        if not os.path.isfile(path):
            print("%s: error: no such file [open]" % path, file=sys.stderr)
            status = 2
            continue
        issues = ValidateFile(path, args.base)
        errors = [i for i in issues if i.severity == ERROR]
        warnings = [i for i in issues if i.severity == WARNING]
        for issue in issues:
            if issue.severity == ERROR or not args.quiet:
                print("%s: %s" % (path, issue))
        failed = bool(errors) or (args.strict and bool(warnings))
        if any(i.code == "open" for i in errors):
            status = 2
        elif failed and status == 0:
            status = 1
        if not args.quiet or failed:
            print("%s: %s (%d error%s, %d warning%s)" % (
                path, "FAILED" if failed else "ok",
                len(errors), "" if len(errors) == 1 else "s",
                len(warnings), "" if len(warnings) == 1 else "s"))
    return status


if __name__ == "__main__":
    sys.exit(main())
