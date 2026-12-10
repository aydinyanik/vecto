# GAME-052: headless check of the level of detail: update_interval, update_rate and
# pause_when_off_screen, counted with get_debug_pose_count(), over real process frames.
#
#   godot --headless --path runtime/godot/test_project --fixed-fps 60 --script res://check_lod.gd
#
# A hero (hero.vchar, walk) plays beside a reference hero without a level of detail:
#  * update_interval 3 poses on every third frame, update_rate 20 on every third frame at 60 fps;
#    time advances every frame, and queries between poses do not pose;
#  * off screen with pause_when_off_screen it does not pose, while its time and events keep
#    pace with the reference; back on screen it poses at once and shows the reference's pose;
#  * Spring Chain hair (spring_hair.vchar) moving at a constant speed with update_interval 4
#    poses a quarter as often and, on the frames it poses, shows what the hair posed every frame
#    shows: the collected time steps at the same fixed rate. Coming back on screen restarts
#    paused hair at rest, so it shows what a new node reset at the same time shows.
# Exits 0 when every check passes.
extends SceneTree

const STEP := 1.0 / 60.0
const SPACE_CHARACTER := 1
const FAR := Vector2(1.0e6, 0.0)

var _failures := 0
var _frame := 0
var _hero
var _reference
var _hair
var _hair_reference
var _hair_paused
var _fresh_hair
var _hero_events := 0
var _reference_events := 0
var _mark := {}
var _largest_hair_gap := 0.0


func _initialize() -> void:
	_hero = _make("hero.vchar")
	_reference = _make("hero.vchar")
	_hair = _make("spring_hair.vchar")
	_hair_reference = _make("spring_hair.vchar")
	_hair_paused = _make("spring_hair.vchar")
	if _hero == null or _reference == null or _hair == null or _hair_reference == null or _hair_paused == null:
		quit(1)
		return
	_hero.event.connect(func(_name, _integer, _number, _text): _hero_events += 1)
	_reference.event.connect(func(_name, _integer, _number, _text): _reference_events += 1)
	for node in [_hero, _reference]:
		node.play("walk")
	# The two hair nodes compared show the setup pose and move at a constant speed (see
	# _track_hair); the paused one plays sway.
	_hair_paused.play("sway")
	_hair.update_interval = 4
	_hair_paused.pause_when_off_screen = true


func _make(file: String):
	var data = load("res://characters/" + file)
	if data == null or not data.is_valid():
		_fail(file + " did not load as a valid VectoCharacterData")
		return null
	var node = ClassDB.instantiate("VectoCharacter")
	node.character = data
	root.add_child(node)
	return node


# Runs before the nodes' own processing of frame `_frame`.
func _process(_delta: float) -> bool:
	_frame += 1
	match _frame:
		1:
			# The headless root viewport is 64 x 64 pixels: show the characters at a tenth of
			# their size around its centre, so that they are on screen at the origin. (Its canvas
			# exists from the first frame on.)
			root.canvas_transform = Transform2D(0.0, Vector2(0.1, 0.1), 0.0, Vector2(32, 32))
		2:
			_remember("every frame")
		12:
			_expect_poses("every frame", 10)
			_hero.update_interval = 3
			_remember("interval")
		24:
			_expect_poses("interval", 4)
			_expect_time("interval", 12)
			_hero.update_interval = 1
			_hero.update_rate = 20.0
			_remember("rate")
		36:
			_expect_poses("rate", 4)
			_hero.update_rate = 0.0
			_hero.pause_when_off_screen = true
			_hero.position = FAR
			_hair_paused.position = FAR
		38:
			if _hero.is_on_screen():
				_fail("is_on_screen() is true far beyond the viewport")
			_remember("off screen")
		50:
			_expect_poses("off screen", 0)
			_expect_time("off screen", 12)
			_hero.position = Vector2.ZERO
			_hair_paused.position = Vector2.ZERO
			_remember("back")
			# A new node at the same time starts its hair at rest, as the paused one must.
			_fresh_hair = _make("spring_hair.vchar")
			_fresh_hair.play("sway")
			_fresh_hair.time = _hair_paused.time
			_fresh_hair.reset_secondary_motion()
		51:
			_expect_poses("back", 1)
			if not _hero.is_on_screen():
				_fail("is_on_screen() is false back at the origin")
			if absf(_hero.time - _reference.time) > 1e-9:
				_fail("off screen, the time fell behind: %f against %f" % [_hero.time, _reference.time])
			if _hero_events != _reference_events or _reference_events == 0:
				_fail("events while off screen: %d fired, the reference fired %d" % [_hero_events, _reference_events])
			_compare(_hero, _reference, "back on screen")
		52:
			_compare(_hair_paused, _fresh_hair, "hair back on screen against a new node")
			_fresh_hair.queue_free()
	if _frame >= 2 and _frame < 120:
		_track_hair()
	if _frame == 120:
		var poses: int = _hair.get_debug_pose_count()
		var reference_poses: int = _hair_reference.get_debug_pose_count()
		if absi(poses * 4 - reference_poses) > 8:
			_fail("the hair with update_interval 4 posed %d times, the reference %d" % [poses, reference_poses])
		if _mark.get("hair swing", 0.0) < 1.0:
			_fail("moving the hair did not swing it (%f units)" % _mark.get("hair swing", 0.0))
		if _largest_hair_gap > 1e-3:
			_fail("the hair posed every fourth frame strayed %f units from the hair posed every frame" % _largest_hair_gap)
		if _failures == 0:
			print("VectoCharacter level of detail check passed: interval, rate and off-screen pause pose as documented "
				+ "(hair %d against %d poses, swing %.2f units, largest gap %.6f units)."
				% [poses, reference_poses, _mark["hair swing"], _largest_hair_gap])
		quit(0 if _failures == 0 else 1)
		return true
	return false


func _remember(label: String) -> void:
	_mark[label] = [_hero.get_debug_pose_count(), _hero.time]


func _expect_poses(label: String, poses: int) -> void:
	var counted: int = _hero.get_debug_pose_count() - _mark[label][0]
	if counted != poses:
		_fail("%s: %d poses, expected %d" % [label, counted, poses])
	# A query between update frames reads the drawn pose and poses nothing.
	var before: int = _hero.get_debug_pose_count()
	_hero.get_bone_transform("arm")
	_hero.hit_test(Vector2(100, 200))
	if _hero.update_interval > 1 or _hero.update_rate > 0.0:
		if _hero.get_debug_pose_count() != before:
			_fail("%s: a query posed between update frames" % label)


func _expect_time(label: String, frames: int) -> void:
	var advanced: float = _hero.time - _mark[label][1]
	if absf(advanced - frames * STEP) > 1e-6:
		_fail("%s: time advanced %f s, expected %f s" % [label, advanced, frames * STEP])


func _track_hair() -> void:
	# Both move 3 units a frame, so the hair swings; the gap is in character space.
	_hair.position.x += 3.0
	_hair_reference.position.x += 3.0
	# Compare on the frames where the hair with an interval has just posed.
	if _hair.get_debug_pose_count() == _mark.get("hair", -1):
		return
	_mark["hair"] = _hair.get_debug_pose_count()
	# The move must swing the hair, or the comparison proves nothing.
	var tip: Vector2 = _hair_reference.get_bone_tip("Hair 3", SPACE_CHARACTER)
	if not _mark.has("hair tip"):
		_mark["hair tip"] = tip
	_mark["hair swing"] = maxf(_mark.get("hair swing", 0.0), (tip - _mark["hair tip"]).length())
	for name in _hair.get_bone_names():
		var gap: float = (_hair.get_bone_tip(name, SPACE_CHARACTER)
			- _hair_reference.get_bone_tip(name, SPACE_CHARACTER)).length()
		_largest_hair_gap = maxf(_largest_hair_gap, gap)
		if OS.get_cmdline_user_args().has("verbose"):
			print("frame %d %s gap %f (times %f %f, poses %d %d)" % [_frame, name, gap, _hair.time, _hair_reference.time,
				_hair.get_debug_pose_count(), _hair_reference.get_debug_pose_count()])


func _compare(node, reference, label: String) -> void:
	for name in reference.get_character_node_names():
		var got: Transform2D = node.get_bone_transform(name, SPACE_CHARACTER)
		var want: Transform2D = reference.get_bone_transform(name, SPACE_CHARACTER)
		if not (got.x.is_equal_approx(want.x) and got.y.is_equal_approx(want.y) and got.origin.is_equal_approx(want.origin)):
			_fail("%s: %s %s, expected %s" % [label, name, got, want])


func _fail(message: String) -> void:
	_failures += 1
	printerr("FAILED: " + message)
