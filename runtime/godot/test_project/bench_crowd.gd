# GAME-061: benchmark scene. 50 VectoCharacter nodes of one character are updated once per
# frame; the scene prints the time the 50 node updates take (VectoCharacter.set_time: the
# runtime's pose plus the mesh buffer upload to the RenderingServer), median and spread over
# the measured frames, for a cutout, a Live Mesh and a Corrections character. A last phase
# holds every node on one time, which costs no pose output and no upload (the runtime's
# sleep check, Instance::last_pose_changed).
#
# Run it after check_godot.py has generated characters/ and imported the project:
#
#   godot --headless --path runtime/godot/test_project res://bench_crowd.tscn
#
# The time includes GDScript's 50 calls. Headless Godot has no renderer, so draw calls are
# not observed here: each node draws one canvas item per atlas page and blend-mode run of
# its quads plus one per mesh attachment.
extends Node2D

const COUNT := 50
const WARM_UP := 30
const MEASURED := 300
const HELD := 120

# Character, action, one-shot length in seconds (the time sweeps back and forth over it),
# deformation (0 Automatic, 2 Corrections).
const CASES := [
	["hero", "walk", 0.8, 0],
	["live_arm", "poses", 0.2, 0],
	["corrected_arm", "sweep", 0.4, 0],
	["both_arm", "sweep", 0.4, 2],
]

var _case := -1
var _frame := 0
var _nodes: Array = []
var _times: Array = []
var _held: Array = []


func _ready() -> void:
	_next_case()


func _next_case() -> void:
	for node in _nodes:
		node.queue_free()
	_nodes.clear()
	_times.clear()
	_held.clear()
	_frame = 0
	_case += 1
	if _case >= CASES.size():
		print("bench_crowd: done")
		get_tree().quit(0)
		return
	var entry: Array = CASES[_case]
	var data = load("res://characters/%s.vchar" % entry[0])
	if data == null or not data.is_valid():
		printerr("bench_crowd: characters/%s.vchar did not load" % entry[0])
		get_tree().quit(1)
		return
	for index in COUNT:
		var node = ClassDB.instantiate("VectoCharacter")
		node.character = data
		node.deformation = entry[3]
		node.position = Vector2((index % 10) * 160, (index / 10) * 160)
		add_child(node)
		node.set_action(entry[1])
		_nodes.append(node)


func _sweep(seconds: float, length: float) -> float:
	var phase := fposmod(seconds, 2.0 * length)
	return phase if phase <= length else 2.0 * length - phase


func _process(_delta: float) -> void:
	if _case >= CASES.size() or _nodes.is_empty():
		return
	var entry: Array = CASES[_case]
	var held := _frame >= WARM_UP + MEASURED
	var started := Time.get_ticks_usec()
	for index in COUNT:
		var seconds := 0.1 if held else _frame / 60.0 + index * 0.137
		_nodes[index].set_time(_sweep(seconds, entry[2]))
	var spent := Time.get_ticks_usec() - started
	if held:
		_held.append(spent)
	elif _frame >= WARM_UP:
		_times.append(spent)
	_frame += 1
	if _frame >= WARM_UP + MEASURED + HELD:
		_report(entry)
		_next_case()


func _report(entry: Array) -> void:
	_times.sort()
	_held.sort()
	var median: float = _times[_times.size() / 2]
	print("bench_crowd %s (%s): %d characters, median %d us per frame (%.1f us each), p10 %d, p90 %d; held on one time: median %d us" % [
		entry[0], entry[1], COUNT, median, median / COUNT, _times[_times.size() / 10],
		_times[_times.size() * 9 / 10], _held[_held.size() / 2]])
