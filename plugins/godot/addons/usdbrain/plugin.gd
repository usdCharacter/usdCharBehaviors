@tool
extends EditorPlugin
## Adds the usdBrain importers, which the GDExtension registers at the
## editor level (BrainExecImporter for .brainexec, RigExecImporter for
## .rigexec).

var _importers: Array[EditorImportPlugin] = []


func _enter_tree() -> void:
	for type_name in ["BrainExecImporter", "RigExecImporter"]:
		if not ClassDB.class_exists(type_name):
			push_warning("usdBrain: %s is missing; was the extension built without the editor part?" % type_name)
			continue
		var importer: EditorImportPlugin = ClassDB.instantiate(type_name)
		_importers.append(importer)
		add_import_plugin(importer)


func _exit_tree() -> void:
	for importer in _importers:
		remove_import_plugin(importer)
	_importers.clear()
