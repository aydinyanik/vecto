# Bone overrides and queries: game code turns the arm, a marker sits on the arm's tip, and a
# probe point asks which part of the character is under it.
extends Node2D

var elapsed := 0.0
var last_hit := ""


func _ready() -> void:
	print("Bones: ", $Hero.get_bone_names())
	$Hero.play()


func _process(delta: float) -> void:
	elapsed += delta
	if elapsed < 1.5:
		# Weight 1 replaces the Action's rotation of the arm; 0.5 would be halfway.
		$Hero.set_bone_rotation("arm", sin(elapsed * 2.0) * 45.0, 1.0)
	elif $Hero.is_bone_overridden("arm"):
		$Hero.clear_bones()  # the Action alone again

	# Where the arm's tip is now, in the canvas space the marker lives in.
	$Spark.global_position = $Hero.get_bone_tip("arm", VectoCharacter.SPACE_GLOBAL)

	# Hit tests take a point in the node's own space.
	var hit: Dictionary = $Hero.hit_test($Hero.to_local($Probe.global_position))
	var slot: String = hit.get("slot", "")
	if slot != last_hit:
		last_hit = slot
		print("Under the probe: ", slot if slot != "" else "nothing")
