"""usdBrain importer for the Unreal Editor, written by brainxlate (the Unreal
translator). NEVER RUN by brainxlate's tests: no Unreal Editor was
available. It is written from the documented `unreal` Python API.

Run it in the editor's Python console (Output Log, Python):

    py "<path>/import_usdbrain.py" "<path>/<Brain>_import.json"

It reads the import index and the descriptions beside it and, re-export
aware, creates or updates:

- the InputAction and InputMappingContext assets, in full;
- the BlackboardData asset and its keys, in full;
- the StateTree asset, as an empty asset: its states, transitions and
  conditions are logged for building by hand in the StateTree editor (the
  editor's state-tree editing API is not exposed to Python);
- the Animation Blueprint, when the description names a skeleton, as an
  empty asset: its state machine, cross-fades and layered blends are logged
  for building by hand (anim graphs are not editable from Python).

Each asset carries the metadata tag usdbrain.id with the brain:id it came
from. A later import finds the asset by that tag in the target folder and
updates it in place (renaming it when the brain renamed the element)
instead of making a duplicate.
"""
import json
import os
import sys

import unreal

ID_TAG = "usdbrain.id"


def log(message):
    unreal.log("usdBrain: " + message)


def warn(message):
    unreal.log_warning("usdBrain: " + message)


def assets_by_id(folder):
    """{brain:id: asset path} for the assets under \\p folder that carry the tag."""
    found = {}
    if not unreal.EditorAssetLibrary.does_directory_exist(folder):
        return found
    for path in unreal.EditorAssetLibrary.list_assets(folder, recursive=True):
        asset = unreal.EditorAssetLibrary.load_asset(path)
        if asset is None:
            continue
        tag = unreal.EditorAssetLibrary.get_metadata_tag(asset, ID_TAG)
        if tag:
            found[tag] = path.split(".")[0]
    return found


def create_or_update(folder, name, asset_class, factory, brain_id, existing):
    """The asset of \\p brain_id: the existing one (renamed to \\p name when
    it is not) or a new one."""
    tools = unreal.AssetToolsHelpers.get_asset_tools()
    target = folder + "/" + name
    if brain_id in existing:
        path = existing[brain_id]
        if path != target:
            unreal.EditorAssetLibrary.rename_asset(path, target)
            log("renamed %s to %s (id %s)" % (path, target, brain_id))
        asset = unreal.EditorAssetLibrary.load_asset(target)
    else:
        asset = tools.create_asset(name, folder, asset_class, factory)
        log("created %s" % target)
    if asset is not None:
        unreal.EditorAssetLibrary.set_metadata_tag(asset, ID_TAG, brain_id)
    return asset


VALUE_TYPES = {
    "Boolean": "BOOLEAN",
    "Axis1D": "AXIS1D",
    "Axis2D": "AXIS2D",
    "Axis3D": "AXIS3D",
}


def import_input(desc, folder, existing):
    actions = {}
    for a in desc["actions"]:
        action = create_or_update(folder, a["name"], unreal.InputAction, None, a["id"], existing)
        if action is None:
            warn("could not create %s" % a["name"])
            continue
        action.set_editor_property(
            "value_type", getattr(unreal.InputActionValueType, VALUE_TYPES[a["valueType"]]))
        unreal.EditorAssetLibrary.save_loaded_asset(action)
        actions[a["name"]] = action
    for c in desc["mappingContexts"]:
        context = create_or_update(folder, c["name"], unreal.InputMappingContext, None,
                                   c["id"], existing)
        if context is None:
            warn("could not create %s" % c["name"])
            continue
        context.unmap_all()
        for m in c["mappings"]:
            action = actions.get(m["action"])
            if action is None:
                continue
            mapping = context.map_key(action, unreal.Key(key_name=m["key"]))
            modifiers = []
            for mod in m["modifiers"]:
                cls = getattr(unreal, "InputModifier" + mod["class"], None)
                if cls is None:
                    warn("no modifier class InputModifier%s" % mod["class"])
                    continue
                modifier = unreal.new_object(cls, outer=context)
                if "LowerThreshold" in mod:
                    modifier.set_editor_property("lower_threshold", mod["LowerThreshold"])
                modifiers.append(modifier)
            triggers = []
            for trig in m["triggers"]:
                cls = getattr(unreal, "InputTrigger" + trig["class"], None)
                if cls is None:
                    warn("no trigger class InputTrigger%s" % trig["class"])
                    continue
                trigger = unreal.new_object(cls, outer=context)
                if "HoldTimeThreshold" in trig:
                    trigger.set_editor_property("hold_time_threshold", trig["HoldTimeThreshold"])
                if "TapReleaseTimeThreshold" in trig:
                    trigger.set_editor_property("tap_release_time_threshold",
                                                trig["TapReleaseTimeThreshold"])
                triggers.append(trigger)
            # map_key returns a copy in some engine versions: write the
            # modifiers and triggers through the context's mapping array.
            mappings = context.get_editor_property("mappings")
            mappings[-1].set_editor_property("modifiers", modifiers)
            mappings[-1].set_editor_property("triggers", triggers)
            context.set_editor_property("mappings", mappings)
        unreal.EditorAssetLibrary.save_loaded_asset(context)
        log("mapping context %s: priority %d when added to the Enhanced Input "
            "subsystem%s" % (c["name"], c["priority"],
                             ", follows " + c["activeWhen"] if c["activeWhen"] else ""))


KEY_TYPES = {
    "Bool": "BlackboardKeyType_Bool",
    "Int": "BlackboardKeyType_Int",
    "Float": "BlackboardKeyType_Float",
    "Vector": "BlackboardKeyType_Vector",
    "Rotator": "BlackboardKeyType_Rotator",
}


def import_blackboard(desc, folder, name, existing):
    board = create_or_update(folder, name, unreal.BlackboardData, None,
                             desc["brainId"] + "#blackboard", existing)
    if board is None:
        warn("could not create %s" % name)
        return
    entries = []
    for key in desc["keys"]:
        entry = unreal.BlackboardEntry()
        entry.set_editor_property("entry_name", key["name"])
        entry.set_editor_property("key_type", unreal.new_object(
            getattr(unreal, KEY_TYPES[key["keyType"]]), outer=board))
        entry.set_editor_property("entry_description",
                                  "usdBrain %s (%s, written by %s)" % (
                                      key["label"], key["brainType"], key["writtenBy"]))
        entries.append(entry)
    board.set_editor_property("keys", entries)
    unreal.EditorAssetLibrary.save_loaded_asset(board)


def describe_condition(c):
    op = c.get("op")
    if op in ("and", "or", "xor"):
        return "(" + (" %s " % op.upper()).join(describe_condition(a) for a in c["args"]) + ")"
    if op == "not":
        return "NOT " + describe_condition(c["args"][0])
    if op == "always":
        return "true"
    if op == "never":
        return "false"
    if op is None:
        return c["param"]
    left = c.get("param", c.get("constantA"))
    return "%s %s %s" % (left, op, c.get("other", c.get("value")))


def import_state_tree(desc, folder, name, existing):
    factory = getattr(unreal, "StateTreeFactory", None)
    tree = create_or_update(folder, name, unreal.StateTree,
                            factory() if factory else None,
                            desc["brainId"] + "#stateTree", existing)
    if tree is None:
        warn("could not create the StateTree %s; build it by hand" % name)
    warn("StateTree %s: states and transitions are not editable from Python; "
         "build them in the StateTree editor (schema %s, ticking at %s Hz):"
         % (name, desc["schema"], desc["tickRate"]))
    for i, state in enumerate(desc["states"]):
        log("  state %s%s" % (state["name"], " (initial)" if i == desc["initial"] else ""))
        for t in state["transitions"]:
            gate = t["minDuration"]
            log("    on tick -> %s if %s%s%s" % (
                desc["states"][t["to"]]["name"], describe_condition(t["condition"]),
                (" and %d ticks in %s" % (gate["minTicks"], gate["state"]))
                if gate["minTicks"] else "",
                "" if t["interruptible"] else " and no blend running"))


def import_anim_blueprint(desc, folder, name, existing):
    if not desc["skeleton"]:
        warn("Animation Blueprint %s: the description names no skeleton "
             "(brain:unreal:skeleton); create it by hand" % name)
    else:
        factory = unreal.AnimBlueprintFactory()
        factory.set_editor_property("target_skeleton",
                                    unreal.EditorAssetLibrary.load_asset(desc["skeleton"]))
        create_or_update(folder, name, unreal.AnimBlueprint, factory,
                         desc["brainId"] + "#animBlueprint", existing)
    warn("Animation Blueprint %s: build the state machine %s by hand, with "
         "variables %s:" % (name, desc["stateMachine"]["name"], ", ".join(desc["variables"])))
    for t in desc["stateMachine"]["transitions"]:
        log("  %s -> %s when %s, cross-fade %s s (%s)" % (
            t["from"], t["to"], t["rule"], t["crossfadeSeconds"], t["blendOption"]))
    for layer in desc["layers"]:
        log("  %s blended by %s, weight %s" % (layer["name"], layer["node"],
                                                layer["weightVariable"]))
    for control in desc["controlRig"]:
        log("  Control Rig: %s for %s" % (control["maps"], control["rigInput"]))


def main(index_path):
    with open(index_path, "r", encoding="utf-8") as f:
        index = json.load(f)
    if index.get("usdbrainUnreal") != 1 or index.get("kind") != "Index":
        raise RuntimeError("not a usdBrain import index: " + index_path)
    folder = index["assetPath"]
    existing = assets_by_id(folder)
    base = os.path.dirname(index_path)
    for name in index["descriptions"]:
        with open(os.path.join(base, name), "r", encoding="utf-8") as f:
            desc = json.load(f)
        asset_name = desc["assetPath"].rsplit("/", 1)[-1]
        kind = desc["kind"]
        if kind == "EnhancedInput":
            import_input(desc, folder, existing)
        elif kind == "BlackboardData":
            import_blackboard(desc, folder, asset_name, existing)
        elif kind == "StateTree":
            import_state_tree(desc, folder, asset_name, existing)
        elif kind == "AnimBlueprint":
            import_anim_blueprint(desc, folder, asset_name, existing)
        else:
            warn("unknown description kind %s" % kind)
    log("imported %s into %s" % (index["brain"], folder))


if __name__ == "__main__":
    main(sys.argv[1])
