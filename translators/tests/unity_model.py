"""Validated against a model of Unity's Animator, not in Unity.

UnityModel reads a Unity translation (the .controller, the .glue.json, the
.inputactions and the .meta files), checks it structurally, and runs a
recorded input through a model of what Unity does with it:

- the .controller is Unity's YAML dialect: a "%YAML 1.1" header, a
  "%TAG !u! tag:unity3d.com,2011:" directive, and one document per object
  headed "--- !u!<classID> &<fileID>". Each document body is parsed with a
  YAML parser (PyYAML); every {fileID: N} reference must resolve to a
  document of the file, and to an object of the right class;
- the Animator, as Unity documents it: parameters with defaults; per update,
  a transition in progress advances by the fixed step and completes when its
  fixed duration has run; with no transition in progress the current state's
  transitions are evaluated in list order, and the first whose conditions all
  hold (conditions of one transition are ANDed) is taken; during a transition
  only an interruption source of Destination lets the destination state's
  transitions interrupt it; a transition with no exit time and no condition
  is never taken; one transition per update;
- the glue behaviour, as its data says (glue_model.py): channel defaults and
  ranges, the usdbrain_ticks_* and usdbrain_cond_* parameters before the
  Animator's update, and layer weights, events and capsule velocity after it.
"""
import json
import pathlib
import re

import yaml

import glue_model
from glue_model import f32

CLASS_NAMES = {91: "AnimatorController", 1107: "AnimatorStateMachine",
               1102: "AnimatorState", 1101: "AnimatorStateTransition",
               1109: "AnimatorTransition"}
FLOAT, INT, BOOL, TRIGGER = 1, 3, 4, 9
IF, IFNOT, GREATER, LESS, EQUALS, NOTEQUAL = 1, 2, 3, 4, 6, 7
HEADER = re.compile(r"^--- !u!(\d+) &(-?\d+)$")


def parse_unity_yaml(text):
    """{fileID: (classID, typeName, body)}; raises ValueError on a malformed file."""
    lines = text.split("\n")
    if lines[0] != "%YAML 1.1" or lines[1] != "%TAG !u! tag:unity3d.com,2011:":
        raise ValueError("missing the %YAML 1.1 and %TAG !u! header")
    docs = {}
    current, body = None, []

    def flush():
        if current is None:
            return
        parsed = yaml.safe_load("\n".join(body))
        if not isinstance(parsed, dict) or len(parsed) != 1:
            raise ValueError(f"document &{current[1]} is not one typed mapping")
        type_name, content = next(iter(parsed.items()))
        if CLASS_NAMES.get(current[0]) != type_name:
            raise ValueError(f"document &{current[1]}: class {current[0]} is not {type_name}")
        if current[1] in docs:
            raise ValueError(f"fileID {current[1]} is used twice")
        docs[current[1]] = (current[0], type_name, content)

    for line in lines[2:]:
        match = HEADER.match(line)
        if match:
            flush()
            current, body = (int(match.group(1)), int(match.group(2))), []
        elif line.startswith("---"):
            raise ValueError(f"bad document header: {line}")
        else:
            body.append(line)
    flush()
    return docs


def references(node):
    if isinstance(node, dict):
        if set(node) == {"fileID"}:
            yield node["fileID"]
        for value in node.values():
            yield from references(value)
    elif isinstance(node, list):
        for value in node:
            yield from references(value)


class UnityModel:
    def __init__(self, out_dir):
        self.errors = []
        out = pathlib.Path(out_dir)
        controllers = sorted(out.rglob("*.controller"))
        glues = sorted(out.rglob("*.glue.json"))
        if len(controllers) != 1 or len(glues) != 1:
            self.errors.append(f"want one .controller and one .glue.json, got "
                               f"{len(controllers)} and {len(glues)}")
            return
        self.glue = json.loads(glues[0].read_text(encoding="utf-8"))
        try:
            self.docs = parse_unity_yaml(controllers[0].read_text(encoding="utf-8"))
        except (ValueError, yaml.YAMLError) as error:
            self.errors.append(f"{controllers[0].name}: {error}")
            return
        self._check_controller()
        self._check_metas(out)
        for actions in sorted(out.rglob("*.inputactions")):
            self._check_actions(actions)

    def _expect(self, ok, what):
        if not ok:
            self.errors.append(what)

    def _check_controller(self):
        docs = self.docs
        for file_id, (_, type_name, content) in docs.items():
            for ref in references(content):
                self._expect(ref == 0 or ref in docs,
                             f"{type_name} &{file_id} names fileID {ref}, which no document has")
        controller = docs.get(9100000)
        self._expect(controller is not None and controller[0] == 91,
                     "no AnimatorController at fileID 9100000")
        if controller is None:
            return
        c = controller[2]
        self.params = {}
        for p in c["m_AnimatorParameters"] or []:
            self._expect(p["m_Name"] not in self.params, f"parameter {p['m_Name']} twice")
            self._expect(p["m_Type"] in (FLOAT, INT, BOOL, TRIGGER), f"parameter {p['m_Name']} type")
            self.params[p["m_Name"]] = p
        self.layers = []
        for layer in c["m_AnimatorLayers"]:
            machine = docs.get(layer["m_StateMachine"]["fileID"])
            self._expect(machine is not None and machine[0] == 1107,
                         f"layer {layer['m_Name']} has no state machine")
            if machine is None:
                continue
            states = [child["m_State"]["fileID"] for child in machine[2]["m_ChildStates"]]
            for s in states:
                self._expect(s in docs and docs[s][0] == 1102, f"child state {s} is not an AnimatorState")
            self._expect(machine[2]["m_DefaultState"]["fileID"] in states,
                         f"layer {layer['m_Name']}: default state is not a child state")
            for s in states:
                for ref in docs[s][2]["m_Transitions"] or []:
                    t = docs.get(ref["fileID"])
                    self._expect(t is not None and t[0] == 1101, f"transition {ref} is missing")
                    if t is None:
                        continue
                    self._expect(t[2]["m_DstState"]["fileID"] in states,
                                 f"transition {ref['fileID']} leaves its layer")
                    # What the model runs: fixed (seconds) durations and no
                    # exit time. A normalized duration or an exit time
                    # depends on clip lengths the model does not have, so
                    # it refuses them instead of running them wrongly.
                    self._expect(t[2].get("m_HasFixedDuration", 1) == 1,
                                 f"transition {t[2].get('m_Name')}: normalized duration")
                    self._expect(t[2].get("m_HasExitTime", 0) == 0,
                                 f"transition {t[2].get('m_Name')}: exit time")
                    for cond in t[2]["m_Conditions"] or []:
                        p = self.params.get(cond["m_ConditionEvent"])
                        self._expect(p is not None, f"condition on unknown parameter {cond['m_ConditionEvent']}")
                        if p is None:
                            continue
                        mode = cond["m_ConditionMode"]
                        if mode in (IF, IFNOT):
                            self._expect(p["m_Type"] in (BOOL, TRIGGER), f"If on non-bool {p['m_Name']}")
                        elif mode in (GREATER, LESS):
                            self._expect(p["m_Type"] in (FLOAT, INT), f"Greater/Less on {p['m_Name']}")
                        else:
                            self._expect(p["m_Type"] == INT and mode in (EQUALS, NOTEQUAL),
                                         f"mode {mode} on {p['m_Name']}")
            self.layers.append((layer, machine[2], states))
        self._expect(len(self.layers) == 1 + len(self.glue["layers"]),
                     "one Animator layer per LayerDrive, after the base layer")

    def _check_metas(self, out):
        guids = {}
        for meta in sorted(out.rglob("*.meta")):
            text = meta.read_text(encoding="utf-8")
            match = re.search(r"^guid: ([0-9a-f]{32})$", text, re.M)
            self._expect(text.startswith("fileFormatVersion: 2\n") and match,
                         f"{meta.name}: not a version 2 .meta with a 32-digit guid")
            self._expect((meta.parent / meta.name[:-5]).is_file(), f"{meta.name} has no asset")
            if match:
                self._expect(match.group(1) not in guids, f"{meta.name}: guid of {guids.get(match.group(1))}")
                guids[match.group(1)] = meta.name
            self._expect(yaml.safe_load(text) is not None, f"{meta.name} is not YAML")

    def _check_actions(self, path):
        asset = json.loads(path.read_text(encoding="utf-8"))
        ids = set()
        for m in asset["maps"]:
            names = {a["name"] for a in m["actions"]}
            for item in m["actions"] + m["bindings"] + [m]:
                self._expect(re.fullmatch(r"[0-9a-f]{32}", item["id"]) is not None, f"id {item['id']}")
                self._expect(item["id"] not in ids, f"id {item['id']} twice")
                ids.add(item["id"])
            for b in m["bindings"]:
                self._expect(b["action"] in names, f"binding of unknown action {b['action']}")
                self._expect(b["path"].startswith("<") or b["isComposite"], f"binding path {b['path']}")

    # --- the run ------------------------------------------------------------

    def _condition(self, cond, animator):
        value = animator[cond["m_ConditionEvent"]]
        mode, threshold = cond["m_ConditionMode"], f32(cond["m_EventTreshold"])
        if mode == IF:
            return bool(value)
        if mode == IFNOT:
            return not value
        if mode == GREATER:
            return value > threshold
        if mode == LESS:
            return value < threshold
        if mode == EQUALS:
            return value == threshold
        return value != threshold

    def run(self, input_path):
        g = self.glue
        docs = self.docs
        _, machine, states = self.layers[0]
        names = [docs[s][2]["m_Name"] for s in states]
        state_index = {g["states"][i]["name"]: i for i in range(len(g["states"]))}
        transitions_of = {s: [docs[r["fileID"]][2] for r in docs[s][2]["m_Transitions"] or []]
                          for s in states}
        # Unity checks Any State transitions before the current state's
        # (fromAny is expanded per state today, so this list is empty, but
        # a translator that wrote them would be run as Unity runs them).
        any_state = [docs[r["fileID"]][2] for r in machine.get("m_AnyStateTransitions") or []]
        by_name = {t["name"]: t for t in g["transitions"]}
        animator = {}
        for p in self.params.values():
            animator[p["m_Name"]] = {FLOAT: f32(p["m_DefaultFloat"]), INT: int(p["m_DefaultInt"]),
                                     BOOL: bool(p["m_DefaultBool"]), TRIGGER: False}[p["m_Type"]]
        values = glue_model.Values(g["parameters"])
        for p in g["parameters"]:
            comps = p["animatorParameters"]
            values.set(p["name"], animator[comps[0]] if len(comps) == 1
                       else [animator[c] for c in comps])
        glue = glue_model.Glue(g, values)
        action_of = {a["label"]: a["name"] for a in g["actions"]}
        param_of = {p["label"]: p["name"] for p in g["parameters"]}
        comps_of = {p["name"]: p["animatorParameters"] for p in g["parameters"]}
        current = machine["m_DefaultState"]["fileID"]
        transition = None  # [destination, elapsed, duration, interruption source, name]
        dt = f32(1.0 / g["tickRate"])
        inp = json.loads(pathlib.Path(input_path).read_text(encoding="utf-8"))
        trace = {"trace": 1, "producer": "model of Unity's Animator (not Unity)", "ticks": []}

        def write(name):
            value = values.get(name)
            comps = comps_of[name]
            if isinstance(value, list):
                for c, v in zip(comps, value):
                    animator[c] = v
            else:
                animator[comps[0]] = value

        for t in range(1, inp["ticks"] + 1):
            # FixedUpdate: channels, fed parameters, tick counts, conditions.
            glue.begin_tick()
            for step in inp["steps"]:
                if step["from"] <= t <= step["to"]:
                    for label, v in step.get("channels", {}).items():
                        glue.push(action_of[label], v)
                    for label, v in step.get("slots", {}).items():
                        values.set(param_of[label], v)
                        write(param_of[label])
            glue.sample_channels()
            for a in g["actions"]:
                write(a["parameter"])
            for gate in g["stateTicks"]:
                animator[gate["parameter"]] = glue.ticks_in(gate["state"])
            for c in g["conditions"]:
                animator[c["parameter"]] = glue_model.compare(
                    values.get(c["a"], 0.0), c["op"], values.get(c["b"], 0.0))
            # The Animator's update.
            if transition is not None:
                transition[1] += 1
                if transition[1] >= transition[2]:
                    current, transition = transition[0], None
            if transition is None:
                candidates = any_state + transitions_of[current]
            elif transition[3] == 2:
                candidates = any_state + transitions_of[transition[0]]
            else:
                candidates = list(any_state)
            taken = None
            for tr in candidates:
                if tr["m_Mute"] or not tr["m_Conditions"] and not tr["m_HasExitTime"]:
                    continue
                source = transition[0] if transition is not None else current
                if tr in any_state and not tr.get("m_CanTransitionToSelf", 1) and \
                        tr["m_DstState"]["fileID"] == source:
                    continue
                if all(self._condition(c, animator) for c in tr["m_Conditions"]):
                    taken = tr
                    break
            if taken is not None:
                ticks = round(taken["m_TransitionDuration"] * g["tickRate"])
                destination = taken["m_DstState"]["fileID"]
                if ticks == 0:
                    current, transition = destination, None
                else:
                    if transition is not None:
                        current = transition[0]
                    transition = [destination, 0, ticks, taken["m_InterruptionSource"],
                                  taken["m_Name"]]
            # After the update: what the Animator is in, then the outputs.
            active = transition[0] if transition is not None else current
            now = state_index[names[states.index(active)]]
            if now != glue.state:
                via = by_name.get(transition[4]) if transition is not None and taken is not None else None
                glue.state_changed(now, via)
            layers, events, velocity = glue.outputs(dt)
            if velocity is None:
                velocity = [0.0, 0.0, 0.0]
            trace["ticks"].append({"t": t, "state": g["states"][glue.state]["label"],
                                   "layers": layers, "events": events,
                                   "velocity": velocity})
        return trace
