# GAME-052: headless check of the extension's class documentation (runtime/godot/doc_classes).
#
#   godot --headless --path runtime/godot/test_project --script res://check_docs.gd
#
# Every method, property, signal and constant VectoCharacter and VectoCharacterData register
# with ClassDB must have a non-empty description in the class's XML, and the XML must name
# nothing the class lacks. The editor's help shows these pages (they are compiled into
# debug and editor builds of the extension). Exits 0 when every check passes.
extends SceneTree

const CLASSES := ["VectoCharacter", "VectoCharacterData", "VectoBoneFollower"]  # GAME-034: VectoBoneFollower
const DOCS := "res://addons/vecto_character/doc_classes/"

var _failures := 0


func _initialize() -> void:
	var documented := 0
	for name in CLASSES:
		documented += _check_class(name)
	if _failures == 0:
		print("VectoCharacter documentation check passed: %d entries of %s are documented." % [documented, ", ".join(CLASSES)])
	quit(0 if _failures == 0 else 1)


func _check_class(name: String) -> int:
	var docs := _read(DOCS + name + ".xml")
	if docs.is_empty():
		_fail(name + ".xml is missing or has no entries")
		return 0
	if docs.get("brief", "").strip_edges().is_empty():
		_fail(name + " has no brief description")
	var accessors := {}
	var wanted := {}
	for property in ClassDB.class_get_property_list(name, true):
		var usage: int = property["usage"]
		if usage & (PROPERTY_USAGE_GROUP | PROPERTY_USAGE_SUBGROUP | PROPERTY_USAGE_CATEGORY):
			continue
		var setter := ClassDB.class_get_property_setter(name, property["name"])
		var getter := ClassDB.class_get_property_getter(name, property["name"])
		if setter.is_empty() and getter.is_empty():
			continue  # dynamic properties (_get_property_list) are documented in the description
		accessors[setter] = true
		accessors[getter] = true
		wanted["member " + property["name"]] = true
	for method in ClassDB.class_get_method_list(name, true):
		var method_name: String = method["name"]
		if method_name.begins_with("_") or accessors.has(method_name):
			continue
		wanted["method " + method_name] = true
	for signal_info in ClassDB.class_get_signal_list(name, true):
		wanted["signal " + signal_info["name"]] = true
	for constant in ClassDB.class_get_integer_constant_list(name, true):
		wanted["constant " + constant] = true
	for key in wanted:
		if not docs.has(key):
			_fail("%s: %s is not documented" % [name, key])
		elif String(docs[key]).strip_edges().is_empty():
			_fail("%s: %s has an empty description" % [name, key])
	for key in docs:
		if key != "brief" and key != "description" and not wanted.has(key):
			_fail("%s: the XML documents %s, which the class does not register" % [name, key])
	return wanted.size()


# Entries of a class XML as {"kind name": description text}, plus "brief" and "description".
func _read(path: String) -> Dictionary:
	var parser := XMLParser.new()
	if parser.open(path) != OK:
		return {}
	var entries := {}
	var current := ""
	var target := ""
	while parser.read() == OK:
		var type := parser.get_node_type()
		if type == XMLParser.NODE_ELEMENT:
			var element := parser.get_node_name()
			match element:
				"method", "signal":
					current = element + " " + parser.get_named_attribute_value_safe("name")
					entries[current] = ""
				"member", "constant":
					current = element + " " + parser.get_named_attribute_value_safe("name")
					entries[current] = ""
					target = current
				"description":
					target = current if not current.is_empty() else "description"
					if current.is_empty():
						entries["description"] = ""
				"brief_description":
					target = "brief"
					entries["brief"] = ""
		elif type == XMLParser.NODE_ELEMENT_END:
			var element := parser.get_node_name()
			if element in ["method", "signal", "member", "constant"]:
				current = ""
			target = ""
		elif type == XMLParser.NODE_TEXT and not target.is_empty():
			entries[target] += parser.get_node_data()
	return entries


func _fail(message: String) -> void:
	_failures += 1
	printerr("FAILED: " + message)
