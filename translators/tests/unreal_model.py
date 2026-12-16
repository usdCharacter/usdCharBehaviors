"""Validated against a model of Unreal's StateTree, not in Unreal.

UnrealModel reads an Unreal translation (the import index and the four JSON
descriptions), validates every file against
translators/unreal/usdbrain_import.schema.json with a small JSON Schema
validator (the subset the schema uses), checks that the descriptions agree
with each other (actions mapped in contexts exist, transitions name states,
conditions name Blackboard keys, the Animation Blueprint mirrors the
StateTree's states), and runs a recorded input through a model:

- the StateTree as its description says and as StateTree documents it: on
  every tick the active state's OnTick transitions are checked in order,
  a transition's condition is an expression of Blackboard keys, the first
  that holds is taken, one per tick; the minimum-duration and
  blend-running gates are the description's own conditions;
- the brain rules the description carries (brainRules: layer weights,
  events, capsule velocity), through glue_model.py.

The importer script (import_usdbrain.py) is not run: there is no Unreal
Editor here.
"""
import json
import pathlib
import re

import glue_model
from glue_model import f32


class SchemaError(Exception):
    pass


def validate(value, schema, root, where="$"):
    """Raises SchemaError at the first place \\p value breaks \\p schema."""
    if "$ref" in schema:
        ref = schema["$ref"]
        if not ref.startswith("#/$defs/"):
            raise SchemaError(f"{where}: unsupported $ref {ref}")
        return validate(value, root["$defs"][ref[8:]], root, where)
    if "oneOf" in schema:
        matches = 0
        errors = []
        for option in schema["oneOf"]:
            try:
                validate(value, option, root, where)
                matches += 1
            except SchemaError as error:
                errors.append(str(error))
        if matches != 1:
            raise SchemaError(f"{where}: matches {matches} of oneOf ({'; '.join(errors[:2])})")
        return
    if "const" in schema and value != schema["const"]:
        raise SchemaError(f"{where}: {value!r} is not {schema['const']!r}")
    if "enum" in schema and value not in schema["enum"]:
        raise SchemaError(f"{where}: {value!r} not in {schema['enum']}")
    kind = schema.get("type")
    checks = {"object": dict, "array": list, "string": str, "boolean": bool}
    if kind in checks and not isinstance(value, checks[kind]):
        raise SchemaError(f"{where}: not a {kind}")
    if kind == "number" and (isinstance(value, bool) or not isinstance(value, (int, float))):
        raise SchemaError(f"{where}: not a number")
    if kind == "integer" and (isinstance(value, bool) or not isinstance(value, int)):
        raise SchemaError(f"{where}: not an integer")
    if "minimum" in schema and value < schema["minimum"]:
        raise SchemaError(f"{where}: {value} below {schema['minimum']}")
    if "pattern" in schema and not re.search(schema["pattern"], value):
        raise SchemaError(f"{where}: {value!r} does not match {schema['pattern']}")
    if isinstance(value, dict):
        for key in schema.get("required", []):
            if key not in value:
                raise SchemaError(f"{where}: missing {key}")
        properties = schema.get("properties", {})
        for key, item in value.items():
            if key in properties:
                validate(item, properties[key], root, f"{where}.{key}")
            elif schema.get("additionalProperties") is False:
                raise SchemaError(f"{where}: unexpected {key}")
    if isinstance(value, list):
        if len(value) < schema.get("minItems", 0):
            raise SchemaError(f"{where}: fewer than {schema['minItems']} items")
        if "items" in schema:
            for i, item in enumerate(value):
                validate(item, schema["items"], root, f"{where}[{i}]")


def evaluate(c, values):
    op = c.get("op")
    if op is None:
        return bool(values.get(c["param"], False))
    if op == "always":
        return True
    if op == "never":
        return False
    if op == "not":
        return not evaluate(c["args"][0], values)
    if op in ("and", "or", "xor"):
        a, b = (evaluate(x, values) for x in c["args"])
        return {"and": a and b, "or": a or b, "xor": a != b}[op]
    left = f32(c["constantA"]) if "constantA" in c else values.get(c["param"], 0.0)
    right = values.get(c["other"], 0.0) if "other" in c else f32(c["value"])
    return glue_model.compare(left, op, right)


class UnrealModel:
    def __init__(self, out_dir, schema_path):
        self.errors = []
        out = pathlib.Path(out_dir)
        schema = json.loads(pathlib.Path(schema_path).read_text(encoding="utf-8"))
        indexes = sorted(out.rglob("*_import.json"))
        if len(indexes) != 1:
            self.errors.append(f"want one import index, got {len(indexes)}")
            return
        self.docs = {}
        for path in [indexes[0]] + [indexes[0].parent / name for name in
                                     json.loads(indexes[0].read_text(encoding="utf-8"))
                                     .get("descriptions", [])]:
            if not path.is_file():
                self.errors.append(f"the index names {path.name}, which is missing")
                continue
            doc = json.loads(path.read_text(encoding="utf-8"))
            try:
                validate(doc, schema, schema)
            except SchemaError as error:
                self.errors.append(f"{path.name}: {error}")
            self.docs[doc.get("kind")] = doc
        if not (out / indexes[0].parent / "import_usdbrain.py").is_file() and \
                not (indexes[0].parent / "import_usdbrain.py").is_file():
            self.errors.append("no import_usdbrain.py beside the index")
        if self.errors:
            return
        self._cross_check()

    def _expect(self, ok, what):
        if not ok:
            self.errors.append(what)

    def _cross_check(self):
        tree, board = self.docs["StateTree"], self.docs["BlackboardData"]
        anim, inp = self.docs["AnimBlueprint"], self.docs["EnhancedInput"]
        keys = {k["name"] for k in board["keys"]}
        states = [s["name"] for s in tree["states"]]

        def names(c):
            if "param" in c:
                yield c["param"]
            if "other" in c:
                yield c["other"]
            for a in c.get("args", []):
                yield from names(a)

        for s in tree["states"]:
            for t in s["transitions"]:
                self._expect(0 <= t["to"] < len(states), f"{t['name']} goes to no state")
                for n in names(t["condition"]):
                    self._expect(n in keys, f"{t['name']} reads {n}, not a Blackboard key")
        self._expect(anim["stateMachine"]["states"] == states,
                     "the Animation Blueprint's states are not the StateTree's")
        for t in anim["stateMachine"]["transitions"]:
            self._expect(t["from"] in states and t["to"] in states, f"anim transition {t}")
        self._expect(tree["blackboard"] == board["assetPath"], "the StateTree names another Blackboard")
        actions = {a["name"] for a in inp["actions"]}
        for c in inp["mappingContexts"]:
            for m in c["mappings"]:
                self._expect(m["action"] in actions, f"{c['name']} maps unknown {m['action']}")
        for a in inp["actions"]:
            self._expect(a["parameter"] == "" or a["parameter"] in keys,
                         f"{a['name']} writes {a['parameter']}, not a Blackboard key")
        rules = tree["brainRules"]
        self._expect([s["name"] for s in rules["states"]] == states, "brainRules states differ")
        for layer in rules["layers"]:
            self._expect(f"Weight_{layer['name']}" in anim["variables"], f"no weight variable for {layer['name']}")

    def run(self, input_path):
        tree = self.docs["StateTree"]
        rules = tree["brainRules"]
        values = glue_model.Values(rules["parameters"])
        for p in rules["parameters"]:
            init = p["initial"]
            values.set(p["name"], init[0] if len(init) == 1 else init)
        glue = glue_model.Glue(rules, values)
        action_of = {a["label"]: a["name"] for a in rules["actions"]}
        param_of = {p["label"]: p["name"] for p in rules["parameters"]}
        dt = f32(1.0 / tree["tickRate"])
        inp = json.loads(pathlib.Path(input_path).read_text(encoding="utf-8"))
        trace = {"trace": 1, "producer": "model of Unreal's StateTree (not Unreal)", "ticks": []}
        for t in range(1, inp["ticks"] + 1):
            glue.begin_tick()
            for step in inp["steps"]:
                if step["from"] <= t <= step["to"]:
                    for label, v in step.get("channels", {}).items():
                        glue.push(action_of[label], v)
                    for label, v in step.get("slots", {}).items():
                        values.set(param_of[label], v)
            glue.sample_channels()
            if glue.state is not None and glue.state >= 0:
                for tr in tree["states"][glue.state]["transitions"]:
                    gate = tr["minDuration"]
                    if glue.ticks_in(gate["state"]) < gate["minTicks"]:
                        continue
                    if glue.xf is not None and not glue.xf[4]:
                        continue
                    if evaluate(tr["condition"], values.values):
                        glue.state_changed(tr["to"], tr)
                        break
            layers, events, velocity = glue.outputs(dt)
            trace["ticks"].append({"t": t, "state": rules["states"][glue.state]["label"],
                                   "layers": layers, "events": events,
                                   "velocity": velocity or [0.0, 0.0, 0.0]})
        return trace
