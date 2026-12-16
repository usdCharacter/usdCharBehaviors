"""The brain-rule half of a translated brain, as a model: what the Unity
glue behaviour and the Unreal import description say happens after the
engine's state machine has stepped. Layer weights (fade and cross-fade),
events (edges and windows), capsule velocity, channel sampling. Both
models (unity_model.py, unreal_model.py) drive it from the data the
translators wrote; it does not read the brain or brainRuntime.

The rules are the ones the generated glue implements, written down from
docs/tick.md a second time, in Python: a model, not the engines.
"""
import math
import struct


def f32(x):
    """x rounded to the nearest float32, as C# float and Unreal float keep it."""
    return struct.unpack("<f", struct.pack("<f", float(x)))[0]


def curve(kind, t):
    if kind == 0:
        return t
    if kind == 1:
        return f32(f32(t * t) * f32(3.0 - f32(2.0 * t)))
    if kind == 2:
        return f32(t * t)
    if kind == 3:
        u = f32(1.0 - t)
        return f32(1.0 - f32(u * u))
    return t


def compare(a, op, b):
    return {"<": a < b, "<=": a <= b, ">": a > b, ">=": a >= b,
            "==": a == b, "!=": a != b}[op]


class Values:
    """Parameter values by name, in the brain's types."""

    def __init__(self, parameters):
        self.types = {p["name"]: p["type"] for p in parameters}
        self.values = {}

    def set(self, name, value):
        kind = self.types.get(name)
        if kind in ("bool", "event"):
            value = bool(value)
        elif kind == "int":
            value = int(value)
        elif kind == "float":
            value = f32(value)
        elif kind in ("float2", "float3", "quatf"):
            value = [f32(v) for v in value]
        self.values[name] = value

    def get(self, name, default=None):
        return self.values.get(name, default)


class Glue:
    """Channel sampling and the outputs. \\p data uses the camelCase keys the
    Unity glue data and the Unreal description share."""

    def __init__(self, data, values):
        self.d = data
        self.values = values
        self.tick = 0
        self.state = data.get("initial", -1)
        self.entered = {}
        if self.state is not None and self.state >= 0:
            for label in data["states"][self.state]["chain"]:
                self.entered[label] = 1
        self.exit_pulse = set()
        self.xf = None  # (from, elapsed, ticks, curve, interruptible)
        self.layer = [[0.0, 0, False] for _ in data.get("layers", [])]
        self.event = [[False, False, 0] for _ in data.get("events", [])]
        self.velocity = [[0.0, 0.0, 0.0] for _ in data.get("locomotion", [])]
        self.pending = {}

    def push(self, action_name, value):
        self.pending[action_name] = value

    def sample_channels(self):
        for a in self.d.get("actions", []):
            v = self.pending.get(a["name"])
            if v is None:
                v = a["default"]
                if a["type"] in ("bool", "event"):
                    v = bool(v[0])
                elif a["type"] == "float":
                    v = v[0]
            if a["type"] == "float":
                v = f32(v)
            elif a["type"] in ("float2", "float3"):
                v = [f32(x) for x in v]
            if a.get("hasRange"):
                lo, hi = f32(a["rangeMin"]), f32(a["rangeMax"])
                if isinstance(v, list):
                    v = [min(max(x, lo), hi) for x in v]
                elif isinstance(v, float):
                    v = min(max(v, lo), hi)
            self.values.set(a["parameter"], v)
        self.pending = {}

    def begin_tick(self):
        self.tick += 1
        self.exit_pulse = set()
        if self.xf is not None:
            self.xf[1] += 1
            if self.xf[1] >= self.xf[2]:
                self.xf = None

    def state_changed(self, new, transition):
        """The engine's state machine is now in \\p new, by \\p transition (a
        dict with blendTicks, curve, interruptible) or None."""
        old_chain = self.d["states"][self.state]["chain"]
        new_chain = self.d["states"][new]["chain"]
        if new == self.state:
            # A self transition exits the state and enters it again.
            old_chain = []
            for label in new_chain:
                self.exit_pulse.add(label)
        for label in old_chain:
            if label not in new_chain:
                self.exit_pulse.add(label)
                self.entered.pop(label, None)
        for label in new_chain:
            if label not in old_chain:
                self.entered[label] = self.tick
        if transition is not None and transition["blendTicks"] > 0:
            self.xf = [self.state, 0, transition["blendTicks"], transition["curve"],
                       transition["interruptible"]]
        else:
            self.xf = None
        self.state = new

    def ticks_in(self, label):
        return self.tick - self.entered[label] if label in self.entered else 0

    def activation(self, h):
        if h["always"]:
            return 1.0
        if any(label in self.exit_pulse for label in h["onExit"]):
            return 1.0
        if self.state is None or self.state < 0:
            return 0.0
        chain = self.d["states"][self.state]["chain"]
        if self.xf is None:
            return 1.0 if any(label in chain for label in h["hold"]) else 0.0
        old = self.d["states"][self.xf[0]]["chain"]
        in_new = in_old = False
        for label in h["hold"]:
            a, b = label in chain, label in old
            if a and b:
                return 1.0
            in_new |= a
            in_old |= b
        if in_new and in_old:
            return 1.0
        c = curve(self.xf[3], f32(f32(self.xf[1]) / f32(self.xf[2])))
        best = 0.0
        if in_old:
            best = max(best, f32(1.0 - c))
        if in_new:
            best = max(best, c)
        return best

    def holds(self, literal):
        op = literal["op"]
        if op == "always":
            return True
        if op == "never":
            return False
        if op in ("true", "false"):
            return bool(self.values.get(literal["param"], False)) == (op == "true")
        other = self.values.get(literal["other"], 0.0) if literal.get("other") else f32(literal["value"])
        return compare(self.values.get(literal["param"], 0.0), op, other)

    def outputs(self, dt):
        """Locomotion, layers, events. Returns (layer weights by label,
        events as [label, phase], the first capsule's velocity)."""
        moved = None
        for i, m in enumerate(self.d.get("locomotion", [])):
            if not self.activation(m["holders"]) > 0:
                self.velocity[i] = [0.0, 0.0, 0.0]
                continue
            move = self.values.get(m["move"]) if m["move"] else None
            vmax = f32(m["maxSpeed"])
            if move is None:
                want = [0.0, 0.0, 0.0]
            elif len(move) == 2:
                want = [f32(move[0] * vmax), 0.0, f32(move[1] * vmax)]
            else:
                want = [f32(x * vmax) for x in move]
            speed = f32(math.sqrt(f32(f32(f32(want[0] * want[0]) + f32(want[1] * want[1]))
                                      + f32(want[2] * want[2]))))
            if speed > vmax:
                s = f32(vmax / speed)
                want = [f32(x * s) for x in want]
            vel = self.velocity[i]
            dv = [f32(w - v) for w, v in zip(want, vel)]
            dist = f32(math.sqrt(f32(f32(f32(dv[0] * dv[0]) + f32(dv[1] * dv[1]))
                                     + f32(dv[2] * dv[2]))))
            step = f32(f32(m["maxAccel"]) * f32(dt))
            if dist > step:
                s = f32(step / dist)
                vel = [f32(v + f32(d * s)) for v, d in zip(vel, dv)]
            else:
                vel = list(want)
            self.velocity[i] = vel
            if m["mode"] == "capsule" and moved is None:
                moved = list(vel)
        layers = {}
        for i, l in enumerate(self.d.get("layers", [])):
            state = self.layer[i]
            act = self.activation(l["holders"])
            fade = l["fadeTicks"]
            if act > 0:
                v = f32(l["value"]) if not l["source"] else self.values.get(l["source"], 0.0)
                v = min(max(v, f32(l["rangeMin"])), f32(l["rangeMax"]))
                state[0] = f32(v * act)
                if state[1] < fade:
                    state[1] += 1
                state[2] = True
            elif state[1] > 0:
                state[1] -= 1
            if state[2] and not act > 0 and state[1] == 0:
                state[2] = False
                state[0] = 0.0
            if not state[2]:
                weight = 0.0
            elif state[1] >= fade:
                weight = state[0]
            else:
                weight = f32(state[0] * f32(f32(state[1]) / f32(fade)))
            layers[l["label"]] = weight
        events = []
        for i, e in enumerate(self.d.get("events", [])):
            prev, is_open, last = self.event[i]
            window = e["windowTicks"]
            if is_open and self.tick - last >= window:
                is_open = False
                events.append([e["label"], "close"])
            if not self.activation(e["holders"]) > 0:
                self.event[i] = [False, is_open, last]
                continue
            trigger = any(all(self.holds(l) for l in term["literals"]) for term in e["terms"])
            edge = e["edge"]
            fire = (trigger and not prev) if edge == "rising" else \
                (not trigger and prev) if edge == "falling" else trigger
            prev = trigger
            if fire and not is_open:
                last = self.tick
                is_open = window > 0
                events.append([e["label"], "open" if is_open else "fire"])
            self.event[i] = [prev, is_open, last]
        return layers, events, moved
